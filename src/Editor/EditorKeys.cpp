#include "Editor/EditorKeys.h"

#if TMG_EDITOR

#include "Util/Localization.h"
#include "Util/Text.h"

namespace tmg {

namespace {

using gui::KeyChord;
using gui::KeyOf;
using K = gui::TextKey;
using G = EditorKeyGroup;
constexpr int T(K key) { return (int)key; }

// 操作ごとの名前と既定 (EditorKey の並び)
constexpr EditorKeymap::Info kInfos[] = {
	{ "Save", TrKey("保存 (トランスフォームなら適用)"), G::Global, -1, false, { gui::Ctrl | gui::Key::S } },
	{ "Play", TrKey("カーソルの小節から再生"), G::Global, -1, false, { (KeyChord)gui::Key::F5 } },
	{ "SeekToCursor", TrKey("タイムラインをカーソルの位置へ"), G::Global, -1, false, { gui::Shift | gui::Key::F5 } },
	{ "Follow", TrKey("今の時刻を追いかける"), G::Global, -1, false, { gui::Ctrl | gui::Key::L } },
	{ "Undo", TrKey("元に戻す"), G::Global, T(K::Undo), false, {} },
	{ "Redo", TrKey("やり直す"), G::Global, T(K::Redo), false, {} },
	{ "Copy", TrKey("コピー"), G::Global, T(K::Copy), false, {} },
	{ "Cut", TrKey("切り取り"), G::Global, T(K::Cut), false, {} },
	{ "Paste", TrKey("貼り付け"), G::Global, T(K::Paste), false, {} },
	{ "SelectAll", TrKey("すべて選択"), G::Global, T(K::SelectAll), false, {} },
	{ "Find", TrKey("検索"), G::Global, -1, false, { gui::Ctrl | gui::Key::F } },
	{ "Replace", TrKey("置換"), G::Global, -1, false, { gui::Ctrl | gui::Key::H } },
	{ "FindNext", TrKey("次を検索"), G::Global, -1, false, { (KeyChord)gui::Key::F3 } },
	{ "FindPrevious", TrKey("前を検索"), G::Global, -1, false, { gui::Shift | gui::Key::F3 } },
	{ "CloseTab", TrKey("タブを閉じる"), G::Global, -1, false, { gui::Ctrl | gui::Key::W } },
	{ "StepBack", TrKey("1 コマ戻る"), G::Global, -1, false, { (KeyChord)gui::Key::Comma } },
	{ "StepForward", TrKey("1 コマ進む"), G::Global, -1, false, { (KeyChord)gui::Key::Period } },
	{ "StepBackMore", TrKey("10 コマ戻る"), G::Global, -1, false, { gui::Shift | gui::Key::Comma } },
	{ "StepForwardMore", TrKey("10 コマ進む"), G::Global, -1, false, { gui::Shift | gui::Key::Period } },
	{ "GoToDefinition", TrKey("定義へ移る (#VARIABLE・#FUNCTION・#INCLUDE)"), G::Text, -1, false, { (KeyChord)gui::Key::F12 } },
	{ "Complete", TrKey("入力の候補を出す"), G::Text, -1, false, { gui::Ctrl | gui::Key::Space } },
	{ "Delete", TrKey("後ろの 1 文字を消す"), G::Text, T(K::Delete), false, {} },
	{ "Backspace", TrKey("前の 1 文字を消す"), G::Text, T(K::Backspace), false, {} },
	{ "Overwrite", TrKey("上書きの切り替え"), G::Text, T(K::Overwrite), false, {} },
	{ "NewLine", TrKey("改行"), G::Text, T(K::NewLine), false, {} },
	{ "Indent", TrKey("字下げ (Tab)"), G::Text, T(K::Indent), false, {} },
	{ "Outdent", TrKey("字下げを戻す"), G::Text, T(K::Outdent), false, {} },
	{ "Left", TrKey("左へ"), G::Text, T(K::Left), true, {} },
	{ "Right", TrKey("右へ"), G::Text, T(K::Right), true, {} },
	{ "Up", TrKey("上へ"), G::Text, T(K::Up), true, {} },
	{ "Down", TrKey("下へ"), G::Text, T(K::Down), true, {} },
	{ "WordLeft", TrKey("前の語へ"), G::Text, T(K::WordLeft), true, {} },
	{ "WordRight", TrKey("次の語へ"), G::Text, T(K::WordRight), true, {} },
	{ "PageUp", TrKey("1 画面上へ"), G::Text, T(K::PageUp), true, {} },
	{ "PageDown", TrKey("1 画面下へ"), G::Text, T(K::PageDown), true, {} },
	{ "LineStart", TrKey("行の頭へ"), G::Text, T(K::LineStart), true, {} },
	{ "LineEnd", TrKey("行の終わりへ"), G::Text, T(K::LineEnd), true, {} },
	{ "DocStart", TrKey("文の頭へ"), G::Text, T(K::DocStart), true, {} },
	{ "DocEnd", TrKey("文の終わりへ"), G::Text, T(K::DocEnd), true, {} },
	{ "ColumnLeft", TrKey("矩形を左へ広げる"), G::Text, T(K::ColumnLeft), false, {} },
	{ "ColumnRight", TrKey("矩形を右へ広げる"), G::Text, T(K::ColumnRight), false, {} },
	{ "ColumnUp", TrKey("矩形を上へ広げる"), G::Text, T(K::ColumnUp), false, {} },
	{ "ColumnDown", TrKey("矩形を下へ広げる"), G::Text, T(K::ColumnDown), false, {} },
	{ "ColumnPageUp", TrKey("矩形を 1 画面上へ広げる"), G::Text, T(K::ColumnPageUp), false, {} },
	{ "ColumnPageDown", TrKey("矩形を 1 画面下へ広げる"), G::Text, T(K::ColumnPageDown), false, {} },
	{ "AddCursorAbove", TrKey("上の行にカーソルを足す"), G::Text, T(K::AddCursorAbove), false, {} },
	{ "AddCursorBelow", TrKey("下の行にカーソルを足す"), G::Text, T(K::AddCursorBelow), false, {} },
	{ "MoveLinesUp", TrKey("行を上へ移す"), G::Text, T(K::MoveLinesUp), false, {} },
	{ "MoveLinesDown", TrKey("行を下へ移す"), G::Text, T(K::MoveLinesDown), false, {} },
	{ "MoveTextLeft", TrKey("選んだ文を左へ移す"), G::Text, T(K::MoveTextLeft), false, {} },
	{ "MoveTextRight", TrKey("選んだ文を右へ移す"), G::Text, T(K::MoveTextRight), false, {} },
	{ "AddNextOccurrence", TrKey("同じ文の次にもカーソルを足す"), G::Text, T(K::AddNextOccurrence), false, {} },
	{ "SelectAllOccurrences", TrKey("同じ文を全部選ぶ"), G::Text, T(K::SelectAllOccurrences), false, {} },
	{ "SingleCursor", TrKey("カーソルを 1 つに戻す"), G::Text, T(K::SingleCursor), false, {} },
	{ "ToolSelect", TrKey("道具: 選ぶ"), G::Transform, -1, false, { (KeyChord)gui::Key::Q } },
	{ "ToolMove", TrKey("道具: 動かす"), G::Transform, -1, false, { (KeyChord)gui::Key::W } },
	{ "ToolScroll", TrKey("道具: 向き"), G::Transform, -1, false, { (KeyChord)gui::Key::E } },
	{ "ToolRotate", TrKey("道具: 回す"), G::Transform, -1, false, { (KeyChord)gui::Key::R } },
	{ "ToolScale", TrKey("道具: 大きさ"), G::Transform, -1, false, { (KeyChord)gui::Key::T } },
	{ "ToolColor", TrKey("道具: 色"), G::Transform, -1, false, { (KeyChord)gui::Key::Y } },
	{ "CombineSame", TrKey("値の変え方: 同じ値"), G::Transform, -1, false, { (KeyChord)gui::Key::D1, (KeyChord)gui::Key::Keypad1 } },
	{ "CombineAdd", TrKey("値の変え方: 足す"), G::Transform, -1, false, { (KeyChord)gui::Key::D2, (KeyChord)gui::Key::Keypad2 } },
	{ "CombineLerp", TrKey("値の変え方: 少しずつ"), G::Transform, -1, false, { (KeyChord)gui::Key::D3, (KeyChord)gui::Key::Keypad3 } },
	{ "GameScreen", TrKey("ゲームの画面の切り替え"), G::Transform, -1, false, { (KeyChord)gui::Key::B } },
	{ "FocusNote", TrKey("選んだ音符の判定の時刻へ"), G::Transform, -1, false, { (KeyChord)gui::Key::F } },
	{ "TransformApply", TrKey("適用"), G::Transform, -1, false, { (KeyChord)gui::Key::Enter, (KeyChord)gui::Key::KeypadEnter } },
	{ "TransformCancel", TrKey("つまむのをやめる・選ぶのをやめる"), G::Transform, -1, false, { (KeyChord)gui::Key::Escape } },
	{ "NudgeLeft", TrKey("値を刻みずつ: 左"), G::Transform, -1, true, { (KeyChord)gui::Key::LeftArrow } },
	{ "NudgeRight", TrKey("値を刻みずつ: 右"), G::Transform, -1, true, { (KeyChord)gui::Key::RightArrow } },
	{ "NudgeUp", TrKey("値を刻みずつ: 上"), G::Transform, -1, true, { (KeyChord)gui::Key::UpArrow } },
	{ "NudgeDown", TrKey("値を刻みずつ: 下"), G::Transform, -1, true, { (KeyChord)gui::Key::DownArrow } },
	{ "NoteDon", TrKey("音符: ドン"), G::Notes, -1, false, { (KeyChord)gui::Key::D1, (KeyChord)gui::Key::Keypad1 } },
	{ "NoteKa", TrKey("音符: カッ"), G::Notes, -1, false, { (KeyChord)gui::Key::D2, (KeyChord)gui::Key::Keypad2 } },
	{ "NoteBigDon", TrKey("音符: 大ドン"), G::Notes, -1, false, { (KeyChord)gui::Key::D3, (KeyChord)gui::Key::Keypad3 } },
	{ "NoteBigKa", TrKey("音符: 大カッ"), G::Notes, -1, false, { (KeyChord)gui::Key::D4, (KeyChord)gui::Key::Keypad4 } },
	{ "NoteRoll", TrKey("音符: 連打"), G::Notes, -1, false, { (KeyChord)gui::Key::D5, (KeyChord)gui::Key::Keypad5 } },
	{ "NoteBigRoll", TrKey("音符: 大連打"), G::Notes, -1, false, { (KeyChord)gui::Key::D6, (KeyChord)gui::Key::Keypad6 } },
	{ "NoteBalloon", TrKey("音符: 風船"), G::Notes, -1, false, { (KeyChord)gui::Key::D7, (KeyChord)gui::Key::Keypad7 } },
	{ "CommandBpm", TrKey("命令: BPM"), G::Notes, -1, false, { (KeyChord)gui::Key::D8, (KeyChord)gui::Key::Keypad8 } },
	{ "CommandMeasure", TrKey("命令: 拍子"), G::Notes, -1, false, { (KeyChord)gui::Key::D9, (KeyChord)gui::Key::Keypad9 } },
	{ "CommandScroll", TrKey("命令: スクロール"), G::Notes, -1, false, { (KeyChord)gui::Key::D0, (KeyChord)gui::Key::Keypad0 } },
	{ "NotesBranch", TrKey("書き換える分岐の切り替え"), G::Notes, -1, false, { (KeyChord)gui::Key::B } },
	{ "NotesCancel", TrKey("連打を置くのをやめる"), G::Notes, -1, false, { (KeyChord)gui::Key::Escape } },
	{ "ExplorerRename", TrKey("名前を変える"), G::Explorer, -1, false, { (KeyChord)gui::Key::F2 } },
	{ "ExplorerTrash", TrKey("ごみ箱へ移す"), G::Explorer, -1, false, { (KeyChord)gui::Key::Delete } },
};
static_assert(std::size(kInfos) == (size_t)EditorKey::Count);

// 修飾キーの名前 (書く順)
constexpr std::pair<gui::Mod, const char*> kMods[] = { { gui::Ctrl, "Ctrl" }, { gui::Shift, "Shift" }, { gui::Alt, "Alt" }, { gui::Super, "Super" } };

} // namespace

const EditorKeymap::Info& EditorKeymap::InfoOf(EditorKey key) { return kInfos[(size_t)key]; }

std::vector<KeyChord> EditorKeymap::Defaults(EditorKey key) {
	const Info& info = InfoOf(key);
	if (info.text >= 0) {
		static const gui::TextKeyTable kText = gui::TextEditor::DefaultKeys();
		return kText[(size_t)info.text];
	}
	std::vector<KeyChord> chords;
	for (const KeyChord chord : info.defaults) {
		if (chord != 0) { chords.push_back(chord); }
	}
	return chords;
}

const char* EditorKeymap::GroupName(EditorKeyGroup group) {
	constexpr const char* names[] = { TrKey("全体"), TrKey("テキスト"), TrKey("トランスフォーム"), TrKey("ノーツエディター"), TrKey("エクスプローラー") };
	static_assert(std::size(names) == (size_t)EditorKeyGroup::Count);
	return names[(size_t)group];
}

EditorKeymap::EditorKeymap() {
	for (size_t i = 0; i < chords_.size(); ++i) { chords_[i] = Defaults((EditorKey)i); }
	UpdateText();
}

void EditorKeymap::Set(EditorKey key, std::vector<KeyChord> chords) {
	chords_[(size_t)key] = std::move(chords);
	UpdateText();
}

void EditorKeymap::UpdateText() {
	for (size_t i = 0; i < chords_.size(); ++i) {
		const int text = InfoOf((EditorKey)i).text;
		if (text >= 0) { text_[(size_t)text] = chords_[i]; }
	}
}

bool EditorKeymap::Pressed(const gui::Gui& ui, EditorKey key, bool repeat, bool* shifted) const {
	const int mods = ui.Io().Mods();
	const bool shift = InfoOf(key).shift;
	for (const KeyChord chord : Chords(key)) {
		const int want = chord & gui::ModMask;
		if (!ui.IsKeyPressed(KeyOf(chord), repeat)) { continue; }
		if (want == mods || (shift && (want & gui::Shift) == 0 && (want | gui::Shift) == mods)) {
			if (shifted != nullptr) { *shifted = want != mods; }
			return true;
		}
	}
	return false;
}

bool EditorKeymap::Shortcut(const gui::Gui& ui, EditorKey key, bool repeat) const {
	return std::any_of(Chords(key).begin(), Chords(key).end(), [&](KeyChord chord) { return ui.Shortcut(chord, repeat); });
}

std::string EditorKeymap::Name(EditorKey key) const {
	const std::vector<KeyChord>& chords = Chords(key);
	return chords.empty() ? std::string() : ChordName(chords.front());
}

std::string EditorKeymap::ChordName(KeyChord chord) {
	std::string name;
	for (const auto& [mod, text] : kMods) {
		if ((chord & mod) != 0) { name += std::string(text) + "+"; }
	}
	switch (const gui::Key key = KeyOf(chord)) {
	case gui::Key::UpArrow: return name + "\xE2\x86\x91";
	case gui::Key::DownArrow: return name + "\xE2\x86\x93";
	case gui::Key::LeftArrow: return name + "\xE2\x86\x90";
	case gui::Key::RightArrow: return name + "\xE2\x86\x92";
	case gui::Key::Comma: return name + ",";
	case gui::Key::Period: return name + ".";
	case gui::Key::Escape: return name + "Esc";
	default: return name + (key == gui::Key::None ? "?" : gui::Gui::KeyName(key));
	}
}

std::string EditorKeymap::ChordId(KeyChord chord) {
	std::string name;
	for (const auto& [mod, text] : kMods) {
		if ((chord & mod) != 0) { name += std::string(text) + "+"; }
	}
	return name + gui::Gui::KeyName(KeyOf(chord));
}

std::optional<KeyChord> EditorKeymap::ParseChord(std::string_view text) {
	KeyChord chord = 0;
	const std::vector<std::string> parts = Text::Split(std::string(text), '+');
	if (parts.empty()) { return std::nullopt; }
	for (size_t i = 0; i + 1 < parts.size(); ++i) {
		const auto mod = std::find_if(std::begin(kMods), std::end(kMods), [&](const auto& item) { return parts[i] == item.second; });
		if (mod == std::end(kMods)) { return std::nullopt; }
		chord |= mod->first;
	}
	for (int key = (int)gui::Key::None + 1; key < (int)gui::Key::Count; ++key) {
		if (parts.back() == gui::Gui::KeyName((gui::Key)key)) { return chord | key; }
	}
	return std::nullopt;
}

std::vector<EditorKey> EditorKeymap::Conflicts(EditorKey key, KeyChord chord) const {
	std::vector<EditorKey> found;
	const EditorKeyGroup group = InfoOf(key).group;
	for (size_t i = 0; i < chords_.size(); ++i) {
		const EditorKeyGroup other = InfoOf((EditorKey)i).group;
		if ((EditorKey)i == key || (other != group && other != EditorKeyGroup::Global && group != EditorKeyGroup::Global)) { continue; }
		if (std::find(chords_[i].begin(), chords_[i].end(), chord) != chords_[i].end()) { found.push_back((EditorKey)i); }
	}
	return found;
}

void EditorKeymap::Read(std::string_view id, std::string_view value) {
	for (size_t i = 0; i < std::size(kInfos); ++i) {
		if (id != kInfos[i].id) { continue; }
		std::vector<KeyChord> chords;
		for (const std::string& part : Text::Split(std::string(value), '|')) {
			if (const std::optional<KeyChord> chord = ParseChord(Text::Trim(part))) { chords.push_back(*chord); }
		}
		Set((EditorKey)i, std::move(chords));
	}
}

std::string EditorKeymap::Write() const {
	std::string out;
	for (size_t i = 0; i < chords_.size(); ++i) {
		if (IsDefault((EditorKey)i)) { continue; }
		out += std::string(kInfos[i].id) + "=";
		for (size_t c = 0; c < chords_[i].size(); ++c) { out += (c > 0 ? "|" : "") + ChordId(chords_[i][c]); }
		out += "\n";
	}
	return out;
}

} // namespace tmg

#endif
