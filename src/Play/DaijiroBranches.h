#pragma once
#include "Platform.h"
#include "Chart/ChartTypes.h"
#include "Chart/DaijiroEnvironment.h"

namespace tmg {

class PlaySession;

// 太鼓さん大次郎の再現 (EnvironmentMode = Taikodaijiro) の譜面分岐。
// 決まりは DaijiroEnvironment の「分岐を決める」「見えるか・叩けるか」。状態は ChartData (DaijiroLane・DaijiroRanges・BranchDatas・ノーツの IsBranch) が持つ
class DaijiroBranches {
public:
	explicit DaijiroBranches(PlaySession& session) : session_(session) {}

	// 前に進めたときから今までに起きたことを、起きた順に進める:
	// 分岐を決める・元の段を隠す・#SECTION・#LEVELHOLD (同じ時刻なら、この順)
	void Update();
	// now までの間で、次にゲーム処理を区切る時刻 (上のことが起きる時刻か、叩いている連打・風船が終わる時刻。無ければ nullopt)。
	// 1 回のゲーム処理は「見逃し・連打の始まりと終わり → 分岐 → オート演奏」の順なので、間に分岐などがあると、近くの見逃しや打撃と前後が入れ替わる。
	// その時刻の直前までと直後までに分けて進めれば、ゲーム処理の間隔で結果が変わらない (PlayingScene::AdvanceLogic)
	std::optional<double> NextStop(double now);
	// 譜面制作モードで途中 (cd.NowTime) から再生するとき: 譜面の頭からそこまでを、演奏せずに進める。
	// #BRANCHSTART は、どんな成績でも同じ段になるもの (p,0,0 や、数える連打の無い r,1,1 など) だけ、その段へ切り替える
	// (段の切り替えを演出に使う譜面のため)。ほかは、今の段のまま
	void SkipToNow();

private:
	// 起きること 1 つ
	class Event {
	public:
		enum class Kind { None, Decide, Hide, Section, Hold };
		Kind kind = Kind::None;
		double time = 0;
	};
	// 過ぎた #SECTION と #LEVELHOLD の数
	class Passed {
	public:
		size_t sections = 0;
		size_t holds = 0;
	};
	// cd.NowTime までに起きることを、起きた順に進める。played: 演奏しているか (分岐を成績で決めるか)
	void Advance(bool played);
	Passed PassedBefore(double time) const;
	// before より前に起きる、次のこと
	Event Next(const Passed& passed, double before) const;
	// 書かれた順で、まだ決めていない最初の #BRANCHSTART (無ければ -1)
	int NextGroup() const;
	// それを決める時刻 (r では、叩いた数によって変わる。before 以降なら、いつかは正確でなくてよい)
	double DecisionTime(const BranchData& branch, double before) const;
	// 叩いている連打と、今の段で叩ける連打のうち、その #BRANCHSTART の始まりより前に終わるものの、最後の終わりの時刻 (無ければ -inf)
	double LastRollEnd(const BranchData& branch) const;
	// その #BRANCHSTART を at (秒) に決めるとき、条件の値はいくつまで大きくなれるか
	// (精度は 100、連打数と点数は限りなし。最後の #SECTION からそれまでに、数える音符・連打が無ければ 0)
	double HighestValue(const BranchData& branch, double at) const;
	void Decide(int group, double at, bool played);
	void Switch(int group, BranchType next, double at);
	void HideLane(const DaijiroLaneState::Hide& hide);
	// 条件の値から決まる段 (条件を読めない #BRANCHSTART では、今の段のまま)
	BranchType Destination(const BranchData& branch) const;
	void CollectHolds();

	PlaySession& session_;
	std::vector<int> holds_; // #LEVELHOLD のあるノーツ (時刻の順)
	int revision_ = -1;      // holds_ を作ったときの、譜面の版 (NoteIndex::BuildRevision)
};

} // namespace tmg
