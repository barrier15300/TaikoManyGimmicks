#pragma once
#include "Platform.h"
#include "Chart/LoadProgress.h"
#include "Chart/ChartData.h"
#include "Chart/ChartInfo.h"
#include "Chart/ChartSyntax.h"
#include "Chart/ChartParseCommon.h"
#include "Chart/ChartReadOptions.h"
#include "Chart/JiroBranchTimeline.h"

namespace tmg {

// .tja 譜面の 1 コースを ChartData::TJANoteDatas に変換する (旧 ChartLoadProcess の TJA 部分)
//
// BaseTaikoProject の ChartReader::GetNoteDatas と同じく、ChartInfoReader が求めた
// コースの範囲 ("#START" ～ "#END") だけを読む。命令は CommandTable で名前から処理を引く。
// 書き方の誤りは例外ではなく ChartResult (行・文字位置つき) で返す。
class TjaChartParser {
public:
	// seed: ドンカッ入れ替え (RandomRate) などの乱数の種。解析は読み込み用のスレッドで行うので、DxLib の GetRand は使わない
	// options: 読み方 (パーサーより長く持っておく)
	TjaChartParser(const ChartReadOptions& options, ChartData& chart, unsigned int seed);

	// .tmg 専用の命令が含まれている (= 変換しないと読めない) か
	static bool RequiresTmgConversion(const ChartSource& source);

	ChartResult<void> Parse(const ChartSource& source, const ChartInfo& info, const CourseInfo& course);
	// 進み具合を書く先 (読み込み画面の表示用。なくてよい)
	void SetProgress(LoadProgress* progress) { progress_ = progress; }
	// 知らない命令を知らせる先 (譜面エディターの書き方の確かめ用。なくてよい。演奏では黙って読み飛ばす)
	void SetNotices(ChartNotices* notices) { notices_ = notices; }


private:
	// ---- 命令 (#XXX) ----
	void Start();
	void BmScroll(const std::string& line);
	void HbScroll(const std::string& line);
	void Scroll(const std::string& line);
	void BpmChange(const std::string& line);
	void Measure(const std::string& line);
	void Delay(const std::string& line);
	void Section(const std::string& line);
	void LevelHold(const std::string& line);
	void BranchStart(const std::string& line);
	void BranchNormal(const std::string& line);
	void BranchExpert(const std::string& line);
	void BranchMaster(const std::string& line);
	void BranchEnd(const std::string& line);
	void BarlineOff(const std::string& line);
	void BarlineOn(const std::string& line);
	void GogoStart(const std::string& line);
	void GogoEnd(const std::string& line);
	void Sudden(const std::string& line);
	void JposScroll(const std::string& line);
	void Lyric(const std::string& line);
	void WriteBarlineOff(bool off);
	void EnterBranch(BranchType branch);
	// 段の外に出る (#BRANCHEND か、続けて書いた #BRANCHSTART)
	void LeaveLanes();
	// 次に置くノーツに付けるはずの命令 (ゴーゴー・#SECTION・#LYRIC など。1 度だけ起こるもの) が残っているか・無しにする
	bool HasEvents() const;
	void ClearEvents();
	// 残っている命令を、今の位置に空白のノーツを置いて付ける
	void FlushEvents();
	void WriteGogo(bool on);

