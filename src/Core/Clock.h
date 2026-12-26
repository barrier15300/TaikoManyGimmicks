#pragma once
#include "Platform.h"

namespace tmg {

// 高精度時刻 (旧マクロ NOWTIME / VSYNCTIME と GetNowFlameCount)
class Clock {
public:
	Clock() = delete;

	// (std::chrono::steady_clock)
	static long long NowNs() { return sys::NowNs(); }
	// 今の時刻 (秒)
	static double NowSec() { return NowNs() / 1e9; }

	// 1 フレームあたりの秒
	static double VSyncInterval() { return 1. / sys::RefreshRate(); }
};

// 演奏の時計 (FreedomBarrierStyle の Chart.NowTime / Chart.FrameNowTime と _Playing::ChartNowTime)
//
// 演奏を始めた時点から測り、曲の再生速度を掛けた「譜面上の現在時刻 (秒)」を返す。
//   Now()                           : 実時間から求める (判定などのロジック用。FBS の ChartNowTime())
//   Now(true, fastDrawRate)         : 経過したフレーム数から求める (描画用。FBS の ChartNowTime(FrameCountTimer, FastDrawRate))
//                                     フレームごとに等間隔の時刻になるので、描画のタイミングが揺れてもノーツの動きが揃う。
//     - VSync の時刻が分かるとき (sys::MeasuredVBlank。VSync を待って測ったもの。BeginDrawFrame で描くフレームごとに 1 回決める):
//       フレームの番号は「何回目の VSync か」で数え (描く時刻が少し揺れても番号は揺れない)、時刻は
//       「最初のフレームの、VSync から fastDrawRate フレーム後の時刻 + 番号 ÷ 区切りのいいリフレッシュレート」
//       (測った周期にいちばん近い整数か、整数 × 1000/1001。120.0037Hz の画面なら 120) で、1 フレームにきっちり 1/120 秒ずつ進める。
//       画面の本当の周期とは少し違うので、実時間 (理想の描く時刻) から少しずつずれていく。向きと速さは分かるので見越して、
//       始めるときに反対の向きへ半フレームずらしておき (ずれは -0.5〜+0.5 フレームを通っていく。120.0037Hz なら約 4.5 分)、
//       半フレームを越えたら、画面にノーツが無いときに 1 フレーム分だけ直す (1 フレームを越えたら、ノーツがあってもその場で直す)
//     - 分からないとき (FBS と同じ): 経過時間をリフレッシュレート (整数) のフレーム数に切り捨て、fastDrawRate フレーム分を足して時刻に戻す
//       (区切りが演奏を始めた時刻で決まるので、描く時刻が区切りの近くになると番号が揺れる。周期の違いで数分ごとに区切りをまたぐ)
class ChartClock {
public:
	// songSpeed: 曲の再生速度 (FBS の Chart.SongSpeed)。startTime: 始めた時点の譜面上の時刻 (秒。譜面制作モードで途中から再生するとき)
	void Start(double songSpeed, double startTime = 0) {
		manual_ = false;
		startNs_ = Clock::NowNs();
		refreshRate_ = sys::RefreshRate(); // FBS の Timer<framecount>::Start と同じく、始めた時点の値を使う
		if (refreshRate_ <= 0) { refreshRate_ = 60; }
		songSpeed_ = songSpeed;
		startTime_ = startTime;
		frameAnchored_ = false;
		frameValid_ = false;
	}

	// 描くフレームごとに、描く前に 1 回呼ぶ (FrameCountTimer のとき): このフレームの時刻を、VSync の数から決める。
	// expectedPhase: 描き始めるのは VSync から何フレーム後のはずか (FastInput なら fastDrawRate。この前後半フレームの中の VSync を、このフレームの VSync とする)。
	// quiet: 今、画面に動くノーツが無い (ずれを 1 フレーム直してよい)
	void BeginDrawFrame(double fastDrawRate, double expectedPhase, bool quiet);
	// 直近の BeginDrawFrame の、実時間 (理想の描く時刻) からのずれ (フレーム。正なら描画の時刻が進んでいる) と、直した回数の和 (動作確認用)
	double FrameDrift() const { return frameDrift_; }
	long long FrameShift() const { return frameShift_; }

	// 実時間ではなく、与えた時刻 (秒) を返すようにする (録画の書き出し。1 フレームずつ時刻を進めて描く)。Start で解除される
	void SetManual(double time) {
		manual_ = true;
		manualTime_ = time;
	}

	double Now(bool frameCounter = false, double fastDrawRate = 0) const {
		if (manual_) { return manualTime_; }
		if (frameCounter && frameValid_) { return frameElapsed_ * songSpeed_ + startTime_; }
		double elapsed = (Clock::NowNs() - startNs_) / 1e9;
		if (frameCounter) {
			const double frames = std::floor(elapsed * refreshRate_); // 経過したフレーム数 (FBS: (ULONGLONG)(秒 * Hz))
			elapsed = (frames + fastDrawRate) / refreshRate_;
		}
		return elapsed * songSpeed_ + startTime_;
	}

	// 実時間 ns (Clock::NowNs の値) の、譜面上の時刻 (秒)。SetManual の間は、与えた時刻
	double At(long long ns) const { return manual_ ? manualTime_ : (double)(ns - startNs_) / 1e9 * songSpeed_ + startTime_; }
	// 譜面上の時刻 time (秒) になる実時間 (Clock::NowSec と同じ時計の秒。先の時刻でもよい)。SetManual の間は今
	double RealTimeOf(double time) const {
		if (manual_ || !(songSpeed_ > 0)) { return Clock::NowSec(); }
		return startNs_ / 1e9 + (time - startTime_) / songSpeed_;
	}

private:
	long long startNs_ = 0;
	double refreshRate_ = 60;
	double songSpeed_ = 1;
	double startTime_ = 0;
	bool manual_ = false;
	double manualTime_ = 0;

	// VSync で数えるフレームの時計 (BeginDrawFrame)
	bool frameValid_ = false;        // このフレームの時刻を決めてある (Now がそれを返す)
	bool frameAnchored_ = false;     // 最初のフレームを決めてある
	double frameRate_ = 60;          // 区切りのいいリフレッシュレート (1 フレームで 1/frameRate_ 秒進める)
	double frameAnchorElapsed_ = 0;  // 最初のフレームの時刻 (始めてからの秒)
	long long frameIndex_ = 0;       // 最初のフレームから何回目の VSync か
	long long frameShift_ = 0;       // ずれを直した分 (フレーム)
	long long frameVBlankNs_ = 0;    // 前のフレームの VSync の時刻
	double frameElapsed_ = 0;        // このフレームの時刻 (始めてからの秒)
	double frameDrift_ = 0;
};

// 経過時間計測 (旧 TimeData)
class Stopwatch {
public:
	Stopwatch() = default;
	Stopwatch(const Stopwatch& other) : running_(other.running_.load()), startNs_(other.startNs_.load()) {}
	Stopwatch& operator=(const Stopwatch& other) {
		running_ = other.running_.load();
		startNs_ = other.startNs_.load();
		return *this;
	}
	void Start() {
		startNs_ = Clock::NowNs();
		running_ = true;
	}
	void Stop() {
		startNs_ = Clock::NowNs();
		running_ = false;
	}
	bool IsRunning() const { return running_; }
	// 開始からの経過 (秒)。停止中は 0
	double Elapsed() const {
		return running_ ? (double)(Clock::NowNs() - startNs_) / 1e9 : 0;
	}

private:
	std::atomic<bool> running_ = false;
	std::atomic<long long> startNs_ = 0;
};

} // namespace tmg
