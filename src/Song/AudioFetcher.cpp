#include "Song/AudioFetcher.h"
#include "Util/Encoding.h"
#include "Util/ExternalTools.h"
#include "Util/NumberParse.h"
#include "Util/WorkerThread.h"

namespace tmg {

AudioFetcher::~AudioFetcher() {
	Cancel();
}

// ------------------------------------------------------------
// キャッシュ
// ------------------------------------------------------------

std::string AudioFetcher::CachePathFor(const std::string& url) {
	// URL の FNV-1a (64bit) を 16 進 16 桁にした名前
	unsigned long long hash = 1469598103934665603ull;
	for (unsigned char c : url) {
		hash ^= c;
		hash *= 1099511628211ull;
	}
	const std::string name = std::format("{:016x}", hash);
	// (区切りは OS に合わせる。Windows 以外で "\\" をつなぐと、"Cache\\Audio\\…" という名前の 1 つのファイルになってしまう)
	return Encoding::FromPath(std::filesystem::path(L"Cache") / L"Audio" / Encoding::ToPath(name + ".ogg"));
}

std::optional<std::string> AudioFetcher::CachedPathFor(const std::string& url) {
	if (url.empty()) { return std::nullopt; }
	const std::string path = CachePathFor(url);
	std::error_code error;
	if (std::filesystem::is_regular_file(Encoding::ToPath(path), error) && std::filesystem::file_size(Encoding::ToPath(path), error) > 0) {
		return path;
	}
	return std::nullopt;
}

bool AudioFetcher::IsAcceptableUrl(const std::string& url) {
	// "http://" か "https://" で始まるものだけ: '-' で始まる値 (yt-dlp のオプションとして読まれる) や、
	// "ytsearch:" などの URL でない指定、ファイルのパスは受け付けない (yt-dlp には "--" の後に 1 つの引数として渡す)
	if (!(url.starts_with("http://") || url.starts_with("https://"))) { return false; }
	for (unsigned char c : url) {
		if (c < 0x20 || c == 0x7F || c == '"') { return false; }
	}
	return true;
}

// ------------------------------------------------------------
// 取得
// ------------------------------------------------------------

void AudioFetcher::Start(const std::string& url, const std::string& ytDlpPath, const std::string& ffmpegPath, const Localization& lang) {
	Cancel();
	cancel_ = false;
	progress_ = -1;
	resultPath_.clear();
	SetMessage("");
	state_ = State::Running;
	worker_ = WorkerThread::Start([this, url, ytDlpPath, ffmpegPath, &lang] { Run(url, ytDlpPath, ffmpegPath, lang); }, [this](const std::string& reason) {
		SetMessage(reason);
		state_ = cancel_ ? State::Canceled : State::Failed;
	});
}

void AudioFetcher::Cancel() {
	cancel_ = true;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if (process_ != nullptr) { process_->Terminate(); }
	}
	Join();
}

void AudioFetcher::Join() {
	if (worker_.joinable()) { worker_.join(); }
}

std::string AudioFetcher::Message() const {
	std::lock_guard<std::mutex> lock(mutex_);
	return message_;
}

void AudioFetcher::SetMessage(const std::string& message) {
	std::lock_guard<std::mutex> lock(mutex_);
	message_ = message;
}

