#pragma once
// 譜面エディターのテキスト欄: 行番号・色分け・行の畳み・複数のカーソルと矩形選択・元に戻す。動きは VS Code に合わせる。
//
// カーソルは、いつも 1 つ以上の一覧で持つ (1 つのときも、処理は同じ)。書き換えはどれも「書き換えの一覧」(Edit) にして Apply に渡し、
// 変わった行をまとめて 1 つの記録にする (元に戻す・やり直すときは、その行を入れ替える)。
// 矩形選択は、行ごとにカーソルを作ったもの。作った後は、それぞれがふつうのカーソルとして動く。
// 色は、行を渡して決めてもらう (Colorizer)。文字の色は番号で持ち、描くときに TextColors から引く。
//
// ImGuiColorTextEdit (BalazsJako。MIT。third_party/ImGuiColorTextEdit) に手を入れて使っていたものを、gui::Gui 用に書き直した。
#include "Gui/Gui.h"

#include <array>
#include <compare>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

namespace tmg::gui {

// 文の中の位置 (0 から)。列は、タブを次のタブの位置まで、ほかの 1 文字を 1 列と数える。
// 文の外を指してもよい (使うときに、行の終わり・文の終わりに直す)
class TextPos {
public:
	int line = 0, column = 0;
	constexpr TextPos() = default;
	constexpr TextPos(int l, int c) : line(l), column(c) {}
	constexpr auto operator<=>(const TextPos&) const = default;
};

class TextLine {
public:
	std::string text;                 // UTF-8 (改行は含まない)
	std::vector<std::uint8_t> colors; // text のバイトごとの色 (TextColors::text の番号)

	TextLine() = default;
	explicit TextLine(std::string value) : text(std::move(value)), colors(text.size()) {}

private:
	friend class TextEditor;
	float width_ = -1; // 描いたときの幅 (-1: まだ測っていない)
};

class TextColors {
public:
	std::vector<ColorA> text{ Rgba(220, 220, 220) }; // 文字 (番号は色分けが決める。0: 色分けの無い文字)
	ColorA background = 0, cursor = 0, selection = 0, error = 0, notice = 0, lineNumber = 0;
	ColorA line = 0, lineInactive = 0, lineEdge = 0; // カーソルのある行 (欄がキーを受けているとき・いないとき・枠)
};

// キーで行う操作 (動かすキー Left〜DocEnd は、Shift を足すと選びながら動かす)
enum class TextKey {
	Undo, Redo, Copy, Cut, Paste, SelectAll, Delete, Backspace, Overwrite, NewLine, Indent, Outdent,
	Left, Right, Up, Down, WordLeft, WordRight, PageUp, PageDown, LineStart, LineEnd, DocStart, DocEnd,
	ColumnLeft, ColumnRight, ColumnUp, ColumnDown, ColumnPageUp, ColumnPageDown, AddCursorAbove, AddCursorBelow,
	MoveLinesUp, MoveLinesDown, MoveTextLeft, MoveTextRight, AddNextOccurrence, SelectAllOccurrences, SingleCursor,
	Count
};
using TextKeyTable = std::array<std::vector<KeyChord>, (std::size_t)TextKey::Count>;

class TextEditor {
public:
	// 行 [from, to) の色 (TextLine::colors) を決める。ほかの行は見るだけ
	using Colorizer = void (*)(std::vector<TextLine>& lines, int from, int to);

	explicit TextEditor(Gui& ui) : ui_(ui) {}

	// ---- 見た目と設定 ----
	void SetColors(TextColors colors) { colors_ = std::move(colors); }
	void SetColorizer(Colorizer colorizer);
	void Recolorize() { Colorize(0, (int)lines_.size()); } // 全部の行を色分けし直す
	void SetTabSize(int columns) { tab_ = columns; }
	int GetTabSize() const { return tab_; }
	static TextKeyTable DefaultKeys();
	void SetKeys(const TextKeyTable* keys) { keys_ = keys; } // (持ち主が持っておく)
	// 行ごと写した文を覚えておく入れ物 (ほかの欄と共有する。貼り付けるとき、クリップボードの文がこれと同じなら、行の頭に入れる)
	void SetLineClipboard(std::string* shared) { lineClip_ = shared; }
	// 行 (0 から) の印と、乗せたときに出す文
	// 行の印 (地の色を変え、マウスを乗せると text を出す)。行は 0 から
	class LineMark {
	public:
		std::string text;
		bool error = true; // エラー (false: 知らせ)
	};
	void SetMarks(std::map<int, LineMark> marks) { marks_ = std::move(marks); }

