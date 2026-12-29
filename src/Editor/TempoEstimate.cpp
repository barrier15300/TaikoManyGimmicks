#include "Editor/TempoEstimate.h"
#include "Editor/Spectrogram.h"
#include "Editor/TempoModel.h"
#include "Util/Localization.h"

#include <algorithm>
#include <climits>
#include <cmath>

namespace tmg {

namespace {

constexpr TempoEstimate::NoteValue kNoteValues[] = {
	{ TrKey("1 小節"), 4.0, 0.8 },
	{ TrKey("2 分"), 2.0, 0.9 },
	{ TrKey("付点 4 分"), 1.5, 0.7 },
	{ TrKey("4 分"), 1.0, 1.0 },
	{ TrKey("付点 8 分"), 0.75, 0.7 },
	{ TrKey("8 分"), 0.5, 1.0 },
	{ TrKey("3 連符 (12 分)"), 1.0 / 3, 0.6 },
	{ TrKey("16 分"), 0.25, 1.0 },
	{ TrKey("6 連符 (24 分)"), 1.0 / 6, 0.5 },
	{ TrKey("32 分"), 0.125, 0.4 },
};
static_assert(std::size(kNoteValues) == TempoEstimate::NoteValueCount);

// 音の頭 (手がかりの山)。時刻は列 (小数)
class Peak {
public:
	double at = 0;
	double weight = 0;
};

// 窓 [from, to) の音の頭: 窓の手がかりの平均の PeakRatio 倍より大きい山 (前後の列から放物線で、列より細かい時刻)
std::vector<Peak> FindPeaks(const std::vector<float>& cue, int from, int to) {
	std::vector<Peak> peaks;
	double mean = 0;
	for (int k = from; k < to; ++k) { mean += cue[(size_t)k]; }
	mean /= (std::max)(1, to - from);
	for (int k = (std::max)(from, 1); k + 1 < to; ++k) {
		const double a = cue[(size_t)k - 1], b = cue[(size_t)k], c = cue[(size_t)k + 1];
		if (!(b > mean * TempoEstimate::PeakRatio) || b < a || b <= c) { continue; }
		const double denominator = a - 2 * b + c;
		const double shift = std::abs(denominator) > 1e-12 ? std::clamp(0.5 * (a - c) / denominator, -0.5, 0.5) : 0.0;
		peaks.push_back(Peak{ k + shift, b });
	}
	return peaks;
}

// 1 拍の長さ period を詰める: 音の頭を 16 分のマス目に当てはめ、重み付きの最小二乗でマス目の間隔を決め直す。山が足りなければ period のまま
double Refine(const std::vector<Peak>& peaks, double period) {
	if (peaks.size() < 4) { return period; }
	// (基準: 一番大きい山)
	const Peak anchor = *std::max_element(peaks.begin(), peaks.end(), [](const Peak& x, const Peak& y) { return x.weight < y.weight; });
	double step = period / 4;
	for (int round = 0; round < 2; ++round) {
		// 山を一番近いマス目に割り当て (離れすぎた山は使わない)、時刻 = 切片 + 番号 × 間隔 を重み付きの最小二乗で
		double sw = 0, sn = 0, st = 0, snn = 0, snt = 0;
		long long lowIndex = LLONG_MAX, highIndex = LLONG_MIN;
		for (const Peak& p : peaks) {
			const double index = std::round((p.at - anchor.at) / step);
			if (std::abs(p.at - anchor.at - index * step) > step / 4) { continue; }
			sw += p.weight;
			sn += p.weight * index;
			st += p.weight * p.at;
			snn += p.weight * index * index;
			snt += p.weight * index * p.at;
			lowIndex = (std::min)(lowIndex, (long long)index);
			highIndex = (std::max)(highIndex, (long long)index);
		}
		const double denominator = sw * snn - sn * sn;
		if (highIndex - lowIndex < 8 || !(std::abs(denominator) > 1e-12)) { return period; } // (2 拍分より短い)
		const double slope = (sw * snt - sn * st) / denominator;
		if (!(slope > step * 0.9 && slope < step * 1.1)) { return period; }
		step = slope;
	}
	return step * 4;
}

// 音符の長さの聞き分け: 隣どうしの音の頭の間隔を、1 拍 period 列で割って音符の長さに当てはめる (TempoEstimate の説明)
void ClassifyIntervals(const std::vector<Peak>& peaks, double period, TempoEstimate::Candidate& candidate) {
	double total = 0, explained = 0;
	candidate.shares.fill(0.0f);
	candidate.intervals = 0;
	for (size_t i = 0; i + 1 < peaks.size(); ++i) {
		const double beats = (peaks[i + 1].at - peaks[i].at) / period;
		if (!(beats > 0) || beats > TempoEstimate::MaxNoteBeats) { continue; } // (音の切れ目)
		const double weight = (std::min)(peaks[i].weight, peaks[i + 1].weight);
		total += weight;
		++candidate.intervals;
		int best = -1;
		double bestError = 0;
		for (int v = 0; v < TempoEstimate::NoteValueCount; ++v) {
			const double length = kNoteValues[v].beats;
			const double error = std::abs(beats - length);
			if (error > (std::max)(length * TempoEstimate::NoteTolerance, TempoEstimate::MinNoteTolerance)) { continue; }
			if (best < 0 || error / length < bestError) {
				best = v;
				bestError = error / length;
			}
		}
		if (best < 0) { continue; } // (どの音符の長さでも説明できない)
		explained += weight * kNoteValues[best].weight;
		candidate.shares[(size_t)best] += (float)weight;
	}
	if (candidate.intervals < 3 || !(total > 0)) {
		// (音の頭が少なくて分からない: 選び方に影響させない)
		candidate.rhythm = 1;
		candidate.shares.fill(0.0f);
		return;
	}
	candidate.rhythm = explained / total;
	for (float& share : candidate.shares) { share = (float)(share / total); }
}

// ノーツに合わせて測った結果 (窓 1 つ分。TempoEstimate の説明)
class NoteFit {
public:
	bool ok = false;
	double bpm = 0;
	int count = 0;      // 窓の中のノーツの数
	double hit = 0;     // 音の頭が見つかった割合
	double offset = 0;  // ずれ (音の頭 − ノーツ) の中央値 (秒)
	int segment = -1;   // 使ったノーツの区間
	int shift = 0;      // 合わせたずらし (列。次の窓は、同じ区間ならここから探す)
};

// 列 at の前後 reach 列の中で、at に一番近い手がかりの山 (前後の列より大きく、floor より大きいもの。放物線で列より細かく)。無ければ false
bool NearestPeak(const std::vector<float>& cue, double at, double reach, double floor, Peak& peak) {
	const int columns = (int)cue.size();
	const int low = (std::max)(1, (int)std::ceil(at - reach)), high = (std::min)(columns - 2, (int)std::floor(at + reach));
	int best = -1;
	for (int k = low; k <= high; ++k) {
		const float v = cue[(size_t)k];
		if (!(v > floor) || v < cue[(size_t)k - 1] || v <= cue[(size_t)k + 1]) { continue; }
		if (best < 0 || std::abs(k - at) < std::abs(best - at)) { best = k; }
	}
	if (best < 0) { return false; }
	const double a = cue[(size_t)best - 1], b = cue[(size_t)best], c = cue[(size_t)best + 1];
	const double denominator = a - 2 * b + c;
	const double shift = std::abs(denominator) > 1e-12 ? std::clamp(0.5 * (a - c) / denominator, -0.5, 0.5) : 0.0;
	peak = Peak{ best + shift, b };
	return true;
}

// 窓 [from, to) (列) の中のノーツに合わせて、BPM を測る (TempoEstimate の説明)。列 k の時刻は firstSec + k × secPerColumn。
// previous: 前に測れた窓の結果 (同じ区間なら、そのずらしの近くから探す)
NoteFit FitNotes(const std::vector<float>& cue, const std::vector<float>& spread, std::span<const TempoEstimate::NoteAnchor> notes,
	int from, int to, double centerSec, double firstSec, double secPerColumn, const NoteFit& previous) {
	NoteFit result;
	if (notes.empty()) { return result; }
	// (窓の真ん中の区間 (真ん中より前の最後のノーツの区間。無ければ最初のノーツの区間) のノーツだけ。
	//  一番近いノーツにすると、区間の間の休み・連打の真ん中で次の区間に切り替わり、段が早く出る)
	auto middle = std::upper_bound(notes.begin(), notes.end(), centerSec, [](double t, const TempoEstimate::NoteAnchor& n) { return t < n.time; });
	if (middle != notes.begin()) { --middle; }
	std::vector<TempoEstimate::NoteAnchor> own;
	for (const TempoEstimate::NoteAnchor& n : notes) {
		if (n.segment == middle->segment) { own.push_back(n); }
	}
	notes = own;
	result.segment = middle->segment;
	result.count = (int)notes.size();
	if (result.count < TempoEstimate::MinAnchorNotes) { return result; }
	const TempoEstimate::NoteAnchor& first = notes.front();
	const TempoEstimate::NoteAnchor& last = notes.back();
	if (!(last.beat - first.beat >= TempoEstimate::MinAnchorBeats) || !(last.time > first.time)) { return result; }
	const double beatSec = (last.time - first.time) / (last.beat - first.beat); // (譜面の 1 拍の長さ。秒)
	const double centerColumn = (centerSec - firstSec) / secPerColumn;
	const int columns = (int)cue.size();
	std::vector<double> offsets(notes.size()); // (窓の真ん中からの譜面の時刻 (列))
	for (size_t i = 0; i < notes.size(); ++i) { offsets[i] = (notes[i].time - centerSec) / secPerColumn; }

	// 合わせ方 (伸び縮み・ずらし (列)) を探す: ノーツの上の手がかりの和が一番大きいところ (ずらしが around に近いほうを少し好む)
	class Alignment {
	public:
		double stretch = 1;
		int shift = 0;
	};
	auto align = [&](int around, int maxShift) {
		Alignment best;
		double bestScore = -1;
		auto search = [&](double low, double high, double step, int shiftLow, int shiftHigh) {
			for (double stretch = low; stretch <= high + 1e-9; stretch += step) {
				for (int shift = shiftLow; shift <= shiftHigh; ++shift) {
					double sum = 0;
					for (const double offset : offsets) {
						const long long k = std::llround(centerColumn + stretch * offset + shift);
						if (k >= 0 && k < columns) { sum += spread[(size_t)k]; }
					}
					const double away = (double)(shift - around) / maxShift;
					sum *= 1 - 0.2 * away * away;
					if (sum > bestScore) {
						bestScore = sum;
						best = Alignment{ stretch, shift };
					}
				}
			}
		};
		search(1 - TempoEstimate::AnchorStretch, 1 + TempoEstimate::AnchorStretch, 0.005, around - maxShift, around + maxShift);
		const Alignment coarse = best;
		search(coarse.stretch - 0.005, coarse.stretch + 0.005, 0.001, (std::max)(around - maxShift, coarse.shift - 2), (std::min)(around + maxShift, coarse.shift + 2));
		return best;
	};
	// ノーツごとの音の頭: 合わせた位置の前後 (AnchorTolerance と 1/8 拍の小さい方) の、一番近い山 (窓の手がかりの平均より大きいもの)
	double floor = 0;
	for (int k = from; k < to; ++k) { floor += cue[(size_t)k]; }
	floor /= (std::max)(1, to - from);
	const double reach = (std::min)(TempoEstimate::AnchorTolerance, beatSec / 8) / secPerColumn;
	class Match {
	public:
		double beat = 0, at = 0, weight = 0, chart = 0; // (拍の位置 (最初のノーツから)・音の頭 (列)・重み・ノーツの譜面の時刻 (列))
	};
	std::vector<Match> matches;
	auto match = [&](const Alignment& a) {
		result.shift = a.shift;
		matches.clear();
		for (size_t i = 0; i < notes.size(); ++i) {
			Peak peak;
			if (NearestPeak(cue, centerColumn + a.stretch * offsets[i] + a.shift, reach, floor, peak)) {
				matches.push_back(Match{ notes[i].beat - first.beat, peak.at, peak.weight, centerColumn + offsets[i] });
			}
		}
		return (double)matches.size() / notes.size();
	};
	// (譜面はおおよそ合っているはずなので、ずらしは ±2 × AnchorTolerance で探す。前の窓が同じ区間で測れていれば、そのずらしの前後を探す:
	//  譜面の BPM が少しずれていて、ノーツが音から少しずつ離れていくところをたどる。音の頭が足りなければ、半拍まで広げる)
	const int around = previous.ok && previous.segment == result.segment ? previous.shift : 0;
	const int nearShift = (std::max)(1, (int)std::ceil(2 * TempoEstimate::AnchorTolerance / secPerColumn));
	const int farShift = (int)std::ceil(beatSec / 2 / secPerColumn);
	if (match(align(around, nearShift)) < TempoEstimate::MinAnchorHit && farShift > nearShift) { match(align(around, farShift)); }

	// 時刻 = 切片 + 拍の位置 × 1 拍の長さ を、山の大きさで重みを付けた最小二乗で (ずれの大きいものを除いて、もう一度)
	double intercept = 0, slope = 0; // (列)
	auto fit = [&] {
		double sw = 0, sb = 0, sa = 0, sbb = 0, sba = 0;
		for (const Match& m : matches) {
			sw += m.weight;
			sb += m.weight * m.beat;
			sa += m.weight * m.at;
			sbb += m.weight * m.beat * m.beat;
			sba += m.weight * m.beat * m.at;
		}
		const double denominator = sw * sbb - sb * sb;
		if (!(std::abs(denominator) > 1e-12)) { return false; }
		slope = (sw * sba - sb * sa) / denominator;
		intercept = (sa - slope * sb) / sw;
		return true;
	};
	if (matches.size() < 2 || !fit()) { return result; }
	{
		double sw = 0, se = 0;
		for (const Match& m : matches) {
			const double error = m.at - intercept - slope * m.beat;
			sw += m.weight;
			se += m.weight * error * error;
		}
		const double limit = (std::max)(3 * std::sqrt(se / sw), 1.0);
		std::erase_if(matches, [&](const Match& m) { return std::abs(m.at - intercept - slope * m.beat) > limit; });
		if (matches.size() < 2 || !fit()) { return result; }
	}
	result.hit = (double)matches.size() / notes.size();
	double lowBeat = matches.front().beat, highBeat = lowBeat, lowAt = matches.front().at, highAt = lowAt;
	std::vector<double> errors;
	for (const Match& m : matches) {
		lowBeat = (std::min)(lowBeat, m.beat);
		highBeat = (std::max)(highBeat, m.beat);
		lowAt = (std::min)(lowAt, m.at);
		highAt = (std::max)(highAt, m.at);
		errors.push_back((m.at - m.chart) * secPerColumn);
	}
	std::nth_element(errors.begin(), errors.begin() + errors.size() / 2, errors.end());
	result.offset = errors[errors.size() / 2];
	const double measured = slope * secPerColumn; // (1 拍の長さ。秒)
	result.bpm = measured > 0 ? 60 / measured : 0.0;
	result.ok = result.hit >= TempoEstimate::MinAnchorHit && highBeat - lowBeat >= TempoEstimate::MinAnchorBeats &&
		(highAt - lowAt) * secPerColumn >= TempoEstimate::MinAnchorSpanSec &&
		measured > beatSec * (1 - 2 * TempoEstimate::AnchorStretch) && measured < beatSec * (1 + 2 * TempoEstimate::AnchorStretch);
	return result;
}

// 学習したモデルの点: 特徴を学習の平均・幅でならして、重みを掛けて足す
// (特徴の順と式は、tools/TrainTempoModel.py の features_of と同じにする)
double ModelScore(const TempoEstimate::Candidate& c) {
	const double octave = std::log2(c.bpm / TempoModel::OctaveCenter);
	const double head[] = {
		std::log((std::max)(c.correlation, 1e-4)),
		std::log((std::max)(c.beatFit, 1e-4)),
		std::log((std::max)(c.sixteenthFit, 1e-4)),
		std::log(std::clamp(c.contrast, 1e-4, 100.0)),
		c.rhythm,
		c.rejected ? 1.0 : 0.0,
		octave,
		octave * octave,
		std::log(c.intervals + 1.0),
	};
	constexpr int headCount = (int)std::size(head);
	static_assert(headCount + TempoEstimate::NoteValueCount == TempoModel::FeatureCount);
	double score = 0;
	for (int i = 0; i < TempoModel::FeatureCount; ++i) {
		const double x = i < headCount ? head[i] : (double)c.shares[(size_t)(i - headCount)];
		score += TempoModel::Weight[i] * (x - TempoModel::Mean[i]) / TempoModel::Scale[i];
	}
	return score;
}

// 逆畳み込み (TempoEstimate の説明): 点ごとの sharp を決める。slots: 点ごとの窓の番号 (窓の間隔ごと)。half・step: 窓の半分の長さ・窓の間隔 (列)。
// secPerColumn: 列の秒数。energyOf: 窓の番号 → その間隔の受け持ちの音の強さ (手がかりの 2 乗の和。窓の中では音の大きいところほど見当に効くので、核に掛ける)
void Sharpen(std::vector<TempoEstimate::Point>& points, const std::vector<int>& slots, int half, int step, double secPerColumn, const std::function<double(int)>& energyOf) {
	for (TempoEstimate::Point& p : points) { p.sharp = p.bpm; }
	if (points.size() < 3 || half <= 0 || step <= 0) { return; }
	// 箱: 窓 [−half, half) が、間隔 j の受け持ち [j·step − step/2, j·step + step/2) を覆う割合
	const int reach = half / step + 1;
	const int width = 2 * reach + 1;
	std::vector<double> box((size_t)width);
	for (int j = -reach; j <= reach; ++j) {
		const double from = (std::max)(-(double)half, j * step - step / 2.0), to = (std::min)((double)half, j * step + step / 2.0);
		box[(size_t)(j + reach)] = (std::max)(0.0, to - from) / (2.0 * half);
	}
	// 求めるもの x: 最初の点の reach 前から、最後の点の reach 後まで (端の窓が覆う分)。見当 y (log2 BPM) と重み (確からしさ。点の無いところは 0)
	const int first = slots.front() - reach;
	const int count = slots.back() - first + reach + 1;
	// (倍・半分の取り違えで段ができないように、見当のオクターブを前の点にそろえてから解き、終わったら戻す。位相の展開と同じ)
	std::vector<double> y((size_t)count, 0.0), weight((size_t)count, 0.0);
	std::vector<int> octaves(points.size(), 0);
	double previous = std::log2(points.front().bpm);
	for (size_t i = 0; i < points.size(); ++i) {
		const double value = std::log2(points[i].bpm);
		octaves[i] = std::clamp((int)std::lround(previous - value), -3, 3);
		previous = value + octaves[i];
		y[(size_t)(slots[i] - first)] = previous;
		weight[(size_t)(slots[i] - first)] = std::clamp((double)points[i].confidence, 0.05, 1.0);
	}
	// 行 (見当のある範囲の窓) ごとの核: 箱 × 受け持ちの音の強さ (和を 1 に)
	const int rowFrom = reach, rowTo = count - reach;
	std::vector<double> energy((size_t)count);
	for (int c = 0; c < count; ++c) { energy[(size_t)c] = energyOf(first + c); }
	std::vector<double> kernel((size_t)count * (size_t)width, 0.0);
	auto tap = [&](int r, int k) -> double& { return kernel[(size_t)r * (size_t)width + (size_t)k]; };
	for (int r = rowFrom; r < rowTo; ++r) {
		double sum = 0;
		for (int k = 0; k < width; ++k) { sum += box[(size_t)k] * energy[(size_t)(r - reach + k)]; }
		if (!(sum > 0)) {
			weight[(size_t)r] = 0; // (音の無い窓)
			continue;
		}
		for (int k = 0; k < width; ++k) { tap(r, k) = box[(size_t)k] * energy[(size_t)(r - reach + k)] / sum; }
	}
	auto convolve = [&](const std::vector<double>& x, std::vector<double>& out) {
		for (int r = rowFrom; r < rowTo; ++r) {
			double sum = 0;
			for (int k = 0; k < width; ++k) { sum += tap(r, k) * x[(size_t)(r - reach + k)]; }
			out[(size_t)r] = sum;
		}
	};
	// A = KᵀK + DᵀD (K: 畳み込み、D: 隣どうしの差) を、帯のコレスキー分解 A = L Lᵀ に (lower(i, k) = L(i, i − k))
	const int band = 2 * reach;
	std::vector<double> factor((size_t)count * (size_t)(band + 1), 0.0);
	auto lower = [&](int i, int k) -> double& { return factor[(size_t)i * (size_t)(band + 1) + (size_t)k]; };
	for (int r = rowFrom; r < rowTo; ++r) {
		for (int a = 0; a < width; ++a) {
			for (int b = 0; b <= a; ++b) { lower(r - reach + a, a - b) += tap(r, a) * tap(r, b); }
		}
	}
	for (int j = 0; j + 1 < count; ++j) {
		lower(j, 0) += 1;
		lower(j + 1, 0) += 1;
		lower(j + 1, 1) -= 1;
	}
	for (int i = 0; i < count; ++i) {
		const int start = (std::max)(0, i - band);
		for (int j = start; j <= i; ++j) {
			double sum = lower(i, i - j);
			for (int m = start; m < j; ++m) { sum -= lower(i, i - m) * lower(j, j - m); }
			if (j < i) { lower(i, i - j) = sum / lower(j, 0); }
			else { lower(i, 0) = std::sqrt((std::max)(sum, 1e-12)); }
		}
	}
	auto solve = [&](std::vector<double>& b) { // (A x = b を解いて b を x に)
		for (int i = 0; i < count; ++i) {
			double sum = b[(size_t)i];
			for (int m = (std::max)(0, i - band); m < i; ++m) { sum -= lower(i, i - m) * b[(size_t)m]; }
			b[(size_t)i] = sum / lower(i, 0);
		}
		for (int i = count - 1; i >= 0; --i) {
			double sum = b[(size_t)i];
			for (int m = i + 1; m <= (std::min)(count - 1, i + band); ++m) { sum -= lower(m, m - i) * b[(size_t)m]; }
			b[(size_t)i] = sum / lower(i, 0);
		}
	};
	auto shrink = [](double value, double threshold) { return value > threshold ? value - threshold : value < -threshold ? value + threshold : 0.0; };
	// ADMM: z = Kx − y (絶対値の項)、e = Dx (全変動の項) に分け、x・z・e と、その乗数 u・v を交互に更新する
	// (x の初めは見当。点の無いところは前の点 (最初は最初の点) の値)
	std::vector<double> x((size_t)count), kx((size_t)count, 0.0), z((size_t)count, 0.0), u((size_t)count, 0.0), rhs((size_t)count);
	std::vector<double> e((size_t)count - 1, 0.0), v((size_t)count - 1, 0.0);
	double carry = y[(size_t)(slots.front() - first)];
	for (int i = 0; i < count; ++i) {
		if (weight[(size_t)i] > 0) { carry = y[(size_t)i]; }
		x[(size_t)i] = carry;
	}
	constexpr double rho = 100; // (罰の強さ。変化の重さに合わせたもの)
	const double smoothness = TempoEstimate::SharpenWeight / (step * secPerColumn); // (変化の重さ: 確からしさ × 秒 を、点の数あたりに)
	for (int iteration = 0; iteration < TempoEstimate::SharpenIterations; ++iteration) {
		if (iteration > 0) {
			std::fill(rhs.begin(), rhs.end(), 0.0);
			for (int r = rowFrom; r < rowTo; ++r) {
				const double t = y[(size_t)r] + z[(size_t)r] - u[(size_t)r];
				for (int k = 0; k < width; ++k) { rhs[(size_t)(r - reach + k)] += tap(r, k) * t; }
			}
			for (int j = 0; j + 1 < count; ++j) {
				const double t = e[(size_t)j] - v[(size_t)j];
				rhs[(size_t)j] -= t;
				rhs[(size_t)j + 1] += t;
			}
			solve(rhs);
			x = rhs;
		}
		convolve(x, kx);
		for (int r = rowFrom; r < rowTo; ++r) {
			const double a = kx[(size_t)r] - y[(size_t)r] + u[(size_t)r];
			// (誤差の項の近接写像: 0 の近く (HuberOctaves まで 2 乗) は縮め、その先は一定だけ 0 に寄せる (絶対値))
			const double w = weight[(size_t)r], delta = TempoEstimate::HuberOctaves;
			z[(size_t)r] = std::abs(a) <= delta + w / rho ? a * rho * delta / (rho * delta + w) : a - (a > 0 ? 1 : -1) * w / rho;
			u[(size_t)r] = a - z[(size_t)r];
		}
		for (int j = 0; j + 1 < count; ++j) {
			const double a = x[(size_t)j + 1] - x[(size_t)j] + v[(size_t)j];
			e[(size_t)j] = shrink(a, smoothness / rho);
			v[(size_t)j] = a - e[(size_t)j];
		}
	}
	// 間隔ごとの種類: 0 平ら・1 段・2 坂 (変化 (ChangeOctaves より大きい差) が 3 つ以上続くもの。なだらかな変化)。
	// 2 つ続く変化は、1 つの段が 2 つの間隔にまたがったものとして、真ん中の受け持ちを近い方の側に寄せ、1 つの段にする
	const int intervals = count - 1;
	std::vector<char> kind((size_t)intervals, 0);
	for (int j = 0; j < intervals; ++j) { kind[(size_t)j] = std::abs(e[(size_t)j]) > TempoEstimate::ChangeOctaves ? 1 : 0; }
	for (int j = 0; j < intervals;) {
		if (!kind[(size_t)j]) {
			++j;
			continue;
		}
		int last = j;
		while (last + 1 < intervals && kind[(size_t)last + 1]) { ++last; }
		if ((last - j + 1) * step * secPerColumn >= TempoEstimate::StepMergeSec) { std::fill(kind.begin() + j, kind.begin() + last + 1, (char)2); }
		else if (last > j) {
			// (間の点を、近い方の側に寄せる: 寄せた側との間の間隔を平らに)
			const double before = x[(size_t)j], after = x[(size_t)last + 1];
			for (int c = j + 1; c <= last; ++c) { kind[(size_t)(std::abs(x[(size_t)c] - before) <= std::abs(x[(size_t)c] - after) ? c - 1 : c)] = 0; }
			// (残った段が 1 つになるように: 寄せ方が前後したら、最初に残ったものだけを段に)
			bool kept = false;
			for (int c = j; c <= last; ++c) {
				if (kind[(size_t)c] == 0) { continue; }
				if (kept) { kind[(size_t)c] = 0; }
				kept = true;
			}
		}
		j = last + 1;
	}
	// まとまり: 平らな間隔でつながった受け持ち (区間) と、坂の中の受け持ち (1 つずつ)
	std::vector<int> group((size_t)count, 0);
	std::vector<char> inRamp((size_t)count, 0);
	int groups = 0;
	for (int c = 0; c < count; ++c) {
		inRamp[(size_t)c] = c > 0 && c < intervals && kind[(size_t)c - 1] == 2 && kind[(size_t)c] == 2 ? 1 : 0;
		group[(size_t)c] = c > 0 && kind[(size_t)c - 1] == 0 ? group[(size_t)c - 1] : groups++;
	}
	// まとまりごとの値と戻すオクターブ (坂の中は見当のまま):
	//   区間の値: 区間の中の、窓の中が平らな点 (窓で均した影響の無いもの。無ければ区間の全部の点) の見当の、確からしさで重みを付けた中央値
	//   オクターブ: まとまりの中の点のそろえたオクターブの、確からしさで重みを付けた多数決 (段の変わり目の点が隣の区間に入ったときも、その区間のもので戻す)
	class Group {
	public:
		std::vector<std::pair<double, double>> clean, all; // (見当, 重み)
		std::array<double, 7> votes{};
	};
	std::vector<Group> parts((size_t)groups);
	for (size_t i = 0; i < points.size(); ++i) {
		const int slot = slots[i] - first;
		bool flat = true;
		for (int j = (std::max)(0, slot - reach); j <= (std::min)(intervals - 1, slot + reach - 1) && flat; ++j) { flat = kind[(size_t)j] == 0; }
		Group& part = parts[(size_t)group[(size_t)slot]];
		part.all.emplace_back(y[(size_t)slot], weight[(size_t)slot]);
		if (flat) { part.clean.emplace_back(y[(size_t)slot], weight[(size_t)slot]); }
		part.votes[(size_t)(octaves[i] + 3)] += weight[(size_t)slot];
	}
	auto weightedMedian = [](std::vector<std::pair<double, double>> values) {
		std::sort(values.begin(), values.end());
		double total = 0;
		for (const auto& [value, w] : values) { total += w; }
		double running = 0;
		for (const auto& [value, w] : values) {
			running += w;
			if (running >= total / 2) { return value; }
		}
		return values.back().first;
	};
	// 同じ向きの段が RampGapSec より近くに続くところ (なだらかな変化を段々に分けたもの。窓より細かい段々は分けられない) は、
	// 最初の段から最後の段までを、見当のままにする
	std::vector<char> asEstimated((size_t)count, 0);
	{
		int chainFirst = -1, previousStep = -1;
		bool previousUp = false;
		auto close = [&] {
			if (chainFirst >= 0) { std::fill(asEstimated.begin() + chainFirst + 1, asEstimated.begin() + previousStep + 1, (char)1); }
			chainFirst = -1;
		};
		for (int j = 0; j < intervals; ++j) {
			if (kind[(size_t)j] != 1) { continue; }
			const bool up = x[(size_t)j + 1] > x[(size_t)j];
			if (previousStep >= 0 && up == previousUp && (j - previousStep) * step * secPerColumn < TempoEstimate::RampGapSec) {
				if (chainFirst < 0) { chainFirst = previousStep; }
			}
			else { close(); }
			previousStep = j;
			previousUp = up;
		}
		close();
	}
	// (どの点の値も、その点の窓の中 (前後 reach) の見当 (そろえたもの) の範囲に収める: 曲の端などで行き過ぎないように)
	size_t from = 0, to = 0;
	for (size_t i = 0; i < points.size(); ++i) {
		const int slot = slots[i] - first;
		if (asEstimated[(size_t)slot] || inRamp[(size_t)slot]) { continue; } // (なだらかな変化: sharp = bpm のまま)
		while (slots[from] - first < slot - reach) { ++from; }
		while (to < points.size() && slots[to] - first <= slot + reach) { ++to; }
		double low = y[(size_t)slot], high = low;
		for (size_t k = from; k < to; ++k) {
			low = (std::min)(low, y[(size_t)(slots[k] - first)]);
			high = (std::max)(high, y[(size_t)(slots[k] - first)]);
		}
		const Group& part = parts[(size_t)group[(size_t)slot]];
		const int octave = (int)(std::max_element(part.votes.begin(), part.votes.end()) - part.votes.begin()) - 3;
		const double value = weightedMedian(part.clean.empty() ? part.all : part.clean);
		points[i].sharp = std::exp2(std::clamp(value, low, high) - octave);
	}
}
} // namespace

std::span<const TempoEstimate::NoteValue> TempoEstimate::NoteValues() { return kNoteValues; }

std::optional<TempoEstimate::Drift> TempoEstimate::MeasureDrift(std::span<const Point> points, double from, double to) {
	std::vector<std::pair<double, double>> offsets; // (時刻, ずれ)。時刻の順
	for (const Point& p : points) {
		if (p.fromNotes) { offsets.emplace_back(p.time, (double)p.noteOffset); }
	}
	if (offsets.empty()) { return std::nullopt; }
	// (曲の終わった後に 1 つだけある音符などは、数えない)
	from = (std::max)(from, offsets.front().first - WindowSec / 2);
	to = (std::min)(to, offsets.back().first + WindowSec / 2);
	const double length = to - from;
	if (!(length >= MinDriftSec) || offsets.size() * StepSec < DriftCover * length) { return std::nullopt; }
	const double middle = (from + to) / 2;

	// いちばん多くの点が乗る線: 傾きを、端で DriftNear の半分だけ動く刻みで変え、切片は DriftNear ごとの箱 (隣どうし 2 つで前後 DriftNear) で数える
	const double step = DriftNear / length;
	const int steps = (int)std::ceil(MaxDrift / step);
	const auto [least, most] = std::minmax_element(offsets.begin(), offsets.end(), [](const auto& x, const auto& y) { return x.second < y.second; });
	const double low = least->second - MaxDrift * length, high = most->second + MaxDrift * length; // (線から見たずれの範囲)
	std::vector<int> boxes((size_t)std::ceil((high - low) / DriftNear) + 3);
	int bestCount = 0;
	double slope = 0, center = 0; // (center: middle でのずれ)
	for (int i = -steps; i <= steps; ++i) {
		const double k = i * step;
		std::fill(boxes.begin(), boxes.end(), 0);
		for (const auto& [time, offset] : offsets) { ++boxes[(size_t)std::clamp((offset - k * (time - middle) - low) / DriftNear, 0.0, (double)boxes.size() - 1)]; }
		for (size_t b = 0; b + 1 < boxes.size(); ++b) {
			if (boxes[b] + boxes[b + 1] > bestCount) {
				bestCount = boxes[b] + boxes[b + 1];
				slope = k;
				center = low + (double)(b + 1) * DriftNear;
			}
		}
	}
	// 乗った点だけの最小二乗で当てはめ直す (乗る点が変わるので、何度か)
	std::vector<double> times; // (乗った点の時刻)
	for (int round = 0;; ++round) {
		times.clear();
		double sx = 0, sy = 0, sxx = 0, sxy = 0;
		for (const auto& [time, offset] : offsets) {
			const double x = time - middle;
			if (std::abs(offset - center - slope * x) > DriftNear) { continue; }
			times.push_back(time);
			sx += x;
			sy += offset;
			sxx += x * x;
			sxy += x * offset;
		}
		const double n = (double)times.size(), denominator = n * sxx - sx * sx;
		if (times.size() < 2 || !(denominator > 1e-9)) { return std::nullopt; }
		if (round == 5) { break; }
		slope = (n * sxy - sx * sy) / denominator;
		center = (sy - slope * sx) / n;
	}
	Drift drift;
	drift.fit = (double)times.size() / (double)offsets.size();
	// (広がり: 端の 2% ずつを除いた、乗った点の時刻の幅)
	const size_t trim = times.size() / 50;
	const double spread = times[times.size() - 1 - trim] - times[trim];
	if (drift.fit < DriftFit || spread < DriftSpread * length) { return std::nullopt; }
	drift.slope = slope;
	drift.from = from;
	drift.to = to;
	drift.offsetFrom = center + slope * (from - middle);
	drift.offsetTo = center + slope * (to - middle);
	return drift;
}

TempoEstimate TempoEstimate::Build(const Spectrogram& spectrum, const std::function<double(double)>& guide, std::span<const NoteAnchor> notes, const CandidateSink& sink) {
	TempoEstimate result;
	const int columns = (int)spectrum.strength.size();
	const double spc = spectrum.secPerColumn;
	if (columns <= 0 || !(spc > 0)) { return result; }

	// 拍の手がかり: 強さ − 前後の平均 (0 未満は 0)
	const int smooth = (std::max)(1, (int)std::lround(SmoothSec / spc));
	std::vector<double> prefix((size_t)columns + 1, 0.0);
	for (int i = 0; i < columns; ++i) { prefix[(size_t)i + 1] = prefix[(size_t)i] + spectrum.strength[(size_t)i]; }
	std::vector<float> cue((size_t)columns, 0.0f);
	for (int i = 0; i < columns; ++i) {
		const int a = (std::max)(0, i - smooth), b = (std::min)(columns, i + smooth + 1);
		const double mean = (prefix[(size_t)b] - prefix[(size_t)a]) / (b - a);
		cue[(size_t)i] = (float)(std::max)(0.0, spectrum.strength[(size_t)i] - mean);
	}

	// 前後 1 列の大きい方 (音の頭の時刻のずれを許す。マス目の乗り方を見るのに使う)
	std::vector<float> spread((size_t)columns, 0.0f);
	for (int i = 0; i < columns; ++i) {
		float v = cue[(size_t)i];
		if (i > 0) { v = (std::max)(v, cue[(size_t)i - 1]); }
		if (i + 1 < columns) { v = (std::max)(v, cue[(size_t)i + 1]); }
		spread[(size_t)i] = v;
	}
	// 窓 [from, to) に period 列ごとのマス目を、start 列目から置いたときの、マス目の上の手がかりの平均
	auto gridMean = [&spread](int from, int to, double start, double period) {
		double sum = 0;
		int count = 0;
		for (double x = start; x < to; x += period) {
			if (x < from) { continue; }
			sum += spread[(size_t)(std::min)((int)std::lround(x), to - 1)];
			++count;
		}
		return count > 0 ? sum / count : 0.0;
	};
	// マス目の乗り方: ずらす位置のうち一番乗るところの、マス目の上の平均 ÷ 窓全体の平均 (fit) と、÷ マス目の間 (半分ずらした位置) の平均 (contrast)
	class Fit {
	public:
		double fit = 0, contrast = 0;
	};
	auto alignment = [&gridMean](int from, int to, double period, double mean) {
		Fit fit;
		if (!(mean > 1e-12) || !(period >= 1)) { return fit; }
		double best = -1, bestPhase = 0;
		const int phases = (int)std::ceil(period);
		for (int phase = 0; phase < phases; ++phase) {
			const double value = gridMean(from, to, from + phase, period);
			if (value > best) {
				best = value;
				bestPhase = phase;
			}
		}
		const double between = gridMean(from, to, from + bestPhase + period / 2, period);
		fit.fit = best / mean;
		fit.contrast = between > 1e-12 ? best / between : 100.0;
		return fit;
	};

	// ずらす長さ (列)。端の 1 列ずつは放物線の補間のために余分に見る (目安があれば、窓ごとに目安の前後だけ)
	const int minLag = (std::max)(1, (int)std::floor(60 / MaxBpm / spc));
	const int maxLag = (int)std::ceil(60 / MinBpm / spc);
	const int half = (int)std::lround(WindowSec / 2 / spc);
	const int step = (std::max)(1, (int)std::lround(StepSec / spc));
	std::vector<double> r((size_t)maxLag + 2, 0.0);
	std::vector<Candidate> candidates;
	std::vector<int> slots; // (点ごとの窓の番号。逆畳み込みに使う)
	NoteFit lastNoteFit;    // (前にノーツに合わせて測れた窓)
	// (窓の真ん中: 曲が窓より短ければ、真ん中に 1 つ)
	const int firstCenter = columns > 2 * half ? half : columns / 2;
	const int lastCenter = columns > 2 * half ? columns - half : columns / 2;
	for (int center = firstCenter; center <= lastCenter; center += step) {
		const int from = (std::max)(0, center - half), to = (std::min)(columns, center + half);
		const int length = to - from;
		if (length <= maxLag + 1) { break; }
		double zero = 0;
		for (int k = from; k < to; ++k) { zero += (double)cue[(size_t)k] * cue[(size_t)k]; }
		zero /= length;
		if (!(zero > 1e-12)) { continue; } // (音の頭が無い)
		// 窓全体の平均 (前後 1 列の大きい方で。乗り方の割る数) と、音の頭
		double mean = 0;
		for (int k = from; k < to; ++k) { mean += spread[(size_t)k]; }
		mean /= length;
		const std::vector<Peak> peaks = FindPeaks(cue, from, to);
		// (目安: 前後 GuideRange の BPM の長さだけ。合う候補が無ければ、目安の半分・倍でも探す)
		const double time = spectrum.ColumnSec(center);
		const double guideBpm = guide ? guide(time) : 0.0;
		const bool guided = guideBpm > 0 && std::isfinite(guideBpm);
		Candidate best;
		double factor = 1;
		for (const double scale : { 1.0, 0.5, 2.0 }) {
			if (best.score > 0 || (!guided && scale != 1.0)) { break; }
			const double target = guideBpm * scale;
			const int lagLow = guided ? (std::max)(1, (int)std::floor(60 / (target * GuideRange) / spc)) : minLag;
			const int lagHigh = guided ? (std::min)(length - 2, (int)std::ceil(60 / (target / GuideRange) / spc)) : maxLag;
			if (lagHigh < lagLow) { continue; }
			if ((int)r.size() < lagHigh + 2) { r.resize((size_t)lagHigh + 2, 0.0); }
			for (int lag = lagLow - 1; lag <= lagHigh + 1; ++lag) {
				if (lag < 1) { continue; }
				double sum = 0;
				for (int k = from; k + lag < to; ++k) { sum += (double)cue[(size_t)k] * cue[(size_t)k + lag]; }
				r[(size_t)lag] = sum / (length - lag) / zero;
			}
			// 候補 (自己相関の山) ごとに、マス目への乗り方と音符の長さの聞き分けを見て、乗らないものは捨て、残りから選ぶ
			candidates.clear();
			for (int lag = (std::max)(lagLow, 2); lag <= lagHigh; ++lag) {
				if (r[(size_t)lag] <= 0 || r[(size_t)lag] < r[(size_t)lag - 1] || r[(size_t)lag] < r[(size_t)lag + 1]) { continue; } // (山のところだけ)
				// 放物線で、列より細かく
				const double a = r[(size_t)lag - 1], b = r[(size_t)lag], c = r[(size_t)lag + 1];
				const double denominator = a - 2 * b + c;
				const double shift = std::abs(denominator) > 1e-12 ? std::clamp(0.5 * (a - c) / denominator, -0.5, 0.5) : 0.0;
				Candidate candidate;
				candidate.period = lag + shift;
				candidate.bpm = 60 / (candidate.period * spc);
				if (guided ? (candidate.bpm < target / GuideRange || candidate.bpm > target * GuideRange) : (candidate.bpm < MinBpm || candidate.bpm > MaxBpm)) { continue; }
				candidate.correlation = b;
				const Fit beat = alignment(from, to, candidate.period, mean);
				const Fit sixteenth = alignment(from, to, candidate.period / 4, mean);
				candidate.beatFit = beat.fit;
				candidate.sixteenthFit = sixteenth.fit;
				candidate.contrast = sixteenth.contrast;
				ClassifyIntervals(peaks, candidate.period, candidate);
				const double octaves = guided ? std::log2(candidate.bpm / target) / GuideOctaves : std::log2(candidate.bpm / PreferredBpm) / PriorOctaves;
				candidate.prior = std::exp(-0.5 * octaves * octaves);
				// (リズムが合わない: 1 拍か 16 分のマス目に音の頭が乗らない。16 分のマス目の上が、マス目の間より目立たない)
				candidate.rejected = beat.fit < MinAlignment || sixteenth.fit < MinAlignment || sixteenth.contrast < MinContrast;
				// (選ぶときの点: 目安があれば規則、無ければ学習したモデル (捨てた候補も比べる。点の大小だけを見るので exp で正にする))
				candidate.model = ModelScore(candidate);
				candidate.score = guided ? (candidate.rejected ? 0.0 : b * candidate.prior * candidate.rhythm) : std::exp((std::min)(candidate.model, 500.0));
				candidates.push_back(candidate);
			}
			if (sink) { sink(time, candidates); }
			for (const Candidate& candidate : candidates) {
				if (candidate.score > best.score) {
					best = candidate;
					factor = scale;
				}
			}
		}
		// ノーツに合わせて測る (窓の中のノーツ: 時刻が窓の頭から終わりまでのもの)
		NoteFit noteFit;
		if (!notes.empty()) {
			const double fromSec = spectrum.ColumnSec(from), toSec = spectrum.ColumnSec(to - 1);
			const auto begin = std::lower_bound(notes.begin(), notes.end(), fromSec, [](const NoteAnchor& n, double t) { return n.time < t; });
			const auto end = std::upper_bound(begin, notes.end(), toSec, [](double t, const NoteAnchor& n) { return t < n.time; });
			noteFit = FitNotes(cue, spread, std::span<const NoteAnchor>(begin, end), from, to, time, spectrum.firstColumnSec, spc, lastNoteFit);
			if (noteFit.ok) { lastNoteFit = noteFit; }
		}
		if (!(best.score > 0) && !noteFit.ok) { continue; }
		Point point;
		point.time = time;
		if (best.score > 0) {
			// (2 番目の候補。candidates は、選んだ候補を見つけた目安の倍率のもの)
			const Candidate* second = nullptr;
			for (const Candidate& candidate : candidates) {
				if (candidate.score > 0 && std::abs(candidate.bpm / best.bpm - 1) >= RunnerUpGap && (second == nullptr || candidate.score > second->score)) { second = &candidate; }
			}
			point.runnerUp = second != nullptr ? second->bpm / factor : 0.0;
			// (窓の中の音の頭の時刻で細かく詰める。目安の半分・倍で見つけたら、目安の側にそろえる)
			point.audioBpm = 60 / (Refine(peaks, best.period) * spc) / factor;
			point.bpm = point.audioBpm;
			point.confidence = (float)std::clamp(best.correlation, 0.0, 1.0);
			point.shares = best.shares;
		}
		point.noteCount = noteFit.count;
		point.noteHit = (float)noteFit.hit;
		point.noteOffset = (float)noteFit.offset;
		if (noteFit.ok) {
			point.fromNotes = true;
			point.bpm = noteFit.bpm;
			point.confidence = (float)noteFit.hit;
		}
		result.points.push_back(point);
		slots.push_back((center - firstCenter) / step);
	}

	Sharpen(result.points, slots, half, step, spc, [&](int slot) {
		const int from = firstCenter + slot * step - step / 2;
		double sum = 0;
		for (int k = (std::max)(0, from); k < (std::min)(columns, from + step); ++k) { sum += (double)cue[(size_t)k] * cue[(size_t)k]; }
		return sum;
	});

	if (!notes.empty()) { result.drift = MeasureDrift(result.points, notes.front().time, notes.back().time); }

	// 曲全体: 確からしさで重みを付けた中央値
	if (!result.points.empty()) {
		std::vector<Point> sorted = result.points;
		std::sort(sorted.begin(), sorted.end(), [](const Point& x, const Point& y) { return x.bpm < y.bpm; });
		double total = 0;
		for (const Point& p : sorted) { total += p.confidence; }
		double running = 0;
		for (const Point& p : sorted) {
			running += p.confidence;
			if (running >= total / 2) {
				result.overall = p.bpm;
				break;
			}
		}
	}
	return result;
}

} // namespace tmg
