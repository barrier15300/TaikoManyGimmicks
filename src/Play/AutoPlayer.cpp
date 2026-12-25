#include "Play/AutoPlayer.h"
#include "Config/GameConfig.h"
#include "Play/PlaySession.h"
#include "Skin/Skin.h"

namespace tmg {

void AutoPlayer::Update() {
	ChartData& cd = session_.chart;
	cd.ForEachNoteList([&]<class Note>(std::vector<Note>&) { UpdateFor<Note>(); });
}

double AutoPlayer::Until() const {
	const ChartData& cd = session_.chart;
	return cd.Daijiro() ? cd.NowTime : cd.NowTime - SameTime;
}

template<class Note>
void AutoPlayer::UpdateFor() {
	ChartData& cd = session_.chart;
	auto& notes = cd.Notes<Note>();
	NoteIndex& index = session_.index;
	index.Refresh(cd);
	if (indexRevision_ != index.Revision()) { // 分岐が決まって一覧が作り直された
		indexRevision_ = index.Revision();
		doneCursor_.fill(0);
	}

	events_.clear();
	for (int l = 0; l < index.OnBranchListCount(); ++l) {
		const NoteIndex::TimeList& list = index.OnBranchList(l);
		size_t& done = doneCursor_[l];
		// 先頭から「もう叩かれることのないノーツ」を読み飛ばす (叩いた・普通の音符でない・ダミー。どれも元に戻らない)
		while (done < list.Size()) {
			const Note& note = notes[list.NoteAt(done)];
			const bool finished = note.HitFlag || note.DummyFlag || !(note.Type >= '1' && note.Type <= '4') || TooLate(note);
			if (!finished) { break; }
			++done;
		}
		// 時刻を過ぎたものが候補 (このティックですべて叩かれるので、次のティックでは読み飛ばされる)
		for (size_t k = done; k < list.Size() && list.TimeAt(k) < Until(); ++k) {
			events_.push_back(list.NoteAt(k));
		}
	}
	std::sort(events_.begin(), events_.end());
	events_.erase(std::unique(events_.begin(), events_.end()), events_.end());
	for (int i : events_) {
		ProcessNote(notes[i]);
	}
	BeginRolls();
	if (config_.RollSpeed > 0) {
		if (cd.Daijiro()) { HitDaijiroRolls(); }
		else { HitRolls<Note>(); }
	}
	lastTime_ = cd.NowTime;
}

// 太鼓さん大次郎の再現では、不可の幅より前に過ぎた音符は叩かない (人が叩けない音符。分岐を決めて後から判定できるようになった、
// 負の #DELAY で遠い過去に置かれた音符など。大次郎ではその音符を叩いたことにならない)
template<class Note>
bool AutoPlayer::TooLate(const Note& note) const {
	const ChartData& cd = session_.chart;
	return cd.Daijiro() && note.AbsTime < cd.NowTime - config_.JudgeBadSec();
}

template<class Note>
void AutoPlayer::ProcessNote(Note& note) {
	ChartData& cd = session_.chart;
	const bool onBranch = cd.OnPlayableBranch(note);
	const bool reached = note.AbsTime < Until() && !note.HitFlag && !note.DummyFlag && onBranch && !TooLate(note);
	const bool isNormalNote = note.Type >= '1' && note.Type <= '4';

	if (reached && isNormalNote) {
		HitNote(note);
	}
}

void AutoPlayer::BeginRolls() {
	if (rollRevision_ == session_.index.BuildRevision()) { return; }
	rollRevision_ = session_.index.BuildRevision();
	nextRollHit_ = -std::numeric_limits<double>::infinity();
	rollNext_.assign(session_.index.RollNotes().size(), std::numeric_limits<double>::quiet_NaN());
	lastTime_ = std::exchange(from_, std::nullopt).value_or(session_.chart.NowTime);
}

template<class Note>
void AutoPlayer::HitRolls() {
	ChartData& cd = session_.chart;
	auto& notes = cd.Notes<Note>();
	const std::vector<int>& rolls = session_.index.RollNotes();
	const double until = Until();
	for (int count = 0; count < MaxRollHitsAtOnce; ++count) {
		const double from = (std::max)(nextRollHit_, lastTime_ - SameTime);
		double at = until; // 次に叩く時刻
		for (int i : rolls) {
			const double first = (std::max)(notes[i].AbsTime, from);
			if (first < at && RollOpen(notes[i], first + SameTime)) { at = first; }
		}
		if (at >= until) { break; }
		const double time = at + SameTime;
		for (int i : rolls) {
			Note& note = notes[i];
			if (!RollOpen(note, time)) { continue; }
			if (IsRollType(note.Type)) { HitRoll(note, time, count == 0); }
			else { HitBalloon(note, time, count == 0); }
		}
		nextRollHit_ = at + 1 / config_.RollSpeed;
	}
}

template<class Note>
bool AutoPlayer::RollOpen(const Note& note, double time) const {
	const ChartData& cd = session_.chart;
	if (!IsRollType(note.Type) && !IsBalloonType(note.Type)) { return false; } // (割れた風船は '0' になっている)
	return note.AbsTime <= time && time < cd.Notes<Note>()[note.RollEndIndex].AbsTime && !note.HitFlag && !note.DummyFlag && cd.CanRoll(note);
}

void AutoPlayer::HitDaijiroRolls() {
	const ChartData& cd = session_.chart;
	const std::vector<int>& rolls = session_.index.RollNotes();
	for (size_t k = 0; k < rolls.size(); ++k) {
		const TJANoteData& note = cd.TJANoteDatas[(size_t)rolls[k]];
		if (note.RollFlag || note.BalloonFlag == 1) { HitDaijiroRoll(rolls[k], rollNext_[k]); }
		else { rollNext_[k] = std::numeric_limits<double>::quiet_NaN(); }
	}
}

void AutoPlayer::HitDaijiroRoll(int index, double& next) {
	ChartData& cd = session_.chart;
	TJANoteData& note = cd.TJANoteDatas[(size_t)index];
	const double end = cd.TJANoteDatas[note.RollEndIndex].AbsTime;
	const double last = end - DaijiroEnvironment::FrameLength / 2 + 1e-6; // (2 打目からは、これより前だけ。1e-6: ちょうど境目なら、足し算の端数によらず叩く)
	const double interval = 1 / config_.RollSpeed;
	int hits = 0;
	const bool started = std::isnan(next);
	if (started) { // 始まったら、すぐに 1 打 (1 コマより短い連打も叩ける)
		next = (std::max)(note.AbsTime, lastTime_) + interval;
		hits = 1;
	}
	for (; next < cd.NowTime && next < last && hits < MaxRollHitsAtOnce; next += interval) { ++hits; }
	if (hits == MaxRollHitsAtOnce) { next = cd.NowTime; }
	// 1 コマより短いくす玉は、残りの打数 (多くて MaxRollHitsAtOnce) を 1 コマで全部叩いて割る
	if (started && note.Type == '9' && end - note.AbsTime < DaijiroEnvironment::FrameLength) { hits = MaxRollHitsAtOnce; }
	if (hits == 0) { return; }

	if (IsRollType(note.Type)) {
		for (int i = 1; i < hits; ++i) {
			session_.AwardRoll(note, cd.NowTime);
			session_.TallyRoll(index, note.Type);
		}
		HitRoll(note, cd.NowTime);
		return;
	}
	for (int i = 1; i < hits && note.BalloonCount > 1; ++i) { session_.AwardBalloon(note, cd.NowTime); }
	HitBalloon(note, cd.NowTime);
}

template<class Note>
void AutoPlayer::FlashMiniTaiko(bool isDon, bool both) {
	AnimationTimers& anim = session_.anim;
	const double now = session_.chart.NowTime;
	const Anim left = isDon ? Anim::MINITAIKO_DON_L : Anim::MINITAIKO_KA_L;
	const Anim right = isDon ? Anim::MINITAIKO_DON_R : Anim::MINITAIKO_KA_R;
	if (both) {
		anim[left] = now;
		anim[right] = now;
	}
	else if (rightHand_) {
		anim[right] = now;
	}
	else {
		anim[left] = now;
	}
}

template<class Note>
void AutoPlayer::HitNote(Note& note) {
	ChartData& cd = session_.chart;
	AnimationTimers& anim = session_.anim;
	const bool isDon = note.Type == '1' || note.Type == '3';
	const bool isBig = note.Type == '3' || note.Type == '4';

	anim[Anim::SCROLLFIELD_HIT] = cd.NowTime;
	anim[Anim::COMBOBOUNCE] = cd.NowTime;
	anim[Anim::SCOREBOUNCE] = cd.NowTime;
	if (isDon) {
		skin_.PlaySe(SoundID::GAME_SOUND_DON);
		anim[Anim::SCROLLFIELD_DON] = cd.NowTime;
	}
	else {
		skin_.PlaySe(SoundID::GAME_SOUND_KA);
		anim[Anim::SCROLLFIELD_KA] = cd.NowTime;
	}
	FlashMiniTaiko<Note>(isDon, isBig);

	// オートは常に「良」。手で「良」を出したときと同じく、成績と分岐用の成績の両方に数える (C# 版と同じ)
	// 分岐用の成績はノーツの時刻の区間に数える (NoteJudge と同じ)
	const int score = session_.AwardGood(note, session_.sections.Enter(cd, note.AbsTime));
	session_.hits.Add({ HitKind::Good, note.Type, score, session_.chart.NowTime });
	note.Type = '0';
	rightHand_ = !rightHand_;
}

template<class Note>
void AutoPlayer::HitRoll(Note& note, double time, bool show) {
	if (show) { ShowRollHit<Note>(note.Type == '6'); }
	// 手で叩いたとき (NoteJudge) と同じく、連打数と分岐用の連打数の両方に数える
	const int score = session_.AwardRoll(note, time);
	session_.TallyRoll((int)(&note - session_.chart.Notes<Note>().data()), note.Type);
	if (show) { session_.hits.Add({ HitKind::Roll, note.Type, score, session_.chart.NowTime }); }
}

template<class Note>
void AutoPlayer::HitBalloon(Note& note, double time, bool show) {
	if (show) { ShowRollHit<Note>(false); }
	// 手で叩いたとき (NoteJudge) と同じく、割れた 1 打も (ちょうど 0 になったときだけ) 連打数に数える
	const char type = note.Type;
	const auto [popped, score] = session_.AwardBalloon(note, time);
	session_.TallyRoll((int)(&note - session_.chart.Notes<Note>().data()), type, note.BalloonCount);
	if (popped) {
		skin_.PlaySe(SoundID::GAME_SOUND_BALLOON);
		session_.hits.Add({ HitKind::Roll, '3', score, session_.chart.NowTime });
		note.BalloonFlag = 0;
		note.Type = '0';
	}
}

template<class Note>
void AutoPlayer::ShowRollHit(bool big) {
	AnimationTimers& anim = session_.anim;
	const double now = session_.chart.NowTime;
	skin_.PlaySe(SoundID::GAME_SOUND_DON);
	anim[Anim::SCROLLFIELD_DON] = now;
	anim[Anim::SCROLLFIELD_ROLL] = now;
	anim[Anim::SCROLLFIELD_HIT] = now;
	anim[Anim::SCOREBOUNCE] = now;
	FlashMiniTaiko<Note>(true, big);
	if (!big) { rightHand_ = !rightHand_; }
}

} // namespace tmg
