#include "Editor/EditorKeys.h"

#if TMG_EDITOR

#include "Util/Localization.h"
#include "Util/Text.h"

namespace tmg {

namespace {

using K = TextEditor::TmgKey;
using G = EditorKeyGroup;
constexpr int T(K key) { return (int)key; }
constexpr ImGuiKeyChord kCtrl = ImGuiMod_Ctrl, kShift = ImGuiMod_Shift;

// 操作ごとの名前と既定 (EditorKey の並び)
constexpr EditorKeymap::Info kInfos[] = {
	{ "Save", TrKey("保存 (トランスフォームなら適用)"), G::Global, -1, false, { kCtrl | ImGuiKey_S } },
	{ "Play", TrKey("カーソルの小節から再生"), G::Global, -1, false, { ImGuiKey_F5 } },
	{ "SeekToCursor", TrKey("タイムラインをカーソルの位置へ"), G::Global, -1, false, { kShift | ImGuiKey_F5 } },
	{ "Follow", TrKey("今の時刻を追いかける"), G::Global, -1, false, { kCtrl | ImGuiKey_L } },
	{ "Undo", TrKey("元に戻す"), G::Global, T(K::Undo), false, {} },
	{ "Redo", TrKey("やり直す"), G::Global, T(K::Redo), false, {} },
	{ "Copy", TrKey("コピー"), G::Global, T(K::Copy), false, {} },
	{ "Cut", TrKey("切り取り"), G::Global, T(K::Cut), false, {} },
	{ "Paste", TrKey("貼り付け"), G::Global, T(K::Paste), false, {} },
	{ "SelectAll", TrKey("すべて選択"), G::Global, T(K::SelectAll), false, {} },
	{ "Find", TrKey("検索"), G::Global, -1, false, { kCtrl | ImGuiKey_F } },
	{ "Replace", TrKey("置換"), G::Global, -1, false, { kCtrl | ImGuiKey_H } },
	{ "FindNext", TrKey("次を検索"), G::Global, -1, false, { ImGuiKey_F3 } },
	{ "FindPrevious", TrKey("前を検索"), G::Global, -1, false, { kShift | ImGuiKey_F3 } },
	{ "CloseTab", TrKey("タブを閉じる"), G::Global, -1, false, { kCtrl | ImGuiKey_W } },
	{ "StepBack", TrKey("1 コマ戻る"), G::Global, -1, false, { ImGuiKey_Comma } },
	{ "StepForward", TrKey("1 コマ進む"), G::Global, -1, false, { ImGuiKey_Period } },
	{ "StepBackMore", TrKey("10 コマ戻る"), G::Global, -1, false, { kShift | ImGuiKey_Comma } },
	{ "StepForwardMore", TrKey("10 コマ進む"), G::Global, -1, false, { kShift | ImGuiKey_Period } },
	{ "GoToDefinition", TrKey("定義へ移る (#VARIABLE・#FUNCTION・#INCLUDE)"), G::Text, -1, false, { ImGuiKey_F12 } },
	{ "Complete", TrKey("入力の候補を出す"), G::Text, -1, false, { kCtrl | ImGuiKey_Space } },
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
	{ "ToolSelect", TrKey("道具: 選ぶ"), G::Transform, -1, false, { ImGuiKey_Q } },
	{ "ToolMove", TrKey("道具: 動かす"), G::Transform, -1, false, { ImGuiKey_W } },
	{ "ToolScroll", TrKey("道具: 向き"), G::Transform, -1, false, { ImGuiKey_E } },
	{ "ToolRotate", TrKey("道具: 回す"), G::Transform, -1, false, { ImGuiKey_R } },
	{ "ToolScale", TrKey("道具: 大きさ"), G::Transform, -1, false, { ImGuiKey_T } },
	{ "ToolColor", TrKey("道具: 色"), G::Transform, -1, false, { ImGuiKey_Y } },
	{ "CombineSame", TrKey("値の変え方: 同じ値"), G::Transform, -1, false, { ImGuiKey_1, ImGuiKey_Keypad1 } },
	{ "CombineAdd", TrKey("値の変え方: 足す"), G::Transform, -1, false, { ImGuiKey_2, ImGuiKey_Keypad2 } },
	{ "CombineLerp", TrKey("値の変え方: 少しずつ"), G::Transform, -1, false, { ImGuiKey_3, ImGuiKey_Keypad3 } },
	{ "GameScreen", TrKey("ゲームの画面の切り替え"), G::Transform, -1, false, { ImGuiKey_B } },
	{ "FocusNote", TrKey("選んだ音符の判定の時刻へ"), G::Transform, -1, false, { ImGuiKey_F } },
	{ "TransformApply", TrKey("適用"), G::Transform, -1, false, { ImGuiKey_Enter, ImGuiKey_KeypadEnter } },
	{ "TransformCancel", TrKey("つまむのをやめる・選ぶのをやめる"), G::Transform, -1, false, { ImGuiKey_Escape } },
	{ "NudgeLeft", TrKey("値を刻みずつ: 左"), G::Transform, -1, true, { ImGuiKey_LeftArrow } },
	{ "NudgeRight", TrKey("値を刻みずつ: 右"), G::Transform, -1, true, { ImGuiKey_RightArrow } },
	{ "NudgeUp", TrKey("値を刻みずつ: 上"), G::Transform, -1, true, { ImGuiKey_UpArrow } },
	{ "NudgeDown", TrKey("値を刻みずつ: 下"), G::Transform, -1, true, { ImGuiKey_DownArrow } },
	{ "NoteDon", TrKey("音符: ドン"), G::Notes, -1, false, { ImGuiKey_1, ImGuiKey_Keypad1 } },
	{ "NoteKa", TrKey("音符: カッ"), G::Notes, -1, false, { ImGuiKey_2, ImGuiKey_Keypad2 } },
	{ "NoteBigDon", TrKey("音符: 大ドン"), G::Notes, -1, false, { ImGuiKey_3, ImGuiKey_Keypad3 } },
	{ "NoteBigKa", TrKey("音符: 大カッ"), G::Notes, -1, false, { ImGuiKey_4, ImGuiKey_Keypad4 } },
	{ "NoteRoll", TrKey("音符: 連打"), G::Notes, -1, false, { ImGuiKey_5, ImGuiKey_Keypad5 } },
	{ "NoteBigRoll", TrKey("音符: 大連打"), G::Notes, -1, false, { ImGuiKey_6, ImGuiKey_Keypad6 } },
	{ "NoteBalloon", TrKey("音符: 風船"), G::Notes, -1, false, { ImGuiKey_7, ImGuiKey_Keypad7 } },
	{ "CommandBpm", TrKey("命令: BPM"), G::Notes, -1, false, { ImGuiKey_8, ImGuiKey_Keypad8 } },
	{ "CommandMeasure", TrKey("命令: 拍子"), G::Notes, -1, false, { ImGuiKey_9, ImGuiKey_Keypad9 } },
	{ "CommandScroll", TrKey("命令: スクロール"), G::Notes, -1, false, { ImGuiKey_0, ImGuiKey_Keypad0 } },
	{ "NotesBranch", TrKey("書き換える分岐の切り替え"), G::Notes, -1, false, { ImGuiKey_B } },
	{ "NotesCancel", TrKey("連打を置くのをやめる"), G::Notes, -1, false, { ImGuiKey_Escape } },
	{ "ExplorerRename", TrKey("名前を変える"), G::Explorer, -1, false, { ImGuiKey_F2 } },
	{ "ExplorerTrash", TrKey("ごみ箱へ移す"), G::Explorer, -1, false, { ImGuiKey_Delete } },
};
static_assert(std::size(kInfos) == (size_t)EditorKey::Count);

constexpr ImGuiKeyChord kModMask = ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiMod_Alt | ImGuiMod_Super;

int CurrentMods() {
	const ImGuiIO& io = ImGui::GetIO();
	return (io.KeyCtrl ? ImGuiMod_Ctrl : 0) | (io.KeyShift ? ImGuiMod_Shift : 0) | (io.KeyAlt ? ImGuiMod_Alt : 0) | (io.KeySuper ? ImGuiMod_Super : 0);
}

// 修飾キーの名前 (書く順)
constexpr std::pair<ImGuiKeyChord, const char*> kMods[] = { { ImGuiMod_Ctrl, "Ctrl" }, { ImGuiMod_Shift, "Shift" }, { ImGuiMod_Alt, "Alt" }, { ImGuiMod_Super, "Super" } };

} // namespace

const EditorKeymap::Info& EditorKeymap::InfoOf(EditorKey key) { return kInfos[(size_t)key]; }

std::vector<ImGuiKeyChord> EditorKeymap::Defaults(EditorKey key) {
	const Info& info = InfoOf(key);
	if (info.text >= 0) {
		static const TextEditor::TmgKeyTable kText = TextEditor::DefaultKeyTable();
		return kText[(size_t)info.text];
	}
	std::vector<ImGuiKeyChord> chords;
	for (const ImGuiKeyChord chord : info.defaults) {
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

void EditorKeymap::Set(EditorKey key, std::vector<ImGuiKeyChord> chords) {
	chords_[(size_t)key] = std::move(chords);
	UpdateText();
}

void EditorKeymap::UpdateText() {
	for (size_t i = 0; i < chords_.size(); ++i) {
		const int text = InfoOf((EditorKey)i).text;
		if (text >= 0) { text_[(size_t)text] = chords_[i]; }
	}
}

bool EditorKeymap::Pressed(EditorKey key, bool repeat, bool* shifted) const {
	const int mods = CurrentMods();
	const bool shift = InfoOf(key).shift;
	for (const ImGuiKeyChord chord : Chords(key)) {
		const int want = chord & kModMask;
		if (!ImGui::IsKeyPressed((ImGuiKey)(chord & ~ImGuiMod_Mask_), repeat)) { continue; }
		if (want == mods || (shift && (want & ImGuiMod_Shift) == 0 && (want | ImGuiMod_Shift) == mods)) {
			if (shifted != nullptr) { *shifted = want != mods; }
			return true;
		}
	}
	return false;
}

bool EditorKeymap::Shortcut(EditorKey key, bool repeat) const {
	for (const ImGuiKeyChord chord : Chords(key)) {
		if (ImGui::Shortcut(chord, ImGuiInputFlags_RouteGlobal | (repeat ? ImGuiInputFlags_Repeat : 0))) { return true; }
	}
	return false;
}

std::string EditorKeymap::Name(EditorKey key) const {
	const std::vector<ImGuiKeyChord>& chords = Chords(key);
	return chords.empty() ? std::string() : ChordName(chords.front());
}

std::string EditorKeymap::ChordName(ImGuiKeyChord chord) {
	std::string name;
	for (const auto& [mod, text] : kMods) {
		if ((chord & mod) != 0) { name += std::string(text) + "+"; }
	}
	const ImGuiKey key = (ImGuiKey)(chord & ~ImGuiMod_Mask_);
	switch (key) {
	case ImGuiKey_UpArrow: return name + "\xE2\x86\x91";
	case ImGuiKey_DownArrow: return name + "\xE2\x86\x93";
	case ImGuiKey_LeftArrow: return name + "\xE2\x86\x90";
	case ImGuiKey_RightArrow: return name + "\xE2\x86\x92";
	case ImGuiKey_Comma: return name + ",";
	case ImGuiKey_Period: return name + ".";
	case ImGuiKey_Escape: return name + "Esc";
	default: return name + (key == ImGuiKey_None ? "?" : ImGui::GetKeyName(key));
	}
}

std::string EditorKeymap::ChordId(ImGuiKeyChord chord) {
	std::string name;
	for (const auto& [mod, text] : kMods) {
		if ((chord & mod) != 0) { name += std::string(text) + "+"; }
	}
	return name + ImGui::GetKeyName((ImGuiKey)(chord & ~ImGuiMod_Mask_));
}

std::optional<ImGuiKeyChord> EditorKeymap::ParseChord(std::string_view text) {
	ImGuiKeyChord chord = 0;
	const std::vector<std::string> parts = Text::Split(std::string(text), '+');
	if (parts.empty()) { return std::nullopt; }
	for (size_t i = 0; i + 1 < parts.size(); ++i) {
		const auto mod = std::find_if(std::begin(kMods), std::end(kMods), [&](const auto& item) { return parts[i] == item.second; });
		if (mod == std::end(kMods)) { return std::nullopt; }
		chord |= mod->first;
	}
	for (int key = ImGuiKey_NamedKey_BEGIN; key < ImGuiKey_NamedKey_END; ++key) {
		if (parts.back() == ImGui::GetKeyName((ImGuiKey)key)) { return chord | key; }
	}
	return std::nullopt;
}

std::vector<EditorKey> EditorKeymap::Conflicts(EditorKey key, ImGuiKeyChord chord) const {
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
		std::vector<ImGuiKeyChord> chords;
		for (const std::string& part : Text::Split(std::string(value), '|')) {
			if (const std::optional<ImGuiKeyChord> chord = ParseChord(Text::Trim(part))) { chords.push_back(*chord); }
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
