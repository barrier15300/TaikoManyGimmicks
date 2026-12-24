#include "Play/BranchDirector.h"
#include "Play/PlaySession.h"

namespace tmg {

void BranchDirector::Update() {
	ChartData& cd = session_.chart;
	cd.ForEachNoteList([&]<class Note>(std::vector<Note>&) { UpdateFor<Note>(); });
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

		// 分岐の開始より前のノーツは、今の (直前の) 分岐で確定させる。
		// 太鼓さん大次郎の再現では、この #BRANCHSTART に書かれたノーツだけを確定する (SettleDaijiroGroup)
		const bool daijiro = cd.Environment == GameEnvironment::Taikodaijiro && cd.TJAChartFlag;
		if constexpr (!std::is_same_v<Note, TMGNoteData>) {
			if (daijiro) {
				if (next) { SettleDaijiroGroup((int)group, branch.StartTime, *next); }
			}
			else { SettleNotesBefore<Note>((int)group); }
		}
		else { SettleNotesBefore<Note>((int)group); }
		if (next) { branch.Chosen = *next; }
		++cd.BranchRevision; // ノーツの IsBranch が書き換わった

		// 段の切り替えのアニメーション。太鼓さん大次郎の再現では、分岐が変わったときだけ始める
		// (大次郎用の譜面は同じ分岐を選ぶ #BRANCHSTART が続けて決まることが多く、そのたびに「変わらない」で上書きすると
		//  始まったばかりのアニメーションが消える)
		const bool restartAnimation = !daijiro || (next && *next != cd.NowBranchFlag);
		if (next) {
			if (restartAnimation) {
				if constexpr (!std::is_same_v<Note, TMGNoteData>) {
					if (daijiro) { LeaveWithPreviousLane((int)group); }
				}
				cd.NowBranchAnimation = TransitionOf(cd.NowBranchFlag, *next);
				cd.DaijiroAnimationGroup = daijiro ? (int)group : -1;
			}
			else if constexpr (!std::is_same_v<Note, TMGNoteData>) {
				if (daijiro) { KeepDummiesOnLane((int)group, *next); }
			}
			cd.NowBranchFlag = *next;
		}

		branch.BranchFlag = false;
		branch.Start = false;
		if (restartAnimation) { session_.anim[Anim::Branch] = session_.anim[Anim::NowTime]; }
	}
}

void BranchDirector::SkipBefore(double time) {
	ChartData& cd = session_.chart;
	if (cd.NowBranchFlag == BranchType::Null) { return; }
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

// 太鼓さん大次郎: 分岐を決めたときの確定 (group はこの #BRANCHSTART の添字、chosen は選んだ分岐、直前の分岐は今の NowBranchFlag)
//   この #BRANCHSTART に書かれたノーツ:
//     - 開始より前に置かれたもの (負の #DELAY で前へ出たもの): 直前の分岐と同じ記号なら判定する (共通にする)。
//       選んだ分岐の記号で直前と違えば、表示するが判定しないダミー。どちらでもなければ表示しない
//     - 開始から後のもの: 選んだ分岐のものは判定する (共通にする。後の #BRANCHSTART で分岐が変わっても判定する)。
//       ただし重なりに使う 8 は、表示している分岐のときだけ表示する (共通にすると、いつも重なって手前のノーツを隠す)。ほかは表示しない
//   ほかの #BRANCHSTART に書かれたノーツ・分岐の外のノーツで、この #BRANCHSTART の開始より前にあるもの:
//     - 直前の分岐と同じ記号なら判定する (共通にする。大次郎の再現でないときと同じ)
//     - 違う記号なら判定しない。表示は消さずに、そのノーツの #BRANCHSTART で分岐を決めるときに決める
//       (時刻で区切って表示を消すと、後の #BRANCHSTART でダミーとして見えるはずの絵が消える)
// 太鼓さん大次郎の再現: 段が切り替わるとき、切り替え元の段に書かれたダミー (時刻を過ぎても見えているノーツ。
// 前の #BRANCHSTART で DummyFlag にしたもの) は、切り替え元の段と一緒に抜けていき、その後は見えない
// (切り替えの後も新しい段に残すと、ノーツが二重に見える)
// ただし、間の #BRANCHSTART が同じ段をもう一度選んで共通にしたダミー (KeepDummiesOnLane) は抜けていかず、そのまま見えている
// (止まって見える大きな音符の組が、段を選び直すたびに入れ替わる譜面がある)
void BranchDirector::LeaveWithPreviousLane(int group) {
	ChartData& cd = session_.chart;
	const BranchType previous = cd.NowBranchFlag;
	for (TJANoteData& note : cd.TJANoteDatas) {
		if (!note.DummyFlag || note.DaijiroKeptDummy || note.IsBranch != BranchType::Null || note.WrittenBranch != previous || cd.BranchGroupOf(note) == group) { continue; }
		note.SetBranch(BranchType::NotDisplay);
		note.DaijiroLeaveGroup = group;
	}
}

void BranchDirector::KeepDummiesOnLane(int group, BranchType lane) {
	ChartData& cd = session_.chart;
	for (TJANoteData& note : cd.TJANoteDatas) {
		if (!note.DummyFlag || note.IsBranch != BranchType::Null || note.WrittenBranch != lane || cd.BranchGroupOf(note) < 0 || cd.BranchGroupOf(note) >= group) { continue; }
		note.DaijiroKeptDummy = true;
	}
}

void BranchDirector::SettleDaijiroGroup(int group, double startTime, BranchType chosen) {
	ChartData& cd = session_.chart;
	const BranchType previous = cd.NowBranchFlag;
	for (TJANoteData& note : cd.TJANoteDatas) {
		if (note.IsBranch == BranchType::Null || note.IsBranch == BranchType::NotDisplay) { continue; }
		if (cd.BranchGroupOf(note) != group) {
			if (note.AbsTime >= startTime) { continue; }
			if (note.IsBranch == previous) { note.SetBranch(BranchType::Null); }
			else { note.DummyFlag = true; }
			continue;
		}
		if (note.AbsTime < startTime) {
			if (note.IsBranch == chosen && note.IsBranch != previous) {
				note.DummyFlag = true;
				note.SetBranch(BranchType::Null);
			}
			else if (note.IsBranch == previous) { note.SetBranch(BranchType::Null); }
			else {
				note.HitFlag = true;
				note.SetBranch(BranchType::NotDisplay);
			}
		}
		else if (note.IsBranch == chosen) {
			if (note.Type != '8') { note.SetBranch(BranchType::Null); }
		}
		else {
			note.HitFlag = true;
			note.SetBranch(BranchType::NotDisplay);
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
