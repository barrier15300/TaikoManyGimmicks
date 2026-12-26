#pragma once
#include "Platform.h"
#include "Core/KeyboardInput.h"
#include <nlohmann/json_fwd.hpp>

namespace tmg {

class Localization;

// 太鼓の 4 つの打面
enum class DrumPad {
	LeftDon,
	RightDon,
	LeftKa,
	RightKa,
};

// 機能のショートカットキー (旧 QuickAccessID。旧版でハードコードしていたキーもここで割り当てる)
enum class ShortcutId {
	AutoPlayFlag,    // オート演奏の切り替え (既定 F1)
	DebugScreen,     // デバッグ表示の切り替え (既定 F3)
	DebugBound,      // 当たり枠の表示の切り替え (既定 Shift+F3)
	GridScreen,      // グリッドの切り替え (既定 F4)
	ChartCreateMode, // 譜面制作モードの切り替え (既定 F2)
	ReloadSongs,     // 曲の一覧を読み直す (既定 F5)
	ReloadSkin,      // スキンを読み直す (既定 F6)
	OpenConfig,      // 選曲画面から設定画面を開く (既定 Shift+Tab)
	OpenCommand,     // コマンド (「/」の入力欄) を開く (既定 /)
	ReloadChart,     // 譜面制作モード: 譜面を読み直す (既定 Q)
	EditNextBar,     // 譜面制作モード: 次の小節へ (既定 PgUp。Shift を押しながらだと 4 小節ずつ)
	EditPrevBar,     // 譜面制作モード: 前の小節へ (既定 PgDn。Shift を押しながらだと 4 小節ずつ)
	EditLastBar,     // 譜面制作モード: 最後の小節へ (既定 End)
	EditFirstBar,    // 譜面制作モード: 最初の小節へ (既定 Home)
	EditPlay,        // 譜面制作モード: この小節から再生 (既定 Space)
	OpenEditor,      // 譜面エディター (別のウィンドウ) を開く (既定 F7。譜面制作モードで譜面を読み込んでいるとき)
	ToggleFullscreen, // フルスクリーンの切り替え (既定 F11。設定 Fullscreen を切り替えて保存する)
	ReloadConfig,    // config.json を読み直す (既定 F8)
	Count
};

// ショートカットキー 1 つ: キーと、一緒に押す Shift・Ctrl (左右どちらでもよい)
class ShortcutKey {
public:
	int key = 0; // キーコード (Key::xx。DxLib の KEY_INPUT_xx と同じ値。0 は割り当て無し)
	bool shift = false;
	bool ctrl = false;
	bool operator==(const ShortcutKey&) const = default;
};

// ショートカット 1 つ分の定義
class ShortcutInfo {
public:
	ShortcutId id;
	const char* name;        // config.json の名前 ("AutoPlayFlagInput")
	const char* commandName; // /Shortcut コマンドでの名前 ("AutoPlayFlag")
	const char* label;       // 設定画面に出す名前
	const char* description;
	ShortcutKey defaultKey;
};

// キー設定 (config.json の "KeyConfig"。旧 keyconfig.ini。旧 FileLoad の KEY_INPUT_xx / QuickAccessKey)
// キーはキーコード (Key::xx。DxLib の KEY_INPUT_xx と同じ値。0 は割り当て無し)。ファイルの読み書きは SettingsFile
//   "LeftKaInput": [32, 33, …] (打面ごとに kMaxKeysPerPad 個まで。0 (割り当て無し) は書かない)
//   "AutoPlayFlagInput": 2 (ショートカットは 1 つ。Shift・Ctrl と組み合わせるときは {"Key": 3, "Shift": true, "Ctrl": false})
class KeyConfig {
public:
	static inline constexpr int kMaxKeysPerPad = 16; // 1 つの打面に割り当てられるキーの数の上限
	static inline constexpr int kShortcutCount = (int)ShortcutId::Count;
	// 設定画面・config.json の打面の並び
	static inline constexpr std::array<DrumPad, 4> Pads = { DrumPad::LeftKa, DrumPad::LeftDon, DrumPad::RightDon, DrumPad::RightKa };

	KeyConfig();
	bool operator==(const KeyConfig&) const = default;

	// config.json の "KeyConfig" を読む。知らない名前・無効な値 (0..255 の整数でない) は読まない (今の割り当てのまま)。
	// problems があれば、読まなかった項目ごとに理由を足す
	// (lang: problems の文の訳)
	void FromJson(const nlohmann::ordered_json& object, const Localization& lang, std::vector<std::string>* problems = nullptr);
	// 今の割り当てを config.json の "KeyConfig" の形にする
	nlohmann::ordered_json ToJson() const;
	// 旧 keyconfig.ini (名前:値 の行) を読む。ファイルが無ければ false (config.json が無いときの移行に使う)
	bool LoadLegacyIni(const std::string& path);

