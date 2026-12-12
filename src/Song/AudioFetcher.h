#pragma once
#include "Platform.h"
#include "Util/Localization.h"
#include "Core/FixedText.h"
#include "Util/ChildProcess.h"

namespace tmg {

// 譜面ヘッダの WAVEURL: の音源を yt-dlp で取得し、キャッシュに保存する
//
//   キャッシュ: 作業フォルダの Cache/Audio/<URL のハッシュ>.ogg (区切りは OS に合わせる。次からはここから読む)
//   取得:       yt-dlp -x --audio-format vorbis (変換に ffmpeg を使う)。一時フォルダ (Cache/Audio/tmp) に作り、
//               できあがったらキャッシュへ移す (途中で止めても壊れたファイルがキャッシュに残らない)
//
// 取得は専用のスレッドで行い、ゲームのスレッドは State / 進み具合を見るだけ。Cancel で yt-dlp (と ffmpeg) を止める。
// yt-dlp はシェルを通さずに引数の配列で起動する (ChildProcess)。URL は "http://" か "https://" で始まり、'"' や制御文字を
// 含まないものだけ受け付け、"--" の後に 1 つの引数として渡す (yt-dlp のオプションとして読ませない)。
class AudioFetcher {
public:
	enum class State { Idle, Running, Succeeded, Failed, Canceled };

	AudioFetcher() = default;
	~AudioFetcher();
	AudioFetcher(const AudioFetcher&) = delete;
	AudioFetcher& operator=(const AudioFetcher&) = delete;

	// url のキャッシュの場所 (作業フォルダからの相対パス、UTF-8)
	static std::string CachePathFor(const std::string& url);
	// url の音源がキャッシュにあれば、そのパス
	static std::optional<std::string> CachedPathFor(const std::string& url);
	// 受け付ける URL か
	static bool IsAcceptableUrl(const std::string& url);

	// 取得を始める。ytDlpPath は yt-dlp の実行ファイル (空か名前だけなら、ゲームのフォルダの tools の直下にあるもの、無ければ PATH から探す)、
	// ffmpegPath は空なら tools の直下にあるもの (無ければ yt-dlp に任せる)
	// (lang: 知らせの文の訳。読むだけで、取得のスレッドからも使う)
	void Start(const std::string& url, const std::string& ytDlpPath, const std::string& ffmpegPath, const Localization& lang);
	// 止める (取得中なら yt-dlp を終わらせ、スレッドの終わりを待つ)
	void Cancel();

	State GetState() const { return state_; }
	bool IsRunning() const { return state_ == State::Running; }
	// 進み具合 (0..100。分からなければ -1)
	double Progress() const { return progress_; }
	// できあがったキャッシュのパス (Succeeded のとき)
	const std::string& ResultPath() const { return resultPath_; }
	// 失敗の理由・今の作業 (yt-dlp の最後の出力など)
	std::string Message() const;

	// 読み込み画面用: 「音源を取得中... 45.3%」のような 1 行 (ヒープを使わずに書く)
	template<size_t N>
	void StatusText(FixedText<N>& text, const Localization& lang) const {
		std::lock_guard<std::mutex> lock(mutex_);
		const double progress = progress_;
		const std::string line = progress >= 0 ? lang.Format("音源を取得中 (yt-dlp)... {0}%  [Esc で中止]", std::format("{:.1f}", progress))
			: lang.Tr("音源を取得中 (yt-dlp)...  [Esc で中止]");
		text.Format("%s", line.c_str());
		if (!message_.empty()) { text.Append("  %s", message_.c_str()); }
	}

private:
	void Run(std::string url, std::string ytDlpPath, std::string ffmpegPath, const Localization& lang);
	void SetMessage(const std::string& message);
	void Join();

	std::thread worker_;
	std::atomic<State> state_ = State::Idle;
	std::atomic<double> progress_ = -1;   // 0..100 (分からなければ -1)
	std::atomic<bool> cancel_ = false;
	std::string resultPath_;

	mutable std::mutex mutex_;            // message_ と process_ を守る
	std::string message_;
	ChildProcess* process_ = nullptr; // 動かしている yt-dlp (Cancel で止める)
};

} // namespace tmg
