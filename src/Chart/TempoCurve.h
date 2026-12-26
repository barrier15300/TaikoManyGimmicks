#pragma once
#include "Platform.h"
#include "Chart/KeyMotion.h"

namespace tmg {

// BPM が少しずつ変わる区間 (.tmg の #TEMPOSTART〜#TEMPOEND) の、譜面の位置と時刻の対応。
// 位置は、区間の始めからの拍の長さ (4/4 の 1 小節を 1 とする)。BPM は位置に沿って変わり、位置 p までの時間は ∫ 240 / BPM(u) du (0〜p)
class TempoCurve {
public:
	// motion: キーとキーの間の動き方、values: BPM の並び (2 つ以上)、length: 区間の長さ (位置。0 より大きい)
	TempoCurve(KeyMotion motion, std::vector<double> values, double length);

	// 区間の間ずっと使えるか (BPM が 0 以下になると、時刻が進まない・戻る)
	bool Usable() const { return usable_; }
	double Length() const { return length_; }
	const KeyMotion& Motion() const { return motion_; }
	const std::vector<double>& Values() const { return values_; }

	// どれも、区間の外の値は端の値にする
	double BpmAt(double position) const;
	double SecondsTo(double position) const;
	double PositionAt(double seconds) const;

	bool Same(const KeyMotion& motion, const std::vector<double>& values, double length) const { return motion_ == motion && values_ == values && length_ == length; }

private:
	// 位置 from から to までの時間 (近い 2 点の間)
	double Seconds(double from, double to) const;

	KeyMotion motion_;
	std::vector<double> values_;
	double length_;
	bool usable_ = true;
	// 位置と、そこまでの時間の表 (位置の順)
	class Knot {
	public:
		double position = 0;
		double seconds = 0;
	};
	std::vector<Knot> knots_;
};

} // namespace tmg
