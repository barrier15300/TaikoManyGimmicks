#pragma once
#include "Platform.h"
#include "Chart/ChartTypes.h"
#include "Play/DaijiroBranches.h"

namespace tmg {

class PlaySession;

// 譜面分岐の判定 (旧 PlayingProcess 内の分岐処理。TJA/TMG で重複していたものを統合)。
// 太鼓さん大次郎の再現 (EnvironmentMode = Taikodaijiro) では、決まりが違うので DaijiroBranches に任せる
class BranchDirector {
public:
	explicit BranchDirector(PlaySession& session) : session_(session), daijiro_(session) {}

	// 判定時刻を過ぎた #BRANCHSTART を処理し、表示する分岐を決める。精度は先に NoteProgress::UpdateRates で最新にしておく
	void Update();
	// now までの間で、次にゲーム処理を区切る時刻 (無ければ nullopt)。まだ決めていない #BRANCHSTART の判定時刻のうち、一番早いもの:
	// 判定時刻までに叩いた分だけで決めるので、行き先がゲーム処理の間隔で変わらない (太鼓さん大次郎の再現では DaijiroBranches::NextStop)
	std::optional<double> NextStop(double now);
	// 譜面制作モードで途中から再生するとき: 判定時刻が time (cd.NowTime と同じ) より前の #BRANCHSTART を、今表示している分岐に決まったことにする
	// (成績で決め直さない。停止中に見ていた分岐のまま再生を始める。太鼓さん大次郎の再現では DaijiroBranches::SkipToNow)
	void SkipBefore(double time);

	// 切り替えアニメーションの種類
	static ABranchType TransitionOf(BranchType from, BranchType to);

private:
	template<class Note> void UpdateFor();
	template<class Note> void SettleNotesBefore(int group);
	// 時刻 time までに、今の分岐の #LEVELHOLD を過ぎたか
	template<class Note> bool HoldPassed(double time) const;

	// 条件値から行き先の分岐を決める
	static BranchType Decide(double value, const BranchData& branch);

	PlaySession& session_;
	DaijiroBranches daijiro_;
};

} // namespace tmg
