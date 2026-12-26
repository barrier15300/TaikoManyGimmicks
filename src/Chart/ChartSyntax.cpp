#include "Chart/ChartSyntax.h"
#include "Util/Formula.h"
#include "Util/NumberParse.h"
#include "Util/Text.h"

namespace tmg {

std::optional<ChartSyntax::ComplexScroll> ChartSyntax::SplitComplexScroll(const std::string& line) {
	const size_t plusPos = line.rfind("+");
	const size_t minusPos = line.rfind("-");
	const size_t plusIndex = plusPos == std::string::npos ? 0 : plusPos;
	const size_t minusIndex = minusPos == std::string::npos ? 0 : minusPos;
	const bool plusIsLast = plusIndex > minusIndex;
	const size_t imagEnd = line.rfind("i");

	ComplexScroll result;
	if (plusPos != std::string::npos && plusIsLast) {
		result.plus = true;
		result.real = Text::Trim(line.substr(7, plusPos - 7));
		result.imag = Text::Trim(line.substr(plusPos + 1, imagEnd - (plusPos + 1)));
		return result;
	}
	if (minusPos != std::string::npos && !plusIsLast) {
		result.plus = false;
		result.real = Text::Trim(line.substr(7, minusPos - 7));
		result.imag = Text::Trim(line.substr(minusPos + 1, imagEnd - (minusPos + 1)));
		return result;
	}
	return std::nullopt;
}

double ChartSyntax::TjaReal(const std::string& text) {
	const std::string trimmed = Text::Trim(text);
	std::string_view body = trimmed;
	const bool negative = !body.empty() && body.front() == '-';
	if (!body.empty() && (body.front() == '+' || body.front() == '-')) { body.remove_prefix(1); }
	if (Text::EqualsIgnoreCase(body, "inf") || Text::EqualsIgnoreCase(body, "infinity")) {
		return negative ? -std::numeric_limits<double>::infinity() : std::numeric_limits<double>::infinity();
	}
	return NumberParse::Double(Text::ExtractNumber(trimmed));
}

std::pair<double, double> ChartSyntax::TjaComplex(const std::string& text) {
	std::string s;
	for (const char c : text) {
		if (c != ' ' && c != '\t') { s.push_back(c); }
	}
	if (s.empty() || (s.back() != 'i' && s.back() != 'I')) { return { TjaReal(s), 0.0 }; }
	s.pop_back();
	// 実部と虚部の区切り: 先頭と、指数の e の直後を除いた、最後の '+' か '-'
	size_t split = std::string::npos;
	for (size_t k = s.size(); k-- > 1;) {
		if ((s[k] == '+' || s[k] == '-') && s[k - 1] != 'e' && s[k - 1] != 'E') {
			split = k;
			break;
		}
	}
	const std::string real = split == std::string::npos ? std::string() : s.substr(0, split);
	std::string imag = split == std::string::npos ? s : s.substr(split);
	if (imag.empty() || imag == "+" || imag == "-") { imag += "1"; } // ("i"・"+i"・"-i")
	return { real.empty() ? 0.0 : TjaReal(real), TjaReal(imag) };
}

bool ChartSyntax::IsCommand(std::string_view line, std::string_view name) {
	if (line.compare(0, name.size(), name) != 0) { return false; }
	if (line.size() == name.size()) { return true; }
	const char next = line[name.size()];
	return !((next >= 'A' && next <= 'Z') || next == '_');
}

std::vector<std::string> ChartSyntax::Arguments(const std::string& line) {
	std::vector<std::string> result;
	const size_t open = line.find('(') + 1;
	const std::string src = line.substr(open, line.rfind(')') - open);
	// 閉じていない括弧は、0.6.6α と同じく、その後ろを丸ごと引数に足してから続きを読む (括弧を閉じ忘れた譜面を同じに読むため)。
	// ただし閉じていない括弧がいくつも並ぶと、引数が行の長さの 2 乗に増えるので、長くなりすぎたら読むのをやめる (呼んだ側が書き方のエラーにする)
	constexpr size_t kMaxArgumentBytes = 16 * 1024 * 1024;
	std::string current;
	for (int i = 0; i < (int)src.size(); ++i) {
		if (current.size() > kMaxArgumentBytes) { throw std::length_error("command arguments are too long"); }
		if (src[i] == ',') {
			result.push_back(current);
			current = "";
		}
		else if (src[i] == '(') {
			// 入れ子の括弧は丸ごと 1 引数に含める
			int depth = 0;
			current += src[i];
			for (int j = i + 1; j < (int)src.size(); ++j) {
				if (src[j] == '(') { ++depth; }
				if (src[j] == ')' && depth == 0) {
					i = j;
					current += src[j];
					break;
				}
				if (src[j] == ')') { --depth; }
				current += src[j];
			}
		}
		else {
			current += src[i];
		}
	}
	result.push_back(current);
	for (auto& arg : result) {
		arg = Text::Trim(arg);
	}
	return result;
}

std::string ChartSyntax::WholeArgument(const std::string& line) {
	const size_t open = line.find('(') + 1;
	return Text::Trim(line.substr(open, line.rfind(')') - open));
}

std::vector<double> ChartSyntax::GradationValues(const std::string& text, const Localization& lang) {
	std::vector<double> result;
	for (const auto& part : Text::Split(text, '~')) {
		result.push_back(Formula::Evaluate(Text::Trim(part), lang));
	}
	return result;
}

} // namespace tmg
