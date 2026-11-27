#include "Editor/Spectrogram.h"
#include "Sdl/GpuCompute.h"
#include <chrono>
#include <cstdio>
#include <cstdlib>

namespace tmg {

namespace {

constexpr double kPi = 3.14159265358979323846;

// 大きさ n (2 の累乗) の複素数の高速フーリエ変換 (その場で書き換える。基数 2・時間間引き)
class Fft {
public:
	explicit Fft(int n) : n_(n), twiddles_((size_t)n / 2), reversed_((size_t)n) {
		for (int i = 0; i < n / 2; ++i) { twiddles_[(size_t)i] = std::polar(1.0f, (float)(-2 * kPi * i / n)); }
		int bits = 0;
		while ((1 << bits) < n) { ++bits; }
		for (int i = 0; i < n; ++i) {
			int r = 0;
			for (int b = 0; b < bits; ++b) { r |= ((i >> b) & 1) << (bits - 1 - b); }
			reversed_[(size_t)i] = r;
		}
	}

	void Transform(std::vector<std::complex<float>>& data) const {
		for (int i = 0; i < n_; ++i) {
			const int r = reversed_[(size_t)i];
			if (r > i) { std::swap(data[(size_t)i], data[(size_t)r]); }
		}
		for (int size = 2; size <= n_; size *= 2) {
			const int half = size / 2, step = n_ / size;
			for (int start = 0; start < n_; start += size) {
				for (int k = 0; k < half; ++k) {
					const std::complex<float> t = twiddles_[(size_t)(k * step)] * data[(size_t)(start + k + half)];
					const std::complex<float> u = data[(size_t)(start + k)];
					data[(size_t)(start + k)] = u + t;
					data[(size_t)(start + k + half)] = u - t;
				}
			}
		}
	}

private:
	int n_;
	std::vector<std::complex<float>> twiddles_;
	std::vector<int> reversed_;
};

// 段 1 つ分の FFT の本の取り方
class Band {
public:
	int first = 0, last = -1; // [first, last] の平均 (last < first なら position で補間)
	double position = 0;      // 補間する位置 (本の番号。小数)
};

} // namespace

double Spectrogram::RowHz(double row) const {
	return MinHz * std::pow(topHz / MinHz, row / Rows);
}

double Spectrogram::RowOf(double hz) const {
	if (!(hz > 0) || !(topHz > MinHz)) { return 0; }
	return std::log(hz / MinHz) / std::log(topHz / MinHz) * Rows;
}

Spectrogram::Settings Spectrogram::Settings::Clamped() const {
	Settings out = *this;
	out.hop = std::clamp(hop, MinHop, MaxHop);
	out.sharpen = std::clamp(sharpen, 0, MaxSharpen);
	if (std::find(std::begin(FftSizes), std::end(FftSizes), fftSize) == std::end(FftSizes)) { out.fftSize = DefaultFftSize; }
	return out;
}

Spectrogram Spectrogram::Build(const std::vector<float>& samples, int rate, const Settings& requested, const std::atomic<bool>& cancel) {
	Spectrogram s;
	s.settings = requested.Clamped();
	const int FftSize = s.settings.fftSize;
	const int Hop = s.settings.hop;
	if (rate <= 0 || samples.empty()) { return s; }
	s.topHz = (std::min)(MaxHz, rate / 2.0);
	if (s.topHz <= MinHz * 2) { return s; }

	// 列 (FFT 1 回) の数と、まとめる数
	const size_t frames = samples.size() / Hop + 1;
	const size_t group = (frames + MaxColumns - 1) / MaxColumns;
	s.columns = (int)((frames + group - 1) / group);
	s.secPerColumn = (double)Hop * (double)group / rate;
	s.firstColumnSec = (double)Hop * (double)(group - 1) / 2 / rate; // (窓の真ん中を時刻にする。まとめた列はその真ん中)

	// 段ごとの本の範囲
	const double binHz = (double)rate / FftSize;
	std::vector<Band> bands(Rows);
	for (int r = 0; r < Rows; ++r) {
		const double low = s.RowHz(r) / binHz, high = s.RowHz(r + 1) / binHz;
		Band& band = bands[(size_t)r];
		band.first = (int)std::ceil(low);
		band.last = (std::min)((int)std::ceil(high) - 1, FftSize / 2);
		band.position = (low + high) / 2;
	}

	// 窓
	std::vector<float> window(FftSize);
	for (int i = 0; i < FftSize; ++i) { window[(size_t)i] = (float)(0.5 - 0.5 * std::cos(2 * kPi * i / FftSize)); }
	const Fft fft(FftSize);
	std::vector<std::complex<float>> buffer(FftSize);
	std::vector<float> power(FftSize / 2 + 1);
	std::vector<float> db((size_t)s.columns * Rows, -1000.0f);
	constexpr float kTiny = 1e-12f;
	float maxDb = -1000.0f;

	const auto fftStart = std::chrono::steady_clock::now();
	// GPU で求める (使えなければ CPU で。下の式と同じ計算を、計算シェーダー Sdl/shaders/Stft.hlsl で行う)
	bool computed = false;
	if (s.settings.gpu) {
		std::vector<gfx::StftBand> gpuBands((size_t)Rows);
		for (int r = 0; r < Rows; ++r) {
			const Band& band = bands[(size_t)r];
			gpuBands[(size_t)r] = gfx::StftBand{ (float)band.first, (float)band.last, (float)band.position };
		}
		const gfx::GpuResult result = gfx::ComputeStftDb(samples, FftSize, Hop, frames, window, gpuBands,
			[&](size_t first, size_t count, std::span<const float> values) {
				if (cancel) { return false; }
				for (size_t k = 0; k < count; ++k) {
					float* column = &db[((first + k) / group) * Rows];
					const float* from = &values[k * Rows];
					for (int r = 0; r < Rows; ++r) {
						column[r] = (std::max)(column[r], from[r]);
						maxDb = (std::max)(maxDb, from[r]);
					}
				}
				return true;
			});
		if (result == gfx::GpuResult::Cancelled) { return Spectrogram{}; }
		computed = result == gfx::GpuResult::Done;
		if (!computed) {
			// (途中まで入れていたら、初めから CPU で)
			std::fill(db.begin(), db.end(), -1000.0f);
			maxDb = -1000.0f;
		}
	}
	s.computedOnGpu = computed;
	// 確かめる: TMG_SPECTRUM_CHECK=ファイル なら、GPU で求めたものを CPU でも求めて、いちばん大きい差 (dB) と時間を書き足す
	const char* checkPath = std::getenv("TMG_SPECTRUM_CHECK");
	std::vector<float> gpuDb;
	double gpuSeconds = 0;
	if (computed && checkPath != nullptr) {
		gpuDb = db;
		gpuSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - fftStart).count();
		std::fill(db.begin(), db.end(), -1000.0f);
		maxDb = -1000.0f;
		computed = false;
	}
	const auto cpuStart = std::chrono::steady_clock::now();
	for (size_t f = 0; f < frames && !computed; ++f) {
		if ((f & 255) == 0 && cancel) { return Spectrogram{}; }
		// (ずらす幅が窓より大きいときは、窓の外のサンプルは使わない)
		const auto start = (std::ptrdiff_t)(f * Hop) - FftSize / 2;
		for (int i = 0; i < FftSize; ++i) {
			const std::ptrdiff_t at = start + i;
			const float sample = at >= 0 && at < (std::ptrdiff_t)samples.size() ? samples[(size_t)at] : 0.0f;
			buffer[(size_t)i] = std::complex<float>(sample * window[(size_t)i], 0.0f);
		}
		fft.Transform(buffer);
		for (int i = 0; i <= FftSize / 2; ++i) { power[(size_t)i] = std::norm(buffer[(size_t)i]); }
		float* column = &db[(f / group) * Rows];
		for (int r = 0; r < Rows; ++r) {
			const Band& band = bands[(size_t)r];
			float value = 0;
			if (band.last >= band.first) {
				for (int i = band.first; i <= band.last; ++i) { value += power[(size_t)i]; }
				value /= (float)(band.last - band.first + 1);
			}
			else {
				const int i0 = std::clamp((int)std::floor(band.position), 0, FftSize / 2);
				const int i1 = (std::min)(i0 + 1, FftSize / 2);
				const auto t = (float)(band.position - i0);
				value = power[(size_t)i0] * (1 - t) + power[(size_t)i1] * t;
			}
			const float level = 10.0f * std::log10(value + kTiny);
			column[r] = (std::max)(column[r], level);
			maxDb = (std::max)(maxDb, level);
		}
	}

