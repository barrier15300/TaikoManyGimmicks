#pragma once
#include "Platform.h"
#include "Chart/ChartData.h"

namespace tmg {

// ノーツの索引 (判定・ノーツの進行・オート・演出状態の更新を、全ノーツを毎回見ずに済ませるためのもの)
//
// ノーツの配列は「譜面に書かれた順」で、負の BPM・#DELAY・譜面分岐があると時刻順にならない。
// 旧実装の処理はすべて「配列の先頭から順に」行われるので、ここでは
//   - 時刻順に並べたノーツ番号 (時刻で範囲を絞る)
//   - 種類ごとのノーツ番号 (配列の順のまま)
// を持ち、使う側は「処理が起こりうるノーツ」だけを集めてから配列の順に並べ直して、旧実装と同じ処理を行う。
//
// #LAYERSTART で重ねた譜面 (.tmg) では、重ねたノーツ (TMGNoteData::Layer) が配列では後ろ、時刻では前になる。
// 順序が結果に効くもの (叩く相手・JPOSSCROLL・ゴーゴー・歌詞) は、重ねた譜面だけ時刻の順にする (Before・JposNotes・EventNotes・LyricNotes)。
// 太鼓さん大次郎の再現でも、段の中に同じ時間のまとまりを重ねて書けるので、叩く相手とゴーゴーの炎は時刻の順にする (Before・GogoNotes)。
//
// 時刻 (AbsTime) は読み込み後に変わらない。分岐 (IsBranch) は分岐が決まったとき (BranchDirector) に変わるので、
// 分岐ごとの一覧は ChartData::BranchRevision が変わったら作り直す。
class NoteIndex {
public:
	// 時刻順の一覧 (times と同じ並び)。時刻が NaN のノーツは末尾 (どの「時刻 < x」にも当てはまらない)
	class TimeList {
	public:
		class Entry {
		public:
			double time = 0;
			int note = 0;  // ノーツ番号
		};
		std::vector<Entry> entries;
		std::vector<int> prefixMaxNote; // 先頭から i 番目までのノーツ番号の最大 (= 配列でいちばん後ろのもの。分岐ごとの一覧では、重ねたノーツは数えない)

		size_t Size() const { return entries.size(); }
		double TimeAt(size_t i) const { return entries[i].time; }
		int NoteAt(size_t i) const { return entries[i].note; }
		// 時刻 < time のノーツの数 (先頭からの個数)
		size_t CountBefore(double time) const;
		// 時刻 <= time のノーツの数
		size_t CountAtOrBefore(double time) const;
		// 時刻が [from, to] に入る範囲 (添字の範囲)
		std::pair<size_t, size_t> Range(double from, double to) const;
		// 先頭 count 個のうち、配列でいちばん後ろのノーツ番号 (無ければ -1)
		int LastNoteIn(size_t count) const { return count == 0 ? -1 : prefixMaxNote[count - 1]; }

		void Clear();
		void Add(double time, int note);
		void Sort();
	};

	// 読み込んだ譜面から作る (演奏画面に入るとき)
	void Build(const ChartData& chart);
	// 分岐が決まっていたら分岐ごとの一覧を作り直す。譜面が変わっていたら作り直す。使う前に毎回呼ぶ
	void Refresh(const ChartData& chart);

	// 作り直した回数 (使う側が持っている位置などを捨てるかどうかの判断に使う)
	int Revision() const { return revision_; }
	// Build した回数 (譜面を読み直したかどうか)
	int BuildRevision() const { return buildRevision_; }

	// 全ノーツの時刻順
	const TimeList& All() const { return all_; }
	// 今叩ける分岐 (共通 + 今の分岐) の時刻順。branchCount() 個
	int OnBranchListCount() const { return onBranchCount_; }
	const TimeList& OnBranchList(int i) const { return *onBranch_[i]; }

	// #LAYERSTART で重ねたノーツと、元の流れの同じ時刻の場所 (BMSCROLL/HBSCROLL の位置に使う。PlayingRenderer::PlanTmgNotes)
	class OverlayNote {
	public:
		int note = 0;     // ノーツ番号
		int base = 0;     // 元の流れ (共通と、同じ分岐・今の分岐) のノーツのうち、そのノーツの時刻までの最後のもの (無ければ先頭)
		double since = 0; // base の時刻から、そのノーツの時刻まで (秒)
	};
	const std::vector<OverlayNote>& OverlayNotes() const { return overlayNotes_; } // 配列の順
	// ノーツの流れのひと続き。BMSCROLL/HBSCROLL の位置は、ノーツを前から順につないで、間の時間と速さから決める。
	// 配列は書かれた順なので、譜面分岐があると、配列で 1 つ前にあるのは別の段のノーツのことがある。そこで流れを #N/#E/#M のまとまりごと・分岐の外ごとに
	// 分けて、それぞれの始まりが、どのノーツの続きかを決めておく:
	//   - まとまりの始まりは、#BRANCHSTART の手前のノーツの続き (どの段も同じ所から流れる)
	//   - #BRANCHEND の後 (続けて書いた次の #BRANCHSTART も) は、流れる段 (ChartData::FlowBranchOf) のまとまりの終わりの続き。
	//     TJAPlayer3 の再現では、いつも最後に書いたまとまりの続き (そのソフトがそうしている)
	// 譜面分岐の無い譜面では、全部で 1 つ
	class FlowRun {
	public:
		int first = 0;       // 始めと終わりのノーツ番号 (この間は配列の順につながる。間にある #LAYERSTART で重ねたノーツは数えない)
		int last = 0;
		int before = -1;     // 前のひと続き (Flow の添字。先頭は -1)。その終わりのノーツから、first へつながる
		double gap = 0;      // その間の時間 (秒)
		bool direct = false; // 配列でもすぐ前のノーツからつながっている (間の時間は、そのノーツの RelaTime + DelayTime)
	};
	const std::vector<FlowRun>& Flow() const { return flow_; } // 配列の順

