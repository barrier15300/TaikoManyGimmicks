#include "Util/Text.h"
#include "Util/NumberParse.h"

namespace tmg {

std::string Text::RemoveComment(std::string str) {
	const size_t pos = str.find("//");
	return pos != std::string::npos ? str.replace(pos, str.size() - pos, "") : str;
}

std::string_view Text::RemoveCommentView(std::string_view str) {
	const size_t pos = str.find("//");
	return pos != std::string_view::npos ? str.substr(0, pos) : str;
}

std::string_view Text::TrimView(std::string_view str) {
	auto isBlank = [](char c) { return c == ' ' || c == '\t'; };
	size_t begin = 0;
	while (begin < str.size() && isBlank(str[begin])) { ++begin; }
	size_t end = str.size();
	while (end > begin && isBlank(str[end - 1])) { --end; }
	return str.substr(begin, end - begin);
}

std::string Text::Trim(std::string str) {
	return std::string(TrimView(str));
}

bool Text::EqualsIgnoreCase(std::string_view a, std::string_view b) {
	return a.size() == b.size() && StartsWithIgnoreCase(a, b);
}

bool Text::StartsWithIgnoreCase(std::string_view text, std::string_view prefix) {
	if (prefix.size() > text.size()) { return false; }
	for (size_t i = 0; i < prefix.size(); ++i) {
		if (std::tolower((unsigned char)text[i]) != std::tolower((unsigned char)prefix[i])) { return false; }
	}
	return true;
}

std::string Text::ToLower(std::string_view text) {
	std::string result(text);
	for (auto& ch : result) { ch = (char)std::tolower((unsigned char)ch); }
	return result;
}

std::vector<std::string> Text::Split(const std::string& s, char delim) {
	std::vector<std::string> elems;
	std::string item;
	for (char ch : s) {
		if (ch == delim) {
			if (!item.empty()) { elems.push_back(item); }
			item.clear();
		}
		else {
			item += ch;
		}
	}
	if (!item.empty()) { elems.push_back(item); }
	return elems;
}

std::string Text::ExtractNumber(const std::string& str) {
	std::string result;
	for (char c : str) {
		if ((c >= '0' && c <= '9') || c == '.' || c == '+' || c == '-') {
			result.push_back(c);
		}
	}
	return result;
}

void Text::ParseBoolInto(bool& out, const std::string& str) {
	if (const auto parsed = ParseBool(str, false, true)) { out = *parsed; }
}

std::optional<bool> Text::ParseBool(std::string_view text, bool ignoreCase, bool acceptDigits) {
	auto is = [&](std::string_view word) { return ignoreCase ? EqualsIgnoreCase(text, word) : text == word; };
	if (is("true") || (acceptDigits && text == "1")) { return true; }
	if (is("false") || (acceptDigits && text == "0")) { return false; }
	return std::nullopt;
}

std::string Text::FromDouble(double d, int digit) {
	// 固定小数点で小数点以下 digit 桁 (ロケールに依らない。std::fixed と setprecision(digit) と同じ書き方)
	// (NumberParse::ToFixed は 17 桁までに丸めるので、1e-20 のような小さな値が 0 にならないよう、ここでは digit 桁のまま書く)
	if (!std::isfinite(d)) { return NumberParse::ToString(d); }
	std::string text(512, '\0');
	for (;;) {
		const auto result = std::to_chars(text.data(), text.data() + text.size(), d, std::chars_format::fixed, (std::max)(digit, 0));
		if (result.ec == std::errc{}) {
			text.resize((size_t)(result.ptr - text.data()));
			return text;
		}
		text.resize(text.size() * 2); // 1e308 を 32 桁で書いても 350 文字ほど。足りなければ広げる
	}
}

bool Text::StartsWith(const std::string& str, std::string_view prefix) {
	return str.rfind(prefix, 0) == 0;
}

std::string Text::AfterColon(const std::string& line) {
	const size_t pos = line.find(":") + 1; // npos + 1 == 0 (旧コードと同じく ':' が無ければ全体)
	return line.substr(pos, line.size() - pos);
}

std::string Text::BeforeColon(const std::string& line) {
	return line.substr(0, line.find(":"));
}

} // namespace tmg
