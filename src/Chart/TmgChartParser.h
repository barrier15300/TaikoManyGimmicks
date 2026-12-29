#pragma once
#include "Platform.h"
#include "Chart/LoadProgress.h"
#include "Chart/ChartData.h"
#include "Chart/ChartInfo.h"
#include "Chart/ChartSyntax.h"
#include "Chart/ChartParseCommon.h"
#include "Chart/ChartReadOptions.h"
#include "Util/Formula.h"

namespace tmg {

// 譜面を上から読み進めるときの状態: 次に置くノーツの雛形と時刻・まだ音符に付けていない命令・途中の譜面分岐・#GRADATION・連打など。
// #LAYERSTART〜#LAYEREND では、これの写しを取っておいて、範囲ごとに始まりへ・重ね終わったら元の範囲の終わりへ戻す
// (TmgChartParser::SaveFlow)。範囲ごとに分かれるものは、パーサーに直に置かずに、必ずここに置く (置き忘れると範囲の境目で混ざる)
class TmgChartFlow {
protected:
	TMGNoteData current_;     // 次に置くノーツの雛形 (旧 TMGMainData)
	// 次に置くノーツに付ける #GRADATION・#NOTESPAWN・#CHANGESEVOL・#FORCEEND (ノーツの外に置くもの。
	// 置くときに ChartData::Gradations・NoteSpawns・SeVolumeChanges・ForceEndNotes へ移す。PlaceNote)
	class PendingEvents {
	public:
		GradationData gradation;
		std::vector<NoteSpawnData> spawns;
		std::optional<double> seVolume;
		bool forceEnd = false;
		// 次の音符から始まる・次の音符で終わる判定枠の動き (ChartData::JposRegions の番号)
		std::vector<int> jposStarts;
		std::vector<int> jposEnds;
		int jposScroll = -1; // 付ける #JPOSSCROLL (ChartData::JposScrolls の番号)
	};
	PendingEvents pending_;            // current_ に付ける分

	double barlineTime_ = 0;        // この流れで最後に置いた小節線の時刻 (#BRANCHSTART の判定の時刻)
	bool nowbarlineoffflag_ = false;

	int branchcount_ = 0;
	double branchaddtime_ = 0;
	bool nowbranchstartflag_ = false;
	size_t branchLayer_ = 0;        // 今の #BRANCHSTART を書いた所の、#LAYERSTART の深さ

	class GradationState {
	public:
		int start = 0;       // #GRADATION(Start) の音符
		int latest = -1;     // #GRADATION(Start)〜(End) の間: 一番新しい GRADATION (Start か、その続き) を持つ音符 (無ければ -1)
		bool active = false; // #GRADATION(Start)〜(End) の間
	};
	GradationState gradation_;

	// 効いている #NOTESPAWN の、出る (消える) 時刻と、その命令の付いた音符
	class SpawnTime {
	public:
		std::optional<double> time;
		int note = -1;
		bool operator==(const SpawnTime&) const = default;
	};
	class SpawnEffect {
	public:
		SpawnTime appear;
		SpawnTime vanish;
		bool operator==(const SpawnEffect&) const = default;
	};
	SpawnEffect spawn_;

	ChartParseCommon::OpenRolls openRolls_; // 始まって、まだ終わっていない連打