	// ---- 描く (キーとマウスもここで受ける) ----
	void Render(std::string_view id, Vec2 size);
	// 直前の Render で、キーやマウスから書き換えたか
	bool IsTextChanged() const { return changed_; }
	bool IsFocused() const { return focused_; } // キーを受けているか (直前の Render のとき)
	// マウスが乗っている文字の位置 (直前の Render のもの。文字の上でなければ無し)
	const std::optional<TextPos>& GetHovered() const { return hovered_; }
	// カーソルの画面の位置 (直前の Render のもの。行の上の端) と、1 行の高さ
	Vec2 GetCursorScreenPosition() const { return cursorScreen_; }
	float GetLineHeight() const { return lineHeight_; }

	// ---- 文 ----
	void SetText(std::string_view text); // (元に戻す記録は消える)
	// 文を置き換えるが、見ている位置とカーソル・畳んでいる行は残す (ファイルが外で書き換えられて、読み直すとき)
	void SetTextKeepView(std::string_view text);
	int GetTotalLines() const { return (int)lines_.size(); }
	const std::string& GetLineText(int line) const; // (範囲の外なら空)
	std::vector<std::string> GetTextLines() const;
	// [start, end) を text に置き換える (1 回で元に戻せる)。カーソルは、入れた文の後ろへ
	void ReplaceRange(TextPos start, TextPos end, std::string text);
	// 選んでいるところ (どのカーソルも) を text に置き換える
	void ReplaceSelections(const std::string& text);
	// カーソルのある行 (選んでいる行) を、上 (-1)・下 (1) の行の向こうへ移す
	void MoveLines(int direction);

	// ---- カーソルと選んでいるところ ----
	TextPos GetCursorPosition() const { return Primary().caret; }
	void SetCursorPosition(TextPos at) { SetSelection(at, at); }
	// anchor から caret まで選ぶ (カーソルは caret に)
	void SetSelection(TextPos anchor, TextPos caret);
	void SetSelections(const std::vector<std::pair<TextPos, TextPos>>& ranges); // (1 つ目が主なカーソル)
	void SelectAll();
	bool HasSelection() const;
	TextPos GetSelectionStart() const { return cursors_.front().Start(); }
	TextPos GetSelectionEnd() const { return cursors_.back().End(); }
	std::string GetSelectedText() const; // (いくつもあれば、改行でつなぐ)
	int GetCursorCount() const { return (int)cursors_.size(); }
	bool HasManyCursors() const { return cursors_.size() > 1; }
	int GetSelectionVersion() const { return selectionVersion_; } // (カーソルが変わるたびに増える)

	void Copy();
	void Cut();
	void Paste();
	bool CanUndo() const { return undoIndex_ > 0; }
	bool CanRedo() const { return undoIndex_ < records_.size(); }
	void Undo();
	void Redo();

	// ---- 行の畳み ----
	// 畳める範囲 (行 [first, last]。first の行は見せて、その次から last までを畳む)。文を書き換えるたびに渡し直す
	// (畳んでいる範囲は、始まりの行から始まる範囲が無くなったら開く)
	void SetFoldRegions(std::vector<std::pair<int, int>> regions);
	void ToggleFold(int line);
	void FoldAll();
	void UnfoldAll();
	bool IsFolded(int line) const { return folded_.contains(line); }
	bool HasFolds() const { return !folded_.empty(); }

private:
	class Cursor {
	public:
		TextPos anchor, caret; // 選び始めた位置と、今の位置 (同じなら選んでいない)
		float x = -1;          // 上下へ動かすときの横の位置 (px。-1 なら今の列から)
		bool primary = false;  // 主なカーソル (Esc で残る・行や列の表示に使う)

