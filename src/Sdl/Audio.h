#pragma once
// SDL3 のラッパー: 音 (SDL3 のオーディオストリームに自前で混ぜる)
//
// 読める形式: WAV・OGG Vorbis・MP3・FLAC (中身で判断する)。
// Sound は「声」(同時に鳴らせる数) をいくつか持ち、鳴っている声があれば次の声で最初から鳴らす。
// 周波数 (SetFrequency) を変えると速さと高さが変わる。
// 音の出力を開けない環境では、音は読み込めない (Sound は無効になり、鳴らしても何もしない)。

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace tmg {

namespace sdl { struct SoundObject; }

class Sound {
public:
	Sound() = default;
	Sound(const Sound&) = delete;
	Sound& operator=(const Sound&) = delete;
	Sound(Sound&& other) noexcept;
	Sound& operator=(Sound&& other) noexcept;
	// 破棄すると止める。読み込み中なら読み込みを取りやめる (待たない)
	~Sound();

	// 全部読んでから戻る。読めなければ無効な Sound。voices: 同時に鳴らせる数
	static Sound Load(const std::string& path, int voices = 3);
	// 別のスレッドで読み始めてすぐ戻る。読み終わるまでは IsLoading() が true (その間に鳴らしても鳴らない)
	static Sound LoadAsync(const std::string& path, int voices = 3);
	// ファイルを少しずつ変換しながら鳴らす (試聴など。読み込みを待たない)。声は 1 つ
	static Sound LoadStream(const std::string& path);

	bool IsValid() const { return object_ != nullptr; }
	explicit operator bool() const { return IsValid(); }
	void Reset();
	bool IsLoading() const;
	bool LoadFailed() const;

	// 鳴らす。fromTop: 最初から (鳴っていれば次の声で) / false: 止めた位置から
	void PlayBack(bool fromTop = true) const;
	// 止めた位置から、時刻 atSec (秒。sys::NowNs と同じ時計) に鳴り始めるように鳴らす。先の時刻なら、それまで待つ (その間も IsPlaying)。
	// 過ぎた時刻なら、その分だけ先の位置から鳴らす。(鳴り始める時刻は、PlayBack(false) を atSec に呼んだときと同じになる。ストリーミングの音は、待たない)
	void PlayBackAt(double atSec) const;
	// 時刻 atSec に、最初から鳴るように予約する (空いている声を、鳴り始めるときに選ぶ)。音量 volume255 は、この 1 回のもの (SetVolume255 の音量は掛けない)。
	// 過ぎた時刻なら、すぐに最初から鳴らす。予約の番号を返す (0: 予約できない)
	std::uint64_t Reserve(double atSec, int volume255) const;
	// まだ鳴り始めていなければ、予約を取りやめる
	void CancelReserved(std::uint64_t id) const;
	// 最初から鳴らす (鳴っていれば次の声で。PlayBack と同じ)。この声だけの音量 volume255 (SetVolume255 の音量に掛ける。同じ曲線)・
	// 速さの倍率 speed (周波数に掛ける)・繰り返すか loop を決める (スキンの要素が鳴らす音。ストリーミングの音には使えない)
	void PlayVoice(int volume255, double speed, bool loop) const;
	// 繰り返し鳴らす。startSeconds の位置から鳴らし、終わったらまたそこへ戻る (曲の長さを超えていれば最初から。ストリーミングでない音は、2 回目からは最初から)
	void PlayLoop(double startSeconds = 0) const;
	void Stop() const; // (予約も取りやめる)
	bool IsPlaying() const;

	// 音量 0..255 (DxLib の ChangeVolumeSoundMem と同じ曲線)
	void SetVolume255(int volume) const;
	// 再生の周波数 (Hz。元の周波数なら元の速さ)。読み込み中は 0
	int Frequency() const;
	// 0 以下なら元に戻す
	void SetFrequency(int frequency) const;
	// 再生位置 (元のデータでのサンプル)
	void SetPositionSample(long long sample) const;
	// 再生位置 (元のデータでのサンプル)。取れなければ -1
	// (出力の装置が音を取りに来るのは 10 ms などの区切りごとだが、その間も時刻で進めて答える。ストリーミングの音は、区切りごとの値)
	long long PositionSample() const;
	// 全体の長さ (サンプル)。分からなければ -1
	long long TotalSamples() const;

private:
	explicit Sound(std::shared_ptr<sdl::SoundObject> object) : object_(std::move(object)) {}
	std::shared_ptr<sdl::SoundObject> object_;
};

namespace audio {

// 変換した音声 (float。チャンネルの交互)
struct Pcm {
	int rate = 0;
	int channels = 0;
	long long frames = 0;
	std::vector<float> samples;
};
// ファイルを全部変換する (音の出力が無くても使える)。読めなければ false
bool Decode(const std::string& path, Pcm& out);
// ファイルを全部変換して 1 チャンネル (全チャンネルの平均) にする (譜面エディターの波形。音の出力が無くても使え、別のスレッドから呼んでよい)。
// 読めないか、cancel が true になって途中でやめたら false
bool DecodeMono(const std::string& path, Pcm& out, const std::atomic<bool>* cancel = nullptr);

// 音の出力を開けているか
bool Available();
// 開いている音の出力の、本当の細かさ (SDL が混ぜた音を取りに来る 1 回分)
class OutputFormat {
public:
	int rate = 0;   // 装置の周波数 (Hz)
	int frames = 0; // 1 回分の長さ (装置の周波数でのフレーム数。分からなければ 0)
	double Milliseconds() const { return rate > 0 ? frames * 1000.0 / rate : 0; }
};
OutputFormat CurrentOutput();
// 全体の音量 0..255 (鳴らす音ぜんぶに掛ける。Sound::SetVolume255 と同じ曲線。鳴っている間に変えてもよい)
void SetMasterVolume255(int volume255);

// 音量 0..255 (Sound::SetVolume255) の、振幅の倍率
// (DxLib の ChangeVolumeSoundMem と同じ: 10 × log10(volume / 255) dB にするので、振幅は sqrt(volume / 255) 倍)
float GainOf(int volume255);
// 混ぜた値を -1..1 に収める。0.8 までは変えず、それを超えた分だけをなめらかに抑える
// (そのまま切ると、曲の大きいところに叩いた音が重なったときに音が割れる)
float Limit(float value);

} // namespace audio
} // namespace tmg
