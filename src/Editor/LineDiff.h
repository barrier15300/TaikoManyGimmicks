#pragma once
#include "Platform.h"

namespace tmg {

// 2 つの文 (行の並び) の違い。譜面エディターが、書く行をテキストの差分で見せるのに使う
class LineDiff {
public:
	LineDiff() = delete;
	enum class Kind { Same, Removed, Added, Gap };
	class Row {
	public:
		Kind kind = Kind::Same;
		int oldLine = -1; // 元の文の行 (0 から。足した行は -1)
		int newLine = -1; // 新しい文の行 (0 から。消した行は -1)
		std::string text;
	};
	// 違う行と、その前後 context 行を並べる (離れたところの間は Gap)。
	// 少しの行を足した・消した・書き換えた文を比べるためのもの (大きく違う文では、まとめて消して足したように出す)
	static std::vector<Row> Make(const std::vector<std::string>& before, const std::vector<std::string>& after, int context);
};

} // namespace tmg
