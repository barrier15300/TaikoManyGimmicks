#include "Play/AutoPlayer.h"
#include "Config/GameConfig.h"
#include "Play/PlaySession.h"
#include "Skin/Skin.h"

namespace tmg {

void AutoPlayer::Update() {
	ChartData& cd = session_.chart;
	cd.ForEachNoteList([&]<class Note>(std::vector<Note>&) { UpdateFor<Note>(); });
}

bool AutoPlayer::RollIntervalElapsed() const {
	const ChartData& cd = session_.chart;
	return cd.WaitRollTime + (1 / config_.RollSpeed) < cd.NowTime;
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
			const bool finished = note.HitFlag || note.DummyFlag || !(note.Type >= '1' && note.Type <= '4');
			if (!finished) { break; }
			++done;
		}
		// 時刻を過ぎたものが候補 (このティックですべて叩かれるので、次のティックでは読み飛ばされる)
		for (size_t k = done; k < list.Size() && list.TimeAt(k) < cd.NowTime; ++k) {
			events_.push_back(list.NoteAt(k));
		}
	}
	events_.insert(events_.end(), index.RollNotes().begin(), index.RollNotes().end());
	std::sort(events_.begin(), events_.end());
	events_.erase(std::unique(events_.begin(), events_.end()), events_.end());
	for (int i : events_) {
		ProcessNote(notes[i]);
	}
	// 連打の間隔を RollSpeed 打/秒 に保つ
	if (cd.NowActiveRollNum > 0 && RollIntervalElapsed()) {
		cd.WaitRollTime = cd.NowTime;
	}
	if (cd.NowActiveBalloonNum > 0 && RollIntervalElapsed()) {
		cd.WaitRollTime = cd.NowTime;
	}
}

template<class Note>
void AutoPlayer::ProcessNote(Note& note) {
	ChartData& cd = session_.chart;
	const bool onBranch = cd.OnPlayableBranch(note);
	// 太鼓さん大次郎の再現では、不可の幅より前に過ぎた音符は叩かない (人が叩けない音符。分岐を決めて後から判定できるようになった、
	// 負の #DELAY で遠い過去に置かれた音符など。大次郎ではその音符を叩いたことにならない)
	const bool tooLate = cd.Environment == GameEnvironment::Taikodaijiro && cd.TJAChartFlag && note.AbsTime < cd.NowTime - config_.JudgeBadSec();
	const bool reached = note.AbsTime < cd.NowTime && !note.HitFlag && !note.DummyFlag && onBranch && !tooLate;
	const bool isNormalNote = note.Type >= '1' && note.Type <= '4';

	if (reached && isNormalNote) {
		HitNote(note);
	}
	if (cd.NowActiveRollNum > 0 && RollIntervalElapsed() && note.RollFlag) {
		HitRoll(note);
	}
	if (cd.NowActiveBalloonNum > 0 && RollIntervalElapsed() && note.BalloonFlag == 1) {
		HitBalloon(note);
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
	const int score = session_.AwardGood(session_.sections.Enter(cd, note.AbsTime));
	session_.hits.Add({ HitKind::Good, note.Type, score, session_.chart.NowTime });
	note.Type = '0';
	rightHand_ = !rightHand_;
}

template<class Note>
void AutoPlayer::HitRoll(Note& note) {
	ChartData& cd = session_.chart;
	AnimationTimers& anim = session_.anim;
	const bool isBig = note.Type == '6';

	skin_.PlaySe(SoundID::GAME_SOUND_DON);
	anim[Anim::SCROLLFIELD_DON] = cd.NowTime;
	anim[Anim::SCROLLFIELD_ROLL] = cd.NowTime;
	anim[Anim::SCROLLFIELD_HIT] = cd.NowTime;
	anim[Anim::SCOREBOUNCE] = cd.NowTime;
	FlashMiniTaiko<Note>(true, isBig);
	if (!isBig) { rightHand_ = !rightHand_; }

	// 手で叩いたとき (NoteJudge) と同じく、連打数と分岐用の連打数の両方に数える
	session_.CountRoll();
	session_.TallyRoll((int)(&note - cd.Notes<Note>().data()), note.Type);
	session_.hits.Add({ HitKind::Roll, note.Type, 0, session_.chart.NowTime });
}

template<class Note>
bool AutoPlayer::HitBalloon(Note& note) {
	ChartData& cd = session_.chart;
	AnimationTimers& anim = session_.anim;

	skin_.PlaySe(SoundID::GAME_SOUND_DON);
	anim[Anim::SCROLLFIELD_DON] = cd.NowTime;
	anim[Anim::SCROLLFIELD_ROLL] = cd.NowTime;
	anim[Anim::SCROLLFIELD_HIT] = cd.NowTime;
	FlashMiniTaiko<Note>(true, false);
	anim[Anim::SCOREBOUNCE] = cd.NowTime;
	rightHand_ = !rightHand_;

	// 手で叩いたとき (NoteJudge) と同じく、割れた 1 打も (ちょうど 0 になったときだけ) 連打数に数える
	const char type = note.Type;
	const bool popped = session_.CountBalloonHit(note);
	session_.TallyRoll((int)(&note - cd.Notes<Note>().data()), type, note.BalloonCount);
	if (popped) {
		skin_.PlaySe(SoundID::GAME_SOUND_BALLOON);
		session_.hits.Add({ HitKind::Roll, '3', 0, session_.chart.NowTime });
		note.BalloonFlag = 0;
		note.Type = '0';
		return true;
	}
	return false;
}

} // namespace tmg
