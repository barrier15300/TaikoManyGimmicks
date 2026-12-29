#pragma once
#include "Platform.h"
#include "Chart/ChartTypes.h"
#include "Play/EffectList.h"
#include "Play/NoteIndex.h"
#include "Play/NoteMotion.h"

namespace tmg {

class PlaySession;

// 時刻に応じて譜面の「演出状態」を進める (旧 ChartDrawProc)
//   SUDDEN / JPOSSCROLL / NOTESPAWN / GRADATION / ゴーゴー / 現在 BPM・歌詞
// 旧実装と同じく描画スレッドから毎フレーム呼ばれる。
//
// 描く時刻で決まる音符の様子 (NoteMotion・JposState・GRADATION の値など) は、ここが持つ。音符は書き換えない。
// どの命令が効いているかは、進めるたびに、時刻から求め直す (EffectList)。前に進めたときの続きを足していくのは、TJAPlayer3 の再現の JPOSSCROLL だけ
// 譜面が変わったら (NoteIndex::BuildRevision)、次の UpdateTja/UpdateTmg で初めからにする。その前に読んでもよい (譜面に書いてあるままの様子を返す)
class NoteTimeline {
public:
	explicit NoteTimeline(PlaySession& session) : session_(session) {}

	// 音符の様子を進め、判定枠の移動量 (Note_addx/y) と現在 BPM 等を ChartData に反映する
	// (全ノーツは見ず、NoteIndex の種類ごとの一覧に載っているノーツだけを旧実装と同じ処理で更新する)
	//
	// drawTime: このフレームでノーツの位置を求める時刻 (PlayingRenderer::NoteClock)。
	//   表示だけに効く出来事 (NOTESPAWN の表示・非表示、SUDDEN の出現・動き出し) はこの時刻で決める。
	//   ゲーム処理の時刻 (chart.NowTime) で決めると、描く時刻のほうが少し進んでいるフレームで「判定枠を過ぎた位置に描かれるのに
	//   まだ消えていない」(NOTESPAWN の消える位置が判定枠より数 px 先になる)・SUDDEN の動き出しで位置が跳ぶ、が起こる。
	//   BMSCROLL/HBSCROLL の「通過したら自分の BPM で流れる」(BmPassed)・「逆走区間の前に戻ってくるノーツを先に出す」(UpdateReturning)、
	//   今の BPM・HiSpeed・歌詞 (どれも位置か表示にだけ効く) もこの時刻で決める。逆走式ダミーのように BPM が極端だと、
	//   1ms の違いで位置が何小節分も変わるので、位置を求める時刻と食い違うとフレームによって表示が崩れる。
	//   LEVELHOLD・ゴーゴー (成績・分岐に効く)、JPOSSCROLL、GRADATION (JUDGEDELAY を動かしうる) は旧実装どおり
	//   ゲーム処理の時刻で決める。録画の書き出しでは、2 つの時刻の差は設定 JudgeOffset の分だけ
	//
	// 譜面制作モードの停止中は、始めから今の段だったときの、表示している時刻の様子になる (カーソルを戻せば元に戻る)。
	// 停止中は、表示している時刻ちょうどのものも過ぎたことにする: BMSCROLL/HBSCROLL の見え方・今の BPM・HiSpeed・歌詞・ゴーゴー・LEVELHOLD
	// (小節の頭の BPM 変化が、その小節を表示した時点で効くように)。SUDDEN・JPOSSCROLL・NOTESPAWN・GRADATION は、停止中も、過ぎてから効く
	void UpdateTja(double drawTime);
	void UpdateTmg(double drawTime);
	// 次郎の停止中は譜面の描画時刻だけを止める。
	double TjaDrawTime(double time) const;

