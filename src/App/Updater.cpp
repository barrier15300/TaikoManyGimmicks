#include "App/Updater.h"
#include "Util/ChildProcess.h"
#include "Util/Encoding.h"
#include "Util/FileIo.h"
#include "Util/Localization.h"
#include "Util/Sha256.h"
#include "Util/Text.h"
#include "Util/WorkerThread.h"
#include "Util/ZipArchive.h"
#include <nlohmann/json.hpp>

namespace tmg {

namespace {

namespace fs = std::filesystem;

// 更新に使うフォルダ (ゲームのフォルダの中)。ダウンロードしたもの・展開したもの・前の版・結果
const fs::path kFolder = "Update";
const fs::path kLatestJson = kFolder / "latest.json";
const fs::path kPackage = kFolder / fs::path("package" + std::string(Updater::PackageExtension));
const fs::path kExtracted = kFolder / "new";
const fs::path kPrevious = kFolder / "Previous";
const fs::path kResult = kFolder / "result.txt";

// 送る User-Agent (GitHub の API は要る。誰が使っているかが分かるものは入れない)
constexpr std::string_view kUserAgent = "TaikoManyGimmicks-Updater";
// 出力のうち、理由として残す行の数
constexpr size_t kOutputLines = 4;
// リリースの説明のうち、確かめるダイアログに出す行の数
constexpr size_t kNotesLines = 20;

// 入れ替えないもの (パッケージにあっても): 一番上のフォルダ (小文字)・ファイル (小文字)・拡張子
constexpr std::array<std::string_view, 5> kKeptFolders = { "songs", "replays", "recordings", "cache", "update" };
constexpr std::array<std::string_view, 1> kKeptFiles = { "config.json" };
constexpr std::string_view kKeptExtension = ".log";

// 理由の文 (Localization::Format。{0} に詳しいこと)
constexpr const char* kCannotStart = TrKey("{0} を起動できません");
constexpr const char* kNetworkFailed = TrKey("通信できませんでした: {0}");
constexpr const char* kBadRelease = TrKey("リリースの情報を読めません: {0}");
constexpr const char* kNoPackage = TrKey("新しい版 {0} に、この OS 用のパッケージがありません");
constexpr const char* kWrongSize = TrKey("ダウンロードしたファイルの大きさが違います ({0})");
constexpr const char* kWrongHash = TrKey("ダウンロードしたファイルが壊れています (SHA-256 が違います)");
constexpr const char* kCannotExtract = TrKey("展開できません: {0}");
constexpr const char* kNoExecutable = TrKey("パッケージに {0} がありません");
constexpr const char* kCannotClearPrevious = TrKey("前の版のフォルダ (Update/Previous) を消せません: {0}");
constexpr const char* kCannotReplace = TrKey("{0} を入れ替えられません (ほかのアプリで開いていれば、閉じてください)");

// OS の curl など (Windows は System32 のもの。PATH の先にある別のもの (Git のものなど) より先に)
std::string SystemTool(std::string_view name) {
#ifdef _WIN32
	if (const char* root = std::getenv("SystemRoot")) {
		const fs::path path = Encoding::ToPath(root) / "System32" / Encoding::ToPath(std::string(name) + ".exe");
		std::error_code error;
		if (fs::is_regular_file(path, error)) { return Encoding::FromPath(path); }
	}
	return std::string(name) + ".exe";
#else
	return std::string(name);
#endif
}

// 動作確認用の、最新のリリースの情報の場所 (TMG_UPDATE_API)。無ければ空
std::string TestApi() {
	const char* api = std::getenv("TMG_UPDATE_API");
	return api != nullptr ? std::string(api) : std::string();
}

// curl の引数のうち、どの通信でも同じもの (https だけ。動作確認のときは file:// も)
ChildProcess::Arguments CurlArguments() {
	const std::string protocols = TestApi().empty() ? "=https" : "=https,file";
	return { SystemTool("curl"), "-sS", "-L", "--fail", "--proto", protocols, "--proto-redir", protocols, "-A", std::string(kUserAgent) };
}

bool ReadText(const fs::path& path, std::string& text) {
	std::ifstream file(path, std::ios::binary);
	if (!file) { return false; }
	text.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
	return true;
}

std::vector<std::string> Lines(const std::string& text) {
	std::vector<std::string> lines;
	for (std::string& line : Text::Split(text, '\n')) {
		if (!line.empty() && line.back() == '\r') { line.pop_back(); }
		lines.push_back(std::move(line));
	}
	return lines;
}

// ログに書く理由の文 (訳さずに {0} を埋める)
std::string Untranslated(const char* problem, const std::string& detail) {
	return Localization().Format(problem, detail);
}

// / で区切った相対パス
std::string GenericText(const fs::path& relative) {
	std::string text = Encoding::FromPath(relative);
	std::replace(text.begin(), text.end(), '\\', '/');
	return text;
}

// 入れ替えないもの (Songs・config.json など)
bool IsKept(const fs::path& relative) {
	const std::string first = Text::ToLower(Encoding::FromPath(*relative.begin()));
	const bool inFolder = std::distance(relative.begin(), relative.end()) > 1;
	if (inFolder && std::find(kKeptFolders.begin(), kKeptFolders.end(), first) != kKeptFolders.end()) { return true; }
	const std::string whole = Text::ToLower(GenericText(relative));
	if (std::find(kKeptFiles.begin(), kKeptFiles.end(), whole) != kKeptFiles.end()) { return true; }
	return Text::ToLower(Encoding::FromPath(relative.extension())) == kKeptExtension;
}

// 一覧で比べるときの名前 (Windows はファイル名の大文字・小文字を区別しないので、小文字にそろえる)
std::string ListKey(const fs::path& relative) {
#ifdef _WIN32
	return Text::ToLower(GenericText(relative));
#else
	return GenericText(relative);
#endif
}

// ファイルの一覧 (ReleaseFiles.txt) を読む (無ければ空)
std::vector<fs::path> ReadFileList(const fs::path& path) {
	std::vector<fs::path> files;
	std::string text;
	if (!ReadText(path, text)) { return files; }
	if (text.starts_with("\xEF\xBB\xBF")) { text.erase(0, 3); }
	for (const std::string& line : Lines(text)) {
		const std::string trimmed = Text::Trim(line);
		if (trimmed.empty() || trimmed.front() == '#') { continue; }
		const fs::path relative = Encoding::ToPath(trimmed).lexically_normal();
		if (FileIo::IsSafeRelative(relative)) { files.push_back(relative); }
	}
	return files;
}

#ifndef _WIN32
// 入れ替えたファイルを、実行できるようにする (Windows で作った zip には、実行できる印が無い)。
// before: 入れ替える前のファイルの状態。前のものが実行できたなら同じように。exe はいつも
void KeepExecutable(const fs::path& relative, const fs::file_status& before) {
	constexpr fs::perms executable = fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec;
	fs::perms add = fs::exists(before) ? before.permissions() & executable : fs::perms::none;
	if (GenericText(relative) == Updater::ExecutableName) { add = executable; }
	if (add == fs::perms::none) { return; }
	std::error_code error;
	fs::permissions(relative, add, fs::perm_options::add, error);
	if (error) { sys::Log("update: cannot make executable " + Encoding::FromPath(relative) + ": " + error.message()); }
}
#endif

// 展開したパッケージの中身の場所 (中身が 1 つのフォルダだけなら、その中)
fs::path PackageRoot(const fs::path& extracted) {
	std::error_code error;
	if (fs::is_regular_file(extracted / Encoding::ToPath(std::string(Updater::ExecutableName)), error)) { return extracted; }
	std::vector<fs::path> entries;
	for (fs::directory_iterator it(extracted, error), end; !error && it != end; it.increment(error)) { entries.push_back(it->path()); }
	if (entries.size() == 1 && fs::is_directory(entries.front(), error)) { return entries.front(); }
	return extracted;
}

} // namespace

// ============================================================
// 版
// ============================================================

std::string Updater::Release::SizeText() const {
	return std::format("{:.1f} MB", assetSize / 1048576.0);
}

std::string Updater::Release::Summary() const {
	std::vector<std::string> lines;
	if (!name.empty() && name != version) { lines.push_back(name); }
	for (std::string line : Lines(notes)) {
		// (GitHub が足す「**Full Changelog**: https://…」は、ここでは要らない)
		if (Text::ToLower(line).find("full changelog") != std::string::npos) { continue; }
		for (size_t at = line.find("**"); at != std::string::npos; at = line.find("**")) { line.erase(at, 2); }
		// (空の行は続けない・始めに置かない)
		const bool blank = Text::Trim(line).empty();
		if (blank && (lines.empty() || Text::Trim(lines.back()).empty())) { continue; }
		lines.push_back(blank ? std::string() : line);
	}
	while (!lines.empty() && lines.back().empty()) { lines.pop_back(); }
	std::string text;
	for (size_t i = 0; i < lines.size() && i < kNotesLines; ++i) { text += (i == 0 ? "" : "\n") + lines[i]; }
	if (lines.size() > kNotesLines) { text += "\n…"; }
	return text;
}

std::vector<int> Updater::VersionNumbers(std::string_view version) {
	std::vector<int> numbers;
	for (size_t i = 0; i < version.size();) {
		if (version[i] < '0' || version[i] > '9') {
			++i;
			continue;
		}
		int number = 0;
		while (i < version.size() && version[i] >= '0' && version[i] <= '9') {
			number = (std::min)(number * 10 + (version[i] - '0'), 1000000);
			++i;
		}
		numbers.push_back(number);
	}
	return numbers;
}

bool Updater::IsNewer(std::string_view version, std::string_view current) {
	const std::vector<int> newer = VersionNumbers(version);
	const std::vector<int> now = VersionNumbers(current);
	if (newer.empty()) { return false; }
	for (size_t i = 0; i < (std::max)(newer.size(), now.size()); ++i) {
		const int a = i < newer.size() ? newer[i] : 0;
		const int b = i < now.size() ? now[i] : 0;
		if (a != b) { return a > b; }
	}
	return false;
}

std::optional<Updater::Release> Updater::ParseRelease(const std::string& json, std::string& error) {
	const nlohmann::json root = nlohmann::json::parse(json, nullptr, false);
	if (root.is_discarded() || !root.is_object()) {
		error = "JSON";
		return std::nullopt;
	}
	const auto text = [](const nlohmann::json& object, const char* key) {
		const auto it = object.find(key);
		return it != object.end() && it->is_string() ? it->get<std::string>() : std::string();
	};
	Release release;
	release.tag = text(root, "tag_name");
	if (release.tag.empty()) {
		// (リリースが無い・API の回数の上限などは message に理由がある)
		const std::string message = text(root, "message");
		error = message.empty() ? std::string("tag_name") : message;
		return std::nullopt;
	}
	release.name = text(root, "name");
	release.version = VersionNumbers(release.name).empty() ? release.tag : release.name;
	release.notes = text(root, "body");
	const auto assets = root.find("assets");
	if (assets == root.end() || !assets->is_array()) { return release; }
	for (const nlohmann::json& asset : *assets) {
		if (!asset.is_object()) { continue; }
		const std::string name = text(asset, "name");
		const std::string lower = Text::ToLower(name);
		if (lower.find(PackageKeyword) == std::string::npos || !lower.ends_with(PackageExtension)) { continue; }
		release.assetName = name;
		release.assetUrl = text(asset, "browser_download_url");
		const auto size = asset.find("size");
		if (size != asset.end() && size->is_number_integer()) { release.assetSize = size->get<std::int64_t>(); }
		const std::string digest = Text::ToLower(text(asset, "digest"));
		if (digest.starts_with("sha256:")) { release.assetSha256 = digest.substr(7); }
		break;
	}
	return release;
}

// ============================================================
// ゲームのスレッドから
// ============================================================

Updater::~Updater() {
	cancel_ = true;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if (running_ != nullptr) { running_->Terminate(); }
	}
	if (worker_.joinable()) { worker_.join(); }
}

