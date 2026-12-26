#pragma once
#include "Platform.h"

namespace tmg {

class ChildProcess;

// 自動更新。GitHub の Releases (このゲームのリポジトリの最新のリリース) に新しい版があるかを確かめ、
// 選んだらダウンロードして、ゲームを終えるときに入れ替える (再起動もできる)。
//
// 流れ:
//   1. 起動したとき (Begin): 前の更新の後片付け (Update フォルダの、ダウンロードしたもの) と、前の入れ替えの結果の知らせ (Installed など)。
//      check なら最新のリリースを読み、その版 (リリースの名前。v1.1 など) が今の版 (Application::Version) より新しければ知らせる (Found)
//   2. 選んだら (Download): この OS のパッケージ (リリースの添付ファイル。PackageKeyword を名前に含む .zip) を
//      ダウンロードし、大きさ (と GitHub が出す SHA-256) を確かめて Update/new に展開する (Ready)
//   3. 終えるとき (Application::Shutdown。画面・音・スキンを閉じた後。開いているファイルは入れ替えられないので): Install で入れ替える。
//      再起動を頼まれていれば (RequestRestart)、入れ替えた exe を起動する
//
// 入れ替え (Install):
//   - パッケージの中のファイルを、ゲームのフォルダの同じ場所へ移す。前からあったものは Update/Previous へ移す
//     (前の版。戻したいとき用。次の入れ替えで消す)
//   - 前の版のパッケージにだけあったファイル (パッケージの ReleaseFiles.txt の一覧の差) も Update/Previous へ移す
//     (なくなったスキンの部品などが残らないように)
//   - Songs・Replays・Recordings・Cache・Update・config.json・*.log には触らない (パッケージにあっても)。
//     自分で入れたスキン (Skins の中の、パッケージに無いフォルダ) にも触らない
//   - どれかを移せなければ、移した分を戻して、前の版のままにする
//   - Linux: 前のファイルが実行できたなら、新しいものも実行できるようにする。exe (ExecutableName) は必ず実行できるようにする
//     (Windows で作った zip には、実行できる印が無い)
//   - 結果は Update/result.txt に書き、次に起動したときに知らせる
// リリースの書き方 (GitHub): 名前を版にする (v1.1 など。タグは日付など何でもよい)。
// 添付するパッケージは TaikoManyGimmicks-windows.zip・TaikoManyGimmicks-linux.zip (中身は exe などを直下に。1 つのフォルダに入れてもよい)。
// ダウンロードには OS にある curl を使う (Windows 10 以降は System32 にある)。展開はゲームがする (Util/ZipArchive)。
// 動作確認用: 環境変数 TMG_UPDATE_API があれば、最新のリリースの情報をそこから読む (file:// も使える)
//
// スレッド: どれもゲームのスレッドから呼ぶ。通信・展開は裏のスレッド (このオブジェクトが持ち、破棄で止めて待つ)
class Updater {
public:
	// 最新のリリースの情報 (GitHub の API)
	static inline constexpr std::string_view LatestReleaseApi = "https://api.github.com/repos/barrier15300/TaikoManyGimmicks/releases/latest";
	// この OS のパッケージ (リリースの添付ファイル) の名前に含むもの (小文字で比べる。例: TaikoManyGimmicks-windows.zip)・拡張子
#ifdef _WIN32
	static inline constexpr std::string_view PackageKeyword = "windows";
	static inline constexpr std::string_view ExecutableName = "TaikoManyGimmicks.exe";
#else
	static inline constexpr std::string_view PackageKeyword = "linux";
	static inline constexpr std::string_view ExecutableName = "TaikoManyGimmicks";
#endif
	static inline constexpr std::string_view PackageExtension = ".zip";
	// パッケージに入れる、そのパッケージのファイルの一覧 (1 行に 1 つ。/ で区切った相対パス。tools/MakeRelease.py が作る)
	static inline constexpr std::string_view FileListName = "ReleaseFiles.txt";

	// 新しい版 (リリース)
	class Release {
	public:
		std::string version;     // 版 (リリースの名前に数があれば名前 (v1.1 など)。無ければタグ)。今の版と比べ、画面に出す
		std::string tag;         // タグ (2026_12_08 など)
		std::string name;        // リリースの名前
		std::string notes;       // リリースの説明 (Markdown)
		std::string assetName;   // パッケージのファイル名
		std::string assetUrl;    // パッケージのダウンロード先
		std::int64_t assetSize = 0;
		std::string assetSha256; // 16 進の小文字 (GitHub が出していなければ空)

