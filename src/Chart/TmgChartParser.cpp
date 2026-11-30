#include "Chart/TmgChartParser.h"
#include "Chart/ChartParseCommon.h"
#include "Chart/ChartSetup.h"
#include "Config/GameConfig.h"
#include "Skin/Skin.h"
#include "Util/Formula.h"
#include "Util/LegacyFormula.h"
#include "Util/Encoding.h"
#include "Util/NumberParse.h"
#include "Util/Text.h"

namespace tmg {

TmgChartParser::TmgChartParser(GameConfig& config, const Skin& skin, ChartData& chart, unsigned int seed, const Localization& lang)
	: lang_(lang), config_(config), skin_(skin), chart_(chart), random_(seed) {
	// 時間・スクロール
	commands_.Add("#BMSCROLL", &TmgChartParser::BmScroll);
	commands_.Add("#HBSCROLL", &TmgChartParser::HbScroll);
	commands_.Add("#SCROLL", &TmgChartParser::Scroll);
	commands_.Add("#BPMCHANGE", &TmgChartParser::BpmChange);
	commands_.Add("#VARIABLE", &TmgChartParser::Variable);
	commands_.Add("#FUNCTION", &TmgChartParser::Function);
	commands_.Add("#MEASURE", &TmgChartParser::Measure);
	commands_.Add("#DELAY", &TmgChartParser::Delay);
	commands_.Add("#HISPEED", &TmgChartParser::HiSpeed);
	// 譜面分岐
	commands_.Add("#SECTION", &TmgChartParser::Section);
	commands_.Add("#LEVELHOLD", &TmgChartParser::LevelHold);
	commands_.Add("#BRANCHSTART", &TmgChartParser::BranchStart);
	commands_.Add("#N", &TmgChartParser::BranchNormal);
	commands_.Add("#E", &TmgChartParser::BranchExpert);
	commands_.Add("#M", &TmgChartParser::BranchMaster);
	commands_.Add("#BRANCHEND", &TmgChartParser::BranchEnd);
	// 見た目・判定位置などの演出
	commands_.Add("#BARLINEOFF", &TmgChartParser::BarlineOff);
	commands_.Add("#BARLINEON", &TmgChartParser::BarlineOn);
	commands_.Add("#GOGOSTART", &TmgChartParser::GogoStart);
	commands_.Add("#GOGOEND", &TmgChartParser::GogoEnd);
	commands_.Add("#SUDDEN", &TmgChartParser::Sudden);
	commands_.Add("#JPOSSCROLL", &TmgChartParser::JposScroll);
	commands_.Add("#LYRIC", &TmgChartParser::Lyric);
	commands_.Add("#DUMMYSTART", &TmgChartParser::DummyStart);
	commands_.Add("#DUMMYEND", &TmgChartParser::DummyEnd);
	commands_.Add("#JUDGEDELAY", &TmgChartParser::JudgeDelay);
	commands_.Add("#NOTESPAWN", &TmgChartParser::NoteSpawn);
	commands_.Add("#ANGLE", &TmgChartParser::Angle);
	commands_.Add("#SIZE", &TmgChartParser::Size);
	commands_.Add("#COLOR", &TmgChartParser::Color);
	commands_.Add("#ALPHA", &TmgChartParser::Alpha);
	commands_.Add("#BARLINESIZE", &TmgChartParser::BarlineSize);
	commands_.Add("#RESETCOMMAND", &TmgChartParser::ResetCommand);
	commands_.Add("#GRADATION", &TmgChartParser::Gradation);
}

TMGNoteData TmgChartParser::NewNote() const {
	TMGNoteData note;
	note.BarlineSizeW = skin_.Barline.width;
	note.BarlineSizeH = skin_.Barline.height;
	return note;
}

// ------------------------------------------------------------
// 全体の流れ
// ------------------------------------------------------------

namespace {
// 命令の括弧の中は改行してもよい: 括弧が閉じるまで後ろの行をつなげて 1 行として読む (エラーの行は命令の 1 行目)。
// line (first 行目の命令) に続きの行を足し、つなげた最後の行の番号を返す (つなげなければ first)。
// どこまでが続きかは ChartSyntax::CommandEndLine (譜面エディターと同じ決まり)。
// (命令を読むところと、小節の先読み (ReadNoteLine) の両方で使う: 続きの行の数字を音符に数えない)
// #IF・#ELSEIF・#ELSE・#IFEND・#LOOP・#LOOPEND の名前 (長い名前を先に)
constexpr std::string_view kControlCommands[] = { "#IFEND", "#IF", "#ELSEIF", "#ELSE", "#LOOPEND", "#LOOP" };

// その命令の名前 (無ければ空)
std::string_view ControlName(std::string_view line) {
	for (const std::string_view name : kControlCommands) {
		if (ChartSyntax::IsCommand(line, name)) { return name; }
	}
	return {};
}

bool IsControlCommand(std::string_view line) { return !ControlName(line).empty(); }

// 命令の括弧の中 (最初の '(' から最後の ')' まで。無ければ空)
std::string InnerArguments(const std::string& line) {
	const size_t open = line.find('(');
	const size_t close = line.rfind(')');
	if (open == std::string::npos || close == std::string::npos || close <= open) { return {}; }
	return line.substr(open + 1, close - open - 1);
}

int JoinCommandLines(const ChartSource& source, int first, int endLine, std::string& line) {
	const int last = ChartSyntax::CommandEndLine(line, first, endLine, [&](int i) { return source.Line(i); });
	for (int i = first + 1; i <= last; ++i) {
		line += ' ';
		line += Text::TrimView(source.Line(i));
	}
	return last;
}
} // namespace

ChartResult<void> TmgChartParser::Parse(const ChartSource& source, const ChartInfo& info, const CourseInfo& course) {
	current_ = NewNote();
	chart_.TMGNoteDatas.push_back(NewNote()); // 先頭の番兵 (曲頭までの時間を持つ)
	chart_.BarlineDatas.push_back(BarlineData());
	ChartParseCommon::ReserveNoteCapacity(chart_.TMGNoteDatas, chart_.BarlineDatas, source, course);

	// ヘッダとコース情報
	ChartSetup::ApplyHeader(chart_, info, source);
	current_.BPM = info.bpm;
	headerBpm_ = info.bpm;
	offset_ = -info.offset;
	balloon_ = course.balloon;
	// TMGVERSION:1 以上: NowValue.… を式の中の名前にする (読む前に今の値を入れる。UpdateLiveValues)
	liveNowValues_ = info.tmgVersion >= 1;
	if (liveNowValues_) {
		for (const std::string_view name : SubstitutedNames()) {
			if (name.starts_with("NowValue.")) { scope_.DefineLiveValue(std::string(name)); }
		}
	}
	chart_.ScrollType = course.scrollType;
	Start();

	// コースの範囲 ("#START()" の次の行 ～ "#END()" の前の行) だけを読む
	const long long totalLines = (long long)course.endLine - course.startLine - 1;
	source_ = &source;
	for (int i = course.startLine + 1; i < course.endLine; ++i) {
		lineIndex_ = i;
		if (progress_ != nullptr && ((i - course.startLine) & 4095) == 0) {
			progress_->ReportParse(i - course.startLine - 1, totalLines, (long long)chart_.TMGNoteDatas.size());
			if (progress_->Canceled()) { return ChartDiagnosis(ChartError::Canceled, ""); }
		}
		std::string& line = line_;
		line.assign(source.Line(i)); // 行ごとに文字列を作らず、同じ領域を使い回す
		// 字下げした命令 (行頭の空白の後ろが #) も、命令として読む (空白を残すと、知らない命令として黙って読み飛ばすことになる)
		if (const size_t first = line.find_first_not_of(" \t"); first != std::string::npos && first > 0 && line[first] == '#') { line.erase(0, first); }
		// 命令の括弧の中は改行してもよい (括弧が閉じるまで、後ろの行をつなげる)
		if (line.find('#') != std::string::npos) { i = JoinCommandLines(source, i, course.endLine, line); }
		// #IF・#LOOP などは、読まない区間の中でも数える (入れ子の対応を取るため)
		if (line.starts_with("#") && IsControlCommand(line)) {
			try {
				SubstituteConstants(line);
				HandleControl(line, i);
			}
			catch (const std::exception& error) {
				const size_t nameEnd = (std::min)(line.find('('), line.size());
				return source.Diagnose(ChartError::ParseError, lineIndex_, nameEnd).Message(TrKey("{0} を読めません: {1}"), { line.substr(0, nameEnd), error.what() });
			}
			continue;
		}
		if (!ControlActive()) { continue; } // (選ばれなかった #IF の枝・0 回の #LOOP の中)
		std::optional<CommandTable<TmgChartParser>::Match> command;
		try {
			SubstituteConstants(line);
			if (line.find('#') != std::string::npos) {
				command = commands_.Find(line);
				if (command) { (this->*(command->handler))(line); }
				continue; // 知らない命令は無視する
			}
			ReadNoteLine(source, line, i, course.endLine);
		}
		catch (const FormulaError& error) {
			// 数式のエラーは、どの式で何が起きたか (範囲外の数・0 での割り算など) も伝える
			const std::string what = command ? lang_.Format("{0} の引数を読めません: {1}", line.substr(0, command->nameLength), error.what())
				: lang_.Format("ノーツを読めません: {0}", error.what());
			return source.Diagnose(ChartError::ParseError, lineIndex_, command ? command->nameLength : std::string::npos).Message(what);
		}
		catch (...) {
			if (command) {
				return source.Diagnose(ChartError::ParseError, lineIndex_, command->nameLength).Message(TrKey("{0} の引数を読めません"), { line.substr(0, command->nameLength) });
			}
			return source.Diagnose(ChartError::ParseError, lineIndex_).Message(TrKey("ノーツを読めません"));
		}
	}
	// 閉じていない #IF・#LOOP
	if (!control_.empty()) {
		const Control& open = control_.back();
		return source.Diagnose(ChartError::ParseError, open.openLine).Message(open.kind == Control::Kind::If ? TrKey("#IF に対応する #IFEND がありません") : TrKey("#LOOP に対応する #LOOPEND がありません"));
	}
	// (小節線の行 SourceLine は、展開した行のまま。譜面エディターが同じように展開して、#INCLUDE 先の行とも対応させる: Editor/ChartLines)
	if (progress_ != nullptr) {
		progress_->ReportParse(totalLines, totalLines, (long long)chart_.TMGNoteDatas.size());
		progress_->Begin(LoadProgress::Stage::Finishing);
	}
	Finish();
	source_ = nullptr;
	return {};
}

void TmgChartParser::AddWarning(const std::string& text) {
	// 数だけが違う知らせは最初の 1 か所だけ (#INCLUDE で何度も読むファイル・Math.random で数が変わる式で同じ知らせが並ばないように)
	std::string key;
	for (char c : text) { if (!(c >= '0' && c <= '9') && c != '.') { key += c; } }
	if (!warned_.insert(key).second) { return; }
	++chart_.LoadWarningCount;
	if (chart_.LoadWarnings.size() >= ChartData::MaxLoadWarnings) { return; }
	if (source_ == nullptr) {
		chart_.LoadWarnings.push_back(text);
		return;
	}
	const ChartDiagnosis at = source_->Diagnose(ChartError::ParseError, lineIndex_);
	chart_.LoadWarnings.push_back(lang_.Format("{0} の {1} 行目: {2}", Encoding::FromPath(Encoding::ToPath(at.path).filename()), at.line, text));
}

bool TmgChartParser::HandleControl(const std::string& line, int& i) {
	constexpr long long kMaxCount = 100'000;          // 1 つの #LOOP でくり返せる回数
	constexpr long long kMaxLoopLines = 50'000'000;   // くり返して読める行の数 (全部で)
	const std::string_view name = ControlName(line);
	const std::string argument = InnerArguments(line);
	const bool outer = ControlActive();
	if (name == "#IF") {
		Control c;
		c.kind = Control::Kind::If;
		c.openLine = i;
		c.parentActive = outer;
		c.active = outer && Condition(argument); // (読まない区間の中の #IF は、条件を計算しない)
		c.taken = c.active || !outer;
		control_.push_back(std::move(c));
		return true;
	}
	if (name == "#ELSEIF" || name == "#ELSE" || name == "#IFEND") {
		if (control_.empty() || control_.back().kind != Control::Kind::If) {
			throw FormulaError(lang_.Format("{0} の前に、対応する #IF がありません", name));
		}
		Control& c = control_.back();
		if (name == "#IFEND") {
			control_.pop_back();
			return true;
		}
		const bool choose = c.parentActive && !c.taken && (name == "#ELSE" || Condition(argument));
		c.active = choose;
		c.taken = c.taken || choose;
		return true;
	}
	if (name == "#LOOP") {
		Control c;
		c.kind = Control::Kind::Loop;
		c.openLine = i;
		c.parentActive = outer;
		const std::vector<std::string> args = ChartSyntax::Arguments(line);
		if (outer) {
			if (args.empty() || Text::Trim(args[0]).empty()) { throw FormulaError(lang_.Tr("くり返す回数を書いてください (#LOOP(回数[, 名前]))")); }
			const double count = Evaluate(args[0]);
			if (!(count >= 0 && count <= (double)kMaxCount)) { throw FormulaError(lang_.Format("くり返す回数は 0〜{0} にしてください", kMaxCount)); }
			c.count = (long long)std::llround(count);
			c.active = c.count > 0;
			if (args.size() >= 2 && !Text::Trim(args[1]).empty()) {
				// (数える名前は、#LOOP〜#LOOPEND の中だけで使える整数。0 から数える)
				c.name = Text::Trim(args[1]);
				scope_.DefineVariable(c.name, FormulaScope::ValueType::Int, 0);
			}
		}
		else { c.active = false; }
		control_.push_back(std::move(c));
		return true;
	}
	// #LOOPEND
	if (control_.empty() || control_.back().kind != Control::Kind::Loop) { throw FormulaError(lang_.Tr("#LOOPEND の前に、対応する #LOOP がありません")); }
	Control& c = control_.back();
	if (c.parentActive && c.active && c.counter + 1 < c.count) {
		++c.counter;
		loopLines_ += i - c.openLine;
		if (loopLines_ > kMaxLoopLines) { throw FormulaError(lang_.Format("#LOOP でくり返して読む行が多すぎます ({0} 行まで)", kMaxLoopLines)); }
		if (!c.name.empty()) { scope_.WriteVariable(c.name, (double)c.counter); }
		i = c.openLine; // (次は #LOOP の次の行から)
		return true;
	}
	if (!c.name.empty()) { scope_.UndefVariable(c.name); }
	control_.pop_back();
	return true;
}

bool TmgChartParser::Condition(std::string_view text) {
	const std::string_view s = Text::TrimView(text);
	if (s.empty()) { throw FormulaError(lang_.Tr("条件の式がありません")); }
	// 括弧の外にある演算子の位置 (後ろから。左から順に計算するように、いちばん右のもので分ける)
	auto findOuter = [&](std::string_view op) -> size_t {
		int depth = 0;
		size_t found = std::string_view::npos;
		for (size_t k = 0; k < s.size(); ++k) {
			if (s[k] == '(') { ++depth; }
			else if (s[k] == ')') { --depth; }
			else if (depth == 0 && s.substr(k, op.size()) == op) { found = k; }
		}
		return found;
	};
	if (const size_t at = findOuter("||"); at != std::string_view::npos) { return Condition(s.substr(0, at)) || Condition(s.substr(at + 2)); }
	if (const size_t at = findOuter("&&"); at != std::string_view::npos) { return Condition(s.substr(0, at)) && Condition(s.substr(at + 2)); }
	// 比べる演算子 (2 文字のものを先に。"<=" を "<" と読まないように)
	for (const std::string_view op : { "==", "!=", "<=", ">=", "<", ">" }) {
		size_t at = findOuter(op);
		// ("<" "> " を探すときは、"<=" ">=" "!=" "==" の一部を除く)
		while (at != std::string_view::npos && op.size() == 1 && ((at + 1 < s.size() && s[at + 1] == '=') || (at > 0 && (s[at - 1] == '<' || s[at - 1] == '>' || s[at - 1] == '=' || s[at - 1] == '!')))) {
			const std::string_view head = s.substr(0, at);
			size_t previous = std::string_view::npos;
			int depth = 0;
			for (size_t k = 0; k < head.size(); ++k) {
				if (head[k] == '(') { ++depth; }
				else if (head[k] == ')') { --depth; }
				else if (depth == 0 && head[k] == op[0]) { previous = k; }
			}
			at = previous;
		}
		if (at == std::string_view::npos) { continue; }
		const std::string left(Text::TrimView(s.substr(0, at))), right(Text::TrimView(s.substr(at + op.size())));
		if (left.empty() || right.empty()) { throw FormulaError(lang_.Format("{0} の両側に式を書いてください", op)); }
		const double a = Evaluate(left), b = Evaluate(right);
		if (op == "==") { return a == b; }
		if (op == "!=") { return a != b; }
		if (op == "<=") { return a <= b; }
		if (op == ">=") { return a >= b; }
		if (op == "<") { return a < b; }
		return a > b;
	}
	if (s.starts_with('!')) { return !Condition(s.substr(1)); }
	// 全体を囲む括弧 ("(a < b)")
	if (s.front() == '(' && s.back() == ')') {
		int depth = 0;
		bool whole = true;
		for (size_t k = 0; k < s.size(); ++k) {
			if (s[k] == '(') { ++depth; }
			else if (s[k] == ')' && --depth == 0 && k + 1 < s.size()) { whole = false; break; }
		}
		if (whole) { return Condition(s.substr(1, s.size() - 2)); }
	}
	if (s == "true") { return true; }
	if (s == "false") { return false; }
	return Evaluate(std::string(s)) != 0;
}

double TmgChartParser::Evaluate(const std::string& expression) {
	// ただの数 (ほとんどの引数) は、どちらの読み方でも同じなので比べない
	double plain = 0;
	if (NumberParse::TryDouble(Text::Trim(expression), plain) && Text::Trim(expression).find_first_of("eE") == std::string::npos) {
		return Formula::Evaluate(expression, lang_);
	}
	// 知らせに出す式: 置き換えた定数 (小数 32 桁) の後ろの 0 を消して短くする ("240.000…000" → "240")
	std::string shown;
	{
		const std::string trimmed = Text::Trim(expression);
		for (size_t i = 0; i < trimmed.size();) {
			if (trimmed[i] == '.' && i + 1 < trimmed.size() && trimmed[i + 1] == '0') {
				size_t end = i + 1;
				while (end < trimmed.size() && trimmed[end] == '0') { ++end; }
				if (end - i > 8 && (end >= trimmed.size() || !(trimmed[end] >= '0' && trimmed[end] <= '9'))) {
					i = end;
					continue;
				}
			}
			shown += trimmed[i++];
		}
	}
	try {
		// #VARIABLE・#FUNCTION を使う譜面は今の版向けなので、0.6.6α とは比べない (0.6.6α は定義した名前を知らない)
		if (liveNowValues_) { UpdateLiveValues(); }
		if (scope_.HasDefinitions()) { return scope_.Evaluate(expression); }
		const double value = Formula::Evaluate(expression, lang_);
		const std::optional<double> legacy = LegacyFormula::Evaluate(expression);
		const double scale = (std::max)({ 1.0, std::fabs(value), legacy ? std::fabs(*legacy) : 0.0 });
		if (legacy && std::fabs(*legacy - value) > 1e-9 * scale) {
			AddWarning(lang_.Format("「{0}」は {1} (0.6.6α では {2})", shown, NumberParse::ToString(value), NumberParse::ToString(*legacy)));
		}
		return value;
	}
	catch (const FormulaError& error) {
		// (#VARIABLE・#FUNCTION を使う譜面は今の版向けなので、0.6.6α の読み方には頼らず、エラーを伝える:
		//  頼ると、定義していない関数や、自分を呼び続ける関数の式が、でたらめな値で通ってしまう)
		if (scope_.HasDefinitions()) { throw; }
		if (const std::optional<double> legacy = LegacyFormula::Evaluate(expression)) {
			AddWarning(lang_.Format("「{0}」は今の書き方では読めないので、0.6.6α と同じ {1} にしました", shown, NumberParse::ToString(*legacy)));
			return *legacy;
		}
		throw;
	}
}

namespace {
// GRADATION で動く変数を使った式を、GRADATION の値にする (値の並びは変数のもの、書く値は式で計算し直したもの × scale)
void StoreGradationUse(GradationData& gradation, int param, FormulaScope::GradationUse&& use, double scale) {
	gradation.Param[param] = std::move(use.values);
	gradation.Formula[param] = nullptr;
	if (use.formula || scale != 1) {
		auto formula = use.formula;
		gradation.Formula[param] = std::make_shared<const std::function<double(double)>>([formula, scale](double input) {
			return (formula ? (*formula)(input) : input) * scale;
		});
	}
}
} // namespace

void TmgChartParser::SetGradationParam(GradationParamType param, const std::string& text, double scale) {
	GradationData& gradation = current_.Gradation;
	gradation.Formula[(int)param] = nullptr;
	if (text.find('~') == std::string::npos && scope_.HasDefinitions()) {
		if (auto use = scope_.GradationOf(text)) {
			StoreGradationUse(gradation, (int)param, std::move(*use), scale);
			CheckKeyCount(gradation, gradation.Param[(int)param].size());
			return;
		}
	}
	auto& values = gradation.Param[(int)param];
	values = GradationValues(text);
	for (auto& v : values) { v *= scale; }
	CheckKeyCount(gradation, values.size());
}

void TmgChartParser::CheckKeyCount(const GradationData& gradation, size_t count) const {
	// (値が 1 つなら変わらないので、数えない)
	const size_t wanted = gradation.KeyCount();
	if (wanted == 0 || count < 2 || count == wanted) { return; }
	if (!gradation.Eases.empty()) { throw FormulaError(lang_.Format("値の数 ({0}) が、#GRADATION(Set, …) の進み方・曲線の数 ({1}) より 1 つ多くありません ({2} 個にしてください)", (int)count, (int)gradation.Eases.size(), (int)wanted)); }
	throw FormulaError(lang_.Format("値の数 ({0}) が、#GRADATION(Set, …) のキーの時刻の数 ({1}) と違います", (int)count, (int)gradation.KeyTimes.size()));
}

void TmgChartParser::Assign(GradationParamType param, const std::string& text, double scale) {
	if (GradateInSection(param, text, scale)) { return; }
	current_.*TMGNoteData::GradationTarget(param) = Evaluate(text) * scale;
}

bool TmgChartParser::GradateInSection(GradationParamType param, const std::string& text, double scale) {
	if (!gradationActive_ || text.find('~') != std::string::npos || !scope_.HasDefinitions()) { return false; }
	auto use = scope_.GradationOf(text);
	if (!use || use->values.size() < 2) { return false; }
	GradationData& gradation = current_.Gradation;
	if (gradation.Flag != GradationType::Start) {
		// 今の GRADATION を写した続きを、次に置く音符から始める (変わり始める時刻は同じ。ほかの値も同じに動く)
		if (gradationlatestindex_ < 0 || gradationlatestindex_ >= (int)chart_.TMGNoteDatas.size()) { return false; }
		const TMGNoteData& from = chart_.TMGNoteDatas[(size_t)gradationlatestindex_];
		gradation = from.Gradation;
		gradation.Finished = false;
		std::fill(std::begin(gradation.Phase), std::end(gradation.Phase), 0);
		gradation.OffsetSec = from.Gradation.OffsetSec + (current_.AbsTime - from.AbsTime);
	}
	const int p = (int)param;
	const size_t count = use->values.size();
	CheckKeyCount(gradation, count);
	StoreGradationUse(gradation, p, std::move(*use), scale);
	gradation.MotionSec[p] = gradation.MotionTime / (double)(count - 1);
	current_.*TMGNoteData::GradationTarget(param) = gradation.Output(p, gradation.Param[p].front());
	return true;
}

std::vector<double> TmgChartParser::GradationValues(const std::string& text) {
	std::vector<double> result;
	for (const auto& part : Text::Split(text, '~')) {
		result.push_back(Evaluate(Text::Trim(part)));
	}
	return result;
}

void TmgChartParser::Finish() {
	slotSpans_.Close(chart_.BarlineDatas.back());
	ChartParseCommon::AssignBalloonCounts(chart_.TMGNoteDatas, balloon_);
	ChartParseCommon::MarkWrittenEvents(chart_.TMGNoteDatas);

	ChartParseCommon::ApplyScoring(chart_, noteCount_, branchstartfindflag_);
}

namespace {

// 行の中で数に置き換える名前 (SubstituteConstants。譜面エディターの入力の候補にも出す)
enum class Substitute { FieldWidth, Pi, Random, CenterX, CenterY, Scroll, Scrolli, Radius, DivValue, Theta, Bpm, Measure };
struct SubstituteName { const char* name; Substitute kind; };
constexpr SubstituteName kSubstitutes[] = {
	{ "SCROLLFIELD.width", Substitute::FieldWidth },
	{ "Math.pi", Substitute::Pi },
	{ "Math.random", Substitute::Random },
	{ "Screen.Center.x", Substitute::CenterX },
	{ "Screen.Center.y", Substitute::CenterY },
	{ "NowValue.Scroll", Substitute::Scroll },
	{ "NowValue.Scrolli", Substitute::Scrolli },
	{ "NowValue.Radius", Substitute::Radius },
	{ "NowValue.DivValue", Substitute::DivValue },
	{ "NowValue.Theta", Substitute::Theta },
	{ "NowValue.BPM", Substitute::Bpm },
	{ "NowValue.Measure", Substitute::Measure },
};

} // namespace

// NowValue.… (TMGVERSION:1 以上なら、置き換えずに式の中で読む)
bool IsNowValue(Substitute kind) { return kind >= Substitute::Scroll; }

// NowValue.… の値 (次に置く音符の雛形の値)
double NowValueOf(Substitute kind, const TMGNoteData& note) {
	switch (kind) {
	case Substitute::Scroll: return note.Scroll;
	case Substitute::Scrolli: return note.Scrolli;
	case Substitute::Radius: return note.ScrollRadius;
	case Substitute::DivValue: return note.ScrollDivValue;
	case Substitute::Theta: return note.ScrollTheta;
	case Substitute::Bpm: return note.BPM;
	case Substitute::Measure: return note.Beat;
	default: return 0;
	}
}

std::vector<std::string_view> TmgChartParser::SubstitutedNames() {
	std::vector<std::string_view> names;
	for (const SubstituteName& s : kSubstitutes) { names.push_back(s.name); }
	return names;
}

void TmgChartParser::SubstituteConstants(std::string& line) const {
	// 置き換える名前はどれも '.' を含むので、'.' の無い行 (ほとんどのノーツ行) は何もしない
	if (line.find('.') == std::string::npos) { return; }
	// key を単語単位で置き換える。直後が英数字か '_' なら別の名前の一部なので置き換えない
	// (例: "NowValue.Scroll" で "NowValue.Scrolli" を壊さない)
	auto replaceAll = [&line](const char* key, auto value) {
		const size_t length = strlen(key);
		auto isNameChar = [](char c) { return std::isalnum((unsigned char)c) || c == '_'; };
		for (size_t pos = line.find(key); pos != std::string::npos; pos = line.find(key, pos)) {
			const size_t end = pos + length;
			if (end < line.size() && isNameChar(line[end])) {
				pos = end;
				continue;
			}
			// 小数点以下 32 桁の固定小数点表記 (value は出現ごとに評価 (Math.random))。
			// Text::FromDouble は std::ostringstream (C++ の大域ロケール。ゲームでは変えないので常に '.') で書く。
			// NumberParse::ToFixed は 17 桁までで、ごく小さい値の置き換え結果が変わるので使わない
			const std::string number = Text::FromDouble(value());
			line = line.replace(pos, length, number);
			pos += number.size();
		}
	};
	const SkinLane& lane = skin_.Lane;

	auto valueOf = [&](Substitute kind) -> double {
		switch (kind) {
		case Substitute::FieldWidth: return lane.width;
		case Substitute::Pi: return std::numbers::pi;
		case Substitute::Random: return (double)Random(INT32_MAX);
		case Substitute::CenterX: return (skin_.ScreenX / 2.0) - (lane.Left() + lane.judge);
		case Substitute::CenterY: return (skin_.ScreenY / 2.0) - lane.y;
		default: return NowValueOf(kind, current_);
		}
	};
	for (const SubstituteName& s : kSubstitutes) {
		if (liveNowValues_ && IsNowValue(s.kind)) { continue; }
		replaceAll(s.name, [&valueOf, kind = s.kind] { return valueOf(kind); });
	}
}

void TmgChartParser::UpdateLiveValues() {
	for (const SubstituteName& s : kSubstitutes) {
		if (IsNowValue(s.kind)) { scope_.SetLiveValue(s.name, NowValueOf(s.kind, current_)); }
	}
}

// ------------------------------------------------------------
// 命令: 時間・スクロール
// ------------------------------------------------------------

// "#START()": 曲頭までの空白時間を決める
void TmgChartParser::Start() {
	chart_.BlankTime = offset_ < 240 / current_.BPM ? (240 / current_.BPM) - offset_ : 0;
	chart_.BlankTime += config_.SongBlankTimeSec();
	current_.AbsTime += offset_ + chart_.BlankTime + config_.SongOffsetSec();
	chart_.TMGNoteDatas[0].BPM = current_.BPM;
	chart_.TMGNoteDatas[0].RelaTime = current_.AbsTime;
}

void TmgChartParser::BmScroll(const std::string&) {
	chart_.ScrollType = SCROLLType::BMScroll;
}

void TmgChartParser::HbScroll(const std::string&) {
	chart_.ScrollType = SCROLLType::HBScroll;
}

// 引数 1 個: 実数 / 2 個: 複素数 (実部, 虚部) / 3 個: 極座標 (半径, 分割数, 角度)
// 譜面の虚部・角度は上・反時計回りが正。虚部は画面座標 (y が下向き) に合わせて符号を反転して Scrolli に持つ
// (角度はそのまま持ち、位置の計算で反転する)
void TmgChartParser::Scroll(const std::string& line) {
	const auto args = ChartSyntax::Arguments(line);
	if (!IsGradationSet()) {
		switch (args.size()) {
		case 1:
			Assign(GradationParamType::Scroll, args[0]);
			current_.Scrolli = 0;
			current_.ScrollPolarFlag = false;
			break;
		case 2:
			Assign(GradationParamType::Scroll, args[0]);
			Assign(GradationParamType::Scrolli, args[1], -1);
			current_.ScrollPolarFlag = false;
			break;
		case 3:
			Assign(GradationParamType::ScrollRadius, args[0]);
			Assign(GradationParamType::ScrollDivValue, args[1]);
			Assign(GradationParamType::ScrollTheta, args[2]);
			current_.ScrollPolarFlag = true;
			break;
		}
		return;
	}

	switch (args.size()) {
	case 1:
		SetGradationParam(GradationParamType::Scroll, args[0]);
		current_.ScrollPolarFlag = false;
		break;
	case 2:
		SetGradationParam(GradationParamType::Scroll, args[0]);
		SetGradationParam(GradationParamType::Scrolli, args[1], -1);
		current_.ScrollPolarFlag = false;
		break;
	case 3:
		SetGradationParam(GradationParamType::ScrollRadius, args[0]);
		SetGradationParam(GradationParamType::ScrollDivValue, args[1]);
		SetGradationParam(GradationParamType::ScrollTheta, args[2]);
		current_.ScrollPolarFlag = true;
		break;
	}
}

namespace {

FormulaScope::ValueType TypeOf(const std::string& text, const Localization& lang) {
	const auto parsed = FormulaScope::ParseType(Text::Trim(text));
	if (!parsed) { throw FormulaError(lang.Format("型「{0}」は使えません (int・double・bool のどれか)", Text::Trim(text))); }
	return *parsed;
}

// 「名前 in 型」(変数・関数の引数) を名前と型に分ける (型を省くと double。変数は前の書き方の「名前 -> 型」も読む)
std::pair<std::string, FormulaScope::ValueType> NameInType(const std::string& text, bool allowArrow, const Localization& lang) {
	const std::string trimmed = Text::Trim(text);
	// 「in」は前後が空白のものだけ (名前の一部の「in」と取り違えない)
	for (size_t pos = trimmed.find("in"); pos != std::string::npos; pos = trimmed.find("in", pos + 1)) {
		const bool spaceBefore = pos > 0 && std::isspace((unsigned char)trimmed[pos - 1]);
		const bool spaceAfter = pos + 2 < trimmed.size() && std::isspace((unsigned char)trimmed[pos + 2]);
		if (spaceBefore && spaceAfter) { return { Text::Trim(trimmed.substr(0, pos)), TypeOf(trimmed.substr(pos + 2), lang) }; }
	}
	if (allowArrow) {
		if (const size_t arrow = trimmed.find("->"); arrow != std::string::npos) { return { Text::Trim(trimmed.substr(0, arrow)), TypeOf(trimmed.substr(arrow + 2), lang) }; }
	}
	return { trimmed, FormulaScope::ValueType::Double };
}

// 第 1 引数の操作 (名前か番号。大文字小文字は問わない)
int Operation(const std::string& text, std::initializer_list<std::pair<const char*, int>> names) {
	const std::string trimmed = Text::Trim(text);
	for (const auto& [name, number] : names) {
		if (trimmed == std::to_string(number)) { return number; }
		if (Text::EqualsIgnoreCase(trimmed, name)) { return number; }
	}
	return -1;
}

// 3 番目より後ろの引数も、区切りのカンマごと 1 つの式に戻す (Math.pow(x, 2) のように括弧の中のカンマは区切られない)
std::string Rest(const std::vector<std::string>& args, size_t from) {
	std::string text;
	for (size_t i = from; i < args.size(); ++i) { text += (i == from ? "" : ",") + args[i]; }
	return Text::Trim(text);
}

} // namespace

void TmgChartParser::Variable(const std::string& line) {
	const auto args = ChartSyntax::Arguments(line);
	if (args.size() < 2) { throw FormulaError(lang_.Tr("#VARIABLE は (Define|Write|Undef, 名前, …) と書いてください")); }
	switch (Operation(args[0], { { "Undef", 0 }, { "Define", 1 }, { "Write", 2 } })) {
	case 1: {
		const auto [name, type] = NameInType(args[1], true, lang_);
		const double initial = args.size() >= 3 && !Rest(args, 2).empty() ? Evaluate(Rest(args, 2)) : 0;
		scope_.DefineVariable(name, type, initial);
		return;
	}
	case 2:
		if (args.size() < 3) { throw FormulaError(lang_.Tr("#VARIABLE(Write, 名前, 式) の式がありません")); }
		if (Rest(args, 2).find('~') != std::string::npos) {
			// 「a~b」: GRADATION の値の並び。#GRADATION(Set, …) と Start の間だけ
			if (!IsGradationSet()) { throw FormulaError(lang_.Tr("#VARIABLE(Write, 名前, a~b) は #GRADATION(Set, …) と #GRADATION(Start) の間に書いてください")); }
			const std::vector<double> values = GradationValues(Rest(args, 2));
			CheckKeyCount(current_.Gradation, values.size());
			scope_.WriteVariableGradation(Text::Trim(args[1]), values);
			return;
		}
		scope_.WriteVariable(Text::Trim(args[1]), Evaluate(Rest(args, 2)));
		return;
	case 0:
		scope_.UndefVariable(Text::Trim(args[1]));
		return;
	default:
		throw FormulaError(lang_.Tr("#VARIABLE の 1 つ目は Define (1)・Write (2)・Undef (0) のどれかです"));
	}
}

void TmgChartParser::Function(const std::string& line) {
	const auto args = ChartSyntax::Arguments(line);
	if (args.size() < 2) { throw FormulaError(lang_.Tr("#FUNCTION は (Define|Undef, …) と書いてください")); }
	switch (Operation(args[0], { { "Undef", 0 }, { "Define", 1 } })) {
	case 1: {
		if (args.size() < 3) { throw FormulaError(lang_.Tr("#FUNCTION(Define, 名前(引数 in 型, …) -> 型, 式) の式がありません")); }
		// 「Myfunc(x in int, y) -> int」(結果の型は「->」、引数の型は「in」。どちらも省くと double)
		std::string signature = Text::Trim(args[1]);
		FormulaScope::ValueType type = FormulaScope::ValueType::Double;
		if (const size_t arrow = signature.rfind("->"); arrow != std::string::npos && arrow > signature.rfind(')')) {
			type = TypeOf(signature.substr(arrow + 2), lang_);
			signature = Text::Trim(signature.substr(0, arrow));
		}
		const size_t open = signature.find('(');
		const size_t close = signature.rfind(')');
		if (open == std::string::npos || close == std::string::npos || close < open) {
			throw FormulaError(lang_.Tr("関数の名前と引数は「名前(引数, 引数)」と書いてください (引数が無ければ「名前()」)"));
		}
		std::vector<FormulaScope::Param> params;
		const std::string inside = Text::Trim(signature.substr(open + 1, close - open - 1));
		if (!inside.empty()) {
			// 「名前 in 型 = 既定の値」(既定の値は式。括弧の中の ',' では分けない)
			for (const auto& param : ChartSyntax::Arguments("(" + inside + ")")) {
				const size_t equal = param.find('=');
				const auto [paramName, paramType] = NameInType(equal == std::string::npos ? param : param.substr(0, equal), false, lang_);
				std::optional<double> fallback;
				if (equal != std::string::npos) { fallback = Evaluate(Text::Trim(param.substr(equal + 1))); }
				params.push_back({ paramName, paramType, fallback });
			}
		}
		scope_.DefineFunction(Text::Trim(signature.substr(0, open)), params, type, Rest(args, 2));
		return;
	}
	case 0:
		scope_.UndefFunction(Text::Trim(args[1]));
		return;
	default:
		throw FormulaError(lang_.Tr("#FUNCTION の 1 つ目は Define (1)・Undef (0) のどれかです"));
	}
}

void TmgChartParser::BpmChange(const std::string& line) {
	const auto args = ChartSyntax::Arguments(line);
	if (args.size() == 1) {
		current_.BPM = Evaluate(args[0]);
		current_.BpmChangeFlag = true;
	}
}

void TmgChartParser::Measure(const std::string& line) {
	const auto args = ChartSyntax::Arguments(line);
	if (args.size() == 1) {
		current_.Beat = Evaluate(args[0]);
	}
}

void TmgChartParser::Delay(const std::string& line) {
	const auto args = ChartSyntax::Arguments(line);
	if (args.size() == 1) {
		current_.AbsTime += Evaluate(args[0]);
		LastNote().DelayTime += Evaluate(args[0]);
	}
}

void TmgChartParser::HiSpeed(const std::string& line) {
	current_.HiSpeedChangeFlag = true;
	const auto args = ChartSyntax::Arguments(line);
	if (args.size() == 1) {
		current_.HiSpeed = Evaluate(args[0]); // (0 なら止まる。位置は速さで割らずに求めるので、0 でもそのまま使える。PlayField::NoteOffsets)
	}
}

// ------------------------------------------------------------
// 命令: 譜面分岐
// ------------------------------------------------------------

void TmgChartParser::Section(const std::string&) {
	current_.Section = true;
}

void TmgChartParser::LevelHold(const std::string&) {
	current_.LevelHold = true;
}

void TmgChartParser::BranchStart(const std::string& line) {
	const auto args = ChartSyntax::Arguments(line);
	BranchData item;
	switch (args.at(0)[0]) {
	case 'p': item.Type = IfBranchType::Parfect; break;
	case 'r': item.Type = IfBranchType::Roll; break;
	case 's': item.Type = IfBranchType::Score; break;
	}
	if (item.Type != IfBranchType::Null) {
		item.ExpertBranch = Evaluate(args.at(1));
		item.MasterBranch = Evaluate(args.at(2));
	}
	branchcount_ = 0;
	item.AbsTime = chart_.BarlineDatas.back().AbsTime - 0.150; // 分岐する小節の 150ms 前に判定
	item.StartTime = current_.AbsTime;
	item.Start = true;
	item.BranchFlag = true;
	chart_.BranchDatas.push_back(item);
	nowbranchstartflag_ = true;
	branchstartfindflag_ = true;
	branchaddtime_ = 0;
}

void TmgChartParser::BranchNormal(const std::string&) {
	if (nowbranchstartflag_) { EnterBranch(BranchType::Normal); }
}

void TmgChartParser::BranchExpert(const std::string&) {
	if (nowbranchstartflag_) { EnterBranch(BranchType::Expert); }
}

void TmgChartParser::BranchMaster(const std::string&) {
	if (nowbranchstartflag_) { EnterBranch(BranchType::Master); }
}

void TmgChartParser::BranchEnd(const std::string&) {
	if (!nowbranchstartflag_) { return; }
	if (branchcount_ == 0) { current_.BranchStart = true; }
	current_.SetBranch(BranchType::Null);
	nowbranchstartflag_ = false;
	branchaddtime_ = 0;
	branchcount_ = 0;
}

// #N() / #E() / #M() : 分岐開始時点の雛形に戻してから、その分岐のノーツを読み始める
void TmgChartParser::EnterBranch(BranchType branch) {
	if (branchcount_ == 0) { branchBase_ = current_; }
	current_ = branchBase_;
	if (branchcount_ != 0) { LastNote().RelaTime += -branchaddtime_; }
	if (branchcount_ == 0) { current_.BranchStart = true; }
	current_.SetBranch(branch);
	branchaddtime_ = 0;
	++branchcount_;
}

// ------------------------------------------------------------
// 命令: 見た目・判定位置などの演出
// ------------------------------------------------------------

void TmgChartParser::BarlineOff(const std::string&) {
	nowbarlineoffflag_ = true;
}

void TmgChartParser::BarlineOn(const std::string&) {
	nowbarlineoffflag_ = false;
}

void TmgChartParser::GogoStart(const std::string&) {
	current_.GOGOFlag = GOGOTime::GOGOStart;
}

void TmgChartParser::GogoEnd(const std::string&) {
	current_.GOGOFlag = GOGOTime::GOGOEnd;
}

void TmgChartParser::Sudden(const std::string& line) {
	current_.SuddenFlag = 2;
	const auto args = ChartSyntax::Arguments(line);
	auto disable = [this] {
		current_.SuddenFlag = 0;
		current_.SuddenSpawnSec = 0;
		current_.SuddenMotionSec = 0;
	};
	switch (args.size()) {
	case 1:
		disable();
		break;
	case 2:
		if (Evaluate(args[0]) <= 0 && Evaluate(args[1]) <= 0) {
			disable();
		}
		else {
			current_.SuddenSpawnSec = Evaluate(args[0]);
			current_.SuddenMotionSec = Evaluate(args[1]);
		}
		break;
	}
}

void TmgChartParser::JposScroll(const std::string& line) {
	current_.JPOSFlag = 2;
	const auto args = ChartSyntax::Arguments(line);
	if (args.size() == 2 || args.size() == 3) {
		current_.JPOSMotionSec = Evaluate(args[0]);
		if (args[1] == "Default") { current_.JPOSDefaultPosFlag = true; }
		else { current_.JPOSMotionPx_x = Evaluate(args[1]); }
	}
	if (args.size() == 3) {
		if (args[2] == "Default") { current_.JPOSDefaultPosFlag = true; }
		else { current_.JPOSMotionPx_y = Evaluate(args[2]); }
	}
}

void TmgChartParser::Lyric(const std::string& line) {
	current_.LyricChangeFlag = true;
	current_.LyricIndex = chart_.AddLyric(ChartSyntax::Arguments(line).at(0));
}

void TmgChartParser::DummyStart(const std::string&) {
	current_.DummyFlag = true;
}

void TmgChartParser::DummyEnd(const std::string&) {
	current_.DummyFlag = false;
}

// 判定位置を時間 (Sec) / 座標 (Pos) / 両方 (Sec_Pos) でずらす
void TmgChartParser::JudgeDelay(const std::string& line) {
	const auto args = ChartSyntax::Arguments(line);
	const std::string& mode = args.at(0);
	if (!IsGradationSet()) {
		if (mode == "Init" || mode == "0") {
			current_.JudgeDelaySec = 0;
			current_.JudgeDelayX = 0;
			current_.JudgeDelayY = 0;
		}
		if (mode == "Sec" || mode == "1") {
			Assign(GradationParamType::JudgeDelaySec, args.at(1));
			current_.JudgeDelayX = 0;
			current_.JudgeDelayY = 0;
		}
		if (mode == "Pos" || mode == "2") {
			current_.JudgeDelaySec = 0;
			Assign(GradationParamType::JudgeDelayX, args.at(1));
			Assign(GradationParamType::JudgeDelayY, args.at(2));
		}
		if (mode == "Sec_Pos" || mode == "3") {
			Assign(GradationParamType::JudgeDelaySec, args.at(1));
			Assign(GradationParamType::JudgeDelayX, args.at(2));
			Assign(GradationParamType::JudgeDelayY, args.at(3));
		}
		return;
	}

	if (mode == "Sec" || mode == "1") {
		SetOrGradate(GradationParamType::JudgeDelaySec, args.at(1));
	}
	if (mode == "Pos" || mode == "2") {
		SetOrGradate(GradationParamType::JudgeDelayX, args.at(1));
		SetOrGradate(GradationParamType::JudgeDelayY, args.at(2));
	}
	if (mode == "Sec_Pos" || mode == "3") {
		SetOrGradate(GradationParamType::JudgeDelaySec, args.at(1));
		SetOrGradate(GradationParamType::JudgeDelayX, args.at(2));
		SetOrGradate(GradationParamType::JudgeDelayY, args.at(3));
	}
}

// 以降のノーツを指定秒前に出現 (Spawn) / 消滅 (Vanish) させる
void TmgChartParser::NoteSpawn(const std::string& line) {
	NoteSpawnData item;
	const auto args = ChartSyntax::Arguments(line);
	if (args.at(0) == "Init" || args.at(0) == "0") {
		item.Type = NoteSpawnType::Init;
		item.Sec = 0;
		current_.DisplayFlag = true;
	}
	if (args.at(0) == "Spawn" || args.at(0) == "1") {
		item.Type = NoteSpawnType::Spawn;
		item.Sec = Evaluate(args.at(1));
	}
	if (args.at(0) == "Vanish" || args.at(0) == "2") {
		item.Type = NoteSpawnType::Vanish;
		item.Sec = Evaluate(args.at(1));
	}
	auto& spawns = current_.NoteSpawn;
	if (spawns.size() == 1 && spawns[0].Type == NoteSpawnType::Init) {
		if (item.Type == NoteSpawnType::Spawn) { current_.DisplayFlag = false; }
		if (item.Type == NoteSpawnType::Vanish) { current_.DisplayFlag = true; }
		spawns[0] = item;
	}
	else {
		spawns.push_back(item);
		if (spawns.size() == 1) {
			if (spawns[0].Type == NoteSpawnType::Spawn) { current_.DisplayFlag = false; }
			if (spawns[0].Type == NoteSpawnType::Vanish) { current_.DisplayFlag = true; }
			if (spawns[0].Type == NoteSpawnType::Init) { current_.DisplayFlag = true; }
		}
	}
}

void TmgChartParser::Angle(const std::string& line) {
	const auto args = ChartSyntax::Arguments(line);
	if (args.size() == 1) { SetOrGradate(GradationParamType::Angle, args[0], std::numbers::pi / 180); }
}

void TmgChartParser::Size(const std::string& line) {
	const auto args = ChartSyntax::Arguments(line);
	if (args.size() == 1) { SetOrGradate(GradationParamType::Size, args[0]); }
}

void TmgChartParser::Color(const std::string& line) {
	const auto args = ChartSyntax::Arguments(line);
	if (args.size() == 3) {
		SetOrGradate(GradationParamType::ColorR, args[0]);
		SetOrGradate(GradationParamType::ColorG, args[1]);
		SetOrGradate(GradationParamType::ColorB, args[2]);
	}
}

void TmgChartParser::Alpha(const std::string& line) {
	const auto args = ChartSyntax::Arguments(line);
	if (args.size() == 1) { SetOrGradate(GradationParamType::Alpha, args[0]); }
}

// 負の値はスキン既定サイズ
void TmgChartParser::BarlineSize(const std::string& line) {
	const auto args = ChartSyntax::Arguments(line);
	if (args.size() != 2) { return; }
	const double defaultW = skin_.Barline.width;
	const double defaultH = skin_.Barline.height;
	if (!IsGradationSet()) {
		current_.BarlineSizeW = Evaluate(args[0]);
		current_.BarlineSizeH = Evaluate(args[1]);
		if (Evaluate(args[0]) < 0) { current_.BarlineSizeW = defaultW; }
		if (Evaluate(args[1]) < 0) { current_.BarlineSizeH = defaultH; }
		return;
	}
	auto& param = current_.Gradation.Param;
	SetGradationParam(GradationParamType::BarlineSizeW, args[0]);
	SetGradationParam(GradationParamType::BarlineSizeH, args[1]);
	// (GRADATION で動く変数を使う式のときは、Param は変数の値の並び (式に入れる値) なので、置き換えない)
	const auto useDefault = [&](GradationParamType type, double value) {
		if (current_.Gradation.Formula[(int)type]) { return; }
		for (auto& v : param[(int)type]) { if (v < 0) { v = value; } }
	};
	useDefault(GradationParamType::BarlineSizeW, defaultW);
	useDefault(GradationParamType::BarlineSizeH, defaultH);
}

// 雛形を初期状態に戻す (時刻とヘッダ BPM は維持)
void TmgChartParser::ResetCommand(const std::string&) {
	const double time = current_.AbsTime;
	current_ = NewNote();
	current_.AbsTime = time;
	current_.BPM = headerBpm_;
	current_.NoteSpawn.clear();
	current_.NoteSpawn.push_back(NoteSpawnData{ 0, NoteSpawnType::Init });
	current_.Gradation.Flag = GradationType::End;
	gradationstartindex_ = -10000;
	gradationlatestindex_ = -1;
	gradationActive_ = false;
	scope_.ClearGradations();
	nowbarlineoffflag_ = false;
}

void TmgChartParser::SetOrGradate(GradationParamType param, const std::string& text, double scale) {
	if (!IsGradationSet()) {
		Assign(param, text, scale);
	}
	else {
		SetGradationParam(param, text, scale);
	}
}

std::vector<int> TmgChartParser::EaseList(std::span<const char* const> names, const std::string& text) const {
	std::vector<int> result;
	const std::vector<std::string> parts = Text::Split(text, '~');
	for (const std::string& part : parts) {
		const std::string name = Text::Trim(part);
		int index = -1;
		for (int i = 0; i < (int)names.size(); ++i) {
			if (name == names[(size_t)i] || name == std::to_string(i)) { index = i; }
		}
		// (並びでなければ、知らない名前は今までどおり始めのもの (In・Linear))
		if (index < 0 && parts.size() > 1) { throw FormulaError(lang_.Format("#GRADATION(Set, …) の進み方・曲線に「{0}」はありません", name)); }
		result.push_back((std::max)(index, 0));
	}
	if (result.empty()) { result.push_back(0); }
	return result;
}

// #GRADATION(Set, ...) → 変化させたい命令を "a~b~c" 形式で並べる → #GRADATION(Start) → ... → #GRADATION(End)
void TmgChartParser::Gradation(const std::string& line) {
	const auto args = ChartSyntax::Arguments(line);
	GradationData& gradation = current_.Gradation;

	if (args.at(0) == "Set") {
		gradation.Flag = GradationType::Set;
		// 進み方と曲線: 1 つずつなら、どの区間も同じ。並び (In~Out~In) なら、値と値の間の区間ごと (片方だけ並びなら、もう片方はどの区間も同じ)
		const std::vector<int> modes = EaseList(Easing::ModeNames, args.at(1));
		const std::vector<int> curves = EaseList(Easing::CurveNames, args.at(2));
		if (modes.size() > 1 && curves.size() > 1 && modes.size() != curves.size()) {
			throw FormulaError(lang_.Format("#GRADATION(Set, …) の進み方の数 ({0}) と曲線の数 ({1}) が違います", (int)modes.size(), (int)curves.size()));
		}
		const size_t segments = (std::max)(modes.size(), curves.size());
		auto easeAt = [&](size_t k) { return GradationEase{ (EaseMode)modes[(std::min)(k, modes.size() - 1)], (EaseCurve)curves[(std::min)(k, curves.size() - 1)] }; };
		gradation.Ease = easeAt(0);
		gradation.Eases.clear();
		for (size_t k = 0; segments > 1 && k < segments; ++k) { gradation.Eases.push_back(easeAt(k)); }
		gradation.OffsetSec = Evaluate(args.at(3));
		const double time = Evaluate(args.at(4));
		gradation.MotionTime = time;
		for (auto& ms : gradation.MotionSec) { ms = time; }
		// キーの時刻 (省くと等しい間隔): 掛ける秒数を 1 とした割合の並び a~b~c (0 から 1 まで、大きくなる順)
		gradation.KeyTimes.clear();
		if (args.size() > 5) {
			std::vector<double> times = GradationValues(args[5]);
			const bool ascending = std::is_sorted(times.begin(), times.end());
			if (times.size() < 2 || times.front() != 0 || times.back() != 1 || !ascending) {
				throw FormulaError(lang_.Tr("#GRADATION(Set, …) のキーの時刻は、0 から 1 までを大きくなる順に並べてください (例 0~0.25~1)"));
			}
			if (segments > 1 && times.size() != segments + 1) {
				throw FormulaError(lang_.Format("#GRADATION(Set, …) のキーの時刻の数 ({0}) が、進み方・曲線の数 ({1}) より 1 つ多くありません ({2} 個にしてください)", (int)times.size(), (int)segments, (int)segments + 1));
			}
			gradation.KeyTimes = std::move(times);
		}
	}
	if (args.at(0) == "Start" && gradation.Flag == GradationType::Set) {
		gradation.Flag = GradationType::Start;
		// 値が n 個なら n-1 区間に等分する
		for (int j = 0; j < (int)GradationParamType::Count; ++j) {
			CheckKeyCount(gradation, gradation.Param[j].size()); // (Set を書き直す前に書いた値も)
			if (gradation.Param[j].size() > 1) {
				gradation.MotionSec[j] /= gradation.Param[j].size() - 1;
			}
			else {
				gradation.MotionSec[j] = 0.001;
			}
		}
		gradationstartindex_ = (int)chart_.TMGNoteDatas.size();
		gradationlatestindex_ = gradationstartindex_;
		gradationActive_ = true; // (#VARIABLE(Write, v, a~b) の値の並びは End まで残す: 間の命令が v を使えば、同じに動かす)
		// 各パラメータを最初の値にしておく
		for (int j = 0; j < (int)GradationParamType::Count; ++j) {
			if (gradation.Param[j].size() > 0) {
				current_.*TMGNoteData::GradationTarget((GradationParamType)j) = gradation.Output(j, gradation.Param[j][0]);
			}
		}
	}
	if (args.at(0) == "End" && gradationstartindex_ >= 0 && gradationstartindex_ < (int)chart_.TMGNoteDatas.size()) {
		gradation.Flag = GradationType::End;
		// 各パラメータを最後の値にしておく
		// (一番新しい続きのもの。間の命令が足した値も入っている。複製しない)
		const int latest = gradationlatestindex_ >= gradationstartindex_ && gradationlatestindex_ < (int)chart_.TMGNoteDatas.size() ? gradationlatestindex_ : gradationstartindex_;
		const GradationData& started = chart_.TMGNoteDatas[(size_t)latest].Gradation;
		for (int j = 0; j < (int)GradationParamType::Count; ++j) {
			if (started.Param[j].size() > 0) {
				current_.*TMGNoteData::GradationTarget((GradationParamType)j) = started.Output(j, started.Param[j].back());
			}
		}
		gradationstartindex_ = -10000;
		gradationlatestindex_ = -1;
		gradationActive_ = false;
		scope_.ClearGradations(); // #VARIABLE(Write, v, a~b) の値の並びは、この GRADATION だけ
	}
}

// ------------------------------------------------------------
// ノーツ行
// ------------------------------------------------------------

// line は定数を置き換えた後の lineIndex 行目
void TmgChartParser::ReadNoteLine(const ChartSource& source, const std::string& line, int lineIndex, int endLine) {
	// 音符の数字も ',' も無い行 (空の行・コメントだけの行・空白だけの行) は、音符にも小節にもならないので、小節を始めない
	// (始めると、次の行からの先読みで #IF・#LOOP に当たり、小節の途中と見なしてしまう。GitHub Issue #1)
	if (line.find_first_of("0123456789,") == std::string::npos) { return; }
	noteSourceLine_ = lineIndex;
	// 小節の頭なら、小節末の ',' までにノーツ文字がいくつあるか先読みする
	// (BaseTaikoProject の「',' までためてから時刻を割り振る」のと同じ結果になる)
	// ',' が見つからない (コースの最後の小節に ',' が無い) ときも、先読みはこの 1 回だけにする
	// (次の行で先読みし直すと、同じノーツを数え直して間隔が行ごとに変わってしまう)
	if (!readbarflag_) {
		readbarflag_ = true;
		bool barEnd = false;
		for (int j = lineIndex; j < endLine; ++j) {
			const std::string_view ahead = source.Line(j);
			if (ahead.empty()) { continue; }
			if (ahead.find("#") != std::string_view::npos) {
				if (IsControlCommand(Text::TrimView(ahead))) {
					throw FormulaError(lang_.Tr("小節の途中に #IF・#ELSE・#LOOP などは書けません (小節の終わりの , の後ろに書いてください)"));
				}
				// (命令の行。括弧の中で改行した続きの行も命令の一部なので、その数字や , を小節のものに数えない)
				std::string command(ahead);
				j = JoinCommandLines(source, j, endLine, command);
				continue;
			}
			for (char c : ahead) {
				if (c >= '0' && c <= '9') {
					barlinenote_++;
				}
				if (c == ',') {
					barlinecount_[0]++;
					barEnd = true;
					break;
				}
			}
			if (barEnd) { break; }
		}
	}

	for (char c : line) {
		const bool isNote = c >= '0' && c <= '9';
		const bool isBarEnd = c == ',';
		// ノーツ文字と ',' 以外 (行頭の空白など) は読み飛ばす。
		// 空の小節は ',' で 1 小節分の空白として置く (前の空白をそれぞれ 1 小節と数えない)
		if (!(isNote || isBarEnd)) { continue; }
		const bool emptyBar = barlinenote_ == 0;

		if (isBarEnd && !emptyBar) {
			readbarflag_ = false;
			barlinenote_ = 0;
			break;
		}

		CommitNote(c, emptyBar);

		if (isBarEnd) {
			readbarflag_ = false;
			barlinenote_ = 0;
			break;
		}
	}
}

void TmgChartParser::CommitNote(char type, bool emptyBar) {
	const double barTime = 240. / current_.BPM * current_.Beat;
	const double noteTime = barTime / (barlinenote_ == 0 ? 1 : barlinenote_);
	const double step = !emptyBar ? noteTime : barTime;
	current_.RelaTime = step;

	// 新しい小節の 1 個目なら小節線を置く
	if (barlinecount_[0] != barlinecount_[1]) {
		barlinecount_[1] = barlinecount_[0];
		slotSpans_.Close(chart_.BarlineDatas.back());
		BarlineData barline;
		barline.AbsTime = current_.AbsTime;
		barline.SourceLine = noteSourceLine_;
		barline.FirstNote = (int)chart_.TMGNoteDatas.size();
		barline.Beat = current_.Beat;
		chart_.BarlineDatas.push_back(barline);
		current_.Barline = !nowbarlineoffflag_;
	}

	current_.Type = type;

	// 何も起きない空白は独立したノーツにせず、直前のノーツの間隔に足し込む
	const bool removeflag =
		!current_.Barline &&
		!current_.BpmChangeFlag &&
		current_.GOGOFlag == GOGOTime::Null &&
		current_.Type == '0' &&
		current_.JPOSFlag == 0 &&
		!current_.LyricChangeFlag &&
		current_.DelayTime == 0 &&
		!current_.BranchStart &&
		!current_.Section &&
		!current_.LevelHold &&
		current_.NoteSpawn.size() == 0 &&
		current_.Gradation.Flag == GradationType::Null &&
		!current_.HiSpeedChangeFlag;

	if (!removeflag) {
		// NOTESPAWN・GRADATION の配列は置いた直後に空に戻すので、複製せずに移す
		std::vector<NoteSpawnData> spawn = std::move(current_.NoteSpawn);
		GradationData gradation = std::move(current_.Gradation);
		chart_.TMGNoteDatas.push_back(current_);
		chart_.TMGNoteDatas.back().NoteSpawn = std::move(spawn);
		chart_.TMGNoteDatas.back().Gradation = std::move(gradation);
		if (gradationActive_ && chart_.TMGNoteDatas.back().Gradation.Flag == GradationType::Start) { gradationlatestindex_ = (int)chart_.TMGNoteDatas.size() - 1; }
	}
	else {
		LastNote().RelaTime += current_.RelaTime;
	}

	slotSpans_.Add(current_.AbsTime, current_.AbsTime + step);
	current_.AbsTime += step;
	if (chart_.BarlineDatas.size() > 1) { chart_.BarlineDatas.back().Length = current_.AbsTime - chart_.BarlineDatas.back().AbsTime; } // (今の小節の長さ。譜面エディター用)

	if (nowbranchstartflag_) {
		branchaddtime_ += current_.RelaTime * (current_.BPM > 0 ? 1 : -1);
	}

	// 1 回きりのフラグを下ろす
	current_.Barline = false;
	current_.NoteSpawn.clear();
	current_.GOGOFlag = GOGOTime::Null;
	current_.LyricChangeFlag = false;
	current_.BpmChangeFlag = false;
	current_.BranchStart = false;
	current_.Section = false;
	current_.LevelHold = false;
	current_.JPOSDefaultPosFlag = false;
	current_.JPOSFlag = 0;
	current_.JPOSMotionSec = 0;
	current_.JPOSMotionPx_x = 0;
	current_.Gradation = GradationData();
	current_.HiSpeedChangeFlag = false;

	// 置いたノーツへの後処理
	TMGNoteData& last = LastNote();
	if (!removeflag && !last.DummyFlag && (last.IsBranch == BranchType::Null || last.IsBranch == BranchType::Normal) && (last.Type >= '1' && last.Type <= '4')) {
		++noteCount_;
	}
	if (!removeflag && config_.RandomRate * 10000 > Random(999999)) {
		// ドンとカッを入れ替える
		last.Type = last.Type == '1' ? '2' : last.Type == '2' ? '1' : last.Type == '3' ? '4' : last.Type == '4' ? '3' : last.Type;
	}
	if (!removeflag) {
		last.Scroll *= config_.AddSCROLL;
	}
	if (!removeflag && config_.ConstantBPM != 0) {
		last.BPM = config_.ConstantBPM;
	}
	if (!removeflag && config_.ConstantSCROLL != 0) {
		last.Scroll = config_.ConstantSCROLL;
		last.Scrolli = 0;
	}

	// 連打・風船の始点と終点を結ぶ (演算子の優先順位は旧実装どおり)
	if ((!rollStartFlag_ && (current_.Type >= '5' && current_.Type <= '7')) || current_.Type == '9') {
		rollStartIndex_ = (int)chart_.TMGNoteDatas.size() - 1;
		rollStartFlag_ = !rollStartFlag_;
	}
	else if (rollStartFlag_ && current_.Type > '0' && current_.Type <= '9') {
		chart_.TMGNoteDatas[rollStartIndex_].RollEndIndex = (unsigned int)chart_.TMGNoteDatas.size() - 1;
		rollStartFlag_ = !rollStartFlag_;
	}
}

} // namespace tmg
