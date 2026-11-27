#pragma once
// GPU の計算シェーダーで行う計算 (譜面エディターのスペクトログラム)。ゲームと同じ GPU のデバイスを使う。
// どのスレッドから呼んでもよい (呼んだスレッドでコマンドを積んで、終わるまで待つ。同時には 1 つずつ)
#include <cstddef>
#include <functional>
#include <span>

namespace tmg::gfx {

// 段 (周波数の帯) 1 つ: FFT の本の範囲 [first, last] (last < first なら、position の位置で前後の本から補う)
class StftBand {
public:
	float first = 0;
	float last = -1;
	float position = 0;
};

enum class GpuResult { Done, Cancelled, Unavailable };

// 窓をかけた FFT の、段ごとの力の平均の dB (10 log10(力 + 1e-12)) を GPU で求める。
// 列 f の窓の頭は、サンプルの f × hop − fftSize / 2 (範囲の外は 0)。fftSize は 2 の累乗で 4096 まで。
// frames 列を、まとまりごとに consume(最初の列, 列の数, dB [列 × 段の数]) に渡す (false を返すと、やめて Cancelled)。
// GPU で計算できない (デバイスが無い・シェーダーを作れない・失敗した) ときは Unavailable (途中まで consume に渡していることがある)
GpuResult ComputeStftDb(std::span<const float> samples, int fftSize, int hop, std::size_t frames, std::span<const float> window,
	std::span<const StftBand> bands, const std::function<bool(std::size_t firstFrame, std::size_t count, std::span<const float> db)>& consume);

} // namespace tmg::gfx