void Updater::StartWorker(std::function<void()> work, Stage failed) {
	if (worker_.joinable()) { worker_.join(); } // (前のものは、もう終わるところ: 段階を変えてから終わる)
	worker_ = WorkerThread::Start(std::move(work), [this, failed](const std::string& reason) {
		sys::Log("update: stopped: " + reason);
		SetStage(failed); // (もう一度選べるように)
	});
}

void Updater::Begin(std::string_view currentVersion, bool check) {
	currentVersion_ = std::string(currentVersion);
	if (check) { SetStage(Stage::Checking); }
	StartWorker([this, check] {
		CleanUp();
		if (check) { RunCheck(false); }
	}, Stage::Idle);
}

bool Updater::Check() {
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if (stage_ == Stage::Checking || stage_ == Stage::Downloading || stage_ == Stage::Ready) { return false; }
		stage_ = Stage::Checking;
	}
	StartWorker([this] { RunCheck(true); }, Stage::Idle);
	return true;
}

bool Updater::Download() {
	Release release;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if (stage_ != Stage::Found || !found_) { return false; }
		stage_ = Stage::Downloading;
		release = *found_;
	}
	StartWorker([this, release] { RunDownload(release); }, Stage::Found);
	return true;
}

Updater::Stage Updater::CurrentStage() const {
	std::lock_guard<std::mutex> lock(mutex_);
	return stage_;
}

