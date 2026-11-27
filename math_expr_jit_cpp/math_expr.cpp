#include "math_expr.hpp"
#include "math_expr_internal.hpp"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <iterator>
#include <limits>
#include <numbers>
#include <string>
#include <system_error>
#include <utility>

namespace math_expr {

// ---------------------------------------------------------------------------
// Expression tree
// ---------------------------------------------------------------------------

namespace detail {

// n! for n = 0..170, each the correctly rounded double of the exact integer
// (generated with Python: float(math.factorial(n))). 171! overflows a double.
// Needed because std::tgamma is not exact for integers on every C runtime
// (MSVC: tgamma(11) == 3628799.9999999995), and multiplying 1*2*...*n in
// double is only exact up to 27!.
constexpr double kFactorialTable[] = {
	1.0, 1.0, 2.0, 6.0,
	24.0, 120.0, 720.0, 5040.0,
	40320.0, 362880.0, 3628800.0, 39916800.0,
	479001600.0, 6227020800.0, 87178291200.0, 1307674368000.0,
	20922789888000.0, 355687428096000.0, 6402373705728000.0, 1.21645100408832e+17,
	2.43290200817664e+18, 5.109094217170944e+19, 1.1240007277776077e+21, 2.585201673888498e+22,
	6.204484017332394e+23, 1.5511210043330986e+25, 4.0329146112660565e+26, 1.0888869450418352e+28,
	3.0488834461171387e+29, 8.841761993739702e+30, 2.6525285981219107e+32, 8.222838654177922e+33,
	2.631308369336935e+35, 8.683317618811886e+36, 2.9523279903960416e+38, 1.0333147966386145e+40,
	3.7199332678990125e+41, 1.3763753091226346e+43, 5.230226174666011e+44, 2.0397882081197444e+46,
	8.159152832478977e+47, 3.345252661316381e+49, 1.40500611775288e+51, 6.041526306337383e+52,
	2.658271574788449e+54, 1.1962222086548019e+56, 5.502622159812089e+57, 2.5862324151116818e+59,
	1.2413915592536073e+61, 6.082818640342675e+62, 3.0414093201713376e+64, 1.5511187532873822e+66,
	8.065817517094388e+67, 4.2748832840600255e+69, 2.308436973392414e+71, 1.2696403353658276e+73,
	7.109985878048635e+74, 4.0526919504877214e+76, 2.3505613312828785e+78, 1.3868311854568984e+80,
	8.32098711274139e+81, 5.075802138772248e+83, 3.146997326038794e+85, 1.98260831540444e+87,
	1.2688693218588417e+89, 8.247650592082472e+90, 5.443449390774431e+92, 3.647111091818868e+94,
	2.4800355424368305e+96, 1.711224524281413e+98, 1.1978571669969892e+100, 8.504785885678623e+101,
	6.1234458376886085e+103, 4.4701154615126844e+105, 3.307885441519386e+107, 2.48091408113954e+109,
	1.8854947016660504e+111, 1.4518309202828587e+113, 1.1324281178206297e+115, 8.946182130782976e+116,
	7.156945704626381e+118, 5.797126020747368e+120, 4.753643337012842e+122, 3.945523969720659e+124,
	3.314240134565353e+126, 2.81710411438055e+128, 2.4227095383672734e+130, 2.107757298379528e+132,
	1.8548264225739844e+134, 1.650795516090846e+136, 1.4857159644817615e+138, 1.352001527678403e+140,
	1.2438414054641308e+142, 1.1567725070816416e+144, 1.087366156656743e+146, 1.032997848823906e+148,
	9.916779348709496e+149, 9.619275968248212e+151, 9.426890448883248e+153, 9.332621544394415e+155,
	9.332621544394415e+157, 9.42594775983836e+159, 9.614466715035127e+161, 9.90290071648618e+163,
	1.0299016745145628e+166, 1.081396758240291e+168, 1.1462805637347084e+170, 1.226520203196138e+172,
	1.324641819451829e+174, 1.4438595832024937e+176, 1.588245541522743e+178, 1.7629525510902446e+180,
	1.974506857221074e+182, 2.2311927486598138e+184, 2.5435597334721877e+186, 2.925093693493016e+188,
	3.393108684451898e+190, 3.969937160808721e+192, 4.684525849754291e+194, 5.574585761207606e+196,
	6.689502913449127e+198, 8.094298525273444e+200, 9.875044200833601e+202, 1.214630436702533e+205,
	1.506141741511141e+207, 1.882677176888926e+209, 2.372173242880047e+211, 3.0126600184576594e+213,
	3.856204823625804e+215, 4.974504222477287e+217, 6.466855489220474e+219, 8.47158069087882e+221,
	1.1182486511960043e+224, 1.4872707060906857e+226, 1.9929427461615188e+228, 2.6904727073180504e+230,
	3.659042881952549e+232, 5.012888748274992e+234, 6.917786472619489e+236, 9.615723196941089e+238,
	1.3462012475717526e+241, 1.898143759076171e+243, 2.695364137888163e+245, 3.854370717180073e+247,
	5.5502938327393044e+249, 8.047926057471992e+251, 1.1749972043909107e+254, 1.727245890454639e+256,
	2.5563239178728654e+258, 3.80892263763057e+260, 5.713383956445855e+262, 8.62720977423324e+264,
	1.3113358856834524e+267, 2.0063439050956823e+269, 3.0897696138473508e+271, 4.789142901463394e+273,
	7.471062926282894e+275, 1.1729568794264145e+278, 1.853271869493735e+280, 2.9467022724950384e+282,
	4.7147236359920616e+284, 7.590705053947219e+286, 1.2296942187394494e+289, 2.0044015765453026e+291,
	3.287218585534296e+293, 5.423910666131589e+295, 9.003691705778438e+297, 1.503616514864999e+300,
	2.5260757449731984e+302, 4.269068009004705e+304, 7.257415615307999e+306,
};
static_assert(std::size(kFactorialTable) == 171);

// x! = Gamma(x + 1); exact for non-negative integers up to 170.
double factorial(double x) noexcept {
	if(x >= 0.0 && x <= 170.0){
		const double n = std::floor(x);
		if(n == x){
			return kFactorialTable[static_cast<std::size_t>(n)];
		}
	}
	return std::tgamma(x + 1.0);
}
} // namespace detail

using namespace detail;

namespace {

bool is_ident_start(char c) noexcept {
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

// After the first character an identifier may also contain digits and dots (Math.sin).
bool is_ident_char(char c) noexcept {
	return is_ident_start(c) || (c >= '0' && c <= '9') || c == '.';
}

bool is_operator_name(std::string_view s) noexcept {
	return s == kPowerOperator || s == kModuloOperator || s == kAddOperator || s == kSubtractOperator ||
	       s == kMultiplyOperator || s == kDivideOperator;
}

bool is_digit(char c) noexcept {
	return c >= '0' && c <= '9';
}

bool is_identifier(std::string_view s) noexcept {
	if(s.empty() || !is_ident_start(s.front())){
		return false;
	}
	for(char c : s){
		if(!is_ident_char(c)){
			return false;
		}
	}
	return true;
}

// Decimal text of `n` (std::to_chars: does not depend on the C locale).
std::string number_text(std::size_t n) {
	char buffer[32];
	const auto result = std::to_chars(buffer, buffer + sizeof(buffer), n);
	return std::string(buffer, result.ptr);
}

} // namespace

// ---------------------------------------------------------------------------
// Tree destruction (no recursion)
// ---------------------------------------------------------------------------

namespace detail {

namespace {

bool is_leaf(const Node &n) noexcept {
	switch(n.kind()){
	case Node::Kind::kNumber:
	case Node::Kind::kParam:
	case Node::Kind::kVariable:
		return true;
	default:
		return false;
	}
}

} // namespace

void defer_subtree(NodePtr &child, std::vector<NodePtr> &pending) noexcept {
	if(!child || is_leaf(*child)){
		return;
	}
	try {
		// push_back has no effect if it throws (unique_ptr moves cannot throw),
		// so on failure `child` stays attached and is destroyed recursively.
		pending.push_back(std::move(child));
	} catch(...){
	}
}

void defer_children(Node &node, std::vector<NodePtr> &pending) noexcept {
	switch(node.kind()){
	case Node::Kind::kNegate:
	case Node::Kind::kFactorial:
		defer_subtree(static_cast<UnaryNode &>(node).operand_, pending);
		break;
	case Node::Kind::kAdd:
	case Node::Kind::kSub:
	case Node::Kind::kMul:
	case Node::Kind::kDiv: {
		auto &b = static_cast<BinaryNode &>(node);
		defer_subtree(b.lhs_, pending);
		defer_subtree(b.rhs_, pending);
		break;
	}
	case Node::Kind::kCall:
		for(NodePtr &arg : static_cast<CallNode &>(node).args_){
			defer_subtree(arg, pending);
		}
		break;
	default:
		break;
	}
}

void destroy_subtrees(std::vector<NodePtr> &pending) noexcept {
	while(!pending.empty()){
		NodePtr node = std::move(pending.back());
		pending.pop_back();
		// Nodes are never created const, so taking their children is allowed.
		defer_children(const_cast<Node &>(*node), pending);
		// `node` is destroyed here; its remaining children are leaves.
	}
}

UnaryNode::~UnaryNode() {
	std::vector<NodePtr> pending;
	defer_children(*this, pending);
	destroy_subtrees(pending);
}

BinaryNode::~BinaryNode() {
	std::vector<NodePtr> pending;
	defer_children(*this, pending);
	destroy_subtrees(pending);
}

CallNode::~CallNode() {
	std::vector<NodePtr> pending;
	defer_children(*this, pending);
	destroy_subtrees(pending);
}

} // namespace detail

// ---------------------------------------------------------------------------
// Parser
// ---------------------------------------------------------------------------
//
// The grammar is parsed by recursive descent, but the rules waiting for an
// operand are kept in an explicit stack (`Frame`) instead of on the call stack.
// Tokens are read in exactly the same order as in a recursive implementation,
// so the error reported for a malformed expression is the same.

class Parser {
public:
	Parser(const Environment &env, std::string_view text, std::span<const std::string> params) noexcept
		: env_(env), text_(text), params_(params) {}

