#pragma once
#include "Platform.h"
#include "Chart/ChartTypes.h"
#include "Play/NoteIndex.h"

namespace tmg {

class PlaySession;

// 時刻に応じて譜面の「演出状態」を進める (旧 ChartDrawProc)
//   SUDDEN / JPOSSCROLL / NOTESPAWN / GRADATION / ゴーゴー / 現在 BPM・歌詞
// 旧実装と同じく描画スレッドから毎フレーム呼ばれる。
class NoteTimeline {
public:
	explicit NoteTimeline(PlaySession& session) : session_(session) {}

	// ノーツの演出状態を更新し、判定枠の移動量 (Note_addx/y) と現在 BPM 等を ChartData に反映する
	// (全ノーツは見ず、NoteIndex の種類ごとの一覧に載っているノーツだけを旧実装と同じ処理で更新する)
	//
	// drawTime: このフレームでノーツの位置を求める時刻 (PlayingRenderer::NoteClock)。
	//   表示だけに効く出来事 (NOTESPAWN の表示・非表示、SUDDEN の出現・動き出し) はこの時刻で決める。
	//   ゲーム処理の時刻 (chart.NowTime) で決めると、描く時刻のほうが少し進んでいるフレームで「判定枠を過ぎた位置に描かれるのに
	//   まだ消えていない」(NOTESPAWN の消える位置が判定枠より数 px 先になる)・SUDDEN の動き出しで位置が跳ぶ、が起こる。
	//   BMSCROLL/HBSCROLL の「通過したら自分の BPM で流れる」(BMFlag)・「逆走区間の前に戻ってくるノーツを先に出す」(BpmSpawnFlag)、
	//   今の BPM・HiSpeed・歌詞 (どれも位置か表示にだけ効く) もこの時刻で決める。逆走式ダミーのように BPM が極端だと、
	//   1ms の違いで位置が何小節分も変わるので、位置を求める時刻と食い違うとフレームによって表示が崩れる。
	//   LEVELHOLD・ゴーゴー (成績・分岐に効く)、JPOSSCROLL、GRADATION (JUDGEDELAY を動かしうる) は旧実装どおり
	//   ゲーム処理の時刻で決める。録画の書き出しでは、2 つの時刻の差は設定 JudgeOffset の分だけ
	//
	// 譜面制作モードの停止中は、一度きりで進む状態 (SUDDEN・JPOSSCROLL・NOTESPAWN・ゴーゴー・LEVELHOLD、今の BPM・HiSpeed・歌詞) を
	// 毎回読み込んだときの値に戻してから、表示している時刻まで進め直す (カーソルを戻せば元に戻る。RestoreForEdit)。
	// GRADATION・BMSCROLL/HBSCROLL は、それぞれ ApplyGradation・NoteProgress が停止中は毎回作り直している
	void UpdateTja(double drawTime);
	void UpdateTmg(double drawTime);
	// 次郎の停止中は譜面の描画時刻だけを止める。
	double TjaDrawTime(double time) const;

	// GRADATION の値をノーツに反映する (TMG)。ノーツのスクロール・JUDGEDELAY・色・大きさなどを読む前に必ず呼ぶ
	//
	// 旧実装は GRADATION の範囲の全ノーツに、毎フレーム同じ値を書き込んでいた。範囲が長い (数万ノーツ) と重いので、
	// UpdateTmg では「範囲ごとの今の値」だけを計算し、ノーツへの書き込みは読む直前にここで行う。
	// 書き込む値は旧実装と同じ (同じ範囲の同じパラメータに、最後に計算した値) なので、読んだ結果は変わらない。
	void Materialize(int note);

	// 演奏の進みで書き換わる状態 (SUDDEN・JPOSSCROLL・NOTESPAWN・ゴーゴーなど) を、読み込んだときの値に戻す。
	// 譜面制作モードの停止中に、譜面を差し替える前に呼ぶ (差し替えた譜面を後で戻せるように)
	void RestoreInitial();

	// SUDDEN で止まっている (SuddenFlag == 1) ノーツ。直前の UpdateTja/UpdateTmg の結果 (NoteCuller が使う)
	const std::vector<int>& StoppedSuddenNotes() const { return stoppedSudden_; }

