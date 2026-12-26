#include "Util/Formula.h"
#include "Util/Localization.h"
#include "Util/NumberParse.h"
#include "Util/Text.h"
#include "math_expr.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <span>
#include <vector>
#include <cstdint>
#include <numbers>
#include <stdexcept>
#include <string_view>

namespace tmg {
namespace {

// 数式の長さと括弧 (関数呼び出しを含む) の深さの上限 (math_expr に移す前の Formula と同じ)
// math_expr はもう再帰しないので深さを制限しなくても落ちないが、移す前と同じ式だけを受け付けるように残しておく
constexpr size_t kMaxLength = 65536;
constexpr int kMaxDepth = 63;
// 自分で定義した関数 (#FUNCTION) の中から関数を呼べる深さと、1 つの式の計算で呼べる回数。
// 後から足したオーバーロードの中身は同じ名前の関数を呼べるので、自分を呼び続ける式・呼ぶたびに倍に増える式で、
// スタックを使い切ったり、計算が終わらなくなったりしないように数える
constexpr int kMaxCallDepth = 64;
constexpr long long kMaxCalls = 1'000'000;

// 自分で定義した関数の呼び出しの数え方 (FormulaScope ごとに 1 つ)
class CallLimit {
public:
	int depth = 0;       // 今の呼び出しの深さ
	long long calls = 0; // いちばん外の呼び出し 1 回の中で、呼んだ回数
};

// 関数の呼び出し 1 回の間だけ、深さを 1 つ増やす
class CallDepth {
public:
	explicit CallDepth(CallLimit& limit) : limit_(limit) { ++limit_.depth; }
	~CallDepth() { --limit_.depth; }
	CallDepth(const CallDepth&) = delete;
	CallDepth& operator=(const CallDepth&) = delete;

private:
	CallLimit& limit_;
};

// 計算の途中で数でない値 (無限大・NaN) が出たらエラーにする (移す前と同じく、最後の値だけでなく 1 つずつ確かめる)
double Checked(double value) {
	if (!std::isfinite(value)) { throw FormulaError(TrKey("計算の途中で値が数でなくなりました (無限大か NaN)")); }
	return value;
}

// % の意味 (移す前と同じ): 右辺が 0 なら 0。それ以外は int に切り捨ててから剰余 (int の範囲外ならエラー)
double LegacyModulo(double lhs, double rhs) {
	if (rhs == 0) { return 0; }
	if (!(lhs >= INT32_MIN && lhs <= INT32_MAX && rhs >= INT32_MIN && rhs <= INT32_MAX) || (int)rhs == 0) {
		throw FormulaError(TrKey("% の値が int の範囲外です"));
	}
	// INT_MIN % -1 は結果 (割り算の商) が int に収まらず、CPU の例外でゲームが落ちるので、ここで止める
	if ((int)lhs == INT32_MIN && (int)rhs == -1) {
		throw FormulaError(TrKey("-2147483648 % -1 は計算できません (int の範囲を超えます)"));
	}
	return (double)((int)lhs % (int)rhs);
}

// 譜面の数式で使える定数・関数 (移す前と同じ。math_expr の共通の関数・定数 (sin・pi など) は入れない)
struct Constant { const char* name; double value; };
constexpr Constant kConstants[] = {
	{ "PI", std::numbers::pi },
	{ "Math.PI", std::numbers::pi },
	{ "E", std::numbers::e },
	{ "Math.E", std::numbers::e },
};
struct Unary { const char* name; double (*fn)(double); };
constexpr Unary kUnary[] = {
	{ "Math.sin", [](double x) { return std::sin(x); } },
	{ "Math.cos", [](double x) { return std::cos(x); } },
	{ "Math.tan", [](double x) { return std::tan(x); } },
	{ "Math.sec", [](double x) { return 1 / std::cos(x); } },
	{ "Math.csc", [](double x) { return 1 / std::sin(x); } },
	{ "Math.cot", [](double x) { return 1 / std::tan(x); } },
	{ "Math.asin", [](double x) { return std::asin(x); } },
	{ "Math.acos", [](double x) { return std::acos(x); } },
	{ "Math.atan", [](double x) { return std::atan(x); } },
	{ "Math.asec", [](double x) { return 1 / std::acos(x); } },
	{ "Math.acsc", [](double x) { return 1 / std::asin(x); } },
	{ "Math.acot", [](double x) { return 1 / std::atan(x); } },
	{ "Math.sinh", [](double x) { return std::sinh(x); } },
	{ "Math.cosh", [](double x) { return std::cosh(x); } },
	{ "Math.tanh", [](double x) { return std::tanh(x); } },
	{ "Math.sech", [](double x) { return 1 / std::cosh(x); } },
	{ "Math.csch", [](double x) { return 1 / std::sinh(x); } },
	{ "Math.coth", [](double x) { return 1 / std::tanh(x); } },
	{ "Math.asinh", [](double x) { return std::asinh(x); } },
	{ "Math.acosh", [](double x) { return std::acosh(x); } },
	{ "Math.atanh", [](double x) { return std::atanh(x); } },
	{ "Math.asech", [](double x) { return 1 / std::acosh(x); } },
	{ "Math.acsch", [](double x) { return 1 / std::asinh(x); } },
	{ "Math.acoth", [](double x) { return 1 / std::atanh(x); } },
	{ "Math.log", [](double x) { return std::log(x); } },
	{ "Math.log2", [](double x) { return std::log2(x); } },
	{ "Math.log10", [](double x) { return std::log10(x); } },
	{ "Math.exp", [](double x) { return std::exp(x); } },
	{ "Math.sqrt", [](double x) { return std::sqrt(x); } },
	{ "Math.cbrt", [](double x) { return std::cbrt(x); } },
	{ "Math.abs", [](double x) { return std::fabs(x); } },
	{ "Math.floor", [](double x) { return std::floor(x); } },
	{ "Math.ceil", [](double x) { return std::ceil(x); } },
	{ "Math.round", [](double x) { return std::round(x); } },
};
struct Binary { const char* name; double (*fn)(double, double); };
constexpr Binary kBinary[] = {
	{ "Math.pow", [](double x, double y) { return std::pow(x, y); } },
	{ "Math.atan2", [](double x, double y) { return std::atan2(x, y); } },
	{ "Math.min", [](double x, double y) { return y < x ? y : x; } }, // std::min(x, y) と同じ (等しければ x)
	{ "Math.max", [](double x, double y) { return x < y ? y : x; } }, // std::max(x, y) と同じ (等しければ x)
};

math_expr::Environment MakeEnvironment() {
	using math_expr::Args;
	math_expr::Environment env(math_expr::Environment::kNone);
	for (const Constant& c : kConstants) { env.register_constant(c.name, c.value); }

	// 演算子: 移す前と同じく、結果が数でなければエラー、0 で割ればエラー
	// (math_expr は引数を左から順に 1 回ずつ計算してから関数を呼ぶ)
	env.register_function(math_expr::kAddOperator, 2, [](const Args& a) {
		const double x = a[0];
		const double y = a[1];
		return Checked(x + y);
	});
	env.register_function(math_expr::kSubtractOperator, 2, [](const Args& a) {
		const double x = a[0];
		const double y = a[1];
		return Checked(x - y);
	});
	env.register_function(math_expr::kMultiplyOperator, 2, [](const Args& a) {
		const double x = a[0];
		const double y = a[1];
		return Checked(x * y);
	});
	env.register_function(math_expr::kDivideOperator, 2, [](const Args& a) {
		const double x = a[0];
		const double y = a[1];
		if (y == 0) { throw FormulaError(TrKey("0 で割っています")); }
		return Checked(x / y);
	});
	env.register_function(math_expr::kPowerOperator, 2, [](const Args& a) {
		const double x = a[0];
		const double y = a[1];
		return Checked(std::pow(x, y));
	});
	env.register_function(math_expr::kModuloOperator, 2, [](const Args& a) {
		const double lhs = a[0];
		const double rhs = a[1];
		return LegacyModulo(lhs, rhs);
	});

	for (const Unary& f : kUnary) {
		env.register_function(f.name, 1, [fn = f.fn](const Args& a) { return Checked(fn(a[0])); });
	}
	for (const Binary& f : kBinary) {
		env.register_function(f.name, 2, [fn = f.fn](const Args& a) {
			const double x = a[0];
			const double y = a[1];
			return Checked(fn(x, y));
		});
	}
	return env;
}

// 括弧の深さが上限以内か
bool WithinDepth(std::string_view text) {
	int depth = 0;
	for (char c : text) {
		if (c == '(' && ++depth > kMaxDepth) { return false; }
		if (c == ')' && depth > 0) { --depth; }
	}
	return true;
}

// エラーの説明に入れる式 (長ければ先頭だけ。UTF-8 の文字の途中では切らない)
std::string Quote(std::string_view expression, const Localization& lang) {
	constexpr size_t kShown = 80;
	if (expression.size() <= kShown) { return lang.Format("数式「{0}」", expression); }
	size_t end = kShown;
	while (end > 0 && ((unsigned char)expression[end] & 0xC0) == 0x80) { --end; }
	return lang.Format("数式「{0}…」", expression.substr(0, end));
}

double EvaluateIn(const math_expr::Environment& environment, const std::string& expression, const Localization& lang) {
	if (expression.size() > kMaxLength) { throw FormulaError(lang.Format("{0}が長すぎます (65536 バイトまで)", Quote(expression, lang))); }
	if (!WithinDepth(expression)) { throw FormulaError(lang.Format("{0}の括弧が深すぎます (63 段まで)", Quote(expression, lang))); }
	// math_expr の階乗 (x!) は、移す前の書き方には無いので使えないようにしておく
	if (expression.find('!') != std::string::npos) { throw FormulaError(lang.Format("{0}に使えない記号 '!' があります", Quote(expression, lang))); }
	double value = 0;
	try {
		value = environment.evaluate(expression);
	}
	catch (const math_expr::Error& error) {
		// 位置は 0 から。表示は 1 文字目から数える (バイト単位)
		const bool hasPosition = error.position() != math_expr::Error::npos;
		const std::string column = NumberParse::ToString(error.position() + 1);
		if (error.kind() == math_expr::Error::Kind::kNumberOutOfRange) {
			throw FormulaError(hasPosition ? lang.Format("{0}の {1} 文字目の数が範囲外です (大きすぎるか、0 に近すぎます)", Quote(expression, lang), column)
				: lang.Format("{0}の数が範囲外です (大きすぎるか、0 に近すぎます)", Quote(expression, lang)));
		}
		throw FormulaError(hasPosition ? lang.Format("{0}の {1} 文字目の書き方が正しくありません ({2})", Quote(expression, lang), column, error.what())
			: lang.Format("{0}の書き方が正しくありません ({1})", Quote(expression, lang), error.what()));
	}
	catch (const FormulaError& error) {
		// 演算子・関数の中で起きたエラー (0 で割った・値が数でない・% の範囲外は鍵のまま。#FUNCTION の振り分けは訳した文。どちらも Tr を通せばよい)
		throw FormulaError(Quote(expression, lang) + ": " + lang.Tr(error.what()));
	}
	if (!std::isfinite(value)) { throw FormulaError(lang.Format("{0}: 値が数ではありません (無限大か NaN)", Quote(expression, lang))); }
	return value;
}

} // namespace

std::vector<Formula::BuiltinName> Formula::BuiltinNames() {
	std::vector<BuiltinName> names;
	for (const Constant& c : kConstants) { names.push_back(BuiltinName{ c.name, -1 }); }
	for (const Unary& f : kUnary) { names.push_back(BuiltinName{ f.name, 1 }); }
	for (const Binary& f : kBinary) { names.push_back(BuiltinName{ f.name, 2 }); }
	return names;
}

double Formula::Evaluate(const std::string& expression, const Localization& lang) {
	// 名前の表は最初の 1 回だけ作り、あとは読むだけ (譜面を読み込むスレッドから同時に呼んでもよい)
	static const math_expr::Environment environment = MakeEnvironment();
	return EvaluateIn(environment, expression, lang);
}

// ------------------------------------------------------------
// FormulaScope (#VARIABLE・#FUNCTION)
// ------------------------------------------------------------

class FormulaScope::Impl {
public:
	// 関数 1 つ (引数の数と型ごと)。math_expr には「名前__tmg引数の数_型」で登録し、名前での呼び出しは引数で振り分ける
	class Overload {
	public:
		std::string internalName;
		std::vector<ValueType> params;
		std::vector<std::optional<double>> defaults; // 引数ごとの既定の値 (省ける引数)
		size_t required = 0;                          // 省けない引数の数 (前から)
		ValueType result = ValueType::Double;
	};
	// 名前 → 関数の一覧。振り分ける関数 (dispatcher) がこの表を見る (後から足したオーバーロードも見えるように共有する)
	using OverloadTable = std::vector<Overload>;

