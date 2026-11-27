// x86-64 JIT back end: compiles an expression tree to native machine code.
//
// Code generation outline
//   * Every compiled function has the signature `double fn(const double *frame)`.
//     The top-level expression gets frame == nullptr; each user-defined function
//     (create_function) referenced from it is compiled once into the same buffer
//     and called with a pointer to its argument array.
//   * The frame pointer lives in rbx (callee-saved). Results are returned in xmm0.
//   * Arithmetic uses scalar SSE2. A sub-tree that makes no calls is evaluated in
//     XMM registers (xmm0-5 on Win64, where xmm6-15 are callee-saved; xmm0-15 on
//     System V); values that must survive a call are spilled to stack slots.
//   * Constant sub-trees are folded at compile time by the interpreter, so the
//     results are bit-identical to Expression::evaluate().
//   * sqrt/abs become sqrtsd/andpd; floor/frac become roundsd when SSE4.1 is
//     available. Other noexcept `double(double...)` natives are called directly
//     with their arguments in registers; everything else goes through a thunk
//     that catches exceptions (re-thrown by JitExpression::evaluate()).
//   * On Windows the functions are registered with RtlAddFunctionTable, so
//     debuggers and profilers can walk the stack through generated code.
//   * A stack frame of a page (4 KB) or more is probed page by page in the
//     prolog (a call with many arguments, or deeply nested calls, need large
//     frames: every argument and spilled value has its own slot).
//   * Operands and arguments are evaluated left to right, as in the interpreter.
//   * The compiler itself does not recurse: the tree is analysed and compiled
//     with explicit stacks, so deeply nested expressions do not overflow it.

#include "math_expr.hpp"
#include "math_expr_internal.hpp"

#include <bit>
#include <cstdint>
#include <cstring>
#include <exception>
#include <iterator>
#include <map>
#include <new>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

#if (defined(_M_X64) && !defined(_M_ARM64EC)) || defined(__x86_64__)
#	define MATH_EXPR_JIT_X64 1
#endif

#ifdef MATH_EXPR_JIT_X64
#	if defined(_WIN32)
#		ifndef WIN32_LEAN_AND_MEAN
#			define WIN32_LEAN_AND_MEAN
#		endif
#		ifndef NOMINMAX
#			define NOMINMAX
#		endif
#		include <windows.h>
#		include <intrin.h>
#	else
#		include <cpuid.h>
#		include <sys/mman.h>
#	endif
#endif

namespace math_expr {

// ---------------------------------------------------------------------------
// Exceptions from native code called by JIT code
// ---------------------------------------------------------------------------

namespace detail {

namespace {
thread_local std::exception_ptr t_pending_exception;
} // namespace

void capture_jit_exception() noexcept {
	if(!t_pending_exception){
		t_pending_exception = std::current_exception();
	}
}

void rethrow_jit_exception() {
	if(t_pending_exception){
		std::exception_ptr e = std::move(t_pending_exception);
		t_pending_exception = nullptr;
		std::rethrow_exception(e);
	}
}

} // namespace detail

#ifdef MATH_EXPR_JIT_X64

namespace detail {

namespace {

// --- ABI ---------------------------------------------------------------------

constexpr int kRax = 0;
constexpr int kRbx = 3;
constexpr int kRsp = 4;

#ifdef _WIN32
constexpr int kArgGpr[3] = {1, 2, 8}; // rcx, rdx, r8
constexpr int kMaxXmmArgs = 4;        // xmm0-3
constexpr int kShadowSpace = 32;
constexpr int kScratchXmm = 6;        // xmm0-5 are volatile; xmm6-15 must be preserved
constexpr std::uint8_t kMovRbxFromArg0 = 0xCB; // mov rbx, rcx
#else
constexpr int kArgGpr[3] = {7, 6, 2}; // rdi, rsi, rdx
constexpr int kMaxXmmArgs = 8;        // xmm0-7
constexpr int kShadowSpace = 0;
constexpr int kScratchXmm = 16;       // every XMM register is volatile
constexpr std::uint8_t kMovRbxFromArg0 = 0xFB; // mov rbx, rdi
#endif

static_assert(kMaxXmmArgs <= kScratchXmm);

bool cpu_has_sse41() noexcept {
#if defined(_MSC_VER)
	int info[4];
	__cpuid(info, 1);
	return (info[2] & (1 << 19)) != 0;
#else
	unsigned a = 0, b = 0, c = 0, d = 0;
	if(!__get_cpuid(1, &a, &b, &c, &d)){
		return false;
	}
	return (c & bit_SSE4_1) != 0;
#endif
}

template <class T>
std::uint64_t address_of(T *p) noexcept {
	return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(p));
}

template <class R, class... A>
std::uint64_t address_of(R (*f)(A...)) noexcept {
	return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(f));
}

template <class R, class... A>
std::uint64_t address_of(R (*f)(A...) noexcept) noexcept {
	return static_cast<std::uint64_t>(reinterpret_cast<std::uintptr_t>(f));
}

// Memory operand: [base + disp] or [rip + constant pool entry].
struct Mem {
	bool rip;
	int base;
	std::int32_t disp;
	std::size_t constant;
};

Mem mem_base(int base, std::int32_t disp) noexcept { return {false, base, disp, 0}; }
Mem mem_const(std::size_t index) noexcept { return {true, 0, 0, index}; }

struct FunctionInfo {
	std::uint32_t begin;
	std::uint32_t end;
	std::uint32_t frame;
	std::uint32_t unwind;
	std::uint32_t prolog; // size of the prolog (it ends with `sub rsp, frame` or `mov rsp, r11`)
};

struct UserFunction {
	const Node *body;
	std::size_t begin;
};

} // namespace

