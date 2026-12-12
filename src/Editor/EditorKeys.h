#pragma once
#include "Platform.h"

#if TMG_EDITOR

#include <TextEditor.h>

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

// 割り当ての組 (同じ組か、全体のものとだけ、ぶつかりを確かめる)
enum class EditorKeyGroup { Global, Text, Transform, Notes, Explorer, Count };

// 譜面エディターのキーの割り当て (プリファレンスの「キー」で変える。editor_layout.ini の [TMGEditor][Keys] に、既定と違うものだけ残す)。
// テキストの部品が受けるキー (TextEditor::TmgKey) も、ここで決めて表 (TextTable) にして渡す
class EditorKeymap {
public:
	class Info {
	public:
		const char* id;         // editor_layout.ini の名前
		const char* label;      // 訳す文
		EditorKeyGroup group;
		int text;               // テキストの部品の TextEditor::TmgKey の番号 (-1: 渡さない。既定は部品のもの)
		bool shift;             // Shift を足して押しても (選びながら動かす・細かく)
		ImGuiKeyChord defaults[2];
	};
	static const Info& InfoOf(EditorKey key);
	static std::vector<ImGuiKeyChord> Defaults(EditorKey key);
	static const char* GroupName(EditorKeyGroup group); // 訳す文

	EditorKeymap();
	const std::vector<ImGuiKeyChord>& Chords(EditorKey key) const { return chords_[(size_t)key]; }
	void Set(EditorKey key, std::vector<ImGuiKeyChord> chords);
	void Reset(EditorKey key) { Set(key, Defaults(key)); }
	bool IsDefault(EditorKey key) const { return Chords(key) == Defaults(key); }
	// 押したか (修飾キーまで同じもの。Info::shift なら Shift を足しても: そのとき *shifted を true に)。repeat: 押し続けたときも
	bool Pressed(EditorKey key, bool repeat = false, bool* shifted = nullptr) const;
	// Dear ImGui のショートカットとして押したか (どのウィンドウでも。文を入力している欄が先に受ける)
	bool Shortcut(EditorKey key, bool repeat = false) const;
	// 見せる名前 (いくつかあれば最初のもの。無ければ空)
	std::string Name(EditorKey key) const;
	static std::string ChordName(ImGuiKeyChord chord); // 見せる名前 ("Ctrl+S"・"Alt+↑")
	static std::string ChordId(ImGuiKeyChord chord);   // ファイルに書く名前 (Dear ImGui のキーの名前。"Alt+UpArrow")
	static std::optional<ImGuiKeyChord> ParseChord(std::string_view text);
	// chord を key に割り当てたとき、同じ割り当てを持つほかの操作 (同じ組か、どちらかが全体のもの)
	std::vector<EditorKey> Conflicts(EditorKey key, ImGuiKeyChord chord) const;
	const TextEditor::TmgKeyTable& TextTable() const { return text_; }
	// editor_layout.ini の 1 行 ("id=Ctrl+S|F12"。空なら割り当て無し) と、書く行 (既定と違うものだけ)
	void Read(std::string_view id, std::string_view value);
	std::string Write() const;

private:
	std::array<std::vector<ImGuiKeyChord>, (size_t)EditorKey::Count> chords_;
	TextEditor::TmgKeyTable text_;
	void UpdateText();
};

} // namespace tmg

#endif
