#include "Record/VideoEncoders.h"
#include "Config/GameConfig.h"
#include "Record/Ffmpeg.h"
#include "Record/VulkanVideoEncoder.h"
#include "Util/ChildProcess.h"
#include "Util/Text.h"
#include "Util/WorkerThread.h"

namespace tmg {

namespace {

// 1 つの確かめにかける時間の上限 (ドライバが返事をしないときに止める)
constexpr auto kProbeTimeout = std::chrono::seconds(15);

// 小さな画を 3 フレームだけエンコードして捨てるコマンド
ChildProcess::Arguments ProbeArguments(const std::string& executable, const VideoEncoders::Candidate& candidate) {
	ChildProcess::Arguments args = { executable, "-hide_banner", "-loglevel", "error", "-nostdin",
		"-f", "lavfi", "-i", "color=c=black:s=320x240:r=60", "-frames:v", "3", "-c:v", std::string(candidate.name) };
	for (auto& arg : ChildProcess::SplitArguments(std::string(candidate.recommendedArgs))) { args.push_back(std::move(arg)); }
	args.insert(args.end(), { "-f", "null", "-" });
	return args;
}

} // namespace

const VideoEncoders::Candidate* VideoEncoders::Find(std::string_view name) {
	for (const Candidate& candidate : Candidates) {
		if (Text::EqualsIgnoreCase(candidate.name, name)) { return &candidate; }
	}
	return nullptr;
}

bool VideoEncoders::IsAuto(std::string_view value) {
	const std::string trimmed = Text::Trim(std::string(value));
	return trimmed.empty() || Text::EqualsIgnoreCase(trimmed, AutoName);
}

VideoEncoders::~VideoEncoders() {
	Join();
}

void VideoEncoders::Join() {
	if (worker_.joinable()) { worker_.join(); }
}

void VideoEncoders::Probe(const std::string& ffmpegPath) {
	if (started_ && probedPath_ == ffmpegPath) { return; }
	Join();
	{
		std::lock_guard<std::mutex> lock(mutex_);
		result_ = Result();
	}
	started_ = true;
	probedPath_ = ffmpegPath;
	const std::string executable = Ffmpeg::Executable(ffmpegPath);
	worker_ = WorkerThread::Start([this, executable] {
		// 候補をすべて同時に ffmpeg で確かめる (返事の無いものは止めて、使えないことにする)。
		// Vulkan Video は ffmpeg では調べず、Vulkan のデバイスを作って調べる (ffmpeg を待つ間に)
		const size_t count = Candidates.size();
		std::vector<ChildProcess::Arguments> commands(count);
		for (size_t i = 0; i < count; ++i) {
			if (Candidates[i].name != VulkanVideoEncoder::Name) { commands[i] = ProbeArguments(executable, Candidates[i]); }
		}
		bool vulkanOk = false;
		std::jthread vulkan([&vulkanOk] { vulkanOk = VulkanVideoEncoder::Available(); }); // (例外で抜けるときも、終わるのを待つ)
		const std::vector<std::optional<unsigned long>> codes = ChildProcess::RunAll(commands, kProbeTimeout);
		vulkan.join();

		Result result;
		result.done = true;
		for (size_t i = 0; i < count; ++i) {
			if (codes[i].has_value()) { result.ffmpegFound = true; }
			const bool usable = Candidates[i].name == VulkanVideoEncoder::Name ? vulkanOk : codes[i] == 0ul;
			if (usable) { result.usable.emplace_back(Candidates[i].name); }
		}
		std::lock_guard<std::mutex> lock(mutex_);
		result_ = std::move(result);
		doneSignal_.notify_all();
	}, [this](const std::string&) { // (調べられなかった: どれも使えないことにする)
		std::lock_guard<std::mutex> lock(mutex_);
		result_ = Result();
		result_.done = true;
		doneSignal_.notify_all();
	});
}

VideoEncoders::Result VideoEncoders::Snapshot() const {
	std::lock_guard<std::mutex> lock(mutex_);
	return result_;
}

std::string_view VideoEncoders::AutoPick(const Result& result) {
	const Candidate* best = nullptr;
	for (const std::string& name : result.usable) {
		const Candidate* candidate = Find(name);
		if (candidate != nullptr && candidate->autoRank > 0 && (best == nullptr || candidate->autoRank < best->autoRank)) { best = candidate; }
	}
	return best != nullptr ? best->name : std::string_view("libx264");
}

std::string VideoEncoders::PeekEncoder(const GameConfig& config, const Result& probed) {
	if (IsAuto(config.RecordEncoder)) { return probed.done ? std::string(AutoPick(probed)) : std::string(); }
	return config.RecordEncoder;
}

std::string_view VideoEncoders::RecommendedArgs(std::string_view encoder) {
	const Candidate* candidate = Find(encoder);
	return candidate != nullptr ? candidate->recommendedArgs : FallbackArgs;
}

VideoEncoders::Choice VideoEncoders::Resolve(const GameConfig& config) {
	Choice choice;
	if (IsAuto(config.RecordEncoder)) {
		Probe(config.FfmpegPath);
		Result result;
		{
			std::unique_lock<std::mutex> lock(mutex_);
			doneSignal_.wait(lock, [this] { return result_.done; });
			result = result_;
		}
		choice.encoder = std::string(AutoPick(result));
	}
	else {
		choice.encoder = Text::Trim(config.RecordEncoder);
	}
	if (IsAuto(config.RecordEncoderArgs)) {
		choice.args = std::string(RecommendedArgs(choice.encoder));
	}
	else {
		choice.args = config.RecordEncoderArgs;
	}
	return choice;
}

} // namespace tmg