	if (!gpuDb.empty()) {
		// (見える範囲 = いちばん大きい値から RangeDb の中の升だけを比べる。それより小さい音は 0 に切るので見えない)
		double maxDiff = 0;
		const float visibleFloor = maxDb - (float)RangeDb;
		for (size_t i = 0; i < db.size(); ++i) {
			if (db[i] > visibleFloor || gpuDb[i] > visibleFloor) { maxDiff = (std::max)(maxDiff, (double)std::abs((std::max)(db[i], visibleFloor) - (std::max)(gpuDb[i], visibleFloor))); }
		}
		const double cpuSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - cpuStart).count();
		if (FILE* file = std::fopen(checkPath, "a")) {
			std::fprintf(file, "spectrum check: fft=%d hop=%d frames=%zu maxDiff=%.4f dB gpu=%.3f s cpu=%.3f s\n", FftSize, Hop, frames, maxDiff, gpuSeconds, cpuSeconds);
			std::fclose(file);
		}
		db = std::move(gpuDb); // (GPU のものを使う)
		maxDb = -1000.0f;
		for (const float value : db) { maxDb = (std::max)(maxDb, value); }
	}
	s.fftSeconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - fftStart).count();

	// くっきりさせる: 段ごとに、時間方向の逆畳み込み (Richardson-Lucy 法)
	if (s.settings.sharpen > 0) {
		// 重み: 列 d 個ずれた窓どうしの重なり (ハン窓の 2 乗の積の和)。列は Hop × まとめた数 ずつ
		const auto step = (long long)Hop * (long long)group;
		const int reach = (int)(std::min)(8LL, (FftSize - 1) / (std::max)(step, 1LL));
		if (reach > 0) {
			std::vector<double> kernel((size_t)reach * 2 + 1, 0.0);
			double total = 0;
			for (int d = -reach; d <= reach; ++d) {
				double sum = 0;
				for (int n = 0; n < FftSize; ++n) {
					const long long m = n + d * step;
					if (m < 0 || m >= FftSize) { continue; }
					const double a = window[(size_t)n], b = window[(size_t)m];
					sum += a * a * b * b;
				}
				kernel[(size_t)(d + reach)] = sum;
				total += sum;
			}
			for (double& w : kernel) { w /= total; }
			const auto columns = (size_t)s.columns;
			std::vector<double> observed(columns), estimate(columns), blurred(columns), ratio(columns);
			auto convolve = [&](const std::vector<double>& in, std::vector<double>& out) {
				for (size_t c = 0; c < columns; ++c) {
					double sum = 0, weight = 0;
					for (int d = -reach; d <= reach; ++d) {
						const long long at = (long long)c + d;
						if (at < 0 || at >= (long long)columns) { continue; }
						sum += in[(size_t)at] * kernel[(size_t)(d + reach)];
						weight += kernel[(size_t)(d + reach)];
					}
					out[c] = weight > 0 ? sum / weight : in[c];
				}
			};
			for (int r = 0; r < Rows; ++r) {
				if (cancel) { return Spectrogram{}; }
				for (size_t c = 0; c < columns; ++c) {
					observed[c] = std::pow(10.0, db[c * Rows + (size_t)r] / 10.0) + 1e-12;
					estimate[c] = observed[c];
				}
				for (int k = 0; k < s.settings.sharpen; ++k) {
					convolve(estimate, blurred);
					for (size_t c = 0; c < columns; ++c) { ratio[c] = observed[c] / (std::max)(blurred[c], 1e-15); }
					convolve(ratio, blurred); // (重みは左右対称なので、裏返しても同じ)
					for (size_t c = 0; c < columns; ++c) { estimate[c] *= blurred[c]; }
				}
				for (size_t c = 0; c < columns; ++c) { db[c * Rows + (size_t)r] = (float)(10.0 * std::log10(estimate[c] + 1e-12)); }
			}
			maxDb = -1000.0f;
			for (const float value : db) { maxDb = (std::max)(maxDb, value); }
		}
	}

	// 0〜255 にする
	const size_t cells = db.size();
	s.level.resize(cells);
	const double floorDb = maxDb - RangeDb;
	for (size_t i = 0; i < cells; ++i) {
		s.level[i] = (std::uint8_t)std::clamp((db[i] - floorDb) / RangeDb * 255.0, 0.0, 255.0);
	}
	if (cancel) { return Spectrogram{}; }

	// 立ち上がり (段ごとの流束) と強さ
	// 聴こえ方に合わせるときは、A 特性の重みを足した dB で、20ms 前の列と比べ、大きい音に隠れる段は数えない
	const bool perceptual = s.settings.perceptual;
	std::vector<float> weight((size_t)Rows, 0.0f);
	if (perceptual) {
		for (int r = 0; r < Rows; ++r) {
			const double f = std::sqrt(s.RowHz(r) * s.RowHz(r + 1)); // (段の真ん中の周波数)
			const double f2 = f * f;
			const double ra = 12194.0 * 12194.0 * f2 * f2 / ((f2 + 20.6 * 20.6) * std::sqrt((f2 + 107.7 * 107.7) * (f2 + 737.9 * 737.9)) * (f2 + 12194.0 * 12194.0));
			weight[(size_t)r] = (float)(20 * std::log10((std::max)(ra, 1e-12)) + 2.0);
		}
	}
	const int lag = perceptual ? (std::max)(1, (int)std::lround(0.020 / s.secPerColumn)) : 1;
	constexpr double kMaskDb = 50; // (聴こえ方に合わせるとき: 列で一番大きい段よりこれだけ小さい段は数えない)
	s.flux.assign(cells, 0);
	s.strength.assign((size_t)s.columns, 0.0f);
	float maxStrength = 0;
	for (int c = lag; c < s.columns; ++c) {
		const float* now = &db[(size_t)c * Rows];
		const float* before = &db[(size_t)(c - lag) * Rows];
		double loudest = -1e9;
		if (perceptual) {
			for (int r = 0; r < Rows; ++r) { loudest = (std::max)(loudest, (double)now[r] + weight[(size_t)r]); }
		}
		double sum = 0;
		for (int r = 0; r < Rows; ++r) {
			float previous = before[r];
			if (r > 0) { previous = (std::max)(previous, before[r - 1]); }
			if (r + 1 < Rows) { previous = (std::max)(previous, before[r + 1]); }
			// (とても小さい音の揺れは数えない。聴こえ方に合わせるときは、大きい音に隠れる段も)
			const bool masked = perceptual && (double)now[r] + weight[(size_t)r] < loudest - kMaskDb;
			double rise = masked || now[r] < floorDb ? 0.0 : (std::max)(0.0, (double)now[r] - (std::max)((double)previous, floorDb));
			if (perceptual) { rise *= std::pow(10.0, weight[(size_t)r] / 20.0); } // (耳の感度で重み付け)
			s.flux[(size_t)c * Rows + r] = (std::uint8_t)std::clamp(rise / FluxRangeDb * 255.0, 0.0, 255.0);
			sum += rise;
		}
		s.strength[(size_t)c] = (float)(sum / Rows);
		maxStrength = (std::max)(maxStrength, s.strength[(size_t)c]);
	}
	if (maxStrength > 0) {
		for (float& value : s.strength) { value /= maxStrength; }
	}

	// 立ち上がりの目印 (既定の見つけ方)
	s.peaks = s.FindPeaks(PeakSettings{});
	return s;
}