	// 分岐の始まりの状態 (最初の #N()・#E()・#M() の所)。どの段も、ここから読む (TmgChartParser::EnterBranch)
	class BranchBase {
	public:
		TMGNoteData note;      // 雛形 (旧 TMGMemData)
		PendingEvents pending; // その雛形に付ける分
		bool barlineOff = false;
		GradationState gradation;
		FormulaScope::GradationLists gradations; // #VARIABLE(Write, v, a~b) の値の並び
		SpawnEffect spawn;
		int firstNote = 0;     // 最初の段の、最初の音符
	};
	BranchBase branchBase_;
};

// .tmg 譜面の 1 コースを ChartData::TMGNoteDatas に変換する (旧 ChartLoadProcess の TMG 部分)
//
// TjaChartParser と同じく、ChartInfoReader が求めたコースの範囲 ("#START()" ～ "#END()") だけを読む。
// #INCLUDE は、その行に来たときに取り込むファイルを読む (ChartSource は Includes::Defer で読んでおく)。
// 読んでいる場所は「ファイルと行」の並び (frames_。取り込みの入れ子の分だけ積む) で持ち、
// 選ばれなかった #IF の枝の中・0 回の #LOOP の中の #INCLUDE は読まない。#LOOP の中では回ごとに読む。
// 書き方の誤りは例外ではなく ChartResult (ファイル・行・文字位置つき) で返す。
class TmgChartParser : private TmgChartFlow {
public:
	// seed: ドンカッ入れ替え (RandomRate) などの乱数の種。解析は読み込み用のスレッドで行うので、DxLib の GetRand は使わない
	// lang: 数式のエラー・知らせの文の訳 (読むだけ。ワーカースレッドから使う)
	// options: 読み方 (パーサーより長く持っておく)
	TmgChartParser(const ChartReadOptions& options, ChartData& chart, unsigned int seed, const Localization& lang);

	// (source は、取り込むファイルをその行に来たときに読むので、書き換える。
	//  chart は、読む前の (音符などの無い) もの。BPM が少しずつ変わる区間のある譜面は、区間の長さを測ってから読み直すので、2 回読む)
	ChartResult<void> Parse(ChartSource& source, const ChartInfo& info, const CourseInfo& course);
	// 進み具合を書く先 (読み込み画面の表示用。なくてよい)
	void SetProgress(LoadProgress* progress) { progress_ = progress; }
	// 知らない命令を知らせる先 (譜面エディターの書き方の確かめ用。なくてよい。演奏では黙って読み飛ばす)
	void SetNotices(ChartNotices* notices) { notices_ = notices; }

	// スキン既定値 (小節線サイズ) を入れた新しいノーツ
	TMGNoteData NewNote() const;

	// 行の中で数に置き換える名前 ("Math.pi"・"NowValue.Scroll" など。譜面エディターの入力の候補)
	static std::vector<std::string_view> SubstitutedNames();
	// 曲線 (#CURVE) の名前に使えるか (使えなければ FormulaError)
	static void CheckCurveName(const std::string& name, const Localization& lang);

private:
	// コースの範囲を 1 回読む (Parse が、新しいパーサーで呼ぶ)
	ChartResult<void> ReadCourse(ChartSource& source, const ChartInfo& info, const CourseInfo& course);

	// "Math.pi" などの定数を数値に置き換える
	void SubstituteConstants(std::string& line) const;

	// 数式を読む (Formula)。TMG ver0.6.6α の読み方 (LegacyFormula) とも比べて、
	//   今の読み方で読めて 0.6.6α と値が違う → 今の値を使い、知らせを残す
	//   今の読み方では読めず 0.6.6α では読める → 0.6.6α の値を使い、知らせを残す (0.6.6α で動いていた譜面を読めるように)
	//   どちらでも読めない → FormulaError (今までどおり読み込みのエラー)
	// 値が文だけで決まる式は、前に計算した値を使う (#INCLUDE・#LOOP でくり返す命令は、同じ式が何十万回も出てくる)
	double Evaluate(const std::string& expression);
	double Compute(const std::string& expression);
	std::unordered_map<std::string, double> values_; // 計算した式 (定数を置き換えた後の文) の値