		TextPos Start() const { return (std::min)(anchor, caret); }
		TextPos End() const { return (std::max)(anchor, caret); }
		bool Empty() const { return anchor == caret; }
	};
	// 書き換え 1 つ: [start, end) を text にする
	class Edit {
	public:
		TextPos start, end;
		std::string text;
	};
	// 書き換えた後のカーソル
	enum class After {
		Collapse, // 書き換え (カーソルの順に 1 つずつ) の終わり
		Keep,     // 元の文字の所のまま
		Carry,    // Keep と同じだが、選んでいるところの始まりに入れた文は、選んでいるところの外
		Push,     // Keep と同じだが、そこに入れた文の後ろ
	};
	// 元に戻す記録: 行 [line, line + removed の行数) を added に替えた
	class Record {
	public:
		int line = 0;
		std::vector<std::string> removed, added;
		std::vector<Cursor> before, after;
	};
	enum class Unit { Character, Word, Line }; // マウスで選ぶ単位
	enum class Move { Left, Right, Up, Down, PageUp, PageDown, Home, End, Top, Bottom };

	// ---- 位置 (TextEditor.cpp) ----
	std::string_view LineView(int line) const { return lines_[(std::size_t)line].text; }
	int LastLine() const { return (int)lines_.size() - 1; }
	int NextStop(int column) const { return (column / tab_ + 1) * tab_; }
	int IndexOf(TextPos at) const;               // 行の中のバイトの位置
	int ColumnOf(int line, int index) const;
	int MaxColumn(int line) const { return ColumnOf(line, (int)LineView(line).size()); }
	TextPos LineEnd(int line) const { return { line, MaxColumn(line) }; }
	TextPos Clamp(TextPos at) const;
	std::string TextOf(TextPos start, TextPos end) const;
	float Step(float x, std::string_view character) const; // 横の位置 x に character を置いた後の、横の位置
	float XOf(TextPos at) const;                 // 行の頭からの幅
	int ColumnAt(int line, float x) const;       // x に一番近い、文字の境目
	float WidthOf(int line);
	int NextColumn(TextPos at, int direction) const;
	int WordColumn(TextPos at, int direction) const; // direction の向きの、語の端
	std::pair<TextPos, TextPos> WordAt(TextPos at) const; // at のところの語 (無ければ、どちらも at)
	bool IsWholeWord(TextPos start, TextPos end) const;
	std::vector<std::pair<TextPos, TextPos>> FindAll(const std::string& text, bool wholeWord) const;

	// ---- 畳み ----
	int RegionEnd(int line) const;               // line から始まる範囲の終わりの行 (無ければ -1)
	void UpdateRows() const;
	int RowOf(int line) const;                   // 行 → 見える行 (畳んだ中の行は、範囲の始まりの行)
	int LineOf(int row) const;                   // 見える行 → 行
	int RowCount() const;
	int RowEnd(int line) const;                  // line の見える行の、畳んだ中も含めた終わりの行
	void Reveal(int line);                       // 畳んだ中なら開く

	// ---- 書き換え ----
	void Apply(std::vector<Edit> edits, After after, const std::vector<Cursor>* cursors = nullptr);
	void ReplaceLines(int line, int count, const std::vector<std::string>& with);
	void Restore(const Record& record, bool redo);
	void Colorize(int from, int to);
	void ColorizeSome();
	void Type(std::string_view text, bool overwrite);
	void Tab(bool outdent);
	void Erase(int direction);
	void Paste(std::string text);
	void MoveText(int direction);
	std::string& LineClip() { return lineClip_ != nullptr ? *lineClip_ : ownLineClip_; }

	// ---- カーソル ----
	const Cursor& Primary() const;
	void SetCursors(std::vector<Cursor> next);
	void AddPrimary(Cursor cursor);
	void ToggleCursor(TextPos at);
	void AddCursors(int direction);
	void AddNextOccurrence();
	void SelectAllOccurrences();
	void MoveCursors(Move move, bool select, bool word);
	TextPos Moved(const Cursor& cursor, Move move, bool select, bool word, float& x) const;
	void ShowLater(TextPos at);