std::optional<Updater::Release> Updater::FoundRelease() const {
	std::lock_guard<std::mutex> lock(mutex_);
	return found_;
}

std::optional<Updater::Event> Updater::TakeEvent() {
	std::lock_guard<std::mutex> lock(mutex_);
	if (events_.empty()) { return std::nullopt; }
	Event event = std::move(events_.front());
	events_.erase(events_.begin());
	return event;
}

std::optional<Updater::Pending> Updater::TakeInstall() {
	std::lock_guard<std::mutex> lock(mutex_);
	if (stage_ != Stage::Ready || !found_) { return std::nullopt; }
	Pending pending;
	pending.version = found_->version;
	pending.root = packageRoot_;
	pending.restart = restartRequested_;
	return pending;
}

// ============================================================
// 裏のスレッド
// ============================================================

void Updater::PushEvent(Event event) {
	std::lock_guard<std::mutex> lock(mutex_);
	events_.push_back(std::move(event));
}

void Updater::SetStage(Stage stage) {
	std::lock_guard<std::mutex> lock(mutex_);
	stage_ = stage;
}

std::optional<unsigned long> Updater::RunProcess(const std::vector<std::string>& args, std::string& output) {
	output.clear();
	ChildProcess process;
	{
		std::lock_guard<std::mutex> lock(mutex_);
		if (cancel_ || !process.Start(args)) { return std::nullopt; }
		running_ = &process;
	}
	// (この関数を抜けるときは (例外でも)、process が消える前に running_ を外す)
	const auto forget = [this](ChildProcess*) {
		std::lock_guard<std::mutex> lock(mutex_);
		running_ = nullptr;
	};
	std::unique_ptr<ChildProcess, decltype(forget)> running(&process, forget);
	std::vector<std::string> lines;
	std::string line;
	while (process.ReadLine(line)) {
		lines.push_back(Text::Trim(line));
		if (lines.size() > kOutputLines) { lines.erase(lines.begin()); }
	}
	const unsigned long code = process.Wait();
	running.reset();
	for (const std::string& kept : lines) { output += (output.empty() ? "" : " / ") + kept; }
	if (output.empty()) { output = "exit code " + std::to_string(code); }
	return code;
}

