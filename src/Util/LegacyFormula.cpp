#include "Util/LegacyFormula.h"

#include <charconv>

namespace tmg {

namespace {

enum class Op { Null, Add, Subtract, Multiplication, Division, Mod };

class Item {
public:
	double value = 0;
	Op op = Op::Null;
};

// 0.6.6α で式が読めなかった (例外・未定義の動作) ことを伝える
class Unreadable {};

// 0.6.6α の std::stod と同じ読み方 (前の空白を飛ばし、読めるところまで読む。読めなければ・範囲外なら Unreadable)。
// std::stod そのものは、OS の地域の設定で小数点の文字が変わる (カンマの地域では "1.5" が 1 になる) ので使わない
double Stod(const std::string& text) {
	size_t i = 0;
	while (i < text.size() && (text[i] == ' ' || (text[i] >= '\t' && text[i] <= '\r'))) { ++i; }
	const bool negative = i < text.size() && text[i] == '-';
	if (i < text.size() && (text[i] == '+' || text[i] == '-')) { ++i; }
	if (i < text.size() && (text[i] == '+' || text[i] == '-')) { throw Unreadable(); } // (符号は 1 つまで)
	const char* const end = text.data() + text.size();
	double value = 0;
	std::from_chars_result result{};
	if (i + 1 < text.size() && text[i] == '0' && (text[i + 1] == 'x' || text[i + 1] == 'X')) {
		// 16 進 ("0x1F")。"0x" の後に数字が無ければ、頭の "0" だけを読んだことになる
		result = std::from_chars(text.data() + i + 2, end, value, std::chars_format::hex);
		if (result.ec == std::errc::invalid_argument) { return negative ? -0.0 : 0.0; }
	}
	else {
		result = std::from_chars(text.data() + i, end, value);
	}
	if (result.ec != std::errc()) { throw Unreadable(); }
	return negative ? -value : value;
}

// ExLib の split (空の要素は入れない)
std::vector<std::string> Split(const std::string& text, char delimiter) {
	std::vector<std::string> items;
	std::string item;
	for (char ch : text) {
		if (ch == delimiter) {
			if (!item.empty()) { items.push_back(item); }
			item.clear();
		}
		else {
			item += ch;
		}
	}
	if (!item.empty()) { items.push_back(item); }
	return items;
}

// ExLib の double_to_string (小数 32 桁の固定小数点)
std::string ToText(double value) {
	std::ostringstream out;
	out << std::setprecision(32) << std::setiosflags(std::ios::fixed) << value;
	return out.str();
}

double Calculate(const std::string& formula, int depth);

double Function(const std::string& name, const std::vector<std::string>& args, int depth) {
	if (args.empty()) { throw Unreadable(); } // 0.6.6α は空の vector の [0] を読む (未定義の動作)
	auto arg = [&](size_t i) {
		if (i >= args.size()) { throw Unreadable(); }
		return Calculate(args[i], depth + 1);
	};
	// (引数は 1 回だけ計算する。使うたびに計算し直すと、入れ子 1 段ごとに倍の時間がかかる)
	const double a = arg(0);
	double r = a;
	if (name == "Math.sin") { r = std::sin(a); }
	if (name == "Math.cos") { r = std::cos(a); }
	if (name == "Math.tan") { r = std::tan(a); }
	if (name == "Math.sec") { r = 1 / std::cos(a); }
	if (name == "Math.csc") { r = 1 / std::sin(a); }
	if (name == "Math.cot") { r = 1 / std::tan(a); }
	if (name == "Math.asin") { r = std::asin(a); }
	if (name == "Math.acos") { r = std::acos(a); }
	if (name == "Math.atan") { r = std::atan(a); }
	if (name == "Math.asec") { r = 1 / std::acos(a); }
	if (name == "Math.acsc") { r = 1 / std::asin(a); }
	if (name == "Math.acot") { r = 1 / std::atan(a); }
	if (name == "Math.sinh") { r = std::sinh(a); }
	if (name == "Math.cosh") { r = std::cosh(a); }
	if (name == "Math.tanh") { r = std::tanh(a); }
	if (name == "Math.sech") { r = 1 / std::cosh(a); }
	if (name == "Math.csch") { r = 1 / std::sinh(a); }
	if (name == "Math.coth") { r = 1 / std::tanh(a); }
	if (name == "Math.asinh") { r = std::asinh(a); }
	if (name == "Math.acosh") { r = std::acosh(a); }
	if (name == "Math.atanh") { r = std::atanh(a); }
	if (name == "Math.asech") { r = 1 / std::acosh(a); }
	if (name == "Math.acsch") { r = 1 / std::asinh(a); }
	if (name == "Math.acoth") { r = 1 / std::atanh(a); }
	if (name == "Math.pow") { r = std::pow(a, arg(1)); }
	if (name == "Math.log") { r = std::log(a); }
	if (name == "Math.log2") { r = std::log2(a); }
	if (name == "Math.log10") { r = std::log10(a); }
	if (name == "Math.exp") { r = std::exp(a); }
	if (name == "Math.sqrt") { r = std::sqrt(a); }
	if (name == "Math.cbrt") { r = std::cbrt(a); }
	return r;
}

// 2 つの値の演算
double Combine(double a, double b, Op op) {
	switch (op) {
	case Op::Mod: {
		// (int) に入らない値・0 での剰余は、0.6.6α では未定義の動作か落ちる
		if (!(a > (double)INT_MIN - 1 && a < (double)INT_MAX + 1 && b > (double)INT_MIN - 1 && b < (double)INT_MAX + 1)) { throw Unreadable(); }
		const int ia = (int)a, ib = (int)b;
		if (ib == 0 || (ia == INT_MIN && ib == -1)) { throw Unreadable(); }
		return ia % ib;
	}
	case Op::Division: return a / b;
	case Op::Multiplication: return a * b;
	case Op::Add: return a + b;
	case Op::Subtract: return a - b;
	case Op::Null: break;
	}
	return 0;
}

// 同じ記号の演算を左から順に行う (items は「値と、その右の演算子」の並び。最後の演算子は Null)。
// 演算した 2 つを 1 つにまとめた並びを作り直す (1 つずつ詰めると、長い式で項の数の 2 乗の時間がかかる)
void Apply(std::vector<Item>& items, Op op) {
	std::vector<Item> merged;
	merged.reserve(items.size());
	Item left = items[0];
	for (size_t i = 1; i < items.size(); ++i) {
		if (left.op == op) { left = { Combine(left.value, items[i].value, op), items[i].op }; }
		else {
			merged.push_back(left);
			left = items[i];
		}
	}
	merged.push_back(left);
	items = std::move(merged);
}

// '(' の位置ごとの、対になる ')' の位置 (無ければ -1)
std::vector<int> MatchParentheses(const std::string& formula) {
	std::vector<int> match(formula.size(), -1);
	std::vector<int> open;
	for (int i = 0; i < (int)formula.size(); ++i) {
		if (formula[(size_t)i] == '(') { open.push_back(i); }
		else if (formula[(size_t)i] == ')' && !open.empty()) {
			match[(size_t)open.back()] = i;
			open.pop_back();
		}
	}
	return match;
}

double Calculate(const std::string& formula, int depth) {
	if (depth > 64) { throw Unreadable(); } // 0.6.6α はスタックがあふれる
	std::vector<Item> items;
	std::string value;
	bool afterOperand = false; // 0.6.6α の _ASFlag (この後の + − を演算子として読む)
	const int size = (int)formula.size();
	const std::vector<int> match = MatchParentheses(formula);
	for (int i = 0; i < size; ++i) {
		const char c = formula[(size_t)i];
		if (c == ' ') { continue; }
		if (c == '+' || c == '-') {
			if (afterOperand) {
				items.push_back({ Stod(value), c == '+' ? Op::Add : Op::Subtract });
				value.clear();
				afterOperand = false;
			}
			else {
				value += c;
			}
		}
		else if (c == '*' || c == '/' || c == '%') {
			afterOperand = false;
			items.push_back({ Stod(value), c == '*' ? Op::Multiplication : c == '/' ? Op::Division : Op::Mod });
			value.clear();
		}
		else if (c == '(') {
			// 対になる ')' までを、直前の名前の関数の引数として計算する。
			// 閉じ括弧が無ければ '(' だけを飛ばして続きを読む (0.6.6α と同じ)
			if (const int close = match[(size_t)i]; close >= 0) {
				value = ToText(Function(value, Split(formula.substr((size_t)i + 1, (size_t)(close - i - 1)), ','), depth));
				i = close;
			}
		}
		else {
			afterOperand = true;
			value += c;
		}
	}
	items.push_back({ Stod(value), Op::Null });

	for (Op op : { Op::Mod, Op::Division, Op::Multiplication, Op::Add, Op::Subtract }) { Apply(items, op); }
	return items[0].value;
}

// これより長い式は読まない (新しい数式 (Formula) の上限と同じ)
constexpr size_t kMaxLength = 65536;

} // namespace

std::optional<double> LegacyFormula::Evaluate(const std::string& formula) {
	if (formula.size() > kMaxLength) { return std::nullopt; }
	try {
		const double value = Calculate(formula, 0);
		if (!std::isfinite(value)) { return std::nullopt; }
		return value;
	}
	catch (const Unreadable&) {
		return std::nullopt;
	}
}

} // namespace tmg
