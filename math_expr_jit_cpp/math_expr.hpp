// math_expr - a small math expression compiler / evaluator.
//
// Grammar (whitespace is ignored between tokens):
//   expr    := term    (('+' | '-') term)*
//   term    := unary   (('*' | '/' | '%') unary)*
//   unary   := ('-' | '+') unary | power
//   power   := postfix ['^' unary]          // right-associative, binds tighter than unary: -2^2 == -4
//   postfix := primary '!'*                 // x! == Gamma(x + 1)
//   primary := number
//            | identifier '(' [expr (',' expr)*] ')'   // function call
//            | identifier                               // parameter / variable
//            | '(' expr ')'
//   identifier := [A-Za-z_] [A-Za-z0-9_.]*  // may contain dots, e.g. Math.sin
//
// A function call takes at most kMaxArguments arguments. Numbers outside the
// range of a double (1e400, 1e-400) are rejected with "number out of range".
//
// Nothing here recurses in proportion to the depth of an expression: parsing,
// evaluation, destruction of the tree and JIT code generation all keep their
// work in explicit stacks on the heap, so `1+1+...+1` with a million terms or
// 200000 nested parentheses do not overflow the call stack (a small thread
// stack is enough). The only native recursion left is a user-defined function
// calling another one in JIT code, which is bounded by the number of functions
// defined with create_function, not by the size of the expression.
//
// `a ^ b` and `a % b` are compiled to calls of the functions registered under
// kPowerOperator and kModuloOperator (kCommonFunctions registers pow and fmod).
// An Environment without them rejects the operator. `+ - * /` are built in, but
// call the functions registered under kAddOperator etc. instead when there are any.
//
// Two back ends:
//   Expression     tree-walking interpreter (portable)
//   JitExpression  native x86-64 machine code (Windows x64 / System V x86-64)

#pragma once

#include <cstddef>
#include <functional>
#include <initializer_list>
#include <limits>
#include <map>
#include <memory>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace math_expr {

// Expression tree node. `frame` points at the argument values of the
// user-defined function whose body is being evaluated (nullptr at top level).
// eval() walks the tree with an explicit stack (no recursion).
class Node {
public:
	enum class Kind : unsigned char { kNumber, kParam, kVariable, kNegate, kFactorial, kAdd, kSub, kMul, kDiv, kCall };

	explicit Node(Kind kind) noexcept : kind_(kind) {}
	virtual ~Node() = default;

	Kind kind() const noexcept { return kind_; }
	double eval(const double *frame) const;

private:
	Kind kind_;
};
using NodePtr = std::unique_ptr<const Node>;

// Thrown for parse errors, unknown names, arity mismatches and duplicate registrations.
class Error : public std::runtime_error {
public:
	static constexpr std::size_t npos = static_cast<std::size_t>(-1);

	enum class Kind : unsigned char {
		kOther,            // registration errors, empty expressions, JIT limits
		kSyntax,           // the text is not a valid expression (including unknown names and wrong argument counts)
		kNumberOutOfRange, // a well-formed number that a double cannot hold, e.g. 1e400 or 1e-400
	};

	explicit Error(const std::string &message, std::size_t position = npos, Kind kind = Kind::kOther)
		: std::runtime_error(message), position_(position), kind_(kind) {}

	// Offset into the source text where the error was detected, or npos.
	std::size_t position() const noexcept { return position_; }
	Kind kind() const noexcept { return kind_; }

private:
	std::size_t position_;
	Kind kind_;
};

// Argument list handed to a native function: already-computed values. The
// interpreter and the JIT both evaluate every argument exactly once, left to
// right, before the function is called.
class Args {
public:
	explicit Args(std::span<const double> values) noexcept
		: data_(values.data()), size_(values.size()) {}

	std::size_t size() const noexcept { return size_; }
	double operator[](std::size_t index) const noexcept { return data_[index]; }

private:
	const double *data_;
	std::size_t size_;
};

// Pass as `arity` to accept any number of arguments.
inline constexpr int kVariadic = -1;

// Most arguments a function call may have (a variadic call with more is a parse
// error, and a function with a larger arity cannot be registered). This bounds
// the stack frame of JIT code per call.
inline constexpr int kMaxArguments = 512;