void Updater::CleanUp() {
	std::error_code error;
	// 前に終えたときの入れ替えの結果 (Install が書いたもの): ok・版 / failed・版・理由・詳しいこと
	std::string text;
	if (ReadText(kResult, text)) {
		const std::vector<std::string> lines = Lines(text);
		const auto at = [&](size_t i) { return i < lines.size() ? lines[i] : std::string(); };
		Event event;
		event.release.version = at(1);
		if (at(0) == "ok") {
			event.kind = EventKind::Installed;
			PushEvent(std::move(event));
		}
		else if (at(0) == "failed") {
			event.kind = EventKind::InstallFailed;
			event.problem = at(2);
			event.detail = at(3);
			PushEvent(std::move(event));
		}
		fs::remove(kResult, error);
	}
	// ダウンロードしたもの・展開したもの (前の版 Update/Previous は、次の入れ替えまで残す)
	fs::remove(kLatestJson, error);
	fs::remove(kPackage, error);
	fs::remove_all(kExtracted, error);
}

void Updater::RunCheck(bool manual) {
	const auto fail = [&](const char* problem, std::string detail) {
		sys::Log("update: check failed: " + Untranslated(problem, detail));
		SetStage(Stage::Idle);
		if (!manual) { return; }
		Event event;
		event.kind = EventKind::CheckFailed;
		event.problem = problem;
		event.detail = std::move(detail);
		PushEvent(std::move(event));
	};
	std::error_code error;
	fs::create_directories(kFolder, error);
	fs::remove(kLatestJson, error);
	const std::string test = TestApi();
	ChildProcess::Arguments args = CurlArguments();
	args.insert(args.end(), { "--max-time", "30", "-H", "Accept: application/vnd.github+json", "-o", Encoding::FromPath(kLatestJson),
		test.empty() ? std::string(LatestReleaseApi) : test });
	std::string output;
	const std::optional<unsigned long> code = RunProcess(args, output);
	if (cancel_) { return; }
	if (!code) { return fail(kCannotStart, args.front()); }
	std::string json;
	if (*code != 0 || !ReadText(kLatestJson, json)) { return fail(kNetworkFailed, output); }
	fs::remove(kLatestJson, error);
	std::string problem;
	const std::optional<Release> release = ParseRelease(json, problem);
	if (!release) { return fail(kBadRelease, problem); }
	sys::Log("update: latest " + release->version + " (tag " + release->tag + ", now " + currentVersion_ + ")" +
		(release->assetName.empty() ? "" : ", " + release->assetName));
	if (!IsNewer(release->version, currentVersion_)) {
		SetStage(Stage::Idle);
		if (manual) {
			Event event;
			event.kind = EventKind::UpToDate;
			event.release = *release;
			PushEvent(std::move(event));
		}
		return;
	}
	if (release->assetUrl.empty()) { return fail(kNoPackage, release->version); }
	std::lock_guard<std::mutex> lock(mutex_);
	found_ = release;
	stage_ = Stage::Found;
	Event event;
	event.kind = EventKind::Found;
	event.release = *release;
	events_.push_back(std::move(event));
}