	// ---- 音符 (番号 note) の今の様子 ----
	// SUDDEN と BMSCROLL/HBSCROLL (後のほうは RebuildBmPositions の後に読む)
	NoteMotion MotionOf(int note) const;
	// スクロール・JUDGEDELAY・色・大きさなど (.tmg)。#GRADATION の範囲の中なら、今の値
	// (旧実装は範囲の全ノーツに毎フレーム値を書き込んでいた。範囲は数万ノーツになるので、範囲ごとの今の値だけを計算し、読むときに重ねる)
	TMGNoteParams ParamsOf(int note);
	// 出ているか (.tmg の #NOTESPAWN)
	bool Displayed(int note) const;
	// notes (ノーツの番号) から、出ていないものを除く (NoteCuller。#NOTESPAWN の無い譜面なら、何もしない)
	void EraseUndisplayed(std::vector<int>& notes) const;
	// JPOSSCROLL の進み (付いていないノーツなら、初めのまま)
	JposState JposOf(int note) const;

	// SUDDEN で止まっている (NoteMotion::Stopped) ノーツ。直前の UpdateTja/UpdateTmg の結果 (NoteCuller が使う)
	const std::vector<int>& StoppedSuddenNotes() const { return stoppedSudden_; }

	// BMSCROLL/HBSCROLL: ノーツの位置の元 (NoteMotion) を作り直す。UpdateTja/UpdateTmg の後、位置を求める前に毎フレーム呼ぶ。
	// .tmg では、基準のノーツ (通過したノーツか先頭) からの道のりを、流れの順 (NoteIndex::Flow) に、ノーツごとの速さ (BPM × HISPEED) で足していく。
	// (今の速さで割って時刻に直さないので、HISPEED が 0 でも割らずに済む)
	// .tja では、判定枠からの距離を求める。
	//   通過したノーツ (BmPassed) と、逆走区間の前に戻ってくるノーツは、自分の時刻と BPM で決める。ほかは、通過したノーツから流れの順
	//   (NoteIndex::Flow) に「次のノーツまでの間隔 × そのノーツの BPM / 今の BPM」を足して、今の BPM で流れたとした場合の時刻で決める。
	//   太鼓さん次郎の環境で読んだ譜面 (ChartData::JiroScrollRounding) なら、区間ごとの切り捨てによる位置のずれ (NoteMotion::jiroX/Y) も求める:
	//   通過したノーツから見て、間にある区切り (BPMCHANGE) で終わる区間の分だけ (JiroEnvironment::ScrollRounding)
	void RebuildBmPositions();

private:
	// 持っている様子が、今の譜面のものか (差し替えた後、まだ進めていなければ違う)
	bool Current() const;
	// UpdateTja・UpdateTmg の始め (一覧の作り直し・時刻と段を進める・SUDDEN・BMSCROLL)
	template<class Note> void BeginUpdate(double drawTime);
	// 譜面が変わった: 命令の一覧を作り直す
	template<class Note> void Rebuild(const std::vector<Note>& notes);
	// 段が変わった: どの命令が効くかを決め直す
	void ChangeLanes();

	template<class Note> void UpdateSudden(const std::vector<Note>& notes);
	// どこまで判定枠を過ぎたか (bmClock_) と、戻ってくるノーツの範囲 (.tja)
	template<class Note> void UpdateBmScroll();
	// 判定枠を過ぎた (BMSCROLL/HBSCROLL: 自分の速さで流れる)
	template<class Note> bool BmPassed(const Note& note) const { return bmClock_.Passed(note.AbsTime); }
	void RebuildTjaPositions();
	void RebuildTmgPositions();
	// 通過した変化点の次の変化点が逆走 (BPM × 拍子 < 0) なら、その変化点より前の時刻に戻ってくるノーツを先に出す。その範囲 (returning_) を、今の時刻まで進める
	void UpdateReturning();
	void BuildReturning();
	void UpdateNoteSpawns(const std::vector<TMGNoteData>& notes);
	// 判定枠の移動の、始まる前の様子
	template<class Note> static JposState JposStart(const Note& note);
	// time (秒) までに、which 番目 (jposSteps_ の順) より前の判定枠の動き (TMG) が動かす量の合計を打ち消す移動量 (x, y)
	std::pair<double, double> JposTakenBack(size_t which, double time) const;
	// 区間 region (ChartData::JposRegions の番号) が、time (秒) までに動かした量 (x, y)。始まっていない・流れない段のものなら 0
	std::pair<double, double> JposRegionOffset(size_t region, double time) const;
	void BuildJposSteps();
	void ComputeGradation(int slot);
	// BPM・歌詞・LEVELHOLD・ゴーゴー (TJA/TMG 共通部分)
	template<class Note> void ApplyPassedEvents(const std::vector<Note>& notes);
	void BuildJiroSegments();
	int JiroBreakAt(size_t run, const TJANoteData& note) const;
	double JiroOffset(double scroll, int fromBreak, int toBreak, size_t firstStop, size_t lastStop);
	double JiroTimedTravel(double scroll, double noteTime, int current, int target);
	int JiroTempoAt(double time) const;

