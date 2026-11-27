#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "math_expr.hpp"

using math_expr::Args;
using math_expr::Environment;
using math_expr::Error;
using math_expr::Expression;
using math_expr::JitExpression;

namespace {

bool g_use_jit = false;
double g_t = 0.0; // bound to the variable `t`

double lerp3(double a, double b, double t) {
	return a + (b - a) * t;
}

// noexcept + all-double signature: JIT code calls this directly with xmm registers.
double nlerp3(double a, double b, double t) noexcept {
	return a + (b - a) * t;
}

double sum_all(const Args &a) {
	double s = 0.0;
	for(std::size_t i = 0; i < a.size(); i++){
		s += a[i];
	}
	return s;
}

bool same_bits(double a, double b) {
	if(std::isnan(a) && std::isnan(b)){
		return true;
	}
	std::uint64_t x, y;
	std::memcpy(&x, &a, sizeof x);
	std::memcpy(&y, &b, sizeof y);
	return x == y;
}

void test(const Environment &env, std::string_view expr) {
	const int len = static_cast<int>(expr.size());
	try {
		const Expression e = env.compile(expr);
		const double interp = e.evaluate();
		if(!g_use_jit){
			std::printf("%.*s result is %.16lf\n", len, expr.data(), interp);
			return;
		}
		const double jit = e.compile_jit().evaluate();
		std::printf("%.*s result is %.16lf\n", len, expr.data(), jit);
		if(!same_bits(interp, jit)){
			std::printf("  !! JIT mismatch: interpreter gives %.17g\n", interp);
		}
	} catch(const Error &e){
		std::printf("%.*s -> error: %s\n", len, expr.data(), e.what());
	}
}

// Taylor-series sin/cos/tan built entirely from user-defined functions
// (was the `if(0)` block in the original main.cpp). Run with --trig.
void define_trig(Environment &env) {
	env.create_function("dot_v2", {"x0", "y0", "x1", "y1"}, "x0 * x1 + y0 * y1");
	env.create_function("pi_tweak", {"x"}, "frac(x / (pi * 2.0) + 0.5) * pi * 2.0 - pi");
	env.create_function("h", {"x"}, "1.0 / (pow(2.0, x) * x!)");

	env.create_function("_helper_x", {"x", "y"}, "x * y");
	for(int i = 2; i <= 18; i++){
		const int k = 2 * i - 3;
		const char sign = (i % 2 == 0) ? '+' : '-';
		env.create_function("_helper_x_" + std::to_string(i), {"x", "y"},
			(i == 2 ? std::string("_helper_x") : "_helper_x_" + std::to_string(i - 1)) +
			"(x * pow(y, 2.0) " + sign + " h(" + std::to_string(k) + ".0), y)");
	}
	env.create_function("_helper_x_19", {"x", "y"}, "_helper_x_18(-h(35.0), y)");
	env.create_function("helper_0_x", {"y"}, "_helper_x_19(0, y)");

	env.create_function("_helper_y_2", {"x", "y"}, "x * pow(y, 2.0) + h(0.0)");
	for(int i = 3; i <= 19; i++){
		const int k = 2 * (i - 2);
		const char sign = (i % 2 == 0) ? '+' : '-';
		env.create_function("_helper_y_" + std::to_string(i), {"x", "y"},
			"_helper_y_" + std::to_string(i - 1) + "(x * pow(y, 2.0) " + sign + " h(" + std::to_string(k) + ".0), y)");
	}
	env.create_function("_helper_y_20", {"x", "y"}, "_helper_y_19(h(36.0), y)");
	env.create_function("helper_0_y_sin", {"y"}, "_helper_y_20(0, y)");

	env.create_function("_my_sin", {"x", "y"}, "helper_0_x(y) * helper_0_y_sin(y) * 2.0");
	env.create_function("my_sin", {"x"}, "_my_sin(x, pi_tweak(x))");
	env.create_function("my_cos", {"x"}, "1.0 - pow(helper_0_x(pi_tweak(x)), 2.0) * 2.0");
	env.create_function("my_tan", {"x"}, "my_sin(x) / my_cos(x)");
}

void trig_test(Environment &env) {
	const struct { const char *name; double (*ref)(double); } cases[] = {
		{"my_sin", [](double v) { return std::sin(v); }},
		{"my_cos", [](double v) { return std::cos(v); }},
		{"my_tan", [](double v) { return std::tan(v); }},
	};
	for(const auto &c : cases){
		const JitExpression jit = env.compile_jit(std::string(c.name) + "(t)");
		for(int i = 0; i < 32; i++){
			const double v = i;
			g_t = v;
			const double result = g_use_jit ? jit.evaluate() : env.invoke(c.name, {v});
			const double diff = result - c.ref(v);
			if(diff != 0.0){
				std::printf("invoke: %s(%lf) %.20lf\n", c.name, v, diff);
			}
		}
	}
}

void setup_demo_env(Environment &env) {
	env.register_variable("x", [] { return 2.4; });
	env.bind_variable("t", &g_t);

	env.register_function("some_num", 0, [](const Args &) { return 2.0; });
	env.register_function("some_num2", 6, [](const Args &a) {
		return a[0] + a[1] * a[2] - a[3] / a[4] + a[5];
	});

	// Compile-time function pointers: wrapped in a lambda, called directly.
	env.register_function<&lerp3>("lerp");                           // arity 3 from the signature
	env.register_function<&nlerp3>("nlerp");                         // noexcept: direct call from JIT code
	env.register_function<&sum_all>("sum", math_expr::kVariadic);

	(void)env.invoke("pow", {2.0, 4.0});

	env.create_function("test_func", {"arg0", "arg1"}, "arg0 * 2.0 + arg1");
	env.create_function("big_test", {"x"}, "(((sin(log(sqrt((x + 1) * (x - 2) + (log(x + sqrt(x))) / (cos(x + 3) + 4)))) + (tan((x + log(x + 1) * sin(x / 2))) * (x + 2) / (x - 3 + sqrt(x)))) - (log(sqrt((x + 4) / (x * x + cos(x)))) + sin(log(x + tan(x / (x + sin(x + 5))))))) * ((x + 1) * (x - 1) + sqrt((x + 2) * (x + 3) / log(x + 6))) - (cos((x + sin(x * log(x)))) / (1 + tan(sqrt(x + 7)))))");
	env.create_function("big_test2", {"x"}, "big_test(x) + sqrt(x * 2)");

	env.create_function("rei_test", {"x"}, "pow(x, log(x))");
	env.create_function("rei_test2", {"x"}, "pow(e,x)-x!");
	env.create_function("rei_test3", {"x"}, "x!");
}

void run_demo(const Environment &env) {
	test(env, "1");
	test(env, "10!");

	test(env, "big_test(0)");
	test(env, "big_test(1)");
	test(env, "big_test(2)");
	test(env, "big_test(3)");
	test(env, "big_test(4)");
	test(env, "big_test(5)");
	test(env, "test_func(pi, 1.0 / e) + max(x, pi)");

	test(env, "-(    (sin(x + log(x + 1)) + sqrt(tan(x / (x + sqrt(x))) + 1)) *    (log(x * x + cos(x - 1)) - sin(sqrt(x + 2))) +    (exp(x / 3) / (log10(x + 4) + acos(1 / (x + 2)))) -    (pow(tan(sin(x)),2) / (1 + sqrt(x)))) * 7.5");

	test(env, "some_num2(1 + 2 * -3 - 4 / 5, -(2), (3 + pow(1 - 2, 4)), -4, (5 + 7), 6)");
	test(env, "(x + 1) - sin(pi) + pow(2, 8) + (1)");
	test(env, "pow(-2.2, 3.4)");
	test(env, "e");
	test(env, "(1 + sqrt(5)) / 2");
}

// Compares the JIT with the interpreter bit for bit over many inputs.
int self_test(Environment &env) {
	define_trig(env);
	env.register_function("boom", 1, [](const Args &a) -> double {
		if(a[0] < 0.0){
			throw std::runtime_error("boom: negative argument");
		}
		return a[0];
	});

	const char *exprs[] = {
		"t", "-t", "t + 1", "1 - t", "t * t * t - 2 * t + 1", "t / 3", "3 / t", "-(t - t)",
		"t!", "-t!", "(t * 0.5)!", "10!", "170!", "171!", "3.5!", "-(2)!",
		"sqrt(t)", "abs(t)", "floor(t)", "frac(t)", "sqrt(abs(t)) + floor(t * 2.5) - frac(-t)",
		"sin(t) * cos(t) + pow(t, 2) - max(t, 1) + min(t, -1)",
		"sin(t) - cos(t)", "t - sin(t)", "2 / sin(t)", "sin(t) / 2", "(t + 1) / (sin(t) + 2)",
		"pi * 2 + sqrt(2) - abs(-3) + floor(2.5) + frac(-1.25)", "pow(2, 10)",
		"t*(t+(t*(t+(t*(t+(t*(t+(t*(t+(t*(t+(t*(t+1)))))))))))))",
		"t+(t*(t+(t*(t+frac(t*1.5)))))", "t+(t*(t+(t*(t+(t*frac(t*1.5))))))",
		"big_test(t)", "big_test2(t)", "test_func(t, test_func(t, 1))", "test_func(test_func(1,2), test_func(3,4))",
		"lerp(t, 2*t, 0.25)", "nlerp(t, 2*t, 0.25)", "nlerp(sin(t), t, cos(t))", "sum(t, 1, 2, t*t)", "sum()",
		"some_num()", "some_num2(t, 1, 2, 3, 4, 5)", "x + t", "x * x - t",
		"rei_test(t) + rei_test2(t) + rei_test3(t)", "my_sin(t)", "my_cos(t)", "my_tan(t)",
		"-(    (sin(t + log(t + 1)) + sqrt(tan(t / (t + sqrt(t))) + 1)) *    (log(t * t + cos(t - 1)) - sin(sqrt(t + 2))) +    (exp(t / 3) / (log10(t + 4) + acos(1 / (t + 2)))) -    (pow(tan(sin(t)),2) / (1 + sqrt(t)))) * 7.5",
	};
	const double inputs[] = {-3.5, -1.0, -0.0, 0.0, 0.5, 1.0, 2.4, 3.0, 7.25, 100.0, 1e-300, 1e300};

	int checked = 0;
	int failed = 0;
	for(const char *text : exprs){
		const Expression e = env.compile(text);
		const JitExpression j = e.compile_jit();
		for(double v : inputs){
			g_t = v;
			const double a = e.evaluate();
			const double b = j.evaluate();
			checked++;
			if(!same_bits(a, b)){
				failed++;
				std::printf("MISMATCH %s @ t=%g: interpreter %.17g, jit %.17g\n", text, v, a, b);
			}
		}
	}

	// Operands are evaluated left to right by both back ends, even when only the
	// right one makes a call that changes a variable the left one reads.
	env.register_function("bump", 0, [](const Args &) { g_t += 1.0; return g_t; });
	const char *ordered[] = {
		"t + bump()", "t - bump()", "t * 3 / bump()", "(t + 1) - bump()", "bump() - t", "sum(t, bump(), t)",
		"nlerp(t, bump(), t)", "test_func(t, bump())", "-t + bump() * t",
	};
	for(const char *text : ordered){
		const Expression e = env.compile(text);
		const JitExpression j = e.compile_jit();
		g_t = 1.5;
		const double a = e.evaluate();
		const double ta = g_t;
		g_t = 1.5;
		const double b = j.evaluate();
		checked++;
		if(!same_bits(a, b) || !same_bits(ta, g_t)){
			failed++;
			std::printf("ORDER MISMATCH %s: interpreter %.17g, jit %.17g\n", text, a, b);
		}
	}

	// Long and deeply nested expressions (nothing recurses per level).
	{
		auto repeat = [](const std::string &s, int n) {
			std::string r;
			for(int i = 0; i < n; i++){
				r += s;
			}
			return r;
		};
		const std::string deep[] = {
			"t" + repeat("+t", 100000),
			repeat("(", 100000) + "t" + repeat(")", 100000),
			"t" + repeat("^1", 100000),
			repeat("-", 100000) + "t",
			repeat("sqrt(", 100000) + "t" + repeat(")", 100000),
		};
		g_t = 2.0;
		for(const std::string &text : deep){
			const Expression e = env.compile(text);
			const double a = e.evaluate();
			double b = a;
			try {
				b = e.compile_jit().evaluate();
			} catch(const Error &){
				// a frame over the JIT's limit is reported, not run
			}
			checked++;
			if(!same_bits(a, b)){
				failed++;
				std::printf("DEEP MISMATCH (length %zu): interpreter %.17g, jit %.17g\n", text.size(), a, b);
			}
		}
	}

	// A call takes at most kMaxArguments arguments.
	{
		std::string args = "1";
		for(int i = 1; i < math_expr::kMaxArguments; i++){
			args += ",1";
		}
		bool ok = env.evaluate("sum(" + args + ")") == math_expr::kMaxArguments;
		try {
			(void)env.compile("sum(" + args + ",1)");
			ok = false;
		} catch(const Error &){
		}
		checked++;
		if(!ok){
			failed++;
			std::printf("argument limit test failed\n");
		}
	}

	// Exceptions from native code surface from JitExpression::evaluate().
	const JitExpression j = env.compile_jit("boom(t) + 1");
	g_t = -1.0;
	bool threw = false;
	try {
		(void)j.evaluate();
	} catch(const std::runtime_error &e){
		threw = std::strcmp(e.what(), "boom: negative argument") == 0;
	}
	g_t = 1.0;
	const bool recovered = j.evaluate() == 2.0;
	if(!threw || !recovered){
		failed++;
		std::printf("exception test failed (threw=%d recovered=%d)\n", threw, recovered);
	}

	std::printf("self-test: %d comparisons, exception propagation %s, %d failure(s)\n",
	            checked, (threw && recovered) ? "ok" : "FAILED", failed);
	return failed == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}

void bench(const Environment &env) {
	const struct { const char *text; int iterations; } cases[] = {
		{"t * t * t - 2 * t + 1", 20'000'000},
		{"sqrt(t*t + 1) * abs(t - 3) + floor(t) - frac(t)", 20'000'000},
		{"sin(t) * cos(t) + pow(t, 2)", 5'000'000},
		{"test_func(t, 1) + test_func(t, 2)", 10'000'000},
		{"big_test(t)", 1'000'000},
	};

	std::printf("%-50s %12s %12s %8s %8s\n", "expression", "interp ns", "jit ns", "speedup", "code B");
	for(const auto &c : cases){
		const Expression e = env.compile(c.text);
		const JitExpression j = e.compile_jit();

		auto run = [&](auto &&eval) {
			double sum = 0.0;
			const auto start = std::chrono::steady_clock::now();
			for(int i = 0; i < c.iterations; i++){
				g_t = 0.5 + i * 1e-6;
				sum += eval();
			}
			const auto ns = std::chrono::duration<double, std::nano>(std::chrono::steady_clock::now() - start).count();
			return std::pair{ns / c.iterations, sum};
		};

		const auto [ti, si] = run([&] { return e.evaluate(); });
		const auto [tj, sj] = run([&] { return j.evaluate(); });
		std::printf("%-50s %12.2f %12.2f %7.1fx %8zu%s\n", c.text, ti, tj, ti / tj, j.code_size(),
		            same_bits(si, sj) ? "" : "  (checksum differs!)");
	}
}

} // namespace