		// 画面に出すパッケージの大きさ ("12.3 MB")
		std::string SizeText() const;
		// 画面に出す説明 (名前 (版と違えば) と、説明の最初の何行か。GitHub が足す「Full Changelog」の行と、太字の ** は除く)
		std::string Summary() const;
	};
	// 知らせること (TakeEvent)
	enum class EventKind {
		Found,          // 新しい版がある (release)
		UpToDate,       // 新しい版は無い (Check で確かめたときだけ)
		CheckFailed,    // 確かめられなかった (problem。Check で確かめたときだけ。起動したときのものはログにだけ書く)
		Ready,          // ダウンロード・展開できた (release)。終えるときに入れ替える
		DownloadFailed, // ダウンロード・展開できなかった (problem)
		Installed,      // 前に終えたときに入れ替えた (release.version)
		InstallFailed,  // 前に終えたときに入れ替えられなかった (release.version・problem)。前の版のまま
	};
	class Event {
	public:
		EventKind kind = EventKind::Found;
		Release release;
		// 理由 (Localization::Format の文。{0} に detail が入る)
		std::string problem;
		std::string detail;
	};
	enum class Stage {
		Idle,        // 何もしていない (確かめていない・新しい版が無い・失敗した)
		Checking,    // 確かめている
		Found,       // 新しい版がある (ダウンロードはまだ)
		Downloading, // ダウンロード・展開している
		Ready,       // 入れ替えを待っている
	};
	// 終えるときの入れ替え (TakeInstall で受け取って、Install に渡す)
	class Pending {
	public:
		std::string version;
		std::filesystem::path root; // 展開したパッケージの中身 (Update/new かその中のフォルダ)
		bool restart = false;       // 入れ替えたら起動し直す
	};

	Updater() = default;
	~Updater();
	Updater(const Updater&) = delete;
	Updater& operator=(const Updater&) = delete;

	// 起動したとき (1 回)。currentVersion: 今の版。check: 新しい版を確かめる (設定 CheckUpdates)
	void Begin(std::string_view currentVersion, bool check);
	// 新しい版を確かめ直す (/Update check)。結果は UpToDate・CheckFailed も知らせる。確かめている・ダウンロードしている途中なら false
	bool Check();
	// 見つけた版をダウンロードする。Found でなければ false
	bool Download();
	// 準備ができたら (今できていれば今)、ゲームを終えて起動し直してほしい。ゲームを終えるのは SceneDirector (WantsRestart を見る)
	void RequestRestart() { restartRequested_ = true; }
	void CancelRestart() { restartRequested_ = false; }
	bool RestartRequested() const { return restartRequested_; }
	// 今ゲームを終えて、入れ替えて起動し直してほしいか (RequestRestart して、準備ができている)
	bool WantsRestart() const { return restartRequested_ && CurrentStage() == Stage::Ready; }

	Stage CurrentStage() const;
	// 今の版 (Begin で受け取ったもの)
	const std::string& CurrentVersion() const { return currentVersion_; }
	// 見つけた版 (Found・Downloading・Ready のとき)
	std::optional<Release> FoundRelease() const;
	// 知らせること (古いものから 1 つずつ)
	std::optional<Event> TakeEvent();
	// 終えるときに入れ替えるもの (Ready のとき。受け取ったら、もう渡さない)
	std::optional<Pending> TakeInstall();

	// 入れ替える (Application::Shutdown から。画面・音・スキンを閉じた後。作業フォルダはゲームのフォルダ)。
	// 結果は Update/result.txt (次に起動したときの Installed・InstallFailed) とログへ。pending.restart なら、入れ替えた exe を起動する
	static void Install(const Pending& pending);

	// ---- 版 (どこからでも使える。テスト用にも出しておく) ----
	// 版の文字列 (ver1.0・v1.2.3・1.1 など) の数の並び (数でない文字で区切る)。数が無ければ空
	static std::vector<int> VersionNumbers(std::string_view version);
	// version が current より新しいか (数の並びを前から比べる。足りないところは 0。version に数が無ければ false)
	static bool IsNewer(std::string_view version, std::string_view current);
	// 最新のリリースの JSON (GitHub の API) からリリースを読む。この OS のパッケージが無ければ assetUrl が空。読めなければ nullopt (error に理由)
	// 版はリリースの名前から読む (タグは日付にしているため)。名前に数が無ければタグから
	static std::optional<Release> ParseRelease(const std::string& json, std::string& error);

private:
	// 裏のスレッドで動かす (前のものが終わってから)
	void StartWorker(std::function<void()> work, Stage failed); // failed: 例外で止まったときに戻す段階
	void PushEvent(Event event);
	// 裏のスレッドから: 後片付けと前の入れ替えの結果
	void CleanUp();
	// 裏のスレッドから: 確かめる (manual なら結果を必ず知らせる)
	void RunCheck(bool manual);
	void RunDownload(Release release);
	// 裏のスレッドから: args (curl) を起動して終わるのを待つ (破棄のときは止める)。終了コードを返す (起動できない・止めたなら nullopt)。
	// output に出力 (最後の数行)
	std::optional<unsigned long> RunProcess(const std::vector<std::string>& args, std::string& output);
	void SetStage(Stage stage);

	std::string currentVersion_;  // (裏のスレッドが読む。Begin の後は変えない)
	bool restartRequested_ = false; // (ゲームのスレッドだけ)
	std::thread worker_;
	std::atomic<bool> cancel_ = false;
	mutable std::mutex mutex_;    // ここから下を守る
	Stage stage_ = Stage::Idle;
	std::optional<Release> found_;
	std::filesystem::path packageRoot_;
	std::vector<Event> events_;
	ChildProcess* running_ = nullptr; // 裏のスレッドが待っているプロセス (破棄のときに止める)
};

} // namespace tmg
