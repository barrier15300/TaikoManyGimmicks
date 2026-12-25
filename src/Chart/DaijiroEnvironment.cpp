#include "Chart/DaijiroEnvironment.h"
#include "Chart/ChartSyntax.h"

namespace tmg {

bool DaijiroEnvironment::Knows(std::string_view line) {
	static constexpr std::array<std::string_view, 20> kNames{
		"#BPMCHANGE", "#MEASURE", "#SCROLL", "#DELAY", "#GOGOSTART", "#GOGOEND", "#BARLINEOFF", "#BARLINEON",
		"#BRANCHSTART", "#BRANCHEND", "#N", "#E", "#M", "#SECTION", "#LEVELHOLD", "#LYRIC", "#HBSCROLL", "#BMSCROLL", "#START", "#END",
	};
	const auto same = [](char a, char b) { return (a >= 'a' && a <= 'z' ? (char)(a - 'a' + 'A') : a) == b; };
	const std::string_view name = ChartSyntax::CommandName(line), letters = ChartSyntax::CommandLetters(line);
	return std::any_of(kNames.begin(), kNames.end(), [&](std::string_view known) { return name == known || std::ranges::equal(letters, known, same); });
}

} // namespace tmg