	NodePtr parse() {
		NodePtr node = parse_expr();
		skip_space();
		if(pos_ != text_.size()){
			fail(std::string("unexpected '") + text_[pos_] + "'");
		}
		return node;
	}

private:
	// A rule waiting for the value of a sub-expression.
	enum class Rule : unsigned char {
		kExpr,  // expr := term (('+' | '-') term)*       waiting for a term
		kTerm,  // term := unary (('*' | '/' | '%') unary)* waiting for a unary
		kNegate,// unary with an odd number of '-'        waiting for the power
		kPower, // power := postfix ['^' unary]           waiting for the primary, then for the exponent
		kParen, // '(' expr ')'                           waiting for the expr
		kCall,  // identifier '(' [expr (',' expr)*] ')'  waiting for an argument
	};

	struct Frame {
		Rule rule;
		NodePtr lhs;            // kExpr / kTerm: left operand so far; kPower: the base once read
		char op = 0;            // kExpr / kTerm: pending operator
		std::size_t op_pos = 0; // position of `op` (kPower: of '^')
		std::shared_ptr<const Callable> fn; // kCall
		std::string_view name;              // kCall
		std::size_t name_pos = 0;           // kCall
		std::vector<NodePtr> args;          // kCall

		explicit Frame(Rule r) noexcept : rule(r) {}
	};

