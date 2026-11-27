#include "Core/Clock.h"

namespace tmg {

namespace {

constexpr double kSoftDrift = 0.5;  // (フレーム) これを越えたら、画面にノーツが無いときに直す
constexpr double kStartDrift = 0.4; // (フレーム) 始めるときに、ずれていく向きの反対へずらしておく量 (kSoftDrift ちょうどだと、すぐ直してしまうので少し手前)
constexpr double kHardDrift = 1.0;  // (フレーム) これを越えたら、ノーツがあっても直す

// 測ったリフレッシュレート (Hz) にいちばん近い、区切りのいい値 (整数か、整数 × 1000/1001 (59.94Hz など))
double CleanRefreshRate(double measured) {
	const double integer = std::round(measured);
	const double ntsc = std::round(measured * 1001 / 1000) * 1000 / 1001;
	const double best = std::abs(measured - integer) <= std::abs(measured - ntsc) ? integer : ntsc;
	return best > 0 ? best : 60;
}

} // namespace

void ChartClock::BeginDrawFrame(double fastDrawRate, double expectedPhase, bool quiet) {
	frameValid_ = false;
	if (manual_) { return; }
	std::int64_t vblank = 0, period = 0;
	if (!sys::MeasuredVBlank(vblank, period) || period <= 0) {
		frameAnchored_ = false; // (測れるようになったら、そこから数え直す)
		return;
	}
	const long long now = Clock::NowNs();
	const double periodSec = period / 1e9;
	// このフレームの VSync: 描き始めるはずの位置 (expectedPhase) の前後半フレームの中のもの
	const double phase = (double)(now - vblank) / (double)period - expectedPhase;
	const long long frameVBlank = vblank + (long long)std::floor(phase + 0.5) * period;
	// 理想の描く時刻 (VSync から fastDrawRate フレーム後) の、始めてからの実時間
	const double ideal = (double)(frameVBlank - startNs_) / 1e9 + fastDrawRate * periodSec;
	if (!frameAnchored_) {
		frameAnchored_ = true;
		frameRate_ = CleanRefreshRate(1.0 / periodSec);
		frameIndex_ = 0;
		frameShift_ = 0;
		frameVBlankNs_ = frameVBlank;
		// ずれていく向きの反対へずらして始める (1/frameRate_ が本当の周期より長ければ、時刻が進んでいく)
		const double perFrame = 1.0 / frameRate_ - periodSec;
		const double direction = std::abs(perFrame) < 1e-9 ? 0.0 : (perFrame > 0 ? 1.0 : -1.0);
		frameAnchorElapsed_ = ideal - direction * kStartDrift / frameRate_;
	}
	else {
		// 前のフレームから何回 VSync があったか (描くのが遅れて飛んだら 2 以上)
		frameIndex_ += (std::max)(0LL, (long long)std::llround((double)(frameVBlank - frameVBlankNs_) / (double)period));
		frameVBlankNs_ = frameVBlank;
	}
	double elapsed = frameAnchorElapsed_ + (double)(frameIndex_ + frameShift_) / frameRate_;
	double drift = (elapsed - ideal) * frameRate_;
	const double limit = quiet ? kSoftDrift : kHardDrift;
	if (drift > limit) {
		--frameShift_;
		elapsed -= 1.0 / frameRate_;
		drift -= 1.0;
	}
	else if (drift < -limit) {
		++frameShift_;
		elapsed += 1.0 / frameRate_;
		drift += 1.0;
	}
	frameElapsed_ = elapsed;
	frameDrift_ = drift;
	frameValid_ = true;
}

} // namespace tmg