// Names under which the binary operators look up their implementation (a function
// of arity 2). These are the only function names that are not identifiers.
//   ^ and %      always call the registered function (no function: the operator is rejected).
//   + - * /      call the registered function if there is one; otherwise they are built in
//                (and the JIT emits them as instructions). Registering them lets an
//                environment add checks, e.g. reject division by zero.
inline constexpr const char *kPowerOperator = "operator^";
inline constexpr const char *kModuloOperator = "operator%";
inline constexpr const char *kAddOperator = "operator+";
inline constexpr const char *kSubtractOperator = "operator-";
inline constexpr const char *kMultiplyOperator = "operator*";
inline constexpr const char *kDivideOperator = "operator/";

// Generic function pointer type used to hand plain functions to the JIT.
using RawFunction = void (*)();

// Builtins the JIT may expand into instructions instead of calls.
enum class Intrinsic : unsigned char { kNone, kSqrt, kAbs, kFloor, kFrac };

namespace detail {
// Called from inside a catch block of a JIT thunk; the exception is re-thrown
// by JitExpression::evaluate() once the generated code has returned.
void capture_jit_exception() noexcept;
void rethrow_jit_exception();
class JitCompiler;
struct Program;
} // namespace detail

// A function callable from expressions (native or user-defined).
class Callable {
public:
	// Entry point the JIT calls with already-evaluated arguments.
	using JitThunk = double (*)(const Callable *self, const double *args, std::size_t count) noexcept;

	explicit Callable(int arity, RawFunction direct = nullptr, Intrinsic intrinsic = Intrinsic::kNone) noexcept
		: arity_(arity), direct_(direct), intrinsic_(intrinsic) {}
	virtual ~Callable() = default;

	int arity() const noexcept { return arity_; }
	virtual double call(const Args &args) const = 0;

	// --- JIT hooks ---
	// A `double f(double, ...) noexcept` with exactly arity() parameters that the
	// JIT may call directly with arguments in registers, or nullptr.
	RawFunction direct() const noexcept { return direct_; }
	Intrinsic intrinsic() const noexcept { return intrinsic_; }
	// Default implementation calls call() through the vtable.
	virtual JitThunk jit_thunk() const noexcept;
	// Body of a user-defined function (create_function); nullptr for natives.
	virtual const Node *body() const noexcept { return nullptr; }

private:
	int arity_;
	RawFunction direct_;
	Intrinsic intrinsic_;
};

// A named value readable from expressions.
class Variable {
public:
	using JitThunk = double (*)(const Variable *self) noexcept;

	virtual ~Variable() = default;
	virtual double get() const = 0;
	// Non-null for constants; such variables are folded at compile time.
	virtual const double *constant() const noexcept { return nullptr; }
	// Non-null for bound variables; the JIT reads the value straight from memory.
	virtual const double *address() const noexcept { return nullptr; }
	// Default implementation calls get() through the vtable.
	virtual JitThunk jit_thunk() const noexcept;
};

namespace detail {

// Stores the callable object directly (no std::function): one virtual call per invocation.
template <class F>
class NativeCallable final : public Callable {
public:
	NativeCallable(int arity, F fn, RawFunction direct = nullptr, Intrinsic intrinsic = Intrinsic::kNone)
		: Callable(arity, direct, intrinsic), fn_(std::move(fn)) {}

	double call(const Args &args) const override { return static_cast<double>(std::invoke(fn_, args)); }
	JitThunk jit_thunk() const noexcept override { return &thunk; }

private:
	static double thunk(const Callable *self, const double *args, std::size_t count) noexcept {
		try {
			// `call` is final here, so this is a direct (inlinable) call.
			return static_cast<const NativeCallable *>(self)->call(Args(std::span<const double>(args, count)));
		} catch(...){
			capture_jit_exception();
			return std::numeric_limits<double>::quiet_NaN();
		}
	}

	F fn_;
};

template <class F>
class NativeVariable final : public Variable {
public:
	explicit NativeVariable(F getter) : getter_(std::move(getter)) {}
	double get() const override { return static_cast<double>(std::invoke(getter_)); }
	JitThunk jit_thunk() const noexcept override { return &thunk; }

private:
	static double thunk(const Variable *self) noexcept {
		try {
			return static_cast<const NativeVariable *>(self)->get();
		} catch(...){
			capture_jit_exception();
			return std::numeric_limits<double>::quiet_NaN();
		}
	}