	PlaySession& session_;

	int chartRevision_ = -1; // どの譜面のものか (NoteIndex::BuildRevision)
	int frame_ = 0;          // 進めた回数

	// ---- どこまで過ぎたか ----
	EffectList::Clock drawClock_; // 描画の時刻で効くもの (SUDDEN・NOTESPAWN)
	EffectList::Clock gameClock_; // ゲーム処理の時刻で効くもののうち、止めた時刻ちょうどのもの (upTo) も過ぎたことにするもの (ゴーゴー・LEVELHOLD)
	double gameTime_ = EffectList::Clock::kNever; // ほかの、ゲーム処理の時刻で効くもの (JPOSSCROLL・GRADATION)
	// 前に進めたときの段
	class Lane {
	public:
		int revision = -1; // ChartData::BranchRevision
		BranchType branch = BranchType::Null;
		bool stopped = false; // 譜面制作モードの停止中
		bool operator==(const Lane&) const = default;
	};
	Lane lane_;

	// ---- 命令の一覧 (EffectList) と、進めるたびに求め直す、音符の様子 ----
	EffectList suddens_;               // NoteIndex::SuddenNotes の k 番目: 2k 出る・2k + 1 動き出す
	std::vector<int> suddenHeads_;     // 連打の終点なら、始点 (SuddenNotes の添字。ほかは -1)
	std::vector<std::uint8_t> sudden_; // NoteMotion::sudden (全ノーツ)
	std::vector<int> stoppedSudden_;   // SUDDEN で止まっているノーツ
	EffectList gogos_;                 // #GOGOSTART・#GOGOEND
	int gogoSwitch_ = -1;              // 前に進めたときに効いていたもの (gogos_ の番号)
	EffectList holds_;                 // #LEVELHOLD
	// #NOTESPAWN の付いたノーツから、次のものの手前まで (NoteIndex::SpawnNotes の順) に、どの命令が効くか
	class SpawnSource {
	public:
		int first = 0; // そのノーツの命令の始まり (spawns_ の番号)
		int count = 0; // 〃 数 (無ければ 0)
	};
	class SpawnSlot {
	public:
		SpawnSource spawn, vanish; // 出す・消す命令の付いているノーツ
		std::optional<bool> shown; // 出ているか (まだ何も効いていなければ、譜面に書いてあるまま)
		SpawnSource& Of(NoteSpawnType type) { return type == NoteSpawnType::Spawn ? spawn : vanish; }
	};
	EffectList spawns_; // SpawnNotes の順に、付いている #NOTESPAWN を全部
	std::vector<NoteSpawnType> spawnTypes_; // 〃
	size_t spawnPassed_ = 0;                // 時刻を過ぎた数 (段もこれも変わらなければ、どのノーツが出ているかも変わらない)
	std::vector<std::uint8_t> displayed_;   // 出ているか (全ノーツ。#NOTESPAWN があるときだけ。無ければ空)
	std::vector<SpawnSlot> spawnSlots_;
	EffectList jposScrolls_;       // NoteIndex::JposNotes の順
	std::vector<double> jposEnds_; // 〃 途中で叩けない段になって止まった時刻 (流れていれば無限大)
	std::vector<JposState> jpos_;  // 〃
	// 判定枠の動き (.tmg) を、効く順に並べたもの: #JPOSSCROLL (NoteIndex::JposNotes の添字) か、#JPOSSTART の区間 (ChartData::JposRegions の添字)
	class JposStep {
	public:
		int scroll = -1;
		int region = -1;
	};
	std::vector<JposStep> jposSteps_;
	std::vector<std::pair<double, double>> jposFrom_; // 区間ごとの、始まったときの移動量 (それまでの動きの合計)

