#pragma once
#include "Platform.h"
#include "Core/Clock.h"
#include "Util/Localization.h"

namespace tmg {

class GameContext;
class SettingInfo;

// "/" キーで開くコマンド入力 (旧 C# 版 Main.cs の「コマンド」)
//
//   /JudgeGood 30      … 設定値を変更する (設定は GameConfig::Settings() の表と同じ型・範囲で確かめる)
//   /JudgeGood         … 引数を省くと、型・範囲・今の値・既定値・説明を表示する
//   /FfmpegPath ""     … 文字列の設定を空にする (空を受け付ける設定だけ)
//   /Shortcut ReloadSongs Shift+F1 … ショートカットキーを割り当てる
//   /barlinecount 12   … 譜面制作モードで小節へ移動する
//   /gridtype 1        … 譜面制作モードのグリッドを変える
//
// 入力中は入力欄と補完候補 (型と今の値つき) を表示し、Tab で補完する (Shift+Tab で前の候補へ)。
// 候補は、名前の頭が一致するものを先に、名前の途中に含むものを後に並べる (大文字小文字は問わない)。
// ↑・↓ で、前に実行した行を選べる (ゲームを閉じるまで覚える)。実行後しばらく結果を表示する。
// コマンド名の大文字小文字は区別しない。録画の書き出し中は開かない。
class CommandConsole {
public:
	// chartFolder: 譜面を作るフォルダ (選曲画面で選んでいる箱のジャンル。/MakeChart のたびに呼ぶ)
	CommandConsole(GameContext& ctx, std::function<std::filesystem::path()> chartFolder);

	// 毎 Update の先頭で呼ぶ。入力中 (= ゲーム側の入力処理を止めるべき) なら true
	// exporting: 録画の書き出し中 (「/」を押しても開かず、使えないことを知らせる)
	bool Update(bool exporting);
	void Draw() const;

	// 結果メッセージの欄に表示する (ショートカットキーの結果など)
	void ShowMessage(std::string message);

private:
	// いつ使えるか (旧 Commanddata.flag)
	enum class Availability {
		Always,           // 0: いつでも
		OutsidePlaying,   // 1: 演奏画面以外
		ChartEditing,     // 2: 譜面制作モードで停止中
		ChartEditingGrid, // 3: 譜面制作モードで停止中かつグリッド表示中
	};
	struct Command {
		std::string name;
		Availability availability = Availability::Always;
		// 引数を受け取って実行し、表示するメッセージを返す (引数が正しくなければ例外。usage を表示する)
		std::function<std::string(const std::string& argument)> run;
		std::vector<std::string> choices;      // 引数の候補 (true / false、演奏環境の名前など。Tab で順に補完できる)
		std::function<std::vector<std::string>()> choiceSource; // 候補を Tab を押したときに作る (演奏データの名前・使えるエンコーダなど)。あれば choices より優先
		const SettingInfo* setting = nullptr;  // 設定 (GameConfig) の項目なら、その表の行
		std::string usage;                     // 引数の説明 (設定の項目以外。日本語の鍵。出すときに訳す)
		std::function<std::string(const Localization&)> accepts; // 受け付ける値 (グリッドの値。usage の前に付ける)
		std::function<std::string()> current;  // 今の値 (設定の項目以外。無ければ空)
		std::string defaultValue;              // 既定値 (設定の項目以外。無ければ空)
	};
	// Tab 補完の途中経過 (Tab を続けて押すと候補を切り替える)
	struct Completion {
		bool active = false;
		std::string base;       // 補完を始める前の入力
		std::string lastResult; // 最後に入れた補完結果
		int index = 0;
	};
	// 実行した行の履歴 (↑・↓ で選ぶ)
	class History {
	public:
		std::vector<std::string> lines; // 古い順 (同じ行は新しいものだけ残す)
		size_t index = 0;               // 選んでいる行 (lines.size() なら、選び始める前に入力していた行)
		std::string draft;              // 選び始める前に入力していた行
		static inline constexpr size_t MaxLines = 100;
	};

	bool IsAvailable(Availability availability) const;
public:
	// 1 行を実行する (先頭の "/" は無くてよい。テスト: TMG_TEST_COMMAND)
	void Run(const std::string& line) { Execute(line.starts_with("/") ? line.substr(1) : line); }
private:
	static const char* AvailabilityText(Availability availability);
	void Execute(std::string line);
	void Close(bool execute);
	// Tab (step = 1)・Shift+Tab (step = -1) の補完
	void Complete(int step);
	// ↑ (step = -1)・↓ (step = 1) で履歴の行を選ぶ
	void BrowseHistory(int step);
	void AddHistory(const std::string& line);
	void SetCompletion(const std::string& base, const std::string& result);
	std::string TypedText() const; // 入力中の文字列 (先頭の "/" は除く)
	const Command* FindCommand(std::string_view name) const;
	// 入力中の名前に当てはまる、今使えるコマンド (名前の頭が一致するものを先に、途中に含むものを後に)
	std::vector<const Command*> MatchingCommands(std::string_view typed) const;
	// 補完候補に添える短い説明 ("小数 0 以上 = 25") と、詳しい説明 (複数行)
	std::string ShortInfo(const Command& command) const;
	std::vector<std::string> DetailLines(const Command& command) const;
	// 引数の説明 (訳した usage。グリッドの値なら受け付ける値を前に付ける)
	std::string Usage(const Command& command) const;

	void BuildCommands();
	void AddConfigSetting(const char* name, const SettingInfo& info);
	template<class T>
	void AddGridSetting(const char* name, T& field, T min, T max, std::function<bool(T)> check, const char* usage);
	void AddAction(const char* name, Availability availability, const char* usage, std::function<std::string(const std::string&)> run);

	GameContext& ctx_;
	std::function<std::filesystem::path()> chartFolder_;
	std::vector<Command> commands_;

	TextInput input_;        // 入力欄 (無効なら閉じている)
	Completion completion_;
	History history_;
	std::string message_;    // 結果メッセージ (改行で複数行)
	Stopwatch messageTimer_;
	bool exporting_ = false;
	// 結果メッセージの出し方: 短いものは MessageDuration 秒。行が多いものは、MessageRows 行ずつ見せながら、
	// ScrollDelay 秒たってから 1 行 ScrollSeconds 秒で下へ送り、最後の行まで見せてから MessageHold 秒で消す
	static inline constexpr double MessageDuration = 5.0; // 秒
	static inline constexpr int MessageRows = 12;
	static inline constexpr double ScrollDelay = 2.5;
	static inline constexpr double ScrollSeconds = 0.8;
	static inline constexpr double MessageHold = 3.0;
	// message_ を、幅 width (px) に収まる行に分ける
	std::vector<std::string> MessageLines(int width) const;
};

} // namespace tmg