	// ---- 読んでいる場所 ----
	// ファイル (ChartSource::FilePath の番号。0 は譜面のファイル) と行 (0 から)
	class Position {
	public:
		int file = 0;
		int line = 0;
		int include = 0; // 取り込んだ所 (ChartContent::Includes の番号)
	};
	// 読んでいるファイル 1 つ: 次に読む行と、読み終わりの行 (その手前まで)
	class Frame {
	public:
		int file = 0;
		int line = 0;
		int end = 0;
		int include = 0;
	};
	std::map<IncludeSite, int> includeSites_; // 取り込んだ所の番号 (同じ行から同じファイルを何回取り込んでも、同じ番号)
	std::vector<Frame> frames_;   // [0] が譜面のファイル (コースの範囲)。#INCLUDE で取り込むファイルを積む
	// 譜面の 1 行 (字下げを除き、括弧の中で改行した命令は続きの行をつなげたもの)
	class Line {
	public:
		Position at;                         // (つなげたものは、始めの行)
		std::string text;
		std::optional<ChartDiagnosis> error; // この行の #INCLUDE を取り込めなかった (この行の番になったら知らせる)
	};
	// 読む場所の行を読んで、次へ進む (取り込むファイルを読み終えたら、取り込んだ所へ戻る)。譜面の終わりなら false
	bool ReadLine(Line& line);
	// 次に処理する行を line_ に入れる (小節の頭でためた行があれば、それを先に)。譜面の終わりなら false
	bool NextLine();
	Line line_;                       // 処理している行 (命令なら、定数を数に置き換えていく)
	std::vector<Line> measureLines_;  // 小節の頭で、小節の終わりの ',' までまとめて読んだ行 (ReadMeasure。小節の始めの行は除く)
	size_t measureNext_ = 0;          // (次に処理するもの)
	Position position_;           // 今処理している行 (知らせ・エラーの場所)
	long long includeCount_ = 0;  // #INCLUDE で取り込んだ回数 (多すぎれば止める)
	std::vector<bool> includeChecked_; // 取り込むファイルとして確かめたファイル (CheckIncluded。ファイルの番号ごと)
	// #INCLUDE の行: ファイル名 ({式} を計算したもの) のファイルを開いて、読む場所に積む。読めなければエラー
	std::optional<ChartDiagnosis> Include(const std::string& line);
	// 取り込むファイルに書けないもの (#START()・#END()・ヘッダー) が無いか。あればエラー
	std::optional<ChartDiagnosis> CheckIncluded(int file);
	// #INCLUDE の引数 (ファイル名) の {式} を計算して、ファイル名にする。式が読めなければ FormulaError
	std::string IncludeName(const std::string& text);
	// ファイル file の [from, to) 行の #INCLUDE で取り込むファイルの中の、ノーツを置く数の目安 (配列を先に確保するため。ReserveNoteCapacity)。
	// ファイル名に {式} の無いものを、#IF・#LOOP を見ずにたどる (開けないものは数えない)。ファイルごとの目安は includeEstimates_ に覚える
	ChartParseCommon::NoteEstimate IncludedEstimate(int file, int from, int to, size_t depth);
	std::vector<std::optional<ChartParseCommon::NoteEstimate>> includeEstimates_;

	// ---- #IF・#ELSEIF・#ELSE・#IFEND・#LOOP・#LOOPEND (読み込みのときに決める) ----
	class Control {
	public:
		enum class Kind { If, Loop };
		Kind kind = Kind::If;
		Position open;             // #IF・#LOOP の行 (閉じていないときの知らせ)
		std::vector<Frame> resume; // #LOOP: その次の行から読み直すときの、読む場所 (取り込むファイルの境目をまたいでもよい)
		long long mark = 0;        // #LOOP: 前にくり返したときの、読んだ行の数 (readLines_)
		bool parentActive = true;  // 外側が読む区間か
		bool active = true;        // 今の区間を読むか (#IF: 今の枝が選ばれた。#LOOP: 1 回以上くり返す)
		bool taken = false;        // #IF: どれかの枝をもう選んだ
		long long count = 0;       // #LOOP: くり返す回数
		long long counter = 0;     //   今が何回目か (0 から)
		std::string name;          //   数える定数の名前 (無ければ空)
	};
	std::vector<Control> control_;
	long long loopLines_ = 0;      // #LOOP でくり返して読んだ行の数 (多すぎれば止める)
	// 今の行を読むか (どの #IF・#LOOP の中でも、読む区間か)
	bool ControlActive() const {
		return control_.empty() || (control_.back().parentActive && control_.back().active);
	}
	long long readLines_ = 0;      // 読んだ行の数 (#LOOP でくり返した分も)
	// line が #IF などの命令なら処理して true (#LOOPEND でくり返すときは、読む場所を #LOOP の次の行へ戻す)。書き方が違えば FormulaError
	bool HandleControl(const std::string& line);
	// 条件の式 (== != < <= > >= && || ! と括弧。両辺は数式。0 でなければ真)
	bool Condition(std::string_view text);
	// "1~2~3" を Evaluate で読む (ChartSyntax::GradationValues と同じ区切り方)
	std::vector<double> GradationValues(const std::string& text);
	// キーの時刻・区間ごとの動き方を決めたとき、値の並びの数が合っているか (合わなければ FormulaError)。command: エラーの文に出す命令
	void CheckKeyCount(const KeyMotion& motion, size_t count, std::string_view command = kGradationSet) const;
	// 進み方・曲線・キーの時刻の書き方 (#GRADATION(Set, …)・#TEMPOSTART・#JPOSSTART で同じ)。
	// 進み方・曲線は 1 つか、区間ごとの並び (In~Out~In)。times: 値 (キー) の時刻 (書いていなければ nullptr)。
	// #GRADATION だけは、並びでない知らない名前を、今までどおり始めのもの (In・Linear) にして知らせる。ほかはエラー
	KeyMotion ReadKeyMotion(std::string_view command, const std::string& modes, const std::string& curves, const std::string* times);
	static inline constexpr std::string_view kGradationSet = "#GRADATION(Set, …)";
	// 作ってある曲線 (#CURVE。無ければ nullptr)
	std::shared_ptr<const BezierCurve> FindCurve(std::string_view name) const;
	// GRADATION の param の値の並びを text から読む (scale 倍)。#VARIABLE(Write, v, a~b) の v を使った式なら、式も付ける
	void SetGradationParam(GradationParamType param, const std::string& text, double scale = 1);
	void AddWarning(const std::string& text);