	// 段ごとに、流れているノーツをたどる道筋 (NoteTimeline::UpdateBpmSpawn が「次の BPMCHANGE」を探すのに使う)。
	// 普通・玄人・達人の段 (分岐の外と、その段のまとまり) と、最後に今の流れ (分岐の外と、流れる段のまとまり)。譜面分岐の無い譜面では、今の流れだけ
	class FlowLane {
	public:
		std::vector<int> runs; // Flow の添字
		bool current = false;  // 今の流れか (分岐の外のノーツは、今の流れで決める)
	};
	const std::vector<FlowLane>& Lanes() const { return lanes_; }

	// 重ねたノーツのある譜面か
	bool Layered() const { return layered_; }
	// ノーツ a が b より先か: 普通は配列の順 (旧実装と同じ)、重ねた譜面と太鼓さん大次郎の再現では時刻の順 (同じ時刻なら配列の順)
	template<class Note>
	bool Before(const std::vector<Note>& notes, int a, int b) const {
		if (timeOrder_ && notes[a].AbsTime != notes[b].AbsTime) { return notes[a].AbsTime < notes[b].AbsTime; }
		return a < b;
	}

	// 命令 1 つ: time (秒) を過ぎると、ノーツ note の index 番目の命令が効く
	class Step {
	public:
		double time = 0;
		int note = 0;
		int index = 0;
	};
	// 効く順に並べる (steps は書かれた順に渡す): 時刻の順。ただし、時刻 0 より前のもの (演奏を始めるとまとめて効く) と、
	// 時刻が丸めの差しか違わないものは、それぞれまとめて、書かれた順のままにする
	static void SortSteps(std::vector<Step>& steps);

	// 種類ごとのノーツ番号 (配列の順。EventNotes は効く順、JposNotes も、重ねた譜面では時刻の順)
	const std::vector<int>& RollNotes() const { return rollNotes_; }        // 連打・風船 (5, 6, 7, 9)
	const std::vector<int>& SuddenNotes() const { return suddenNotes_; }    // SUDDEN が付いたもの (とその連打の終点)
	const std::vector<int>& JposNotes() const { return jposNotes_; }        // JPOSSCROLL
	const std::vector<int>& SpawnNotes() const { return spawnNotes_; }      // NOTESPAWN (TMG)
	const std::vector<int>& GradationNotes() const { return gradationNotes_; } // GRADATION の開始 (TMG)
	// note がどの GRADATION の範囲にあるか (GradationNotes の添字。範囲外なら -1)
	// 範囲は「開始ノーツから、次の開始・終了ノーツの手前まで」(NoteTimeline::ApplyGradation が書き換える範囲)
	int GradationSlotOf(int note) const { return note >= 0 && note < (int)gradationSlotOf_.size() ? gradationSlotOf_[note] : -1; }
	const std::vector<int>& EventNotes() const { return eventNotes_; }      // ゴーゴー・LEVELHOLD
	const TimeList& LyricNotes() const { return lyricNotes_; }              // 歌詞が変わるノーツ (重ねた譜面だけ。時刻の順)
	// 太鼓さん大次郎の再現: 過ぎるとゴーゴーの炎が切り替わるノーツ (時刻の順。最後に過ぎたものの TJANoteData::DaijiroGogo が、炎の状態になる)。
	// どの段が叩けるかで変わるので、分岐ごとの一覧と一緒に作り直す
	const TimeList& GogoNotes() const { return gogoNotes_; }

private:
	template<class Note> void BuildFrom(const std::vector<Note>& notes, const ChartData& chart);
	template<class Note> void BuildBranchLists(const std::vector<Note>& notes, const ChartData& chart);
	void BuildGogoNotes(const ChartData& chart);
	void BuildOverlayNotes(const std::vector<TMGNoteData>& notes, BranchType now);
	template<class Note> void BuildFlow(const std::vector<Note>& notes, const ChartData& chart);
	bool Matches(const ChartData& chart) const;

	// 作ったときの譜面 (別の譜面になっていたら作り直す)
	const void* builtData_ = nullptr;
	size_t builtSize_ = 0;
	bool builtTmg_ = false;
	int builtBranchRevision_ = -1;
	BranchType builtBranch_ = BranchType::Null;
	int revision_ = 0;
	int buildRevision_ = 0;

	TimeList all_;
	bool plain_ = false;                // 分岐も重ねたノーツも無い (今叩ける分岐の一覧は、all_ と同じになるので作らない)
	std::array<TimeList, 2> branchLists_; // 分岐の外・今の段のノーツの時刻順
	std::array<const TimeList*, 2> onBranch_{};
	int onBranchCount_ = 0;

	std::vector<int> rollNotes_;
	std::vector<int> suddenNotes_;
	std::vector<int> jposNotes_;
	std::vector<int> spawnNotes_;
	std::vector<int> gradationNotes_;
	std::vector<int> gradationSlotOf_;
	std::vector<int> eventNotes_;
	bool layered_ = false;
	bool timeOrder_ = false; // Before を時刻の順にするか
	std::vector<OverlayNote> overlayNotes_;
	std::vector<FlowRun> flow_;
	std::vector<FlowLane> lanes_;
	TimeList lyricNotes_;
	TimeList gogoNotes_;
};

} // namespace tmg
