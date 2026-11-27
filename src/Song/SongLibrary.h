#pragma once
#include "Platform.h"

namespace tmg {

class Localization;

// 曲リスト 1 曲分 (譜面ファイルのヘッダ情報)
class SongData {
public:
	static inline constexpr int kCourseCount = 5; // Easy, Normal, Hard, Oni, Edit

	std::string path = "";
	std::string title = "";
	std::string subtitle = "";
	double bpm = 0;
	int level[kCourseCount]{ 0,0,0,0,0 };
	bool course[kCourseCount]{ false,false,false,false,false };
	int r = 0, g = 0, b = 0, a = 0;

	std::string wavePath = "";  // 曲ファイル (選曲画面の試聴用)
	std::string waveUrl = "";   // WAVEURL: (曲ファイルが無いとき、取得済みならキャッシュで試聴する)
	double songVolume = 100;    // SONGVOL: (省略時 100)
	double demoStart = 0;       // DEMOSTART: (秒。試聴を始める位置)
};

// 選曲画面での選択状態 (旧グローバル SongSelector / CourseSelector / CourseSelect)
class SongSelection {
public:
	int songIndex = 0;         // SongLibrary::Songs() の添字
	int course = 0;            // -1 は「曲選択に戻る」
	bool choosingCourse = false;
	int cursorSong = -1;       // 選曲画面で選んでいる曲 (Songs() の添字。ジャンルの箱なら -1)。描くたびに決める (スキンの要素が読む)
};

class SongGenre;

// 選曲画面に並ぶ箱 1 つ (曲かジャンル)。FreedomBarrierStyle の BoxData に相当
class SongBox {
public:
	int songIndex = -1;                 // 曲なら Songs() の添字
	std::unique_ptr<SongGenre> genre;   // ジャンルなら中身
	int addR = 0, addG = 0, addB = 0;   // 箱に加算する色 (所属ジャンルの色)

	bool IsGenre() const { return genre != nullptr; }
};

// ジャンル (フォルダ内の genre.ini)。FreedomBarrierStyle の GenreData に相当
//   GenreName=名前
//   GenreCaption=説明
//   GenreColor=#RRGGBB      (箱の色)
class SongGenre {
public:
	std::string name;
	std::string caption;
	std::filesystem::path folder;    // genre.ini のあるフォルダ
	int addR = 0, addG = 0, addB = 0;
	bool open = false;               // 選曲画面で開いているか
	std::vector<SongBox> children;
};

// Songs フォルダの譜面一覧 (旧 FileLoad::LoadChartFiles / LoadTJAChartData / LoadTMGChartData と SongList)
class SongLibrary {
public:
	// lang: ダイアログ・読めなかった理由の文の訳 (読むだけ)
	explicit SongLibrary(const Localization& lang) : lang_(lang) {}

	// フォルダを走査して一覧を作り直す (genre.ini のあるフォルダはジャンルの箱になる)
	// シンボリックリンクの輪 (たどってきたフォルダへのリンク) の先と、読めないフォルダは読まずに、終わったらユーザーに伝える
	// folders を順に読み、1 つの一覧にする (無いフォルダは知らせて飛ばす)
	// quiet: おかしな所をダイアログで知らせない (コマンドラインから録画するとき。標準エラー出力に書く)
	void Scan(const std::vector<std::filesystem::path>& folders, bool quiet = false);

	// 曲の一覧 (ジャンルに関係なく平らに並べたもの)
	std::vector<SongData>& Songs() { return songs_; }
	const std::vector<SongData>& Songs() const { return songs_; }

	// 選曲画面に表示する箱の並び。開いているジャンルは中身も展開する。
	// 各階層ではジャンルを先に、曲を後に並べる (FreedomBarrierStyle の BoxDatasUpdate と同じ)
	std::vector<SongBox*> VisibleBoxes();

	// Scan するたびに増える (選曲画面が並びを作り直すきっかけ)
	int Generation() const { return generation_; }

	// path の曲が入っているジャンルを開く (VisibleBoxes に出るようにする)。曲が無ければ false
	bool RevealSong(const std::string& path);

	// 1 ファイルのヘッダとコース一覧だけを読む (ChartInfoReader を使う)。読めなければ nullopt
	// (error があれば、読めなかった理由 (どのファイルの何行目で何が起きたか。ChartDiagnosis::Describe) を入れる)
	std::optional<SongData> ReadSong(const std::string& path, std::string* error = nullptr) const;

	// 曲の一覧を作るときに読めなかった譜面の一覧を書くファイル (作業フォルダ。読めなかった譜面が無ければ消す)
	static inline const std::string ErrorLogPath = "SongLoadErrors.log";

private:

	struct ScanState {
		int loaded = 0;
		int errors = 0;
		std::vector<std::string> failures; // 読めなかった譜面と理由 (ChartDiagnosis::Describe)
		std::vector<std::filesystem::path> ancestors; // 今読んでいるフォルダと、そこまでにたどったフォルダの実体 (canonical)
		std::vector<std::string> loops;      // シンボリックリンクの輪になっていたリンク
		std::vector<std::string> unreadable; // 読めなかったフォルダ
	};
	// 読めなかった譜面を知らせる (ダイアログに先頭の数件と理由、ErrorLogPath に全件)
	void ReportFailures(const std::vector<std::string>& failures, bool quiet) const;
	// directory に genre.ini があればジャンルの箱を 1 つ作り、無ければ中身をそのまま out に並べる
	void ScanDirectory(const std::filesystem::path& directory, std::vector<SongBox>& out, const SongBox& colorSource, ScanState& state);
	void ScanContents(const std::filesystem::path& directory, std::vector<SongBox>& out, const SongBox& colorSource, ScanState& state);
	bool AddSong(const std::filesystem::path& file, std::vector<SongBox>& out, const SongBox& colorSource, ScanState& state);
	static std::unique_ptr<SongGenre> ReadGenre(const std::filesystem::path& iniPath);
	static void AppendVisible(std::vector<SongBox>& boxes, std::vector<SongBox*>& out);
	bool RevealSongIn(std::vector<SongBox>& boxes, const std::string& path);

	const Localization& lang_;
	std::vector<SongData> songs_;
	std::vector<SongBox> roots_;
	int generation_ = 0;
};

} // namespace tmg
