#pragma once
#include "Platform.h"
#include "Chart/ChartData.h"

namespace tmg {

// 太鼓さん大次郎の再現 (EnvironmentMode = Taikodaijiro) で、このコマに描く音符と小節線を決める。
// 決まりは DaijiroEnvironment の「重なり」「描く範囲」。
//
// 要素 (ChartData::DaijiroElements) ごとに「出る時刻」と「消える時刻」を持つ。どちらも時刻と速さで決まり、叩かれたものはそこで消える。
// 組 (ChartData::DaijiroGroups) の絵と位置は、今の時刻と、それぞれの出る・消える時刻だけから決まるので、コマの間隔や描く時刻の揺れでは変わらない
class DaijiroSprites {
public:
	// 描くもの 1 つ。絵と位置の要素は、重なっていれば違うことがある (DaijiroElements の添字)
	class Item {
	public:
		int picture = 0;
		int place = 0;
	};

	// 要素の表を作る (譜面と寸法が同じなら、何もしない)。重い譜面では時間が掛かるので、読み込み画面の終わりにも呼ぶ (ChartLoader::PrepareNotes)
	//   revision: 譜面の版 (NoteIndex::BuildRevision)、vanishTravel: 判定枠から消える所までの道のり (小節。PlayField::DaijiroVanishTravel)
	void Prepare(const ChartData& chart, int revision, double vanishTravel);
	// now (秒) に描くもの (見えない範囲のものは除く。奥から)
	const std::vector<Item>& Update(const ChartData& chart, int revision, double vanishTravel, double now);
	// 今出ているもののある組の数 (デバッグ表示)
	int ActiveCount() const { return (int)active_.size(); }

private:
	class Life {
	public:
		double enter = 0; // 出る時刻 (途中出現で待たされなければ)
		double leave = 0; // 消える時刻 (叩かれなければ)
		double gone = 0;  // 消えた時刻 (叩かれていなければ leave と同じ)
		int barline = -1; // 途中出現で待たせることのある、すぐ前の小節線 (waits_ の添字。無ければ -1)
	};
	class Group {
	public:
		double first = std::numeric_limits<double>::infinity(); // いちばん早く出る時刻
		double last = -std::numeric_limits<double>::infinity(); // いちばん遅く消える時刻
	};

	void Build(const ChartData& chart);
	// 叩かれたことを忘れて、出ているものを初めから選び直す
	void Rewind();
	// 始点から消える所までの、流れる時間 (秒。止まっているものは無限大)
	double Reach(const TJANoteData& note) const;
	// 途中出現の、待たせる時刻を作る (見える小節線が前と同じなら、何もしない)
	void UpdateWaits(const ChartData& chart);
	double EnterTime(const Life& life) const { return life.barline < 0 ? life.enter : (std::max)(life.enter, waits_[(size_t)life.barline]); }
	static bool Visible(const ChartData& chart, const TJANoteData& note);
	// 組の、叩かれたものを消す。まだ出ているか、これから出るものがあれば true
	bool Advance(const ChartData& chart, int group, double now);
	// 組の、今の絵と位置 (出ているものが無ければ nullopt)
	std::optional<Item> Pick(const ChartData& chart, int group, double now) const;

	int revision_ = -1;
	double vanishTravel_ = 0;
	double time_ = -std::numeric_limits<double>::infinity(); // 前の Update の時刻
	std::vector<Life> lives_;     // 要素ごと
	std::vector<int> depth_;      // 要素ごとの、手前からの順
	std::vector<Group> groups_;
	std::vector<int> entering_;   // 組 (出る順)
	size_t entered_ = 0;          // entering_ のうち、もう出た数
	std::vector<int> active_;     // 出ている (これから出るものの残っている) 組
	std::vector<Item> items_;

	// 途中出現: 小節線 (ChartData::DaijiroBarlineNotes) ごとの、それより後ろの要素を待たせるのが終わる時刻
	// (そこまでの、見えている小節線が描く範囲に入る時刻の、いちばん遅いもの)
	std::vector<double> waits_;
	int waitsRevision_ = -1;                     // 作ったときの ChartData::DaijiroShownRevision
	BranchType waitsLane_ = BranchType::Null;    // 作ったときの段
};

} // namespace tmg
