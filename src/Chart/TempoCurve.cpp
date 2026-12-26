#include "Chart/TempoCurve.h"

namespace tmg {

namespace {

constexpr int kPanels = 256; // 動き方が切り替わる所の間を、いくつに分けて足すか

} // namespace

TempoCurve::TempoCurve(KeyMotion motion, std::vector<double> values, double length)
	: motion_(std::move(motion)), values_(std::move(values)), length_(length) {
	// 動き方が切り替わる所 (キーと、キーの間の真ん中: InOut・OutIn は、前半と後半で式が違う) で分けて、その間を細かく分ける
	std::vector<double> breaks{ 0 };
	const size_t segments = values_.size() - 1;
	for (size_t k = 1; k <= segments; ++k) {
		const double end = motion_.KeyTimes.size() == values_.size() ? motion_.KeyTimes[k] : (double)k / (double)segments;
		if (!(end > breaks.back())) { continue; } // (同じ時刻のキー: 値が跳ぶ)
		breaks.push_back((breaks.back() + end) / 2);
		breaks.push_back(end);
	}
	knots_.push_back(Knot());
	for (size_t b = 1; b < breaks.size() && usable_; ++b) {
		for (int i = 1; i <= kPanels; ++i) {
			const double rate = i == kPanels ? breaks[b] : breaks[b - 1] + (breaks[b] - breaks[b - 1]) * i / kPanels;
			const Knot& from = knots_.back();
			const Knot to{ rate * length_, from.seconds + Seconds(from.position, rate * length_) };
			// (時間が進まない・有限でない: 途中で BPM が 0 以下になる)
			if (!(BpmAt(to.position) > 0) || !(to.seconds > from.seconds) || !std::isfinite(to.seconds)) {
				usable_ = false;
				break;
			}
			knots_.push_back(to);
		}
	}
}

double TempoCurve::BpmAt(double position) const {
	return motion_.ValueAt(values_, std::clamp(position / length_, 0.0, 1.0));
}

double TempoCurve::Seconds(double from, double to) const {
	// (4 点のガウス・ルジャンドル求積)
	constexpr double nodes[] = { 0.33998104358485626, 0.86113631159405258 };
	constexpr double weights[] = { 0.65214515486254614, 0.34785484513745386 };
	const double middle = (from + to) / 2, half = (to - from) / 2;
	double sum = 0;
	for (int i = 0; i < 2; ++i) {
		sum += weights[i] * (240 / BpmAt(middle - half * nodes[i]) + 240 / BpmAt(middle + half * nodes[i]));
	}
	return sum * half;
}

double TempoCurve::SecondsTo(double position) const {
	if (!(position > 0)) { return 0; }
	if (position >= length_) { return knots_.back().seconds; }
	const auto after = std::upper_bound(knots_.begin(), knots_.end(), position, [](double value, const Knot& knot) { return value < knot.position; });
	const Knot& from = *(after - 1);
	return from.position == position ? from.seconds : from.seconds + Seconds(from.position, position);
}

double TempoCurve::PositionAt(double seconds) const {
	if (!(seconds > 0)) { return 0; }
	if (seconds >= knots_.back().seconds) { return length_; }
	const auto after = std::upper_bound(knots_.begin(), knots_.end(), seconds, [](double value, const Knot& knot) { return value < knot.seconds; });
	const Knot& from = *(after - 1);
	const Knot& to = *after;
	double low = from.position, high = to.position;
	double position = low + (high - low) * (seconds - from.seconds) / (to.seconds - from.seconds);
	for (int i = 0; i < 32; ++i) {
		const double error = from.seconds + Seconds(from.position, position) - seconds;
		if (std::abs(error) < 1e-12) { break; }
		(error > 0 ? high : low) = position;
		const double next = position - error * BpmAt(position) / 240;
		position = next > low && next < high ? next : (low + high) / 2;
	}
	return position;
}

} // namespace tmg