std::vector<double> Spectrogram::FindPeaks(const PeakSettings& settings) const {
	std::vector<double> peaks;
	const size_t count = strength.size();
	if (count < 3 || !(secPerColumn > 0)) { return peaks; }
	std::vector<double> sums(count + 1, 0.0);
	for (size_t c = 0; c < count; ++c) { sums[c + 1] = sums[c] + strength[c]; }
	const auto around = (size_t)(std::max)(1L, std::lround(PeakAverageSec / secPerColumn));
	const double minGap = settings.minGapMs / 1000;
	double lastPeak = -1e9, lastValue = 0;
	for (size_t c = 1; c + 1 < count; ++c) {
		const float value = strength[c];
		if (!(value >= strength[c - 1] && value > strength[c + 1])) { continue; }
		const size_t begin = c > around ? c - around : 0, end = (std::min)(count, c + around + 1);
		const double average = (sums[end] - sums[begin]) / (double)(end - begin);
		if (value <= average * settings.ratio + settings.floor) { continue; }
		const double t = ColumnSec((double)c);
		if (t - lastPeak < minGap) {
			if (value > lastValue) {
				peaks.back() = t;
				lastPeak = t;
				lastValue = value;
			}
			continue;
		}
		peaks.push_back(t);
		lastPeak = t;
		lastValue = value;
	}
	return peaks;
}

} // namespace tmg