	// ---- BMSCROLL/HBSCROLL のノーツの位置の元 (RebuildBmPositions。使う譜面だけ、全ノーツ分) ----
	bool bmPlaced_ = false;            // 前に進めてから、もう作った
	std::vector<double> bmPosition_;   // .tja: NoteMotion::position
	class JiroOffsets {
	public:
		double x = 0;
		double y = 0;
	};
	std::vector<JiroOffsets> jiroOffsets_; // 〃 NoteMotion::jiroX/Y (太鼓さん次郎の再現だけ)
	class BmPlace {
	public:
		double anchorTime = 0;
		double distance = 0;
	};
	std::vector<BmPlace> bmPlaces_; // .tmg: NoteMotion::anchorTime・distance

	double drawTime_ = 0; // UpdateTja/UpdateTmg に渡された描画の時刻
	EffectList::Clock bmClock_; // UpdateBmScroll: どこまで判定枠を過ぎたか
	bool bmEditing_ = true; // 前に進めたとき、譜面制作モードで止まっていた (か、まだ進めていない)
	double lastBmDrawTime_ = 0;
	// TJAPlayer3 の JPOSSCROLL (前のフレームの演奏の時刻からの差分で動かす) の、前のフレームの時刻
	double jposPreviousTime_ = -std::numeric_limits<double>::infinity();
	// 逆走区間の前に戻ってくるノーツの範囲 (段の流れ (NoteIndex::Lanes) ごと)
	class ReturningLane {
	public:
		class Change {
		public:
			int note = 0;
			double direction = 0; // BPM × 拍子
			bool passed = false;
		};
		class Rewrite {
		public:
			int from = 0;         // この変化点から後ろは、
			bool reverse = false; // 逆走で、
			double start = 0;     // この時刻より前のノーツを先に出す
		};
		std::vector<Change> changes;   // 配列の順
		std::vector<int> byTime;       // changes の添字を、時刻の順に
		size_t passed = 0;             // byTime のうち通過した数
		std::vector<Rewrite> rewrites; // from の順。後ろの範囲が前の範囲を打ち切る
	};
	std::vector<ReturningLane> returning_;
	std::vector<int> laneOfRun_; // 流れのひと続き (NoteIndex::Flow) ごとの、どの段で決めるか (returning_ の添字)
	int returningRevision_ = -1; // NoteIndex::Revision
	std::vector<double> bmRunEnd_; // RebuildBmPositions: 流れのひと続きの、終わりのノーツの時刻 (使い回す)
	std::vector<char> pathRuns_;        // RebuildBmPositions (TJAPlayer の環境): 基準のノーツからさかのぼった、流れのひと続き (使い回す)

	// RebuildBmPositions の区間ごとの切り捨て (太鼓さん次郎の環境)。区切りごとの切り捨てのずれは、ノーツのスクロールによって変わる
	// (区間の長さ × スクロールを切り捨てる) ので、使ったスクロールの値ごとに「最初の区切りからの合計」を作っておく
	// 区切りの番号は、配列の順に 1 から数えたもの (TJANoteData::JiroBreakCount)。譜面分岐があると、配列で手前の区切りは別の段のもののことがあるので、
	// 区切りごとに、流れの中で 1 つ手前の区切り (jiroPreviousBreaks_) からの長さで求め、そこからの合計にする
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
		int chainBreak = 0;   // 終わりのノーツの位置を足し始めたノーツの区切り (RebuildBmPositions が毎フレーム書く)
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
	class GradationSlot {
	public:
		int firstValue = 0;   // 今の値: 開始ノーツの GradationData::Tracks の k 番目は gradationValues_[firstValue + k]
		int frame = -1;       // 計算したとき (frame_)
		bool started = false; // 変化が始まった (始まる前のノーツは、譜面に書いてあるまま)
		bool ended = false;   // gradationValues_ にあるのは、終わりの値
	};
	EffectList gradations_; // 変化の始まり
	std::vector<GradationSlot> gradationSlots_;
	std::vector<double> gradationValues_;
};

} // namespace tmg
