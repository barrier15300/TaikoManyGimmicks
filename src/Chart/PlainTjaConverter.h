#pragma once
#include "Platform.h"
#include "Chart/ChartSyntax.h"

namespace tmg {

// 今の .tja (昔の TMG の命令の無い譜面) を、同じ動きのまま .tmg の行に書き換える。1 行ずつ渡す (TjaToTmgConverter が使う)。
// 引数は、環境の再現をしないときの TjaChartParser と同じ読み方をする。.tja と .tmg で決まりの違うところは、命令を足して合わせる:
//   - #BRANCHEND を書かずに次の #BRANCHSTART を書いた分岐: 最後の段の、最後の音符の後に書いた命令は、.tja では次の分岐のどの段にも、
//     .tmg ではその段だけに効く。最後の音符のすぐ後ろに #BRANCHEND() を足すと、.tja と同じになる
//   - 分岐の後の小節線の表示: .tja は (どの段でも) 最後に書いた #BARLINEOFF・#BARLINEON、.tmg は最後の段の続き。違えば命令を足す
//   - .tja で読まない命令は、.tmg では働くかもしれないので、コメントにする
class PlainTjaConverter {
public:
	PlainTjaConverter();
	// line: コメントと前後の空白を除いた行。引数を読めなければ例外
	void Convert(const std::string& line, std::vector<std::string>& out);

private:
	void WriteScroll(const std::string& line);
	void WriteBpmChange(const std::string& line);
	void WriteMeasure(const std::string& line);
	void WriteDelay(const std::string& line);
	void WriteSudden(const std::string& line);
	void WriteJposScroll(const std::string& line);
	void WriteLyric(const std::string& line);
	void WriteBranchStart(const std::string& line);
	void WriteLane(const std::string& line);
	void WriteBranchEnd(const std::string& line);
	void WriteBarline(const std::string& line);
	void WriteBare(const std::string& line); // 引数の無い命令
	void Write(std::string_view name, const std::string& arguments = {});
	// 分岐の後の小節線の表示を .tja に合わせる
	void MatchBarline();

	// line の、命令の名前の後ろ
	static std::string Argument(const std::string& line);
	// .tja の数 (数字と符号だけを拾う) を、書いてある桁のまま .tmg の数にする
	static std::string Number(const std::string& text);
	static std::string Number(double value);
	// コンマの後ろや割り算の右に置ける形にする (負の数は括弧で囲む)
	static std::string Operand(const std::string& number) { return number.starts_with('-') ? "(" + number + ")" : number; }

	CommandTable<PlainTjaConverter> commands_;
	std::vector<std::string>* out_ = nullptr;
	bool started_ = false;     // #START と #END の間
	bool branching_ = false;   // #BRANCHSTART の後 (#BRANCHEND まで)
	int lanes_ = 0;            // 今の分岐で始めた段の数
	size_t laneEnd_ = 0;       // 今の段の、最後の音符の行 (無ければ段の頭の行) の次の行 (out の添字)
	// 小節線を消しているか: .tmg で読んだときの今の値・分岐の始めの値・最後に書いた値 (.tja で、分岐の後の値)
	bool barlineOff_ = false, branchBarlineOff_ = false, writtenBarlineOff_ = false;
};

} // namespace tmg
