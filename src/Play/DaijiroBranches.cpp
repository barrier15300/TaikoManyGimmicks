#include "Play/DaijiroBranches.h"
#include "Play/BranchDirector.h"
#include "Play/PlaySession.h"

namespace tmg {

namespace {

// 条件の値から決まる段
BranchType LaneAt(const BranchData& branch, double value) {
	const bool score = branch.Type == IfBranchType::Score; // (点数の条件では、玄人と達人が入れ替わる)
	if (value >= branch.MasterBranch) { return score ? BranchType::Expert : BranchType::Master; }
	if (value >= branch.ExpertBranch) { return score ? BranchType::Master : BranchType::Expert; }
	return BranchType::Normal;
}

// どんな成績でも決まる段 (条件の値は 0 から highest まで。成績で変わるなら nullopt)
std::optional<BranchType> ForcedLane(const BranchData& branch, double highest) {
	if (branch.Type == IfBranchType::Null) { return std::nullopt; }
	const BranchType lane = LaneAt(branch, 0);
	return lane == LaneAt(branch, highest) ? std::optional(lane) : std::nullopt;
}

// i 番目の連打・風船の終わりの音符 (無ければ nullptr)
const TJANoteData* EndOf(const std::vector<TJANoteData>& notes, int i) {
	const size_t end = notes[(size_t)i].RollEndIndex;
	return (int)end > i && end < notes.size() ? &notes[end] : nullptr;
}

} // namespace

void DaijiroBranches::Update() { Advance(true); }

void DaijiroBranches::Advance(bool played) {
	ChartData& cd = session_.chart;
	DaijiroLaneState& state = cd.DaijiroLane;
	CollectHolds();
	Passed passed = PassedBefore(state.updated);
	while (cd.NowBranchFlag != BranchType::Null) { // (分岐の無い譜面では、何も起きない)
		const Event event = Next(passed, cd.NowTime);
		if (event.kind == Event::Kind::None) { break; }
		if (event.kind == Event::Kind::Decide) { Decide(NextGroup(), event.time, played); }
		if (event.kind == Event::Kind::Hide) {
			const DaijiroLaneState::Hide hide = state.hides.front();
			state.hides.erase(state.hides.begin());
			HideLane(hide);
		}
		if (event.kind == Event::Kind::Section) {
			session_.sections.Pass(cd);
			++passed.sections;
		}
		if (event.kind == Event::Kind::Hold) {
			if (cd.OnOwnLane(cd.TJANoteDatas[(size_t)holds_[passed.holds]])) { cd.LevelHold = true; }
			++passed.holds;
		}
	}
	state.updated = cd.NowTime;
}

std::optional<double> DaijiroBranches::NextStop(double now) {
	const ChartData& cd = session_.chart;
	const auto& notes = cd.TJANoteDatas;
	const double updated = cd.DaijiroLane.updated;
	std::optional<double> stop;
	if (cd.NowBranchFlag != BranchType::Null) {
		CollectHolds();
		const Event event = Next(PassedBefore(updated), now);
		if (event.kind != Event::Kind::None) { stop = (std::max)(event.time, updated); }
	}
	for (const int i : session_.index.RollNotes()) {
		const TJANoteData& roll = notes[(size_t)i];
		if (!roll.RollFlag && roll.BalloonFlag != 1) { continue; }
		const double end = notes[roll.RollEndIndex].AbsTime;
		if (end >= updated && end < stop.value_or(now)) { stop = end; }
	}
	return stop;
}

DaijiroBranches::Passed DaijiroBranches::PassedBefore(double time) const {
	const auto& notes = session_.chart.TJANoteDatas;
	const auto hold = std::partition_point(holds_.begin(), holds_.end(), [&](int i) { return notes[(size_t)i].AbsTime < time; });
	return Passed{ session_.sections.CountBefore(time), (size_t)(hold - holds_.begin()) };
}

DaijiroBranches::Event DaijiroBranches::Next(const Passed& passed, double before) const {
	const ChartData& cd = session_.chart;
	Event next{ Event::Kind::None, before };
	const auto consider = [&](Event::Kind kind, double time) { // (同じ時刻なら、先に見たほう)
		if (time < next.time) { next = Event{ kind, time }; }
	};
	if (const int group = NextGroup(); group >= 0) { consider(Event::Kind::Decide, DecisionTime(cd.BranchDatas[(size_t)group], before)); }
	if (!cd.DaijiroLane.hides.empty()) { consider(Event::Kind::Hide, cd.DaijiroLane.hides.front().time); }
	if (passed.sections < session_.sections.Count()) { consider(Event::Kind::Section, session_.sections.StartAt(passed.sections)); }
	if (passed.holds < holds_.size()) { consider(Event::Kind::Hold, cd.TJANoteDatas[(size_t)holds_[passed.holds]].AbsTime); }
	return next;
}

void DaijiroBranches::SkipToNow() {
	ChartData& cd = session_.chart;
	cd.DaijiroLane = DaijiroLaneState();
	cd.LevelHold = false; // (停止中の表示用に付いていることがある)
	for (DaijiroRange& range : cd.DaijiroRanges) {
		range.Kept.reset();
		range.ChangedBy = -1;
	}
	Advance(false);
	++cd.BranchRevision;
	++cd.DaijiroShownRevision;
}

int DaijiroBranches::NextGroup() const {
	const ChartData& cd = session_.chart;
	if (cd.LevelHold) { return -1; }
	const auto next = std::find_if(cd.BranchDatas.begin(), cd.BranchDatas.end(), [](const BranchData& branch) { return branch.Start; });
	return next != cd.BranchDatas.end() ? (int)(next - cd.BranchDatas.begin()) : -1;
}

double DaijiroBranches::DecisionTime(const BranchData& branch, double before) const {
	const ChartData& cd = session_.chart;
	const DaijiroLaneState& state = cd.DaijiroLane;
	const double due = (std::max)(branch.AbsTime, state.decided + DaijiroEnvironment::FrameLength);
	if (branch.Type != IfBranchType::Roll || due >= before) { return due; } // (まだ先なら、連打は見なくてよい)
	// 達人の数に届いたら、すぐに決める (数えたのは前に進めたときまで)
	if ((double)cd.BranchRoll >= branch.MasterBranch) { return (std::max)(due, state.updated); }
	return (std::max)(due, LastRollEnd(branch));
}

double DaijiroBranches::LastRollEnd(const BranchData& branch) const {
	const ChartData& cd = session_.chart;
	const auto& notes = cd.TJANoteDatas;
	double last = -std::numeric_limits<double>::infinity();
	for (const int i : session_.index.RollNotes()) {
		const TJANoteData& roll = notes[(size_t)i];
		const TJANoteData* end = EndOf(notes, i);
		if (!IsRollType(roll.Type) || end == nullptr) { continue; }
		if (!roll.RollFlag && !cd.CanRoll(roll)) { continue; }
		if (end->DaijiroTime < branch.DaijiroTime) { last = (std::max)(last, end->AbsTime); }
	}
	return last;
}

double DaijiroBranches::HighestValue(const BranchData& branch, double at) const {
	constexpr double kInfinity = std::numeric_limits<double>::infinity();
	constexpr double kJudgeMargin = 0.5; // (秒。早く・遅く叩いた音符の分。判定の幅は設定で変えられるので、広めにみる)
	const ChartData& cd = session_.chart;
	const auto& notes = cd.TJANoteDatas;
	const bool score = branch.Type == IfBranchType::Score; // (点数は、連打・風船も音符も数え、#SECTION では 0 に戻らない)
	const size_t sections = score ? 0 : session_.sections.CountBefore(at);
	const double from = sections > 0 ? session_.sections.StartAt(sections - 1) : -kInfinity;
	if (branch.Type != IfBranchType::Parfect) {
		const auto& rolls = session_.index.RollNotes();
		const bool any = std::any_of(rolls.begin(), rolls.end(), [&](int i) {
			const TJANoteData& roll = notes[(size_t)i];
			const TJANoteData* end = EndOf(notes, i);
			return (score || IsRollType(roll.Type)) && end != nullptr && end->DaijiroTime > roll.DaijiroTime // (長さがちょうど 0 なら叩けない)
				&& cd.OnPlayableBranch(roll) && roll.AbsTime < at && end->AbsTime > from;
		});
		if (any) { return kInfinity; }
	}
	if (branch.Type == IfBranchType::Roll) { return 0; }
	const bool any = std::any_of(notes.begin(), notes.end(), [&](const TJANoteData& note) {
		return note.Type >= '1' && note.Type <= '4' && cd.OnPlayableBranch(note) && note.AbsTime < at + kJudgeMargin && note.AbsTime > from - kJudgeMargin;
	});
	return !any ? 0 : score ? kInfinity : 100;
}

BranchType DaijiroBranches::Destination(const BranchData& branch) const {
	const ChartData& cd = session_.chart;
	double value = 0;
	switch (branch.Type) {
	case IfBranchType::Parfect: value = cd.BranchRate; break;
	case IfBranchType::Roll:    value = (double)cd.BranchRoll; break;
	case IfBranchType::Score:   value = (double)cd.Score; break;
	default: return cd.NowBranchFlag;
	}
	return LaneAt(branch, value);
}

void DaijiroBranches::Decide(int group, double at, bool played) {
	ChartData& cd = session_.chart;
	BranchData& branch = cd.BranchDatas[(size_t)group];
	const BranchType next = played ? Destination(branch) : ForcedLane(branch, HighestValue(branch, at)).value_or(cd.NowBranchFlag);
	branch.Chosen = next;
	branch.BranchFlag = false;
	branch.Start = false;
	cd.DaijiroLane.decided = at;
	if (next != cd.NowBranchFlag) { Switch(group, next, at); }
}

void DaijiroBranches::Switch(int group, BranchType next, double at) {
	ChartData& cd = session_.chart;
	DaijiroLaneState& state = cd.DaijiroLane;
	const BranchType previous = cd.NowBranchFlag;
	const double start = cd.BranchDatas[(size_t)group].DaijiroTime;
	for (TJANoteData& note : cd.TJANoteDatas) {
		if (note.BranchBlock < 0) { continue; }
		const bool playable = note.DaijiroTime >= start ? cd.LaneOf(note) == next : cd.OnPlayableBranch(note);
		note.SetBranch(playable ? BranchType::Null : BranchType::NotDisplay);
	}
	for (DaijiroRange& range : cd.DaijiroRanges) {
		const bool shown = range.Shows(previous);
		if (range.LastTime < start) {
			range.Kept = shown;
			continue;
		}
		range.Kept.reset();
		if (range.Shows(next) != shown) { range.ChangedBy = group; }
	}

	// 段の動きは決めた時刻から (前のコマより前なら、今から)
	const double moved = at < state.updated ? cd.NowTime : at;
	session_.anim[Anim::Branch] = moved;
	state.previous = previous;
	state.switched = moved;
	cd.NowBranchAnimation = BranchDirector::TransitionOf(previous, next);
	cd.DaijiroAnimationGroup = group;
	cd.NowBranchFlag = next;
	state.hidden = false;
	state.hides.push_back({ moved + DaijiroEnvironment::BranchAnimationDelay + DaijiroEnvironment::BranchAnimationDuration, previous, start });
	++cd.BranchRevision; // (ノーツの IsBranch が書き換わった)
	++cd.DaijiroShownRevision;
}

void DaijiroBranches::HideLane(const DaijiroLaneState::Hide& hide) {
	ChartData& cd = session_.chart;
	for (DaijiroRange& range : cd.DaijiroRanges) {
		if (!(range.Branch == hide.lane && range.LastTime >= hide.start && range.Shows(cd.NowBranchFlag))) { continue; }
		range.Kept = false;
		range.ChangedBy = -1; // (段の切り替えの動きとは別に、その場で消える)
	}
	if (hide.lane == cd.NowBranchFlag) { cd.DaijiroLane.hidden = true; }
	++cd.DaijiroShownRevision;
}

void DaijiroBranches::CollectHolds() {
	if (revision_ == session_.index.BuildRevision()) { return; }
	revision_ = session_.index.BuildRevision();
	holds_.clear();
	const auto& notes = session_.chart.TJANoteDatas;
	for (int i = 0; i < (int)notes.size(); ++i) {
		if (notes[(size_t)i].LevelHold && std::isfinite(notes[(size_t)i].AbsTime)) { holds_.push_back(i); }
	}
	std::stable_sort(holds_.begin(), holds_.end(), [&](int a, int b) { return notes[(size_t)a].AbsTime < notes[(size_t)b].AbsTime; });
}

} // namespace tmg