	// ---- 命令 (#XXX(...)) ----
	void Start();
	// 時間・スクロール
	void BmScroll(const std::string& line);
	void HbScroll(const std::string& line);
	void Scroll(const std::string& line);
	void BpmChange(const std::string& line);
	// 変数・関数 (#VARIABLE(Define|Write|Undef, …)・#FUNCTION(Define|Undef, …))。読み込みのときに計算する
	void Variable(const std::string& line);
	void Function(const std::string& line);
	void Measure(const std::string& line);
	void Delay(const std::string& line);
	void HiSpeed(const std::string& line);
	// 変化の曲線を作る (#CURVE(Define|Undef, 名前, …))
	void Curve(const std::string& line);
	// BPM が少しずつ変わる区間 (#TEMPOSTART(進み方, 曲線, BPM の並び[, キーの時刻])・#TEMPOEND())
	void TempoStart(const std::string& line);
	void TempoEnd(const std::string& line);
	// 譜面分岐
	void Section(const std::string& line);
	void LevelHold(const std::string& line);
	void BranchStart(const std::string& line);
	void BranchNormal(const std::string& line);
	void BranchExpert(const std::string& line);
	void BranchMaster(const std::string& line);
	void BranchEnd(const std::string& line);
	void EnterBranch(BranchType branch);
	void LeaveBranch();
	void ForgetLaneEffects();
	// 見た目・判定位置などの演出
	void BarlineOff(const std::string& line);
	void BarlineOn(const std::string& line);
	void GogoStart(const std::string& line);
	void GogoEnd(const std::string& line);
	void Sudden(const std::string& line);
	void JposScroll(const std::string& line);
	// 判定枠の動く区間 (#JPOSSTART(進み方, 曲線, x の並び[, y の並び[, キーの時刻]])・#JPOSEND())
	void JposStart(const std::string& line);
	void JposEnd(const std::string& line);
	void Lyric(const std::string& line);
	void DummyStart(const std::string& line);
	void DummyEnd(const std::string& line);
	void JudgeDelay(const std::string& line);
	void NoteSpawn(const std::string& line);
	void Angle(const std::string& line);
	void Size(const std::string& line);
	void Color(const std::string& line);
	void Alpha(const std::string& line);
	void BarlineSize(const std::string& line);
	void ResetCommand(const std::string& line);
	void Gradation(const std::string& line);
	// 重ねる (#LAYERSTART(そろえる側)・#LAYERAND()・#LAYEREND())
	void LayerStart(const std::string& line);
	void LayerAnd(const std::string& line);
	void LayerEnd(const std::string& line);
	// 効果音の音量 (#CHANGESEVOL(百分率))・演奏を終える (#FORCEEND())。演奏中に、その時刻を過ぎたときに効く (PlayingScene)
	void ChangeSeVolume(const std::string& line);
	void ForceEnd(const std::string& line);

