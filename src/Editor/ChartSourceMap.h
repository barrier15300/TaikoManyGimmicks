#pragma once
#include "Platform.h"
#include "Chart/ChartTypes.h"
#include "Editor/ChartLines.h"

namespace tmg {

class ChartContent;

// 譜面エディター: 譜面の文 (ファイルの行) と、読み込んだ譜面 (ChartData) の小節・時刻の対応
//
// 譜面を読むとき、小節線 (BarlineData) にその小節の 1 文字目の行 (SourceLine) を覚えておく (Chart/TjaChartParser・TmgChartParser)。
// ここでは、読み込んだときのファイルの中身 (行) を見て、各小節の文字 (音符の数字) の数と ',' の行を数え、
// 小節の中の音符の時刻は、読み込んだときの文字ごとの時刻 (小節の途中で #BPMCHANGE・#DELAY などがある小節。BarlineData::SlotSpans) か、
// その小節の頭と終わりの間を文字の数で等分して求める。
// 文が読み込んだときから変わっていたら (未保存の変更・外での書き換え)、行がずれるので使わない (呼ぶ側が確かめる)。
// #INCLUDE 先の行と、旧形式の .tja を .tmg に直して読んだ譜面の行は対応しない (その小節は使わない)。
// 時刻は譜面の時刻 (AbsTime)。分岐 (#N・#E・#M) の中の小節は、その分岐の印を持つ
class ChartSourceMap {
public:
	class Measure {
	public:
		int barline = 0;        // cd.BarlineDatas の番号 (= 小節の番号。/barlinecount と同じ)
		int firstLine = 0;      // 1 文字目 (音符の数字か ',') の行 (読み込みは 1 行の最初の ',' までしか読まないので、1 行に小節は 1 つ。#LOOP の中の小節は、回るたびに同じ行)
		int endLine = 0;        // ',' のある行 (無ければ最後の音符の行)
		int slots = 0;          // 音符の数字の数 (0 なら空の小節 ",")
		double start = 0;       // 頭の時刻 (譜面の時刻)
		double end = 0;         // 終わりの時刻 (頭 + 小節の長さ。負の拍子の小節は頭より前。長さが分からなければ次の小節の頭か、前の小節と同じ長さ)
		double beat = 1;        // 拍子 (#MEASURE の値。4/4 なら 1)
		// 時刻の範囲 [Low, High) (負の拍子の小節は、終わりから頭まで)
		double Low() const { return start < end ? start : end; }
		double High() const { return start < end ? end : start; }
		BranchType branch = BranchType::Null; // #N・#E・#M の中なら、その分岐
		int layer = 0;          // 流れの番号 (0 なら元の流れ、1 からは #LAYERSTART で重ねた範囲ごと。BarlineData::Layer)
		// 文字ごとの時刻 (頭, 終わり)。等分にならない小節だけ (文字の数 slots と同じ数。そうでなければ空)
		std::vector<std::pair<double, double>> spans;
		// 小節の中の位置 fraction (0〜1。文字の並びの上の割合。マス目なら 位置 / マス目の数) の時刻
		double TimeAt(double fraction) const;
		// 時刻 chartTime にいちばん近い、小節の中の位置 (0〜1。TimeAt の逆。#DELAY の飛びの中なら、近い方の端)
		double FractionAt(double chartTime) const;
	};
	// 小節の中の音符の文字 1 つの位置
	class Slot {
	public:
		int line = 0;
		size_t column = 0; // 行の中のバイトの位置
	};

	// 小節線 (読み込んだ譜面) と、読み込んだときの文 (#INCLUDE を展開した行の並び) から作る。
	void Build(const ChartContent& chart, const ChartLines& source);
	void Clear() { measures_.clear(); byLine_.clear(); layerLines_.clear(); blockLines_.clear(); }
	bool Valid() const { return !measures_.empty(); }
	const std::vector<Measure>& Measures() const { return measures_; }

	// line 行目の命令・音符が効く位置 (その行から後の最初の音符。重ねる範囲の終わりの命令なら、その範囲の終わり):
	// 小節の番号と時刻 (譜面の時刻)。分からなければ false
	bool PositionOfLine(const std::vector<std::string>& lines, int line, int& barline, double& time) const;
	// 文の位置 (line 行目の、バイトの位置 column) の音符の文字: 小節の番号と、その小節の何文字目か。
	// その位置より後ろで同じ行の最初の音符 (無ければ、その行の最後の音符)。音符の無い行なら、後ろの最初の音符。分からなければ false
	bool SlotAt(const std::vector<std::string>& lines, int line, size_t column, int& barline, int& slot) const;
	// 時刻 chartTime を含む小節 (分岐の外の小節か、分岐 branch の小節)。無ければ nullptr
	const Measure* MeasureAt(double chartTime, BranchType branch) const;
	// 小節線の番号 barline の小節 (無ければ nullptr)
	const Measure* MeasureOfBarline(int barline) const;
	// 演奏の順 (小節線の番号の順。#LOOP の中の小節は、回るたびに並ぶ) の小節 (分岐の外の小節と、分岐 branch の小節のうち、流れ layer のもの)
	std::vector<const Measure*> Sequence(BranchType branch, int layer = 0) const;

	// 重ねる範囲の境目の行 (#LAYERSTART・#LAYERAND・#LAYEREND)
	enum class LayerMark { None, Start, And, End };
	static LayerMark LayerMarkOf(std::string_view line);
	// line 行目より後ろで、end 行目より前の、最初の境目の行 (無ければ -1)
	int NextLayerLine(int line, int end) const;
	// line 行目が、重ねる範囲・#LOOP・#IF の中なら、それを閉じる行 (#LAYEREND・#LOOPEND・#IFEND。入れ子なら一番外側のもの。中でなければ line)
	int BlockEndLine(int line) const;

	// 行の音符の部分 (コメントの前まで。命令の行・音符の無い行なら空)
	static std::string_view NotePart(std::string_view line);
	// line 行目が、括弧の中で改行している .tmg の命令 ("#名前(…" で括弧が閉じていない) なら、その続きの最後の行 (そうでなければ line)。
	// 続きの行は命令の一部で、音符の行ではない (読み込みと同じ決まり。ChartSyntax::CommandEndLine)。
	// 小節の行を前から見ていくときに、命令の行でここまで飛ばす
	static int CommandEndLine(const std::vector<std::string>& lines, int line);
	// (行の並びを持たない所から: count は行の数、lineAt(i) は i 行目の文。返す文は、呼んだ後も残っているもの)
	static int CommandEndLine(int count, int line, const std::function<const std::string&(int)>& lineAt);
	// 小節 measure の音符の文字の位置 (前から順に。lines は Build と同じ文)
	static std::vector<Slot> SlotsOf(const std::vector<std::string>& lines, const Measure& measure);

private:
	std::vector<Measure> measures_; // 小節線の順
	std::vector<int> byLine_;       // measures_ の番号を firstLine の順に並べたもの
	std::vector<std::pair<int, LayerMark>> layerLines_; // 重ねる範囲の境目の行 (前から順に)
	std::vector<std::pair<int, bool>> blockLines_; // 重ねる範囲・#LOOP・#IF を始める行 (true) と閉じる行 (false) (前から順に)
};

} // namespace tmg