	// 命令名の後ろの引数部分
	static std::string ArgumentText(const std::string& line, size_t nameLength);
	static double Number(const std::string& line, size_t nameLength);
	// EnvironmentMode = Taikojiro のときだけ使う: 太鼓さん次郎と同じく、行の先頭 maxLength 文字の中の引数から、先頭の数を読む
	// (数の後ろは見ない。読めなければ nullopt。命令は無視される)。ほかの環境では Number で引数全体から読む
	static std::optional<double> JiroCommandNumber(const std::string& line, size_t nameLength, size_t maxLength);
	// EnvironmentMode = Taikojiro: 太鼓さん次郎は秒数を小数点以下 3 桁 (10 進。1ms) までしか持てない (それより下の桁は無視される)。
	// オンなら秒数 seconds の小数点以下 4 桁目から下を 0 の方へ切り捨てる (オフならそのまま)。
	// 秒数ではない値 (BPM・SCROLL・MEASURE・分岐の条件値) は切り捨てない
	double JiroSeconds(double seconds) const;
	// EnvironmentMode = Taikojiro: 太鼓さん次郎は時刻も秒の小数点以下 3 桁 (1ms) までしか持てない。解析の終わりに呼ぶ。
	//   - 小節 (BPMCHANGE で区切ったかたまり) の i 文字目 (0 から) のノーツは、かたまりの頭から floor(小節の時間 × (i / N)) ms に置く
	//     (N は小節の文字数)。切り捨ては 1 個ずつなので後ろのノーツほどずれがたまることは無く、間隔が 1ms 未満の小節では
	//     いくつかのノーツが同じ時刻に重なる。かたまりの頭の時刻 (= 次の小節の位置) は切り捨ての影響を受けない (JiroDelay のとおり)
	//   - その上で、ノーツ・小節線・分岐の時刻を曲の頭 (BlankTime。SongOffset の分も除く) からの 1ms 単位に 0 の方へ切り捨てる
	//   - 次のノーツまでの間隔 (RelaTime) も、前後のノーツの時刻を動かした分だけ直す
	void QuantizeJiroTimes();
	// EnvironmentMode = Taikojiro: BMSCROLL/HBSCROLL の位置の切り捨てに使う、BPMCHANGE で区切った区間の長さ (JiroEnvironment)。
	// QuantizeJiroTimes の後に呼ぶ (1ms 単位にした時刻の差で測る)
	void MeasureJiroScrollSegments();
	void MarkJiroDummyRolls();
	void PlaceJiroStops(bool newMeasure, double timingShift);
	void SetJiroStopTempos();

	// ---- ノーツ行 ("1020,") ----
	ChartResult<void> ReadNoteLine(const ChartSource& source, int lineIndex, int endLine);
	// 小節の頭なら、小節末の ',' までにノーツ文字がいくつあるか先読みする
	ChartResult<void> BeginMeasure(const ChartSource& source, int lineIndex, int endLine);
	void CommitNote(char type, bool emptyBar);
	// current_.AbsTime に value を足す (丸めで落ちた分を absTimeLow_ に持って、次の足し算で戻す)
	void AddTime(double value);
	// EnvironmentMode = Taikojiro: ノーツを置く前に呼ぶ。小節の頭か BPMCHANGE の位置なら、前のかたまり・区間を閉じて、
	// 切り捨てた分だけ以降の時刻を早める
	void ApplyJiroBpmDelay(bool newMeasure);
	void Finish();

	TJANoteData& LastNote() { return chart_.TJANoteDatas.back(); }

	const ChartReadOptions& options_;
	ChartData& chart_;
	CommandTable<TjaChartParser> commands_;

	// ---- 解析中の状態 ----
	TJANoteData current_;     // 次に置くノーツの雛形 (旧 TJAMainData)
	TJANoteData branchBase_;  // 分岐開始時点の雛形 (旧 TJAMemData)
	// current_.AbsTime の足し算で丸めて落ちた分 (秒)。current_.AbsTime + absTimeLow_ が足した値の正確な和にほぼ等しい。
	// 時刻は #DELAY -200000 のような大きな値を足し引きして戻ることがあり、その間の double の誤差 (3e-11 秒ほど) が、
	// 極小の #MEASURE (1/99999999999999 など。2e-14 秒ほど) で付けたノーツの順番を入れ替えてしまうため (補償つきの和)
	double absTimeLow_ = 0;
	ChartParseCommon::SlotSpanRecorder slotSpans_; // (譜面エディター用: 小節の中の文字ごとの時刻)
	double branchBaseLow_ = 0; // branchBase_ の時点の absTimeLow_
	bool branchBaseBarlineOff_ = false; // branchBase_ の時点の nowbarlineoffflag_
	std::vector<int> balloon_;

