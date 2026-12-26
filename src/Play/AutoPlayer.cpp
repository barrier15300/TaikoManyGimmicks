#include "Play/AutoPlayer.h"
#include "Config/GameConfig.h"
#include "Play/PlaySession.h"
#include "Skin/Skin.h"

namespace tmg {

void AutoPlayer::Update() {
	ChartData& cd = session_.chart;
	cd.ForEachNoteList([&]<class Note>(const std::vector<Note>&) { UpdateFor<Note>(); });
}

double AutoPlayer::Until() const {
	const ChartData& cd = session_.chart;
	return cd.Daijiro() ? cd.NowTime : cd.NowTime - SameTime;
}

template<class Note>
void AutoPlayer::UpdateFor() {
	ChartData& cd = session_.chart;
	const auto& notes = cd.Notes<Note>();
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
			const NoteState& state = cd.NoteStates[(size_t)list.NoteAt(done)];
			const bool finished = state.Settled() || note.DummyFlag || !(note.Type >= '1' && note.Type <= '4') || TooLate(note);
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
		ProcessNote<Note>(i);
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
void AutoPlayer::ProcessNote(int index) {
	const ChartData& cd = session_.chart;
	const Note& note = cd.Notes<Note>()[(size_t)index];
	const NoteState& state = cd.NoteStates[(size_t)index];
	const bool reached = note.AbsTime < Until() && !state.Settled() && !note.DummyFlag && cd.OnPlayableBranch(index) && !TooLate(note);
	const bool isNormalNote = note.Type >= '1' && note.Type <= '4';

	if (reached && isNormalNote) {
		HitNote<Note>(index);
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
	const auto& notes = session_.chart.Notes<Note>();
	const std::vector<int>& rolls = session_.index.RollNotes();
	const double until = Until();
	for (int count = 0; count < MaxRollHitsAtOnce; ++count) {
		const std::optional<double> at = NextRollHit<Note>(rolls, nextRollHit_, until, [](size_t) { return false; });
		if (!at) { break; }
		const double time = *at + SameTime;
		for (int i : rolls) {
			if (!RollOpen<Note>(i, time)) { continue; }
			const std::optional<double> shown = count == 0 ? std::optional(time) : std::nullopt;
			if (IsRollType(notes[(size_t)i].Type)) { HitRoll<Note>(i, time, shown); }
			else { HitBalloon<Note>(i, time, shown, time); }
		}
		nextRollHit_ = *at + 1 / config_.RollSpeed;
	}
}

template<class Note, class Skip>
std::optional<double> AutoPlayer::NextRollHit(const std::vector<int>& rolls, double next, double until, Skip&& skip) const {
	const auto& notes = session_.chart.Notes<Note>();
	const double from = (std::max)(next, lastTime_ - SameTime);
	std::optional<double> at;
	for (size_t k = 0; k < rolls.size(); ++k) {
		const double first = (std::max)(notes[(size_t)rolls[k]].AbsTime, from);
		if (first < at.value_or(until) && !skip(k) && RollOpen<Note>(rolls[k], first + SameTime)) { at = first; }
	}
	return at;
}

template<class Note>
bool AutoPlayer::RollOpen(int index, double time) const {
	const ChartData& cd = session_.chart;
	const Note& note = cd.Notes<Note>()[(size_t)index];
	const NoteState& state = cd.NoteStates[(size_t)index];
	if (state.gone || (!IsRollType(note.Type) && !IsBalloonType(note.Type))) { return false; }
	return note.AbsTime <= time && time < cd.Notes<Note>()[note.RollEndIndex].AbsTime && !state.hit && !note.DummyFlag && cd.CanRoll(index);
}

void AutoPlayer::HitDaijiroRolls() {
	const ChartData& cd = session_.chart;
	const std::vector<int>& rolls = session_.index.RollNotes();
	for (size_t k = 0; k < rolls.size(); ++k) {
		if (cd.NoteStates[(size_t)rolls[k]].Going()) { HitDaijiroRoll(rolls[k], rollNext_[k]); }
		else { rollNext_[k] = std::numeric_limits<double>::quiet_NaN(); }
	}
}

void AutoPlayer::HitDaijiroRoll(int index, double& next) {
	const ChartData& cd = session_.chart;
	const TJANoteData& note = cd.TJANoteDatas[(size_t)index];
	const double end = cd.TJANoteDatas[note.RollEndIndex].AbsTime;
	const double last = LastDaijiroHit(end);
	const double interval = 1 / config_.RollSpeed;
	int hits = 0;
	const bool started = std::isnan(next);
	double first = next; // この回の 1 打目の時刻
	if (started) { // 始まったら、すぐに 1 打 (1 コマより短い連打も叩ける)
		first = (std::max)(note.AbsTime, lastTime_);
		next = first + interval;
		hits = 1;
	}
	for (; next < cd.NowTime && next < last && hits < MaxRollHitsAtOnce; next += interval) { ++hits; }
	if (hits == MaxRollHitsAtOnce) { next = cd.NowTime; }
	// 1 コマより短いくす玉は、残りの打数 (多くて MaxRollHitsAtOnce) を 1 コマで全部叩いて割る
	const bool burst = started && BurstsAtOnce(note, end);
	if (burst) { hits = MaxRollHitsAtOnce; }
	if (hits == 0) { return; }

	if (IsRollType(note.Type)) {
		for (int i = 1; i < hits; ++i) {
			session_.AwardRoll(note, cd.NowTime);
			session_.TallyRoll(index, note.Type);
		}
		HitRoll<TJANoteData>(index, cd.NowTime, first);
		return;
	}
	int hit = 1;
	for (; hit < hits && cd.NoteStates[(size_t)index].balloonLeft > 1; ++hit) { session_.AwardBalloon<TJANoteData>(index, cd.NowTime); }
	HitBalloon<TJANoteData>(index, cd.NowTime, first, burst ? first : first + (hit - 1) * interval);
}

// ------------------------------------------------------------
// 打音を先に渡す
// ------------------------------------------------------------

void AutoPlayer::PlaySe(SoundID sound, double time) {
	if (sounds_ && sounds_->Take(time, sound)) { return; }
	skin_.PlaySe(sound);
}

void AutoPlayer::PlanSounds(double until) {
	if (!sounds_) { sounds_.emplace(session_, config_, skin_); }
	planned_.clear();
	ChartData& cd = session_.chart;
	cd.ForEachNoteList([&]<class Note>(const std::vector<Note>&) {
		PlanNotes<Note>(until);
		if (!(config_.RollSpeed > 0)) { return; }
		if (cd.Daijiro()) { PlanDaijiroRolls(until); }
		else { PlanRolls<Note>(until); }
	});
	sounds_->Plan(planned_);
}

template<class Note>
void AutoPlayer::PlanNotes(double until) {
	const ChartData& cd = session_.chart;
	const auto& notes = cd.Notes<Note>();
	const NoteIndex& index = session_.index;
	if (indexRevision_ != index.Revision()) { return; } // (一覧が作り直された: 次の Update の後に)
	for (int l = 0; l < index.OnBranchListCount(); ++l) {
		const NoteIndex::TimeList& list = index.OnBranchList(l);
		int count = 0;
		for (size_t k = doneCursor_[(size_t)l]; k < list.Size() && list.TimeAt(k) < until && count < MaxPlanned; ++k) {
			const Note& note = notes[(size_t)list.NoteAt(k)];
			const NoteState& state = cd.NoteStates[(size_t)list.NoteAt(k)];
			if (!(note.Type >= '1' && note.Type <= '4') || state.Settled() || note.DummyFlag || !cd.OnPlayableBranch(list.NoteAt(k)) || TooLate(note)) { continue; }
			planned_.push_back({ note.AbsTime, note.Type == '1' || note.Type == '3' ? SoundID::GAME_SOUND_DON : SoundID::GAME_SOUND_KA });
			++count;
		}
	}
}

template<class Note>
void AutoPlayer::PlanRolls(double until) {
	const ChartData& cd = session_.chart;
	const auto& notes = cd.Notes<Note>();
	constexpr int kPopped = std::numeric_limits<int>::min();
	plannedRolls_.clear();
	plannedBalloons_.clear();
	for (const int i : session_.index.RollNotes()) {
		const Note& note = notes[(size_t)i];
		if (!(note.AbsTime < until && cd.NowTime < notes[(size_t)note.RollEndIndex].AbsTime)) { continue; }
		plannedRolls_.push_back(i);
		plannedBalloons_.push_back(cd.NoteStates[(size_t)i].balloonLeft);
	}
	const auto popped = [&](size_t k) { return plannedBalloons_[k] == kPopped; };
	double next = nextRollHit_;
	for (int count = 0; count < MaxPlanned; ++count) {
		const std::optional<double> at = NextRollHit<Note>(plannedRolls_, next, until, popped);
		if (!at) { break; }
		for (size_t k = 0; k < plannedRolls_.size(); ++k) {
			if (popped(k) || !RollOpen<Note>(plannedRolls_[k], *at + SameTime)) { continue; }
			planned_.push_back({ *at, SoundID::GAME_SOUND_DON, true });
			if (IsBalloonType(notes[(size_t)plannedRolls_[k]].Type) && --plannedBalloons_[k] <= 0) {
				planned_.push_back({ *at, SoundID::GAME_SOUND_BALLOON });
				plannedBalloons_[k] = kPopped;
			}
		}
		next = *at + 1 / config_.RollSpeed;
	}
}

void AutoPlayer::PlanDaijiroRolls(double until) {
	const ChartData& cd = session_.chart;
	const std::vector<int>& rolls = session_.index.RollNotes();
	const double interval = 1 / config_.RollSpeed;
	for (size_t k = 0; k < rolls.size() && k < rollNext_.size(); ++k) {
		const TJANoteData& note = cd.TJANoteDatas[(size_t)rolls[k]];
		const TJANoteData& end = cd.TJANoteDatas[(size_t)note.RollEndIndex];
		const NoteState& state = cd.NoteStates[(size_t)rolls[k]];
		if (state.gone || !(note.AbsTime < until && cd.NowTime < end.AbsTime)) { continue; }
		const bool starts = note.AbsTime >= cd.NowTime && end.DaijiroTime > note.DaijiroTime && !state.hit && !note.DummyFlag && cd.CanRoll(rolls[k]);
		const bool balloon = IsBalloonType(note.Type);
		if (!(state.Going() || starts) || !(IsRollType(note.Type) || balloon)) { continue; }
		const bool first = std::isnan(rollNext_[k]);
		const bool burst = first && BurstsAtOnce(note, end.AbsTime);
		const double last = LastDaijiroHit(end.AbsTime);
		int left = balloon ? state.balloonLeft : 0;
		double at = first ? (std::max)(note.AbsTime, lastTime_) : rollNext_[k];
		for (int count = 0; count < MaxPlanned && at < until && ((first && count == 0) || at < last); ++count, at += interval) {
			planned_.push_back({ at, SoundID::GAME_SOUND_DON, true });
			if (!balloon) { continue; }
			left = burst && left <= MaxRollHitsAtOnce ? 0 : left - 1;
			if (left > 0) { continue; }
			planned_.push_back({ at, SoundID::GAME_SOUND_BALLOON });
			break;
		}
	}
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
void AutoPlayer::HitNote(int index) {
	ChartData& cd = session_.chart;
	const Note& note = cd.Notes<Note>()[(size_t)index];
	AnimationTimers& anim = session_.anim;
	const bool isDon = note.Type == '1' || note.Type == '3';
	const bool isBig = note.Type == '3' || note.Type == '4';

	anim[Anim::SCROLLFIELD_HIT] = cd.NowTime;
	anim[Anim::COMBOBOUNCE] = cd.NowTime;
	anim[Anim::SCOREBOUNCE] = cd.NowTime;
	if (isDon) {
		PlaySe(SoundID::GAME_SOUND_DON, note.AbsTime);
		anim[Anim::SCROLLFIELD_DON] = cd.NowTime;
	}
	else {
		PlaySe(SoundID::GAME_SOUND_KA, note.AbsTime);
		anim[Anim::SCROLLFIELD_KA] = cd.NowTime;
	}
	FlashMiniTaiko<Note>(isDon, isBig);

	// オートは常に「良」。手で「良」を出したときと同じく、成績と分岐用の成績の両方に数える (C# 版と同じ)
	// 分岐用の成績はノーツの時刻の区間に数える (NoteJudge と同じ)
	const int score = session_.AwardGood(note, session_.sections.Enter(cd, note.AbsTime));
	session_.hits.Add({ HitKind::Good, note.Type, score, session_.chart.NowTime });
	cd.NoteStates[(size_t)index].gone = true;
	rightHand_ = !rightHand_;
}

template<class Note>
void AutoPlayer::HitRoll(int index, double time, std::optional<double> shown) {
	const Note& note = session_.chart.Notes<Note>()[(size_t)index];
	if (shown) { ShowRollHit<Note>(*shown, note.Type == '6'); }
	// 手で叩いたとき (NoteJudge) と同じく、連打数と分岐用の連打数の両方に数える
	const int score = session_.AwardRoll(note, time);
	session_.TallyRoll(index, note.Type);
	if (shown) { session_.hits.Add({ HitKind::Roll, note.Type, score, session_.chart.NowTime }); }
}

template<class Note>
void AutoPlayer::HitBalloon(int index, double time, std::optional<double> shown, double popTime) {
	NoteState& state = session_.chart.NoteStates[(size_t)index];
	if (shown) { ShowRollHit<Note>(*shown, false); }
	// 手で叩いたとき (NoteJudge) と同じく、割れた 1 打も (ちょうど 0 になったときだけ) 連打数に数える
	const auto [popped, score] = session_.AwardBalloon<Note>(index, time);
	session_.TallyRoll(index, session_.chart.Notes<Note>()[(size_t)index].Type, state.balloonLeft);
	if (popped) {
		PlaySe(SoundID::GAME_SOUND_BALLOON, popTime);
		session_.hits.Add({ HitKind::Roll, '3', score, session_.chart.NowTime });
		state.balloon = BalloonPhase::Waiting;
		state.gone = true;
	}
}

template<class Note>
void AutoPlayer::ShowRollHit(double time, bool big) {
	AnimationTimers& anim = session_.anim;
	const double now = session_.chart.NowTime;
	PlaySe(SoundID::GAME_SOUND_DON, time);
	anim[Anim::SCROLLFIELD_DON] = now;
	anim[Anim::SCROLLFIELD_ROLL] = now;
	anim[Anim::SCROLLFIELD_HIT] = now;
	anim[Anim::SCOREBOUNCE] = now;
	FlashMiniTaiko<Note>(true, big);
	if (!big) { rightHand_ = !rightHand_; }
}

} // namespace tmg
