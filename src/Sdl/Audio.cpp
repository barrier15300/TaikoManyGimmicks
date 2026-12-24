// SDL3 のラッパー: 音 (SDL3 のオーディオストリームに自前で混ぜる)
//
// 出力は 48kHz・float・ステレオ。オーディオのスレッドが SDL のコールバックから Mix を呼び、鳴っている声を混ぜる。
//   - 読み込んだ音 (Load / LoadAsync): 全部ステレオの float にしてから鳴らす
//   - ストリーミング (LoadStream): 変換用のスレッドが少し先まで変換してリングバッファに入れ、Mix がそこから読む
// 読み込み (LoadAsync・ストリーミングの変換) は Sound を破棄すると取りやめる (スレッドは待たない)。
#include "Sdl/Audio.h"
#include "Sdl/Internal.h"

#define STB_VORBIS_HEADER_ONLY
#include "stb_vorbis.c"
#include "dr_flac.h"
#include "dr_mp3.h"
#include "dr_wav.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <condition_variable>
#include <functional>
#include <cstring>
#include <mutex>
#include <thread>

namespace tmg::sdl {
namespace {

constexpr int kOutputRate = 48000;
constexpr int kChunkFrames = 4096;

using Bytes = std::shared_ptr<const std::vector<unsigned char>>;

// ---------------------------------------------------------------------------
// 変換 (メモリ上のファイルから少しずつ読む)
// ---------------------------------------------------------------------------
class Decoder {
public:
	virtual ~Decoder() = default;
	int Channels() const { return channels_; }
	int Rate() const { return rate_; }
	// 全体の長さ (フレーム)。分からなければ -1 (MP3 は数えるのに時間がかかるので CountFrames で数える)
	virtual long long TotalFrames() { return -1; }
	virtual long long CountFrames() { return TotalFrames(); }
	// frames フレームまで読む (チャンネルの交互)。読んだフレーム数を返す (0 なら終わり)
	virtual size_t Read(float* out, size_t frames) = 0;
	virtual bool Seek(long long frame) = 0;

protected:
	int channels_ = 0;
	int rate_ = 0;
	Bytes bytes_;
};

class WavDecoder : public Decoder {
public:
	bool Open(Bytes bytes) {
		bytes_ = std::move(bytes);
		if (!drwav_init_memory(&wav_, bytes_->data(), bytes_->size(), nullptr)) { return false; }
		opened_ = true;
		channels_ = (int)wav_.channels;
		rate_ = (int)wav_.sampleRate;
		return true;
	}
	~WavDecoder() override { if (opened_) { drwav_uninit(&wav_); } }
	long long TotalFrames() override { return (long long)wav_.totalPCMFrameCount; }
	size_t Read(float* out, size_t frames) override { return (size_t)drwav_read_pcm_frames_f32(&wav_, frames, out); }
	bool Seek(long long frame) override { return drwav_seek_to_pcm_frame(&wav_, (drwav_uint64)frame); }

private:
	drwav wav_{};
	bool opened_ = false;
};

class FlacDecoder : public Decoder {
public:
	bool Open(Bytes bytes) {
		bytes_ = std::move(bytes);
		flac_ = drflac_open_memory(bytes_->data(), bytes_->size(), nullptr);
		if (flac_ == nullptr) { return false; }
		channels_ = (int)flac_->channels;
		rate_ = (int)flac_->sampleRate;
		return true;
	}
	~FlacDecoder() override { if (flac_ != nullptr) { drflac_close(flac_); } }
	long long TotalFrames() override { return flac_->totalPCMFrameCount > 0 ? (long long)flac_->totalPCMFrameCount : -1; }
	size_t Read(float* out, size_t frames) override { return (size_t)drflac_read_pcm_frames_f32(flac_, frames, out); }
	bool Seek(long long frame) override { return drflac_seek_to_pcm_frame(flac_, (drflac_uint64)frame); }

private:
	drflac* flac_ = nullptr;
};

class Mp3Decoder : public Decoder {
public:
	bool Open(Bytes bytes) {
		bytes_ = std::move(bytes);
		if (!drmp3_init_memory(&mp3_, bytes_->data(), bytes_->size(), nullptr)) { return false; }
		opened_ = true;
		channels_ = (int)mp3_.channels;
		rate_ = (int)mp3_.sampleRate;
		return true;
	}
	~Mp3Decoder() override { if (opened_) { drmp3_uninit(&mp3_); } }
	long long CountFrames() override {
		// (数えると読む位置が先頭に戻る)
		const drmp3_uint64 count = drmp3_get_pcm_frame_count(&mp3_);
		return count > 0 ? (long long)count : -1;
	}
	size_t Read(float* out, size_t frames) override { return (size_t)drmp3_read_pcm_frames_f32(&mp3_, frames, out); }
	bool Seek(long long frame) override { return drmp3_seek_to_pcm_frame(&mp3_, (drmp3_uint64)frame); }

private:
	drmp3 mp3_{};
	bool opened_ = false;
};

class VorbisDecoder : public Decoder {
public:
	bool Open(Bytes bytes) {
		bytes_ = std::move(bytes);
		int error = 0;
		vorbis_ = stb_vorbis_open_memory(bytes_->data(), (int)bytes_->size(), &error, nullptr);
		if (vorbis_ == nullptr) { return false; }
		const stb_vorbis_info info = stb_vorbis_get_info(vorbis_);
		channels_ = info.channels;
		rate_ = (int)info.sample_rate;
		return channels_ > 0;
	}
	~VorbisDecoder() override { if (vorbis_ != nullptr) { stb_vorbis_close(vorbis_); } }
	long long TotalFrames() override {
		const unsigned int total = stb_vorbis_stream_length_in_samples(vorbis_);
		return total > 0 ? (long long)total : -1;
	}
	size_t Read(float* out, size_t frames) override {
		const int got = stb_vorbis_get_samples_float_interleaved(vorbis_, channels_, out, (int)(frames * (size_t)channels_));
		return got > 0 ? (size_t)got : 0;
	}
	bool Seek(long long frame) override { return stb_vorbis_seek(vorbis_, (unsigned int)frame) != 0; }

private:
	stb_vorbis* vorbis_ = nullptr;
};

bool StartsWith(const std::vector<unsigned char>& bytes, std::string_view magic) {
	return bytes.size() >= magic.size() && std::equal(magic.begin(), magic.end(), bytes.begin(), [](char a, unsigned char b) { return (unsigned char)a == b; });
}

template<class T>
std::unique_ptr<Decoder> TryOpen(const Bytes& bytes) {
	auto decoder = std::make_unique<T>();
	if (!decoder->Open(bytes) || decoder->Channels() <= 0 || decoder->Rate() <= 0) { return nullptr; }
	return decoder;
}

// 中身から形式を決めて開く。合わなければほかの形式も試す (中身と拡張子が合っていないとき)
std::unique_ptr<Decoder> OpenDecoder(const Bytes& bytes) {
	std::unique_ptr<Decoder> decoder;
	if (StartsWith(*bytes, "RIFF") || StartsWith(*bytes, "RF64") || StartsWith(*bytes, "riff")) { decoder = TryOpen<WavDecoder>(bytes); }
	else if (StartsWith(*bytes, "OggS")) { decoder = TryOpen<VorbisDecoder>(bytes); }
	else if (StartsWith(*bytes, "fLaC")) { decoder = TryOpen<FlacDecoder>(bytes); }
	else { decoder = TryOpen<Mp3Decoder>(bytes); }
	if (!decoder) { decoder = TryOpen<WavDecoder>(bytes); }
	if (!decoder) { decoder = TryOpen<VorbisDecoder>(bytes); }
	if (!decoder) { decoder = TryOpen<FlacDecoder>(bytes); }
	if (!decoder) { decoder = TryOpen<Mp3Decoder>(bytes); }
	return decoder;
}

Bytes ReadFile(const std::string& fileName) {
	auto bytes = std::make_shared<std::vector<unsigned char>>();
	if (!ReadWholeFile(ResolvePath(fileName), *bytes) || bytes->empty()) { return nullptr; }
	return bytes;
}

// ステレオにする (モノラルは両方に、3 チャンネル以上は前の 2 つ)
void AppendStereo(const float* source, size_t frames, int channels, std::vector<float>& out) {
	for (size_t i = 0; i < frames; ++i) {
		const float* s = source + i * (size_t)channels;
		out.push_back(s[0]);
		out.push_back(channels >= 2 ? s[1] : s[0]);
	}
}

// ---------------------------------------------------------------------------
// 音
// ---------------------------------------------------------------------------
struct StereoData {
	std::vector<float> samples; // L, R の交互
	int rate = 0;
	long long frames = 0;
};

// ストリーミング: 変換用のスレッドが埋めるリングバッファ
struct Stream {
	std::mutex mutex;
	std::condition_variable wake;
	std::unique_ptr<Decoder> decoder; // 変換用のスレッドだけが使う
	int rate = 0;
	std::vector<float> ring;          // ステレオ
	long long capacity = 0;           // フレーム
	long long ringStart = 0;          // リングの先頭の「通しのフレーム番号」(繰り返すと元のデータの長さを超えて増える)
	long long ringCount = 0;
	long long decodeNext = 0;         // 次に変換する通しのフレーム番号
	long long endFrame = -1;          // 繰り返さないときの終わり (通しのフレーム番号。分からなければ -1)
	long long total = -1;             // 元のデータの長さ
	bool loop = false;
	long long loopStart = 0;          // 繰り返すときに戻る位置 (元のデータのフレーム)
	long long seekTarget = 0;
	int generation = 0;               // 位置を変えるたびに増える (変換中の分を捨てる)
	bool quit = false;
};

struct Voice {
	bool playing = false;
	bool loop = false;
	double position = 0; // 元のデータでのフレーム位置 (ストリーミングでは通しのフレーム番号)
	float gain = 1;      // この声だけの音量の倍率 (Sound::PlayVoice。SoundObject::gain に掛ける)
	double speed = 1;    // この声だけの速さの倍率 (Sound::PlayVoice。周波数に掛ける)
	std::uint64_t order = 0; // 何回目に鳴らし始めたか (SoundObject::plays)
};

} // namespace

struct SoundObject {
	// 読み込み
	std::atomic<int> loadState{ 0 }; // 0: 読み込み済み / 1: 読み込み中 / -1: 失敗
	std::atomic<bool> cancel{ false };
	// 以下はミキサーのロックで守る
	std::shared_ptr<const StereoData> data;
	std::shared_ptr<Stream> stream;
	std::vector<Voice> voices;
	int current = 0;         // 最後に鳴らした声
	std::uint64_t plays = 0; // 鳴らし始めた数
	float gain = 1;
	int frequency = -1; // -1: 元の周波数

