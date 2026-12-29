#include "Render/NoteCuller.h"
#include "Render/PlayField.h"
#include "Skin/Skin.h"
#include "Util/MathEx.h"

namespace tmg {

// ------------------------------------------------------------
// BucketSet
// ------------------------------------------------------------

bool NoteCuller::BucketSet::Add(double time, double halfWidth, double k, double margin, int note) {
	if (!std::isfinite(time) || !std::isfinite(halfWidth) || !std::isfinite(k) || !std::isfinite(margin) || !(k > 1e-9)) { return false; }
	const int exponent = (int)std::floor(std::log2(k));
	auto it = byExponent.find(exponent);
	if (it == byExponent.end()) {
		Bucket bucket;
		bucket.kLow = std::ldexp(1.0, exponent);
		buckets.push_back(std::move(bucket));
		it = byExponent.emplace(exponent, buckets.size() - 1).first;
	}
	Bucket& bucket = buckets[it->second];
	if (k < bucket.kLow) { bucket.kLow = k; } // (log2 の丸めで下限を割らないように)
	bucket.marginMax = (std::max)(bucket.marginMax, margin);
	bucket.halfWidthMax = (std::max)(bucket.halfWidthMax, halfWidth);
	bucket.list.Add(time, note);
	return true;
}

void NoteCuller::BucketSet::Sort() {
	for (Bucket& bucket : buckets) { bucket.list.Sort(); }
}

void NoteCuller::BucketSet::Collect(double nowTime, double distance, std::vector<int>& out) const {
	for (const Bucket& bucket : buckets) {
		// |時刻差| × k > D + ずれ なら入らない。丸めの誤差を見込んで少し広く取る
		const double reach = (distance + bucket.marginMax + 2) / bucket.kLow * (1 + 1e-6) + bucket.halfWidthMax;
		if (std::isnan(reach)) { continue; } // 判定枠の位置が NaN なら範囲の判定はどれも偽
		const auto [begin, end] = bucket.list.Range(nowTime - reach, nowTime + reach);
		for (size_t k = begin; k < end; ++k) { out.push_back(bucket.list.NoteAt(k)); }
	}
}

// ------------------------------------------------------------
// 値の範囲 (GRADATION)
// ------------------------------------------------------------

// イージングの値の範囲 (Back・Elastic などは 0..1 からはみ出す)。細かく調べたうえで余裕を持たせる
std::pair<double, double> NoteCuller::EaseRange(const GradationEase& ease) {
	if (ease.custom) {
		// (#CURVE の曲線: 曲げる点の範囲。Out の向きなら上下が逆になるので、両方を入れる。InOut・OutIn は、どちらも半分に縮めたもの)
		const auto [lo, hi] = ease.custom->Range();
		return { (std::min)(lo, 1 - hi) - 0.01, (std::max)(hi, 1 - lo) + 0.01 };
	}
	const EaseMode mode = ease.mode;
	const EaseCurve curve = ease.curve;
	const int m = (int)mode;
	const int c = (int)curve;
	if (m < 0 || m >= 4 || c < 0 || c >= 16) { return ComputeEaseRange(mode, curve); }
	auto& cached = easeRanges_[m * 16 + c];
	if (!cached) { cached = ComputeEaseRange(mode, curve); }
	return *cached;
}

std::pair<double, double> NoteCuller::ComputeEaseRange(EaseMode mode, EaseCurve curve) {
	double lo = 0;
	double hi = 1; // 開始前は 0、終わった後は 1 (NoteTimeline::ComputeGradation)
	constexpr int kSamples = 4096;
	for (int i = 0; i <= kSamples; ++i) {
		const double r = Easing::Rate((double)i / kSamples, mode, curve);
		if (!std::isfinite(r)) { return { -std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity() }; }
		lo = (std::min)(lo, r);
		hi = (std::max)(hi, r);
	}
	const double pad = (hi - lo) * 0.05 + 0.01;
	return { lo - pad, hi + pad };
}

NoteCuller::Interval NoteCuller::Interval::Of(double value) { return Interval{ value, value }; }

double NoteCuller::Interval::MinAbs() const {
	if (lo <= 0 && hi >= 0) { return 0; }
	return (std::min)(std::abs(lo), std::abs(hi));
}

double NoteCuller::Interval::MaxAbs() const {
	return (std::max)(std::abs(lo), std::abs(hi));
}

// GRADATION の値の列 values が、イージングの値 rate ∈ [rateLo, rateHi] で取りうる範囲
NoteCuller::Interval NoteCuller::GradationInterval(const std::vector<double>& values, double rateLo, double rateHi) {
	Interval result{ std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity() };
	for (size_t p = 0; p + 1 < values.size(); ++p) {
		const double from = values[p];
		const double to = values[p + 1];
		for (double rate : { rateLo, rateHi }) {
			const double v = from + (to - from) * rate;
			result.lo = (std::min)(result.lo, v);
			result.hi = (std::max)(result.hi, v);
		}
	}
	if (!(result.lo <= result.hi)) { return Interval{ -std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity() }; }
	return result;
}

// ------------------------------------------------------------
// 作る
// ------------------------------------------------------------

NoteCuller::Metrics NoteCuller::MetricsFor(const Skin& skin, const PlayField& field) {
	Metrics metrics;
	metrics.drawRate = field.NoteDrawRate();
	metrics.noteRadius = std::hypot(skin.Note.width / 2., skin.Note.height / 2.);
	metrics.slideMargin = skin.Lane.height + 1;
	metrics.chartScale = field.ChartScale();
	return metrics;
}

void NoteCuller::Prepare(const ChartData& chart, const NoteIndex& index, const Metrics& metrics) {
	if (builtIndexRevision_ == index.BuildRevision() && builtMetrics_ == metrics) { return; }
	if (chart.IsTmg()) { Build(chart.TMGNoteDatas, chart, index, metrics); }
	else { Build(chart.TJANoteDatas, chart, index, metrics); }
	builtIndexRevision_ = index.BuildRevision();
	builtMetrics_ = metrics;
}

template<class Note>
void NoteCuller::Build(const std::vector<Note>& notes, const ChartData& chart, const NoteIndex& index, const Metrics& metrics) {
	always_.clear();
	drawable_.clear();
	rollScan_.clear();
	rangeSet_.Clear();
	screenSet_.Clear();
	bounds_.clear();
	tmg_ = std::is_same_v<Note, TMGNoteData>;
	cullable_ = chart.ScrollType == SCROLLType::Normal;

	const int size = (int)notes.size();
	const double rate = std::abs(metrics.drawRate);

	// SUDDEN が付いたもの (連打の終点を含む)
	std::vector<bool> sudden(size, false);
	for (int i : index.SuddenNotes()) { sudden[i] = true; }

	// GRADATION の範囲: 範囲ごとに、変化させるパラメータが取りうる値の範囲 (変化させるパラメータの分だけ。範囲は何十万にもなるので、16 種類分の置き場は持たない)。
	// 範囲 slot (index.GradationNotes() の順。index.GradationSlotOf (ノーツ → 範囲。-1 なら範囲外) と同じ番号) のものは
	// gradationRanges の [gradationRangeFirst[slot], gradationRangeFirst[slot + 1])
	const bool keepBounds = metrics.keepBounds && std::is_same_v<Note, TMGNoteData>;
	if (keepBounds) { bounds_.assign(size, NoteBound()); }
	else { bounds_.shrink_to_fit(); }
	std::vector<std::pair<GradationParamType, Interval>> gradationRanges;
	std::vector<int> gradationRangeFirst;
	if constexpr (std::is_same_v<Note, TMGNoteData>) {
		gradationRangeFirst.reserve(index.GradationNotes().size() + 1);
		for (int start : index.GradationNotes()) {
			gradationRangeFirst.push_back((int)gradationRanges.size());
			const GradationData& g = *chart.GradationOf(notes[start]); // (GradationNotes は #GRADATION(Start) の音符だけ)
			auto [rateLo, rateHi] = EaseRange(g.EaseOf(0));
			for (const GradationEase& ease : g.Eases) {
				const auto [lo, hi] = EaseRange(ease);
				rateLo = (std::min)(rateLo, lo);
				rateHi = (std::max)(rateHi, hi);
			}
			for (const GradationTrack& track : g.Tracks) {
				if (!track.Moves()) { continue; }
				Interval range = GradationInterval(track.values, rateLo, rateHi);
				// 式の GRADATION は、入力 (v) の範囲を 256 等分して書く値の範囲を調べる (端の余白は付けない)
				if (track.formula && std::isfinite(range.lo) && std::isfinite(range.hi)) {
					Interval output{ std::numeric_limits<double>::infinity(), -std::numeric_limits<double>::infinity() };
					constexpr int kSamples = 256;
					for (int k = 0; k <= kSamples; ++k) {
						const double value = track.Output(range.lo + (range.hi - range.lo) * k / kSamples);
						output.lo = (std::min)(output.lo, value);
						output.hi = (std::max)(output.hi, value);
					}
					range = output.lo <= output.hi ? output : Interval{ -std::numeric_limits<double>::infinity(), std::numeric_limits<double>::infinity() };
				}
				gradationRanges.emplace_back(track.param, range);
			}
		}
		gradationRangeFirst.push_back((int)gradationRanges.size());
	}

	for (int i = 0; i < size; ++i) {
		const Note& note = notes[i];
		// 描かれることがないノーツ (旧実装の描画ループの最初の continue。種類は '0' にしか変わらないので、後から描かれることもない)
		if (!note.Barline && (note.Type == '0' || note.Type == ',' || note.Type == '8')) { continue; }
		drawable_.push_back(i);
		if (!cullable_) { continue; }

		const bool rollOrBalloon = IsRollOrBalloonType(note.Type);
		if constexpr (!std::is_same_v<Note, TMGNoteData>) {
			const auto speedOf = [&](const TJANoteData& n) {
				if (n.JiroLaneScroll < 0) { return std::hypot(n.Scroll, n.Scrolli); }
				// (演奏中の段で変わる #SCROLL は、いちばん遅い段のもので見る)
				const JiroLaneScroll& lanes = chart.JiroLaneScrolls[(size_t)n.JiroLaneScroll];
				return (std::min)({ std::hypot(lanes.x[0], lanes.y[0]), std::hypot(lanes.x[1], lanes.y[1]), std::hypot(lanes.x[2], lanes.y[2]) });
			};
			const auto kOf = [&](const TJANoteData& n) { return rate * std::abs(n.BPM) / 240 * speedOf(n); };
			if (rollOrBalloon) {
				// 始点か終点が描画範囲に入れば描かれる。叩いている間は位置に関係なく描かれる (旗を毎フレーム見る)
				const int end = (int)note.RollEndIndex;
				const bool suddenAtEnds = end >= size || sudden[i] || sudden[end];
				if (suddenAtEnds ||
					!rangeSet_.Add(note.AbsTime, 0, kOf(note), 0, i) ||
					!rangeSet_.Add(notes[end].AbsTime, 0, kOf(notes[end]), 0, i)) {
					always_.push_back(i);
					continue;
				}
				rollScan_.push_back(i);
				continue;
			}
			if (!rangeSet_.Add(note.AbsTime, 0, kOf(note), 0, i)) { always_.push_back(i); }
		}
		else {
			if (rollOrBalloon) { // TMG の連打・風船は位置に関係なく描く
				always_.push_back(i);
				continue;
			}
			// パラメータの値の範囲 (GRADATION の範囲なら変化しうる範囲、そうでなければ今の値)
			const int slot = index.GradationSlotOf(i);
			const int rangeFirst = slot >= 0 ? gradationRangeFirst[(size_t)slot] : 0;
			const int rangeEnd = slot >= 0 ? gradationRangeFirst[(size_t)slot + 1] : 0;
			auto changing = [&](GradationParamType p) -> const Interval* {
				for (int k = rangeFirst; k < rangeEnd; ++k) {
					if (gradationRanges[(size_t)k].first == p) { return &gradationRanges[(size_t)k].second; }
				}
				return nullptr;
			};
			auto param = [&](GradationParamType p, double own) {
				if (const Interval* range = changing(p)) { return *range; }
				return Interval::Of(own);
			};
			const bool scrollChanges =
				changing(GradationParamType::Scroll) || changing(GradationParamType::Scrolli) ||
				changing(GradationParamType::ScrollRadius) || changing(GradationParamType::ScrollDivValue) ||
				changing(GradationParamType::ScrollTheta);
			double scrollMin = 0; // |スクロール| の最小
			if (!scrollChanges) {
				if (note.ScrollPolarFlag) {
					const std::complex<double> polar = MathEx::Polar(note.ScrollRadius, ((2 * std::numbers::pi) / note.ScrollDivValue) * note.ScrollTheta);
					scrollMin = std::hypot(polar.real(), polar.imag());
				}
				else {
					scrollMin = std::hypot(note.Scroll, note.Scrolli);
				}
			}
			else if (note.ScrollPolarFlag) {
				scrollMin = param(GradationParamType::ScrollRadius, note.ScrollRadius).MinAbs(); // 極座標の大きさは半径
			}
			else {
				scrollMin = (std::max)(param(GradationParamType::Scroll, note.Scroll).MinAbs(), param(GradationParamType::Scrolli, note.Scrolli).MinAbs());
			}
			const Interval delayMs = param(GradationParamType::JudgeDelaySec, note.JudgeDelaySec);
			// (JUDGEDELAY の位置・#BARLINESIZE は譜面の px)
			const double margin = std::hypot(param(GradationParamType::JudgeDelayX, note.JudgeDelayX).MaxAbs(), param(GradationParamType::JudgeDelayY, note.JudgeDelayY).MaxAbs()) * metrics.chartScale;
			const double time = note.AbsTime + (delayMs.lo + delayMs.hi) / 2;
			const double halfWidth = (delayMs.hi - delayMs.lo) / 2;
			const double k = rate * std::abs(note.BPM) / 240 * scrollMin;

			bool added = false;
			if (note.Barline) {
				// 小節線 (とその上のノーツ) は位置に関係なく描かれる。画面の外に完全に出ていれば映らない
				const double sizeMax = param(GradationParamType::Size, note.Size).MaxAbs();
				const double barlineExtent = (param(GradationParamType::BarlineSizeH, note.BarlineSizeH).MaxAbs() / 2 * sizeMax +
					param(GradationParamType::BarlineSizeW, note.BarlineSizeW).MaxAbs() / 2 * sizeMax) * metrics.chartScale;
				const double noteExtent = metrics.noteRadius * sizeMax * 3;
				const double extent = (std::max)(barlineExtent, noteExtent) + 4 + std::abs(metrics.slideMargin);
				added = screenSet_.Add(time, halfWidth, k, margin + extent, i);
				if (added && keepBounds) { bounds_[i] = NoteBound{ true, true, time, halfWidth, k, margin + extent }; }
			}
			else {
				added = rangeSet_.Add(time, halfWidth, k, margin, i);
				if (added && keepBounds) { bounds_[i] = NoteBound{ true, false, time, halfWidth, k, margin }; }
			}
			if (!added) { always_.push_back(i); }
		}
	}
	rangeSet_.Sort();
	screenSet_.Sort();
}

// ------------------------------------------------------------
// 毎フレーム
// ------------------------------------------------------------

const std::vector<int>& NoteCuller::Candidates(const ChartData& chart, const NoteTimeline& timeline, double nowTime, double rangeDistance, double screenDistance) {
	if (!cullable_) {
		// 奥 (配列の後ろ) から
		candidates_.assign(drawable_.rbegin(), drawable_.rend());
		if (tmg_) { timeline.EraseUndisplayed(candidates_); }
		return candidates_;
	}

	candidates_.clear();
	candidates_.insert(candidates_.end(), always_.begin(), always_.end());
	candidates_.insert(candidates_.end(), timeline.StoppedSuddenNotes().begin(), timeline.StoppedSuddenNotes().end());
	if (!tmg_) { std::ranges::copy_if(rollScan_, std::back_inserter(candidates_), [&](int i) { return chart.NoteStates[(size_t)i].Going(); }); }
	rangeSet_.Collect(nowTime, rangeDistance, candidates_);
	screenSet_.Collect(nowTime, screenDistance, candidates_);
	// (NOTESPAWN で出ていないものは描かない。並べ替える前に除く)
	if (tmg_) { timeline.EraseUndisplayed(candidates_); }
	std::sort(candidates_.begin(), candidates_.end(), std::greater<int>());
	candidates_.erase(std::unique(candidates_.begin(), candidates_.end()), candidates_.end());
	return candidates_;
}

} // namespace tmg