void Updater::RunDownload(Release release) {
	const auto fail = [&](const char* problem, std::string detail) {
		sys::Log("update: download failed: " + Untranslated(problem, detail));
		std::error_code ignored;
		fs::remove(kPackage, ignored);
		fs::remove_all(kExtracted, ignored); // (途中まで展開したもの)
		SetStage(Stage::Found); // (もう一度選べるように)
		Event event;
		event.kind = EventKind::DownloadFailed;
		event.release = release;
		event.problem = problem;
		event.detail = std::move(detail);
		PushEvent(std::move(event));
	};
	sys::Log("update: download " + release.assetUrl);
	std::error_code error;
	fs::create_directories(kFolder, error);
	fs::remove(kPackage, error);
	fs::remove_all(kExtracted, error);
	ChildProcess::Arguments args = CurlArguments();
	// (止まったままなら 60 秒で諦める。大きいので、全体の時間は区切らない)
	args.insert(args.end(), { "--connect-timeout", "30", "--speed-limit", "1024", "--speed-time", "60", "--retry", "2",
		"-o", Encoding::FromPath(kPackage), release.assetUrl });
	std::string output;
	const std::optional<unsigned long> code = RunProcess(args, output);
	if (cancel_) { return; }
	if (!code) { return fail(kCannotStart, args.front()); }
	if (*code != 0) { return fail(kNetworkFailed, output); }
	// 大きさと SHA-256 (GitHub が出していれば) を照らす
	const std::uintmax_t size = fs::file_size(kPackage, error);
	if (error || (release.assetSize > 0 && size != (std::uintmax_t)release.assetSize)) {
		return fail(kWrongSize, std::to_string(error ? 0 : size) + " / " + std::to_string(release.assetSize) + " bytes");
	}
	if (!release.assetSha256.empty() && Sha256::OfFile(kPackage) != release.assetSha256) { return fail(kWrongHash, ""); }
	// 展開する (ゲームがする。Linux の tar は zip を読めない)
	std::string problem;
	if (!ZipArchive::Extract(kPackage, kExtracted, problem, &cancel_)) {
		if (cancel_) { return; }
		return fail(kCannotExtract, problem);
	}
	fs::remove(kPackage, error);
	const fs::path root = PackageRoot(kExtracted);
	if (!fs::is_regular_file(root / Encoding::ToPath(std::string(ExecutableName)), error)) { return fail(kNoExecutable, std::string(ExecutableName)); }
	sys::Log("update: ready " + release.version + " (" + Encoding::FromPath(root) + ")");
	std::lock_guard<std::mutex> lock(mutex_);
	packageRoot_ = root;
	stage_ = Stage::Ready;
	Event event;
	event.kind = EventKind::Ready;
	event.release = std::move(release);
	events_.push_back(std::move(event));
}

// ============================================================
// 入れ替え (終えるとき)
// ============================================================