void AudioFetcher::Run(std::string url, std::string ytDlpPath, std::string ffmpegPath, const Localization& lang) {
	auto finish = [this](State state, const std::string& message) {
		if (!message.empty()) { SetMessage(message); }
		state_ = cancel_ ? State::Canceled : state;
	};
	if (!IsAcceptableUrl(url)) {
		finish(State::Failed, lang.Tr("WAVEURL: は http:// か https:// で始まる URL にしてください"));
		return;
	}

	// 一時フォルダに作り、できあがったらキャッシュへ移す
	std::error_code error;
	const std::filesystem::path cachePath = std::filesystem::absolute(Encoding::ToPath(CachePathFor(url)), error);
	const std::filesystem::path tempDir = cachePath.parent_path() / L"tmp";
	std::filesystem::create_directories(tempDir, error);
	const std::string stem = Encoding::FromPath(cachePath.stem());
	// 前回の残りを消す (読めないフォルダでも例外にしない)
	for (std::filesystem::directory_iterator it(tempDir, error), end; !error && it != end; it.increment(error)) {
		std::error_code removeError;
		if (Encoding::FromPath(it->path().stem()).starts_with(stem)) { std::filesystem::remove(it->path(), removeError); }
	}
	error.clear();
	const std::filesystem::path tempOutput = tempDir / Encoding::ToPath(stem + ".ogg");

	// yt-dlp --no-playlist --newline --color never --encoding utf-8 -f bestaudio/best -x --audio-format vorbis -o <tmp> [--ffmpeg-location <ffmpeg>] -- <url>
	// 引数の配列で直接起動する (シェルを通さないので、URL の $(…) などはコマンドにならない)。URL は "--" の後に置き、オプションとして読ませない
	std::string outputTemplate = Encoding::FromPath(tempDir / Encoding::ToPath(stem));
	for (size_t at = outputTemplate.find('%'); at != std::string::npos; at = outputTemplate.find('%', at + 2)) {
		outputTemplate.insert(at, "%"); // 出力の書式では "%%" が '%' (フォルダの名前の '%' を書式として読ませない)
	}
	outputTemplate += ".%(ext)s";
	ChildProcess::Arguments command = { ExternalTools::Locate(ytDlpPath.empty() ? std::string("yt-dlp") : ytDlpPath),
		"--no-playlist", "--newline", "--color", "never", "--encoding", "utf-8", "-f", "bestaudio/best",
		"-x", "--audio-format", "vorbis", "-o", outputTemplate };
	// (名前だけなら、tools にあるもの。無ければ渡さない: yt-dlp は --ffmpeg-location をパスとして読み、名前だけでは見つけられない。渡さなければ PATH から探す)
	const std::string ffmpeg = ExternalTools::Locate(ffmpegPath.empty() ? std::string("ffmpeg") : ffmpegPath);
	if (const std::filesystem::path path = Encoding::ToPath(ffmpeg); path.has_parent_path() || path.has_root_name()) { command.insert(command.end(), { "--ffmpeg-location", ffmpeg }); }
	command.insert(command.end(), { "--", url });

	ChildProcess process;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if (cancel_) {
			state_ = State::Canceled;
			return;
		}
		if (!process.Start(command)) {
			message_ = lang.Tr("yt-dlp を起動できませんでした (ゲームのフォルダの tools に置くか、config.json の YtDlpPath を確認してください)");
			state_ = State::Failed;
			return;
		}
		process_ = &process;
	}

	// (この関数を抜けるときは (例外でも)、process が消える前に process_ を外す)
	const auto forget = [this](ChildProcess*) {
		std::lock_guard<std::mutex> lock(mutex_);
		process_ = nullptr;
	};
	std::unique_ptr<ChildProcess, decltype(forget)> running(&process, forget);
	std::string line;
	std::string lastError;
	while (process.ReadLine(line)) {
		// "[download]  45.3% of ..." → 進み具合
		if (line.starts_with("[download]")) {
			const size_t percent = line.find('%');
			if (percent != std::string::npos) {
				size_t begin = percent;
				while (begin > 0 && (std::isdigit((unsigned char)line[begin - 1]) || line[begin - 1] == '.')) { --begin; }
				double value = 0;
				if (NumberParse::TryDouble(std::string_view(line).substr(begin, percent - begin), value)) { progress_ = value; }
			}
			continue;
		}
		if (line.starts_with("ERROR")) { lastError = line; }
		if (line.starts_with("[ExtractAudio]")) { SetMessage(lang.Tr("変換中 (ffmpeg)")); }
	}
	const unsigned long exitCode = process.Wait();
	running.reset();

	if (cancel_) {
		std::filesystem::remove(tempOutput, error);
		state_ = State::Canceled;
		return;
	}
	if (exitCode != 0 || !std::filesystem::is_regular_file(tempOutput, error)) {
		finish(State::Failed, lastError.empty() ? lang.Format("yt-dlp が失敗しました (終了コード {0})", exitCode) : lastError);
		return;
	}
	std::filesystem::rename(tempOutput, cachePath, error);
	if (error) {
		finish(State::Failed, lang.Format("キャッシュに保存できませんでした: {0}", Encoding::FromPath(cachePath)));
		return;
	}
	resultPath_ = CachePathFor(url);
	progress_ = 100;
	finish(State::Succeeded, "");
}

} // namespace tmg
