#include "Play/PlayLogic.h"
#include "Play/PlaySession.h"

namespace tmg {

PlayLogic::PlayLogic(PlaySession& session, const GameConfig& config, const Skin& skin, std::optional<double> from)
	: session_(session), judge_(session, config, skin), progress_(session, config), branches_(session), autoPlayer_(session, config, skin, from) {}

void PlayLogic::Advance(bool autoPlay) {
	if (!autoPlay) { autoPlayer_.Restart(); } // (途中でオートに切り替えたら、続いている連打は、そこから叩き始める)
	progress_.SetAutoPlay(autoPlay);
	ChartData& cd = session_.chart;
	const double now = cd.NowTime;
	double last = -std::numeric_limits<double>::infinity();
	while (const std::optional<double> stop = branches_.NextStop(now)) { // (分岐を決める時刻などで区切る)
		if (*stop <= last) { break; } // (念のため。同じ時刻で止まり続けない)
		last = *stop;
		for (const double time : { *stop, std::nextafter(*stop, now) }) { // (その時刻より前のことを済ませてから、その時刻のことを起こす)
			cd.NowTime = time;
			Step();
			if (autoPlay) { autoPlayer_.Update(); }
		}
	}
	cd.NowTime = now;
	Step();
}

void PlayLogic::Step() {
	PlayPerf& perf = session_.perf;
	{
		PerfMeter::Scope measure(perf.progress);
		progress_.Update(false);
	}
	// 分岐は最新の精度で決める (見逃しの不可・前のティックの判定を数えた後の精度)
	progress_.UpdateRates();
	const ChartData& cd = session_.chart;
	const int decided = cd.BranchRevision;
	{
		PerfMeter::Scope measure(perf.branches);
		branches_.Update();
	}
	// 太鼓さん大次郎の再現: 段が変わったら、ちょうどその時刻に始まる連打・風船 (その #BRANCHSTART より後のもの) を、変わった後の段で決め直す
	if (cd.Daijiro() && cd.BranchRevision != decided) {
		PerfMeter::Scope measure(perf.progress);
		progress_.Update(false);
	}
}

} // namespace tmg
