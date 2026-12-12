#include "Config/KeyConfig.h"
#include "Config/ConfigCommon.h"
#include "Util/Localization.h"
#include "Util/NumberParse.h"
#include "Util/Text.h"
#include <nlohmann/json.hpp>

namespace tmg {

namespace {

// キーコードと名前 (設定画面の表示・/Shortcut コマンド・"Shift+F1" の読み書きに使う)
struct KeyNameEntry {
	int key;
	const char* name;
};
constexpr KeyNameEntry kKeyNames[] = {
	{ Key::A, "A" }, { Key::B, "B" }, { Key::C, "C" }, { Key::D, "D" }, { Key::E, "E" },
	{ Key::F, "F" }, { Key::G, "G" }, { Key::H, "H" }, { Key::I, "I" }, { Key::J, "J" },
	{ Key::K, "K" }, { Key::L, "L" }, { Key::M, "M" }, { Key::N, "N" }, { Key::O, "O" },
	{ Key::P, "P" }, { Key::Q, "Q" }, { Key::R, "R" }, { Key::S, "S" }, { Key::T, "T" },
	{ Key::U, "U" }, { Key::V, "V" }, { Key::W, "W" }, { Key::X, "X" }, { Key::Y, "Y" },
	{ Key::Z, "Z" },
	{ Key::D0, "0" }, { Key::D1, "1" }, { Key::D2, "2" }, { Key::D3, "3" }, { Key::D4, "4" },
	{ Key::D5, "5" }, { Key::D6, "6" }, { Key::D7, "7" }, { Key::D8, "8" }, { Key::D9, "9" },
	{ Key::F1, "F1" }, { Key::F2, "F2" }, { Key::F3, "F3" }, { Key::F4, "F4" },
	{ Key::F5, "F5" }, { Key::F6, "F6" }, { Key::F7, "F7" }, { Key::F8, "F8" },
	{ Key::F9, "F9" }, { Key::F10, "F10" }, { Key::F11, "F11" }, { Key::F12, "F12" },
	{ Key::Space, "Space" }, { Key::Return, "Enter" }, { Key::Tab, "Tab" }, { Key::Back, "BackSpace" },
	{ Key::Escape, "Esc" },
	{ Key::LShift, "LShift" }, { Key::RShift, "RShift" }, { Key::LControl, "LCtrl" }, { Key::RControl, "RCtrl" },
	{ Key::LAlt, "LAlt" }, { Key::RAlt, "RAlt" }, { Key::LWin, "LWin" }, { Key::RWin, "RWin" },
	{ Key::Apps, "Apps" },
	{ Key::Up, "Up" }, { Key::Down, "Down" }, { Key::Left, "Left" }, { Key::Right, "Right" },
	{ Key::Insert, "Insert" }, { Key::Delete, "Delete" }, { Key::Home, "Home" }, { Key::End, "End" },
	{ Key::PgUp, "PageUp" }, { Key::PgDn, "PageDown" },
	{ Key::Minus, "Minus" }, { Key::Yen, "Yen" }, { Key::Circumflex, "Caret" }, { Key::Period, "Period" },
	{ Key::Slash, "Slash" }, { Key::Semicolon, "Semicolon" }, { Key::Colon, "Colon" },
	{ Key::LBracket, "LBracket" }, { Key::RBracket, "RBracket" }, { Key::At, "At" },
	{ Key::Backslash, "Backslash" }, { Key::Comma, "Comma" },
	{ Key::Kanji, "Kanji" }, { Key::Convert, "Convert" }, { Key::NoConvert, "NoConvert" }, { Key::Kana, "Kana" },
	{ Key::CapsLock, "CapsLock" }, { Key::SysRq, "PrintScreen" }, { Key::Pause, "Pause" },
	{ Key::Scroll, "ScrollLock" }, { Key::NumLock, "NumLock" },
	{ Key::Numpad0, "Num0" }, { Key::Numpad1, "Num1" }, { Key::Numpad2, "Num2" }, { Key::Numpad3, "Num3" },
	{ Key::Numpad4, "Num4" }, { Key::Numpad5, "Num5" }, { Key::Numpad6, "Num6" }, { Key::Numpad7, "Num7" },
	{ Key::Numpad8, "Num8" }, { Key::Numpad9, "Num9" },
	{ Key::Multiply, "NumMultiply" }, { Key::Add, "NumAdd" }, { Key::Subtract, "NumSubtract" },
	{ Key::Decimal, "NumDecimal" }, { Key::Divide, "NumDivide" }, { Key::NumpadEnter, "NumEnter" },
};

// JSON の値がキーコード (0..255 の整数) なら、その値
std::optional<int> KeyCodeOf(const nlohmann::ordered_json& value) {
	if (!value.is_number_integer()) { return std::nullopt; }
	if (value.is_number_unsigned()) {
		const std::uint64_t key = value.get<std::uint64_t>();
		return key <= 255 ? std::optional<int>((int)key) : std::nullopt;
	}
	const std::int64_t key = value.get<std::int64_t>();
	return key >= 0 && key <= 255 ? std::optional<int>((int)key) : std::nullopt;
}

} // namespace

KeyConfig::KeyConfig() {
	for (const ShortcutInfo& info : Shortcuts()) { shortcuts_[(int)info.id] = info.defaultKey; }
}

const std::array<ShortcutInfo, KeyConfig::kShortcutCount>& KeyConfig::Shortcuts() {
	using S = ShortcutId;
	static const std::array<ShortcutInfo, kShortcutCount> shortcuts{ {
		{ S::AutoPlayFlag, "AutoPlayFlagInput", "AutoPlayFlag", TrKey("オート演奏の切り替え"), TrKey("AutoPlayFlag (オート演奏) を切り替える"), { Key::F1 } },
		{ S::DebugScreen, "DebugScreenInput", "DebugScreen", TrKey("デバッグ表示の切り替え"), TrKey("DebugScreen (デバッグ情報の表示) を切り替える"), { Key::F3 } },
		{ S::DebugBound, "DebugBoundInput", "DebugBound", TrKey("当たり枠の表示の切り替え"), TrKey("DebugBound (ノーツ・小節線の当たり枠の表示) を切り替える"), { Key::F3, true } },
		{ S::GridScreen, "GridScreenInput", "GridScreen", TrKey("グリッドの切り替え"), TrKey("GridScreen (譜面制作モードのグリッド) を切り替える"), { Key::F4 } },
		{ S::ChartCreateMode, "ChartCreateModeInput", "ChartCreateMode", TrKey("譜面制作モードの切り替え"), TrKey("ChartCreateMode (譜面制作モード) を切り替える"), { Key::F2 } },
		{ S::ReloadSongs, "ReloadSongsInput", "ReloadSongs", TrKey("曲の一覧の読み直し"), TrKey("Songs フォルダの曲の一覧を読み直す"), { Key::F5 } },
		{ S::ReloadSkin, "ReloadSkinInput", "ReloadSkin", TrKey("スキンの読み直し"), TrKey("スキン (画像・音・フォント・skinconfig.json) を読み直す"), { Key::F6 } },
		{ S::OpenConfig, "OpenConfigInput", "OpenConfig", TrKey("設定画面を開く"), TrKey("選曲画面から設定画面を開く"), { Key::Tab, true } },
		{ S::OpenCommand, "OpenCommandInput", "OpenCommand", TrKey("コマンドを開く"), TrKey("コマンドの入力欄を開く"), { Key::Slash } },
		{ S::ReloadChart, "ReloadChartInput", "ReloadChart", TrKey("譜面の読み直し"), TrKey("譜面制作モードで、止めて譜面を読み直す"), { Key::Q } },
		{ S::EditNextBar, "EditNextBarInput", "EditNextBar", TrKey("次の小節へ"), TrKey("譜面制作モードで、次の小節へ送る (Shift を押しながらだと 4 小節ずつ)"), { Key::PgUp } },
		{ S::EditPrevBar, "EditPrevBarInput", "EditPrevBar", TrKey("前の小節へ"), TrKey("譜面制作モードで、前の小節へ戻す (Shift を押しながらだと 4 小節ずつ)"), { Key::PgDn } },
		{ S::EditLastBar, "EditLastBarInput", "EditLastBar", TrKey("最後の小節へ"), TrKey("譜面制作モードで、最後の小節へ送る"), { Key::End } },
		{ S::EditFirstBar, "EditFirstBarInput", "EditFirstBar", TrKey("最初の小節へ"), TrKey("譜面制作モードで、最初の小節へ戻す"), { Key::Home } },
		{ S::EditPlay, "EditPlayInput", "EditPlay", TrKey("この小節から再生"), TrKey("譜面制作モードで、今の小節から再生する"), { Key::Space } },
		{ S::OpenEditor, "OpenEditorInput", "OpenEditor", TrKey("譜面エディターを開く"), TrKey("譜面制作モードで、読み込んでいる譜面を別のウィンドウのエディターで開く"), { Key::F7 } },
		{ S::ToggleFullscreen, "ToggleFullscreenInput", "ToggleFullscreen", TrKey("フルスクリーンの切り替え"), TrKey("Fullscreen (フルスクリーン) を切り替えて保存する"), { Key::F11 } },
		{ S::ReloadConfig, "ReloadConfigInput", "ReloadConfig", TrKey("設定の読み直し"), TrKey("config.json を読み直して、変わった設定を反映する (/ReloadConfig と同じ)"), { Key::F8 } },
	} };
	return shortcuts;
}

// ------------------------------------------------------------
// 打面
// ------------------------------------------------------------

const std::vector<int>& KeyConfig::Keys(DrumPad pad) const {
	switch (pad) {
	case DrumPad::LeftDon:  return leftDon_;
	case DrumPad::RightDon: return rightDon_;
	case DrumPad::LeftKa:   return leftKa_;
	case DrumPad::RightKa:  return rightKa_;
	}
	return leftDon_;
}

std::vector<int>& KeyConfig::KeysMutable(DrumPad pad) {
	return const_cast<std::vector<int>&>(std::as_const(*this).Keys(pad));
}

void KeyConfig::SetPadKey(DrumPad pad, int index, int key) {
	if (key < 0 || key > 255) { return; }
	if (key == 0) {
		RemovePadKey(pad, index);
		return;
	}
	std::vector<int>& keys = KeysMutable(pad);
	if (index >= 0 && index < (int)keys.size()) { keys[(size_t)index] = key; }
	else if (index == (int)keys.size() && (int)keys.size() < kMaxKeysPerPad) { keys.push_back(key); }
}

void KeyConfig::RemovePadKey(DrumPad pad, int index) {
	std::vector<int>& keys = KeysMutable(pad);
	if (index >= 0 && index < (int)keys.size()) { keys.erase(keys.begin() + index); }
}

void KeyConfig::ResetPad(DrumPad pad) {
	KeysMutable(pad) = DefaultKeys(pad);
}

const char* KeyConfig::PadName(DrumPad pad) {
	switch (pad) {
	case DrumPad::LeftDon:  return "LeftDonInput";
	case DrumPad::RightDon: return "RightDonInput";
	case DrumPad::LeftKa:   return "LeftKaInput";
	case DrumPad::RightKa:  return "RightKaInput";
	}
	return "";
}

const char* KeyConfig::PadLabel(DrumPad pad) {
	switch (pad) {
	case DrumPad::LeftDon:  return TrKey("左ドン");
	case DrumPad::RightDon: return TrKey("右ドン");
	case DrumPad::LeftKa:   return TrKey("左カッ");
	case DrumPad::RightKa:  return TrKey("右カッ");
	}
	return "";
}

const std::vector<int>& KeyConfig::DefaultKeys(DrumPad pad) {
	static const KeyConfig defaults;
	return defaults.Keys(pad);
}

std::optional<DrumPad> KeyConfig::FirstTriggered(KeyboardInput& input, std::initializer_list<DrumPad> order) const {
	for (int i = 0; i < kMaxKeysPerPad; ++i) {
		for (DrumPad pad : order) {
			const std::vector<int>& keys = Keys(pad);
			if (i < (int)keys.size() && input.Triggered(keys[(size_t)i])) {
				return pad;
			}
		}
	}
	return std::nullopt;
}

// ------------------------------------------------------------
// ショートカット
// ------------------------------------------------------------

bool KeyConfig::ShortcutTriggered(ShortcutId id, const KeyboardInput& input) const {
	const ShortcutKey& shortcut = Shortcut(id);
	if (shortcut.key <= 0 || !input.Triggered(shortcut.key)) { return false; }
	return ShortcutMatches(id, shortcut.key, input.ShiftDown(), input.CtrlDown(), false);
}

bool KeyConfig::ShortcutMatches(ShortcutId id, int key, bool shift, bool ctrl, bool anyShift) const {
	const ShortcutKey& shortcut = Shortcut(id);
	if (shortcut.key <= 0 || key != shortcut.key) { return false; }
	// キー自身が Shift・Ctrl なら、その押し方は問わない (anyShift でも、Shift を一緒に押すと決めたショートカットなら Shift が要る)
	const bool ignoreShift = IsShiftKey(shortcut.key) || (anyShift && !shortcut.shift);
	if (!ignoreShift && shift != shortcut.shift) { return false; }
	if (!IsCtrlKey(shortcut.key) && ctrl != shortcut.ctrl) { return false; }
	return true;
}

bool KeyConfig::ShortcutTriggeredAnyShift(ShortcutId id, const KeyboardInput& input, bool& shiftHeld) const {
	const ShortcutKey& shortcut = Shortcut(id);
	shiftHeld = input.ShiftDown();
	if (shortcut.shift || IsShiftKey(shortcut.key)) {
		shiftHeld = false;
		return ShortcutTriggered(id, input);
	}
	if (shortcut.key <= 0 || !input.Triggered(shortcut.key)) { return false; }
	const bool ctrl = input.CtrlDown();
	return IsCtrlKey(shortcut.key) || ctrl == shortcut.ctrl;
}

// ------------------------------------------------------------
// キーの名前
// ------------------------------------------------------------

std::string KeyConfig::KeyName(int key, const Localization& lang) {
	if (key == 0) { return lang.Tr("なし"); }
	for (const KeyNameEntry& entry : kKeyNames) {
		if (entry.key == key) { return entry.name; }
	}
	return "#" + NumberParse::ToString(key);
}

std::optional<int> KeyConfig::ParseKeyName(std::string_view name) {
	const std::string trimmed = Text::Trim(std::string(name));
	if (Text::EqualsIgnoreCase(trimmed, "none") || trimmed == "なし") { return 0; }
	if (trimmed.size() > 1 && trimmed[0] == '#') {
		int key = 0;
		if (NumberParse::TryInt(std::string_view(trimmed).substr(1), key) && key >= 0 && key <= 255) { return key; }
		return std::nullopt;
	}
	for (const KeyNameEntry& entry : kKeyNames) {
		if (Text::EqualsIgnoreCase(trimmed, entry.name)) { return entry.key; }
	}
	return std::nullopt;
}

std::string KeyConfig::ShortcutText(const ShortcutKey& key, const Localization& lang) {
	if (key.key == 0) { return KeyName(0, lang); }
	std::string text;
	if (key.ctrl) { text += "Ctrl+"; }
	if (key.shift) { text += "Shift+"; }
	return text + KeyName(key.key, lang);
}

std::optional<ShortcutKey> KeyConfig::ParseShortcut(std::string_view text) {
	ShortcutKey result;
	std::string rest = Text::Trim(std::string(text));
	// 前から "Shift+" "Ctrl+" を取り除き、残りをキーの名前として読む ("+" のキーは無いので、最後の部分がキー)
	while (true) {
		const size_t plus = rest.find('+');
		if (plus == std::string::npos) { break; }
		const std::string modifier = Text::Trim(rest.substr(0, plus));
		if (Text::EqualsIgnoreCase(modifier, "Shift")) { result.shift = true; }
		else if (Text::EqualsIgnoreCase(modifier, "Ctrl") || Text::EqualsIgnoreCase(modifier, "Control")) { result.ctrl = true; }
		else { return std::nullopt; }
		rest = rest.substr(plus + 1);
	}
	const std::optional<int> key = ParseKeyName(rest);
	if (!key) { return std::nullopt; }
	result.key = *key;
	if (result.key == 0) { return ShortcutKey{}; }
	if (!IsAssignable(result.key)) { return std::nullopt; }
	return result;
}

bool KeyConfig::IsAssignable(int key) {
	return key > 0 && key <= 255 && key != Key::Escape;
}

// ------------------------------------------------------------
// 読み書き
// ------------------------------------------------------------

void KeyConfig::FromJson(const nlohmann::ordered_json& object, const Localization& lang, std::vector<std::string>* problems) {
	auto report = [&](const std::string& text) { if (problems != nullptr) { problems->push_back(text); } };
	if (!object.is_object()) {
		report(lang.Tr("\"KeyConfig\" がオブジェクト ({ … }) ではありません"));
		return;
	}
	for (const auto& [name, value] : object.items()) {
		// 打面
		bool known = false;
		for (DrumPad pad : Pads) {
			if (name != PadName(pad)) { continue; }
			known = true;
			std::vector<int>& keys = KeysMutable(pad);
			if (value.is_array()) {
				// 書いてある順に割り当てる (0 は割り当て無しなので詰める。読めない値は飛ばす)
				std::vector<int> assigned;
				for (size_t i = 0; i < value.size(); ++i) {
					if (const auto key = KeyCodeOf(value[i])) {
						if (*key != 0 && (int)assigned.size() < kMaxKeysPerPad) { assigned.push_back(*key); }
					}
					else {
						report(lang.Format("{0}: 値 {1} はキーコード (0〜255 の整数) ではありません (この割り当ては使いません)",
							"KeyConfig." + name + "[" + NumberParse::ToString(i) + "]", ConfigCommon::ShownJson(value[i])));
					}
				}
				if ((int)std::count_if(value.begin(), value.end(), [](const auto& v) { return v.is_number_integer() && v.template get<long long>() != 0; }) > kMaxKeysPerPad) {
					report(lang.Format("{0}: {1} 個より後ろの割り当ては使いません", "KeyConfig." + name, kMaxKeysPerPad));
				}
				keys = std::move(assigned);
			}
			else if (const auto key = KeyCodeOf(value)) {
				keys.clear(); // 数 1 つなら、その 1 つだけ
				if (*key != 0) { keys.push_back(*key); }
			}
			else {
				report(lang.Format("{0}: 値 {1} はキーコードの配列ではありません (既定の割り当てを使います)", "KeyConfig." + name, ConfigCommon::ShownJson(value)));
			}
		}
		if (known) { continue; }
		// ショートカット: キーコード、または {"Key": キーコード, "Shift": 真偽, "Ctrl": 真偽}
		for (const ShortcutInfo& info : Shortcuts()) {
			if (name != info.name) { continue; }
			known = true;
			std::optional<ShortcutKey> shortcut;
			if (const auto key = KeyCodeOf(value)) { shortcut = ShortcutKey{ *key }; }
			else if (value.is_object()) {
				const auto keyValue = value.find("Key");
				const auto shiftValue = value.find("Shift");
				const auto ctrlValue = value.find("Ctrl");
				const bool shiftOk = shiftValue == value.end() || shiftValue->is_boolean();
				const bool ctrlOk = ctrlValue == value.end() || ctrlValue->is_boolean();
				bool othersOk = true;
				for (const auto& [field, ignored] : value.items()) { othersOk = othersOk && (field == "Key" || field == "Shift" || field == "Ctrl"); }
				if (keyValue != value.end() && KeyCodeOf(*keyValue) && shiftOk && ctrlOk && othersOk) {
					shortcut = ShortcutKey{ *KeyCodeOf(*keyValue),
						shiftValue != value.end() && shiftValue->get<bool>(), ctrlValue != value.end() && ctrlValue->get<bool>() };
				}
			}
			if (shortcut && (shortcut->key == 0 ? !MustHaveKey(info.id) : IsAssignable(shortcut->key))) { shortcuts_[(int)info.id] = *shortcut; }
			else {
				report(lang.Format("{0}: 値 {1} はショートカットキーとして使えません", "KeyConfig." + name, ConfigCommon::ShownJson(value)) +
					lang.Format(" (既定値 {0} を使います)", ShortcutText(info.defaultKey, lang)));
			}
		}
		if (!known) { report(lang.Format("{0}: 知らない名前です", "KeyConfig." + name)); }
	}
}

nlohmann::ordered_json KeyConfig::ToJson() const {
	nlohmann::ordered_json object = nlohmann::ordered_json::object();
	for (DrumPad pad : Pads) {
		object[PadName(pad)] = Keys(pad);
	}
	for (const ShortcutInfo& info : Shortcuts()) {
		const ShortcutKey& key = Shortcut(info.id);
		if (!key.shift && !key.ctrl) { object[info.name] = key.key; } // 旧版と同じ形 (キーコードだけ)
		else { object[info.name] = { { "Key", key.key }, { "Shift", key.shift }, { "Ctrl", key.ctrl } }; }
	}
	return object;
}

bool KeyConfig::LoadLegacyIni(const std::string& path) {
	// 打面ごとの 1〜10 番。書いていない番号は今の割り当て
	constexpr int kLegacyKeysPerPad = 10;
	std::array<std::array<int, kLegacyKeysPerPad>, 4> legacy{};
	for (size_t p = 0; p < Pads.size(); ++p) {
		const std::vector<int>& keys = Keys(Pads[p]);
		for (size_t i = 0; i < keys.size() && i < (size_t)kLegacyKeysPerPad; ++i) { legacy[p][i] = keys[i]; }
	}
	const bool loaded = ConfigCommon::ForEachLegacyIniLine(path, [&](const std::string& name, const std::string& value) {
		int key = 0;
		if (!NumberParse::TryInt(value, key) || key < 0 || key > 255) { return; } // 不正な値は既定値を維持する
		// 打面は "LeftDonInput1"〜"LeftDonInput10" (番号の順に並べ直し、0 は詰める)、ショートカットは "AutoPlayFlagInput" など
		for (int p = 0; p < (int)Pads.size(); ++p) {
			for (int i = 0; i < kLegacyKeysPerPad; ++i) {
				if (name == PadName(Pads[(size_t)p]) + NumberParse::ToString(i + 1)) { legacy[(size_t)p][(size_t)i] = key; }
			}
		}
		for (const ShortcutInfo& info : Shortcuts()) {
			if (name == info.name && (key == 0 ? !MustHaveKey(info.id) : IsAssignable(key))) { shortcuts_[(int)info.id] = ShortcutKey{ key }; }
		}
	});
	if (!loaded) { return false; }
	for (size_t p = 0; p < Pads.size(); ++p) {
		std::vector<int>& keys = KeysMutable(Pads[p]);
		keys.clear();
		for (int key : legacy[p]) { if (key != 0) { keys.push_back(key); } }
	}
	return true;
}

} // namespace tmg
