#include "Play/BranchDirector.h"
#include "Play/PlaySession.h"

namespace tmg {

void BranchDirector::Update() {
	ChartData& cd = session_.chart;
	if (cd.Daijiro()) {
		daijiro_.Update();
		return;
	}
	cd.ForEachNoteList([&]<class Note>(std::vector<Note>&) { UpdateFor<Note>(); });
}

std::optional<double> BranchDirector::NextStop(double now) {
	return session_.chart.Daijiro() ? daijiro_.NextStop(now) : std::nullopt;
}

template<class Note>
void BranchDirector::UpdateFor() {
	ChartData& cd = session_.chart;
	if (cd.NowBranchFlag == BranchType::Null || cd.LevelHold) { return; }

	for (size_t group = 0; group < cd.BranchDatas.size(); ++group) {
		BranchData& branch = cd.BranchDatas[group];
		if (!(branch.AbsTime < cd.NowTime && branch.Start)) { continue; }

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
		if (next) { branch.Chosen = *next; }
		++cd.BranchRevision; // ノーツの IsBranch が書き換わった

		// 段の切り替えのアニメーション
		if (next) {
			cd.NowBranchAnimation = TransitionOf(cd.NowBranchFlag, *next);
			cd.NowBranchFlag = *next;
		}

		branch.BranchFlag = false;
		branch.Start = false;
		session_.anim[Anim::Branch] = session_.anim[Anim::NowTime];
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
		BranchData& branch = cd.BranchDatas[group];
		if (!(branch.AbsTime < time && branch.Start)) { continue; }
		cd.ForEachNoteList([&]<class Note>(std::vector<Note>&) { SettleNotesBefore<Note>((int)group); });
		++cd.BranchRevision;
		branch.BranchFlag = false;
		branch.Start = false;
	}
}

// 分岐区間より前のノーツを確定させる: 選ばれなかった分岐は非表示、選ばれた分岐は共通扱い
template<class Note>
void BranchDirector::SettleNotesBefore(int group) {
	ChartData& cd = session_.chart;
	const double startTime = cd.BranchDatas[(size_t)group].StartTime;
	// 前の分岐の段の終わりに置いた、命令だけの空白の音符 (パーサーの EnterBranch)。段の終わりの時刻は、この分岐の始まりの時刻と同じ
	constexpr double kSameTime = 1e-6; // (秒。段ごとに足した時刻の丸めの分)
	const auto closesEarlierBranch = [&](const Note& note) {
		const int own = cd.BranchGroupOf(note);
		return own >= 0 && own < group && note.Type == '0' && !note.Barline && note.AbsTime <= startTime + kSameTime;
	};
	for (auto& note : cd.Notes<Note>()) {
		if (note.AbsTime >= startTime && !closesEarlierBranch(note)) { continue; }
		if (!cd.OnPlayableBranch(note)) {
			note.HitFlag = true;
			note.SetBranch(BranchType::NotDisplay);
		}
		else if (note.IsBranch == cd.NowBranchFlag) {
			note.SetBranch(BranchType::Null);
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
