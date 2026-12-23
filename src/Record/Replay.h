#pragma once
#include "Platform.h"
#include "Chart/GameEnvironment.h"
#include "Config/KeyConfig.h"
#include "Core/FrameInput.h"

namespace tmg {

class Localization;

class GameConfig;

// 演奏データ: 1 回の演奏を再現するのに要るもの一式 (ファイル .tmgreplay に保存する)
//   - 譜面: ファイル・コース・解析に使った乱数の種 (同じ種で読むと RandomRate なども同じになる)・ファイルの指紋
//   - 設定: 譜面の解析と判定に効く設定 (SettingNames)。書き出すときは一時的にこの値にする
//   - 出来事: 叩いた打面と時刻 (判定に使った譜面上の時刻)、オート演奏の切り替え
//   - マウスの位置: 演奏中に動いたときの位置と時刻 (スキンが game.mouse_x・mouse_y で使う。書き出すときにこの位置にする)
//   - キーとマウスのボタン: 演奏中に押した・離したものと時刻 (スキンが key_down・mouse_down などで使う。叩いた判定には使わない)
//   - 結果: 曲が終わった時点の成績 (書き出した結果と同じになったか確かめる)
//
// 演奏画面は演奏のたびに記録し、曲が終わったら Replays/last.tmgreplay に保存する (RecordState)。
// /SaveReplay で名前を付けて残し、/Record で書き出す。
// ファイルは UTF-8 のテキスト (1 行 1 項目)。時刻は秒で、double をそのまま戻せる最短の表記 (NumberParse::ToString。ロケールに依らない) で書く
// (版 1 のファイルは時刻が ms なので、読むときに秒にする)。
class Replay {
public:
	class Event {
	public:
		enum class Kind { Hit, AutoOn, AutoOff };
		double time = 0;   // 譜面上の時刻 (秒)
		Kind kind = Kind::Hit;
		DrumPad pad = DrumPad::LeftDon; // Hit のとき
	};
	// マウスの位置 (演奏中に動いたとき)
	class MouseMove {
	public:
		double time = 0; // 譜面上の時刻 (秒)
		int x = 0;       // ゲームの画面の座標 (game.mouse_x・mouse_y と同じ)
		int y = 0;
	};
	// キー・マウスのボタンを押した・離した (番号は FrameInput と同じ)
	class KeyChange {
	public:
		double time = 0; // 譜面上の時刻 (秒)
		int index = 0;
		bool down = false;
	};
	class Result {
	public:
		long score = 0, good = 0, ok = 0, bad = 0, roll = 0, combo = 0;
		long maxCombo = -1; // 最大コンボ (-1: 記録が無い。最大コンボを記録する前の演奏データ)
		// 最大コンボは、両方に記録があるときだけ比べる
		bool operator==(const Result& other) const {
			return score == other.score && good == other.good && ok == other.ok && bad == other.bad && roll == other.roll &&
				combo == other.combo && (maxCombo < 0 || other.maxCombo < 0 || maxCombo == other.maxCombo);
		}
		std::string Describe(const Localization& lang) const;
	};

	std::string title;
	std::string chartPath;
	bool fromDrag = false;     // ドロップで開いた譜面か (コースが無いときの選び方が変わる)
	int course = 3;            // 選んだコース
	unsigned int seed = 0;     // 解析に使った乱数の種
	std::string chartHash;     // 譜面ファイルの指紋 (FNV-1a 64bit。書き出すときに譜面が変わっていないか見る)
	std::string date;          // 演奏した日時 (yyyy-mm-dd hh:mm:ss)
	bool autoAtStart = false;  // 始めたときにオート演奏だったか
	std::vector<std::pair<std::string, std::string>> settings; // SettingNames の値
	Result result;
	std::vector<Event> events;
	std::vector<MouseMove> mouse; // 時刻の順 (空: マウスを記録する前の演奏データ)
	std::vector<KeyChange> keys;  // 時刻の順

	// プレイヤーが叩いた区間があるか (最初から最後までオート演奏なら false)
	bool HasPlayerInput() const;

	bool Save(const std::filesystem::path& path, std::string& error, const Localization& lang) const;
	static std::optional<Replay> Load(const std::filesystem::path& path, std::string& error, const Localization& lang);

	// 譜面の解析と判定に効く設定の名前 (config.json の "Config" の項目名)
	//   解析 (ConstantSCROLL など)・時刻 (SongPlaySpeed・SongOffset・SongBlankTime)・判定 (Judge*)・オート演奏の連打 (RollSpeed)
	static inline constexpr std::array<const char*, 13> SettingNames = {
		"SongPlaySpeed", "SongBlankTime", "SongOffset", "ConstantSCROLL", "ConstantBPM", "AddSCROLL",
		"RandomRate", "EnvironmentMode", "JudgeGood", "JudgeOk", "JudgeBad", "JudgeOffset", "RollSpeed" };
	// name が SettingNames のどれかか (演奏データが変えてよい設定か)
	static bool IsSettingName(std::string_view name) {
		return std::any_of(SettingNames.begin(), SettingNames.end(), [&](const char* known) { return name == known; });
	}
	// config から SettingNames の値を読む。EnvironmentMode は、譜面を読んだときの再現環境 environment にする (genre.ini で、設定と違うことがあるため)
	static std::vector<std::pair<std::string, std::string>> SettingsOf(const GameConfig& config, GameEnvironment environment);
	// ファイルの指紋 (読めなければ空)
	static std::string HashOf(const std::string& path);

	// 保存先: Replays/ 、最後の演奏: Replays/last.tmgreplay
	static inline const std::filesystem::path Folder = L"Replays";
	static inline const std::filesystem::path LastPath = Folder / L"last.tmgreplay";
	// 名前 (またはパス) から演奏データのファイル。名前ならファイル名に使えない文字を除いて Replays/<名前>.tmgreplay
	static std::filesystem::path PathFor(const std::string& nameOrPath);
	static inline constexpr const wchar_t* Extension = L".tmgreplay";
	// 拡張子が .tmgreplay か (大文字小文字は問わない。ChartFormatOf と同じ見分け方)
	static bool IsReplayPath(const std::filesystem::path& path);

	// ファイル名に使えない文字を除き、長すぎれば切る (UTF-8 の文字の途中では切らない)
	static std::string SafeFileName(const std::string& name);
	// 今の日時 (format は strftime の書式)
	static std::string Now(const char* format);
};

} // namespace tmg
