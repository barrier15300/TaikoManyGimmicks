#include "ChartReader.h"
#include "Suites.h"
#include "Play/EffectList.h"

namespace tmg::tests {
namespace {

using Clock = EffectList::Clock;

Clock Before(double time) { return Clock{ time }; }

// 段ごとに音符が 1 つずつある譜面 (今の段は普通)
class Lanes {
public:
	explicit Lanes(TestRun& run)
		: chart(ChartReader(ChartReader::Format::Tmg).Read(run, "1,\n#BRANCHSTART(p, 50, 80)\n#N()\n1,\n#E()\n1,\n#M()\n1,\n#BRANCHEND()\n1,\n")) {
		chart.NowBranchFlag = BranchType::Normal;
	}
	int NoteIn(BranchType lane) const {
		const auto found = std::ranges::find_if(chart.TMGNoteDatas, [&](const TMGNoteData& note) { return note.Type == '1' && note.IsBranch == lane; });
		return (int)(found - chart.TMGNoteDatas.begin());
	}
	ChartData chart;
};

EffectList Listed(const ChartData& chart, std::initializer_list<std::pair<double, int>> effects, EffectList::Order order = EffectList::Order::LateByTime) {
	EffectList list;
	for (const auto& [time, note] : effects) { list.Add(time, note); }
	list.Finish(order);
	list.ChangeLanes(chart, Clock());
	return list;
}

// どれが効いているかは、時刻だけで決まる。最後に効くのは、時刻がいちばん後のもの
void ByTime(TestRun& run) {
	run.Begin("命令の効く順");
	const Lanes lanes(run);
	const int note = lanes.NoteIn(BranchType::Null);
	const EffectList list = Listed(lanes.chart, { { 3, note }, { 1, note }, { 2, note } }); // (書かれた順は、時刻の順とは限らない)
	const std::pair<double, int> want[] = { { 0.5, -1 }, { 1, -1 }, { 1.5, 1 }, { 2.5, 2 }, { 9, 0 }, { 1.5, 1 } }; // (最後は、時刻を戻したとき)
	for (const auto& [time, last] : want) { run.Equal(list.LastTaken(Before(time)), last, std::format("{} 秒", time)); }
	run.Equal(list.LastTaken(Clock{ Clock::kNever, 1 }), 1, "止めた時刻ちょうどのものは、効いたことにする");
	run.Equal(list.LastTaken(Clock{ 1.2, 2 }), 2, "そこから再生しても、効いたまま");
	run.Equal(list.CountPassed(Before(2.5)), 2u, "過ぎた数");

	const EffectList early = Listed(lanes.chart, { { -1, note }, { -5, note }, { 2, note }, { 2 - 1e-9, note } });
	run.Equal(early.LastTaken(Before(0)), 1, "時刻 0 より前のものは、まとめて書かれた順");
	run.Equal(early.LastTaken(Before(3)), 3, "丸めの差しか違わないものも、書かれた順");
	run.Equal(Listed(lanes.chart, { { std::numeric_limits<double>::quiet_NaN(), note } }).LastTaken(Before(9)), -1, "時刻が数でないものは、効かない");
}

// 命令は、その段が叩ける間に時刻を過ぎると効く
void ByLane(TestRun& run) {
	run.Begin("段と命令");
	Lanes lanes(run);
	const int normal = lanes.NoteIn(BranchType::Normal), expert = lanes.NoteIn(BranchType::Expert);
	for (const EffectList::Order order : { EffectList::Order::LateByTime, EffectList::Order::LateAsWritten }) {
		lanes.chart.NowBranchFlag = BranchType::Normal;
		EffectList list = Listed(lanes.chart, { { 2.5, expert }, { 1.5, expert }, { 2.7, normal }, { 5, normal }, { 6, expert } }, order);
		run.Equal(list.LastTaken(Before(3)), 2, "ほかの段のものは効かない");
		lanes.chart.NowBranchFlag = BranchType::Expert; // 3 秒まで進めた所で、玄人の段になった
		list.ChangeLanes(lanes.chart, Before(3));
		run.Check(list.Taken(2, Before(3)), "効いたものは、叩けない段になっても、効いたまま");
		run.Equal(list.LastTaken(Before(4)), order == EffectList::Order::LateByTime ? 0 : 1, "もう時刻を過ぎていたものは、その後にまとめて効く");
		run.Check(!list.Taken(3, Before(9)), "まだだったものは、叩けない段なら効かない");
		run.Equal(list.LastTaken(Before(9)), 4, "その後のもの");
		list.ChangeLanes(lanes.chart, Clock()); // 譜面制作モードで止めたとき: 始めから、この段だったことにする
		run.Equal(list.LastTaken(Before(4)), 0, "始めから玄人の段なら、時刻の順");
		run.Check(!list.Taken(2, Before(4)), "普通の段のものは、効いていない");
	}
}

} // namespace

void PlayTests::Run(TestRun& run) {
	ByTime(run);
	ByLane(run);
}

} // namespace tmg::tests