	int barlinecount_[2]{ 0,0 }; // [0]:読んだ小節数 [1]:小節線を置いた数
	int barlinenote_ = 0;        // 今の小節に含まれるノーツ文字数
	int noteSourceLine_ = -1;    // 今読んでいる音符の行 (展開後の行。小節線の SourceLine にする)
	int jiroPreviousSlots_ = 16; // 次郎の初期値。小節頭の #DELAY は直前の小節の分割数を使う
	unsigned int jiroMeasureDenominator_ = 4;
	size_t jiroStopsPlaced_ = 0;
	int branchcount_ = 0;
	double offset_ = 0;
	double branchaddtime_ = 0;
	bool readbarflag_ = false;
	bool barClosed_ = false; // 今の小節の ',' を読んだ (後に続くのは、',' の無い、コースの最後の小節の文字)
	bool nowbarlineoffflag_ = false;
	bool writtenBarlineOff_ = false; // 最後に書いた #BARLINEOFF・#BARLINEON (段が変わっても戻さない。分岐の後は、これが続く)
	bool nowbranchstartflag_ = false;
	bool branchstartfindflag_ = false;
	int noteCount_ = 0;
	ChartParseCommon::OpenRolls openRolls_; // 始まって、まだ終わっていない連打
	// 太鼓さん次郎の BPMCHANGE によるズレの再現 (EnvironmentMode = Taikojiro)
	//   次郎は #BPMCHANGE のたびに「BPMCHANGE が掛かった最初の 1 小節の長さ」と「次の BPMCHANGE までの残りの小節をまとめた長さ」を
	//   それぞれミリ秒未満を切り捨てて計算しているらしく、1 回につき 0～2ms 判定位置が早くなる
	//   (例: BPM220 で BPMCHANGE 2 回・各 4 小節 → (1090 + 3272) × 2 = 8724ms。正しくは 8727.27ms)。
	//   小節の途中の BPMCHANGE も、その位置で区切る (BPMCHANGE から小節の終わりまでを「最初の 1 小節」とみなす。
	//   1 小節に何回も BPMCHANGE があれば、そのたびに区切る)。
	//   ここではかたまりを置き終えたところで、切り捨てた分だけ以降の時刻 (と直前のノーツの間隔) を早める
	class JiroDelay {
	public:
		bool active = false;     // BPMCHANGE の区間の中か (最初の BPMCHANGE より前はずらさない)
		bool firstChunk = false; // 今のかたまりが区間の最初のかたまりか
		double chunk = 0;        // 今のかたまり (小節、または BPMCHANGE で区切った小節の一部) の長さ (切り捨て前)
		double span = 0;         // 区間の 2 つ目以降のかたまりの長さの合計 (切り捨て前)
		// 今のかたまりで置いた文字の数 (かたまりの頭で 0 に戻る。BPMCHANGE が無くても使う。QuantizeJiroTimes 用)
		int chunkSlots = 0;
	};
	JiroDelay jiro_;
	JiroDelay jiroBranchBase_;   // 分岐開始時点の jiro_ (#N/#E/#M で戻す)

