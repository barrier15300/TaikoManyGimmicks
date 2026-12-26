#pragma once
#include "PlatformBase.h"
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace tmg {

// 点を並べて作る変化の曲線 (.tmg の #CURVE)。x は進み (0〜1)、y は値の割合 (始めが 0、終わりが 1)。
// (0, 0) から (1, 1) までを、3 次ベジェで結ぶ (いくつつないでもよい)。y は 0〜1 からはみ出してよい (行き過ぎて戻る動き)。
// 作った後は変わらない。同じ曲線を使う命令は、同じ 1 つを指す
class BezierCurve {
public:
	class Point {
	public:
		double x = 0;
		double y = 0;
		bool operator==(const Point&) const = default;
	};
	// between (始めと終わりの間の点) の並びが、曲線にできない理由
	enum class Problem {
		None,
		Count,     // 点の数が合わない (2・5・8…個)
		NotFinite, // 数でない値がある
		Order,     // x が戻る (通る点の x は小さい順、曲げる点の x は、両側の通る点の間)
	};
	static Problem Check(std::span<const Point> between);

	// between: 始め (0, 0) と終わり (1, 1) の間の点: 曲げる点 2 つ [, 通る点, 曲げる点 2 つ]… (Check が None のもの)
	BezierCurve(std::string name, std::span<const Point> between);

	const std::string& Name() const { return name_; }
	// 始めと終わりも入れた点の並び (3 × 区間の数 + 1 個。3 つごとが通る点)
	std::span<const Point> Points() const { return points_; }
	size_t Segments() const { return points_.size() / 3; }
	// 進み x (0〜1) での値の割合
	double Rate(double x) const;
	// 値の割合の範囲 (曲げる点も入れた、広めの範囲)
	std::pair<double, double> Range() const;
	bool operator==(const BezierCurve&) const = default; // (名前と形)

private:
	std::string name_;
	std::vector<Point> points_;
};

} // namespace tmg
