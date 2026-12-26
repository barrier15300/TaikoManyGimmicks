#pragma once
#include "Play/AutoPlayer.h"
#include "Play/BranchDirector.h"
#include "Play/NoteJudge.h"
#include "Play/NoteProgress.h"

namespace tmg {

// 演奏のゲーム処理を進める物一式 (進行・分岐・オート・手で叩いた判定) と、それを進める順。
// 演奏・書き出し (PlayingScene) と画面を出さない試験の道具が、同じ物を使う。
// 演奏を始めるたびに丸ごと作り直す。1 つずつ戻さないので、足した物を戻し忘れることが無い
class PlayLogic {
public:
	// from: 途中から始めるときの、譜面の時刻 (chart.NowTime と同じ)
	PlayLogic(PlaySession& session, const GameConfig& config, const Skin& skin, std::optional<double> from = std::nullopt);

	// 前のゲーム処理から今 (ChartData::NowTime) までを進める: 見逃し・連打の始まりと終わり・分岐・成績。叩くのは、この後に呼ぶ側が行う (AutoHit・Hit)。
	// 分岐を決める時刻などで区切って進める (autoPlay: オートか。区切りまでの間は、オートもここで叩く)
	void Advance(bool autoPlay);
	void AutoHit() { autoPlayer_.Update(); }            // オートで、今までの分を叩く
	// 演奏中だけ、AutoHit の後に呼ぶ: オートがこれから叩く分 (譜面上の時刻 until (秒) まで) の打音を、その時刻に鳴るように先に渡しておく (AutoSounds)。
	// 次に分岐を決める時刻から後は、どの段を叩くかまだ分からないので渡さない
	void PlanAutoSounds(double until) { autoPlayer_.PlanSounds(branches_.NextStop(until).value_or(until)); }
	void CancelAutoSounds() { autoPlayer_.CancelSounds(); } // 止めた: 先に渡した打音を取りやめる
	void Hit(DrumPad pad) { judge_.OnDrumHit(pad); }    // 手で叩いた

	// 譜面制作モードで停止中: ノーツの状態を、chart.NowTime を映すように決め直す (cursorTime: カーソルの小節。NoteProgress::Update)
	void ShowStopped(double cursorTime) { progress_.Update(true, cursorTime); }
	// 途中から始めるとき: time より前の #BRANCHSTART を、もう決まったことにする (BranchDirector::SkipBefore)
	void SkipBranchesBefore(double time) { branches_.SkipBefore(time); }

private:
	void Step();

	PlaySession& session_;
	NoteJudge judge_;
	NoteProgress progress_;
	BranchDirector branches_;
	AutoPlayer autoPlayer_;
};

} // namespace tmg
