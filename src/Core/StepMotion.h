#pragma once
#include "Platform.h"
#include "Core/Clock.h"

namespace tmg {

// 「移動要求を積み上げて 1 段ずつ演出する」動き (FreedomBarrierStyle の選曲画面と同じ考え方)
//
//   - 目標位置はすぐに変わり (呼び出し側が持つ)、表示だけが 1 段ずつ追いかける
//   - 1 段の時間は 0.1 秒 / 1.125^(残り段数 - 1)。たくさん積むほど速く流れる
//   - 操作を待たせない (演出中でも次の Push を受け付ける)
//
// 1 ティックで消化できる段は全部消化するので、ティックが粗い (疑似マルチスレッドでない) ときも遅れない。
class StepMotion {
public:
	// 目標が delta 段動いた
	void Push(int delta) {
		if (delta == 0) { return; }
		const double now = Clock::NowSec();
		if (remaining_ == 0) {
			remaining_ = -delta;
			StartStep(now); // 1 段目の時間は積んだ後の段数で決める (選曲画面と同じ)
			return;
		}
		const int side = remaining_ < 0 ? -1 : 1;
		const double rate = StepRate(now);
		remaining_ -= delta;
		if (remaining_ * side > 0) { return; } // (同じ向き: 今の 1 段はそのまま続ける)
		// 動いている途中で向きが変わった: 今の 1 段を、来たほうへ戻る段にする (表示の位置は、今の所から続く)
		remaining_ -= side;
		StartStep(now);
		stepStart_ -= (1 - rate) * stepDuration_;
	}

	// 経過時間に応じて段を消化する。毎ティック呼ぶ
	void Update() {
		const double now = Clock::NowSec();
		while (remaining_ != 0 && now - stepStart_ >= stepDuration_) {
			const double next = stepStart_ + stepDuration_;
			remaining_ += remaining_ < 0 ? 1 : -1; // 1 段ぶん演出が終わった
			StartStep(next);
		}
	}

	// 表示位置 - 目標位置 (段単位、小数)。0 なら目標に着いている
	double Offset() const {
		if (remaining_ == 0) { return 0; }
		const double t = StepRate(Clock::NowSec());
		return remaining_ - (remaining_ < 0 ? -t : t);
	}

	void Reset() { remaining_ = 0; }

private:
	// 今の 1 段の進み (0〜1)
	double StepRate(double now) const { return std::clamp((now - stepStart_) / stepDuration_, 0.0, 1.0); }
	void StartStep(double start) {
		stepStart_ = start;
		stepDuration_ = 0.1 / std::pow(1.125, (std::max)(std::abs(remaining_), 1) - 1);
	}

	int remaining_ = 0;       // まだ演出していない段数 (符号は「表示が目標からどちらにずれているか」)
	double stepStart_ = 0;     // 今の 1 段を始めた時刻 (秒)
	double stepDuration_ = 0.1;    // 今の 1 段にかける時間 (秒)
};

} // namespace tmg