// Usage:
//   math_expr_demo                 run the built-in demo (interpreter)
//   math_expr_demo --jit           run it with the JIT (and check against the interpreter)
//   math_expr_demo --trig          also run the Taylor-series trig check
//   math_expr_demo --selftest      compare JIT and interpreter bit for bit
//   math_expr_demo --bench         interpreter vs JIT timing
//   math_expr_demo "expr" ...      evaluate the given expressions in the demo environment
int main(int argc, char *argv[]) {
	std::vector<std::string_view> exprs;
	bool with_trig = false;
	bool run_self_test = false;
	bool run_bench = false;
	for(int i = 1; i < argc; i++){
		const std::string_view arg = argv[i];
		if(arg == "--trig"){
			with_trig = true;
		}else if(arg == "--jit"){
			g_use_jit = true;
		}else if(arg == "--selftest"){
			run_self_test = true;
		}else if(arg == "--bench"){
			run_bench = true;
		}else{
			exprs.push_back(arg);
		}
	}

	try {
		Environment env(Environment::kAll);
		setup_demo_env(env);

		if(g_use_jit || run_self_test || run_bench){
			if(!Environment::jit_supported()){
				std::fprintf(stderr, "the JIT is not supported on this platform\n");
				return EXIT_FAILURE;
			}
		}

		if(run_self_test){
			return self_test(env);
		}
		if(run_bench){
			bench(env);
			return EXIT_SUCCESS;
		}

		if(with_trig){
			define_trig(env);
			trig_test(env);
		}

		if(exprs.empty()){
			run_demo(env);
		}else{
			for(auto e : exprs){
				test(env, e);
			}
		}
	} catch(const Error &e){
		std::fprintf(stderr, "error: %s\n", e.what());
		return EXIT_FAILURE;
	}

	return EXIT_SUCCESS;
}