	// #GRADATION Set 中なら Param に、そうでなければ値そのものに入れる (#SCROLL 以外の単純なパラメータ用)
	void SetOrGradate(GradationParamType param, const std::string& text, double scale = 1);

	// ---- ノーツ行 ----
	// 今の行 (position_) の音符を読む
	void ReadNoteLine(std::string_view line);
	// 小節の頭の行 first から、小節の終わりの ',' までの行を読んでためる (取り込むファイルの中も)。音符の数 (barlinenote_) を数える
	void ReadMeasure(std::string_view first);
	void CommitNote(char type, bool emptyBar);
	// current_ と pending_ の命令から、音符を 1 つ置く
	void PlaceNote();
	// 時刻を進めずに、空白の音符 (長さ 0。type は '0' か、連打の終わりの '8') を 1 つ置く。次の音符を待っている命令は、これに付く
	void PlaceBlank(char type);
	// 次に置く音符に付ける命令 (ゴーゴー・歌詞・#NOTESPAWN など、1 回きりのもの) があるか・下ろす
	bool HasWaitingEvents() const;
	void ClearWaitingEvents();
	// 読み終わりの後始末 (判定枠の動きが重なっていれば、そのエラー)
	std::optional<ChartDiagnosis> Finish();
	void ApplyScrollSettings();

	// ---- 重ねる (#LAYERSTART〜#LAYEREND) ----
	// 小節が初めに書かれた範囲を「元の範囲」とし、ほかの範囲はその上に重ねるだけにする (後ろの譜面・BPM などは元の範囲から続く)。
	// どの範囲も #LAYERSTART の所の時刻と状態から読み、置いた音符はそのまま配列の後ろに並べる
	class SavedFlow {
	public:
		TmgChartFlow flow;
		FormulaScope::GradationLists gradations; // #VARIABLE(Write, v, a~b) の値の並び
	};
	SavedFlow SaveFlow() const { return SavedFlow{ *this, scope_.Gradations() }; }
	void RestoreFlow(const SavedFlow& saved);
	// 範囲 1 つが置いたもの (音符・小節線・分岐の番号。[first, end)) と、終わりの時刻
	class LayerRange {
	public:
		size_t firstNote = 0, endNote = 0;
		size_t firstBar = 0, endBar = 0;
		size_t firstBranch = 0, endBranch = 0;
		double endTime = 0;
	};
	class LayerGroup {
	public:
		Position open;                  // #LAYERSTART の行 (閉じていないときの知らせ)
		bool alignEnd = false;          // 終わりをそろえるか (false なら始まり)
		SavedFlow start;                // #LAYERSTART の所の状態
		std::vector<LayerRange> ranges; // 書かれた順
		int base = -1;                  // 元の範囲 (ranges の番号)
		bool baseMeasured = false;      // 元の範囲に小節があるか (無ければ、小節のある範囲が出てきたときに替わる)
		SavedFlow end;                  // 元の範囲の終わりの状態
	};
	std::vector<LayerGroup> layers_;    // (入れ子の分だけ積む)
	bool layered_ = false;              // #LAYERSTART を 1 度でも読んだか
	int overlayCount_ = 0;              // 重ねた範囲の数 (TMGNoteData・BarlineData の Layer の番号)
	void BeginLayerRange();
	void EndLayerRange();
	// 範囲 range に置いたものを「重ねたもの」にし、時刻を shift 秒ずらす
	void OverlayRange(const LayerRange& range, double shift);
	// 命令の前に、次の音符を待っている命令を、空白の音符に付けて置いておく
	void PlaceWaitingEvents();
	// 流れの頭に空白の音符を置き、配列の上で前にある流れの #GRADATION・#NOTESPAWN を止めて、この流れのものを続ける
	void PlaceFlowHead();
	// 配列の上で前にある流れの #GRADATION・#NOTESPAWN が、今の流れのものと違うか (同じなら、流れの頭を置かなくても続く)
	bool FlowHeadNeeded() const {
		return (gradation_.active ? openGradation_ != gradation_.latest : openGradation_ >= 0) || !(spawn_ == placedSpawn_);
	}
	// 小節の途中でないか・#LAYERSTART の中か・分岐が範囲の境目をまたいでいないか確かめる (違えば PlacementError)
	void CheckBetweenMeasures() const;
	void CheckInLayer() const;
	void CheckBranchLayer() const;
	// 今の GRADATION を写して、変わり始める時刻を変えずに、次に置く音符から続けるもの
	GradationData ContinuedGradation() const;