	// BMSCROLL/HBSCROLL (.tja): 今の BPM で流れたとした場合の時刻 (BMTime) を作り直す。UpdateTja の後、位置を求める前に毎フレーム呼ぶ。
	//   通過したノーツ (BMFlag) から流れの順 (NoteIndex::Flow) に「次のノーツまでの間隔 × そのノーツの BPM / 今の BPM」を足していく。
	//   太鼓さん次郎の環境で読んだ譜面 (ChartData::JiroScrollRounding) なら、区間ごとの切り捨てによる位置のずれ (JiroOffsetX/Y) も求める:
	//   通過したノーツから見て、間にある区切り (BPMCHANGE) で終わる区間の分だけ (JiroEnvironment::ScrollRounding)
	void RebuildBmTime();

private:
	template<class Note> bool OnBranch(const Note& item) const;
	// UpdateTja・UpdateTmg の始め (一覧の作り直し・初期状態・編集の停止中の復元・SUDDEN・BMSCROLL)。譜面制作モードの停止中なら true
	template<class Note> bool BeginUpdate(double drawTime);
	// UpdateTja・UpdateTmg の終わり (過ぎたノーツの演出。停止中はゴーゴーの炎を保つ)
	template<class Note> void EndUpdate(std::vector<Note>& notes, bool editing);
	// BPM などを切り替える時刻を過ぎたか。譜面制作モードの停止中は、表示時刻ちょうどのノーツも過ぎたことにする
	// (小節の頭で BPM が変わるとき、その小節を表示した時点で新しい BPM の見え方にする。NoteProgress と同じ境界)
	template<class Note> bool Passed(const Note& item) const;

	template<class Note> void UpdateSudden(std::vector<Note>& notes, int index);
	// BMFlag・BpmSpawnFlag (演奏中のみ。譜面制作モードの停止中は NoteProgress が表示時刻から作り直す)
	//   前のフレームから描画の時刻までに過ぎたノーツを、配列の順に 1 回ずつ処理する (旧実装はゲーム処理の 1 回ごとに配列の順)
	template<class Note> void UpdateBmScroll(std::vector<Note>& notes);
	// 通過した BPMCHANGE (index) の次の変化点が逆走 (BPM × 拍子 < 0) なら、その変化点より前の時刻に戻ってくるノーツを先に出す
	// (旧 NoteProgress::UpdateBpmSpawnForPlay。処理した変化点は BpmchangeFlag を下ろす)。次の変化点は、同じ段の流れの中で探す (NoteIndex::Lanes)
	void UpdateBpmSpawn(std::vector<TJANoteData>& notes, int index);
	void ShowReturningNotes(std::vector<TJANoteData>& notes, const NoteIndex::FlowLane& lane, int index);
	// 分岐が決まって今の流れが変わったとき、今の流れの、最後に通過した変化点をもう一度処理する
	void RefreshBpmSpawn(std::vector<TJANoteData>& notes);
	template<class Note> void CollectStoppedSudden(const std::vector<Note>& notes);
	void ApplyNoteSpawn(int index, int which, double now);
	// time (秒) までに、index より前の JPOSSCROLL (TMG) が動かす量の合計を打ち消す移動量 (x, y)
	std::pair<double, double> JposTakenBack(int index, double time) const;
	// 譜面制作モードの停止中で、時刻・譜面・段が、前に進めたときのままか (そのままなら、進め直しても同じになる)
	bool SameStop(double drawTime);
	void EnsureGradationState();
	// 時刻と段を進める。範囲の値は、その範囲の音符を読むとき (Materialize) に計算する
	void UpdateGradations(const std::vector<TMGNoteData>& notes);
	void ComputeGradation(int slot);
	// BPM・歌詞・LEVELHOLD・ゴーゴー (TJA/TMG 共通部分)
	template<class Note> void ApplyPassedEvents(std::vector<Note>& notes);

