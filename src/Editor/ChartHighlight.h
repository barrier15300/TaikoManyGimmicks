#pragma once
#if TMG_EDITOR
#include <TextEditor.h>

namespace tmg {

// 譜面エディターのテキストの色分け (ImGuiColorTextEdit の言語の定義と色)
//
// ImGuiColorTextEdit の字句ごとの色分け (前の字句も前の行も見えない) の代わりに、行全体と前の行の様子を見て色を付ける
// (取ってきた ImGuiColorTextEdit に足した入り口 LanguageDefinition::mColorizeRange を使う。cmake/PatchTextEditor.cmake)。
// 行の種類:
//   - // から行の終わり: コメント (WAVEURL: の値の中の // はコメントにしない)
//   - #名前 で始まる行: 命令。#名前 は命令の色。後ろ (TJA の引数・TMG の括弧の中) は下の「式」の規則
//   - 名前: で始まる行 (TITLE:… など): ヘッダー。名前と ':' はヘッダーの色。値は名前で決まる色
//       文字列のヘッダー (TITLE・SUBTITLE・WAVE・WAVEURL・GENRE・MAKER・NOTESDESIGNER・LYRICS・BGIMAGE・BGMOVIE など): 文字列の色
//       数のヘッダー (BPM・OFFSET・DEMOSTART・SONGVOL・SEVOL・LEVEL・SCOREINIT・SCOREDIFF・TOTAL など): 数の色
//       BALLOON: 数の並び (数は数の色・',' は記号の色)
//       COURSE: 言葉の色。そのほかのヘッダー: 下の「式」の規則 (ただし音符の色にはしない)
//   - #START〜#END の中のほかの行: 音符の行。音符の数字 1 つずつ種類の色 (0: 薄い灰・1: ドン (赤)・2: カッ (青)・3/4: 大ドン・大カッ (濃い赤・濃い青)・5/8: 連打 (黄)・6/7/9: 大連打・風船 (濃い橙))、
//     ',' は記号の色。連打・風船の区間 (5〜7・9 から次の 0 でない数字まで。50008 など) の中の 0 は、区間の頭 (5・6・7・9) と同じ色
//     (行をまたいでも続く。前の行をさかのぼって、区間の中かを決める)
//   - #START〜#END の外のほかの行: 下の「式」の規則
// 式の規則: "…" は文字列、数 (1.5・-2・1e-3 など) は数、Math.sin・NowValue.Scroll のような名前は組み込みの名前、
//   in・int・double・Define・Write などは言葉、ほかの名前は名前、( ) , ~ + - * / などの記号は記号の色
// TJA と TMG で違うのは、言葉 (キーワード) の一覧だけ
class ChartHighlight {
public:
	ChartHighlight() = delete;
	// 譜面の言語の定義 (tmg: .tmg なら true)
	static TextEditor::LanguageDefinition Language(bool tmg);
	// 色 (ImGuiColorTextEdit の暗い色を元に、上の規則の色を入れたもの)
	static TextEditor::Palette Colors();
	// 行が #START か #END の命令か (書き換えたら、後ろの行の色が変わる。ChartEditor が全部を色分けし直す)
	static bool IsBlockBoundary(std::string_view line);
	// 音符の行を読んで、入っている連打・風船の区間の頭の数字 (5・6・7・9。外なら 0) を進める (inside: #START〜#END の中。命令・ヘッダーの行なら変えない)。
	// 行の終わりの区間 (ChartEditor が、書き換えで後ろの行の区間が変わったかを見て、全部を色分けし直す)
	static void AdvanceRoll(std::string_view line, bool inside, char& roll);
	// 言葉 (キーワード) の色にする名前 (tmg: .tmg なら true。入力の候補にも出す)
	static std::vector<std::string_view> Keywords(bool tmg);
};

} // namespace tmg
#endif
