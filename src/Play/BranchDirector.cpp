#include "Play/BranchDirector.h"
#include "Play/PlaySession.h"

namespace tmg {

void BranchDirector::Update() {
	ChartData& cd = session_.chart;
	if (cd.Daijiro()) {
		daijiro_.Update();
		return;
	}
	cd.ForEachNoteList([&]<class Note>(const std::vector<Note>&) { UpdateFor<Note>(); });
}

std::optional<double> BranchDirector::NextStop(double now) {
	const ChartData& cd = session_.chart;
	if (cd.Daijiro()) { return daijiro_.NextStop(now); }
	if (cd.NowBranchFlag == BranchType::Null || cd.LevelHold) { return std::nullopt; }
	std::optional<double> stop;
	for (size_t group = 0; group < cd.BranchDatas.size(); ++group) {
		// (演奏は時刻 0 から始まる。それより前のものは時刻 0 でまとめて、書かれた順に決める)
		const double time = (std::max)(cd.BranchDatas[group].AbsTime, 0.0);
		if (!cd.BranchStates[group].decided && time < stop.value_or(now)) { stop = time; }
	}
	return stop;
}

// (画面に出す LevelHold は NoteTimeline も描くときに付けるが、分岐を決めるほうは、描くコマの時刻で変わらないように、ここで判定時刻と比べる)
template<class Note>
bool BranchDirector::HoldPassed(double time) const {
	const ChartData& cd = session_.chart;
	const auto& notes = cd.Notes<Note>();
	const std::vector<int>& events = session_.index.EventNotes();
	return std::any_of(events.begin(), events.end(), [&](int i) {
		const Note& note = notes[(size_t)i];
		return note.LevelHold && note.AbsTime < time && cd.OnPlayableBranch(i);
	});
}

template<class Note>
void BranchDirector::UpdateFor() {
	ChartData& cd = session_.chart;
	if (cd.NowBranchFlag == BranchType::Null || cd.LevelHold) { return; }

	for (size_t group = 0; group < cd.BranchDatas.size(); ++group) {
		const BranchData& branch = cd.BranchDatas[group];
		BranchState& state = cd.BranchStates[group];
		if (!(branch.AbsTime < cd.NowTime && !state.decided)) { continue; }
		if (HoldPassed<Note>(branch.AbsTime)) {
			cd.LevelHold = true;
			return;
		}

		// 判定時刻までにある #SECTION の区切りを済ませる (区切りの後に数えた出来事が無くても、そこで成績をリセットしたことにする)
		session_.sections.Enter(cd, branch.AbsTime);
		std::optional<double> value;
		switch (branch.Type) {
		case IfBranchType::Parfect: value = cd.BranchRate; break;   // 精度
		case IfBranchType::Roll:    value = (double)cd.BranchRoll; break;  // 連打数
		case IfBranchType::Score:   value = (double)cd.BranchScore; break; // スコア (良・可で加算、#SECTION でリセット)
		default: break;
		}
		const std::optional<BranchType> next = value ? std::optional<BranchType>(Decide(*value, branch)) : std::nullopt;

		// 分岐の開始より前のノーツは、今の (直前の) 分岐で確定させる
		SettleNotesBefore<Note>((int)group);
		state.chosen = next.value_or(cd.NowBranchFlag);
		++cd.BranchRevision; // ノーツの NoteState::branch が書き換わった

		// 段の切り替えのアニメーション
		if (next) {
			cd.NowBranchAnimation = TransitionOf(cd.NowBranchFlag, *next);
			cd.NowBranchFlag = *next;
		}

		state.decided = true;
		session_.anim[Anim::Branch] = cd.NowTime; // (この #BRANCHSTART で区切った時刻。NextStop)
	}
}

void BranchDirector::SkipBefore(double time) {
	ChartData& cd = session_.chart;
	if (cd.NowBranchFlag == BranchType::Null) { return; }
	if (cd.Daijiro()) {
		daijiro_.SkipToNow();
		return;
	}
	for (size_t group = 0; group < cd.BranchDatas.size(); ++group) {
		BranchState& state = cd.BranchStates[group];
		if (!(cd.BranchDatas[group].AbsTime < time && !state.decided)) { continue; }
		cd.ForEachNoteList([&]<class Note>(const std::vector<Note>&) { SettleNotesBefore<Note>((int)group); });
		state.chosen = cd.NowBranchFlag;
		++cd.BranchRevision;
		state.decided = true;
	}
}

// 分岐区間より前のノーツを確定させる: 選ばれなかった分岐は非表示、選ばれた分岐は共通扱い
template<class Note>
void BranchDirector::SettleNotesBefore(int group) {
	ChartData& cd = session_.chart;
	const double startTime = cd.BranchDatas[(size_t)group].StartTime;
	// 前の分岐の段の終わりに置いた、命令だけの空白の音符 (パーサーの EnterBranch)。段の終わりの時刻は、この分岐の始まりの時刻と同じ
	constexpr double kSameTime = 1e-6; // (秒。段ごとに足した時刻の丸めの分)
	const auto closesEarlierBranch = [&](const Note& note, const NoteState& state) {
		const int own = cd.BranchGroupOf(note);
		return own >= 0 && own < group && (note.Type == '0' || state.gone) && !note.Barline && note.AbsTime <= startTime + kSameTime;
	};
	const auto& notes = cd.Notes<Note>();
	for (size_t i = 0; i < notes.size(); ++i) {
		NoteState& state = cd.NoteStates[i];
		if (notes[i].AbsTime >= startTime && !closesEarlierBranch(notes[i], state)) { continue; }
		if (!cd.OnPlayableBranch((int)i)) {
			state.hit = true;
			state.branch = BranchType::NotDisplay;
		}
		else {
			state.branch = BranchType::Null;
		}
	}
}

BranchType BranchDirector::Decide(double value, const BranchData& branch) {
	if (branch.ExpertBranch > value) { return BranchType::Normal; }
	if (branch.MasterBranch > value) { return BranchType::Expert; }
	return BranchType::Master;
}

ABranchType BranchDirector::TransitionOf(BranchType from, BranchType to) {
	switch (to) {
	case BranchType::Normal:
		return from == BranchType::Expert ? ABranchType::Expert_Normal : from == BranchType::Master ? ABranchType::Master_Normal : ABranchType::Null;
	case BranchType::Expert:
		return from == BranchType::Normal ? ABranchType::Normal_Expert : from == BranchType::Master ? ABranchType::Master_Expert : ABranchType::Null;
	case BranchType::Master:
		return from == BranchType::Normal ? ABranchType::Normal_Master : from == BranchType::Expert ? ABranchType::Expert_Master : ABranchType::Null;
	default:
		return ABranchType::Null;
	}
}

} // namespace tmg
