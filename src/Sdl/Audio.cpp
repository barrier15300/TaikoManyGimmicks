// SDL3 のラッパー: 音 (SDL3 のオーディオストリームに自前で混ぜる)
//
// 出力は float・ステレオ。周波数は 48kHz (設定 LowLatencyAudio なら、装置の周波数)。オーディオのスレッドが SDL のコールバックから Mix を呼び、鳴っている声を混ぜる。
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
#include <optional>
#include <thread>

namespace tmg::sdl {
namespace {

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
	double chunkStart = 0;   // 今の区切り (Feed 1 回分) の頭での position (区切りの間の再生位置を、時刻で答えるのに使う)
	std::optional<double> startSec; // 止めた位置から鳴らし始めた (鳴らし始める) 時刻 (秒。まだ 1 度も混ぜていない間だけ)
	bool ownGain = false;    // gain だけで鳴らす (SoundObject::gain を掛けない。予約した音)
	int begin = 0;           // 今の区切りの中で、鳴り始めるフレーム (BeginChunk)

	// 初めから鳴らす
	void StartFromTop(float voiceGain, double voiceSpeed, bool voiceLoop) {
		position = chunkStart = 0;
		startSec.reset();
		gain = voiceGain;
		ownGain = false;
		speed = voiceSpeed;
		loop = voiceLoop;
		playing = true;
	}
};

// 先の時刻に鳴らす予約 (Sound::Reserve)。鳴り始めるときに声を選ぶ (それまで声をふさがない)
struct Reservation {
	std::uint64_t id = 0;
	double atSec = 0;
	float gain = 1;
};

// 出力の装置が、混ぜた音を取りに来る時刻 (Feed の時刻)
//
// 取りに来る間隔は、混ぜる長さ (区切り) と平均では同じだが、1 回ごとにはばらつく (DirectSound では 10 ms の区切りで数 ms)。
// PC が混んでいると、何十 ms も遅れてから、続けて何回も取りに来て追いつくこともある。
// そのまま使うと、その分だけ再生位置が揺れて見えるので、「前の時刻 + 区切りの長さ」に、ずれの一部だけを足していって均す。
class FeedClock {
public:
	// 取りに来た (now: 今の時刻 (秒)。chunk: 混ぜる長さ (秒))
	void Advance(double now, double chunk) {
		const double expected = start_ + chunk_;
		const double error = now - expected;
		jumps_ = std::abs(error) > kJump ? jumps_ + 1 : 0;
		// 初めてか、大きくずれたまま戻らない (出力を開き直した・装置が止まっていた・音が途切れた) なら、今の時刻から数え直す。
		// (すぐには数え直さない: 遅れた後に追いつくときは、続けて取りに来る間だけずれて見える)
		const bool restart = chunk_ <= 0 || jumps_ >= kJumps || error > kStopped;
		if (restart) { jumps_ = count_ = 0; }
		// (数え直したすぐ後は、それまでの平均にして、早く落ち着かせる)
		start_ = restart ? now : expected + std::clamp(error, -kJump, kJump) * (std::max)(kFollow, 1.0 / (count_ + 1));
		++count_;
		chunk_ = chunk;
	}
	double Start() const { return start_; } // 今の区切りを取りに来た時刻
	double Chunk() const { return chunk_; } // 今の区切りの長さ
	// now までに区切りの頭から進んだはずの長さ (秒)。続けて取りに来て追いつく間は、区切りの頭のほうが先になる (負)。
	// 装置が止まると進まないので、2 区切り分で頭打ちにする (頭打ちにしないと、装置が止まっていても、曲が進んでいるように見える)
	double SinceStart(double now) const { return (std::min)(now - start_, chunk_ * 2); }
	double Within(double elapsed) const { return std::clamp(elapsed, 0.0, chunk_ * 2); }

private:
	static inline constexpr double kFollow = 0.03; // ずれのうち、1 回ごとに直す割合
	static inline constexpr double kJump = 0.05;   // これより大きいずれが続いたら、数え直す (秒)
	static inline constexpr int kJumps = 8;        // 続いた回数
	static inline constexpr double kStopped = 0.5; // これより長く来なければ、装置が止まっていた (すぐ数え直す。秒)
	double start_ = 0;
	double chunk_ = 0;
	int jumps_ = 0; // 大きなずれが続いている回数
	int count_ = 0; // 数え直してから、取りに来た回数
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
	std::vector<Reservation> reserved; // 時刻の順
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
	int rate = 48000; // 混ぜる周波数 (出力を開くときに決める。開いている間は変わらない)
	std::uint64_t reservations = 0; // 予約した数 (予約の番号。mutex で守る)
	std::mutex mutex; // sounds と各 SoundObject のロックで守る部分 (オーディオのスレッドと共有)
	std::vector<std::shared_ptr<SoundObject>> sounds;
	std::vector<float> buffer;
	FeedClock clock;        // Feed の時刻 (mutex で守る)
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

double NowSec() { return (double)NowNs() * 1e-9; }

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
// 時刻 atSec に鳴らすはずの音が、今の区切りの頭から何フレーム目に鳴り始めるか (負なら、もう過ぎている)
//
// 鳴らし始めてから区切りが来るまで、0〜1 区切り待たされる。区切りの頭からそのまま鳴らすと、待った長さだけ、鳴り始めの時刻が
// 毎回ばらつく。そこで、いつも「鳴らし始めた時刻 + 半区切り」に鳴り始めるようにする (半区切りは、待つ長さの平均)
double FramesUntil(double atSec) {
	const Mixer& m = M();
	return (atSec + m.clock.Chunk() / 2 - m.clock.Start()) * m.rate;
}

// 声 1 つの、今の区切りの混ぜ始めを決める (voice.begin。その前は無音)。step: 出力 1 フレームで進む長さ (元のデータのフレーム)
// 止めた位置から鳴らし始めた声は、遅れていればその分だけ先の位置から、早ければその分だけ待ってから鳴らす
void BeginChunk(Voice& voice, double step, int frames) {
	voice.begin = 0;
	if (voice.startSec) {
		const double wait = FramesUntil(*voice.startSec);
		if (!(wait < frames)) { // まだ先 (次の区切りで見直す)
			voice.begin = frames;
			return;
		}
		voice.startSec.reset();
		if (wait > 0) { voice.begin = (std::min)((int)std::lround(wait), frames); }
		else { voice.position -= wait * step; }
	}
	voice.chunkStart = voice.position - voice.begin * step;
}

// 鳴っている声を、区切りの中の from 〜 to フレームに混ぜる
void MixVoices(SoundObject& sound, double step, float* out, int from, int to) {
	const StereoData& data = *sound.data;
	for (Voice& voice : sound.voices) {
		if (!voice.playing) { continue; }
		for (int i = (std::max)(from, voice.begin); i < to; ++i) {
			if (voice.position >= (double)data.frames) {
				if (voice.loop) { voice.position = std::fmod(voice.position, (double)data.frames); }
				else { voice.playing = false; break; }
			}
			const long long index = (long long)voice.position;
			const float frac = (float)(voice.position - (double)index);
			const long long next = index + 1 < data.frames ? index + 1 : (voice.loop ? 0 : index);
			const float* a = &data.samples[(size_t)index * 2];
			const float* b = &data.samples[(size_t)next * 2];
			const float gain = voice.ownGain ? voice.gain : sound.gain * voice.gain;
			out[i * 2] += (a[0] + (b[0] - a[0]) * frac) * gain;
			out[i * 2 + 1] += (a[1] + (b[1] - a[1]) * frac) * gain;
			voice.position += step * voice.speed;
		}
	}
}

void MixData(SoundObject& sound, float* out, int frames) {
	if (sound.data->frames <= 0) { return; }
	const double step = (sound.frequency > 0 ? sound.frequency : sound.data->rate) / (double)M().rate;
	for (Voice& voice : sound.voices) {
		if (voice.playing) { BeginChunk(voice, step * voice.speed, frames); }
	}
	// この区切りで鳴り始める予約: そこまでを混ぜてから、声を選んで鳴らし始める (選んだ声で鳴っていた音は、そこで止まる)
	int mixed = 0;
	size_t started = 0;
	for (; started < sound.reserved.size(); ++started) {
		const Reservation& reservation = sound.reserved[started];
		const double wait = FramesUntil(reservation.atSec);
		if (!(wait < frames)) { break; }
		const int begin = std::clamp((int)std::lround(wait), mixed, frames);
		MixVoices(sound, step, out, mixed, begin);
		mixed = begin;
		Voice& voice = sound.TakeVoice();
		voice.StartFromTop(reservation.gain, 1, false);
		voice.ownGain = true;
		voice.begin = begin;
		voice.chunkStart = -begin * step;
	}
	sound.reserved.erase(sound.reserved.begin(), sound.reserved.begin() + (std::ptrdiff_t)started);
	MixVoices(sound, step, out, mixed, frames);
}

void MixStream(SoundObject& sound, float* out, int frames) {
	Stream& stream = *sound.stream;
	Voice& voice = sound.voices[0];
	if (!voice.playing) { return; }
	std::unique_lock<std::mutex> lock(stream.mutex, std::try_to_lock);
	if (!lock.owns_lock()) { return; } // 変換用のスレッドが書いている: この回は鳴らさない (すぐ空く)
	const double step = (sound.frequency > 0 ? sound.frequency : stream.rate) / (double)M().rate;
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
	const double now = NowSec();
	m.buffer.assign((size_t)frames * 2, 0.f);
	float* out = m.buffer.data();
	float target = 1;
	{
		std::lock_guard<std::mutex> lock(m.mutex);
		target = m.masterTarget;
		m.clock.Advance(now, frames / (double)m.rate);
		for (const auto& sound : m.sounds) {
			if (sound->stream) { MixStream(*sound, out, frames); }
			else if (sound->data) { MixData(*sound, out, frames); }
		}
	}
	// 全体の音量を掛ける (変えたときは、この回の間に少しずつ変える。急に変えるとプツッと鳴るため)
	const float step = (target - m.master) / (float)frames;
	for (int i = 0; i < frames; ++i) {
		m.master += step;
		for (int channel = 0; channel < 2; ++channel) { out[i * 2 + channel] = audio::Limit(out[i * 2 + channel] * m.master); }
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
	voice.chunkStart = voice.position;
}

// 今の位置から鳴らす (ロックした状態で呼ぶ)。startSec: 鳴らし始める時刻 (Voice::startSec)
void StartLocked(SoundObject& sound, Voice& voice, std::optional<double> startSec = std::nullopt) {
	voice.loop = false;
	voice.gain = 1;
	voice.ownGain = false;
	voice.speed = 1;
	voice.startSec = startSec;
	if (sound.stream) {
		std::lock_guard<std::mutex> lock(sound.stream->mutex);
		sound.stream->loop = false;
	}
	voice.playing = true;
}

} // namespace

bool AudioInit(int rate) {
	Mixer& m = M();
	m.rate = rate;
	const SDL_AudioSpec spec{ SDL_AUDIO_F32, 2, m.rate };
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
	if (fromTop) {
		Voice& voice = sound.TakeVoice();
		SeekLocked(sound, voice, 0);
		StartLocked(sound, voice);
	}
	else { StartLocked(sound, sound.voices[(size_t)sound.current], NowSec()); }
}

void Sound::PlayBackAt(double atSec) const {
	if (!object_ || object_->loadState != 0 || !std::isfinite(atSec)) { return; }
	std::lock_guard<std::mutex> lock(M().mutex);
	StartLocked(*object_, object_->voices[(size_t)object_->current], atSec);
}

std::uint64_t Sound::Reserve(double atSec, int volume255) const {
	if (!object_ || object_->loadState != 0 || object_->stream || !std::isfinite(atSec)) { return 0; }
	Mixer& m = M();
	std::lock_guard<std::mutex> lock(m.mutex);
	if (m.output == nullptr) { return 0; } // (音の出力が無い間は、予約がたまるだけになる)
	std::vector<Reservation>& reserved = object_->reserved;
	const auto at = std::upper_bound(reserved.begin(), reserved.end(), atSec, [](double time, const Reservation& r) { return time < r.atSec; });
	reserved.insert(at, Reservation{ ++m.reservations, atSec, audio::GainOf(volume255) });
	return m.reservations;
}

void Sound::CancelReserved(std::uint64_t id) const {
	if (!object_ || id == 0) { return; }
	std::lock_guard<std::mutex> lock(M().mutex);
	std::erase_if(object_->reserved, [id](const Reservation& r) { return r.id == id; });
}

void Sound::PlayVoice(int volume255, double speed, bool loop) const {
	if (!object_ || object_->loadState != 0 || object_->stream) { return; }
	std::lock_guard<std::mutex> lock(M().mutex);
	SoundObject& sound = *object_;
	sound.TakeVoice().StartFromTop(audio::GainOf(volume255), speed > 0 && std::isfinite(speed) ? speed : 1, loop);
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
	voice.startSec.reset();
	voice.loop = true;
	voice.gain = 1;
	voice.ownGain = false;
	voice.speed = 1;
	voice.playing = true;
}

void Sound::Stop() const {
	if (!object_) { return; }
	std::lock_guard<std::mutex> lock(M().mutex);
	for (Voice& voice : object_->voices) { voice.playing = false; }
	object_->reserved.clear();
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
	object_->gain = audio::GainOf(volume);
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
	const Voice& voice = object_->voices[(size_t)object_->current];
	if (object_->stream) {
		const long long position = (long long)voice.position;
		std::lock_guard<std::mutex> streamLock(object_->stream->mutex);
		const long long total = object_->stream->total;
		return total > 0 ? position % total : position;
	}
	if (!voice.playing || !object_->data) { return (long long)voice.position; }
	// 鳴っている: 区切りの頭 (まだ混ぜていなければ、鳴らし始めた時刻) からの経過を足す。
	// どちらも、鳴らし始めた時刻と半区切りの分をそろえてあるので (BeginChunk)、混ぜる前と後で値がつながる
	const FeedClock& clock = M().clock;
	const double now = NowSec();
	const double rate = (object_->frequency > 0 ? object_->frequency : object_->data->rate) * voice.speed;
	const double position = voice.startSec
		? voice.position + clock.Within(now - *voice.startSec) * rate
		: voice.chunkStart + (clock.SinceStart(now) + clock.Chunk() / 2) * rate;
	const double frames = (double)object_->data->frames;
	return (long long)(voice.loop && frames > 0 ? std::fmod(position, frames) : std::clamp(position, 0.0, frames)); // (鳴り始めるのを待っている間は 0)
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

OutputFormat CurrentOutput() {
	OutputFormat format;
	SDL_AudioSpec spec{};
	if (M().output != nullptr && SDL_GetAudioDeviceFormat(SDL_GetAudioStreamDevice(M().output), &spec, &format.frames)) { format.rate = spec.freq; }
	return format;
}

float GainOf(int volume255) {
	if (volume255 <= 0) { return 0; }
	return (float)std::sqrt(std::min(volume255, 255) / 255.0);
}

float Limit(float value) {
	constexpr float kKnee = 0.8f;
	const float magnitude = std::abs(value);
	if (!(magnitude > kKnee)) { return std::isfinite(value) ? value : 0.f; }
	// kKnee を超えた分を tanh で 1 未満に収める (kKnee の前後でなめらかにつながる)
	const float limited = kKnee + (1 - kKnee) * std::tanh((magnitude - kKnee) / (1 - kKnee));
	return value < 0 ? -limited : limited;
}

void SetMasterVolume255(int volume255) {
	std::lock_guard<std::mutex> lock(M().mutex);
	M().masterTarget = audio::GainOf(volume255);
}

} // namespace audio
} // namespace tmg