	// 読み込んだときの演出状態を覚える (NoteIndex を作り直したとき。まだ何も進めていない)
	template<class Note> void EnsureInitialState(const std::vector<Note>& notes);
	// 譜面制作モードの停止中: 演出状態を読み込んだときの値に戻す (この後の処理で表示している時刻まで進め直す)。
	// ゴーゴーの始まった時刻は、戻す前もゴーゴー中で進め直した後もゴーゴー中なら引き継ぐ (KeepGogoStartForEdit)
	template<class Note> void RestoreForEdit(std::vector<Note>& notes);
	void KeepGogoStartForEdit();
	void ApplyJiroLaneScroll();
	void BuildJiroSegments();
	int JiroBreakAt(size_t run, const TJANoteData& note) const;
	double JiroOffset(double scroll, int fromBreak, int toBreak, size_t firstStop, size_t lastStop);
	double JiroTimedTravel(double scroll, double noteTime, int current, int target);
	int JiroTempoAt(double time) const;

	PlaySession& session_;
	std::vector<int> stoppedSudden_;

	// 読み込んだときの演出状態 (EnsureInitialState。譜面制作モードの停止中に戻す)
	class JposState {
	public:
		int flag = 0;
		double motionX = 0, motionY = 0, addX = 0, addY = 0;
	};
	int initialRevision_ = -1;                // NoteIndex::BuildRevision
	std::vector<int> initialSudden_;          // SuddenNotes の順
	std::vector<JposState> initialJpos_;      // JposNotes の順
	std::vector<GOGOTime> initialGogo_;       // EventNotes の順
	std::vector<NoteSpawnType> initialSpawn_; // SpawnNotes の NOTESPAWN を順に並べたもの (TMG)
	std::vector<char> initialDisplay_;        // 全ノーツの DisplayFlag (TMG。NOTESPAWN があるときだけ)
	std::vector<NoteIndex::Step> spawnSteps_; // NOTESPAWN (TMG) を、効く順に
	double spawnTime_ = -std::numeric_limits<double>::infinity(); // 前に進めたときの描画の時刻
	int spawnBranchRevision_ = -1;
	// 前に進めたときの様子 (SameStop)
	class StopPoint {
	public:
		bool stopped = false;
		double drawTime = 0, nowTime = 0;
		int build = -1, branchRevision = -1;
		BranchType branch = BranchType::Null;
		bool operator==(const StopPoint&) const = default;
	};
	StopPoint stop_;
	double initialBpm_ = 0;
	double initialHiSpeed_ = 0;
	int initialLyric_ = 0;
	bool initialLevelHold_ = false;
	bool initialGogoFlag_ = false;
	// RestoreForEdit の前のゴーゴーの炎
	bool gogoWasOn_ = false;
	double gogoStart_ = 0;
	double drawTime_ = 0; // UpdateTja/UpdateTmg に渡された描画の時刻
	double stoppedAt_ = std::numeric_limits<double>::quiet_NaN(); // 譜面制作モードで停止している時刻。動き出したら忘れる (大次郎の炎)

	// UpdateBmScroll: 時刻順の一覧 (NoteIndex::All) のうち処理し終えた数。演奏を始め直したら初めから
	size_t bmCursor_ = 0;
	int bmRevision_ = -1;
	bool bmEditing_ = true;
	double lastBmDrawTime_ = 0;
	// TJAPlayer3 の JPOSSCROLL (前のフレームの演奏の時刻からの差分で動かす) の、前のフレームの時刻
	double jposPreviousTime_ = -std::numeric_limits<double>::infinity();
	std::vector<int> bmWork_; // このフレームに過ぎたノーツ (使い回す)
	int bmFlowRevision_ = -1;           // 今の流れの版 (NoteIndex::Revision)
	std::vector<int> passedBpmChanges_; // 通過した変化点 (逆走でないもの。通過した順)。譜面分岐のある譜面だけ
	std::vector<char> pathRuns_;        // RebuildBmTime (TJAPlayer の環境): 基準のノーツからさかのぼった、流れのひと続き (使い回す)

