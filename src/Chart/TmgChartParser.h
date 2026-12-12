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

// .tmg 譜面の 1 コースを ChartData::TMGNoteDatas に変換する (旧 ChartLoadProcess の TMG 部分)
//
// TjaChartParser と同じく、ChartInfoReader が求めたコースの範囲 ("#START()" ～ "#END()") だけを読む。
// #INCLUDE は、その行に来たときに取り込むファイルを読む (ChartSource は Includes::Defer で読んでおく)。
// 読んでいる場所は「ファイルと行」の並び (frames_。取り込みの入れ子の分だけ積む) で持ち、
// 選ばれなかった #IF の枝の中・0 回の #LOOP の中の #INCLUDE は読まない。#LOOP の中では回ごとに読む。
// 書き方の誤りは例外ではなく ChartResult (ファイル・行・文字位置つき) で返す。
class TmgChartParser {
public:
	// seed: ドンカッ入れ替え (RandomRate) などの乱数の種。解析は読み込み用のスレッドで行うので、DxLib の GetRand は使わない
	// lang: 数式のエラー・知らせの文の訳 (読むだけ。ワーカースレッドから使う)
	// options: 読み方 (パーサーより長く持っておく)
	TmgChartParser(const ChartReadOptions& options, ChartData& chart, unsigned int seed, const Localization& lang);

	// (source は、取り込むファイルをその行に来たときに読むので、書き換える)
	ChartResult<void> Parse(ChartSource& source, const ChartInfo& info, const CourseInfo& course);
	// 進み具合を書く先 (読み込み画面の表示用。なくてよい)
	void SetProgress(LoadProgress* progress) { progress_ = progress; }

	// スキン既定値 (小節線サイズ) を入れた新しいノーツ
	TMGNoteData NewNote() const;

	// 行の中で数に置き換える名前 ("Math.pi"・"NowValue.Scroll" など。譜面エディターの入力の候補)
	static std::vector<std::string_view> SubstitutedNames();

private:
	// "Math.pi" などの定数を数値に置き換える
	void SubstituteConstants(std::string& line) const;

	// 数式を読む (Formula)。TMG ver0.6.6α の読み方 (LegacyFormula) とも比べて、
	//   今の読み方で読めて 0.6.6α と値が違う → 今の値を使い、知らせを残す
	//   今の読み方では読めず 0.6.6α では読める → 0.6.6α の値を使い、知らせを残す (0.6.6α で動いていた譜面を読めるように)
	//   どちらでも読めない → FormulaError (今までどおり読み込みのエラー)
	double Evaluate(const std::string& expression);

	// ---- 読んでいる場所 ----
	// ファイル (ChartSource::FilePath の番号。0 は譜面のファイル) と行 (0 から)
	class Position {
	public:
		int file = 0;
		int line = 0;
	};
	// 読んでいるファイル 1 つ: 次に読む行と、読み終わりの行 (その手前まで)
	class Frame {
	public:
		int file = 0;
		int line = 0;
		int end = 0;
	};
	std::vector<Frame> frames_;   // [0] が譜面のファイル (コースの範囲)。#INCLUDE で取り込むファイルを積む
	std::vector<Frame> ahead_;    // 小節の先読みに使う、読む場所の写し (ReadNoteLine。器を使い回す)
	Position position_;           // 今読んでいる行 (知らせ・エラーの場所)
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
	// #GRADATION(Set, …) でキーの時刻を決めたとき、値の並びの数が合っているか (合わなければ FormulaError)
	void CheckKeyCount(const GradationData& gradation, size_t count) const;
	// #GRADATION(Set, …) の進み方・曲線 (names の名前か番号): 1 つか、区間ごとの並び (In~Out~In)
	std::vector<int> EaseList(std::span<const char* const> names, const std::string& text) const;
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
	// 譜面分岐
	void Section(const std::string& line);
	void LevelHold(const std::string& line);
	void BranchStart(const std::string& line);
	void BranchNormal(const std::string& line);
	void BranchExpert(const std::string& line);
	void BranchMaster(const std::string& line);
	void BranchEnd(const std::string& line);
	void EnterBranch(BranchType branch);
	// 見た目・判定位置などの演出
	void BarlineOff(const std::string& line);
	void BarlineOn(const std::string& line);
	void GogoStart(const std::string& line);
	void GogoEnd(const std::string& line);
	void Sudden(const std::string& line);
	void JposScroll(const std::string& line);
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
	// 効果音の音量 (#CHANGESEVOL(百分率))・演奏を終える (#FORCEEND())。演奏中に、その時刻を過ぎたときに効く (PlayingScene)
	void ChangeSeVolume(const std::string& line);
	void ForceEnd(const std::string& line);

