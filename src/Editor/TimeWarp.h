#pragma once
#include "Platform.h"

namespace tmg {

// 時間軸の伸び縮み (ノーツエディターの「BPM で流す」): 曲の時刻 s を、BPM に比例して進む時刻 w にする。
// 区間ごとに w = w0 + (s - s0) × |BPM| ÷ 基準の BPM (基準は最初の BPM)。どちらの向きにも変えられる (単調に増える)
class TimeWarp {
public:
	class Knot {
	public:
		double song = 0;   // 区間の始まり (曲の時刻)
		double warped = 0; // そこでの w
		double slope = 1;  // 区間の伸び (|BPM| ÷ 基準)
	};
	std::vector<Knot> knots; // 曲の時刻の順 (空なら伸び縮みしない)

	// changes: (曲の時刻, BPM) の並び (時刻の順。最初のものが基準)
	void Build(const std::vector<std::pair<double, double>>& changes) {
		knots.clear();
		if (changes.empty()) { return; }
		const double reference = (std::max)(std::abs(changes.front().second), 1e-3);
		double warped = changes.front().first;
		for (size_t i = 0; i < changes.size(); ++i) {
			if (i > 0) { warped += (changes[i].first - changes[i - 1].first) * knots.back().slope; }
			knots.push_back({ changes[i].first, warped, (std::max)(std::abs(changes[i].second), 1e-3) / reference });
		}
	}
	double Map(double song) const {
		if (knots.empty()) { return song; }
		const auto it = std::upper_bound(knots.begin(), knots.end(), song, [](double s, const Knot& k) { return s < k.song; });
		const Knot& k = it == knots.begin() ? knots.front() : *(it - 1);
		return k.warped + (song - k.song) * k.slope;
	}
	double Unmap(double warped) const {
		if (knots.empty()) { return warped; }
		const auto it = std::upper_bound(knots.begin(), knots.end(), warped, [](double w, const Knot& k) { return w < k.warped; });
		const Knot& k = it == knots.begin() ? knots.front() : *(it - 1);
		return k.song + (warped - k.warped) / k.slope;
	}
};

} // namespace tmg