	F getter_;
};

class ConstantVariable final : public Variable {
public:
	explicit ConstantVariable(double value) noexcept : value_(value) {}
	double get() const override { return value_; }
	const double *constant() const noexcept override { return &value_; }

private:
	double value_;
};

class BoundVariable final : public Variable {
public:
	explicit BoundVariable(const double *address) noexcept : address_(address) {}
	double get() const override { return *address_; }
	const double *address() const noexcept override { return address_; }

private:
	const double *address_;
};

// Parameter information of a plain function pointer type.
template <class T>
struct function_pointer_traits {
	static constexpr bool value = false;
};
template <class R, class... Ps>
struct function_pointer_traits<R (*)(Ps...)> {
	static constexpr bool value = true;
	static constexpr std::size_t arity = sizeof...(Ps);
	static constexpr bool is_noexcept = false;
	static constexpr bool all_double = std::is_same_v<R, double> && (std::is_same_v<Ps, double> && ...);
};
template <class R, class... Ps>
struct function_pointer_traits<R (*)(Ps...) noexcept> : function_pointer_traits<R (*)(Ps...)> {
	static constexpr bool is_noexcept = true;
};

// Calls f(a[0], a[1], ..., a[N-1]).
template <class F, std::size_t... I>
double call_with_values(const F &f, const Args &a, std::index_sequence<I...>) {
	if constexpr(sizeof...(I) == 0){
		(void)a;
		return static_cast<double>(std::invoke(f));
	}else{
		const double v[] = {a[I]...};
		return static_cast<double>(std::invoke(f, v[I]...));
	}
}

template <class F>
bool is_null_callable(const F &f) noexcept {
	if constexpr(std::is_pointer_v<F> || std::is_member_pointer_v<F>){
		return f == nullptr;
	}else{
		(void)f;
		return false;
	}
}

class JitCode;

} // namespace detail

// An expression compiled to native machine code. Holds shared ownership of the
// code and of every function / variable it references.
//
// Exceptions thrown by native functions or variable getters do not unwind
// through the generated code: the evaluation runs to the end (the failed call
// yields NaN) and the first exception is then re-thrown from evaluate().
class JitExpression {
public:
	JitExpression() = default;

	double evaluate() const {
		if(!entry_){
			throw Error("evaluating an empty JitExpression");
		}
		const double result = entry_(nullptr);
		if(may_throw_){
			detail::rethrow_jit_exception();
		}
		return result;
	}
	double operator()() const { return evaluate(); }
	explicit operator bool() const noexcept { return entry_ != nullptr; }

	// Size of the generated machine code in bytes (for diagnostics).
	std::size_t code_size() const noexcept;

private:
	friend class detail::JitCompiler;
	using Entry = double (*)(const double *frame);

	std::shared_ptr<const detail::JitCode> code_;
	Entry entry_ = nullptr;
	bool may_throw_ = false;
};

// A compiled expression (interpreter). Holds shared ownership of every
// function / variable it references, so it stays valid even after the
// Environment is destroyed.
class Expression {
public:
	Expression() = default;

	double evaluate() const;
	double operator()() const { return evaluate(); }
	explicit operator bool() const noexcept { return static_cast<bool>(root_); }

	// Compiles this expression to native code. Throws Error when the JIT is not
	// supported on this platform (see Environment::jit_supported()).
	JitExpression compile_jit() const;

private:
	friend class Environment;
	explicit Expression(std::shared_ptr<const Node> root);

	std::shared_ptr<const Node> root_;
	// The tree flattened for the interpreter. Declared after root_, so it is
	// destroyed first (it refers into the tree).
	std::shared_ptr<const detail::Program> program_;
};

class Environment {
public:
	enum InitFlags : unsigned {
		kNone            = 0,
		kCommonFunctions = 1u << 0, // log log2 log10 exp sin cos tan asin acos atan abs sqrt pow min max frac floor,
		                            // and the operators ^ (pow) and % (fmod)
		kCommonConstants = 1u << 1, // e pi phi
		kAll             = kCommonFunctions | kCommonConstants,
	};

	explicit Environment(unsigned flags = kAll);
	~Environment();

	Environment(const Environment &) = delete;
	Environment &operator=(const Environment &) = delete;
	Environment(Environment &&) noexcept;
	Environment &operator=(Environment &&) noexcept;

	// Variables: `getter` (any callable `double()`, e.g. a lambda or function
	// pointer) is called every time the variable is evaluated.
	template <class F>
	void register_variable(const std::string &name, F &&getter) {
		using Fn = std::decay_t<F>;
		static_assert(std::is_invocable_r_v<double, const Fn &>, "getter must be callable as double()");
		if(detail::is_null_callable(getter)){
			throw Error("variable '" + name + "' has no getter");
		}
		add_variable(name, std::make_shared<const detail::NativeVariable<Fn>>(std::forward<F>(getter)));
	}
	// A variable that reads the double at `address` (which must outlive every
	// expression using it). The cheapest kind of variable for the JIT: a single load.
	void bind_variable(const std::string &name, const double *address);
	// Constants are folded into expressions at compile time.
	void register_constant(const std::string &name, double value);
	bool unregister_variable(std::string_view name);
	bool has_variable(std::string_view name) const;