	// 配列でいちばん後ろの #GRADATION が Start なら、その音符 (End か、まだ無ければ -1)・配列の後ろで効いている #NOTESPAWN。
	// (どちらも、配列の並びで次の命令まで効くので、流れが変わるときに、今の流れのものと違えば置き直す)
	int openGradation_ = -1;
	SpawnEffect placedSpawn_;
	int lastSpawnNote_ = -1; // 配列でいちばん後ろの #NOTESPAWN の音符
	// 重ねている間に置いた、前の音符から続く #GRADATION・#NOTESPAWN。範囲ごと時刻をずらすときに、続きの元 (origin) が
	// 範囲の外なら、効き始める時刻が変わらないように、秒数の方を直す
	class ContinuedEvent {
	public:
		enum class Kind { Gradation, NoteSpawn };
		Kind kind = Kind::Gradation;
		size_t index = 0;  // NoteSpawn: ChartData::NoteSpawns の番号 (Gradation は、音符が指すもの)
		int note = 0;      // 付いている音符
		int origin = 0;    // 元の命令の付いた音符
	};
	std::vector<ContinuedEvent> continued_;

	// 置いた #GRADATION の一覧に、同じ内容のものは 1 つだけ入れる (#LOOP などで、同じ命令が何十万回も効く譜面がある)
	class GradationPool {
	public:
		explicit GradationPool(std::vector<GradationData>& all) : all_(all) {}
		// gradation と同じ内容のものの番号 (all の添字。無ければ足す)
		int Put(GradationData gradation);

	private:
		static size_t HashOf(const GradationData& gradation);
		std::vector<GradationData>& all_;
		std::unordered_map<size_t, int> latest_; // 内容のハッシュ → 最後に足した番号
	};

	// ---- BPM が少しずつ変わる区間 (#TEMPOSTART〜#TEMPOEND) ----
	// 区間の中の音符の BPM と時刻は、区間の始めからの位置と、区間の長さで決まる。長さは #TEMPOEND まで読まないと分からないので、
	// Parse が、まず長さを測り (その間は、始めの BPM のまま)、測った長さ (tempoLengths_) で読み直す。
	// (重ねる範囲・分岐の段の境目はまたげないので、TmgChartFlow には置かない)
	class OpenTempo {
	public:
		int region = 0;      // ChartData::TempoRegions の番号
		double position = 0; // 区間の始めからの位置 (TempoCurve)
		double paused = 0;   // 止まっている間 (#DELAY) の道のり (TempoRegion)
		std::vector<double> values; // BPM の並び
		std::shared_ptr<const TempoCurve> curve; // (長さを測っている間は nullptr)
		Position start;      // #TEMPOSTART の行
		double Bpm() const { return curve ? curve->BpmAt(position) : values.front(); }
		// 位置を length だけ進めるのに掛かる秒数
		double Seconds(double length) const { return curve ? curve->SecondsTo(position + length) - curve->SecondsTo(position) : 240 / values.front() * length; }
	};
	std::optional<OpenTempo> tempo_;       // 今読んでいる区間
	std::optional<OpenTempo> tempoEnding_; // #TEMPOEND を読んで、その後の音符 (区間の終わり) をまだ置いていない区間
	class TempoLength {
	public:
		Position start;
		double length = 0;
	};
	std::vector<TempoLength> tempoMeasured_; // 読んだ区間の長さ (#TEMPOEND の順)
	std::vector<double> tempoLengths_;       // 前に読んだときの長さ
	// 測った長さが、前に読んだときと同じか (違えば、もう一度読む)
	bool TempoSettled() const { return std::ranges::equal(tempoMeasured_, tempoLengths_, {}, &TempoLength::length); }
	void CheckOutsideTempo() const; // 区間の中なら PlacementError
	void CheckTempoBeat() const;    // 今の拍子が負なら PlacementError