	[[noreturn]] void fail(const std::string &message, Error::Kind kind = Error::Kind::kSyntax) const {
		throw Error(message + " at position " + number_text(pos_), pos_, kind);
	}

	void skip_space() noexcept {
		while(pos_ < text_.size() && (text_[pos_] == ' ' || text_[pos_] == '\t' || text_[pos_] == '\n' || text_[pos_] == '\r')){
			pos_++;
		}
	}

	char peek() noexcept {
		skip_space();
		return pos_ < text_.size() ? text_[pos_] : '\0';
	}

	bool accept(char c) noexcept {
		if(peek() == c){
			pos_++;
			return true;
		}
		return false;
	}

	void expect(char c) {
		if(!accept(c)){
			fail(std::string("expected '") + c + "'");
		}
	}

	NodePtr parse_expr() {
		std::vector<Frame> stack;
		Rule start = Rule::kExpr; // the rule to begin next: kExpr, kTerm or kNegate (= unary)
		for(;;){
			NodePtr value = begin(start, stack);
			start = Rule::kExpr; // after '(' or a call's '(' / ','
			if(!value){
				continue;
			}

			// Hand the value to the waiting rules until one of them needs another operand.
			for(;;){
				if(stack.empty()){
					return value;
				}
				Frame &f = stack.back();
				bool need_operand = false;
				switch(f.rule){
				case Rule::kExpr: {
					f.lhs = f.lhs ? make_additive(f.op, f.op_pos, std::move(f.lhs), std::move(value)) : std::move(value);
					const char op = peek();
					if(op == '+' || op == '-'){
						f.op = op;
						f.op_pos = pos_++;
						start = Rule::kTerm;
						need_operand = true;
					}else{
						value = std::move(f.lhs);
					}
					break;
				}
				case Rule::kTerm: {
					f.lhs = f.lhs ? make_multiplicative(f.op, f.op_pos, std::move(f.lhs), std::move(value)) : std::move(value);
					const char op = peek();
					if(op == '*' || op == '/' || op == '%'){
						f.op = op;
						f.op_pos = pos_++;
						start = Rule::kNegate;
						need_operand = true;
					}else{
						value = std::move(f.lhs);
					}
					break;
				}
				case Rule::kNegate:
					value = std::make_unique<UnaryNode>(Node::Kind::kNegate, std::move(value));
					break;
				case Rule::kPower:
					if(!f.lhs){
						// postfix := primary '!'*
						while(accept('!')){
							value = std::make_unique<UnaryNode>(Node::Kind::kFactorial, std::move(value));
						}
						if(peek() == '^'){
							f.op_pos = pos_++;
							f.lhs = std::move(value);
							start = Rule::kNegate; // the exponent is a unary (it may carry a sign)
							need_operand = true;
						}
					}else{
						value = make_operator_call(kPowerOperator, '^', f.op_pos, std::move(f.lhs), std::move(value));
					}
					break;
				case Rule::kParen:
					expect(')');
					break;
				case Rule::kCall:
					f.args.push_back(std::move(value));
					if(accept(',')){
						if(f.args.size() >= static_cast<std::size_t>(kMaxArguments)){
							pos_ = f.name_pos;
							fail("function '" + std::string(f.name) + "' takes at most " +
							     number_text(static_cast<std::size_t>(kMaxArguments)) + " arguments");
						}
						need_operand = true;
					}else{
						expect(')');
						value = make_call(std::move(f.fn), f.name, f.name_pos, std::move(f.args));
					}
					break;
				}
				if(need_operand){
					break;
				}
				stack.pop_back();
			}
		}
	}

