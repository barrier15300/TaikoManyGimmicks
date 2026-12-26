#include "Record/AudioEncoders.h"
#include "Record/Ffmpeg.h"
#include "Record/RecordContainers.h"
#include "Util/ChildProcess.h"
#include "Util/Encoding.h"
#include "Util/Text.h"
#include "Util/WorkerThread.h"

namespace tmg {

namespace {

// 確かめにかける時間の上限 (返事をしないときに止める)
constexpr auto kProbeTimeout = std::chrono::seconds(10);

// 無音を 0.1 秒だけ candidate でエンコードして output へ書くコマンド (output が "-" なら捨てる)
ChildProcess::Arguments ProbeArguments(const std::string& executable, const AudioEncoders::Candidate& candidate, const std::string& output) {
	ChildProcess::Arguments args = { executable, "-hide_banner", "-loglevel", "error", "-nostdin",
		"-f", "lavfi", "-i", "anullsrc=r=48000:cl=stereo", "-t", "0.1", "-c:a", std::string(candidate.name) };
	for (auto& arg : ChildProcess::SplitArguments(std::string(candidate.recommendedArgs))) { args.push_back(std::move(arg)); }
	if (output == "-") { args.insert(args.end(), { "-f", "null", "-" }); }
	else { args.insert(args.end(), { "-y", output }); }
	return args;
}

} // namespace

const AudioEncoders::Candidate* AudioEncoders::Find(std::string_view name) {
	for (const Candidate& candidate : Candidates) {
		if (Text::EqualsIgnoreCase(candidate.name, name)) { return &candidate; }
	}
	return nullptr;
}

std::string AudioEncoders::NameOf(std::string_view value) {
	const std::string trimmed = Text::Trim(std::string(value));
	return trimmed.empty() ? std::string(DefaultName) : trimmed;
}

std::string_view AudioEncoders::RecommendedArgs(std::string_view encoder) {
	const Candidate* candidate = Find(encoder);
	return candidate != nullptr ? candidate->recommendedArgs : std::string_view();
}

std::vector<std::string> AudioEncoders::UsableNames(const Result& result) {
	std::vector<std::string> names;
	for (size_t i = 0; i < result.states.size() && i < Candidates.size(); ++i) {
		if (result.states[i] == State::Usable) { names.emplace_back(Candidates[i].name); }
	}
	return names;
}

AudioEncoders::~AudioEncoders() {
	Join();
}

void AudioEncoders::Join() {
	if (worker_.joinable()) { worker_.join(); }
}

void AudioEncoders::Probe(const std::string& ffmpegPath, const std::string& extensionSetting) {
	const std::string extension = RecordContainers::ExtensionOf(extensionSetting);
	if (started_ && probedPath_ == ffmpegPath && probedExtension_ == extension) { return; }
	Join();
	{
		std::lock_guard<std::mutex> lock(mutex_);
		result_ = Result();
	}
	started_ = true;
	probedPath_ = ffmpegPath;
	probedExtension_ = extension;
	const std::string executable = Ffmpeg::Executable(ffmpegPath);
	worker_ = WorkerThread::Start([this, executable, extension] {
		// 書いてみるファイルは一時フォルダに (ほかのゲームと重ならないように、時刻を名前に入れる。終わったら消す)
		std::error_code error;
		const std::filesystem::path folder = std::filesystem::temp_directory_path(error) /
			Encoding::ToPath("TaikoManyGimmicks_audio_probe_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
		std::filesystem::create_directories(folder, error);
		const size_t count = Candidates.size();
		std::vector<ChildProcess::Arguments> commands;
		for (size_t i = 0; i < count; ++i) { commands.push_back(ProbeArguments(executable, Candidates[i], "-")); }
		for (size_t i = 0; i < count; ++i) {
			const std::filesystem::path file = folder / Encoding::ToPath(std::to_string(i) + "." + extension);
			commands.push_back(ProbeArguments(executable, Candidates[i], Encoding::FromPath(file)));
		}
		const std::vector<std::optional<unsigned long>> codes = ChildProcess::RunAll(commands, kProbeTimeout);
		std::filesystem::remove_all(folder, error);

		Result result;
		result.done = true;
		result.extension = extension;
		for (size_t i = 0; i < count; ++i) {
			if (codes[i].has_value()) { result.ffmpegFound = true; }
			const bool encodes = codes[i] == 0ul;
			const bool fits = codes[count + i] == 0ul;
			result.states.push_back(encodes && fits ? State::Usable : encodes ? State::NoContainer : State::Missing);
		}
		std::lock_guard<std::mutex> lock(mutex_);
		result_ = std::move(result);
	}, [this, extension](const std::string&) { // (調べられなかった: どれも使えないことにする)
		std::lock_guard<std::mutex> lock(mutex_);
		result_ = Result();
		result_.done = true;
		result_.extension = extension;
		result_.states.assign(Candidates.size(), State::Missing);
	});
}

AudioEncoders::Result AudioEncoders::Snapshot() const {
	std::lock_guard<std::mutex> lock(mutex_);
	return result_;
}

} // namespace tmg
