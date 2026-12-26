#include "Play/NoteProgress.h"
#include "Config/GameConfig.h"
#include "Play/PlaySession.h"

namespace tmg {

NoteProgress::NoteProgress(PlaySession& session, const GameConfig& config)
	: session_(session), config_(config), now_(session.chart.NowTime), lastNow_(now_) {
	autoSince_ = now_; // (初めからオートなら、最初のゲーム処理が遅れても、始めた時刻からの音符はオートが叩く。手で叩くなら SetAutoPlay が消す)
}

void NoteProgress::SetAutoPlay(bool autoPlay) {
	if (!autoPlay) { autoSince_.reset(); }
	else if (!autoSince_) { autoSince_ = session_.chart.NowTime; } // (途中でオートに切り替えた: ここまでに不可の幅を過ぎた音符は、手で叩き逃したもの)
}

double NoteProgress::MissLine() const {
	const ChartData& cd = session_.chart;
	const double from = autoSince_ && !cd.Daijiro() ? (std::min)(*autoSince_, cd.NowTime) : cd.NowTime;
	return from - config_.JudgeBadSec(); // (旧実装と同じ式)
}

void NoteProgress::Update(bool editMode, double cursorTime) {
	ChartData& cd = session_.chart;
	int activeRolls = 0;
	int activeBalloons = 0;

	if (editMode) {
		needFullPass_ = true; // 再生を始めた最初のティックは全ノーツを処理する (旧実装どおり)
		cd.ForEachNoteList([&](const auto& notes) { ApplyEditBoundary(notes, cursorTime); });
	}
	else {
		cd.ForEachNoteList([&](const auto& notes) { UpdatePlay(notes, activeRolls, activeBalloons); });
	}
	if (cd.IsTja() || cd.IsTmg()) {
		cd.NowActiveRollNum = activeRolls;
		cd.NowActiveBalloonNum = activeBalloons;
	}
}

// 演奏中: 前のティックからの差分だけを処理する (クラスの説明を参照)
template<class Note>
void NoteProgress::UpdatePlay(const std::vector<Note>& notes, int& activeRolls, int& activeBalloons) {
	ChartData& cd = session_.chart;
	NoteIndex& index = session_.index;
	index.Refresh(cd);
	const NoteIndex::TimeList& all = index.All();
	if (cd.NowTime != now_) {
		lastNow_ = now_;
		now_ = cd.NowTime;
	}

	// 全ノーツを処理し直す: 演奏を始めた最初のティック・分岐が決まった後 (索引が作り直された)
	if (needFullPass_ || indexRevision_ != index.Revision()) {
		// 太鼓さん大次郎の再現では、分岐が決まって判定できるようになったノーツのうち、前のティックまでに不可の幅を過ぎていたものは
		// 見逃しにしない (そのノーツは時刻を過ぎたときに判定できなかった。大次郎では後から不可にならない)
		missFloor_ = cd.Daijiro() && !needFullPass_ ? lastMissLine_ : -DBL_MAX;
		needFullPass_ = false;
		indexRevision_ = index.Revision();
		for (int i = 0; i < (int)notes.size(); ++i) {
			AdvanceNote<Note>(i, activeRolls, activeBalloons);
		}
		missFloor_ = -DBL_MAX;
		passCursor_ = all.CountBefore(cd.NowTime);
		lastMissLine_ = MissLine();
		missCursor_ = all.CountBefore(lastMissLine_);
		return;
	}

	// このティックで状態が変わりうるノーツ:
	//   - 時刻を過ぎたもの (通過済み・連打の開始)
	//   - 不可の幅を過ぎたもの (見逃しの不可)
	//   - 連打・風船すべて (有効数を毎ティック数え直し、終点を過ぎたら終わる)
	// 現在時刻は演奏中は戻らないので、時刻順の一覧を先頭から読み進めるだけでよい
	events_.clear();
	const double now = cd.NowTime;
	while (passCursor_ < all.Size() && all.TimeAt(passCursor_) < now) {
		events_.push_back(all.NoteAt(passCursor_++));
	}
	const double missLine = MissLine();
	lastMissLine_ = missLine;
	while (missCursor_ < all.Size() && all.TimeAt(missCursor_) < missLine) {
		events_.push_back(all.NoteAt(missCursor_++));
	}
	events_.insert(events_.end(), index.RollNotes().begin(), index.RollNotes().end());

	// 旧実装と同じく配列の順に処理する (不可の数え方の順序が変わらないように)
	std::sort(events_.begin(), events_.end());
	events_.erase(std::unique(events_.begin(), events_.end()), events_.end());
	for (int i : events_) {
		AdvanceNote<Note>(i, activeRolls, activeBalloons);
	}
}

// 譜面制作モードで停止中: カーソルより前は判定済み (再生しても不可にならない)、以降は未判定
template<class Note>
void NoteProgress::ApplyEditBoundary(const std::vector<Note>& notes, double cursorTime) {
	std::vector<NoteState>& states = session_.chart.NoteStates;
	for (size_t i = 0; i < notes.size(); ++i) {
		NoteState& state = states[i];
		state.hit = notes[i].AbsTime < cursorTime;
		state.rolling = false;
		state.balloon = BalloonPhase::Waiting;
	}
}

void NoteProgress::UpdateRates() {
	ChartData& cd = session_.chart;
	// 全体の精度は、判定したノーツがあればいつも計算する (前は分岐用の数が 0 の間 (#SECTION の直後など) は止まっていて、
	// 結果画面・デバッグ表示の精度が古いままになることがあった)
	if (cd.HitNote() != 0) { cd.Rate = (cd.Good + (cd.Ok / 2.)) / (double)cd.HitNote() * 100; }
	// 分岐用の精度は今までどおり (分岐の決め方に効くので変えない)
	if (cd.BranchHitNote() != 0) {
		cd.BranchRate = (cd.BranchGood + (cd.BranchOk / 2.)) / (double)cd.BranchHitNote() * 100;
	}
}

template<class Note>
bool NoteProgress::RollEnded(int index) const {
	const ChartData& cd = session_.chart;
	const Note& roll = cd.Notes<Note>()[(size_t)index];
	const Note& end = cd.Notes<Note>()[roll.RollEndIndex];
	const bool passed = end.AbsTime < cd.NowTime;
	if constexpr (std::is_same_v<Note, TJANoteData>) {
		if (cd.Daijiro() && roll.RollEndIndex > 0) {
			// 太鼓さん大次郎の再現: 長さがちょうど 0 なら叩けない。1 コマより短くても、始まりから 1 コマの間 (1 コマより長いティックでは、始まりを過ぎた最初のティック) は叩ける
			if (end.DaijiroTime <= roll.DaijiroTime) { return true; }
			const bool going = cd.NoteStates[(size_t)index].Going();
			const bool firstFrame = going && cd.NowTime <= roll.AbsTime + DaijiroEnvironment::FrameLength;
			return passed && !firstFrame && roll.AbsTime < lastNow_;
		}
	}
	return passed;
}

template<class Note>
void NoteProgress::AdvanceNote(int index, int& activeRolls, int& activeBalloons) {
	ChartData& cd = session_.chart;
	const Note& item = cd.Notes<Note>()[(size_t)index];
	NoteState& state = cd.NoteStates[(size_t)index];
	const bool onBranch = cd.OnPlayableBranch(index);
	auto judgeable = [&] { return !state.Settled() && !item.DummyFlag && onBranch; };

	// 見逃し → 不可
	if (item.AbsTime < MissLine() && item.AbsTime >= missFloor_ && item.Type >= '1' && item.Type <= '4' && judgeable()) {
		// 分岐用の成績はノーツの時刻の区間に数える (区切りの後のノーツを先に叩いていたら、前の区間の見逃しは数えない。BranchSections)
		session_.AwardBad(session_.sections.Enter(cd, item.AbsTime));
		state.hit = true;
	}

	// 太鼓さん大次郎の再現: 連打・風船は、今の段が自分の段でなければ始まらない。始まった後は、段が変わっても続く
	const bool canRoll = cd.CanRoll(index) || (onBranch && state.Going());
	if (cd.Daijiro() && !canRoll) {
		state.rolling = false;
		if (state.balloon == BalloonPhase::Open) { state.balloon = BalloonPhase::Waiting; }
	}

	// 連打・風船の区間内かどうか
	if (item.AbsTime < cd.NowTime && judgeable() && canRoll) {
		if (IsRollType(item.Type)) {
			const bool ended = RollEnded<Note>(index);
			state.rolling = !ended;
			if (!ended) { activeRolls++; }
		}
		if (IsBalloonType(item.Type)) {
			const bool ended = RollEnded<Note>(index);
			// (太鼓さん大次郎の再現では、叩けないうちに終わった風船は、叩ける段に変わっても終わったことにならない。流れたまま残る)
			const bool missed = cd.Daijiro() && ended && state.balloon == BalloonPhase::Waiting && item.AbsTime < lastNow_;
			if (!missed) { state.balloon = ended ? BalloonPhase::Over : BalloonPhase::Open; }
			if (!ended) { activeBalloons++; }
		}
	}
	// #SECTION の分岐用の成績のリセットは、時刻を過ぎたときではなく、区切りの後の出来事を数える瞬間に行う (BranchSections)。
	// BMSCROLL/HBSCROLL の見え方は位置にだけ効くので、描画の時刻で NoteTimeline が決める
}

} // namespace tmg