	// Begins `start` (kExpr, kTerm or kNegate for unary) and the rules it starts
	// with, down to a primary. Returns the primary, or nullptr when it is a '('
	// or a call that now waits for an expr (its frame is on the stack).
	NodePtr begin(Rule start, std::vector<Frame> &stack) {
		switch(start){
		case Rule::kExpr:
			stack.emplace_back(Rule::kExpr);
			[[fallthrough]];
		case Rule::kTerm:
			stack.emplace_back(Rule::kTerm);
			[[fallthrough]];
		default: {
			// unary := ('-' | '+') unary | power
			// Negation is exact, so only the parity of the '-' signs matters.
			bool negate = false;
			for(;;){
				if(accept('-')){
					negate = !negate;
				}else if(!accept('+')){
					break;
				}
			}
			if(negate){
				stack.emplace_back(Rule::kNegate);
			}
			stack.emplace_back(Rule::kPower);
			return begin_primary(stack);
		}
		}
	}

	// primary := number | identifier '(' [expr (',' expr)*] ')' | identifier | '(' expr ')'
	NodePtr begin_primary(std::vector<Frame> &stack) {
		const char c = peek();

		if(c == '('){
			pos_++;
			stack.emplace_back(Rule::kParen);
			return nullptr;
		}

		if(is_digit(c) || c == '.'){
			return parse_number();
		}

		if(is_ident_start(c)){
			return begin_identifier(stack);
		}

		if(c == '\0'){
			fail("unexpected end of expression");
		}
		fail(std::string("unexpected '") + c + "'");
	}

	// expr's `lhs op rhs` (op is '+' or '-').
	NodePtr make_additive(char op, std::size_t op_pos, NodePtr lhs, NodePtr rhs) {
		if(op == '+'){
			return make_arithmetic(Node::Kind::kAdd, kAddOperator, op, op_pos, std::move(lhs), std::move(rhs));
		}
		return make_arithmetic(Node::Kind::kSub, kSubtractOperator, op, op_pos, std::move(lhs), std::move(rhs));
	}

	// term's `lhs op rhs` (op is '*', '/' or '%').
	NodePtr make_multiplicative(char op, std::size_t op_pos, NodePtr lhs, NodePtr rhs) {
		if(op == '*'){
			return make_arithmetic(Node::Kind::kMul, kMultiplyOperator, op, op_pos, std::move(lhs), std::move(rhs));
		}
		if(op == '/'){
			return make_arithmetic(Node::Kind::kDiv, kDivideOperator, op, op_pos, std::move(lhs), std::move(rhs));
		}
		return make_operator_call(kModuloOperator, op, op_pos, std::move(lhs), std::move(rhs));
	}

	// A built-in arithmetic operator: the function registered under `name` if there is one,
	// otherwise the built-in node.
	NodePtr make_arithmetic(Node::Kind kind, const char *name, char op, std::size_t op_pos, NodePtr lhs, NodePtr rhs) {
		if(env_.has_function(name)){
			return make_operator_call(name, op, op_pos, std::move(lhs), std::move(rhs));
		}
		return std::make_unique<BinaryNode>(kind, std::move(lhs), std::move(rhs));
	}

	// `lhs op rhs` as a call of the function registered under `name`.
	NodePtr make_operator_call(const char *name, char op, std::size_t op_pos, NodePtr lhs, NodePtr rhs) {
		auto fn = env_.find_function(name);
		if(!fn){
			pos_ = op_pos;
			fail(std::string("operator '") + op + "' is not available");
		}
		if(fn->arity() != kVariadic && fn->arity() != 2){
			pos_ = op_pos;
			fail(std::string("operator '") + op + "' must be a function of 2 arguments");
		}
		std::vector<NodePtr> args;
		args.push_back(std::move(lhs));
		args.push_back(std::move(rhs));
		return std::make_unique<CallNode>(std::move(fn), std::move(args));
	}