	// RebuildBmTime の区間ごとの切り捨て (太鼓さん次郎の環境)。区切りごとの切り捨てのずれは、ノーツのスクロールによって変わる
	// (区間の長さ × スクロールを切り捨てる) ので、使ったスクロールの値ごとに「最初の区切りからの合計」を作っておく
	// 区切りの番号は、配列の順に 1 から数えたもの (TJANoteData::JiroBreakCount)。譜面分岐があると、配列で手前の区切りは別の段のもののことがあるので、
	// 区切りごとに、流れの中で 1 つ手前の区切り (jiroPreviousBreaks_) からの長さで求め、そこからの合計にする
	int laneScrollRevision_ = -1;                        // NoteIndex::Revision (ApplyJiroLaneScroll)
	int jiroRevision_ = -1;                              // NoteIndex::Revision (譜面・今の流れが変わったら作り直す)
	std::vector<double> jiroSegments_;                   // 区切りごとの手前の区間の長さ (px。スクロール 1)
	std::vector<int> jiroPreviousBreaks_;                // 区切りごとの、流れの中で 1 つ手前の区切り (無ければ 0)
	// 流れのひと続き (NoteIndex::Flow と同じ並び) の区切り
	class JiroRun {
	public:
		int written = 0;      // 配列で、このひと続きより前にある区切りの数
		int entered = 0;      // 流れの中で、このひと続きに入る前の最後の区切り
		double length = 0;    // 最後の区切りから、終わりのノーツまでの長さ (px)
		bool measured = true; // 次の区切りの手前の長さに、読み込んだときの値 (JiroSegmentPx。配列の順に測ったもの) が使えるか
		int chainBreak = 0;   // 終わりのノーツの位置を足し始めたノーツの区切り (RebuildBmTime が毎フレーム書く)
	};
	std::vector<JiroRun> jiroRuns_;
	std::vector<JiroScrollStop> jiroStopsByTime_;
	std::vector<int> jiroTempoNotes_; // BPMCHANGE の一覧 (譜面に書かれた順)
	NoteIndex::TimeList jiroTempoTimes_;
	struct JiroOffsetSums {
		std::vector<double> rounding;
		std::vector<double> stops;
		std::vector<std::uint32_t> tempoTravel;
	};
	std::map<double, JiroOffsetSums> jiroPrefix_; // スクロール値ごとの区間丸めと停止の補正の累積和
	// その覚え (スクロールの値の種類が kMaxJiroPrefix を超えたら、捨てて覚え直す。値の種類がとても多い譜面でメモリが増え続けないように)
	JiroOffsetSums& JiroPrefix(double scroll);
	static inline constexpr size_t kMaxJiroPrefix = 64;

	// GRADATION の範囲 1 つ (NoteIndex::GradationNotes の順)。
	// 今の値は、その範囲のノーツをそのフレームで初めて読むときに計算する (描かない範囲は計算しない)。
	// 計算したかどうかは描き方で変わるので、変化が始まったかどうか (reached) は、それとは別に覚える
	class GradationSlot {
	public:
		double start = 0;       // 変化の始まり (演奏の時刻。秒)
		int firstValue = 0;     // 今の値: 開始ノーツの GradationData::Tracks の k 番目は gradationValues_[firstValue + k]
		unsigned int stamp = 0; // 値の版 (計算するたびに増える)
		int frame = 0;          // 計算したフレーム (gradationFrame_)
		bool playable = false;  // 開始ノーツが、今の段で叩ける
		bool reached = false;   // 叩ける間に変化が始まった (その後で叩けない段になっても、終わりまで進める:
		                        // 範囲の後ろの、ほかの段・分岐の外のノーツにも効いている)
		bool waiting = true;    // まだ始まっていないときの値 (ノーツは読み込んだときのまま)
		bool done = false;      // 終わりの値を計算した (時刻が戻るまで変わらない)
	};
	int gradationRevision_ = -1; // NoteIndex::BuildRevision (譜面が変わったら作り直す)
	std::vector<GradationSlot> gradationSlots_;
	std::vector<double> gradationValues_;
	std::vector<unsigned int> noteStamp_; // ノーツごとに反映した版
	// 範囲の始めの値と違う値を書いてあるノーツ (範囲の間に書いた命令。ノーツの順)。始まる前に戻したときに使う
	class WrittenValue {
	public:
		int note = 0;
		GradationParamType param = {};
		double value = 0;
	};
	std::vector<WrittenValue> gradationWritten_;
	int gradationFrame_ = 0;
	double gradationTime_ = 0; // 今の時刻 (UpdateGradations)
	bool gradationEditing_ = false;
	int gradationBranchRevision_ = -1;
	BranchType gradationBranch_ = BranchType::Null;
};

} // namespace tmg
