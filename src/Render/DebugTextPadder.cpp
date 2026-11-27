#include "Render/DebugTextPadder.h"

namespace tmg {

FixedText<DebugTextPadder::kLineSize> DebugTextPadder::Pad(int line, const char* text) {
	FixedText<kLineSize> result;
	if (text == nullptr) { return result; }
	if (line < 0 || line >= kMaxLines) {
		result.Format("%s", text);
		return result;
	}
	auto& widths = widths_[line];
	auto isDigit = [](char c) { return c >= '0' && c <= '9'; };
	int number = 0;
	const size_t length = std::strlen(text);
	size_t i = 0;
	while (i < length) {
		// 数字のまとまり: 先頭の - + と、数字の間の . : を含める (例: -12.345、01:23)
		const bool sign = (text[i] == '-' || text[i] == '+') && i + 1 < length && isDigit(text[i + 1]) && (i == 0 || !isDigit(text[i - 1]));
		if (!isDigit(text[i]) && !sign) {
			result.Append("%c", text[i]);
			++i;
			continue;
		}
		size_t end = i + 1;
		while (end < length && (isDigit(text[end]) || ((text[end] == '.' || text[end] == ':') && end + 1 < length && isDigit(text[end + 1])))) { ++end; }
		const int width = (int)(end - i);
		if (number < kMaxNumbers) {
			widths[number] = (unsigned char)(std::max)((int)widths[number], (std::min)(width, 255));
			result.Append("%*.*s", (int)widths[number], width, text + i);
		}
		else {
			result.Append("%.*s", width, text + i);
		}
		++number;
		i = end;
	}
	return result;
}

} // namespace tmg
