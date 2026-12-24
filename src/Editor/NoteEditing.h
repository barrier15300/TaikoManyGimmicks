#pragma once
#include "Platform.h"
#include "Editor/ChartSourceMap.h"

namespace tmg {

// 譜面エディター: GUI のエディター (音符のエディター・トランスフォーム) が譜面を書き換えるときの、文 (音符の行) の書き換え
//
// 譜面の文をただ 1 つの元にする (書き換えた文を保存して、いつもの読み直しで譜面に反映する)。
//
// 音符 (Apply・SetNote): 1 小節を grid 等分したときの position 番目に、音符 type ('1'〜'9'。'0' で消す) を置く:
//   - その位置が今の小節の文字の位置と重なれば (position × 文字の数 が grid で割り切れれば)、その文字だけを書き換える
//   - 重ならなければ、小節の文字の数を grid との最小公倍数にそろえる: 今の文字の後ろに '0' を足して並べ直す
//     (どの文字も、行の切れ目 (行の間の命令の位置) も時刻は変わらない)。そろえた数が MaxSlots を超えるならやめる
//   - 空の小節 (",") には grid 個の文字を入れる
//   - 消すとき、その位置に文字が無ければ (今の文字の間なら) 何もしない
//   小節を並べ直した後に文字を減らす (まとめる) ことはしない (書いた人の分け方を残す)
// 連打・風船は、始まりと終わりの 2 つの位置 (別の小節でもよい) を 1 回で書き換える。間の音符は消す
//   (連打の間に音符があると、そこで連打が終わるため)。そのために、小節ごとの書き換え (MeasureChange) を並べて渡す
//
// 命令 (InsertCommands): 音符の文字の前 (と後ろ) に、命令の行を入れる (音符の行は、その文字の前で分ける)。
//   すぐ上 (下) に続いている同じ名前の命令 (kinds に挙げたものだけ) があれば、足さずにその行を書き換える
//   (同じ音符を何度も動かしても、命令の行が増えていかない。間の空の行・コメント・ほかの命令は飛ばす)。いくつかの音符にまとめて入れられる
class NoteEditing {
public:
	NoteEditing() = delete;
	static inline constexpr int MaxSlots = 1536;

	// 書き換えた結果: [firstLine, lastLine] の行を lines に置き換える (行の数は変わることがある)
	class Edit {
	public:
		int firstLine = 0;
		int lastLine = 0;
		std::vector<std::string> lines;
	};
	enum class Error { None, NothingToDo, TextChanged, TooFine };

	// 1 つの小節への書き換え: grid 等分の位置 [clearFrom, clearTo) にある音符を消してから、notes を置く
	class MeasureChange {
	public:
		const ChartSourceMap::Measure* measure = nullptr;
		int grid = 1;
		int clearFrom = 0;
		int clearTo = 0;
		std::vector<std::pair<int, char>> notes; // (位置, 音符)
		bool ensureSlots = false; // notes の位置に文字が無ければ、'0' でも小節の文字を増やして作る (命令をその位置に入れるため)
	};

	// lines: 文 (map を作ったときと同じもの)。changes: 1 つの小節 (同じ行) は 1 回だけ。結果は edit に入れる
	static Error Apply(const std::vector<std::string>& lines, std::span<const MeasureChange> changes, Edit& edit);
	// 音符 1 つ
	static Error SetNote(const std::vector<std::string>& lines, const ChartSourceMap::Measure& measure, int grid, int position, char type, Edit& edit);
	// 文字の位置 slots をすべて '0' にする (連打の始まりと終わりを一緒に消すときなど)
	static Error ClearSlots(const std::vector<std::string>& lines, std::span<const ChartSourceMap::Slot> slots, Edit& edit);
	// 小節の position 番目 (grid 等分) にある音符の文字 (その位置に文字が無ければ '0')
	static char NoteAt(const std::vector<std::string>& lines, const ChartSourceMap::Measure& measure, int grid, int position);

	// 1 つの音符の文字 slot の前後に入れる命令
	class CommandInsert {
	public:
		ChartSourceMap::Slot slot;
		std::vector<std::string> before;      // 音符の前: すぐ上に同じ名前の命令 (kinds) があれば、その行を書き換える
		std::vector<std::string> block;       // その後ろ (音符のすぐ前) に、そのまま入れる行 (GRADATION を始める命令)
		std::vector<std::string> afterBlock;  // 音符のすぐ後ろ (行に残るのが 0 と ',' だけなら、その行の後ろ) に、そのまま入れる行 (#GRADATION(End))
		std::vector<std::string> after;       // その後ろ: すぐ下に同じ名前の命令があれば、その行を書き換える
		bool gradation = false;               // GRADATION を入れ直す・消す: すぐ上の #GRADATION(Set, …) 〜 #GRADATION(Start) を取り除いてから入れる
		bool gradationEnd = false;            // すぐ下の #GRADATION(End) を取り除いてから入れる
		std::vector<std::string> removed;     // すぐ上から消す命令の名前 (命令で打ち消せないもの: #JPOSSCROLL を外したとき)
	};
	// kinds: すぐ上・下に続いていれば書き換えてよい命令の名前 ("#SCROLL" など。before・after の命令はこの中のもの)
	static Error InsertCommands(const std::vector<std::string>& lines, std::span<const CommandInsert> items, std::span<const std::string_view> kinds, Edit& edit);
	// 行の命令の名前 ("#SCROLL" など。命令の行でなければ空)
	static std::string_view CommandNameOf(std::string_view line);
	// 音符の行 line の、column の文字より後ろに音符が無いか ('0' と、1 つまでの ',' と、コメントだけ)。
	// 無ければ InsertCommands は、行を分けずに、その行の後ろに after の命令を入れる
	static bool QuietAfter(std::string_view line, size_t column);
	// lines に edit を当てた全体の文
	static std::vector<std::string> Applied(const std::vector<std::string>& lines, const Edit& edit);
	// before から after への書き換え (前後の同じ行を除いたもの。行を消すだけのときは、隣の行を 1 つ含める)。同じなら false
	static bool Diff(const std::vector<std::string>& before, const std::vector<std::string>& after, Edit& edit);
	// 2 つの文字の間 (別の行にあるとき、その間の行) の命令の名前
	static std::vector<std::string_view> CommandsBetween(const std::vector<std::string>& lines, const ChartSourceMap::Slot& a, const ChartSourceMap::Slot& b);
	// それより前に書いた命令の効き目が切れる・どう変わるか分からない命令か (分岐の段・GRADATION・#RESETCOMMAND・#INCLUDE・重ねる範囲の境目など)
	static bool IsBoundary(std::string_view name);
};

} // namespace tmg