void Updater::Install(const Pending& pending) {
	sys::Log("update: install " + pending.version);
	std::error_code error;
	const auto writeResult = [&](const std::string& result) {
		std::error_code ignored;
		fs::create_directories(kFolder, ignored);
		std::ofstream file(kResult, std::ios::binary);
		file << result;
	};
	const auto relaunch = [&] {
		if (!pending.restart) { return; }
		std::error_code ignored;
		const fs::path exe = fs::absolute(Encoding::ToPath(std::string(ExecutableName)), ignored);
		if (!ChildProcess::StartDetached({ Encoding::FromPath(exe) })) { sys::Log("update: cannot restart " + Encoding::FromPath(exe)); }
	};
	const auto failed = [&](const char* problem, const std::string& detail) {
		sys::Log("update: install failed: " + Untranslated(problem, detail));
		writeResult("failed\n" + pending.version + "\n" + problem + "\n" + detail + "\n");
		relaunch();
	};

	// パッケージの中のファイル (相対パス)
	std::vector<fs::path> files;
	for (fs::recursive_directory_iterator it(pending.root, error), end; !error && it != end; it.increment(error)) {
		if (!it->is_regular_file(error)) { continue; }
		const fs::path relative = it->path().lexically_relative(pending.root);
		if (FileIo::IsSafeRelative(relative) && !IsKept(relative)) { files.push_back(relative); }
	}
	if (error) { return failed(kCannotExtract, error.message()); }
	std::sort(files.begin(), files.end());
	// 前の版のパッケージにだけあったファイル (今のゲームのフォルダの一覧 − 新しい一覧)
	std::set<std::string> newKeys;
	for (const fs::path& file : files) { newKeys.insert(ListKey(file)); }
	std::vector<fs::path> stale;
	const fs::path fileList = Encoding::ToPath(std::string(FileListName));
	for (const fs::path& file : ReadFileList(fileList)) {
		if (!newKeys.contains(ListKey(file)) && !IsKept(file)) { stale.push_back(file); }
	}
	// (新しいパッケージに一覧が無ければ (手で作った zip)、前の一覧も片付ける。新しい版の中身とは合わないので)
	if (!newKeys.contains(ListKey(fileList))) { stale.push_back(fileList); }

	fs::remove_all(kPrevious, error);
	if (error) { return failed(kCannotClearPrevious, error.message()); }

	// 移したもの (戻すときは逆の順に to → from)
	class Move {
	public:
		fs::path from, to;
	};
	std::vector<Move> moved;
	const auto move = [&](const fs::path& from, const fs::path& to) {
		std::error_code moveError;
		if (to.has_parent_path()) { fs::create_directories(to.parent_path(), moveError); }
		fs::rename(from, to, moveError);
		if (moveError) {
			error = moveError;
			return false;
		}
		moved.push_back({ from, to });
		return true;
	};
	std::optional<fs::path> failedFile;
	for (const fs::path& file : files) {
		std::error_code statusError;
		const fs::file_status status = fs::symlink_status(file, statusError);
		if (fs::exists(status)) {
			if (fs::is_directory(status) || !move(file, kPrevious / file)) {
				failedFile = file;
				break;
			}
		}
		if (!move(pending.root / file, file)) {
			failedFile = file;
			break;
		}
#ifndef _WIN32
		KeepExecutable(file, status);
#endif
	}
	if (failedFile) {
		const std::string detail = GenericText(*failedFile) + (error ? ": " + error.message() : std::string());
		for (auto it = moved.rbegin(); it != moved.rend(); ++it) {
			std::error_code undoError;
			fs::rename(it->to, it->from, undoError);
			if (undoError) { sys::Log("update: cannot undo " + Encoding::FromPath(it->to) + ": " + undoError.message()); }
		}
		return failed(kCannotReplace, detail);
	}
	// 前の版にだけあったものは、移せなくても入れ替えは続ける (ログにだけ書く)
	for (const fs::path& file : stale) {
		std::error_code statusError;
		if (!fs::is_regular_file(file, statusError)) { continue; }
		if (!move(file, kPrevious / file)) { sys::Log("update: cannot move old file " + Encoding::FromPath(file) + ": " + error.message()); }
	}
	fs::remove_all(kExtracted, error);
	sys::Log("update: installed " + pending.version + " (" + std::to_string(files.size()) + " files, " + std::to_string(stale.size()) + " old files)");
	writeResult("ok\n" + pending.version + "\n");
	relaunch();
}

} // namespace tmg
