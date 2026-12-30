#pragma once
#include <cmath>

namespace tmg {

// 目標へなめらかに寄せる値 (臨界減衰のばね)。ゆっくり動き出し、行き過ぎずに、ゆっくり止まる。
// 動いている途中で目標を変えても速さがつながるので、キーを押し続けたとき・ホイールを続けて回したときも引っかからない。
// 同じ時間なら、何回に分けて進めても同じ所にいる (描く速さで動きが変わらない)
class Spring {
public:
	// seconds: 止まっている所から目標までの、残りが 1% になる時間
	explicit constexpr Spring(double seconds) : rate_(Settle / seconds) {}

	double Value() const { return value_; }
	double Goal() const { return goal_; }
	void Follow(double goal) { goal_ = goal; }
	// 動かさずに、すぐその値にする
	void Jump(double value) {
		value_ = goal_ = value;
		speed_ = 0;
	}
	void Step(double seconds) {
		const double rest = value_ - goal_, push = speed_ + rate_ * rest, decay = std::exp(-rate_ * seconds);
		value_ = goal_ + (rest + push * seconds) * decay;
		speed_ = (speed_ - rate_ * push * seconds) * decay;
	}

private:
	static inline constexpr double Settle = 6.638; // (1 + x)・e^-x が 0.01 になる x

	double rate_;
	double value_ = 0, goal_ = 0, speed_ = 0;
};

} // namespace tmg
