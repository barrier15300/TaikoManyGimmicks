#include "Play/NoteJudge.h"
#include "Config/GameConfig.h"
#include "Play/PlaySession.h"
#include "Skin/Skin.h"

namespace tmg {

void NoteJudge::OnDrumHit(DrumPad pad) {
	ChartData& cd = session_.chart;
	switch (pad) {
	case DrumPad::LeftDon:  session_.anim[Anim::MINITAIKO_DON_L] = cd.NowTime; break;
	case DrumPad::RightDon: session_.anim[Anim::MINITAIKO_DON_R] = cd.NowTime; break;
	case DrumPad::LeftKa:   session_.anim[Anim::MINITAIKO_KA_L] = cd.NowTime; break;
	case DrumPad::RightKa:  session_.anim[Anim::MINITAIKO_KA_R] = cd.NowTime; break;
	}

	const bool isDon = pad == DrumPad::LeftDon || pad == DrumPad::RightDon;
	cd.ForEachNoteList([&]<class Note>(std::vector<Note>&) { HitNotes<Note>(isDon); });
}

template<class Note>
void NoteJudge::HitNotes(bool isDon) {
	ChartData& cd = session_.chart;
	if (isDon) {
		skin_.PlaySe(SoundID::GAME_SOUND_DON);
		session_.anim[Anim::SCROLLFIELD_DON] = cd.NowTime;
	}
	else {
		skin_.PlaySe(SoundID::GAME_SOUND_KA);
		session_.anim[Anim::SCROLLFIELD_KA] = cd.NowTime;
	}

	auto& notes = cd.Notes<Note>();
	session_.index.Refresh(cd);
	const int judged = FindJudgedNote<Note>(isDon);

	// 判定するノーツより前の連打・風船 (と判定するノーツ) を順に (前か後ろかは NoteIndex::Before)
	events_.clear();
	for (int i : session_.index.RollNotes()) {
		if (judged >= 0 && !session_.index.Before(notes, i, judged)) { continue; }
		if (notes[i].RollFlag || notes[i].BalloonFlag == 1) { events_.push_back(i); }
	}
	if (judged >= 0) { events_.push_back(judged); }
	for (int i : events_) {
		if (TryHit(notes[i], isDon)) { break; }
	}
}

// TryHit の「普通の音符」の条件 (良/可/不可のいずれかの幅に入っている)
template<class Note>
bool NoteJudge::CanJudge(const Note& item, bool isDon) const {
	const ChartData& cd = session_.chart;
	auto within = [&](double window) { return item.AbsTime - window < cd.NowTime && item.AbsTime + window > cd.NowTime; };
	const bool typeMatches = isDon ? item.Type == '1' || item.Type == '3' : item.Type == '2' || item.Type == '4';
	const bool onBranch = cd.OnPlayableBranch(item);
	return typeMatches && onBranch && !item.HitFlag && !item.DummyFlag &&
		(within(config_.JudgeGoodSec()) || within(config_.JudgeOkSec()) || within(config_.JudgeBadSec()));
}

template<class Note>
int NoteJudge::FindJudgedNote(bool isDon) const {
	const ChartData& cd = session_.chart;
	const auto& notes = cd.Notes<Note>();
	// 3 つの判定幅のうち最大のもので時刻の範囲を絞る。式の丸めの違いで端のノーツを落とさないよう 1ms 広く取り、
	// 実際に判定できるかは旧実装と同じ式 (CanJudge) で調べる
	double window = -1;
	for (double w : { config_.JudgeGoodSec(), config_.JudgeOkSec(), config_.JudgeBadSec() }) {
		if (w > window) { window = w; } // (NaN は無視。NaN の幅にはどのノーツも入らない)
	}
	if (window < 0) { return -1; } // 負の幅にはどのノーツも入らない
	const double from = cd.NowTime - window - 0.001; // (時刻は秒)
	const double to = cd.NowTime + window + 0.001;

	int judged = -1;
	const NoteIndex& index = session_.index;
	for (int l = 0; l < index.OnBranchListCount(); ++l) {
		const NoteIndex::TimeList& list = index.OnBranchList(l);
		const auto [begin, end] = list.Range(from, to);
		for (size_t k = begin; k < end; ++k) {
			const int i = list.NoteAt(k);
			if ((judged < 0 || index.Before(notes, i, judged)) && CanJudge(notes[i], isDon)) { judged = i; }
		}
	}
	return judged;
}

template<class Note>
bool NoteJudge::TryHit(Note& item, bool isDon) {
	ChartData& cd = session_.chart;
	AnimationTimers& anim = session_.anim;
	auto within = [&](double window) { return item.AbsTime - window < cd.NowTime && item.AbsTime + window > cd.NowTime; };

	const bool goodHit = within(config_.JudgeGoodSec());
	const bool okHit = within(config_.JudgeOkSec());
	const bool badHit = within(config_.JudgeBadSec());
	const bool typeMatches = isDon ? item.Type == '1' || item.Type == '3' : item.Type == '2' || item.Type == '4';
	const bool onBranch = cd.OnPlayableBranch(item);
	bool judged = false;

	// ---- 普通の音符 ----
	if (typeMatches && onBranch && !item.HitFlag && !item.DummyFlag) {
		// 分岐用の成績はノーツの時刻の区間に数える (判定した瞬間に #SECTION の区切りを済ませる。BranchSections)
		const bool countBranch = (goodHit || okHit || badHit) && session_.sections.Enter(cd, item.AbsTime);
		if (goodHit) {
			const int score = session_.AwardGood(item, countBranch);
			anim[Anim::COMBOBOUNCE] = cd.NowTime;
			anim[Anim::SCROLLFIELD_HIT] = cd.NowTime;
			anim[Anim::SCOREBOUNCE] = cd.NowTime;
			session_.hits.Add({ HitKind::Good, item.Type, score, session_.chart.NowTime });
			judged = true;
		}
		else if (okHit) {
			const int score = session_.AwardOk(item, countBranch);
			anim[Anim::COMBOBOUNCE] = cd.NowTime;
			anim[Anim::SCROLLFIELD_HIT] = cd.NowTime;
			anim[Anim::SCOREBOUNCE] = cd.NowTime;
			session_.hits.Add({ HitKind::Ok, item.Type, score, session_.chart.NowTime });
			judged = true;
		}
		else if (badHit) {
			session_.AwardBad(countBranch);
			session_.hits.Add({ HitKind::Bad, item.Type, 0, session_.chart.NowTime });
			judged = true;
		}
		if (judged) {
			item.HitFlag = true;
			item.Type = '0';
		}
	}

	// ---- 連打 (ドン・カッどちらでも可) ----
	if (cd.NowActiveRollNum > 0 && item.RollFlag) {
		anim[Anim::SCROLLFIELD_ROLL] = cd.NowTime;
		anim[Anim::SCROLLFIELD_HIT] = cd.NowTime;
		anim[Anim::SCOREBOUNCE] = cd.NowTime;
		const int score = session_.AwardRoll(item, cd.NowTime); // (連打は叩いた時刻の区間に数える)
		session_.hits.Add({ HitKind::Roll, item.Type, score, session_.chart.NowTime });
		session_.TallyRoll((int)(&item - cd.Notes<Note>().data()), item.Type);
	}

	// ---- 風船 (ドンのみ) ----
	if (isDon && cd.NowActiveBalloonNum > 0 && item.BalloonFlag == 1) {
		anim[Anim::SCROLLFIELD_ROLL] = cd.NowTime;
		anim[Anim::SCROLLFIELD_HIT] = cd.NowTime;
		anim[Anim::SCOREBOUNCE] = cd.NowTime;
		const char type = item.Type;
		const auto [popped, score] = session_.AwardBalloon(item, cd.NowTime);
		session_.TallyRoll((int)(&item - cd.Notes<Note>().data()), type, item.BalloonCount);
		if (popped) {
			skin_.PlaySe(SoundID::GAME_SOUND_BALLOON);
			item.BalloonFlag = 0;
			session_.hits.Add({ HitKind::Roll, '3', score, session_.chart.NowTime });
			item.Type = '0';
		}
	}
	return judged;
}

} // namespace tmg