	// 初めから鳴らす声を選んで、今の声にする: 空いている声 (今の声から順に見る)。全部鳴っていれば、いちばん前に鳴らし始めた声 (その音は止まる)
	Voice& TakeVoice() {
		const int count = (int)voices.size();
		int chosen = current;
		for (int i = 0; i < count; ++i) {
			const int k = (current + i) % count;
			if (!voices[(size_t)k].playing) {
				chosen = k;
				break;
			}
			if (voices[(size_t)k].order < voices[(size_t)chosen].order) { chosen = k; }
		}
		current = chosen;
		voices[(size_t)chosen].order = ++plays;
		return voices[(size_t)chosen];
	}
};

namespace {

struct Mixer {
	SDL_AudioStream* output = nullptr;
	std::mutex mutex; // sounds と各 SoundObject のロックで守る部分 (オーディオのスレッドと共有)
	std::vector<std::shared_ptr<SoundObject>> sounds;
	std::vector<float> buffer;
	float masterTarget = 1; // 全体の音量 (audio::SetMasterVolume255。mutex で守る)
	float master = 1;       // 今の全体の音量 (Feed だけが触る。masterTarget へ少しずつ近づける)

	// 取りやめずに動いている読み込み・変換のスレッドの数 (終了時に待つ)
	std::mutex workerMutex;
	std::condition_variable workerDone;
	int workers = 0;
};

Mixer& M() {
	static Mixer mixer;
	return mixer;
}

// DxLib の ChangeVolumeSoundMem は 10 × log10(volume / 255) dB → 振幅は sqrt(volume / 255) 倍
float GainOf(int volume255) {
	if (volume255 <= 0) { return 0; }
	return (float)std::sqrt(std::min(volume255, 255) / 255.0);
}

void StartWorker(std::function<void()> body) {
	{
		std::lock_guard<std::mutex> lock(M().workerMutex);
		++M().workers;
	}
	std::thread([body = std::move(body)] {
		body();
		std::lock_guard<std::mutex> lock(M().workerMutex);
		--M().workers;
		M().workerDone.notify_all();
	}).detach();
}

// 全部変換する (cancel が立ったら途中でやめて nullptr)
std::shared_ptr<StereoData> DecodeAll(Decoder& decoder, const std::atomic<bool>* cancel) {
	auto data = std::make_shared<StereoData>();
	data->rate = decoder.Rate();
	const long long total = decoder.TotalFrames();
	// (ファイルに書いてある長さだけ先に確保する。ただし 1 時間分まで: 壊れたファイルのでたらめな長さで、確保に失敗して落ちないように。
	//  それより長い曲は、読みながら広がる)
	const long long reservable = (long long)decoder.Rate() * 3600;
	if (total > 0) { data->samples.reserve((size_t)(std::min)(total, reservable) * 2); }
	std::vector<float> chunk((size_t)kChunkFrames * (size_t)decoder.Channels());
	for (;;) {
		if (cancel != nullptr && cancel->load()) { return nullptr; }
		const size_t got = decoder.Read(chunk.data(), kChunkFrames);
		if (got == 0) { break; }
		AppendStereo(chunk.data(), got, decoder.Channels(), data->samples);
	}
	data->frames = (long long)(data->samples.size() / 2);
	return data->frames > 0 ? data : nullptr;
}

void Register(const std::shared_ptr<SoundObject>& object) {
	std::lock_guard<std::mutex> lock(M().mutex);
	M().sounds.push_back(object);
}

std::shared_ptr<SoundObject> MakeObject(int voices) {
	auto object = std::make_shared<SoundObject>();
	object->voices.resize((size_t)std::clamp(voices > 0 ? voices : 3, 1, 32));
	return object;
}

// ---------------------------------------------------------------------------
// ストリーミングの変換用のスレッド
// ---------------------------------------------------------------------------
void RunStream(std::shared_ptr<Stream> stream) {
	Decoder& decoder = *stream->decoder;
	{
		// MP3 は長さを数えるのに時間がかかるので、ここで数える
		const long long total = decoder.CountFrames();
		std::lock_guard<std::mutex> lock(stream->mutex);
		stream->total = total;
	}
	std::vector<float> chunk((size_t)kChunkFrames * (size_t)decoder.Channels());
	std::vector<float> stereo;
	int decodedGeneration = -1;
	long long decoderFrame = 0; // 元のデータでの位置
	for (;;) {
		long long next = 0;
		int generation = 0;
		bool loop = false;
		long long loopStart = 0;
		{
			std::unique_lock<std::mutex> lock(stream->mutex);
			// 空きができるか、位置が変わるまで待つ
			stream->wake.wait(lock, [&] {
				return stream->quit || stream->generation != decodedGeneration ||
					(stream->endFrame < 0 && stream->ringCount < stream->capacity);
			});
			if (stream->quit) { return; }
			if (stream->generation != decodedGeneration) {
				decodedGeneration = stream->generation;
				const long long target = stream->total > 0 ? stream->seekTarget % stream->total : stream->seekTarget;
				decoder.Seek(target);
				decoderFrame = target;
				stream->decodeNext = stream->seekTarget;
				stream->endFrame = -1;
			}
			next = stream->decodeNext;
			generation = stream->generation;
			loop = stream->loop;
			loopStart = stream->loopStart;
			if (stream->endFrame >= 0) { continue; }
		}
		const long long room = [&] {
			std::lock_guard<std::mutex> lock(stream->mutex);
			return stream->capacity - stream->ringCount;
		}();
		const size_t want = (size_t)std::min<long long>(kChunkFrames, room);
		if (want == 0) { continue; }
		size_t got = decoder.Read(chunk.data(), want);
		if (got == 0 && loop && decoderFrame > loopStart) {
			// 終わり → 繰り返しの位置から続ける
			decoder.Seek(loopStart);
			decoderFrame = loopStart;
			got = decoder.Read(chunk.data(), want);
		}
		stereo.clear();
		AppendStereo(chunk.data(), got, decoder.Channels(), stereo);
		decoderFrame += (long long)got;

		std::lock_guard<std::mutex> lock(stream->mutex);
		if (stream->generation != generation) { continue; } // 位置が変わった: 変換した分は捨てる
		if (got == 0) {
			stream->endFrame = next; // 終わり (繰り返さない)
			continue;
		}
		for (size_t i = 0; i < got; ++i) {
			const long long frame = next + (long long)i;
			const size_t slot = (size_t)(frame % stream->capacity) * 2;
			stream->ring[slot] = stereo[i * 2];
			stream->ring[slot + 1] = stereo[i * 2 + 1];
		}
		stream->ringCount += (long long)got;
		stream->decodeNext = next + (long long)got;
	}
}

// ---------------------------------------------------------------------------
// ミキサー (オーディオのスレッド)
// ---------------------------------------------------------------------------
void MixData(SoundObject& sound, float* out, int frames) {
	const StereoData& data = *sound.data;
	if (data.frames <= 0) { return; }
	const double step = (sound.frequency > 0 ? sound.frequency : data.rate) / (double)kOutputRate;
	for (Voice& voice : sound.voices) {
		if (!voice.playing) { continue; }
		for (int i = 0; i < frames; ++i) {
			if (voice.position >= (double)data.frames) {
				if (voice.loop) { voice.position = std::fmod(voice.position, (double)data.frames); }
				else { voice.playing = false; break; }
			}
			const long long index = (long long)voice.position;
			const float frac = (float)(voice.position - (double)index);
			const long long next = index + 1 < data.frames ? index + 1 : (voice.loop ? 0 : index);
			const float* a = &data.samples[(size_t)index * 2];
			const float* b = &data.samples[(size_t)next * 2];
			const float gain = sound.gain * voice.gain;
			out[i * 2] += (a[0] + (b[0] - a[0]) * frac) * gain;
			out[i * 2 + 1] += (a[1] + (b[1] - a[1]) * frac) * gain;
			voice.position += step * voice.speed;
		}
	}
}

void MixStream(SoundObject& sound, float* out, int frames) {
	Stream& stream = *sound.stream;
	Voice& voice = sound.voices[0];
	if (!voice.playing) { return; }
	std::unique_lock<std::mutex> lock(stream.mutex, std::try_to_lock);
	if (!lock.owns_lock()) { return; } // 変換用のスレッドが書いている: この回は鳴らさない (すぐ空く)
	const double step = (sound.frequency > 0 ? sound.frequency : stream.rate) / (double)kOutputRate;
	for (int i = 0; i < frames; ++i) {
		const long long index = (long long)voice.position;
		if (stream.endFrame >= 0 && index >= stream.endFrame) {
			voice.playing = false;
			break;
		}
		if (index < stream.ringStart || index >= stream.ringStart + stream.ringCount) { break; } // まだ変換していない
		const long long next = index + 1 < stream.ringStart + stream.ringCount ? index + 1 : index;
		const float frac = (float)(voice.position - (double)index);
		const float* a = &stream.ring[(size_t)(index % stream.capacity) * 2];
		const float* b = &stream.ring[(size_t)(next % stream.capacity) * 2];
		out[i * 2] += (a[0] + (b[0] - a[0]) * frac) * sound.gain;
		out[i * 2 + 1] += (a[1] + (b[1] - a[1]) * frac) * sound.gain;
		voice.position += step;
	}
	// 鳴らし終わった分をリングから外して、変換用のスレッドに続きを変換させる
	const long long consumed = std::clamp((long long)voice.position - stream.ringStart, 0LL, stream.ringCount);
	if (consumed > 0) {
		stream.ringStart += consumed;
		stream.ringCount -= consumed;
		lock.unlock();
		stream.wake.notify_one();
	}
}

void SDLCALL Feed(void*, SDL_AudioStream* output, int additionalAmount, int) {
	Mixer& m = M();
	const int frames = additionalAmount / (int)(sizeof(float) * 2);
	if (frames <= 0) { return; }
	m.buffer.assign((size_t)frames * 2, 0.f);
	float* out = m.buffer.data();
	float target = 1;
	{
		std::lock_guard<std::mutex> lock(m.mutex);
		target = m.masterTarget;
		for (const auto& sound : m.sounds) {
			if (sound->stream) { MixStream(*sound, out, frames); }
			else if (sound->data) { MixData(*sound, out, frames); }
		}
	}
	// 全体の音量を掛ける (変えたときは、この回の間に少しずつ変える。急に変えるとプツッと鳴るため)
	const float step = (target - m.master) / (float)frames;
	for (int i = 0; i < frames; ++i) {
		m.master += step;
		for (int channel = 0; channel < 2; ++channel) { out[i * 2 + channel] = std::clamp(out[i * 2 + channel] * m.master, -1.f, 1.f); }
	}
	m.master = target;
	SDL_PutAudioStreamData(output, out, frames * (int)(sizeof(float) * 2));
}

// 再生の位置を変える (ロックした状態で呼ぶ)
void SeekLocked(SoundObject& sound, Voice& voice, long long frame) {
	if (sound.stream) {
		Stream& stream = *sound.stream;
		std::lock_guard<std::mutex> lock(stream.mutex);
		stream.seekTarget = std::max(0LL, frame);
		stream.ringStart = stream.seekTarget;
		stream.ringCount = 0;
		stream.endFrame = -1;
		++stream.generation;
		voice.position = (double)stream.seekTarget;
		stream.wake.notify_one();
		return;
	}
	const long long frames = sound.data ? sound.data->frames : 0;
	voice.position = (double)std::clamp<long long>(frame, 0, frames);
}

} // namespace

bool AudioInit() {
	Mixer& m = M();
	const SDL_AudioSpec spec{ SDL_AUDIO_F32, 2, kOutputRate };
	m.output = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, Feed, nullptr);
	if (m.output == nullptr) { return false; }
	SDL_ResumeAudioStreamDevice(m.output);
	return true;
}

