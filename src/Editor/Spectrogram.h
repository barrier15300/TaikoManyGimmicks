#pragma once
#include "Platform.h"

namespace tmg {

// 譜面エディターのスペクトログラムと、立ち上がりのスペクトログラム (曲の 1 チャンネルの音から、別のスレッドで作る。Waveform::Build が呼ぶ)
//
// 作り方:
//   - 短時間フーリエ変換: 窓の大きさ (既定 2048 サンプル) のハン窓を、ずらす幅 (既定 512 サンプル。44.1kHz なら 1 列 11.6ms) ずつずらす。
//     どちらも Settings で選べる (譜面エディターのスペクトログラムのパネル)。ずらす幅を小さくすると列が細かくなり、
//     窓を小さくすると時間の分解能が上がる (そのかわり低い音の周波数の分解能が下がる)
//   - 縦は対数の周波数: MinHz (30Hz) 〜 MaxHz (16kHz。ナイキスト周波数を超えない) を Rows (256) 段に分ける。
//     段の幅が FFT の 1 本より狭い低い音は、隣の 2 本から補間する。広ければその中の平均
//   - 強さは dB (10 log10 パワー)。曲全体の最大から RangeDb (80dB) 下までを 0〜255 にする
//   - 列が MaxColumns (65536) を超える長い曲は、隣の列をまとめて (大きい方を取って) MaxColumns 以下にする
//     (1 曲で level と flux が 65536 × 256 バイトずつ、16MB ずつまで。画面に出す画像は ChartEditor が見えるところだけ作る)
//   - 立ち上がり (スペクトル流束): 段ごとに、その列の dB − 前の列の同じ段と上下の段の最大 (0 未満は 0)。FluxRangeDb (20dB) を 255 にする
//   - 立ち上がりの強さ: 流束の段の平均を、曲全体の最大で 0〜1 にしたもの。
//     山 (前後より大きい) で、前後 PeakAverageSec (±0.25 秒) の平均 × PeakRatio (1.4) + PeakFloor (0.05) を超え、
//     前の山から PeakMinGapSec (50ms) 以上離れたものを立ち上がりの目印にする (近ければ大きい方)
//   - 聴こえ方に合わせる (Settings::perceptual): 人の耳の感じ方に寄せた立ち上がりにする:
//       段ごとに A 特性 (耳の周波数ごとの感度) の重みを足した dB で比べる / 前の列ではなく 20ms 前の列と比べる
//       (人が別々の音の頭として聞き分けられる間隔の目安。ずらす幅を小さくしても、ゆっくり大きくなる音を頭と見ない) /
//       その列で一番大きい段より 50dB 以上小さい段の増えは数えない (大きい音に隠れて聞こえない)
//   - くっきりさせる (Settings::sharpen): 窓が長いので、音の頭も窓の長さだけ時間方向にぼやける (列の値は、本当の強さを
//     窓どうしの重なりの重みで畳み込んだもの)。段ごとに、その重み (ハン窓の 2 乗どうしの重なり) で Richardson-Lucy 法の逆畳み込みを
//     sharpen 回繰り返して、ぼやけを戻す (強さ (パワー) で行い、dB に戻す。目印・立ち上がりもこの値から)
//   - 目印の見つけ方 (PeakSettings) は作った後に変えられる (FindPeaks。作り直さない)
// 音の頭を目で探す目安で、拍や音符の位置を決めるものではない
class Spectrogram {
public:
	static inline constexpr int Rows = 256;
	static inline constexpr double MinHz = 30;
	static inline constexpr double MaxHz = 16000;
	static inline constexpr double RangeDb = 80;
	static inline constexpr double FluxRangeDb = 20;
	static inline constexpr int MaxColumns = 65536;

	// 作り方の設定
	class Settings {
	public:
		static inline constexpr int DefaultFftSize = 2048;
		static inline constexpr int DefaultHop = 512;
		static inline constexpr int MinHop = 32;
		static inline constexpr int MaxHop = 4096;
		static inline constexpr int FftSizes[] = { 512, 1024, 2048, 4096 };

		int fftSize = DefaultFftSize; // 窓の大きさ (サンプル。FftSizes のどれか)
		int hop = DefaultHop;         // ずらす幅 (サンプル。MinHop〜MaxHop)
		bool perceptual = false;      // 立ち上がりを聴こえ方に合わせる
		static inline constexpr int MaxSharpen = 10;
		int sharpen = 0;              // くっきりさせる: 時間方向の逆畳み込みを繰り返す回数 (0 ならしない)
		bool gpu = true;              // 使えれば、FFT を GPU (計算シェーダー。Sdl/GpuCompute) で行う
		bool operator==(const Settings&) const = default;
		Settings Clamped() const; // 範囲の外の値を直したもの
	};
	static inline constexpr double PeakAverageSec = 0.25;
	static inline constexpr double PeakRatio = 1.4;
	static inline constexpr double PeakFloor = 0.05;
	static inline constexpr double PeakMinGapSec = 0.050;

	Settings settings;                // 作ったときの設定
	int columns = 0;
	double secPerColumn = 0;          // 1 列の長さ (秒)
	double firstColumnSec = 0;        // 1 列目の真ん中の時刻 (秒)
	double topHz = MaxHz;             // 一番上の段の上端 (ナイキスト周波数を超えない)
	std::vector<std::uint8_t> level;  // [列 * Rows + 段] (段 0 が一番低い音)。0〜255 (dB)
	std::vector<std::uint8_t> flux;   // [列 * Rows + 段] 立ち上がり (0〜255)
	std::vector<float> strength;      // [列] 立ち上がりの強さ (0〜1)
	std::vector<double> peaks;        // 立ち上がりの目印の時刻 (秒。早い順)
	bool computedOnGpu = false;       // FFT を GPU で行った
	double fftSeconds = 0;            // FFT (と段にまとめる) にかかった時間 (秒)

	bool Empty() const { return columns <= 0; }
	// 段 row (0 が一番低い) の下端の周波数 (Hz)
	double RowHz(double row) const;
	// 周波数 hz の段 (小数。範囲の外も返す)
	double RowOf(double hz) const;
	// 列 column の真ん中の時刻 (秒)
	double ColumnSec(double column) const { return firstColumnSec + column * secPerColumn; }

	// 立ち上がりの目印の見つけ方
	class PeakSettings {
	public:
		double ratio = PeakRatio;          // 前後の平均の何倍を超えたら (感度。小さいほど多く見つける)
		double floor = PeakFloor;          // それに足す下限 (0〜1。強さの最大を 1 として)
		double minGapMs = PeakMinGapSec * 1000; // これより近い山は大きい方だけ (ms)
		bool operator==(const PeakSettings&) const = default;
	};
	// 立ち上がりの強さ (strength) から目印の時刻を見つける (メインスレッドで、設定を変えたときに呼んでも速い)
	std::vector<double> FindPeaks(const PeakSettings& settings) const;

	// samples (rate Hz の 1 チャンネル) から作る。cancel が true になったらやめて空を返す
	static Spectrogram Build(const std::vector<float>& samples, int rate, const Settings& settings, const std::atomic<bool>& cancel);
};

} // namespace tmg
