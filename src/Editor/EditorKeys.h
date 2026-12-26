#pragma once
#include "Platform.h"

namespace tmg {

// 譜面エディターのキーの割り当てで決める操作
enum class EditorKey {
	// 全体
	Save, Play, SeekToCursor, Follow, Undo, Redo, Copy, Cut, Paste, SelectAll, Find, Replace, FindNext, FindPrevious, CloseTab,
	StepBack, StepForward, StepBackMore, StepForwardMore,
	// テキスト
	GoToDefinition, Complete, Delete, Backspace, Overwrite, NewLine, Indent, Outdent,
	Left, Right, Up, Down, WordLeft, WordRight, PageUp, PageDown, LineStart, LineEnd, DocStart, DocEnd,
	ColumnLeft, ColumnRight, ColumnUp, ColumnDown, ColumnPageUp, ColumnPageDown, AddCursorAbove, AddCursorBelow,
	MoveLinesUp, MoveLinesDown, MoveTextLeft, MoveTextRight, AddNextOccurrence, SelectAllOccurrences, SingleCursor,
	// トランスフォーム
	ToolSelect, ToolMove, ToolScroll, ToolRotate, ToolScale, ToolColor, CombineSame, CombineAdd, CombineLerp,
	GameScreen, FocusNote, TransformApply, TransformCancel, NudgeLeft, NudgeRight, NudgeUp, NudgeDown,
	// ノーツエディター
	NoteDon, NoteKa, NoteBigDon, NoteBigKa, NoteRoll, NoteBigRoll, NoteBalloon, CommandBpm, CommandMeasure, CommandScroll, NotesBranch, NotesCancel,
	// エクスプローラー
	ExplorerRename, ExplorerTrash,
	Count
};

} // namespace tmg

#if TMG_EDITOR

#include "Gui/TextEditor.h"

namespace tmg {

// 割り当ての組 (同じ組か、全体のものとだけ、ぶつかりを確かめる)
enum class EditorKeyGroup { Global, Text, Transform, Notes, Explorer, Count };

// 譜面エディターのキーの割り当て (プリファレンスの「キー」で変える。editor_layout.ini の [TMGEditor][Keys] に、既定と違うものだけ残す)。
// テキスト欄が受けるキー (gui::TextKey) も、ここで決めて表 (TextTable) にして渡す
class EditorKeymap {
public:
	class Info {
	public:
		const char* id;         // editor_layout.ini の名前
		const char* label;      // 訳す文
		EditorKeyGroup group;
		int text;               // テキスト欄の gui::TextKey の番号 (-1: 渡さない。既定は欄のもの)
		bool shift;             // Shift を足して押しても (選びながら動かす・細かく)
		gui::KeyChord defaults[2];
	};
	static const Info& InfoOf(EditorKey key);
	static std::vector<gui::KeyChord> Defaults(EditorKey key);
	static const char* GroupName(EditorKeyGroup group); // 訳す文

	EditorKeymap();
	const std::vector<gui::KeyChord>& Chords(EditorKey key) const { return chords_[(size_t)key]; }
	void Set(EditorKey key, std::vector<gui::KeyChord> chords);
	void Reset(EditorKey key) { Set(key, Defaults(key)); }
	bool IsDefault(EditorKey key) const { return Chords(key) == Defaults(key); }
	// 押したか (修飾キーまで同じもの。Info::shift なら Shift を足しても: そのとき *shifted を true に)。repeat: 押し続けたときも
	bool Pressed(const gui::Gui& ui, EditorKey key, bool repeat = false, bool* shifted = nullptr) const;
	// ショートカットとして押したか (どのパネルでも。文字入力欄に入力している間は、欄が使うものを除く)
	bool Shortcut(const gui::Gui& ui, EditorKey key, bool repeat = false) const;
	// 見せる名前 (いくつかあれば最初のもの。無ければ空)
	std::string Name(EditorKey key) const;
	static std::string ChordName(gui::KeyChord chord); // 見せる名前 ("Ctrl+S"・"Alt+↑")
	static std::string ChordId(gui::KeyChord chord);   // ファイルに書く名前 ("Alt+UpArrow")
	static std::optional<gui::KeyChord> ParseChord(std::string_view text);
	// chord を key に割り当てたとき、同じ割り当てを持つほかの操作 (同じ組か、どちらかが全体のもの)
	std::vector<EditorKey> Conflicts(EditorKey key, gui::KeyChord chord) const;
	const gui::TextKeyTable& TextTable() const { return text_; }
	// editor_layout.ini の 1 行 ("id=Ctrl+S|F12"。空なら割り当て無し) と、書く行 (既定と違うものだけ)
	void Read(std::string_view id, std::string_view value);
	std::string Write() const;

private:
	std::array<std::vector<gui::KeyChord>, (size_t)EditorKey::Count> chords_;
	gui::TextKeyTable text_;
	void UpdateText();
};

} // namespace tmg

#endif
