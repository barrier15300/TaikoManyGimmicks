// Internal: concrete expression tree nodes, shared by the parser
// (math_expr.cpp) and the JIT (math_expr_jit.cpp). Not part of the public API.

#pragma once

#include "math_expr.hpp"

#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace math_expr::detail {

// x! = Gamma(x + 1); exact for non-negative integers up to 170.
double factorial(double x) noexcept;

// Nodes are plain data. The interpreter runs a flattened copy of the tree
// (Program, below) and the JIT walks the tree with explicit stacks, so neither
// recurses per level.
//
// Destroying a node does not recurse either: the destructor of a node with
// children hands them to destroy_subtrees(), which takes the tree apart with a
// work list (a deep `1+1+...` would otherwise chain one destructor per term).

// Destroys the trees in `pending` without recursion (empties `pending`).
void destroy_subtrees(std::vector<NodePtr> &pending) noexcept;
// Moves `child` to `pending` if it has children of its own (leaves are left
// alone: destroying them cannot recurse). Leaves `child` in place if memory
// runs out, so it is then destroyed the ordinary way.
void defer_subtree(NodePtr &child, std::vector<NodePtr> &pending) noexcept;
// Moves the children of `node` to `pending` (with defer_subtree).
void defer_children(Node &node, std::vector<NodePtr> &pending) noexcept;

class NumberNode final : public Node {
public:
	explicit NumberNode(double value) noexcept : Node(Kind::kNumber), value_(value) {}
	double value() const noexcept { return value_; }

private:
	double value_;
};

class ParamNode final : public Node {
public:
	explicit ParamNode(std::size_t index) noexcept : Node(Kind::kParam), index_(index) {}
	std::size_t index() const noexcept { return index_; }

private:
	std::size_t index_;
};

class VariableNode final : public Node {
public:
	explicit VariableNode(std::shared_ptr<const Variable> var) noexcept : Node(Kind::kVariable), var_(std::move(var)) {}
	const std::shared_ptr<const Variable> &variable() const noexcept { return var_; }

private:
	std::shared_ptr<const Variable> var_;
};

// kNegate or kFactorial.
class UnaryNode final : public Node {
public:
	UnaryNode(Kind kind, NodePtr operand) noexcept : Node(kind), operand_(std::move(operand)) {}
	~UnaryNode() override;
	const Node &operand() const noexcept { return *operand_; }

private:
	friend void defer_children(Node &node, std::vector<NodePtr> &pending) noexcept;
	NodePtr operand_;
};

// kAdd, kSub, kMul or kDiv (built-in arithmetic).
class BinaryNode final : public Node {
public:
	BinaryNode(Kind kind, NodePtr lhs, NodePtr rhs) noexcept : Node(kind), lhs_(std::move(lhs)), rhs_(std::move(rhs)) {}
	~BinaryNode() override;
	const Node &lhs() const noexcept { return *lhs_; }
	const Node &rhs() const noexcept { return *rhs_; }

private:
	friend void defer_children(Node &node, std::vector<NodePtr> &pending) noexcept;
	NodePtr lhs_;
	NodePtr rhs_;
};

class CallNode final : public Node {
public:
	CallNode(std::shared_ptr<const Callable> fn, std::vector<NodePtr> args) noexcept
		: Node(Kind::kCall), fn_(std::move(fn)), args_(std::move(args)) {}
	~CallNode() override;

	const std::shared_ptr<const Callable> &callee() const noexcept { return fn_; }
	const std::vector<NodePtr> &args() const noexcept { return args_; }

private:
	friend void defer_children(Node &node, std::vector<NodePtr> &pending) noexcept;
	std::shared_ptr<const Callable> fn_;
	std::vector<NodePtr> args_;
};

// --- Interpreter ---

struct Program;

// One step of a Program.
struct Instr {
	enum class Op : unsigned char { kNumber, kParam, kVariable, kNegate, kFactorial, kAdd, kSub, kMul, kDiv, kCallNative, kCallUser };
	Op op;
	std::uint32_t count; // calls: number of arguments (taken from the top of the value stack)
	union {
		double value;              // kNumber
		std::size_t index;         // kParam
		const Variable *variable;  // kVariable
		const Callable *native;    // kCallNative
		const Program *user;       // kCallUser: the body of a user-defined function
	};
};

// A tree flattened for the interpreter (operands before their operator).
// Refers to the variables and functions of the tree it was made from, so it
// must not outlive that tree.
struct Program {
	explicit Program(const Node &root);
	std::vector<Instr> code;
	std::size_t depth = 0; // most values on the stack at once (see run_program)
};

// Runs `program`; its parameters are read from `frame`.
double run_program(const Program &program, const double *frame);

// Function defined by an expression. Each call evaluates the body with a
// fresh frame holding the argument values, so nested calls such as
// f(x, f(1, 2)) are safe. The interpreter does not go through call(): it
// runs the body's Program in the same loop (see run_program), so calls of
// user-defined functions do not recurse either.
class UserCallable final : public Callable {
public:
	UserCallable(int arity, NodePtr body) : Callable(arity), body_(std::move(body)), program_(*body_) {}

	double call(const Args &args) const override {
		constexpr std::size_t kInline = 16;
		const std::size_t n = args.size();
		if(n <= kInline){
			std::array<double, kInline> frame;
			for(std::size_t i = 0; i < n; i++){
				frame[i] = args[i];
			}
			return run_program(program_, frame.data());
		}

		std::vector<double> frame(n);
		for(std::size_t i = 0; i < n; i++){
			frame[i] = args[i];
		}
		return run_program(program_, frame.data());
	}

	const Node *body() const noexcept override { return body_.get(); }
	const Program &program() const noexcept { return program_; }

private:
	NodePtr body_;
	Program program_;
};

} // namespace math_expr::detail
