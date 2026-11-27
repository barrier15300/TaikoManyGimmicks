#pragma once
#include "Platform.h"
#include "Core/FixedText.h"

namespace tmg {

// デバッグ表示の数字の桁をそろえる。
// 行ごとに「何番目の数字か」の長さの最大を覚えておき、その長さまで左を空白で埋める (右寄せ)。
// 既定のフォント (MS ゴシック) の英数字は等幅なので、桁が変わっても後ろの文字が左右に動かない。
// 数字は「0-9 と、その間の . : (時刻) と、先頭の - +」のまとまり。長さの最大は、この表示を持つ物がある間ずっと覚えておく
class DebugTextPadder {
public:
	static inline constexpr size_t kLineSize = 256;
	// line 行目の text の数字を、これまでの最大の長さにそろえたもの
	FixedText<kLineSize> Pad(int line, const char* text);

private:
	static inline constexpr int kMaxLines = 32;
	static inline constexpr int kMaxNumbers = 32; // 1 行の数字の数の上限 (超えた分はそろえない)
	std::array<std::array<unsigned char, kMaxNumbers>, kMaxLines> widths_{};
};

} // namespace tmg
