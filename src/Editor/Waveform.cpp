#include "Editor/Waveform.h"
#include "Util/WorkerThread.h"

namespace tmg {

Waveform::~Waveform() { Stop(); }

void Waveform::Stop() {
	cancel_ = true;
	if (worker_.joinable()) { worker_.join(); }
	cancel_ = false;
	done_ = false;
	result_.reset();
}

void Waveform::Load(const std::string& path, const Spectrogram::Settings& requested) {
	const Spectrogram::Settings settings = requested.Clamped();
	if (path == path_ && settings == settings_ && state_ != State::Empty) { return; }
	// 同じ曲を別の設定で作り直す: 読み終えるまで前のものを出しておく
	const bool keep = path == path_ && !path.empty() && (state_ == State::Ready || rebuilding_);
	Stop();
	path_ = path;
	settings_ = settings;
	rebuilding_ = keep;
	if (!keep) { data_.reset(); }
	if (path.empty()) {
		state_ = State::Empty;
		return;
	}
	state_ = keep ? State::Ready : State::Loading;
	worker_ = WorkerThread::Start([this, path, settings, previous = data_] {
		result_ = Build(path, settings, previous, cancel_);
		done_.store(true, std::memory_order_release);
	}, [this](const std::string&) { // (とても長い曲でメモリが足りないときなど: 読めなかったことにする)
		result_.reset();
		done_.store(true, std::memory_order_release);
	});
}

void Waveform::Poll() {
	if (!worker_.joinable() || !done_.load(std::memory_order_acquire)) { return; }
	worker_.join();
	done_ = false;
	if (rebuilding_) {
		rebuilding_ = false;
		if (result_) { data_ = std::move(result_); } // (作り直せなければ前のものを残す)
		result_.reset();
		return;
	}
	data_ = std::move(result_);
	state_ = data_ ? State::Ready : State::Failed;
}

// (ワーカースレッド) 曲を 1 チャンネルにして、最小・最大の段・RMS・立ち上がりを作る。読めなければ nullptr
std::shared_ptr<Waveform::Data> Waveform::Build(const std::string& path, const Spectrogram::Settings& settings, const std::shared_ptr<const Data>& previous, const std::atomic<bool>& cancel) {
	audio::Pcm pcm;
	if (!audio::DecodeMono(path, pcm, &cancel) || pcm.rate <= 0) { return nullptr; }
	auto data = std::make_shared<Data>();
	data->rate = pcm.rate;
	data->frames = pcm.frames;
	const std::vector<float>& samples = pcm.samples;

	// 最小・最大の 1 段目
	{
		const size_t bins = (samples.size() + BinFrames - 1) / BinFrames;
		std::vector<float> lows(bins), highs(bins);
		for (size_t b = 0; b < bins; ++b) {
			const size_t begin = b * BinFrames, end = (std::min)(samples.size(), begin + BinFrames);
			const auto [lo, hi] = std::minmax_element(samples.begin() + (std::ptrdiff_t)begin, samples.begin() + (std::ptrdiff_t)end);
			lows[b] = *lo;
			highs[b] = *hi;
		}
		data->lows.push_back(std::move(lows));
		data->highs.push_back(std::move(highs));
	}
	// 4 つずつまとめた段 (区間が 1 つになるまで)
	while (data->lows.back().size() > 1) {
		if (cancel) { return nullptr; }
		const std::vector<float>& lows = data->lows.back();
		const std::vector<float>& highs = data->highs.back();
		const size_t bins = (lows.size() + 3) / 4;
		std::vector<float> nextLows(bins), nextHighs(bins);
		for (size_t b = 0; b < bins; ++b) {
			const size_t begin = b * 4, end = (std::min)(lows.size(), begin + 4);
			nextLows[b] = *std::min_element(lows.begin() + (std::ptrdiff_t)begin, lows.begin() + (std::ptrdiff_t)end);
			nextHighs[b] = *std::max_element(highs.begin() + (std::ptrdiff_t)begin, highs.begin() + (std::ptrdiff_t)end);
		}
		data->lows.push_back(std::move(nextLows));
		data->highs.push_back(std::move(nextHighs));
	}

	// RMS (二乗の累積和から、窓ごとの平均を求める)
	const auto hop = (size_t)(std::max)(1L, std::lround(RmsHopSec * pcm.rate));
	const auto window = (size_t)(std::max)(1L, std::lround(RmsWindowSec * pcm.rate));
	std::vector<double> squares(samples.size() + 1, 0.0);
	for (size_t i = 0; i < samples.size(); ++i) { squares[i + 1] = squares[i] + (double)samples[i] * samples[i]; }
	if (cancel) { return nullptr; }
	const size_t frames = samples.size() / hop + 1;
	const double hopSec = data->rmsHopSec = (double)hop / pcm.rate;
	const double centerSec = data->rmsCenterSec = (double)window / 2 / pcm.rate; // (窓の真ん中を時刻にする)
	data->rms.resize(frames);
	for (size_t k = 0; k < frames; ++k) {
		const size_t begin = (std::min)(samples.size(), k * hop), end = (std::min)(samples.size(), begin + window);
		const double mean = end > begin ? (squares[end] - squares[begin]) / (double)(end - begin) : 0.0;
		data->rms[k] = (float)std::sqrt(mean);
		data->maxRms = (std::max)(data->maxRms, data->rms[k]);
	}

	// 立ち上がり
	std::vector<double> rise(frames, 0.0);
	for (size_t k = 1; k < frames; ++k) { rise[k] = (std::max)(0.0, (double)data->rms[k] - data->rms[k - 1]); }
	std::vector<double> riseSum(frames + 1, 0.0);
	for (size_t k = 0; k < frames; ++k) { riseSum[k + 1] = riseSum[k] + rise[k]; }
	const auto around = (size_t)std::lround(OnsetAverageSec / RmsHopSec);
	const double floor = OnsetFloor * data->maxRms;
	double lastOnset = -1e9, lastRise = 0;
	for (size_t k = 1; k + 1 < frames; ++k) {
		const size_t begin = k > around ? k - around : 0, end = (std::min)(frames, k + around + 1);
		const double average = (riseSum[end] - riseSum[begin]) / (double)(end - begin);
		if (!(rise[k] > average * OnsetRatio + floor && rise[k] >= rise[k - 1] && rise[k] > rise[k + 1])) { continue; }
		const double t = k * hopSec + centerSec;
		if (t - lastOnset < OnsetMinGapSec) {
			// 近すぎる: 大きい方を残す
			if (rise[k] > lastRise) {
				data->onsets.back() = t;
				lastOnset = t;
				lastRise = rise[k];
			}
			continue;
		}
		data->onsets.push_back(t);
		lastOnset = t;
		lastRise = rise[k];
	}

	// スペクトログラム
	auto spectrum = std::make_shared<Spectrogram>(Spectrogram::Build(samples, pcm.rate, settings, cancel));
	if (cancel) { return nullptr; }
	data->spectrum = std::move(spectrum);

	// BPM の推定用 (既定の作り方。FFT を GPU で行うかだけは、見るほうに合わせる)
	Spectrogram::Settings standard;
	standard.gpu = settings.gpu;
	if (previous && previous->tempoSpectrum && previous->rate == data->rate && previous->frames == data->frames) { data->tempoSpectrum = previous->tempoSpectrum; }
	else {
		const Spectrogram built = settings == standard ? Spectrogram() : Spectrogram::Build(samples, pcm.rate, standard, cancel);
		if (cancel) { return nullptr; }
		const Spectrogram& source = settings == standard ? *data->spectrum : built;
		auto tempo = std::make_shared<Spectrogram>();
		tempo->settings = source.settings;
		tempo->columns = source.columns;
		tempo->secPerColumn = source.secPerColumn;
		tempo->firstColumnSec = source.firstColumnSec;
		tempo->strength = source.strength;
		data->tempoSpectrum = std::move(tempo);
	}
	return data;
}

double Waveform::Duration() const {
	return data_ && data_->rate > 0 ? (double)data_->frames / data_->rate : 0.0;
}

bool Waveform::MinMax(double t0, double t1, float& low, float& high) const {
	if (!data_ || data_->rate <= 0) { return false; }
	const double s0 = t0 * data_->rate, s1 = t1 * data_->rate;
	if (s1 <= 0 || s0 >= (double)data_->frames) { return false; }
	// 区間の長さを超えない一番粗い段
	size_t level = 0;
	double binSize = BinFrames;
	while (level + 1 < data_->lows.size() && binSize * 4 <= s1 - s0) {
		++level;
		binSize *= 4;
	}
	const std::vector<float>& lows = data_->lows[level];
	const std::vector<float>& highs = data_->highs[level];
	const auto first = (size_t)std::clamp(std::floor(s0 / binSize), 0.0, (double)lows.size() - 1);
	const auto last = (size_t)std::clamp(std::ceil(s1 / binSize), (double)first + 1, (double)lows.size());
	low = *std::min_element(lows.begin() + (std::ptrdiff_t)first, lows.begin() + (std::ptrdiff_t)last);
	high = *std::max_element(highs.begin() + (std::ptrdiff_t)first, highs.begin() + (std::ptrdiff_t)last);
	return true;
}

float Waveform::Rms(double t) const {
	if (!data_ || data_->rms.empty() || !(t >= 0)) { return 0; }
	// (前後の値の間を直線で補う: 拡大したときに段にならない)
	const double at = (std::max)(0.0, (t - data_->rmsCenterSec) / data_->rmsHopSec);
	const auto k = (size_t)at;
	if (k + 1 >= data_->rms.size()) { return k < data_->rms.size() ? data_->rms[k] : 0.0f; }
	const auto f = (float)(at - (double)k);
	return data_->rms[k] + (data_->rms[k + 1] - data_->rms[k]) * f;
}

float Waveform::MaxRms() const { return data_ ? data_->maxRms : 0.0f; }

std::shared_ptr<const Spectrogram> Waveform::Spectrum() const {
	return data_ ? data_->spectrum : nullptr;
}

std::shared_ptr<const Spectrogram> Waveform::TempoSpectrum() const {
	return data_ ? data_->tempoSpectrum : nullptr;
}

const std::vector<double>& Waveform::Onsets() const {
	static const std::vector<double> none;
	return data_ ? data_->onsets : none;
}

} // namespace tmg