	// #GRADATION Set 中なら Param に、そうでなければ値そのものに入れる (#SCROLL 以外の単純なパラメータ用)
	void SetOrGradate(GradationParamType param, const std::string& text, double scale = 1);

	// ---- ノーツ行 ----
	// 今の行 (position_) の音符を読む。小節の頭なら、小節の終わりの ',' まで先読みする (取り込むファイルの中も)
	void ReadNoteLine(const std::string& line);
	void CommitNote(char type, bool emptyBar);
	void Finish();

	TMGNoteData& LastNote() { return chart_.TMGNoteDatas.back(); }
	std::string line_; // 読んでいる行 (定数を置き換えた後)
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
	CommandTable<TmgChartParser> commands_;

	// ---- 解析中の状態 ----
	TMGNoteData current_;     // 次に置くノーツの雛形 (旧 TMGMainData)
	TMGNoteData branchBase_;  // 分岐開始時点の雛形 (旧 TMGMemData)
	// 次に置くノーツに付ける #GRADATION・#NOTESPAWN・#CHANGESEVOL・#FORCEEND (ノーツの外に置くもの。
	// 置くときに ChartData::Gradations・NoteSpawns・SeVolumeChanges・ForceEndNotes へ移す。CommitNote)
	class PendingEvents {
	public:
		GradationData gradation;
		std::vector<NoteSpawnData> spawns;
		std::optional<double> seVolume;
		bool forceEnd = false;
	};
	// pending_ の #CHANGESEVOL・#FORCEEND を、置いた音符 (TMGNoteDatas の添字) に付けて、pending_ から下ろす
	void AttachSoundEvents(int note);
	PendingEvents pending_;            // current_ に付ける分
	PendingEvents branchBasePending_;  // branchBase_ に付ける分
	std::vector<int> balloon_;

	int barlinecount_[2]{ 0,0 };
	int barlinenote_ = 0;
	Position noteSource_;        // 今読んでいる音符の行 (小節線の SourceFile・SourceLine にする)
	ChartParseCommon::SlotSpanRecorder slotSpans_; // (譜面エディター用: 小節の中の文字ごとの時刻)
	int branchcount_ = 0;
	int gradationstartindex_ = 0;
	int gradationlatestindex_ = -1; // #GRADATION(Start)〜(End) の間: 一番新しい GRADATION (Start か、その続き) を持つ音符 (無ければ -1)
	bool gradationActive_ = false;  // #GRADATION(Start)〜(End) の間
	double offset_ = 0;
	double headerBpm_ = 0;     // ヘッダの BPM: (#RESETCOMMAND で戻す値)
	double branchaddtime_ = 0;
	bool readbarflag_ = false;
	bool nowbarlineoffflag_ = false;
	bool nowbranchstartflag_ = false;
	bool branchstartfindflag_ = false;
	int noteCount_ = 0;
	int rollStartIndex_ = 0;
	bool rollStartFlag_ = false;

	mutable std::mt19937 random_; // (定数の置き換え Math.random は const 関数から使う)
	// 0..max の整数 (sys::Random(max)・DxLib の GetRand(max) と同じ範囲)
	int Random(int max) const { return std::uniform_int_distribution<int>(0, max)(random_); }
	LoadProgress* progress_ = nullptr;
};

} // namespace tmg