	// 打面に割り当てたキー (割り当て順。0 は含まない)
	const std::vector<int>& Keys(DrumPad pad) const;
	// index 番目を key にする。index が今の数ちょうどなら後ろに足す (上限まで)。key が 0 なら RemovePadKey と同じ
	void SetPadKey(DrumPad pad, int index, int key);
	// index 番目の割り当てを外して、後ろを詰める
	void RemovePadKey(DrumPad pad, int index);
	// 打面の割り当てを既定に戻す
	void ResetPad(DrumPad pad);
	static const std::vector<int>& DefaultKeys(DrumPad pad);
	static const char* PadName(DrumPad pad);  // config.json の名前 ("LeftKaInput")
	static const char* PadLabel(DrumPad pad); // 設定画面に出す名前 ("左カッ")

	// ---- ショートカット ----
	static const std::array<ShortcutInfo, kShortcutCount>& Shortcuts();
	static const ShortcutInfo& InfoOf(ShortcutId id) { return Shortcuts()[(int)id]; }
	const ShortcutKey& Shortcut(ShortcutId id) const { return shortcuts_[(int)id]; }
	void SetShortcut(ShortcutId id, ShortcutKey key) { shortcuts_[(int)id] = key; }
	// 割り当てを外せないショートカットか (設定画面を開くキーが無いと、設定画面に入れなくなるため)
	static bool MustHaveKey(ShortcutId id) { return id == ShortcutId::OpenConfig || id == ShortcutId::OpenCommand; }
	// そのティックにショートカットが押されたか (キーが押された瞬間で、Shift・Ctrl の押し方も割り当てと同じ)
	bool ShortcutTriggered(ShortcutId id, const KeyboardInput& input) const;
	// 押したキー key (と Shift・Ctrl) が、そのショートカットか (anyShift: Shift はどちらでもよい。ShortcutTriggeredAnyShift と同じ)。
	// 譜面エディターのウィンドウで押したキーに使う
	bool ShortcutMatches(ShortcutId id, int key, bool shift, bool ctrl, bool anyShift) const;
	// Shift を押していても押されたことにする (Shift と組み合わせていないショートカットだけ)。押していたかを shiftHeld に返す
	// (譜面制作モードの小節送り: Shift で速く送る)
	bool ShortcutTriggeredAnyShift(ShortcutId id, const KeyboardInput& input, bool& shiftHeld) const;

	// 打面を order の順に調べ、最初に「押した瞬間」だった打面を返す。
	// 旧実装の for (i = 0..9) { LD[i]; RD[i]; LK[i]; RK[i]; } と同じ走査順・同じラッチ挙動。
	std::optional<DrumPad> FirstTriggered(KeyboardInput& input, std::initializer_list<DrumPad> order) const;
	// このティックに押した打面をすべて、押した順に f(打面, 押した時刻 (sys::NowNs の時計)) へ渡す (押したキーの数だけ)
	template<class F>
	void ForEachPress(const KeyboardInput& input, F f) const {
		for (const input::KeyPress& press : input.Presses()) {
			for (DrumPad pad : { DrumPad::LeftDon, DrumPad::RightDon, DrumPad::LeftKa, DrumPad::RightKa }) {
				const std::vector<int>& keys = Keys(pad);
				if (std::find(keys.begin(), keys.end(), press.key) != keys.end()) { f(pad, press.ns); }
			}
		}
	}

	// ---- キーの名前 ----
	// キーコードの名前 ("D"・"Space"・"F1"。0 は "なし"、名前の無いコードは "#数")
	static std::string KeyName(int key, const Localization& lang);
	// 名前からキーコード (大文字小文字は区別しない。"#数" と "none" も読む)
	static std::optional<int> ParseKeyName(std::string_view name);
	// "Shift+Ctrl+F1" の形
	static std::string ShortcutText(const ShortcutKey& key, const Localization& lang);
	// "Shift+F1"・"Ctrl+Shift+2"・"F1"・"none" を読む
	static std::optional<ShortcutKey> ParseShortcut(std::string_view text);
	// 割り当てに使えるキーか (Esc は取り消しに使うので割り当てない。コマンドを開くキーとの重なりは設定画面が見る)
	static bool IsAssignable(int key);
	static bool IsShiftKey(int key) { return key == Key::LShift || key == Key::RShift; }
	static bool IsCtrlKey(int key) { return key == Key::LControl || key == Key::RControl; }

private:
	std::vector<int>& KeysMutable(DrumPad pad);

	std::vector<int> leftKa_{ Key::D };
	std::vector<int> leftDon_{ Key::F };
	std::vector<int> rightDon_{ Key::J };
	std::vector<int> rightKa_{ Key::K };
	std::array<ShortcutKey, kShortcutCount> shortcuts_{};
};

} // namespace tmg