	// ---- 判定枠の動く区間 (#JPOSSTART〜#JPOSEND) ----
	class OpenJpos {
	public:
		int region = 0;       // ChartData::JposRegions の番号
		int branchBlock = -1; // #JPOSSTART を書いた段・重ねる範囲 (#JPOSEND も同じ所に書く)
		std::pair<size_t, size_t> layerRange;
		Position start;
	};
	std::optional<OpenJpos> jpos_;
	std::vector<Position> jposStartLines_;                  // 区間ごとの #JPOSSTART の行
	std::pair<size_t, size_t> LayerRangeNow() const { return { layers_.size(), layers_.empty() ? 0 : layers_.back().ranges.size() }; }
	std::vector<JposRegion::Key> JposKeys(const std::string& text);
	// 判定枠の動きが、同時に 2 つ以上働くところがあれば、そのエラー (#JPOSSCROLL どうしなら、知らせだけ)
	std::optional<ChartDiagnosis> CheckJposOverlap();
	// 区間の始め・終わりで、次の音符を待っているものがあるか・それを、置いた音符 note に付ける
	bool RegionsWaiting() const;
	void AttachRegions(int note);

	TMGNoteData& LastNote() { return chart_.TMGNoteDatas.back(); }
	ChartSource* source_ = nullptr;       // 読んでいる譜面 (Parse の間だけ)
	const Localization& lang_;
	FormulaScope scope_{ lang_ };         // #VARIABLE・#FUNCTION で定義した名前
	std::set<std::string> warned_;        // 知らせた内容 (同じ式は最初の 1 か所だけ知らせる)
	bool IsGradationSet() const { return pending_.gradation.Flag == GradationType::Set; }
	// 値を書く命令 (GRADATION の Set の外): 普通は式の値を書く。#GRADATION(Start)〜(End) の間で、GRADATION で動く変数を使った式なら、
	// そこから後ろの音符もその変数と同じ時刻で動かす (GradateInSection)
	void Assign(GradationParamType param, const std::string& text, double scale = 1);
	bool GradateInSection(GradationParamType param, const std::string& text, double scale);
	// TMGVERSION:1 以上: NowValue.… を式の中で読む (読む前に、今の値を入れる)
	bool liveNowValues_ = false;
	void UpdateLiveValues();

	const ChartReadOptions& options_;
	ChartData& chart_;
	GradationPool gradationPool_{ chart_.Gradations }; // (chart_ を使うので、chart_ より後ろに書く)
	CommandTable<TmgChartParser> commands_;

	// ---- 解析中の状態 (範囲ごとに分かれるものは TmgChartFlow) ----
	// pending_ の #CHANGESEVOL・#FORCEEND を、置いた音符 (TMGNoteDatas の添字) に付けて、pending_ から下ろす
	void AttachSoundEvents(int note);
	std::vector<int> balloon_;

	int barlinecount_[2]{ 0,0 };
	int barlinenote_ = 0;
	Position noteSource_;        // 今読んでいる音符の行 (小節線の Include・SourceLine にする)
	ChartParseCommon::SlotSpanRecorder slotSpans_; // (譜面エディター用: 小節の中の文字ごとの時刻)
	double offset_ = 0;
	double headerBpm_ = 0;     // ヘッダの BPM: (#RESETCOMMAND で戻す値)
	bool readbarflag_ = false;
	bool barClosed_ = false; // 今の小節の ',' を読んだ (後に続くのは、',' の無い、コースの最後の小節の文字)
	bool branchstartfindflag_ = false;
	int noteCount_ = 0;

	unsigned int seed_ = 0;
	mutable std::mt19937 random_; // (定数の置き換え Math.random は const 関数から使う)
	// 0..max の整数 (sys::Random(max)・DxLib の GetRand(max) と同じ範囲)
	int Random(int max) const { return std::uniform_int_distribution<int>(0, max)(random_); }
	LoadProgress* progress_ = nullptr;
	ChartNotices* notices_ = nullptr;
};

} // namespace tmg