	NodePtr parse_number() {
		const char *begin = text_.data() + pos_;
		const char *end = text_.data() + text_.size();
		double value = 0.0;
		const auto [ptr, ec] = std::from_chars(begin, end, value);
		if(ec == std::errc::result_out_of_range){
			// e.g. 1e400 or 1e-400: well-formed, but not representable as a double
			fail("number out of range", Error::Kind::kNumberOutOfRange);
		}
		if(ec != std::errc{} || ptr == begin){
			fail("invalid number");
		}
		pos_ += static_cast<std::size_t>(ptr - begin);
		if(pos_ < text_.size() && (is_ident_char(text_[pos_]) || text_[pos_] == '.')){
			fail("invalid number");
		}
		return std::make_unique<NumberNode>(value);
	}

	// identifier, or identifier '(' ... (then the call's frame is pushed and nullptr returned).
	NodePtr begin_identifier(std::vector<Frame> &stack) {
		const std::size_t start = pos_;
		while(pos_ < text_.size() && is_ident_char(text_[pos_])){
			pos_++;
		}
		const std::string_view name = text_.substr(start, pos_ - start);

		if(peek() == '('){
			auto fn = env_.find_function(name);
			if(!fn){
				pos_ = start;
				fail("undefined function '" + std::string(name) + "'");
			}
			expect('(');
			if(accept(')')){
				return make_call(std::move(fn), name, start, {});
			}
			Frame &f = stack.emplace_back(Rule::kCall);
			f.fn = std::move(fn);
			f.name = name;
			f.name_pos = start;
			return nullptr;
		}

		for(std::size_t i = 0; i < params_.size(); i++){
			if(params_[i] == name){
				return std::make_unique<ParamNode>(i);
			}
		}

		if(auto var = env_.find_variable(name)){
			if(const double *c = var->constant()){
				return std::make_unique<NumberNode>(*c);
			}
			return std::make_unique<VariableNode>(std::move(var));
		}

		pos_ = start;
		if(env_.has_function(name)){
			fail("function '" + std::string(name) + "' must be called with '(...)'");
		}
		fail("undefined name '" + std::string(name) + "'");
	}

	// After the closing ')': checks the argument count.
	NodePtr make_call(std::shared_ptr<const Callable> fn, std::string_view name, std::size_t name_pos, std::vector<NodePtr> args) {
		if(fn->arity() != kVariadic && static_cast<std::size_t>(fn->arity()) != args.size()){
			pos_ = name_pos;
			fail("function '" + std::string(name) + "' takes " + number_text(static_cast<std::size_t>(fn->arity())) +
			     " argument(s) but " + number_text(args.size()) + " were given");
		}
		return std::make_unique<CallNode>(std::move(fn), std::move(args));
	}

	const Environment &env_;
	std::string_view text_;
	std::span<const std::string> params_;
	std::size_t pos_ = 0;
};

// ---------------------------------------------------------------------------
// Evaluation (no recursion)
// ---------------------------------------------------------------------------
//
// A tree is flattened once into a Program: its nodes in post-order (operands
// before their operator, arguments left to right before the call), run on a
// value stack. Every operand and argument is therefore evaluated exactly once,
// left to right, before the operator or function is applied. A call of a
// user-defined function jumps into the function's own Program; its arguments
// stay on the value stack as the frame of the body, and the place to return to
// is kept in an explicit stack, so nothing recurses.

#if defined(_MSC_VER)
#	define MATH_EXPR_NOINLINE __declspec(noinline)
#else
#	define MATH_EXPR_NOINLINE __attribute__((noinline))
#endif

namespace detail {

namespace {

// A stack for run_program(): the first N elements live in its frame (no
// allocation for typical expressions), more go to the heap. Only grow() is out
// of line, so the hot path stays small.
template <class T, std::size_t N>
struct EvalStack {
	T local[N];
	T *data = local;
	std::size_t size = 0;
	std::size_t capacity = N;
	std::vector<T> heap;

	EvalStack() noexcept = default;
	EvalStack(const EvalStack &) = delete;
	EvalStack &operator=(const EvalStack &) = delete;

	void push(const T &value) {
		if(size == capacity){
			grow(1);
		}
		data[size++] = value;
	}
	// Makes room for `n` more elements, so that push_unchecked() may be used.
	void reserve_more(std::size_t n) {
		if(capacity - size < n){
			grow(n);
		}
	}
	void push_unchecked(const T &value) noexcept { data[size++] = value; }

