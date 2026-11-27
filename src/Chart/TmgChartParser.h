#pragma once
#include "Platform.h"
#include "Chart/LoadProgress.h"
#include "Chart/ChartData.h"
#include "Chart/ChartInfo.h"
#include "Chart/ChartSyntax.h"
#include "Chart/ChartParseCommon.h"
#include "Util/Formula.h"

namespace tmg {

class GameConfig;
class Skin;

// .tmg 譜面の 1 コースを ChartData::TMGNoteDatas に変換する (旧 ChartLoadProcess の TMG 部分)
//
// TjaChartParser と同じく、ChartInfoReader が求めたコースの範囲 ("#START()" ～ "#END()") だけを読む。
// #INCLUDE は ChartSource が読み込み時に展開済み。
// 書き方の誤りは例外ではなく ChartResult (行・文字位置つき) で返す。
class TmgChartParser {
public:
	// seed: ドンカッ入れ替え (RandomRate) などの乱数の種。解析は読み込み用のスレッドで行うので、DxLib の GetRand は使わない
	// lang: 数式のエラー・知らせの文の訳 (読むだけ。ワーカースレッドから使う)
	TmgChartParser(GameConfig& config, const Skin& skin, ChartData& chart, unsigned int seed, const Localization& lang);

	ChartResult<void> Parse(const ChartSource& source, const ChartInfo& info, const CourseInfo& course);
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

	// ---- #IF・#ELSEIF・#ELSE・#IFEND・#LOOP・#LOOPEND (読み込みのときに決める) ----
	class Control {
	public:
		enum class Kind { If, Loop };
		Kind kind = Kind::If;
		int openLine = 0;          // #IF・#LOOP の行 (閉じていないときの知らせ)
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
	// line が #IF などの命令なら処理して true (#LOOPEND でくり返すときは、i を #LOOP の行へ戻す)。書き方が違えば FormulaError
	bool HandleControl(const std::string& line, int& i);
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

	// #GRADATION Set 中なら Param に、そうでなければ値そのものに入れる (#SCROLL 以外の単純なパラメータ用)
	void SetOrGradate(GradationParamType param, const std::string& text, double scale = 1);

	// ---- ノーツ行 ----
	void ReadNoteLine(const ChartSource& source, const std::string& line, int lineIndex, int endLine);
	void CommitNote(char type, bool emptyBar);
	void Finish();

	TMGNoteData& LastNote() { return chart_.TMGNoteDatas.back(); }
	std::string line_; // 読んでいる行 (定数を置き換えた後)
	const ChartSource* source_ = nullptr; // 読んでいる譜面 (知らせの場所を出すため。Parse の間だけ)
	int lineIndex_ = 0;                   // 読んでいる行 (0 から)
	const Localization& lang_;
	FormulaScope scope_{ lang_ };         // #VARIABLE・#FUNCTION で定義した名前
	std::set<std::string> warned_;        // 知らせた内容 (同じ式は最初の 1 か所だけ知らせる)
	bool IsGradationSet() const { return current_.Gradation.Flag == GradationType::Set; }
	// 値を書く命令 (GRADATION の Set の外): 普通は式の値を書く。#GRADATION(Start)〜(End) の間で、GRADATION で動く変数を使った式なら、
	// そこから後ろの音符もその変数と同じ時刻で動かす (GradateInSection)
	void Assign(GradationParamType param, const std::string& text, double scale = 1);
	bool GradateInSection(GradationParamType param, const std::string& text, double scale);
	// TMGVERSION:1 以上: NowValue.… を式の中で読む (読む前に、今の値を入れる)
	bool liveNowValues_ = false;
	void UpdateLiveValues();

	GameConfig& config_;
	const Skin& skin_;
	ChartData& chart_;
	CommandTable<TmgChartParser> commands_;

	// ---- 解析中の状態 ----
	TMGNoteData current_;     // 次に置くノーツの雛形 (旧 TMGMainData)
	TMGNoteData branchBase_;  // 分岐開始時点の雛形 (旧 TMGMemData)
	std::vector<int> balloon_;

	int barlinecount_[2]{ 0,0 };
	int barlinenote_ = 0;
	int noteSourceLine_ = -1;    // 今読んでいる音符の行 (展開後の行。小節線の SourceLine にする)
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