	// 太鼓さん次郎の分岐: 段で命令が違うときは、最初の段の時間の並びを後の段も使う (EnvironmentMode = Taikojiro。JiroBranchTimeline)
	JiroBranchTimeline jiroLanes_;
	TJANoteData jiroLeadEnd_;    // 最初の段の終わりの雛形 (分岐の後はここから続く)
	double jiroLeadEndLow_ = 0;
	JiroDelay jiroLeadEndDelay_;
	// 最初の段のノーツを置く前に、小節の頭と BPM の変わり目を覚える
	void RecordJiroLead(bool newMeasure, bool emptyBar);
	// 後の段のノーツを置く前に、最初の段の並びから時刻と BPM を決める
	struct JiroPlace {
		double step = 0;   // 置く文字の長さ (秒)
		double offset = 0; // かたまり (小節の頭か BPM の変わり目) の頭からの時間 (秒)
	};
	JiroPlace FollowJiroLead(bool newMeasure, bool emptyBar);
	// 今の小節の、位置 until より手前にある最初の段の BPM の変わり目に、空白のノーツを置く
	void PlaceJiroTempoMarks(double until);
	// 最初の段の並びを使うのをやめて、最初の段の終わりに戻る
	void LeaveJiroLanes();
	// これから置くノーツの時刻を変える (直前に置いたノーツの間隔も合わせる)
	void MoveTo(double time, double low);
	// #SCROLL の段ごとの今の値 (次郎では、分岐の後も段ごとに続く)
	JiroLaneScroll jiroLaneScroll_;
	void KeepJiroLaneScroll();
	void UseJiroLaneScroll();

	// ---- 太鼓さん大次郎 (EnvironmentMode = Taikodaijiro。決まりは DaijiroEnvironment) ----
	// #BRANCHSTART で覚えて、#N・#E・#M のたびに戻すもの (ノーツの雛形は branchBase_)
	class DaijiroBase {
	public:
		int number = 0;
		int barlines = 0; // それまでに置いた小節線の数
	};
	DaijiroBase daijiroBase_;
	// 今の小節の、頭の時刻 (DaijiroTime) と長さ (DaijiroEnvironment の「時刻」)
	class DaijiroBar {
	public:
		double head = 0;
		double length = 0;
		bool even = false; // 終わりを「頭 + 長さ」にしてよいか (途中で長さが変わらず、小節の文字だけを読んだ)
	};
	DaijiroBar daijiroBar_;
	// 1 文字分 (空の小節なら 1 小節分) 進める
	void AdvanceDaijiroTime(bool newMeasure, bool emptyBar);
	int daijiroNumber_ = 0;         // 次の要素の番号
	bool daijiroBarlineOn_ = false; // 今のまとまりで #BARLINEON を書いたか
	bool daijiroCommand_ = false;   // 知らない命令の数字を音符として読んでいるか
	bool scrollWritten_ = false;    // #SCROLL を書いてあったか
	void StartDaijiroBranch();
	void EnterDaijiroLane(BranchType branch);
	void LeaveDaijiroLanes();
	bool AtDaijiroBranchStart() const;
	void ReadDaijiroCommand(const ChartSource& source, int lineIndex, int endLine);
	// 知らない命令の行なら知らせる (知らせる先があるときだけ)。message: 何が起きるか ({0} は命令の名前)
	void NoticeUnknown(const ChartSource& source, int lineIndex, const std::string& line, const char* message) const;
	// 置いたノーツの要素 (小節線・音符) に番号を付け、範囲に入れる
	void RecordDaijiroElements(const ChartParseCommon::OpenRolls::Result& roll);
	// 要素を範囲と番号の順に並べて、同じもの (重なりの組) でまとめる
	void BuildDaijiroGroups();

	void LinkSuddenRollEnds();
	// ノーツごとの、かたまりの頭からの時間の 1ms 未満 (切り捨てて早める分。添字は TJANoteDatas と同じ。QuantizeJiroTimes で使う)
	std::vector<double> jiroNoteLag_;

	mutable std::mt19937 random_; // (定数の置き換え Math.random は const 関数から使う)
	// 0..max の整数 (sys::Random(max)・DxLib の GetRand(max) と同じ範囲)
	int Random(int max) const { return std::uniform_int_distribution<int>(0, max)(random_); }
	std::string line_; // 読んでいる行 (行ごとに文字列を作らず、同じ領域を使い回す)
	LoadProgress* progress_ = nullptr;
	ChartNotices* notices_ = nullptr;
};

} // namespace tmg
