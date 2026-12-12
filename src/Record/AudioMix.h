#pragma once
#include "Platform.h"

namespace tmg {

// 録画の音声: 曲と効果音を、演奏したときと同じ時刻・速さ・音量で混ぜて WAV に書く
//
// 曲・効果音は演奏のときと同じく周波数を変えて速さを変える (再生速度を上げると音も高くなる。Sound::SetFrequency と同じ)。
// 混ぜるときは線形補間で 1 サンプルずつ読み、16bit ステレオに丸める (大きすぎるところは Limit でなめらかに抑える)。
class AudioMix {
public:
	// 読み込んだ音 (ステレオ。-1..1 の float を L, R の順に並べる)
	class Clip {
	public:
		std::vector<float> samples;
		int rate = 0; // サンプリング周波数 (Hz)
		size_t Frames() const { return samples.size() / 2; }
		double Seconds() const { return rate > 0 ? (double)Frames() / rate : 0; }
	};

	// 鳴らす 1 回分
	class Voice {
	public:
		const Clip* clip = nullptr;
		double startSec = 0;                                          // 鳴らし始める動画の時刻
		double speed = 1;                                             // 周波数の倍率
		float gain = 1;                                               // 音量の倍率
		double endSec = std::numeric_limits<double>::infinity();     // ここで止める (同時に鳴らせる数を超えて、後の再生に取られたとき・止めたとき)
		bool loop = false;                                            // 終わったら初めに戻る (endSec まで鳴らす)
		// 鳴り終わる動画の時刻
		double EndSec() const {
			const double length = clip != nullptr && clip->rate > 0 && speed > 0 ? clip->Seconds() / speed : 0;
			return loop && length > 0 ? endSec : (std::min)(endSec, startSec + length);
		}
	};

	// path の音をすべて読む (audio::Decode)。読めなければ false
	static bool Load(const std::string& path, Clip& out);

	// 少しずつ混ぜて WAV (rate Hz・16bit ステレオ) に書く (別スレッドで使ってよい)
	//   録画中に、分かった音 (AddVoice) から順に、動画の先頭から混ぜていく (MixUntil)。長さは最後に決める (Finish)
	//   MixUntil(frames) の前に、frames より前に鳴り始める音はすべて AddVoice しておくこと
	//   (SetVoiceEnd で止める時刻を後から決める音も、その時刻より後のところはまだ混ぜていないこと)
	class WavWriter {
	public:
		// (error の理由は訳す前の文。出すときに Localization::Tr を通す)
		bool Open(const std::filesystem::path& path, int rate, std::string& error);
		// 鳴らす音を足す。返す番号は SetVoiceEnd に使う (voice.clip は Finish / Close まで残しておくこと)
		size_t AddVoice(const Voice& voice);
		void SetVoiceEnd(size_t index, double endSec);
		// 先頭から frames サンプル (1 サンプル = L, R) 目の手前まで混ぜて書く。cancel が立ったら途中で false (error は空)
		bool MixUntil(unsigned long long frames, const std::atomic<bool>& cancel, std::string& error);
		// 全体を totalFrames サンプルにして (残りを混ぜて) ヘッダの長さを書き、閉じる
		bool Finish(unsigned long long totalFrames, const std::atomic<bool>& cancel, std::string& error);
		// 書きかけのまま閉じる (消すのは呼ぶ側)
		void Close() { out_.close(); }
		int Rate() const { return rate_; }
		// durationSec 秒のサンプル数
		static unsigned long long FramesOf(double durationSec, int rate) {
			return (unsigned long long)std::ceil((std::max)(durationSec, 0.0) * rate);
		}

	private:
		std::ofstream out_;
		int rate_ = 48000;
		unsigned long long written_ = 0;  // 書いたサンプル数
		std::vector<Voice> voices_;
		std::vector<size_t> waiting_;     // まだ鳴り始めていない音
		std::vector<size_t> active_;      // 鳴っている音
		std::vector<float> mix_;
		std::vector<int16_t> pcm_;
	};

	// voices を混ぜて、durationSec 秒・rate Hz・16bit ステレオの WAV を書く (別スレッドで呼んでよい)
	static bool WriteWav(const std::filesystem::path& path, double durationSec, int rate, const std::vector<Voice>& voices, std::string& error);

	// 混ぜた値を -1..1 に収める。0.8 までは変えず、それを超えた分だけをなめらかに抑える
	// (そのまま切ると、曲の大きいところに叩いた音が重なったときに音が割れる)
	static float Limit(float value);

	// Sound::SetVolume255(volume255) と同じ大きさにする倍率
	// (10 × log10(volume / 255) dB にするので、振幅は sqrt(volume / 255) 倍になる。DxLib の ChangeVolumeSoundMem と同じ)
	static float GainOf(int volume255);
};

} // namespace tmg
