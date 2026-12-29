#pragma once
#include "Platform.h"
#include "Editor/Spectrogram.h"

namespace tmg {

// 譜面エディターの波形 (曲のファイルを 1 チャンネルにして、表示用に前もってまとめたもの)
//
// 読み込み (変換とまとめる計算) は別のスレッドで行う。Poll を毎フレーム呼び、読み終えたら Ready になる。
//
// まとめ方:
//   - 最小・最大: BinFrames サンプルごとの最小・最大を 1 段目に、そこから 4 つずつまとめた段を重ねる。
//     画素 1 つ分の区間の最小・最大は、その区間の長さを超えない一番粗い段で数個の値から求める (拡大しても縮小しても速い)
//   - RMS: RmsWindowSec (20ms) の窓を RmsHopSec (10ms) ずつずらした二乗平均の平方根 (音量の包絡線)
//   - 立ち上がり (オンセット): RMS の増えた分 d[k] = max(0, rms[k] - rms[k-1]) が、
//     前後 OnsetAverageSec (±0.25 秒) の d の平均 × OnsetRatio (1.5) + rms の最大 × OnsetFloor (0.02) を超え、
//     前後の d より大きい (山の頂上) ところ。OnsetMinGapSec (50ms) より近いものは大きい方だけ残す。
//     打楽器の音の頭を目で探す目安で、拍や音符の位置を決めるものではない
//   - スペクトログラムと立ち上がりのスペクトログラム: Spectrogram (同じスレッドで、波形の後に作る)
class Waveform {
public:
	static inline constexpr int BinFrames = 16;          // 最小・最大の 1 段目の 1 区間のサンプル数
	static inline constexpr double RmsWindowSec = 0.020;
	static inline constexpr double RmsHopSec = 0.010;
	static inline constexpr double OnsetAverageSec = 0.25;
	static inline constexpr double OnsetRatio = 1.5;
	static inline constexpr double OnsetFloor = 0.02;
	static inline constexpr double OnsetMinGapSec = 0.050;

	enum class State { Empty, Loading, Ready, Failed };

	Waveform() = default;
	Waveform(const Waveform&) = delete;
	Waveform& operator=(const Waveform&) = delete;
	~Waveform(); // 読み込み中ならやめさせて待つ

	// path (UTF-8) の曲を、スペクトログラムの設定 settings で読み始める (同じファイル・同じ設定を読み込み中・読み込み済みなら何もしない。空なら消す)。
	// 同じファイルを別の設定で読み直すときは、読み終えるまで前のものを出しておく (Rebuilding)
	void Load(const std::string& path, const Spectrogram::Settings& settings);
	// 同じファイルを別の設定で作り直している (Ready のまま、前のものを出している)
	bool Rebuilding() const { return rebuilding_; }
	// 読み込みが終わっていれば結果を受け取る (メインスレッドで毎フレーム)
	void Poll();
	State GetState() const { return state_; }
	const std::string& Path() const { return path_; }

	// ---- 以下は Ready のとき ----
	double Duration() const; // 曲の長さ (秒)
	// 曲の [t0, t1) 秒の最小・最大 (-1..1)。範囲の外なら false
	bool MinMax(double t0, double t1, float& low, float& high) const;
	// t 秒の RMS (0..1)
	float Rms(double t) const;
	float MaxRms() const;
	// 立ち上がりの時刻 (秒。早い順)
	const std::vector<double>& Onsets() const;
	// スペクトログラム (Ready のときだけ中身がある。読み直すと別のものになる)
	std::shared_ptr<const Spectrogram> Spectrum() const;
	// BPM の推定 (TempoEstimate) に使うスペクトログラム: いつも既定の作り方 (推定の決まりとモデルは、既定のもので決めてあるため)。
	// 推定が見る立ち上がりの強さ (strength) だけがある。同じ曲の間は、見るほうの作り方を変えても替わらない
	std::shared_ptr<const Spectrogram> TempoSpectrum() const;

private:
	class Data {
	public:
		int rate = 0;
		long long frames = 0;
		std::vector<std::vector<float>> lows, highs; // 段ごとの最小・最大 ([0] が BinFrames サンプルずつ。段が上がるごとに 4 倍)
		std::vector<float> rms;
		double rmsHopSec = 0, rmsCenterSec = 0; // rms の間隔 (サンプルの数に丸めたもの) と、窓の始めから真ん中まで (秒)
		float maxRms = 0;
		std::vector<double> onsets;
		std::shared_ptr<const Spectrogram> spectrum;
		std::shared_ptr<const Spectrogram> tempoSpectrum;
	};
	// previous: 同じ曲を前に読んだもの (推定用のスペクトログラムを引き継ぐ。無ければ nullptr)
	static std::shared_ptr<Data> Build(const std::string& path, const Spectrogram::Settings& settings, const std::shared_ptr<const Data>& previous, const std::atomic<bool>& cancel);
	void Stop();

	State state_ = State::Empty;
	std::string path_;
	Spectrogram::Settings settings_;
	bool rebuilding_ = false;
	std::shared_ptr<const Data> data_;      // 読み終えたもの (メインスレッドだけが触る)
	std::thread worker_;
	std::atomic<bool> cancel_{ false };
	std::atomic<bool> done_{ false };
	std::shared_ptr<Data> result_;          // ワーカーが作ったもの (done_ が true になってから読む)
};

} // namespace tmg
