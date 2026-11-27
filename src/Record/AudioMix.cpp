#include "Record/AudioMix.h"
#include "Util/Localization.h"

namespace tmg {

bool AudioMix::Load(const std::string& path, Clip& out) {
	out = Clip();
	if (path.empty()) { return false; }
	audio::Pcm pcm;
	if (!audio::Decode(path, pcm) || pcm.frames <= 0 || pcm.rate <= 0 || pcm.channels <= 0) { return false; }
	out.rate = pcm.rate;
	out.samples.resize((size_t)pcm.frames * 2);
	// ステレオにする (モノラルは両方に、3 チャンネル以上は前の 2 つ)
	const size_t channels = (size_t)pcm.channels;
	for (size_t i = 0; i < (size_t)pcm.frames; ++i) {
		const float left = pcm.samples[i * channels];
		out.samples[i * 2] = left;
		out.samples[i * 2 + 1] = channels >= 2 ? pcm.samples[i * channels + 1] : left;
	}
	return true;
}

float AudioMix::Limit(float value) {
	constexpr float kKnee = 0.8f;
	const float magnitude = std::abs(value);
	if (!(magnitude > kKnee)) { return std::isfinite(value) ? value : 0.f; }
	// kKnee を超えた分を tanh で 1 未満に収める (kKnee の前後でなめらかにつながる)
	const float limited = kKnee + (1 - kKnee) * std::tanh((magnitude - kKnee) / (1 - kKnee));
	return value < 0 ? -limited : limited;
}

float AudioMix::GainOf(int volume255) {
	if (volume255 <= 0) { return 0; }
	return (float)std::sqrt((std::min)(volume255, 255) / 255.);
}

// ------------------------------------------------------------
// WAV に少しずつ混ぜて書く
// ------------------------------------------------------------

bool AudioMix::WavWriter::Open(const std::filesystem::path& path, int rate, std::string& error) {
	rate_ = rate > 0 ? rate : 48000;
	written_ = 0;
	voices_.clear();
	waiting_.clear();
	active_.clear();
	out_.open(path, std::ios::binary | std::ios::trunc);
	if (!out_) {
		error = TrKey("音声の一時ファイルを作れませんでした");
		return false;
	}
	// ヘッダ (PCM 16bit ステレオ)。長さ (RIFF と data の大きさ) は Finish で書く
	auto u32 = [&](uint32_t v) { out_.write(reinterpret_cast<const char*>(&v), 4); };
	auto u16 = [&](uint16_t v) { out_.write(reinterpret_cast<const char*>(&v), 2); };
	out_.write("RIFF", 4); u32(36); out_.write("WAVE", 4);
	out_.write("fmt ", 4); u32(16); u16(1); u16(2); u32((uint32_t)rate_); u32((uint32_t)rate_ * 4); u16(4); u16(16);
	out_.write("data", 4); u32(0);
	if (!out_) {
		error = TrKey("音声の一時ファイルに書き込めませんでした");
		return false;
	}
	return true;
}

size_t AudioMix::WavWriter::AddVoice(const Voice& voice) {
	voices_.push_back(voice);
	waiting_.push_back(voices_.size() - 1);
	return voices_.size() - 1;
}

void AudioMix::WavWriter::SetVoiceEnd(size_t index, double endSec) {
	if (index < voices_.size()) { voices_[index].endSec = endSec; }
}

bool AudioMix::WavWriter::MixUntil(unsigned long long frames, const std::atomic<bool>& cancel, std::string& error) {
	if (frames <= written_) { return true; }
	if (frames * 4 > 0xFFFFFFFFull - 36) {
		error = TrKey("音声が長すぎます (WAV にできる大きさを超えました)");
		return false;
	}
	const int rate = rate_;
	const size_t block = (size_t)rate; // 1 秒ずつ混ぜる
	mix_.resize(block * 2);
	pcm_.resize(block * 2);
	while (written_ < frames) {
		if (cancel) { return false; }
		const unsigned long long first = written_;
		const size_t count = (size_t)(std::min)((unsigned long long)block, frames - first);
		const double blockStart = (double)first / rate;
		const double blockEnd = (double)(first + count) / rate;
		std::fill(mix_.begin(), mix_.begin() + count * 2, 0.f);
		// この区間で鳴り始める音を加える (足した順に、鳴らし始める時刻の順で)
		std::vector<size_t> starting;
		std::erase_if(waiting_, [&](size_t index) {
			if (!(voices_[index].startSec < blockEnd)) { return false; }
			starting.push_back(index);
			return true;
		});
		std::stable_sort(starting.begin(), starting.end(), [&](size_t a, size_t b) { return voices_[a].startSec < voices_[b].startSec; });
		active_.insert(active_.end(), starting.begin(), starting.end());

		for (size_t index : active_) {
			const Voice& voice = voices_[index];
			const Clip& clip = *voice.clip;
			if (clip.rate <= 0 || clip.Frames() == 0 || !(voice.speed > 0)) { continue; }
			const double end = (std::min)(voice.endSec, voice.startSec + clip.Seconds() / voice.speed);
			const double from = (std::max)(0.0, std::ceil((voice.startSec - blockStart) * rate));
			const double to = (std::min)((double)count, std::ceil((end - blockStart) * rate));
			const size_t clipFrames = clip.Frames();
			for (size_t k = (size_t)from; k < (size_t)(std::max)(from, to); ++k) {
				// 元の音のどこを鳴らすか (サンプル単位。周波数の倍率だけ速く進む)
				const double position = ((first + k) / (double)rate - voice.startSec) * clip.rate * voice.speed;
				if (position < 0) { continue; }
				const size_t i = (size_t)position;
				if (i >= clipFrames) { break; }
				const float t = (float)(position - (double)i);
				const size_t j = i + 1 < clipFrames ? i + 1 : i;
				mix_[k * 2] += voice.gain * (clip.samples[i * 2] + (clip.samples[j * 2] - clip.samples[i * 2]) * t);
				mix_[k * 2 + 1] += voice.gain * (clip.samples[i * 2 + 1] + (clip.samples[j * 2 + 1] - clip.samples[i * 2 + 1]) * t);
			}
		}
		// 鳴り終わったものを外す
		std::erase_if(active_, [&](size_t index) {
			const Voice& voice = voices_[index];
			const double length = voice.clip->rate > 0 && voice.speed > 0 ? voice.clip->Seconds() / voice.speed : 0;
			return (std::min)(voice.endSec, voice.startSec + length) <= blockEnd;
		});

		for (size_t k = 0; k < count * 2; ++k) {
			pcm_[k] = (int16_t)std::lround(Limit(mix_[k]) * 32767.f);
		}
		out_.write(reinterpret_cast<const char*>(pcm_.data()), (std::streamsize)(count * 4));
		if (!out_) {
			error = TrKey("音声の一時ファイルに書き込めませんでした");
			return false;
		}
		written_ += count;
	}
	return true;
}

bool AudioMix::WavWriter::Finish(unsigned long long totalFrames, const std::atomic<bool>& cancel, std::string& error) {
	if (!MixUntil(totalFrames, cancel, error)) { return false; }
	// 長さを書く (動画の長さより先まで混ぜていたら、そこまでを WAV にする)
	const unsigned long long dataBytes = written_ * 4;
	const uint32_t riffSize = (uint32_t)(36 + dataBytes);
	const uint32_t dataSize = (uint32_t)dataBytes;
	out_.seekp(4);
	out_.write(reinterpret_cast<const char*>(&riffSize), 4);
	out_.seekp(40);
	out_.write(reinterpret_cast<const char*>(&dataSize), 4);
	out_.close();
	if (!out_) {
		error = TrKey("音声の一時ファイルに書き込めませんでした");
		return false;
	}
	return true;
}

bool AudioMix::WriteWav(const std::filesystem::path& path, double durationSec, int rate, const std::vector<Voice>& voices, std::string& error) {
	WavWriter writer;
	if (!writer.Open(path, rate, error)) { return false; }
	for (const Voice& voice : voices) { writer.AddVoice(voice); }
	const std::atomic<bool> never = false;
	return writer.Finish(WavWriter::FramesOf(durationSec, rate), never, error);
}

} // namespace tmg