void AudioCloseOutput() {
	Mixer& m = M();
	if (m.output == nullptr) { return; }
	SDL_DestroyAudioStream(m.output); // (オーディオのスレッドが止まってから戻る)
	m.output = nullptr;
}

void AudioShutdown() {
	Mixer& m = M();
	AudioCloseOutput();
	std::vector<std::shared_ptr<SoundObject>> sounds;
	{
		std::lock_guard<std::mutex> lock(m.mutex);
		sounds.swap(m.sounds);
	}
	for (const auto& sound : sounds) {
		sound->cancel = true;
		if (sound->stream) {
			std::lock_guard<std::mutex> lock(sound->stream->mutex);
			sound->stream->quit = true;
			sound->stream->wake.notify_all();
		}
	}
	// 読み込み・変換のスレッドが終わるのを待つ (取りやめるので長くはかからない)
	std::unique_lock<std::mutex> lock(m.workerMutex);
	m.workerDone.wait(lock, [&] { return m.workers == 0; });
}

} // namespace tmg::sdl

namespace tmg {

using namespace tmg::sdl;

Sound::Sound(Sound&& other) noexcept : object_(std::move(other.object_)) {}

Sound& Sound::operator=(Sound&& other) noexcept {
	if (this != &other) {
		Reset();
		object_ = std::move(other.object_);
	}
	return *this;
}

Sound::~Sound() { Reset(); }

void Sound::Reset() {
	if (!object_) { return; }
	object_->cancel = true; // 読み込み中なら取りやめる
	if (object_->stream) {
		std::lock_guard<std::mutex> lock(object_->stream->mutex);
		object_->stream->quit = true;
		object_->stream->wake.notify_all();
	}
	{
		std::lock_guard<std::mutex> lock(M().mutex);
		auto& sounds = M().sounds;
		sounds.erase(std::remove(sounds.begin(), sounds.end(), object_), sounds.end());
	}
	object_.reset();
}

Sound Sound::Load(const std::string& path, int voices) {
	if (!audio::Available()) { return Sound(); }
	const Bytes bytes = ReadFile(path);
	auto decoder = bytes ? OpenDecoder(bytes) : nullptr;
	auto data = decoder ? DecodeAll(*decoder, nullptr) : nullptr;
	if (!data) {
		Log("sound not loaded (WAV / OGG Vorbis / MP3 / FLAC): " + path);
		return Sound();
	}
	auto object = MakeObject(voices);
	object->data = std::move(data);
	Register(object);
	return Sound(object);
}

Sound Sound::LoadAsync(const std::string& path, int voices) {
	if (!audio::Available()) { return Sound(); }
	auto object = MakeObject(voices);
	object->loadState = 1;
	Register(object);
	// (スレッドは object を持つ。Sound を破棄すると cancel が立ち、変換を途中でやめる)
	StartWorker([object, path] {
		std::shared_ptr<StereoData> data;
		if (const Bytes bytes = ReadFile(path)) {
			if (auto decoder = OpenDecoder(bytes)) { data = DecodeAll(*decoder, &object->cancel); }
		}
		if (object->cancel) { return; }
		if (!data) { Log("sound not loaded (WAV / OGG Vorbis / MP3 / FLAC): " + path); }
		std::lock_guard<std::mutex> lock(M().mutex);
		object->data = std::move(data);
		object->loadState = object->data ? 0 : -1;
	});
	return Sound(object);
}

Sound Sound::LoadStream(const std::string& path) {
	if (!audio::Available()) { return Sound(); }
	const Bytes bytes = ReadFile(path);
	auto decoder = bytes ? OpenDecoder(bytes) : nullptr;
	if (!decoder) {
		Log("sound not loaded (WAV / OGG Vorbis / MP3 / FLAC): " + path);
		return Sound();
	}
	auto stream = std::make_shared<Stream>();
	stream->rate = decoder->Rate();
	stream->capacity = (long long)stream->rate; // 1 秒分
	stream->ring.assign((size_t)stream->capacity * 2, 0.f);
	stream->total = decoder->TotalFrames();
	stream->decoder = std::move(decoder);
	auto object = MakeObject(1);
	object->stream = stream;
	Register(object);
	StartWorker([stream] { RunStream(stream); });
	return Sound(object);
}

bool Sound::IsLoading() const { return object_ && object_->loadState == 1; }
bool Sound::LoadFailed() const { return object_ && object_->loadState == -1; }

void Sound::PlayBack(bool fromTop) const {
	if (!object_ || object_->loadState != 0) { return; }
	std::lock_guard<std::mutex> lock(M().mutex);
	SoundObject& sound = *object_;
	Voice* voice = fromTop ? &sound.TakeVoice() : &sound.voices[(size_t)sound.current];
	if (fromTop) { SeekLocked(sound, *voice, 0); }
	voice->loop = false;
	voice->gain = 1;
	voice->speed = 1;
	if (sound.stream) {
		std::lock_guard<std::mutex> streamLock(sound.stream->mutex);
		sound.stream->loop = false;
	}
	voice->playing = true;
}

void Sound::PlayVoice(int volume255, double speed, bool loop) const {
	if (!object_ || object_->loadState != 0 || object_->stream) { return; }
	std::lock_guard<std::mutex> lock(M().mutex);
	SoundObject& sound = *object_;
	Voice& voice = sound.TakeVoice();
	voice.position = 0;
	voice.loop = loop;
	voice.gain = GainOf(volume255);
	voice.speed = speed > 0 && std::isfinite(speed) ? speed : 1;
	voice.playing = true;
}

void Sound::PlayLoop(double startSeconds) const {
	if (!object_ || object_->loadState != 0) { return; }
	std::lock_guard<std::mutex> lock(M().mutex);
	SoundObject& sound = *object_;
	Voice& voice = sound.voices[(size_t)sound.current];
	// 曲の長さを超える位置は最初から
	auto startFrame = [startSeconds](int rate, long long total) -> long long {
		if (!(startSeconds > 0) || rate <= 0) { return 0; }
		const long long frame = (long long)std::llround(startSeconds * rate);
		return total > 0 && frame >= total ? 0 : frame;
	};
	if (sound.stream) {
		long long start = 0;
		{
			std::lock_guard<std::mutex> streamLock(sound.stream->mutex);
			sound.stream->loop = true;
			start = startFrame(sound.stream->rate, sound.stream->total);
			sound.stream->loopStart = start;
		}
		SeekLocked(sound, voice, start);
	}
	else {
		voice.position = sound.data ? (double)startFrame(sound.data->rate, sound.data->frames) : 0;
	}
	voice.loop = true;
	voice.gain = 1;
	voice.speed = 1;
	voice.playing = true;
}

void Sound::Stop() const {
	if (!object_) { return; }
	std::lock_guard<std::mutex> lock(M().mutex);
	for (Voice& voice : object_->voices) { voice.playing = false; }
}

bool Sound::IsPlaying() const {
	if (!object_ || object_->loadState != 0) { return false; }
	std::lock_guard<std::mutex> lock(M().mutex);
	for (const Voice& voice : object_->voices) { if (voice.playing) { return true; } }
	return false;
}

void Sound::SetVolume255(int volume) const {
	if (!object_) { return; }
	std::lock_guard<std::mutex> lock(M().mutex);
	object_->gain = GainOf(volume);
}

int Sound::Frequency() const {
	if (!object_ || object_->loadState != 0) { return 0; }
	std::lock_guard<std::mutex> lock(M().mutex);
	if (object_->frequency > 0) { return object_->frequency; }
	if (object_->stream) { return object_->stream->rate; }
	return object_->data ? object_->data->rate : 0;
}

void Sound::SetFrequency(int frequency) const {
	if (!object_) { return; }
	std::lock_guard<std::mutex> lock(M().mutex);
	object_->frequency = frequency > 0 ? frequency : -1;
}

void Sound::SetPositionSample(long long sample) const {
	if (!object_ || object_->loadState != 0) { return; }
	std::lock_guard<std::mutex> lock(M().mutex);
	SeekLocked(*object_, object_->voices[(size_t)object_->current], sample);
}

long long Sound::PositionSample() const {
	if (!object_ || object_->loadState != 0) { return -1; }
	std::lock_guard<std::mutex> lock(M().mutex);
	const long long position = (long long)object_->voices[(size_t)object_->current].position;
	if (object_->stream) {
		std::lock_guard<std::mutex> streamLock(object_->stream->mutex);
		const long long total = object_->stream->total;
		return total > 0 ? position % total : position;
	}
	return position;
}

long long Sound::TotalSamples() const {
	if (!object_ || object_->loadState != 0) { return -1; }
	std::lock_guard<std::mutex> lock(M().mutex);
	if (object_->stream) {
		std::lock_guard<std::mutex> streamLock(object_->stream->mutex);
		return object_->stream->total;
	}
	return object_->data ? object_->data->frames : -1;
}

namespace audio {

bool Decode(const std::string& path, Pcm& out) {
	const Bytes bytes = ReadFile(path);
	auto decoder = bytes ? OpenDecoder(bytes) : nullptr;
	if (!decoder) {
		Log("sound not loaded (WAV / OGG Vorbis / MP3 / FLAC): " + path);
		return false;
	}
	out = Pcm();
	out.rate = decoder->Rate();
	out.channels = decoder->Channels();
	std::vector<float> chunk((size_t)kChunkFrames * (size_t)out.channels);
	for (;;) {
		const size_t got = decoder->Read(chunk.data(), kChunkFrames);
		if (got == 0) { break; }
		out.samples.insert(out.samples.end(), chunk.begin(), chunk.begin() + (std::ptrdiff_t)(got * (size_t)out.channels));
	}
	out.frames = (long long)(out.samples.size() / (size_t)out.channels);
	return out.frames > 0;
}

bool DecodeMono(const std::string& path, Pcm& out, const std::atomic<bool>* cancel) {
	const Bytes bytes = ReadFile(path);
	auto decoder = bytes ? OpenDecoder(bytes) : nullptr;
	if (!decoder) {
		Log("sound not loaded (WAV / OGG Vorbis / MP3 / FLAC): " + path);
		return false;
	}
	out = Pcm();
	out.rate = decoder->Rate();
	out.channels = 1;
	const int channels = decoder->Channels();
	if (channels <= 0) { return false; }
	std::vector<float> chunk((size_t)kChunkFrames * (size_t)channels);
	for (;;) {
		if (cancel != nullptr && cancel->load()) { return false; }
		const size_t got = decoder->Read(chunk.data(), kChunkFrames);
		if (got == 0) { break; }
		for (size_t frame = 0; frame < got; ++frame) {
			float sum = 0;
			for (int c = 0; c < channels; ++c) { sum += chunk[frame * (size_t)channels + (size_t)c]; }
			out.samples.push_back(sum / (float)channels);
		}
	}
	out.frames = (long long)out.samples.size();
	return out.frames > 0;
}

bool Available() { return M().output != nullptr; }

void SetMasterVolume255(int volume255) {
	std::lock_guard<std::mutex> lock(M().mutex);
	M().masterTarget = GainOf(volume255);
}

} // namespace audio
} // namespace tmg
