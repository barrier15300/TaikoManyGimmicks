#include "Chart/PlainTjaConverter.h"
#include "Util/NumberParse.h"
#include "Util/Text.h"

namespace tmg {

PlainTjaConverter::PlainTjaConverter() {
	using P = PlainTjaConverter;
	commands_.Add("#SCROLL", &P::WriteScroll);
	commands_.Add("#BPMCHANGE", &P::WriteBpmChange);
	commands_.Add("#MEASURE", &P::WriteMeasure);
	commands_.Add("#DELAY", &P::WriteDelay);
	commands_.Add("#SUDDEN", &P::WriteSudden);
	commands_.Add("#JPOSSCROLL", &P::WriteJposScroll);
	commands_.Add("#LYRIC", &P::WriteLyric);
	commands_.Add("#BRANCHSTART", &P::WriteBranchStart);
	commands_.Add("#BRANCHEND", &P::WriteBranchEnd);
	for (const char* name : { "#N", "#E", "#M" }) { commands_.Add(name, &P::WriteLane); }
	for (const char* name : { "#BARLINEOFF", "#BARLINEON" }) { commands_.Add(name, &P::WriteBarline); }
	for (const char* name : { "#BMSCROLL", "#HBSCROLL", "#SECTION", "#LEVELHOLD", "#GOGOSTART", "#GOGOEND" }) { commands_.Add(name, &P::WriteBare); }
}

void PlainTjaConverter::Convert(const std::string& line, std::vector<std::string>& out) {
	out_ = &out;
	if (line.find('#') == std::string::npos) {
		out.push_back(line); // (音符・ヘッダーの書き方は同じ)
		if (std::any_of(line.begin(), line.end(), [](char c) { return (c >= '0' && c <= '9') || c == ','; })) { laneEnd_ = out.size(); }
		return;
	}
	if (line.starts_with("#START")) {
		started_ = true;
		branching_ = false;
		barlineOff_ = writtenBarlineOff_ = false;
		Write("#START");
		return;
	}
	if (ChartSyntax::IsCommand(line, "#END")) {
		started_ = false;
		Write("#END");
		return;
	}
	const auto command = commands_.Find(line);
	if (command && (started_ || command->handler == &PlainTjaConverter::WriteBare)) { (this->*command->handler)(line); } // (#HBSCROLL などは #START の前に書く)
	else if (line.front() == '#') { out.push_back("//" + line); }
	else { out.push_back(line); } // (途中に '#' のあるヘッダー)
}

// ------------------------------------------------------------
// 引数と、書き方
// ------------------------------------------------------------

std::string PlainTjaConverter::Argument(const std::string& line) {
	return Text::Trim(line.substr(ChartSyntax::CommandName(line).size()));
}

std::string PlainTjaConverter::Number(const std::string& text) {
	std::string digits = Text::ExtractNumber(text);
	NumberParse::Double(digits); // (読めなければ例外)
	const bool negative = digits.front() == '-';
	if (negative || digits.front() == '+') { digits.erase(0, 1); }
	if (digits.front() == '.') { digits.insert(0, "0"); }
	if (digits.back() == '.') { digits.pop_back(); }
	return (negative ? "-" : "") + digits;
}

// (.tmg の式では "1e-05" の '-' が引き算になるので、指数を使わずに、読み直すと同じ数になる桁まで書く)
std::string PlainTjaConverter::Number(double value) {
	constexpr double kForever = 1e6; // ("inf" を書けないので、十分に長い時間)
	if (!std::isfinite(value)) { value = std::copysign(kForever, value); }
	constexpr int kMaxDigits = 330;
	for (int digits = 0; digits < kMaxDigits; ++digits) {
		const std::string text = NumberParse::ToFixed(value, digits);
		if (NumberParse::Double(text) == value) { return text == "-0" ? "0" : text; }
	}
	return "0";
}

void PlainTjaConverter::Write(std::string_view name, const std::string& arguments) {
	out_->push_back(std::string(name) + "(" + arguments + ")");
}

void PlainTjaConverter::WriteBare(const std::string& line) {
	Write(ChartSyntax::CommandName(line));
}

// ------------------------------------------------------------
// 命令
// ------------------------------------------------------------

void PlainTjaConverter::WriteScroll(const std::string& line) {
	if (line.find('i') == std::string::npos) {
		Write("#SCROLL", Number(Argument(line)));
		return;
	}
	const auto scroll = ChartSyntax::SplitComplexScroll(line);
	if (!scroll) { // ("2i" のように実部の無いものは、.tja では効かない)
		out_->push_back("//" + line);
		return;
	}
	const std::string real = scroll->real.empty() ? "0" : Number(scroll->real), imag = scroll->imag.empty() ? "1" : Number(scroll->imag);
	Write("#SCROLL", real + ", " + (scroll->plus ? "" : "-") + imag);
}

void PlainTjaConverter::WriteBpmChange(const std::string& line) {
	Write("#BPMCHANGE", Number(Argument(line)));
}

void PlainTjaConverter::WriteMeasure(const std::string& line) {
	const auto beat = Text::Split(Argument(line), '/');
	Write("#MEASURE", Number(beat.at(0)) + "/" + Operand(Number(beat.at(1))));
}

void PlainTjaConverter::WriteDelay(const std::string& line) {
	Write("#DELAY", Number(Argument(line)));
}

void PlainTjaConverter::WriteSudden(const std::string& line) {
	const auto args = Text::Split(Argument(line), ' ');
	const double spawn = ChartSyntax::TjaReal(args.at(0)), motion = ChartSyntax::TjaReal(args.at(1));
	Write("#SUDDEN", spawn <= 0 || motion <= 0 ? "0" : Number(spawn) + ", " + Number(motion));
}

void PlainTjaConverter::WriteJposScroll(const std::string& line) {
	const auto args = Text::Split(Argument(line), ' ');
	auto [x, y] = ChartSyntax::TjaComplex(args.at(1));
	if (args.size() < 3 || ChartSyntax::TjaReal(args[2]) != 1) { // (向きを書かなければ、音符の流れる向き)
		x = -x;
		y = -y;
	}
	Write("#JPOSSCROLL", Number(ChartSyntax::TjaReal(args.at(0))) + ", " + Number(x) + (y != 0 ? ", " + Number(y) : ""));
}

void PlainTjaConverter::WriteLyric(const std::string& line) {
	std::string text = Argument(line);
	// (.tmg の命令は、括弧が閉じるまで後ろの行も読む。組にならない括弧は、全角にする)
	int depth = 0;
	bool paired = true;
	for (const char c : text) {
		depth += c == '(' ? 1 : c == ')' ? -1 : 0;
		paired = paired && depth >= 0;
	}
	if (!paired || depth != 0) {
		std::string wide;
		for (const char c : text) { wide += c == '(' ? "（" : c == ')' ? "）" : std::string(1, c); }
		text = std::move(wide);
	}
	Write("#LYRIC", text);
}

void PlainTjaConverter::WriteBarline(const std::string& line) {
	barlineOff_ = writtenBarlineOff_ = ChartSyntax::CommandName(line) == "#BARLINEOFF";
	WriteBare(line);
}

// ------------------------------------------------------------
// 譜面分岐
// ------------------------------------------------------------

void PlainTjaConverter::MatchBarline() {
	if (barlineOff_ == writtenBarlineOff_) { return; }
	barlineOff_ = writtenBarlineOff_;
	Write(barlineOff_ ? "#BARLINEOFF" : "#BARLINEON");
}

void PlainTjaConverter::WriteBranchStart(const std::string& line) {
	if (branching_ && lanes_ > 0) {
		out_->insert(out_->begin() + (std::ptrdiff_t)laneEnd_, "#BRANCHEND()");
		MatchBarline();
	}
	branching_ = true;
	lanes_ = 0;
	const auto args = Text::Split(Argument(line), ',');
	const std::string type = Text::Trim(args.at(0));
	const bool known = type.starts_with('p') || type.starts_with('r') || type.starts_with('s'); // (ほかの文字の条件は、数を読まない)
	Write("#BRANCHSTART", known ? type.substr(0, 1) + ", " + Number(NumberParse::Double(args.at(1))) + ", " + Number(NumberParse::Double(args.at(2))) : type);
}

void PlainTjaConverter::WriteLane(const std::string& line) {
	WriteBare(line);
	if (!branching_) { return; }
	if (lanes_++ == 0) { branchBarlineOff_ = barlineOff_; }
	barlineOff_ = branchBarlineOff_;
	laneEnd_ = out_->size();
}

void PlainTjaConverter::WriteBranchEnd(const std::string& line) {
	WriteBare(line);
	if (branching_ && lanes_ > 0) { MatchBarline(); }
	branching_ = false;
}

} // namespace tmg
