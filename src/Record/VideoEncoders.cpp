#include "Record/VideoEncoders.h"
#include "Config/GameConfig.h"
#include "Record/Ffmpeg.h"
#include "Record/VulkanVideoEncoder.h"
#include "Util/ChildProcess.h"
#include "Util/Text.h"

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
	worker_ = std::thread([this, executable] {
		// 候補をすべて同時に起動し、それぞれの出力を読み切って終わりを待つ
		const size_t count = Candidates.size();
		std::vector<std::unique_ptr<ChildProcess>> processes;
		std::vector<char> started(count, 0);
		std::vector<unsigned long> codes(count, (unsigned long)-1);
		std::vector<char> vulkanOk(count, 0);
		for (size_t i = 0; i < count; ++i) {
			processes.push_back(std::make_unique<ChildProcess>());
			if (Candidates[i].name == VulkanVideoEncoder::Name) { continue; } // ffmpeg では調べない (下で Vulkan で調べる)
			started[i] = processes[i]->Start(ProbeArguments(executable, Candidates[i])) ? 1 : 0;
		}
		// Vulkan Video: Vulkan のデバイスを作って調べる (ffmpeg を待つ間に)
		for (size_t i = 0; i < count; ++i) {
			if (Candidates[i].name == VulkanVideoEncoder::Name) { vulkanOk[i] = VulkanVideoEncoder::Available() ? 1 : 0; }
		}
		std::mutex finishedMutex;
		std::condition_variable finishedSignal;
		size_t finished = 0;
		std::vector<std::thread> readers;
		for (size_t i = 0; i < count; ++i) {
			if (!started[i]) {
				++finished;
				continue;
			}
			readers.emplace_back([&, i] {
				std::string line;
				while (processes[i]->ReadLine(line)) {}
				codes[i] = processes[i]->Wait();
				std::lock_guard<std::mutex> lock(finishedMutex);
				++finished;
				finishedSignal.notify_all();
			});
		}
		{
			std::unique_lock<std::mutex> lock(finishedMutex);
			if (!finishedSignal.wait_for(lock, kProbeTimeout, [&] { return finished == count; })) {
				for (auto& process : processes) { process->Terminate(); } // 返事の無いものを止める (使えないことにする)
			}
		}
		for (std::thread& reader : readers) { reader.join(); }

		Result result;
		result.done = true;
		for (size_t i = 0; i < count; ++i) {
			if (started[i]) { result.ffmpegFound = true; }
			if ((started[i] && codes[i] == 0) || vulkanOk[i]) { result.usable.emplace_back(Candidates[i].name); }
		}
		std::lock_guard<std::mutex> lock(mutex_);
		result_ = std::move(result);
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
		choice.automatic = true;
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
