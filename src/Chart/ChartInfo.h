#pragma once
#include "Platform.h"
#include "Chart/ChartResult.h"
#include "Chart/ChartSource.h"
#include "Chart/ChartTypes.h"

namespace tmg {

// 点数のヘッダー (使うのは EnvironmentMode = Taikodaijiro だけ。DaijiroScoring)。数として読めない値は、空と同じにする
class ScoreHeader {
public:
	bool initLine = false;       // SCOREINIT: の行がある (値が空でも)
	std::optional<double> init;  // SCOREINIT: ("1000,1200" なら 1000)
	std::optional<double> diff;  // SCOREDIFF:
	std::optional<int> mode;     // SCOREMODE:
};

// 1 コース分の情報 (BaseTaikoProject の CourseInfo に相当)
class CourseInfo {
public:
	static inline constexpr int kDefaultCourse = 3; // COURSE: が無ければ Oni
	static inline constexpr int kUnknownCourse = -1; // COURSE: が下の 5 つのどれでもない (読み終えたら残らない。ChartInfoReader::Read)

	// COURSE: に書く名前 (0〜4。書くときの大文字小文字は問わない)
	static inline constexpr const char* kNames[] = { "Easy", "Normal", "Hard", "Oni", "Edit" };
	// COURSE: の値 (数字か名前) のコース。どれでもなければ kUnknownCourse
	static int Parse(std::string_view value);

	int course = kDefaultCourse;           // 0:Easy 1:Normal 2:Hard 3:Oni 4:Edit
	int level = 0;                         // LEVEL: (0 以下なら 10 として表示)
	std::vector<int> balloon;              // BALLOON: (このコースの風船・くす玉の打数)
	ScoreHeader score;                     // SCOREINIT: など
	SCROLLType scrollType = SCROLLType::Normal; // #BMSCROLL / #HBSCROLL

	int startLine = 0; // "#START" の行 (ChartSource::Lines の添字)
	int endLine = 0;   // "#END" の行。無ければ最終行の次

	int DisplayLevel() const { return level <= 0 ? 10 : level; }
};

// 譜面全体の情報 (BaseTaikoProject の ChartInfo に相当)
//   値は書かれていたままの文字列/数値で持ち、ゲームへの反映 (曲の読み込みなど) は各パーサーが行う
class ChartInfo {
public:
	std::string title;
	std::string subtitle;
	std::string wave;                  // WAVE: (譜面ファイルからの相対パス)
	std::string waveUrl;               // WAVEURL: (WAVE: のファイルが無いとき yt-dlp で取得する音源の URL)
	double bpm = 120;
	double offset = 0;                 // OFFSET: (秒)
	double tmgVersion = 0;             // TMGVERSION: (.tmg の書き方の版。1 以上なら NowValue.… を、行を読む前に数へ置き換えず、式の中で読む)
	std::optional<double> songVolume;  // SONGVOL:
	double demoStart = 0;              // DEMOSTART: (秒。選曲画面の試聴を始める位置)
	double total = 100;                // TOTAL: (魂ゲージの増え方の百分率。100 で普通)
	std::optional<double> seVolume;    // SEVOL:
	std::string skin;                  // SKIN: (演奏に使うスキン。Skins の中のフォルダ名か、譜面のフォルダからのパス (譜面に同梱したスキン)。SkinLoading::OfChart)
	std::vector<CourseInfo> courses;   // ファイルに書かれた順

	// 指定したコース (同じコースが複数あれば後のもの)。無ければ nullptr
	const CourseInfo* FindCourse(int course) const;
};

// 譜面ファイルからヘッダとコースの範囲を読む (BaseTaikoProject の ChartReader::GetChartInfo に相当)
//
//   - "#START" ～ "#END" の外にある "KEY:VALUE" をヘッダとして読む
//   - COURSE: / LEVEL: / BALLOON: / #BMSCROLL / #HBSCROLL は、その後に来る "#START" のコースの情報になる
//     (COURSE:・LEVEL:・SCOREMODE: は次のコースにも引き継ぐ。BALLOON: などはコースごと)
//   - ノーツの解析はしない (TjaChartParser / TmgChartParser が course の範囲だけを読む)
class ChartInfoReader {
public:
	ChartInfoReader();