	// Native functions: any callable `double(const Args &)`.
	// `arity` is the exact argument count, or kVariadic.
	template <class F>
	void register_function(const std::string &name, int arity, F &&fn) {
		using Fn = std::decay_t<F>;
		static_assert(std::is_invocable_r_v<double, const Fn &, const Args &>, "fn must be callable as double(const Args &)");
		if(detail::is_null_callable(fn)){
			throw Error("function '" + name + "' has no implementation");
		}
		add_function(name, arity, std::make_shared<const detail::NativeCallable<Fn>>(arity, std::forward<F>(fn)));
	}

	// Compile-time function pointer: `Fn` is wrapped in a lambda, so the call
	// is direct and can be inlined (a pointer passed as a normal argument above
	// can only be called indirectly).
	//
	//   double my_sum(const Args &a);              env.register_function<&my_sum>("sum", kVariadic);
	//   double lerp(double a, double b, double t); env.register_function<&lerp>("lerp");  // arity = 3
	template <auto Fn>
	void register_function(const std::string &name, int arity) {
		static_assert(std::is_invocable_r_v<double, decltype(Fn), const Args &>, "Fn must be callable as double(const Args &)");
		if constexpr(std::is_pointer_v<decltype(Fn)>){
			static_assert(Fn != nullptr, "Fn must not be null");
		}
		register_function(name, arity, [](const Args &a) { return static_cast<double>(std::invoke(Fn, a)); });
	}

	// Compile-time function pointer taking N numbers, e.g. double(double, double).
	// The arity is taken from the signature. If the function is
	// `double(double...) noexcept`, JIT code calls it directly with the
	// arguments in registers.
	template <auto Fn>
	void register_function(const std::string &name) {
		using Traits = detail::function_pointer_traits<decltype(Fn)>;
		static_assert(Traits::value, "Fn must be a function pointer such as double(*)(double, double)");
		static_assert(Fn != nullptr, "Fn must not be null");
		constexpr std::size_t N = Traits::arity;
		auto wrapper = [](const Args &a) { return detail::call_with_values(Fn, a, std::make_index_sequence<N>{}); };
		RawFunction direct = nullptr;
		if constexpr(Traits::is_noexcept && Traits::all_double){
			direct = reinterpret_cast<RawFunction>(Fn);
		}
		add_function(name, static_cast<int>(N),
			std::make_shared<const detail::NativeCallable<decltype(wrapper)>>(static_cast<int>(N), wrapper, direct));
	}
	bool unregister_function(std::string_view name);
	bool has_function(std::string_view name) const;

	// Defines a function from an expression, e.g.
	//   create_function("f", {"x", "y"}, "x * 2 + y");
	// The body may call any function registered before this call.
	void create_function(const std::string &name, const std::vector<std::string> &params, std::string_view body);

	Expression compile(std::string_view text) const;
	double evaluate(std::string_view text) const { return compile(text).evaluate(); }

	// Native-code version of compile(). Throws Error if !jit_supported().
	JitExpression compile_jit(std::string_view text) const { return compile(text).compile_jit(); }
	static bool jit_supported() noexcept;

	// Calls a registered function directly with already-computed argument values.
	double invoke(std::string_view name, std::span<const double> args) const;
	double invoke(std::string_view name, std::initializer_list<double> args) const {
		return invoke(name, std::span<const double>(args.begin(), args.size()));
	}

private:
	friend class Parser;

	void add_function(const std::string &name, int arity, std::shared_ptr<const Callable> fn);
	void add_variable(const std::string &name, std::shared_ptr<const Variable> var);
	std::shared_ptr<const Callable> find_function(std::string_view name) const;
	std::shared_ptr<const Variable> find_variable(std::string_view name) const;
	void register_common_functions();
	template <std::size_t N, class F>
	void add_builtin(const char *name, F f, Intrinsic intrinsic = Intrinsic::kNone);

	std::map<std::string, std::shared_ptr<const Callable>, std::less<>> functions_;
	std::map<std::string, std::shared_ptr<const Variable>, std::less<>> variables_;
};

} // namespace math_expr