	class Variable {
	public:
		ValueType type = ValueType::Double;
		std::shared_ptr<double> value; // 変数を読む関数・定義済みの関数の中身が、消した後も持っていてよいように共有する
		std::vector<double> gradation; // #VARIABLE(Write, v, a~b) の値の並び (GRADATION の間だけ)
	};

	explicit Impl(const Localization& lang) : lang(lang) {}

	const Localization& lang;
	math_expr::Environment env = MakeEnvironment();
	std::map<std::string, Variable, std::less<>> variables;
	std::map<std::string, std::shared_ptr<OverloadTable>, std::less<>> functions;
	std::map<std::string, std::shared_ptr<double>, std::less<>> live; // 読み込み中の値 (DefineLiveValue)
	CallLimit calls; // 自分で定義した関数の呼び出しの深さと回数
};

FormulaScope::FormulaScope(const Localization& lang) : impl_(std::make_shared<Impl>(lang)) {}
FormulaScope::~FormulaScope() = default;

bool FormulaScope::HasDefinitions() const {
	return HasNames() || !impl_->live.empty();
}

bool FormulaScope::HasNames() const {
	return !impl_->variables.empty() || !impl_->functions.empty();
}

void FormulaScope::DefineLiveValue(const std::string& name) {
	if (impl_->live.contains(name)) { return; }
	auto value = std::make_shared<double>(0.0);
	impl_->env.register_variable(name, [value] { return *value; });
	impl_->live.emplace(name, std::move(value));
}

void FormulaScope::SetLiveValue(const std::string& name, double value) {
	if (const auto found = impl_->live.find(name); found != impl_->live.end()) { *found->second = value; }
}

double FormulaScope::Evaluate(const std::string& expression) const {
	return EvaluateIn(impl_->env, expression, impl_->lang);
}

std::optional<FormulaScope::ValueType> FormulaScope::ParseType(std::string_view text) {
	if (Text::EqualsIgnoreCase(text, "int")) { return ValueType::Int; }
	if (Text::EqualsIgnoreCase(text, "double")) { return ValueType::Double; }
	if (Text::EqualsIgnoreCase(text, "bool")) { return ValueType::Bool; }
	return std::nullopt;
}

const char* FormulaScope::TypeName(ValueType type) {
	switch (type) {
	case ValueType::Int: return "int";
	case ValueType::Bool: return "bool";
	default: return "double";
	}
}

double FormulaScope::Convert(double value, ValueType type, const Localization& lang) {
	switch (type) {
	case ValueType::Int: {
		const double truncated = std::trunc(value);
		if (!(truncated >= INT32_MIN && truncated <= INT32_MAX)) {
			throw FormulaError(lang.Format("値 {0} は int の範囲外です", NumberParse::ToString(value)));
		}
		return truncated;
	}
	case ValueType::Bool: return value != 0 ? 1 : 0;
	default: return value;
	}
}

namespace {
void CheckName(const std::string& name, const Localization& lang) {
	if (name.empty() || !(std::isalpha((unsigned char)name[0]) || name[0] == '_')) {
		throw FormulaError(lang.Format("名前「{0}」は使えません (英字か _ で始め、英数字と _ で書いてください)", name));
	}
	for (char c : name) {
		if (!(std::isalnum((unsigned char)c) || c == '_')) {
			throw FormulaError(lang.Format("名前「{0}」は使えません (英字か _ で始め、英数字と _ で書いてください)", name));
		}
	}
	if (name.find("__tmg") != std::string::npos) { throw FormulaError(lang.Format("名前「{0}」は使えません (__tmg は中で使います)", name)); }
}
} // namespace

void FormulaScope::DefineVariable(const std::string& name, ValueType type, double initial) {
	CheckName(name, impl_->lang);
	if (impl_->env.has_variable(name) || impl_->env.has_function(name)) {
		throw FormulaError(impl_->lang.Format("「{0}」という名前の変数か関数がもうあります", name));
	}
	Impl::Variable variable;
	variable.type = type;
	variable.value = std::make_shared<double>(Convert(initial, type, impl_->lang));
	impl_->env.register_variable(name, [value = variable.value] { return *value; });
	impl_->variables.emplace(name, std::move(variable));
}

void FormulaScope::WriteVariable(const std::string& name, double value) {
	const auto found = impl_->variables.find(name);
	if (found == impl_->variables.end()) { throw FormulaError(impl_->lang.Format("変数「{0}」は定義されていません (#VARIABLE(Define, …) で定義してください)", name)); }
	*found->second.value = Convert(value, found->second.type, impl_->lang);
}

void FormulaScope::UndefVariable(const std::string& name) {
	const auto found = impl_->variables.find(name);
	if (found == impl_->variables.end()) { throw FormulaError(impl_->lang.Format("変数「{0}」は定義されていません", name)); }
	impl_->env.unregister_variable(name);
	impl_->variables.erase(found);
}

namespace {
// 値が型にそのまま入るか (int は整数で範囲内、bool は 0 か 1、double は何でも)
bool Fits(double value, FormulaScope::ValueType type) {
	switch (type) {
	case FormulaScope::ValueType::Int: return value == std::trunc(value) && value >= INT32_MIN && value <= INT32_MAX;
	case FormulaScope::ValueType::Bool: return value == 0 || value == 1;
	default: return true;
	}
}
char TypeLetter(FormulaScope::ValueType type) {
	return type == FormulaScope::ValueType::Int ? 'i' : type == FormulaScope::ValueType::Bool ? 'b' : 'd';
}
} // namespace

void FormulaScope::DefineFunction(const std::string& name, const std::vector<Param>& params, ValueType result, const std::string& body) {
	const Localization& lang = impl_->lang;
	CheckName(name, lang);
	std::vector<std::string> names;
	std::vector<ValueType> types;
	std::vector<std::optional<double>> defaults;
	std::string letters;
	size_t required = 0;
	for (const Param& param : params) {
		CheckName(param.name, lang);
		names.push_back(param.name);
		types.push_back(param.type);
		letters += TypeLetter(param.type);
		// (既定の値は、後ろの引数だけ)
		if (param.defaultValue) { defaults.push_back(Convert(*param.defaultValue, param.type, lang)); }
		else {
			if (!defaults.empty() && defaults.back()) { throw FormulaError(lang.Format("関数「{0}」の既定の値は、後ろの引数にだけ付けられます", name)); }
			defaults.push_back(std::nullopt);
			++required;
		}
	}
	auto found = impl_->functions.find(name);
	if (found == impl_->functions.end()) {
		// 初めての名前: 組み込みの関数・変数と重ならないこと
		if (impl_->env.has_variable(name) || impl_->env.has_function(name)) {
			throw FormulaError(lang.Format("「{0}」という名前の変数か関数がもうあります", name));
		}
	}
	else {
		for (const Impl::Overload& other : *found->second) {
			if (other.params == types) {
				throw FormulaError(lang.Format("関数「{0}」(引数 {1} 個、同じ型) はもう定義されています", name, types.size()));
			}
		}
	}

	Impl::Overload overload;
	overload.internalName = name + "__tmg" + NumberParse::ToString(types.size()) + "_" + letters;
	overload.params = types;
	overload.defaults = defaults;
	overload.required = required;
	overload.result = result;
	try {
		impl_->env.create_function(overload.internalName, names, body);
	}
	catch (const math_expr::Error& error) {
		throw FormulaError(lang.Format("関数「{0}」の中身「{1}」を読めません ({2})", name, body, error.what()));
	}

	if (found == impl_->functions.end()) {
		// 名前で呼ばれたら、引数で振り分ける:
		//   引数の数が合う (既定の値で省ける分も含めて) もののうち、どの引数もそのまま型に入るもの。
		//   いくつもあれば、省かずに呼べるもの、その中で型を書いた (double でない) 引数の多いもの
		//   そのまま入るものが無く、引数の数が合うものが 1 つだけなら、それを使う (引数は型に合わせる。int は切り捨て)
		//   省いた引数は既定の値
		auto table = std::make_shared<Impl::OverloadTable>();
		const math_expr::Environment* env = &impl_->env;
		CallLimit* limit = &impl_->calls; // (この関数は impl_->env の中に入るので、impl_ より長くは生きない)
		impl_->env.register_function(name, math_expr::kVariadic, [table, env, limit, name, lang = &lang](const math_expr::Args& a) {
			if (limit->depth == 0) { limit->calls = 0; }
			if (limit->depth >= kMaxCallDepth) { throw FormulaError(lang->Format("関数「{0}」の呼び出しが深すぎます ({1} 段まで。関数の中で自分を呼び続けていませんか)", name, kMaxCallDepth)); }
			if (++limit->calls > kMaxCalls) { throw FormulaError(lang->Format("関数「{0}」を呼ぶ回数が多すぎます (1 つの式で {1} 回まで)", name, kMaxCalls)); }
			const CallDepth depth(*limit);
			std::vector<double> values(a.size());
			for (size_t i = 0; i < a.size(); ++i) { values[i] = a[i]; }
			const Impl::Overload* best = nullptr;
			const Impl::Overload* only = nullptr;
			int sameCount = 0, bestScore = -1;
			bool tie = false;
			for (const Impl::Overload& overload : *table) {
				if (values.size() < overload.required || values.size() > overload.params.size()) { continue; }
				++sameCount;
				only = &overload;
				bool fits = true;
				int score = values.size() == overload.params.size() ? 1000 : 0; // (省かずに呼べるものを先に)
				for (size_t i = 0; i < values.size(); ++i) {
					if (!Fits(values[i], overload.params[i])) { fits = false; break; }
					if (overload.params[i] != ValueType::Double) { ++score; }
				}
				if (!fits) { continue; }
				if (score > bestScore) { best = &overload; bestScore = score; tie = false; }
				else if (score == bestScore) { tie = true; }
			}
			if (best == nullptr && sameCount == 1) { best = only; }
			if (best == nullptr) {
				throw FormulaError(sameCount == 0 ? lang->Format("関数「{0}」に引数 {1} 個のものは定義されていません", name, values.size())
					: lang->Format("関数「{0}」の引数の値に合う型のものがありません", name));
			}
			if (tie) { throw FormulaError(lang->Format("関数「{0}」のどれを呼ぶか、引数の型から決められません", name)); }
			for (size_t i = 0; i < values.size(); ++i) { values[i] = Convert(values[i], best->params[i], *lang); }
			for (size_t i = values.size(); i < best->params.size(); ++i) { values.push_back(*best->defaults[i]); } // (省いた引数)
			return Checked(Convert(env->invoke(best->internalName, std::span<const double>(values)), best->result, *lang));
		});
		found = impl_->functions.emplace(name, std::move(table)).first;
	}
	found->second->push_back(std::move(overload));
}

void FormulaScope::WriteVariableGradation(const std::string& name, const std::vector<double>& values) {
	const auto found = impl_->variables.find(name);
	if (found == impl_->variables.end()) { throw FormulaError(impl_->lang.Format("変数「{0}」は定義されていません (#VARIABLE(Define, …) で定義してください)", name)); }
	if (values.size() < 2) { throw FormulaError(impl_->lang.Tr("GRADATION の値は「a~b」のように 2 つ以上書いてください")); }
	Impl::Variable& variable = found->second;
	variable.gradation.clear();
	for (double value : values) { variable.gradation.push_back(Convert(value, variable.type, impl_->lang)); }
	*variable.value = variable.gradation.back();
}

void FormulaScope::ClearGradations() {
	for (auto& [name, variable] : impl_->variables) { variable.gradation.clear(); }
}

FormulaScope::GradationLists FormulaScope::Gradations() const {
	GradationLists lists;
	for (const auto& [name, variable] : impl_->variables) {
		if (!variable.gradation.empty()) { lists.emplace(name, variable.gradation); }
	}
	return lists;
}

void FormulaScope::RestoreGradations(const GradationLists& lists) {
	for (auto& [name, variable] : impl_->variables) {
		const auto found = lists.find(name);
		variable.gradation = found != lists.end() ? found->second : std::vector<double>();
	}
}

std::optional<FormulaScope::GradationUse> FormulaScope::GradationOf(const std::string& expression) const {
	// 式の中の名前 (英字か _ で始まる英数字と _ の並び。Math.sin の sin のように '.' の後のものは除く)
	const Impl::Variable* used = nullptr;
	std::string usedName;
	for (size_t i = 0; i < expression.size();) {
		const char c = expression[i];
		if (!(std::isalpha((unsigned char)c) || c == '_')) { ++i; continue; }
		size_t end = i + 1;
		while (end < expression.size() && (std::isalnum((unsigned char)expression[end]) || expression[end] == '_')) { ++end; }
		const bool member = i > 0 && expression[i - 1] == '.';
		const std::string name = expression.substr(i, end - i);
		i = end;
		if (member) { continue; }
		const auto found = impl_->variables.find(name);
		if (found == impl_->variables.end() || found->second.gradation.empty()) { continue; }
		if (used != nullptr && usedName != name) {
			throw FormulaError(impl_->lang.Format("GRADATION の値を持つ変数 ({0}・{1}) は、1 つの式に 1 つまでです", usedName, name));
		}
		used = &found->second;
		usedName = name;
	}
	if (used == nullptr) { return std::nullopt; }

	GradationUse use;
	use.values = used->gradation;
	std::string trimmed = expression;
	trimmed.erase(0, trimmed.find_first_not_of(" \t"));
	trimmed.erase(trimmed.find_last_not_of(" \t") + 1);
	if (trimmed == usedName) { return use; } // 変数そのもの: 値の並びのまま
	EvaluateIn(impl_->env, expression, impl_->lang); // 書き方を確かめる (読めなければ、ここで FormulaError)
	const math_expr::Expression compiled = impl_->env.compile(expression);
	auto slot = used->value;
	const ValueType type = used->type;
	auto last = std::make_shared<double>(*slot);
	// keep: 式の中の #FUNCTION・#VARIABLE は環境 (Impl) を参照するので、譜面を読み終えて FormulaScope が消えても残しておく
	use.formula = std::make_shared<const std::function<double(double)>>([compiled, slot, type, last, keep = impl_](double input) {
		const double saved = *slot;
		try {
			*slot = Convert(input, type, keep->lang);
			const double value = compiled.evaluate();
			if (std::isfinite(value)) { *last = value; }
		}
		catch (...) {} // 0 で割ったなど: 最後に計算できた値のまま
		*slot = saved;
		return *last;
	});
	*last = (*use.formula)(use.values.front()); // 計算できなかったときの値 (始めの値)
	return use;
}

void FormulaScope::UndefFunction(const std::string& name) {
	const auto found = impl_->functions.find(name);
	if (found == impl_->functions.end()) { throw FormulaError(impl_->lang.Format("関数「{0}」は定義されていません", name)); }
	for (const Impl::Overload& overload : *found->second) { impl_->env.unregister_function(overload.internalName); }
	found->second->clear(); // 消す前に定義した関数の中から呼ばれても、定義されていないエラーにする
	impl_->env.unregister_function(name);
	impl_->functions.erase(found);
}

}