	// ---- 矩形 ----
	void PrepareBox();                           // 始まりが決まっていなければ、主なカーソルから
	void UpdateBox();                            // 始まりと今の位置から、行ごとのカーソルを作り直す
	void ExtendBox(int dx, int dy);

	// ---- 入力と描画 (TextEditorView.cpp。Render の間だけ使う) ----
	void Measure();
	void HandleKeys();
	void Run(TextKey key, bool select);
	void HandleMouse();
	void PressAt(TextPos at, Unit unit);
	void DragTo(TextPos at);
	void StartBox(Vec2 mouse);
	void ScrollByDrag();
	std::pair<TextPos, TextPos> UnitAt(TextPos at, Unit unit) const;
	int LineAt(float y) const;                   // 画面の高さ y の行 (文の外なら、端の行)
	TextPos PlaceAt(Vec2 at) const;
	int PageRows() const { return (std::max)((int)(view_.Height() / lineHeight_) - 4, 1); }
	void UpdateHover();
	void ScrollToShow();
	void Draw();
	void DrawMargin(int line, float y);
	void DrawTextOf(int line, Vec2 at);
	void DrawSelections(int line, Vec2 at);
	void DrawCarets(int line, Vec2 at);

	Gui& ui_;
	TextColors colors_;
	Colorizer colorizer_ = nullptr;
	int tab_ = 4;
	const TextKeyTable* keys_ = nullptr;
	std::string* lineClip_ = nullptr;
	std::string ownLineClip_;
	std::map<int, LineMark> marks_;

	std::vector<TextLine> lines_ = std::vector<TextLine>(1); // (いつも 1 行以上)
	int colorFrom_ = 0, colorTo_ = 0;            // まだ色分けしていない行 [colorFrom_, colorTo_)
	std::vector<Record> records_;
	std::size_t undoIndex_ = 0;                  // 次に書く (やり直す) 記録の番号
	bool overwrite_ = false;                     // 上書き (Insert)

	std::vector<Cursor> cursors_ = std::vector<Cursor>(1); // (いつも 1 つ以上。文の順で、重ならない)
	int selectionVersion_ = 0;

	std::vector<std::pair<int, int>> regions_;   // 畳める範囲 (始まりの行の順)
	std::unordered_set<int> folded_;             // 畳んでいる範囲の始まりの行
	mutable std::vector<int> rowLine_, lineRow_; // 見える行と行の対応 (畳んでいなければ空)
	mutable bool rowsDirty_ = true;

	// 矩形: 始まりと今の行・横の位置 (px)。ほかの操作をしたら無効
	class Box {
	public:
		bool active = false;
		int fromLine = 0, toLine = 0;
		float fromX = 0, toX = 0;
	};
	Box box_;

	// マウスで選んでいる途中
	enum class Drag { None, Text, Box };
	Drag drag_ = Drag::None;
	int dragButton_ = MouseLeft;
	Unit dragUnit_ = Unit::Character;
	std::pair<TextPos, TextPos> dragFrom_;       // 押したところの文字・語・行
	bool addedByAlt_ = false;                    // Alt を押しながら押して、カーソルを足した (動かしたら、そこから矩形)
	double clickTime_ = -10;                     // ダブルクリックの時刻 (続けて押したら、行を選ぶ)

	// 描いたときのもの
	bool changed_ = false;
	std::optional<TextPos> hovered_;
	Vec2 cursorScreen_;
	Rect view_;                                  // 見える範囲
	Vec2 origin_;                                // 文の左上 (送った分を引いた、画面の位置)
	bool focused_ = false;                       // キーを受けているか
	int fontVersion_ = -1;                       // 幅を測ったフォント
	float lineHeight_ = 16, charWidth_ = 8, spaceWidth_ = 8;
	float textLeft_ = 0;                         // 行番号と畳む印の幅 (文は、その右から)
	float widest_ = -1;                          // 一番長い行の幅 (-1: 測り直す)
	std::optional<TextPos> show_;                // 見えるように送る位置
	bool toTop_ = false;
	bool restBlink_ = true;                      // カーソルを、出したところから点滅し直す
	double blinkFrom_ = 0;
};

} // namespace tmg::gui