	ChartResult<ChartInfo> Read(const ChartSource& source) const;
	// path のヘッダーだけを読む (曲リスト・譜面が決めるスキン。譜面の本体は文字列にしないので速い)。コースの行の範囲は使えない
	ChartResult<ChartInfo> ReadFile(const std::string& path, ChartFormat format) const;

	// URL の値 (WAVEURL:)。行のコメント除去は "//" で切るので "https://" も切れてしまう。
	// 元の行から読み、行頭か空白の直後の "//" だけをコメントとみなす
	static std::string UrlValue(std::string_view rawLine);

private:
	using HeaderHandler = ChartResult<void>(ChartInfoReader::*)(const std::string& value, ChartInfo& info, const ChartDiagnosis& at) const;
	using CourseHandler = ChartResult<void>(ChartInfoReader::*)(const std::string& value, CourseInfo& course, const ChartDiagnosis& at) const;

	// ---- ヘッダ ----
	ChartResult<void> Title(const std::string& value, ChartInfo& info, const ChartDiagnosis& at) const;
	ChartResult<void> SubTitle(const std::string& value, ChartInfo& info, const ChartDiagnosis& at) const;
	ChartResult<void> Wave(const std::string& value, ChartInfo& info, const ChartDiagnosis& at) const;
	ChartResult<void> WaveUrl(const std::string& value, ChartInfo& info, const ChartDiagnosis& at) const;
	ChartResult<void> Bpm(const std::string& value, ChartInfo& info, const ChartDiagnosis& at) const;
	ChartResult<void> Offset(const std::string& value, ChartInfo& info, const ChartDiagnosis& at) const;
	ChartResult<void> TmgVersion(const std::string& value, ChartInfo& info, const ChartDiagnosis& at) const;
	ChartResult<void> SongVolume(const std::string& value, ChartInfo& info, const ChartDiagnosis& at) const;
	ChartResult<void> DemoStart(const std::string& value, ChartInfo& info, const ChartDiagnosis& at) const;
	ChartResult<void> Total(const std::string& value, ChartInfo& info, const ChartDiagnosis& at) const;
	ChartResult<void> SeVolume(const std::string& value, ChartInfo& info, const ChartDiagnosis& at) const;
	ChartResult<void> SkinName(const std::string& value, ChartInfo& info, const ChartDiagnosis& at) const;

	// ---- コース ----
	ChartResult<void> Course(const std::string& value, CourseInfo& course, const ChartDiagnosis& at) const;
	ChartResult<void> Level(const std::string& value, CourseInfo& course, const ChartDiagnosis& at) const;
	ChartResult<void> Balloon(const std::string& value, CourseInfo& course, const ChartDiagnosis& at) const;
	ChartResult<void> ScoreInit(const std::string& value, CourseInfo& course, const ChartDiagnosis& at) const;
	ChartResult<void> ScoreDiff(const std::string& value, CourseInfo& course, const ChartDiagnosis& at) const;
	ChartResult<void> ScoreMode(const std::string& value, CourseInfo& course, const ChartDiagnosis& at) const;

	// 数値として読む。空なら nullopt、読めなければエラー
	static ChartResult<std::optional<double>> Number(const std::string& value, const ChartDiagnosis& at);
	// 先頭の数 (後ろは見ない)。無ければ nullopt
	static std::optional<double> LeadingNumber(std::string_view value);

	std::unordered_map<std::string, HeaderHandler> headerHandlers_;
	std::unordered_map<std::string, CourseHandler> courseHandlers_;
};

} // namespace tmg