	MATH_EXPR_NOINLINE void grow(std::size_t n) {
		std::vector<T> bigger((std::max)(capacity * 2, size + n));
		std::copy(data, data + size, bigger.begin());
		heap.swap(bigger);
		data = heap.data();
		capacity = heap.size();
	}
};

} // namespace

Program::Program(const Node &root) {
	// Post-order walk with an explicit stack.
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
		Instr in{};
		switch(n.kind()){
		case Node::Kind::kNumber:
			in.op = Instr::Op::kNumber;
			in.value = static_cast<const NumberNode &>(n).value();
			code.push_back(in);
			continue;
		case Node::Kind::kParam:
			in.op = Instr::Op::kParam;
			in.index = static_cast<const ParamNode &>(n).index();
			code.push_back(in);
			continue;
		case Node::Kind::kVariable:
			in.op = Instr::Op::kVariable;
			in.variable = static_cast<const VariableNode &>(n).variable().get();
			code.push_back(in);
			continue;
		default:
			break;
		}

		if(!v.children_done){
			// Children are pushed last-first, so they are emitted first-first.
			stack.push_back({&n, true});
			switch(n.kind()){
			case Node::Kind::kNegate:
			case Node::Kind::kFactorial:
				stack.push_back({&static_cast<const UnaryNode &>(n).operand(), false});
				break;
			case Node::Kind::kCall: {
				const auto &args = static_cast<const CallNode &>(n).args();
				for(std::size_t i = args.size(); i-- > 0;){
					stack.push_back({args[i].get(), false});
				}
				break;
			}
			default: {
				const auto &b = static_cast<const BinaryNode &>(n);
				stack.push_back({&b.rhs(), false});
				stack.push_back({&b.lhs(), false});
				break;
			}
			}
			continue;
		}

		switch(n.kind()){
		case Node::Kind::kNegate:    in.op = Instr::Op::kNegate; break;
		case Node::Kind::kFactorial: in.op = Instr::Op::kFactorial; break;
		case Node::Kind::kAdd:       in.op = Instr::Op::kAdd; break;
		case Node::Kind::kSub:       in.op = Instr::Op::kSub; break;
		case Node::Kind::kMul:       in.op = Instr::Op::kMul; break;
		case Node::Kind::kDiv:       in.op = Instr::Op::kDiv; break;
		default: {
			const auto &call = static_cast<const CallNode &>(n);
			const Callable &fn = *call.callee();
			in.count = static_cast<std::uint32_t>(call.args().size());
			if(fn.body() != nullptr){
				in.op = Instr::Op::kCallUser;
				in.user = &static_cast<const UserCallable &>(fn).program();
			}else{
				in.op = Instr::Op::kCallNative;
				in.native = &fn;
			}
			break;
		}
		}
		code.push_back(in);
	}

