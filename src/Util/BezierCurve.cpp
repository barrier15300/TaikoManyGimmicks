#include "Util/BezierCurve.h"
#include <algorithm>
#include <cmath>

namespace tmg {

namespace {

// 3 次ベジェの 1 つの座標 (t: 0〜1)
double Cubic(double p0, double p1, double p2, double p3, double t) {
	const double u = 1 - t;
	return u * u * u * p0 + 3 * u * u * t * p1 + 3 * u * t * t * p2 + t * t * t * p3;
}
double CubicSlope(double p0, double p1, double p2, double p3, double t) {
	const double u = 1 - t;
	return 3 * (u * u * (p1 - p0) + 2 * u * t * (p2 - p1) + t * t * (p3 - p2));
}

} // namespace

BezierCurve::Problem BezierCurve::Check(std::span<const Point> between) {
	if (between.size() % 3 != 2) { return Problem::Count; }
	for (const Point& point : between) {
		if (!std::isfinite(point.x) || !std::isfinite(point.y)) { return Problem::NotFinite; }
	}
	double from = 0;
	for (size_t k = 0; k < between.size(); k += 3) {
		const double to = k + 2 < between.size() ? between[k + 2].x : 1;
		if (!(from <= to)) { return Problem::Order; }
		for (const double x : { between[k].x, between[k + 1].x }) {
			if (!(x >= from && x <= to)) { return Problem::Order; }
		}
		from = to;
	}
	return Problem::None;
}

BezierCurve::BezierCurve(std::string name, std::span<const Point> between) : name_(std::move(name)) {
	points_.reserve(between.size() + 2);
	points_.push_back({ 0, 0 });
	points_.insert(points_.end(), between.begin(), between.end());
	points_.push_back({ 1, 1 });
}

double BezierCurve::Rate(double x) const {
	if (!(x > 0)) { return 0; }
	if (!(x < 1)) { return 1; }
	size_t k = 0;
	while (k + 3 < points_.size() - 1 && x >= points_[k + 3].x) { k += 3; } // (同じ x に通る点が並べば、後ろの方: 値が跳ぶ)
	const Point& p0 = points_[k];
	const Point& p1 = points_[k + 1];
	const Point& p2 = points_[k + 2];
	const Point& p3 = points_[k + 3];
	if (!(p3.x > p0.x)) { return p3.y; }
	// x になる t を求める (x は t とともに増えるので、範囲を狭めながら、傾きで近づける)
	double low = 0, high = 1;
	double t = (x - p0.x) / (p3.x - p0.x);
	for (int i = 0; i < 64; ++i) {
		const double error = Cubic(p0.x, p1.x, p2.x, p3.x, t) - x;
		if (std::abs(error) < 1e-14) { break; }
		(error > 0 ? high : low) = t;
		const double slope = CubicSlope(p0.x, p1.x, p2.x, p3.x, t);
		const double next = slope > 0 ? t - error / slope : low - 1;
		t = next > low && next < high ? next : (low + high) / 2;
		if (high - low < 1e-15) { break; }
	}
	return Cubic(p0.y, p1.y, p2.y, p3.y, t);
}

std::pair<double, double> BezierCurve::Range() const {
	const auto [low, high] = std::minmax_element(points_.begin(), points_.end(), [](const Point& a, const Point& b) { return a.y < b.y; });
	return { low->y, high->y };
}

} // namespace tmg
