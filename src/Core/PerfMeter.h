#pragma once
#include "Platform.h"
#include "Core/Clock.h"

namespace tmg {

// 処理時間の計測 (デバッグ表示用)。直近の値をならした平均 (指数移動平均) を持つ
class PerfMeter {
public:
	void Add(double seconds) {
		average_ = samples_ == 0 ? seconds : average_ * 0.95 + seconds * 0.05;
		if (seconds > peak_ || peakAge_ > 120) { peak_ = seconds; peakAge_ = 0; } // 最大値はおよそ 120 回で入れ替える
		++peakAge_;
		++samples_;
	}
	double Average() const { return average_; } // (秒)
	double Peak() const { return peak_; }

	// スコープの間を計る: { PerfMeter::Scope s(meter); ... }
	class Scope {
	public:
		explicit Scope(PerfMeter& meter) : meter_(meter), startNs_(Clock::NowNs()) {}
		~Scope() { meter_.Add((Clock::NowNs() - startNs_) / 1e9); }
		Scope(const Scope&) = delete;
		Scope& operator=(const Scope&) = delete;
	private:
		PerfMeter& meter_;
		long long startNs_;
	};

private:
	double average_ = 0;
	double peak_ = 0;
	int peakAge_ = 0;
	long long samples_ = 0;
};

// 演奏画面の処理時間 (DebugScreen のときに表示する)
class PlayPerf {
public:
	// ロジック (1 ティック)
	PerfMeter progress;   // NoteProgress (見逃し・連打の有効化など)
	PerfMeter branches;   // BranchDirector
	PerfMeter judge;      // NoteJudge / AutoPlayer
	// 描画 (1 フレーム)
	PerfMeter timeline;   // NoteTimeline (SUDDEN・JPOS・NOTESPAWN・GRADATION・BPM など)
	PerfMeter bmTime;     // BMSCROLL/HBSCROLL の時刻の作り直し
	PerfMeter notes;      // ノーツの描画
	PerfMeter skin;       // スキンの要素 (Lua・WebAssembly。要素から頼まれたノーツの描画 (notes) の時間は除く)
};

} // namespace tmg