	// Most values this program has on the stack at once (not counting the
	// functions it calls, which make room for their own).
	std::size_t height = 0;
	for(const Instr &in : code){
		switch(in.op){
		case Instr::Op::kNumber:
		case Instr::Op::kParam:
		case Instr::Op::kVariable:
			height++;
			break;
		case Instr::Op::kAdd:
		case Instr::Op::kSub:
		case Instr::Op::kMul:
		case Instr::Op::kDiv:
			height--;
			break;
		case Instr::Op::kCallNative:
		case Instr::Op::kCallUser:
			height = height - in.count + 1;
			break;
		default:
			break;
		}
		depth = (std::max)(depth, height);
	}
}

double run_program(const Program &program, const double *frame) {
	// frame_base == kOuterFrame: parameters are read from `frame` (the caller's).
	constexpr std::size_t kOuterFrame = static_cast<std::size_t>(-1);
	struct Return {
		const Instr *pc;
		const Instr *end;
		std::size_t frame_base;
	};

	EvalStack<double, 32> values;
	EvalStack<Return, 8> returns;
	const Instr *pc = program.code.data();
	const Instr *end = pc + program.code.size();
	std::size_t frame_base = kOuterFrame;
	values.reserve_more(program.depth);

	for(;;){
		while(pc != end){
			const Instr &in = *pc++;
			switch(in.op){
			case Instr::Op::kNumber:
				values.push_unchecked(in.value);
				break;
			case Instr::Op::kParam:
				values.push_unchecked(frame_base == kOuterFrame ? frame[in.index] : values.data[frame_base + in.index]);
				break;
			case Instr::Op::kVariable:
				values.push_unchecked(in.variable->get());
				break;
			case Instr::Op::kNegate:
				values.data[values.size - 1] = -values.data[values.size - 1];
				break;
			case Instr::Op::kFactorial:
				values.data[values.size - 1] = factorial(values.data[values.size - 1]);
				break;
			case Instr::Op::kAdd:
				values.size--;
				values.data[values.size - 1] = values.data[values.size - 1] + values.data[values.size];
				break;
			case Instr::Op::kSub:
				values.size--;
				values.data[values.size - 1] = values.data[values.size - 1] - values.data[values.size];
				break;
			case Instr::Op::kMul:
				values.size--;
				values.data[values.size - 1] = values.data[values.size - 1] * values.data[values.size];
				break;
			case Instr::Op::kDiv:
				values.size--;
				values.data[values.size - 1] = values.data[values.size - 1] / values.data[values.size];
				break;
			case Instr::Op::kCallNative: {
				const std::size_t first = values.size - in.count;
				const double result = in.native->call(Args(std::span<const double>(values.data + first, in.count)));
				values.size = first;
				values.push_unchecked(result);
				break;
			}
			case Instr::Op::kCallUser:
				// The arguments become the frame of the body; continue there.
				returns.push({pc, end, frame_base});
				frame_base = values.size - in.count;
				pc = in.user->code.data();
				end = pc + in.user->code.size();
				values.reserve_more(in.user->depth);
				break;
			}
		}
		if(returns.size == 0){
			return values.data[0];
		}
		// End of a user-defined function's body: replace its frame by the result.
		const Return r = returns.data[--returns.size];
		const double result = values.data[values.size - 1];
		values.size = frame_base;
		values.push_unchecked(result);
		pc = r.pc;
		end = r.end;
		frame_base = r.frame_base;
	}
}

} // namespace detail

double Node::eval(const double *frame) const {
	switch(kind()){
	case Kind::kNumber:
		return static_cast<const NumberNode *>(this)->value();
	case Kind::kParam:
		return frame[static_cast<const ParamNode *>(this)->index()];
	case Kind::kVariable:
		return static_cast<const VariableNode *>(this)->variable()->get();
	default:
		return detail::run_program(detail::Program(*this), frame);
	}
}

// ---------------------------------------------------------------------------
// Expression
// ---------------------------------------------------------------------------

Expression::Expression(std::shared_ptr<const Node> root)
	: root_(std::move(root)), program_(std::make_shared<const detail::Program>(*root_)) {}

double Expression::evaluate() const {
	if(!root_){
		throw Error("evaluating an empty Expression");
	}
	return detail::run_program(*program_, nullptr);
}

// ---------------------------------------------------------------------------
// Environment
// ---------------------------------------------------------------------------

Environment::Environment(unsigned flags) {
	if(flags & kCommonFunctions){
		register_common_functions();
	}
	if(flags & kCommonConstants){
		register_constant("e", std::numbers::e);
		register_constant("pi", std::numbers::pi);
		register_constant("phi", std::numbers::phi);
	}
}

Environment::~Environment() = default;
Environment::Environment(Environment &&) noexcept = default;
Environment &Environment::operator=(Environment &&) noexcept = default;

void Environment::add_variable(const std::string &name, std::shared_ptr<const Variable> var) {
	if(!is_identifier(name)){
		throw Error("invalid variable name '" + name + "'");
	}
	if(!variables_.try_emplace(name, std::move(var)).second){
		throw Error("variable '" + name + "' is already registered");
	}
}

void Environment::register_constant(const std::string &name, double value) {
	add_variable(name, std::make_shared<const detail::ConstantVariable>(value));
}

void Environment::bind_variable(const std::string &name, const double *address) {
	if(address == nullptr){
		throw Error("variable '" + name + "' is bound to a null address");
	}
	add_variable(name, std::make_shared<const detail::BoundVariable>(address));
}

bool Environment::unregister_variable(std::string_view name) {
	auto it = variables_.find(name);
	if(it == variables_.end()){
		return false;
	}
	variables_.erase(it);
	return true;
}

bool Environment::has_variable(std::string_view name) const {
	return variables_.find(name) != variables_.end();
}

void Environment::add_function(const std::string &name, int arity, std::shared_ptr<const Callable> fn) {
	if(!is_identifier(name) && !is_operator_name(name)){
		throw Error("invalid function name '" + name + "'");
	}
	if(arity < kVariadic || arity > kMaxArguments){
		throw Error("invalid arity for function '" + name + "'");
	}
	if(!functions_.try_emplace(name, std::move(fn)).second){
		throw Error("function '" + name + "' is already registered");
	}
}

bool Environment::unregister_function(std::string_view name) {
	auto it = functions_.find(name);
	if(it == functions_.end()){
		return false;
	}
	functions_.erase(it);
	return true;
}

bool Environment::has_function(std::string_view name) const {
	return functions_.find(name) != functions_.end();
}

void Environment::create_function(const std::string &name, const std::vector<std::string> &params, std::string_view body) {
	if(!is_identifier(name)){
		throw Error("invalid function name '" + name + "'");
	}
	if(has_function(name)){
		throw Error("function '" + name + "' is already registered");
	}
	if(params.size() > static_cast<std::size_t>(kMaxArguments)){
		throw Error("too many parameters in function '" + name + "'");
	}
	for(std::size_t i = 0; i < params.size(); i++){
		if(!is_identifier(params[i])){
			throw Error("invalid parameter name '" + params[i] + "' in function '" + name + "'");
		}
		for(std::size_t j = 0; j < i; j++){
			if(params[i] == params[j]){
				throw Error("duplicate parameter '" + params[i] + "' in function '" + name + "'");
			}
		}
	}

	const int arity = static_cast<int>(params.size());
	NodePtr root = Parser(*this, body, params).parse();
	add_function(name, arity, std::make_shared<const UserCallable>(arity, std::move(root)));
}

Expression Environment::compile(std::string_view text) const {
	return Expression(Parser(*this, text, {}).parse());
}

double Environment::invoke(std::string_view name, std::span<const double> args) const {
	auto fn = find_function(name);
	if(!fn){
		throw Error("undefined function '" + std::string(name) + "'");
	}
	if(fn->arity() != kVariadic && static_cast<std::size_t>(fn->arity()) != args.size()){
		throw Error("function '" + std::string(name) + "' takes " + number_text(static_cast<std::size_t>(fn->arity())) +
		            " argument(s) but " + number_text(args.size()) + " were given");
	}

	return fn->call(Args(args));
}

std::shared_ptr<const Callable> Environment::find_function(std::string_view name) const {
	auto it = functions_.find(name);
	return it != functions_.end() ? it->second : nullptr;
}

std::shared_ptr<const Variable> Environment::find_variable(std::string_view name) const {
	auto it = variables_.find(name);
	return it != variables_.end() ? it->second : nullptr;
}

// ---------------------------------------------------------------------------
// Default JIT thunks (go through the vtable)
// ---------------------------------------------------------------------------

namespace {

double generic_callable_thunk(const Callable *self, const double *args, std::size_t count) noexcept {
	try {
		return self->call(Args(std::span<const double>(args, count)));
	} catch(...){
		detail::capture_jit_exception();
		return std::numeric_limits<double>::quiet_NaN();
	}
}

double generic_variable_thunk(const Variable *self) noexcept {
	try {
		return self->get();
	} catch(...){
		detail::capture_jit_exception();
		return std::numeric_limits<double>::quiet_NaN();
	}
}

} // namespace

Callable::JitThunk Callable::jit_thunk() const noexcept {
	return &generic_callable_thunk;
}

Variable::JitThunk Variable::jit_thunk() const noexcept {
	return &generic_variable_thunk;
}

// ---------------------------------------------------------------------------
// Builtins
// ---------------------------------------------------------------------------

// `f` is a captureless noexcept lambda. For the interpreter it is stored as its
// own (empty) closure type, so the math call inside NativeCallable is direct and
// inlinable. For the JIT, `+f` (the plain function pointer) is handed over so
// generated code can call it with the arguments in registers.
template <std::size_t N, class F>
void Environment::add_builtin(const char *name, F f, Intrinsic intrinsic) {
	auto wrapper = [f](const Args &a) { return detail::call_with_values(f, a, std::make_index_sequence<N>{}); };
	const RawFunction direct = reinterpret_cast<RawFunction>(+f);
	add_function(name, static_cast<int>(N),
		std::make_shared<const detail::NativeCallable<decltype(wrapper)>>(static_cast<int>(N), wrapper, direct, intrinsic));
}

void Environment::register_common_functions() {
	add_builtin<1>("log",   [](double x) noexcept { return std::log(x); });
	add_builtin<1>("log2",  [](double x) noexcept { return std::log2(x); });
	add_builtin<1>("log10", [](double x) noexcept { return std::log10(x); });
	add_builtin<1>("exp",   [](double x) noexcept { return std::exp(x); });
	add_builtin<1>("sin",   [](double x) noexcept { return std::sin(x); });
	add_builtin<1>("cos",   [](double x) noexcept { return std::cos(x); });
	add_builtin<1>("tan",   [](double x) noexcept { return std::tan(x); });
	add_builtin<1>("asin",  [](double x) noexcept { return std::asin(x); });
	add_builtin<1>("acos",  [](double x) noexcept { return std::acos(x); });
	add_builtin<1>("atan",  [](double x) noexcept { return std::atan(x); });
	add_builtin<1>("abs",   [](double x) noexcept { return std::fabs(x); }, Intrinsic::kAbs);
	add_builtin<1>("sqrt",  [](double x) noexcept { return std::sqrt(x); }, Intrinsic::kSqrt);
	add_builtin<1>("frac",  [](double x) noexcept { return x - std::floor(x); }, Intrinsic::kFrac);
	add_builtin<1>("floor", [](double x) noexcept { return std::floor(x); }, Intrinsic::kFloor);

	add_builtin<2>("pow", [](double x, double y) noexcept { return std::pow(x, y); });
	add_builtin<2>("min", [](double x, double y) noexcept { return std::fmin(x, y); });
	add_builtin<2>("max", [](double x, double y) noexcept { return std::fmax(x, y); });

	add_builtin<2>(kPowerOperator,  [](double x, double y) noexcept { return std::pow(x, y); });
	add_builtin<2>(kModuloOperator, [](double x, double y) noexcept { return std::fmod(x, y); });
}

} // namespace math_expr
