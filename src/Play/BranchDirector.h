#pragma once
#include "Platform.h"
#include "Chart/ChartTypes.h"

namespace tmg {

class PlaySession;

// 譜面分岐の判定 (旧 PlayingProcess 内の分岐処理。TJA/TMG で重複していたものを統合)
class BranchDirector {
public:
	explicit BranchDirector(PlaySession& session) : session_(session) {}

	// 判定時刻を過ぎた #BRANCHSTART を処理し、表示する分岐を決める。精度は先に NoteProgress::UpdateRates で最新にしておく
	void Update();
	// 譜面制作モードで途中から再生するとき: 判定時刻が time より前の #BRANCHSTART を、今表示している分岐に決まったことにする
	// (成績で決め直さない。停止中に見ていた分岐のまま再生を始める)
	void SkipBefore(double time);

private:
	template<class Note> void UpdateFor();
	template<class Note> void SettleNotesBefore(double startTime);
	// 太鼓さん大次郎 (EnvironmentMode = Taikodaijiro): この #BRANCHSTART に書かれたノーツだけを確定する (DaijiroEnvironment)
	void SettleDaijiroGroup(int group, double startTime, BranchType chosen);
	// 太鼓さん大次郎の再現: 切り替え元の段のダミーを、段と一緒に抜けさせる
	void LeaveWithPreviousLane(int group);
	// 太鼓さん大次郎の再現: 同じ段をもう一度選んだとき、それより前の #BRANCHSTART でその段に書かれたダミーを共通にする (抜けていかない)
	void KeepDummiesOnLane(int group, BranchType lane);

	// 条件値から行き先の分岐を決める
	static BranchType Decide(double value, const BranchData& branch);
	// 切り替えアニメーションの種類
	static ABranchType TransitionOf(BranchType from, BranchType to);

	PlaySession& session_;
};

} // namespace tmg