// --- Executable memory ---------------------------------------------------------

class JitCode {
public:
	JitCode(const std::vector<std::uint8_t> &bytes, const std::vector<FunctionInfo> &functions) : size_(bytes.size()) {
#ifdef _WIN32
		mem_ = VirtualAlloc(nullptr, size_, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
		if(mem_ == nullptr){
			throw std::bad_alloc();
		}
		std::memcpy(mem_, bytes.data(), size_);
		DWORD old_protect = 0;
		if(!VirtualProtect(mem_, size_, PAGE_EXECUTE_READ, &old_protect)){
			VirtualFree(mem_, 0, MEM_RELEASE);
			throw Error("JIT: VirtualProtect failed");
		}
		FlushInstructionCache(GetCurrentProcess(), mem_, size_);

		table_.reserve(functions.size());
		for(const FunctionInfo &f : functions){
			RUNTIME_FUNCTION rf{};
			rf.BeginAddress = f.begin;
			rf.EndAddress = f.end;
			rf.UnwindData = f.unwind;
			table_.push_back(rf);
		}
		registered_ = RtlAddFunctionTable(table_.data(), static_cast<DWORD>(table_.size()),
		                                  static_cast<DWORD64>(reinterpret_cast<std::uintptr_t>(mem_))) != FALSE;
#else
		(void)functions;
		void *p = mmap(nullptr, size_, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
		if(p == MAP_FAILED){
			throw std::bad_alloc();
		}
		std::memcpy(p, bytes.data(), size_);
		if(mprotect(p, size_, PROT_READ | PROT_EXEC) != 0){
			munmap(p, size_);
			throw Error("JIT: mprotect failed");
		}
		mem_ = p;
#endif
	}

	~JitCode() {
#ifdef _WIN32
		if(registered_){
			RtlDeleteFunctionTable(table_.data());
		}
		VirtualFree(mem_, 0, MEM_RELEASE);
#else
		munmap(mem_, size_);
#endif
	}

	JitCode(const JitCode &) = delete;
	JitCode &operator=(const JitCode &) = delete;

	const void *base() const noexcept { return mem_; }
	std::size_t size() const noexcept { return size_; }

	// Everything whose address is embedded in the code.
	std::vector<std::shared_ptr<const Callable>> callables;
	std::vector<std::shared_ptr<const Variable>> variables;

private:
	void *mem_ = nullptr;
	std::size_t size_ = 0;
#ifdef _WIN32
	std::vector<RUNTIME_FUNCTION> table_;
	bool registered_ = false;
#endif
};

// --- Compiler ----------------------------------------------------------------

class JitCompiler {
public:
	static JitExpression compile(const std::shared_ptr<const Node> &root) {
		JitCompiler c;
		return c.run(*root);
	}

private:
	JitCompiler() : sse41_(cpu_has_sse41()) {}

	JitExpression run(const Node &root) {
		emit_function(root); // entry point at offset 0
		for(std::size_t i = 0; i < user_functions_.size(); i++){
			align(16);
			const Node *body = user_functions_[i].body;
			const std::size_t begin = emit_function(*body); // may append to user_functions_
			user_functions_[i].begin = begin;
		}

		// Constant pool (16-byte entries, 16-byte aligned for andpd / xorpd).
		align(16);
		const std::size_t pool_at = code_.size();
		for(const auto &[lo, hi] : pool_){
			emit64(lo);
			emit64(hi);
		}
		for(const auto &[at, index] : rip_fixups_){
			patch32(at, static_cast<std::int64_t>(pool_at + 16 * index) - static_cast<std::int64_t>(at + 4));
		}
		for(const auto &[at, index] : call_fixups_){
			patch32(at, static_cast<std::int64_t>(user_functions_[index].begin) - static_cast<std::int64_t>(at + 4));
		}

#ifdef _WIN32
		// UNWIND_INFO for each function: push rbx; [stack probe]; sub rsp, frame.
		// (The probe only touches memory below rsp; it changes no register the
		// unwinder has to restore.)
		while(code_.size() % 4 != 0){
			emit8(0);
		}
		for(FunctionInfo &f : functions_){
			if(f.frame / 8 > 0xFFFF){
				throw Error("expression is too large for the JIT");
			}
			f.unwind = static_cast<std::uint32_t>(code_.size());
			const std::uint16_t slots = static_cast<std::uint16_t>(f.frame / 8);
			const std::uint8_t prolog = static_cast<std::uint8_t>(f.prolog);
			const std::uint8_t info[12] = {
				0x01, prolog, 3, 0,               // version 1, prolog size, 3 codes, no frame register
				prolog, 0x01,                     // @end of prolog: UWOP_ALLOC_LARGE, size/8 in next slot
				static_cast<std::uint8_t>(slots), static_cast<std::uint8_t>(slots >> 8),
				1, 0x30,                          // @1: UWOP_PUSH_NONVOL rbx
				0, 0,                             // padding to an even number of codes
			};
			code_.insert(code_.end(), std::begin(info), std::end(info));
		}
#endif

		auto code = std::make_shared<JitCode>(code_, functions_);
		code->callables = std::move(callables_);
		code->variables = std::move(variables_);

		JitExpression e;
		e.entry_ = reinterpret_cast<JitExpression::Entry>(const_cast<void *>(code->base()));
		e.may_throw_ = may_throw_;
		e.code_ = std::move(code);
		return e;
	}

	// --- emission primitives ---

	void emit8(std::uint8_t b) { code_.push_back(b); }
	void emit32(std::uint32_t v) {
		for(int i = 0; i < 4; i++){
			emit8(static_cast<std::uint8_t>(v >> (8 * i)));
		}
	}
	void emit64(std::uint64_t v) {
		for(int i = 0; i < 8; i++){
			emit8(static_cast<std::uint8_t>(v >> (8 * i)));
		}
	}
	void patch32(std::size_t at, std::int64_t v) {
		const auto u = static_cast<std::uint32_t>(static_cast<std::int32_t>(v));
		for(int i = 0; i < 4; i++){
			code_[at + i] = static_cast<std::uint8_t>(u >> (8 * i));
		}
	}
	void align(std::size_t n) {
		while(code_.size() % n != 0){
			emit8(0xCC); // int3
		}
	}

	void emit_modrm(int reg, const Mem &m) {
		const auto r = static_cast<std::uint8_t>((reg & 7) << 3);
		if(m.rip){
			emit8(0x05 | r);
			rip_fixups_.emplace_back(code_.size(), m.constant);
			emit32(0);
			return;
		}
		const int b = m.base & 7;
		const int mod = (m.disp == 0 && b != 5) ? 0 : (m.disp >= -128 && m.disp <= 127) ? 1 : 2;
		emit8(static_cast<std::uint8_t>(mod << 6) | r | static_cast<std::uint8_t>(b == 4 ? 4 : b));
		if(b == 4){
			emit8(0x24); // SIB: base = rsp/r12, no index
		}
		if(mod == 1){
			emit8(static_cast<std::uint8_t>(static_cast<std::int8_t>(m.disp)));
		}else if(mod == 2){
			emit32(static_cast<std::uint32_t>(m.disp));
		}
	}

	static std::uint8_t rex(bool w, int reg, int rm) noexcept {
		return static_cast<std::uint8_t>(0x40 | (w ? 8 : 0) | ((reg >> 3) << 2) | (rm >> 3));
	}

	// <prefix> [REX] 0F <op> /r   with a memory operand
	void sse_mem(std::uint8_t prefix, std::uint8_t op, int xmm, const Mem &m) {
		emit8(prefix);
		const std::uint8_t r = rex(false, xmm, m.rip ? 0 : m.base);
		if(r != 0x40){
			emit8(r);
		}
		emit8(0x0F);
		emit8(op);
		emit_modrm(xmm, m);
	}

	// <prefix> [REX] 0F <op> /r   register to register
	void sse_reg(std::uint8_t prefix, std::uint8_t op, int dst, int src) {
		emit8(prefix);
		const std::uint8_t r = rex(false, dst, src);
		if(r != 0x40){
			emit8(r);
		}
		emit8(0x0F);
		emit8(op);
		emit8(static_cast<std::uint8_t>(0xC0 | ((dst & 7) << 3) | (src & 7)));
	}

	void movsd_load(int xmm, const Mem &m) { sse_mem(0xF2, 0x10, xmm, m); }
	void movsd_store(const Mem &m, int xmm) { sse_mem(0xF2, 0x11, xmm, m); }
	void movapd(int dst, int src) { sse_reg(0x66, 0x28, dst, src); }

	// roundsd dst, src, imm8 (SSE4.1)
	void roundsd(int dst, int src, std::uint8_t mode) {
		emit8(0x66);
		const std::uint8_t r = rex(false, dst, src);
		if(r != 0x40){
			emit8(r);
		}
		emit8(0x0F);
		emit8(0x3A);
		emit8(0x0B);
		emit8(static_cast<std::uint8_t>(0xC0 | ((dst & 7) << 3) | (src & 7)));
		emit8(mode);
	}
	static constexpr std::uint8_t kRoundFloor = 0x09; // round toward -inf, suppress inexact

	void mov_imm64(int reg, std::uint64_t value) {
		emit8(rex(true, 0, reg));
		emit8(static_cast<std::uint8_t>(0xB8 + (reg & 7)));
		emit64(value);
	}
	void mov_imm32(int reg, std::uint32_t value) { // zero-extends to 64 bits
		if(reg >= 8){
			emit8(0x41);
		}
		emit8(static_cast<std::uint8_t>(0xB8 + (reg & 7)));
		emit32(value);
	}
	void lea(int reg, const Mem &m) {
		emit8(rex(true, reg, m.base));
		emit8(0x8D);
		emit_modrm(reg, m);
	}
	void call_absolute(std::uint64_t target) {
		mov_imm64(kRax, target);
		emit8(0xFF); // call rax
		emit8(0xD0);
	}

	// --- constants and stack slots ---

	std::size_t constant(std::uint64_t lo, std::uint64_t hi = 0) {
		const auto [it, inserted] = pool_index_.try_emplace({lo, hi}, pool_.size());
		if(inserted){
			pool_.emplace_back(lo, hi);
		}
		return it->second;
	}

	void load_constant(double value, int xmm) {
		const std::uint64_t bits = std::bit_cast<std::uint64_t>(value);
		if(bits == 0){
			sse_reg(0x66, 0x57, xmm, xmm); // xorpd xmm, xmm  (+0.0)
		}else{
			movsd_load(xmm, mem_const(constant(bits)));
		}
	}

	int alloc_slots(std::size_t n) {
		const int base = slot_top_;
		slot_top_ += static_cast<int>(n);
		if(slot_top_ > slot_max_){
			slot_max_ = slot_top_;
		}
		return base;
	}
	void free_slots(std::size_t n) { slot_top_ -= static_cast<int>(n); }
	static Mem slot(int index) noexcept { return mem_base(kRsp, kShadowSpace + 8 * index); }

	// --- analysis ---

	bool inline_intrinsic(const Callable &f) const noexcept {
		switch(f.intrinsic()){
		case Intrinsic::kSqrt:
		case Intrinsic::kAbs:
			return true;
		case Intrinsic::kFloor:
		case Intrinsic::kFrac:
			return sse41_;
		default:
			return false;
		}
	}

	// What the code generator needs to know about a sub-tree.
	struct NodeInfo {
		bool constant;   // compile-time constant (folded by the interpreter)
		bool calls;      // evaluating it emits a call (which clobbers volatile registers)
		bool reads_var;  // it reads a variable that is not a constant (its value may change)
	};

	// Fills info_ for every node of the tree (post-order, with an explicit stack).
	void analyze(const Node &root) {
		struct Visit {
			const Node *node;
			bool children_done;
		};
		std::vector<Visit> stack;
		stack.push_back({&root, false});
		while(!stack.empty()){
			const Visit v = stack.back();
			stack.pop_back();
			const Node &n = *v.node;
			if(info_.find(&n) != info_.end()){
				continue;
			}
			if(!v.children_done){
				stack.push_back({&n, true});
				switch(n.kind()){
				case Node::Kind::kNegate:
				case Node::Kind::kFactorial:
					stack.push_back({&static_cast<const UnaryNode &>(n).operand(), false});
					break;
				case Node::Kind::kAdd:
				case Node::Kind::kSub:
				case Node::Kind::kMul:
				case Node::Kind::kDiv: {
					const auto &b = static_cast<const BinaryNode &>(n);
					stack.push_back({&b.lhs(), false});
					stack.push_back({&b.rhs(), false});
					break;
				}
				case Node::Kind::kCall:
					for(const NodePtr &a : static_cast<const CallNode &>(n).args()){
						stack.push_back({a.get(), false});
					}
					break;
				default:
					break;
				}
				continue;
			}

			NodeInfo r{false, true, false};
			switch(n.kind()){
			case Node::Kind::kNumber:
				r = {true, false, false};
				break;
			case Node::Kind::kParam:
				r = {false, false, false};
				break;
			case Node::Kind::kVariable: {
				const Variable &var = *static_cast<const VariableNode &>(n).variable();
				const bool c = var.constant() != nullptr;
				r = {c, !c && var.address() == nullptr, !c};
				break;
			}
			case Node::Kind::kNegate: {
				const NodeInfo &o = info(static_cast<const UnaryNode &>(n).operand());
				r = {o.constant, !o.constant && o.calls, o.reads_var};
				break;
			}
			case Node::Kind::kFactorial: {
				const NodeInfo &o = info(static_cast<const UnaryNode &>(n).operand());
				r = {o.constant, !o.constant, o.reads_var};
				break;
			}
			case Node::Kind::kAdd:
			case Node::Kind::kSub:
			case Node::Kind::kMul:
			case Node::Kind::kDiv: {
				const auto &b = static_cast<const BinaryNode &>(n);
				const NodeInfo &l = info(b.lhs());
				const NodeInfo &rr = info(b.rhs());
				const bool c = l.constant && rr.constant;
				r = {c, !c && (l.calls || rr.calls), l.reads_var || rr.reads_var};
				break;
			}
			case Node::Kind::kCall: {
				// Only the pure intrinsic builtins are folded; other natives may have side effects.
				const auto &call = static_cast<const CallNode &>(n);
				const Callable &f = *call.callee();
				const auto &args = call.args();
				bool reads = false;
				for(const NodePtr &a : args){
					reads = reads || info(*a).reads_var;
				}
				const bool c = f.intrinsic() != Intrinsic::kNone && args.size() == 1 && info(*args[0]).constant;
				const bool calls = !c && (inline_intrinsic(f) ? info(*args[0]).calls : true);
				r = {c, calls, reads};
				break;
			}
			}
			info_.emplace(&n, r);
		}
	}

	const NodeInfo &info(const Node &n) const { return info_.at(&n); }
	bool is_const(const Node &n) const { return info(n).constant; }
	bool has_call(const Node &n) const { return info(n).calls; }

	// Operands that can be used directly as the memory source of an SSE instruction.
	std::optional<Mem> leaf_operand(const Node &n) {
		if(is_const(n)){
			return mem_const(constant(std::bit_cast<std::uint64_t>(n.eval(nullptr))));
		}
		if(n.kind() == Node::Kind::kParam){
			return mem_base(kRbx, static_cast<std::int32_t>(8 * static_cast<const ParamNode &>(n).index()));
		}
		return std::nullopt;
	}

	// --- code generation ---

	// Emits `double fn(const double *frame)` and returns its offset.
	//
	// The body is generated first, because the size of the stack frame (and so
	// the prolog) is known only afterwards; the prolog is then inserted in front
	// of it. The body has no jumps within itself, and the positions recorded for
	// later patching are moved along with it.
	std::size_t emit_function(const Node &body) {
		const std::size_t begin = code_.size();
		const std::size_t rip_mark = rip_fixups_.size();
		const std::size_t call_mark = call_fixups_.size();
		slot_top_ = 0;
		slot_max_ = 0;

		emit8(0x48); emit8(0x89); emit8(kMovRbxFromArg0); // mov rbx, <arg0>
		gen(body, 0);

		// rsp is 16-byte aligned after `push rbx`; keep it aligned for calls.
		// The frame must fit the unwind code of Windows (UWOP_ALLOC_LARGE with a
		// 16-bit size / 8: under 512 KB); the same limit is used on every platform.
		const std::uint64_t frame_bytes = (kShadowSpace + 8 * static_cast<std::uint64_t>(slot_max_) + 15) & ~std::uint64_t{15};
		if(frame_bytes / 8 > 0xFFFF){
			throw Error("expression is too large for the JIT");
		}
		const auto frame = static_cast<std::uint32_t>(frame_bytes);
		emit8(0x48); emit8(0x81); emit8(0xC4); emit32(frame); // add rsp, frame
		emit8(0x5B);                                          // pop rbx
		emit8(0xC3);                                          // ret

		const std::vector<std::uint8_t> prolog = make_prolog(frame);
		code_.insert(code_.begin() + static_cast<std::ptrdiff_t>(begin), prolog.begin(), prolog.end());
		for(std::size_t i = rip_mark; i < rip_fixups_.size(); i++){
			rip_fixups_[i].first += prolog.size();
		}
		for(std::size_t i = call_mark; i < call_fixups_.size(); i++){
			call_fixups_[i].first += prolog.size();
		}

		functions_.push_back({static_cast<std::uint32_t>(begin), static_cast<std::uint32_t>(code_.size()), frame, 0,
		                      static_cast<std::uint32_t>(prolog.size())});
		return begin;
	}

	// push rbx; sub rsp, frame   (the last instruction of the prolog is the sub).
	//
	// A frame of a page or more is probed first, one page at a time from the top,
	// so that a large frame cannot skip over the guard page below the stack
	// (on Windows the stack is committed only through the guard page; on Linux a
	// thread's stack has a guard page too). Smaller frames end at most in the next
	// page, which is the guard page if it is not committed yet.
	static std::vector<std::uint8_t> make_prolog(std::uint32_t frame) {
		constexpr std::uint32_t kPage = 4096;
		std::vector<std::uint8_t> p;
		auto put32 = [&p](std::uint32_t v) {
			for(int i = 0; i < 4; i++){
				p.push_back(static_cast<std::uint8_t>(v >> (8 * i)));
			}
		};
		const std::uint32_t minus_frame = static_cast<std::uint32_t>(-static_cast<std::int64_t>(frame));

		p.push_back(0x53);                                      // push rbx
		if(frame < kPage){
			p.insert(p.end(), {0x48, 0x81, 0xEC}); put32(frame); // sub rsp, frame
			return p;
		}
		p.insert(p.end(), {0x4C, 0x8D, 0x9C, 0x24}); put32(minus_frame); // lea r11, [rsp - frame]
#ifdef _WIN32
		// Like __chkstk: touch the pages below rsp, then allocate with one sub
		// (so the prolog can be described by the unwind codes).
		p.insert(p.end(), {0x48, 0x89, 0xE0});                  // mov rax, rsp
		p.insert(p.end(), {0x48, 0x2D}); put32(kPage);          // loop: sub rax, 4096
		p.insert(p.end(), {0x84, 0x00});                        //       test [rax], al
		p.insert(p.end(), {0x4C, 0x39, 0xD8});                  //       cmp rax, r11
		p.insert(p.end(), {0x77, 0xF3});                        //       ja loop
		p.insert(p.end(), {0x48, 0x81, 0xEC}); put32(frame);    // sub rsp, frame
#else
		// Like GCC's -fstack-clash-protection: move rsp down a page at a time and
		// touch it (nothing is read below rsp).
		p.insert(p.end(), {0x48, 0x81, 0xEC}); put32(kPage);    // loop: sub rsp, 4096
		p.insert(p.end(), {0x84, 0x04, 0x24});                  //       test [rsp], al
		p.insert(p.end(), {0x4C, 0x39, 0xDC});                  //       cmp rsp, r11
		p.insert(p.end(), {0x77, 0xF1});                        //       ja loop
		p.insert(p.end(), {0x4C, 0x89, 0xDC});                  // mov rsp, r11
#endif
		return p;
	}

	// One pending piece of work of gen(): `node` is being evaluated into xmm<k>.
	// `stage` says where to continue when the sub-tree started last is done.
	struct GenTask {
		const Node *node;
		int k;
		int stage;
		int slot;         // first stack slot allocated by this node
		std::size_t next; // calls: index of the next argument
	};

	enum Stage : int {
		kStart,
		kAfterOperand,     // negate / factorial / inline intrinsic: the operand is in xmm<k>
		// binary, right side without calls: left side done
		kPureLeftDone,
		kPureRightInNext,  // right side in xmm<k+1>
		kPureRightInK,     // right side in xmm<k>, left side in slot
		// binary, right side with calls, left side order-independent: right side in xmm0
		kRightFirstDone,
		kLeftInXmm1,       // left side in xmm1 (commutative)
		kLeftInXmm1Ordered,// left side in xmm1 (not commutative)
		// binary, both sides in order: left side in xmm0, then right side
		kLeftDone,
		kRightDone,
		// calls
		kArgStored,        // argument `next - 1` in xmm0: store it to its slot
		kArgInRegister,    // argument `next - 1` in xmm<next - 1>
	};

	// Evaluates `root` into xmm<k0>, using only xmm<k>..xmm<kScratchXmm-1> as scratch.
	// Invariant: a sub-tree containing a call is only evaluated with k == 0, when
	// no other value is held in a register.
	// Operands and arguments are evaluated left to right, as in the interpreter;
	// only an operand whose value cannot change (no calls and no variables) may
	// be evaluated after the other one.
	void gen(const Node &root, int k0) {
		analyze(root);
		std::vector<GenTask> stack;
		stack.push_back({&root, k0, kStart, 0, 0});

		while(!stack.empty()){
			const std::size_t top = stack.size() - 1;
			const GenTask t = stack[top];
			const Node &n = *t.node;
			const int k = t.k;

			// Continues with `next_stage` once `child` has been evaluated into xmm<child_k>.
			auto then = [&](int next_stage, const Node &child, int child_k) {
				stack[top].stage = next_stage;
				stack.push_back({&child, child_k, kStart, 0, 0});
			};
			auto done = [&] { stack.pop_back(); };

			if(t.stage == kStart && is_const(n)){
				load_constant(n.eval(nullptr), k);
				done();
				continue;
			}

			switch(n.kind()){
			case Node::Kind::kNumber: // always constant
				done();
				break;
			case Node::Kind::kParam:
				movsd_load(k, mem_base(kRbx, static_cast<std::int32_t>(8 * static_cast<const ParamNode &>(n).index())));
				done();
				break;
			case Node::Kind::kVariable:
				gen_variable(static_cast<const VariableNode &>(n), k);
				done();
				break;
			case Node::Kind::kNegate:
				if(t.stage == kStart){
					then(kAfterOperand, static_cast<const UnaryNode &>(n).operand(), k);
				}else{
					sse_mem(0x66, 0x57, k, mem_const(constant(0x8000000000000000ull))); // xorpd: flip sign
					done();
				}
				break;
			case Node::Kind::kFactorial:
				if(t.stage == kStart){
					then(kAfterOperand, static_cast<const UnaryNode &>(n).operand(), 0);
				}else{
					call_absolute(address_of(&factorial));
					done();
				}
				break;
			case Node::Kind::kAdd:
			case Node::Kind::kSub:
			case Node::Kind::kMul:
			case Node::Kind::kDiv:
				if(gen_binary(static_cast<const BinaryNode &>(n), stack[top], then)){
					done();
				}
				break;
			case Node::Kind::kCall:
				if(gen_call(static_cast<const CallNode &>(n), stack[top], then)){
					done();
				}
				break;
			}
		}
	}

	void gen_variable(const VariableNode &n, int k) {
		const auto &var = n.variable();
		variables_.push_back(var);

		if(const double *address = var->address()){
			mov_imm64(kRax, address_of(address));
			movsd_load(k, mem_base(kRax, 0));
			return;
		}

		// Getter: double thunk(const Variable *) noexcept.
		may_throw_ = true;
		mov_imm64(kArgGpr[0], address_of(var.get()));
		call_absolute(address_of(var->jit_thunk()));
	}

	static std::uint8_t arith_opcode(Node::Kind kind) noexcept {
		switch(kind){
		case Node::Kind::kAdd: return 0x58;
		case Node::Kind::kSub: return 0x5C;
		case Node::Kind::kMul: return 0x59;
		default:               return 0x5E; // div
		}
	}

	// One step of a binary operator. Returns true when the node is finished;
	// otherwise `then` has been called to evaluate a child first.
	// `task` is an element of gen()'s stack, which `then` may reallocate, so it
	// is not touched after `then`.
	template <class Then>
	bool gen_binary(const BinaryNode &b, GenTask &task, Then &then) {
		const std::uint8_t op = arith_opcode(b.kind());
		const bool commutative = b.kind() == Node::Kind::kAdd || b.kind() == Node::Kind::kMul;
		const Node &l = b.lhs();
		const Node &r = b.rhs();
		const int k = task.k;

		switch(task.stage){
		case kStart:
			if(!has_call(r)){
				then(kPureLeftDone, l, k);
			}else if(!has_call(l) && !info(l).reads_var){
				// The right side makes a call, so k == 0 and nothing else is live.
				// The left side has no calls and reads no variable, so its value
				// does not depend on when it is evaluated: evaluate the right side
				// first, no spill needed.
				then(kRightFirstDone, r, 0);
			}else{
				// Both in order: the left side's value is kept in a slot across the call.
				then(kLeftDone, l, 0);
			}
			return false;

		// --- right side without calls (left side done, in xmm<k>) ---
		case kPureLeftDone:
			if(const auto m = leaf_operand(r)){
				sse_mem(0xF2, op, k, *m);
				return true;
			}
			if(k + 1 < kScratchXmm){
				then(kPureRightInNext, r, k + 1);
				return false;
			}
			// Out of registers: go through memory.
			task.slot = alloc_slots(2);
			movsd_store(slot(task.slot), k);
			then(kPureRightInK, r, k);
			return false;
		case kPureRightInNext:
			sse_reg(0xF2, op, k, k + 1);
			return true;
		case kPureRightInK:
			movsd_store(slot(task.slot + 1), k);
			movsd_load(k, slot(task.slot));
			sse_mem(0xF2, op, k, slot(task.slot + 1));
			free_slots(2);
			return true;

		// --- right side first (in xmm0) ---
		case kRightFirstDone:
			if(commutative){
				if(const auto m = leaf_operand(l)){
					sse_mem(0xF2, op, 0, *m);
					return true;
				}
				then(kLeftInXmm1, l, 1);
				return false;
			}
			then(kLeftInXmm1Ordered, l, 1);
			return false;
		case kLeftInXmm1:
			sse_reg(0xF2, op, 0, 1);
			return true;
		case kLeftInXmm1Ordered:
			sse_reg(0xF2, op, 1, 0);
			movapd(0, 1);
			return true;

		// --- left side, then right side ---
		case kLeftDone:
			task.slot = alloc_slots(1);
			movsd_store(slot(task.slot), 0);
			then(kRightDone, r, 0);
			return false;
		case kRightDone:
			if(commutative){
				sse_mem(0xF2, op, 0, slot(task.slot));
			}else{
				movapd(1, 0);
				movsd_load(0, slot(task.slot));
				sse_reg(0xF2, op, 0, 1);
			}
			free_slots(1);
			return true;
		default:
			return true;
		}
	}

	std::size_t user_function_index(const Callable *fn) {
		const auto [it, inserted] = user_index_.try_emplace(fn, user_functions_.size());
		if(inserted){
			user_functions_.push_back({fn->body(), 0});
		}
		return it->second;
	}

	// One step of a call. Returns true when the node is finished; otherwise
	// `then` has been called to evaluate an argument first (`task` is not
	// touched after `then`, as in gen_binary).
	template <class Then>
	bool gen_call(const CallNode &call, GenTask &task, Then &then) {
		const Callable &f = *call.callee();
		const std::vector<NodePtr> &args = call.args();
		const std::size_t n = args.size();
		const int k = task.k;

		if(inline_intrinsic(f)){
			if(task.stage == kStart){
				callables_.push_back(call.callee());
				then(kAfterOperand, *args[0], k);
				return false;
			}
			switch(f.intrinsic()){
			case Intrinsic::kSqrt:
				sse_reg(0xF2, 0x51, k, k); // sqrtsd
				break;
			case Intrinsic::kAbs:
				sse_mem(0x66, 0x54, k, mem_const(constant(0x7FFFFFFFFFFFFFFFull))); // andpd: clear sign
				break;
			case Intrinsic::kFloor:
				roundsd(k, k, kRoundFloor);
				break;
			case Intrinsic::kFrac: // x - floor(x)
				if(k + 1 < kScratchXmm){
					roundsd(k + 1, k, kRoundFloor);
					sse_reg(0xF2, 0x5C, k, k + 1);
				}else{
					const int s = alloc_slots(2);
					movsd_store(slot(s), k);
					roundsd(k, k, kRoundFloor);
					movsd_store(slot(s + 1), k);
					movsd_load(k, slot(s));
					sse_mem(0xF2, 0x5C, k, slot(s + 1));
					free_slots(2);
				}
				break;
			default:
				break;
			}
			return true;
		}

		// From here on the node makes a call, so k == 0.
		const bool user = f.body() != nullptr;
		bool direct = !user && f.direct() != nullptr && n <= static_cast<std::size_t>(kMaxXmmArgs);
		bool pure = false; // direct call whose arguments are evaluated straight into xmm0..xmm(n-1)
		if(direct){
			pure = true;
			for(const NodePtr &a : args){
				pure = pure && !has_call(*a);
			}
		}

		if(task.stage == kStart){
			callables_.push_back(call.callee());
			if(user){
				(void)user_function_index(&f);
			}else if(!direct){
				may_throw_ = true;
			}
			if(!pure){
				task.slot = alloc_slots(n);
			}
			task.next = 0;
		}else if(task.stage == kArgStored){
			// Every argument is evaluated (left to right) into its own stack slot.
			movsd_store(slot(task.slot + static_cast<int>(task.next - 1)), 0);
		}

		if(task.next < n){
			const std::size_t i = task.next++;
			if(pure){
				then(kArgInRegister, *args[i], static_cast<int>(i));
			}else{
				then(kArgStored, *args[i], 0);
			}
			return false;
		}

		if(user){
			// User-defined function: compiled separately, called with its argument array.
			const std::size_t index = user_function_index(&f);
			lea(kArgGpr[0], slot(task.slot));
			emit8(0xE8); // call rel32
			call_fixups_.emplace_back(code_.size(), index);
			emit32(0);
			free_slots(n);
			return true;
		}

		if(direct){
			// noexcept double(double...): arguments in xmm0..xmm(n-1).
			if(!pure){
				for(std::size_t i = 0; i < n; i++){
					movsd_load(static_cast<int>(i), slot(task.slot + static_cast<int>(i)));
				}
				free_slots(n);
			}
			call_absolute(address_of(f.direct()));
			return true;
		}

		// Generic: double thunk(const Callable *self, const double *args, size_t count) noexcept.
		mov_imm64(kArgGpr[0], address_of(&f));
		lea(kArgGpr[1], slot(task.slot));
		mov_imm32(kArgGpr[2], static_cast<std::uint32_t>(n));
		call_absolute(address_of(f.jit_thunk()));
		free_slots(n);
		return true;
	}

	const bool sse41_;
	bool may_throw_ = false;

	std::vector<std::uint8_t> code_;
	std::vector<FunctionInfo> functions_;
	int slot_top_ = 0;
	int slot_max_ = 0;

	std::vector<std::pair<std::uint64_t, std::uint64_t>> pool_;
	std::map<std::pair<std::uint64_t, std::uint64_t>, std::size_t> pool_index_;
	std::vector<std::pair<std::size_t, std::size_t>> rip_fixups_;  // (disp32 offset, pool index)
	std::vector<std::pair<std::size_t, std::size_t>> call_fixups_; // (rel32 offset, user function index)

	std::vector<UserFunction> user_functions_;
	std::unordered_map<const Callable *, std::size_t> user_index_;

	std::unordered_map<const Node *, NodeInfo> info_;

	std::vector<std::shared_ptr<const Callable>> callables_;
	std::vector<std::shared_ptr<const Variable>> variables_;
};

} // namespace detail

#endif // MATH_EXPR_JIT_X64

// ---------------------------------------------------------------------------
// Public entry points
// ---------------------------------------------------------------------------

JitExpression Expression::compile_jit() const {
	if(!root_){
		throw Error("compiling an empty Expression");
	}
#ifdef MATH_EXPR_JIT_X64
	return detail::JitCompiler::compile(root_);
#else
	throw Error("the JIT is not supported on this platform");
#endif
}

bool Environment::jit_supported() noexcept {
#ifdef MATH_EXPR_JIT_X64
	return true;
#else
	return false;
#endif
}

std::size_t JitExpression::code_size() const noexcept {
#ifdef MATH_EXPR_JIT_X64
	return code_ ? code_->size() : 0;
#else
	return 0;
#endif
}

} // namespace math_expr
