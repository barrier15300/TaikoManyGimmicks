#include "Chart/TmgChartParser.h"
#include "Chart/ChartParseCommon.h"
#include "Chart/ChartHeader.h"
#include "Util/Formula.h"
#include "Util/LegacyFormula.h"
#include "Util/Encoding.h"
#include "Util/NumberParse.h"
#include "Util/Text.h"

namespace tmg {

TmgChartParser::TmgChartParser(const ChartReadOptions& options, ChartData& chart, unsigned int seed, const Localization& lang)
	: lang_(lang), options_(options), chart_(chart), seed_(seed), random_(seed) {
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
	commands_.Add("#CURVE", &TmgChartParser::Curve);
	commands_.Add("#TEMPOSTART", &TmgChartParser::TempoStart);
	commands_.Add("#TEMPOEND", &TmgChartParser::TempoEnd);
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
	commands_.Add("#JPOSSTART", &TmgChartParser::JposStart);
	commands_.Add("#JPOSEND", &TmgChartParser::JposEnd);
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
	commands_.Add("#LAYERSTART", &TmgChartParser::LayerStart);
	commands_.Add("#LAYERAND", &TmgChartParser::LayerAnd);
	commands_.Add("#LAYEREND", &TmgChartParser::LayerEnd);
	commands_.Add("#CHANGESEVOL", &TmgChartParser::ChangeSeVolume);
	commands_.Add("#FORCEEND", &TmgChartParser::ForceEnd);
}

TMGNoteData TmgChartParser::NewNote() const {
	TMGNoteData note;
	// (譜面の値は譜面の px なので、スキンの寸法をエミュレート解像度の px に直す)
	note.BarlineSizeW = options_.Metrics.Barline.width / options_.Metrics.ChartScale();
	note.BarlineSizeH = options_.Metrics.Barline.height / options_.Metrics.ChartScale();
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

// 分岐の命令 (小節の途中には書けない)
bool IsBranchCommand(std::string_view line) {
	constexpr std::string_view commands[] = { "#BRANCHSTART", "#BRANCHEND", "#N", "#E", "#M" };
	return std::any_of(std::begin(commands), std::end(commands), [&](std::string_view name) { return ChartSyntax::IsCommand(line, name); });
}

// 命令の括弧の中 (最初の '(' から最後の ')' まで。無ければ空)
std::string InnerArguments(const std::string& line) {
	const size_t open = line.find('(');
	const size_t close = line.rfind(')');
	if (open == std::string::npos || close == std::string::npos || close <= open) { return {}; }
	return line.substr(open + 1, close - open - 1);
}

// (つなげるのは、同じファイルの中だけ。endLine: そのファイルで読んでよい行の終わり)
int JoinCommandLines(const ChartSource& source, int file, int first, int endLine, std::string& line) {
	const int last = ChartSyntax::CommandEndLine(line, first, endLine, [&](int i) { return source.FileLine(file, i); });
	for (int i = first + 1; i <= last; ++i) {
		line += ' ';
		line += Text::TrimView(source.FileLine(file, i));
	}
	return last;
}

// ヘッダーの行か ("TITLE:…" のように、英字で始まる名前の後ろに ':')
bool IsHeaderLine(std::string_view line, std::string_view& name) {
	const std::string_view s = Text::TrimView(line);
	if (s.empty() || !((s[0] >= 'A' && s[0] <= 'Z') || (s[0] >= 'a' && s[0] <= 'z'))) { return false; }
	size_t k = 0;
	while (k < s.size() && ((s[k] >= 'A' && s[k] <= 'Z') || (s[k] >= 'a' && s[k] <= 'z') || (s[k] >= '0' && s[k] <= '9') || s[k] == '_')) { ++k; }
	if (k >= s.size() || s[k] != ':') { return false; }
	name = s.substr(0, k);
	return true;
}

constexpr size_t kMaxIncludeDepth = 16;             // #INCLUDE の入れ子の深さ
constexpr long long kMaxIncludes = 1'000'000;       // #INCLUDE で取り込む回数 (全部で。#LOOP でくり返した分も)
constexpr size_t kMaxLayerDepth = 64;               // #LAYERSTART の入れ子の深さ
constexpr int kMaxTempoReads = 5;                   // #TEMPOSTART の区間の長さが決まるまで、読み直す回数

// 命令を書ける場所が違うときの例外 (引数の書き方ではないので、FormulaError と分けて知らせる)
class PlacementError : public std::logic_error {
public:
	using std::logic_error::logic_error;
};
} // namespace

ChartResult<void> TmgChartParser::Parse(ChartSource& source, const ChartInfo& info, const CourseInfo& course) {
	const ChartContent before = chart_;
	std::vector<double> lengths;
	for (int read = 1;; ++read) {
		TmgChartParser reader(options_, chart_, seed_, lang_);
		reader.progress_ = progress_;
		reader.notices_ = notices_;
		reader.tempoLengths_ = lengths;
		const ChartResult<void> result = reader.ReadCourse(source, info, course);
		if (!result || reader.TempoSettled()) { return result; }
		if (read == kMaxTempoReads) { // (#IF・#LOOP の数が、区間の中の NowValue.BPM で変わるなど)
			size_t k = 0;
			while (k + 1 < reader.tempoMeasured_.size() && k < lengths.size() && reader.tempoMeasured_[k].length == lengths[k]) { ++k; }
			const Position at = reader.tempoMeasured_.empty() ? Position() : reader.tempoMeasured_[k].start;
			return source.DiagnoseAt(ChartError::ParseError, at.file, at.line).Message(TrKey("#TEMPOSTART の区間の長さが決まりません (読み直すたびに変わります。区間の中の #IF・#LOOP に、NowValue.BPM を使っていませんか)"));
		}
		lengths.clear();
		for (const TempoLength& measured : reader.tempoMeasured_) { lengths.push_back(measured.length); }
		static_cast<ChartContent&>(chart_) = before;
	}
}

ChartResult<void> TmgChartParser::ReadCourse(ChartSource& source, const ChartInfo& info, const CourseInfo& course) {
	current_ = NewNote();
	pending_ = PendingEvents();
	chart_.TMGNoteDatas.push_back(NewNote()); // 先頭の番兵 (曲頭までの時間を持つ)
	chart_.BarlineDatas.push_back(BarlineData());
	source_ = &source;
	// (取り込むファイルの中の分も先に確保する: #INCLUDE を読むたびに配列を広げ直さないように)
	ChartParseCommon::ReserveNoteCapacity(chart_.TMGNoteDatas, chart_.BarlineDatas, source, course, IncludedEstimate(0, course.startLine + 1, course.endLine, 0));

	// ヘッダとコース情報
	ChartHeader::Apply(chart_, info, source);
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

	// コースの範囲 ("#START()" の次の行 ～ "#END()" の前の行) を上から読む。#INCLUDE の行に来たら、そのファイルを読む (Include)
	const long long totalLines = (long long)course.endLine - course.startLine - 1;
	source_ = &source;
	frames_.assign(1, Frame{ 0, course.startLine + 1, course.endLine });
	chart_.Includes.assign(1, IncludeSite());
	includeChecked_.assign((size_t)source.FileCount(), false);
	for (;;) {
		// (読み終えた取り込むファイルから戻る。譜面のファイルを読み終えたら終わり)
		while (frames_.size() > 1 && frames_.back().line >= frames_.back().end) { frames_.pop_back(); }
		if (frames_.back().line >= frames_.back().end) { break; }
		const int file = frames_.back().file, i = frames_.back().line;
		position_ = Position{ file, i, frames_.back().include };
		++readLines_;
		if (progress_ != nullptr && (readLines_ & 4095) == 0) {
			progress_->ReportParse((std::min)((long long)frames_.front().line - course.startLine - 1, totalLines), totalLines, (long long)chart_.TMGNoteDatas.size());
			if (progress_->Canceled()) { return ChartDiagnosis(ChartError::Canceled, ""); }
		}
		std::string& line = line_;
		line.assign(source.FileLine(file, i)); // 行ごとに文字列を作らず、同じ領域を使い回す
		// 字下げした命令 (行頭の空白の後ろが #) も、命令として読む (空白を残すと、知らない命令として黙って読み飛ばすことになる)
		if (const size_t first = line.find_first_not_of(" \t"); first != std::string::npos && first > 0 && line[first] == '#') { line.erase(0, first); }
		// 命令の括弧の中は改行してもよい (括弧が閉じるまで、同じファイルの後ろの行をつなげる)
		int last = i;
		if (line.find('#') != std::string::npos) { last = JoinCommandLines(source, file, i, frames_.back().end, line); }
		frames_.back().line = last + 1; // (次に読む行。#LOOPEND でくり返すとき・#INCLUDE のときは、読む場所が変わる)
		// #IF・#LOOP などは、読まない区間の中でも数える (入れ子の対応を取るため)
		if (line.starts_with("#") && IsControlCommand(line)) {
			try {
				SubstituteConstants(line);
				HandleControl(line);
			}
			catch (const std::exception& error) {
				const size_t nameEnd = (std::min)(line.find('('), line.size());
				return source.DiagnoseAt(ChartError::ParseError, file, i, nameEnd).Message(TrKey("{0} を読めません: {1}"), { line.substr(0, nameEnd), error.what() });
			}
			continue;
		}
		if (!ControlActive()) { continue; } // (選ばれなかった #IF の枝・0 回の #LOOP の中。#INCLUDE も読まない)
		// #INCLUDE: そのファイルを開いて、続きをそのファイルから読む (読み終えたら、この次の行へ戻る)
		if (ChartSource::IsIncludeLine(line)) {
			if (auto error = Include(line)) { return *error; }
			continue;
		}
		std::optional<CommandTable<TmgChartParser>::Match> command;
		try {
			SubstituteConstants(line);
			if (line.find('#') != std::string::npos) {
				command = commands_.Find(line);
				if (command) { (this->*(command->handler))(line); }
				else if (const std::string_view name = ChartSyntax::LineCommand(line); notices_ != nullptr && name.size() > 1) {
					notices_->Add(source.DiagnoseAt(ChartError::ParseError, file, i).Message(ChartParseCommon::UnknownCommandText, { std::string(name) }));
				}
				continue; // 知らない命令は無視する
			}
			ReadNoteLine(line);
		}
		catch (const PlacementError& error) {
			return source.DiagnoseAt(ChartError::ParseError, file, i, command->nameLength).Message(TrKey("{0} を読めません: {1}"), { line.substr(0, command->nameLength), error.what() });
		}
		catch (const FormulaError& error) {
			// 数式のエラーは、どの式で何が起きたか (範囲外の数・0 での割り算など) も伝える
			const std::string what = command ? lang_.Format("{0} の引数を読めません: {1}", line.substr(0, command->nameLength), error.what())
				: lang_.Format("ノーツを読めません: {0}", error.what());
			return source.DiagnoseAt(ChartError::ParseError, file, i, command ? command->nameLength : std::string::npos).Message(what);
		}
		catch (...) {
			if (command) {
				return source.DiagnoseAt(ChartError::ParseError, file, i, command->nameLength).Message(TrKey("{0} の引数を読めません"), { line.substr(0, command->nameLength) });
			}
			return source.DiagnoseAt(ChartError::ParseError, file, i).Message(TrKey("ノーツを読めません"));
		}
	}
	// 閉じていない #IF・#LOOP
	if (!control_.empty()) {
		const Control& open = control_.back();
		return source.DiagnoseAt(ChartError::ParseError, open.open.file, open.open.line).Message(open.kind == Control::Kind::If ? TrKey("#IF に対応する #IFEND がありません") : TrKey("#LOOP に対応する #LOOPEND がありません"));
	}
	// 閉じていない #LAYERSTART
	if (!layers_.empty()) {
		const Position& open = layers_.back().open;
		return source.DiagnoseAt(ChartError::ParseError, open.file, open.line).Message(TrKey("#LAYERSTART に対応する #LAYEREND がありません"));
	}
	// 閉じていない #TEMPOSTART・#JPOSSTART
	if (tempo_) { return source.DiagnoseAt(ChartError::ParseError, tempo_->start.file, tempo_->start.line).Message(TrKey("#TEMPOSTART に対応する #TEMPOEND がありません")); }
	if (jpos_) { return source.DiagnoseAt(ChartError::ParseError, jpos_->start.file, jpos_->start.line).Message(TrKey("#JPOSSTART に対応する #JPOSEND がありません")); }
	if (!TempoSettled()) { return {}; } // (区間の長さを測っただけ。Parse が読み直す)
	// 読んだファイル (IncludeSite::File の番号。譜面エディターが、ファイルの行と対応させる: Editor/ChartSourceMap)
	chart_.SourceFiles.clear();
	for (int f = 0; f < source.FileCount(); ++f) { chart_.SourceFiles.push_back(source.FilePath(f)); }
	if (progress_ != nullptr) {
		progress_->ReportParse(totalLines, totalLines, (long long)chart_.TMGNoteDatas.size());
		progress_->Begin(LoadProgress::Stage::Finishing);
	}
	if (std::optional<ChartDiagnosis> error = Finish()) { return *error; }
	chart_.ResetStates();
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
	const ChartDiagnosis at = source_->DiagnoseAt(ChartError::ParseError, position_.file, position_.line);
	chart_.LoadWarnings.push_back(lang_.Format("{0} の {1} 行目: {2}", Encoding::FromPath(Encoding::ToPath(at.path).filename()), at.line, text));
}

std::optional<ChartDiagnosis> TmgChartParser::Include(const std::string& line) {
	auto fail = [&](ChartError code, std::string message, std::vector<std::string> args = {}) {
		return source_->DiagnoseAt(code, position_.file, position_.line).Message(std::move(message), std::move(args));
	};
	const std::vector<std::string> args = ChartSyntax::Arguments(line);
	if (args.empty() || Text::Trim(args[0]).empty()) { return fail(ChartError::ParseError, TrKey("#INCLUDE に、取り込むファイルが書かれていません")); }
	std::string name;
	try {
		if (includesAhead_.empty()) { name = IncludeName(Text::Trim(args[0])); }
		else {
			name = std::move(includesAhead_.front());
			includesAhead_.pop_front();
		}
	}
	catch (const std::exception& error) {
		return fail(ChartError::ParseError, TrKey("#INCLUDE のファイル名を読めません: {0}"), { error.what() });
	}
	// (ファイルの最後の行の #INCLUDE も、入れ子に数える: 自分自身を取り込むファイルを、深さですぐに止めるため)
	if (frames_.size() > kMaxIncludeDepth) { return fail(ChartError::ParseError, TrKey("#INCLUDE の入れ子が深すぎます")); }
	if (++includeCount_ > kMaxIncludes) {
		return fail(ChartError::ParseError, TrKey("#INCLUDE で取り込む量が多すぎます (取り込むファイルが、また何度も取り込んでいませんか)"));
	}
	std::string included;
	const std::optional<int> file = source_->OpenInclude(position_.file, name, included);
	if (!file) { return fail(ChartError::ReadError, TrKey("{0} を開けません"), { included }); }
	if (auto error = CheckIncluded(*file)) { return error; }
	const auto [site, added] = includeSites_.try_emplace(IncludeSite{ position_.include, position_.line, *file }, (int)chart_.Includes.size());
	if (added) { chart_.Includes.push_back(site->first); }
	frames_.push_back(Frame{ *file, 0, source_->FileLineCount(*file), site->second });
	return std::nullopt;
}

std::optional<ChartDiagnosis> TmgChartParser::CheckIncluded(int file) {
	if ((size_t)file >= includeChecked_.size()) { includeChecked_.resize((size_t)file + 1, false); }
	if (includeChecked_[(size_t)file]) { return std::nullopt; }
	includeChecked_[(size_t)file] = true;
	// ヘッダー・#START()・#END() は譜面のファイルに書く (取り込むファイルには、譜面の中身 (音符・命令) だけ)
	const int count = source_->FileLineCount(file);
	for (int k = 0; k < count; ++k) {
		const std::string_view line = source_->FileLine(file, k);
		if (line.find('#') != std::string_view::npos) {
			const std::string_view command = Text::TrimView(line);
			if (source_->IsStart(command) || source_->IsEnd(command)) {
				return source_->DiagnoseAt(ChartError::ParseError, file, k).Message(TrKey("取り込むファイルには #START()・#END() を書けません (譜面のファイルに書いてください)"));
			}
			// (括弧の中で改行した命令の続きの行は、命令の一部: ヘッダーと見なさない)
			std::string joined(line);
			k = JoinCommandLines(*source_, file, k, count, joined);
			continue;
		}
		if (std::string_view name; IsHeaderLine(line, name)) {
			return source_->DiagnoseAt(ChartError::ParseError, file, k).Message(TrKey("取り込むファイルにはヘッダー ({0}) を書けません (譜面のファイルに書いてください)"), { std::string(name) });
		}
	}
	return std::nullopt;
}

ChartParseCommon::NoteEstimate TmgChartParser::IncludedEstimate(int file, int from, int to, size_t depth) {
	ChartParseCommon::NoteEstimate total;
	if (depth >= kMaxIncludeDepth) { return total; }
	for (int k = from; k < to && k < source_->FileLineCount(file); ++k) {
		if (!ChartSource::IsIncludeLine(source_->FileRawLine(file, k))) { continue; }
		const std::vector<std::string> args = ChartSyntax::Arguments(std::string(source_->FileLine(file, k)));
		if (args.empty() || args[0].find('{') != std::string::npos) { continue; }
		std::string included;
		const std::optional<int> opened = source_->OpenInclude(file, Text::Trim(args[0]), included);
		if (!opened) { continue; }
		if ((size_t)*opened >= includeEstimates_.size()) { includeEstimates_.resize((size_t)*opened + 1); }
		if (!includeEstimates_[(size_t)*opened]) {
			includeEstimates_[(size_t)*opened].emplace(); // (自分を取り込むファイルで、たどり続けないように: たどる間は 0)
			ChartParseCommon::NoteEstimate own;
			const int count = source_->FileLineCount(*opened);
			for (int line = 0; line < count; ++line) { own.Count(source_->FileLine(*opened, line)); }
			own.Add(IncludedEstimate(*opened, 0, count, depth + 1));
			includeEstimates_[(size_t)*opened] = own;
		}
		total.Add(*includeEstimates_[(size_t)*opened]);
	}
	return total;
}

std::string TmgChartParser::IncludeName(const std::string& text) {
	// {式} を計算した数にする (整数なら小数点なし)。例: #LOOP(4, i) の中の part{i + 1}.tmg → part1.tmg〜part4.tmg
	std::string name;
	for (size_t k = 0; k < text.size();) {
		if (text[k] != '{') {
			name += text[k++];
			continue;
		}
		const size_t close = text.find('}', k + 1);
		if (close == std::string::npos) { throw FormulaError(lang_.Tr("{ に対応する } がありません")); }
		std::string expression = text.substr(k + 1, close - k - 1);
		SubstituteConstants(expression);
		const double value = Evaluate(expression);
		if (!std::isfinite(value)) { throw FormulaError(lang_.Format("ファイル名の式の値が数になりません: {0}", expression)); }
		const double rounded = std::round(value);
		name += std::fabs(value - rounded) < 1e-9 && std::fabs(rounded) < 1e15 ? NumberParse::ToString((long long)rounded) : NumberParse::ToString(value);
		k = close + 1;
	}
	return name;
}

bool TmgChartParser::HandleControl(const std::string& line) {
	constexpr long long kMaxCount = 100'000;          // 1 つの #LOOP でくり返せる回数
	constexpr long long kMaxLoopLines = 50'000'000;   // くり返して読める行の数 (全部で)
	const std::string_view name = ControlName(line);
	const std::string argument = InnerArguments(line);
	const bool outer = ControlActive();
	if (name == "#IF") {
		Control c;
		c.kind = Control::Kind::If;
		c.open = position_;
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
		c.open = position_;
		c.resume = frames_; // (次に読む行は、この #LOOP の次の行)
		c.mark = readLines_;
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
		loopLines_ += readLines_ - c.mark;
		c.mark = readLines_;
		if (loopLines_ > kMaxLoopLines) { throw FormulaError(lang_.Format("#LOOP でくり返して読む行が多すぎます ({0} 行まで)", kMaxLoopLines)); }
		if (!c.name.empty()) { scope_.WriteVariable(c.name, (double)c.counter); }
		frames_ = c.resume; // (次は #LOOP の次の行から。取り込むファイルの中で始めた #LOOP なら、そのファイルへ戻る)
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
	if (scope_.HasNames() || expression.find("NowValue.") != std::string::npos) { return Compute(expression); }
	if (const auto known = values_.find(expression); known != values_.end()) { return known->second; }
	const double value = Compute(expression);
	constexpr size_t kMaxValues = 65536; // (Math.random の式は毎回違う文になるので、覚えすぎない)
	if (values_.size() >= kMaxValues) { values_.clear(); }
	values_.emplace(expression, value);
	return value;
}

double TmgChartParser::Compute(const std::string& expression) {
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
void StoreGradationUse(GradationData& gradation, GradationParamType param, FormulaScope::GradationUse&& use, double scale) {
	GradationTrack& track = gradation.TrackFor(param);
	track.values = std::move(use.values);
	track.formula = nullptr;
	if (use.formula || scale != 1) {
		auto formula = use.formula;
		track.formula = std::make_shared<const std::function<double(double)>>([formula, scale](double input) {
			return (formula ? (*formula)(input) : input) * scale;
		});
	}
}
} // namespace

void TmgChartParser::SetGradationParam(GradationParamType param, const std::string& text, double scale) {
	GradationData& gradation = pending_.gradation;
	gradation.TrackFor(param).formula = nullptr;
	if (text.find('~') == std::string::npos && scope_.HasDefinitions()) {
		if (auto use = scope_.GradationOf(text)) {
			StoreGradationUse(gradation, param, std::move(*use), scale);
			CheckKeyCount(gradation, gradation.Values(param).size());
			return;
		}
	}
	auto& values = gradation.TrackFor(param).values;
	values = GradationValues(text);
	for (auto& v : values) { v *= scale; }
	CheckKeyCount(gradation, values.size());
}

void TmgChartParser::CheckKeyCount(const KeyMotion& motion, size_t count, std::string_view command) const {
	// (値が 1 つなら変わらないので、数えない)
	const size_t wanted = motion.KeyCount();
	if (wanted == 0 || count < 2 || count == wanted) { return; }
	if (!motion.Eases.empty()) { throw FormulaError(lang_.Format("値の数 ({0}) が、{1} の進み方・曲線の数 ({2}) より 1 つ多くありません ({3} 個にしてください)", (int)count, command, (int)motion.Eases.size(), (int)wanted)); }
	throw FormulaError(lang_.Format("値の数 ({0}) が、{1} のキーの時刻の数 ({2}) と違います", (int)count, command, (int)motion.KeyTimes.size()));
}

std::shared_ptr<const BezierCurve> TmgChartParser::FindCurve(std::string_view name) const {
	const auto found = std::ranges::find(chart_.Curves, name, [](const auto& curve) -> std::string_view { return curve->Name(); });
	return found != chart_.Curves.end() ? *found : nullptr;
}

KeyMotion TmgChartParser::ReadKeyMotion(std::string_view command, const std::string& modeText, const std::string& curveText, const std::string* times) {
	// names の名前か番号 (無ければ -1)
	const auto indexIn = [](std::span<const char* const> names, const std::string& name) {
		for (int i = 0; i < (int)names.size(); ++i) {
			if (name == names[(size_t)i] || name == std::to_string(i)) { return i; }
		}
		return -1;
	};
	const auto unknown = [&](const std::string& name, const char* used, bool list) {
		if (command != kGradationSet || list) { throw FormulaError(lang_.Format("{0} の進み方・曲線に「{1}」はありません", command, name)); }
		// (今までも黙ってこう読んでいた。遊ぶときは止めず、譜面エディターにだけ出す)
		if (notices_ == nullptr || source_ == nullptr) { return; }
		notices_->Add(source_->DiagnoseAt(ChartError::ParseError, position_.file, position_.line).Message(TrKey("{0} の進み方・曲線に「{1}」はないので、{2} にしました"), { std::string(command), name, used }));
	};
	std::vector<EaseMode> modes;
	const std::vector<std::string> modeParts = Text::Split(modeText, '~');
	for (const std::string& part : modeParts) {
		const std::string name = Text::Trim(part);
		const int index = indexIn(Easing::ModeNames, name);
		if (index < 0) { unknown(name, Easing::ModeNames[0], modeParts.size() > 1); }
		modes.push_back((EaseMode)(std::max)(index, 0));
	}
	std::vector<GradationEase> curves; // (曲線だけ)
	const std::vector<std::string> curveParts = Text::Split(curveText, '~');
	for (const std::string& part : curveParts) {
		const std::string name = Text::Trim(part);
		const int index = indexIn(Easing::CurveNames, name);
		GradationEase ease;
		ease.curve = (EaseCurve)(std::max)(index, 0);
		if (index < 0) {
			ease.custom = FindCurve(name);
			if (!ease.custom) { unknown(name, Easing::CurveNames[0], curveParts.size() > 1); }
		}
		curves.push_back(std::move(ease));
	}
	// 1 つずつなら、どの区間も同じ。並び (In~Out~In) なら、値と値の間の区間ごと (片方だけ並びなら、もう片方はどの区間も同じ)
	if (modes.size() > 1 && curves.size() > 1 && modes.size() != curves.size()) {
		throw FormulaError(lang_.Format("{0} の進み方の数 ({1}) と曲線の数 ({2}) が違います", command, (int)modes.size(), (int)curves.size()));
	}
	const size_t segments = (std::max)(modes.size(), curves.size());
	const auto easeAt = [&](size_t k) {
		GradationEase ease = k < curves.size() ? curves[k] : curves.empty() ? GradationEase() : curves.back();
		ease.mode = k < modes.size() ? modes[k] : modes.empty() ? EaseMode::In : modes.back();
		return ease;
	};
	KeyMotion motion;
	motion.Ease = easeAt(0);
	for (size_t k = 0; segments > 1 && k < segments; ++k) { motion.Eases.push_back(easeAt(k)); }
	// キーの時刻 (省くと等しい間隔): 全体を 1 とした割合の並び a~b~c (0 から 1 まで、大きくなる順)
	if (times != nullptr) {
		motion.KeyTimes = GradationValues(*times);
		if (motion.KeyTimes.size() < 2 || motion.KeyTimes.front() != 0 || motion.KeyTimes.back() != 1 || !std::ranges::is_sorted(motion.KeyTimes)) {
			throw FormulaError(lang_.Format("{0} のキーの時刻は、0 から 1 までを大きくなる順に並べてください (例 0~0.25~1)", command));
		}
		if (segments > 1 && motion.KeyTimes.size() != segments + 1) {
			throw FormulaError(lang_.Format("{0} のキーの時刻の数 ({1}) が、進み方・曲線の数 ({2}) より 1 つ多くありません ({3} 個にしてください)", command, (int)motion.KeyTimes.size(), (int)segments, (int)segments + 1));
		}
	}
	return motion;
}

void TmgChartParser::Assign(GradationParamType param, const std::string& text, double scale) {
	if (GradateInSection(param, text, scale)) { return; }
	current_.*TMGNoteData::GradationTarget(param) = Evaluate(text) * scale;
}

bool TmgChartParser::GradateInSection(GradationParamType param, const std::string& text, double scale) {
	if (!gradation_.active || text.find('~') != std::string::npos || !scope_.HasDefinitions()) { return false; }
	auto use = scope_.GradationOf(text);
	if (!use || use->values.size() < 2) { return false; }
	GradationData& gradation = pending_.gradation;
	if (gradation.Flag != GradationType::Start) {
		// 今の GRADATION を写した続きを、次に置く音符から始める (変わり始める時刻は同じ。ほかの値も同じに動く)
		GradationData next = ContinuedGradation();
		if (next.Flag != GradationType::Start) { return false; }
		gradation = std::move(next);
	}
	CheckKeyCount(gradation, use->values.size());
	StoreGradationUse(gradation, param, std::move(*use), scale);
	const GradationTrack& track = gradation.TrackFor(param);
	current_.*TMGNoteData::GradationTarget(param) = track.Output(track.values.front());
	return true;
}

GradationData TmgChartParser::ContinuedGradation() const {
	if (gradation_.latest < 0 || gradation_.latest >= (int)chart_.TMGNoteDatas.size()) { return {}; }
	const TMGNoteData& from = chart_.TMGNoteDatas[(size_t)gradation_.latest];
	const GradationData* gradation = chart_.GradationOf(from);
	if (gradation == nullptr) { return {}; }
	GradationData next = *gradation;
	next.OffsetSec = gradation->OffsetSec + (current_.AbsTime - from.AbsTime);
	return next;
}

std::vector<double> TmgChartParser::GradationValues(const std::string& text) {
	std::vector<double> result;
	for (const auto& part : Text::Split(text, '~')) {
		result.push_back(Evaluate(Text::Trim(part)));
	}
	return result;
}

// 設定のスクロールの倍率 (AddSCROLL)・固定 (ConstantSCROLL)。音符にも GRADATION の値にも掛ける。
// (読みながら掛けると、GRADATION の終わりの値や続きを、置いた音符から写すときに 2 重に掛かるので、最後に)
void TmgChartParser::ApplyScrollSettings() {
	using P = GradationParamType;
	const double add = options_.AddSCROLL, constant = options_.ConstantSCROLL;
	if (add == 1 && constant == 0) { return; }
	for (TMGNoteData& note : chart_.TMGNoteDatas) {
		note.Scroll *= add;
		note.Scrolli *= add;
		note.ScrollRadius *= add; // (極座標は、半径だけに掛ければ向きは変わらない)
		if (constant != 0) {
			note.Scroll = constant;
			note.Scrolli = 0;
			note.ScrollPolarFlag = false;
		}
	}
	for (GradationData& gradation : chart_.Gradations) {
		for (GradationTrack& track : gradation.Tracks) {
			const bool speed = track.param == P::Scroll || track.param == P::Scrolli || track.param == P::ScrollRadius;
			if (!speed && track.param != P::ScrollDivValue && track.param != P::ScrollTheta) { continue; }
			track.fixed = constant != 0;
			if (!speed || add == 1) { continue; }
			if (track.formula) {
				track.formula = std::make_shared<const std::function<double(double)>>([formula = track.formula, add](double input) { return (*formula)(input) * add; });
			}
			else {
				for (double& value : track.values) { value *= add; }
			}
		}
	}
}

std::optional<ChartDiagnosis> TmgChartParser::Finish() {
	// 最後の音符の後 (#END() の前) に書いた #CHANGESEVOL・#FORCEEND・区間の終わりは、譜面の終わり (最後の小節の後) に置く空白の音符に付ける
	if (pending_.seVolume || pending_.forceEnd || RegionsWaiting()) { PlaceBlank('0'); }
	if (std::optional<ChartDiagnosis> error = CheckJposOverlap()) { return error; }
	if (options_.ConstantBPM != 0) {
		for (TempoRegion& region : chart_.TempoRegions) { region.Flows = false; }
	}
	ApplyScrollSettings();
	// (音量は「過ぎたもののうち、並びでいちばん後ろのもの」が効くので、重ねた譜面では時刻の順に並べる。ChartData::SeVolumeAt)
	if (layered_) {
		std::stable_sort(chart_.SeVolumeChanges.begin(), chart_.SeVolumeChanges.end(), [this](const SeVolumeChangeData& a, const SeVolumeChangeData& b) {
			return chart_.TMGNoteDatas[(size_t)a.Note].AbsTime < chart_.TMGNoteDatas[(size_t)b.Note].AbsTime;
		});
	}
	slotSpans_.Close(chart_.BarlineDatas.back());
	ChartParseCommon::AssignBalloonCounts(chart_.TMGNoteDatas, balloon_);

	chart_.SetFirstTempo();
	ChartParseCommon::ApplyScoring(chart_, noteCount_, branchstartfindflag_);
	return std::nullopt;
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

} // namespace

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
	auto replaceAll = [&line](std::string_view key, auto value) {
		const size_t length = key.size();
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
	const SkinLane& lane = options_.Metrics.Lane;
	const double scale = options_.Metrics.ChartScale(); // (スキンの寸法を、譜面の px (エミュレート解像度の px) に直す)

	auto valueOf = [&](Substitute kind) -> double {
		switch (kind) {
		case Substitute::FieldWidth: return lane.width / scale;
		case Substitute::Pi: return std::numbers::pi;
		case Substitute::Random: return (double)Random(INT32_MAX);
		case Substitute::CenterX: return ((options_.Metrics.ScreenX / 2.0) - (lane.Left() + lane.judge)) / scale;
		case Substitute::CenterY: return ((options_.Metrics.ScreenY / 2.0) - lane.y) / scale;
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
	chart_.BlankTime += options_.SongBlankTimeSec;
	current_.AbsTime += offset_ + chart_.BlankTime + options_.SongOffsetSec;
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
			CheckKeyCount(pending_.gradation, values.size());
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
	CheckOutsideTempo();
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
		if (tempo_) { CheckTempoBeat(); }
	}
}

void TmgChartParser::Delay(const std::string& line) {
	const auto args = ChartSyntax::Arguments(line);
	if (args.size() != 1) { return; }
	const double seconds = Evaluate(args[0]);
	current_.AbsTime += seconds;
	LastNote().DelayTime += seconds;
	// BPM が少しずつ変わる区間の中 (区間の終わりの音符の前まで) なら、そこで止まる
	// (区間の最初の音符の前なら、前の音符の BPM で流れる: #BPMCHANGE の後の #DELAY と同じ)
	OpenTempo* tempo = tempoEnding_ ? &*tempoEnding_ : tempo_ ? &*tempo_ : nullptr;
	if (tempo == nullptr || seconds == 0) { return; }
	TempoRegion& region = chart_.TempoRegions[(size_t)tempo->region];
	if (region.Travels.empty()) { return; }
	region.Pauses.push_back({ tempo->position, seconds });
	tempo->paused += seconds * tempo->Bpm() / 240;
}

void TmgChartParser::HiSpeed(const std::string& line) {
	current_.HiSpeedChangeFlag = true;
	const auto args = ChartSyntax::Arguments(line);
	if (args.size() == 1) {
		current_.HiSpeed = Evaluate(args[0]); // (0 なら止まる。位置は速さで割らずに求めるので、0 でもそのまま使える。PlayField::NoteOffsets)
	}
}

void TmgChartParser::CheckCurveName(const std::string& name, const Localization& lang) {
	FormulaScope::CheckName(name, lang);
	if (std::ranges::any_of(Easing::CurveNames, [&](const char* known) { return Text::EqualsIgnoreCase(name, known); })) {
		throw FormulaError(lang.Format("名前「{0}」は、初めからある曲線の名前なので使えません", name));
	}
}

void TmgChartParser::Curve(const std::string& line) {
	const auto args = ChartSyntax::Arguments(line);
	const int operation = args.size() < 2 ? -1 : Operation(args[0], { { "Undef", 0 }, { "Define", 1 } });
	if (operation < 0) { throw FormulaError(lang_.Tr("#CURVE は (Define, 名前, x1, y1, x2, y2, …) か (Undef, 名前) と書いてください")); }
	const std::string name = Text::Trim(args[1]);
	if (operation == 0) {
		if (std::erase_if(chart_.Curves, [&](const auto& curve) { return curve->Name() == name; }) == 0) { throw FormulaError(lang_.Format("曲線「{0}」は作られていません", name)); }
		return;
	}
	CheckCurveName(name, lang_);
	std::vector<double> values;
	for (size_t i = 2; i < args.size(); ++i) { values.push_back(Evaluate(Text::Trim(args[i]))); }
	std::vector<BezierCurve::Point> points;
	for (size_t i = 0; i + 1 < values.size(); i += 2) { points.push_back({ values[i], values[i + 1] }); }
	switch (values.size() % 2 != 0 ? BezierCurve::Problem::Count : BezierCurve::Check(points)) {
	case BezierCurve::Problem::None: break;
	case BezierCurve::Problem::Count:
		throw FormulaError(lang_.Format("#CURVE の点の数が合いません (数は {0} 個。4 個か、区間を足すごとに 6 個ずつ増やしてください: x1, y1, x2, y2[, x, y, x1, y1, x2, y2]…)", (int)values.size()));
	case BezierCurve::Problem::NotFinite: throw FormulaError(lang_.Tr("#CURVE の点に、数にならない値があります"));
	case BezierCurve::Problem::Order: throw FormulaError(lang_.Tr("#CURVE の x は 0〜1 で、通る点は左から順に、曲げる点は両側の通る点の間に置いてください"));
	}
	auto curve = std::make_shared<const BezierCurve>(name, points);
	if (const auto known = FindCurve(name)) {
		// (同じ形なら、何もしない: 曲線をまとめたファイルを、何度取り込んでもよいように)
		if (std::ranges::equal(known->Points(), curve->Points())) { return; }
		throw FormulaError(lang_.Format("「{0}」という名前の曲線がもうあります (作り直すには、先に #CURVE(Undef, {0}))", name));
	}
	chart_.Curves.push_back(std::move(curve));
}

// ------------------------------------------------------------
// 命令: BPM が少しずつ変わる区間
// ------------------------------------------------------------

void TmgChartParser::CheckOutsideTempo() const {
	if (tempo_) { throw PlacementError(lang_.Tr("#TEMPOSTART〜#TEMPOEND の間には書けません")); }
}

void TmgChartParser::CheckTempoBeat() const {
	if (current_.Beat < 0) { throw PlacementError(lang_.Tr("#TEMPOSTART〜#TEMPOEND の間では、拍子を負にできません")); }
}

void TmgChartParser::TempoStart(const std::string& line) {
	constexpr std::string_view command = "#TEMPOSTART";
	if (tempo_) { throw PlacementError(lang_.Tr("前の #TEMPOSTART が、#TEMPOEND で閉じていません")); }
	const auto args = ChartSyntax::Arguments(line);
	if (args.size() < 3 || args.size() > 4) { throw FormulaError(lang_.Tr("#TEMPOSTART は (進み方, 曲線, BPM の並び[, キーの時刻]) と書いてください (例 In, Linear, 120~60)")); }
	KeyMotion motion = ReadKeyMotion(command, args[0], args[1], args.size() > 3 ? &args[3] : nullptr);
	std::vector<double> values = GradationValues(args[2]);
	if (values.size() < 2) { throw FormulaError(lang_.Tr("#TEMPOSTART の BPM は、120~60 のように 2 つ以上並べてください")); }
	CheckKeyCount(motion, values.size(), command);
	const auto unusable = [this] { return FormulaError(lang_.Tr("#TEMPOSTART の BPM は、区間の間ずっと 0 より大きくなるようにしてください (曲線の行き過ぎにも気を付けてください)")); };
	if (!std::ranges::all_of(values, [](double bpm) { return bpm > 0 && std::isfinite(bpm); })) { throw unusable(); }
	CheckTempoBeat();

	OpenTempo open;
	open.region = (int)chart_.TempoRegions.size();
	open.start = position_;
	if (const size_t index = tempoMeasured_.size(); index < tempoLengths_.size()) {
		// (#LOOP などで同じ区間がくり返すときは、前に作ったものを使う)
		constexpr size_t kRecent = 16;
		for (size_t back = 1; back <= (std::min)(kRecent, chart_.TempoRegions.size()) && !open.curve; ++back) {
			const auto& recent = chart_.TempoRegions[chart_.TempoRegions.size() - back].Curve;
			if (recent && recent->Same(motion, values, tempoLengths_[index])) { open.curve = recent; }
		}
		if (!open.curve) { open.curve = std::make_shared<const TempoCurve>(std::move(motion), values, tempoLengths_[index]); }
		if (!open.curve->Usable()) { throw unusable(); }
	}
	open.values = std::move(values);
	TempoRegion& region = chart_.TempoRegions.emplace_back();
	region.Curve = open.curve;
	tempo_ = std::move(open);
	current_.BPM = tempo_->Bpm();
	current_.BpmChangeFlag = true; // (次の音符が、区間の始め)
}

void TmgChartParser::TempoEnd(const std::string&) {
	if (!tempo_) { throw PlacementError(lang_.Tr("前に、対応する #TEMPOSTART がありません")); }
	if (!(tempo_->position > 0)) { throw PlacementError(lang_.Tr("#TEMPOSTART との間に、長さのある小節がありません")); }
	tempoMeasured_.push_back({ tempo_->start, tempo_->position });
	current_.BPM = tempo_->values.back();
	current_.BpmChangeFlag = true; // (次の音符が、区間の終わり)
	tempoEnding_ = std::exchange(tempo_, std::nullopt);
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
	CheckOutsideTempo();
	CheckBranchLayer();
	if (nowbranchstartflag_ && branchcount_ > 0) { LeaveBranch(); } // (#BRANCHEND() を書かずに、次の分岐を始めた)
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
	item.AbsTime = barlineTime_ - 0.150; // 分岐する小節の 150ms 前に判定
	item.StartTime = current_.AbsTime;
	chart_.BranchDatas.push_back(item);
	nowbranchstartflag_ = true;
	branchLayer_ = layers_.size();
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
	CheckOutsideTempo();
	CheckBranchLayer();
	if (branchcount_ == 0) { current_.BranchStart = true; }
	else { LeaveBranch(); }
	nowbranchstartflag_ = false;
	branchaddtime_ = 0;
	branchcount_ = 0;
}

// #N() / #E() / #M() : 分岐開始時点の状態に戻してから、その分岐のノーツを読み始める
void TmgChartParser::EnterBranch(BranchType branch) {
	CheckOutsideTempo();
	CheckBranchLayer();
	const bool first = branchcount_ == 0;
	if (first) {
		// (次の音符を待っている #GRADATION・#NOTESPAWN・区間の始めと終わりは、どの段の音符にも付けられるように、分岐の外に置いておく)
		const GradationType waiting = pending_.gradation.Flag;
		if (!pending_.spawns.empty() || waiting == GradationType::Start || waiting == GradationType::End || RegionsWaiting()) { PlaceWaitingEvents(); }
		branchBase_.note = current_;
		branchBase_.pending = pending_;
		branchBase_.barlineOff = nowbarlineoffflag_;
		branchBase_.gradation = gradation_;
		branchBase_.gradations = scope_.Gradations();
		branchBase_.spawn = spawn_;
		branchBase_.firstNote = (int)chart_.TMGNoteDatas.size();
	}
	else {
		PlaceWaitingEvents(); // (段の最後の音符の後に書いた命令は、その段のもの)
		LastNote().RelaTime += -branchaddtime_;
		current_ = branchBase_.note;
		pending_ = branchBase_.pending;
		nowbarlineoffflag_ = branchBase_.barlineOff;
		gradation_ = branchBase_.gradation;
		scope_.RestoreGradations(branchBase_.gradations);
		spawn_ = branchBase_.spawn;
		ForgetLaneEffects();
	}
	current_.IsBranch = branch;
	current_.BranchBlock = (int)chart_.BranchBlocks.size();
	chart_.BranchBlocks.push_back({ (int)chart_.BranchDatas.size() - 1, branch });
	branchaddtime_ = 0;
	++branchcount_;
	if (first) { current_.BranchStart = true; }
	else if (FlowHeadNeeded()) { PlaceFlowHead(); }
}

// 段の終わり (最後の段の後): 分岐の外の音符に戻る。状態は最後の段から続く
void TmgChartParser::LeaveBranch() {
	PlaceWaitingEvents(); // (段の最後の音符の後に書いた命令は、その段のもの)
	current_.IsBranch = BranchType::Null;
	current_.BranchBlock = -1;
	ForgetLaneEffects();
	if (FlowHeadNeeded()) { PlaceFlowHead(); }
}

// 分岐の中で段を移る: 段の中に付いている #GRADATION・#NOTESPAWN は、その段が流れているときしか働かない。
// 今の状態が前の段に付けたものと同じでも、移った先の音符に付け直す (FlowHeadNeeded) ように、付けていないことにする
void TmgChartParser::ForgetLaneEffects() {
	if (gradation_.active && gradation_.latest >= branchBase_.firstNote) { openGradation_ = -1; }
	if (lastSpawnNote_ >= branchBase_.firstNote && spawn_ == placedSpawn_) { placedSpawn_ = SpawnEffect(); }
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
	pending_.jposScroll = (int)chart_.JposScrolls.size();
	chart_.JposScrolls.push_back({ -1, position_.file, position_.include, position_.line });
	const auto args = ChartSyntax::Arguments(line);
	if (args.size() == 2 || args.size() == 3) {
		current_.JPOSDefaultPosFlag = false; // (同じ音符に 2 つ書けば、後のもの)
		current_.JPOSMotionSec = Evaluate(args[0]);
		if (args[1] == "Default") { current_.JPOSDefaultPosFlag = true; }
		else { current_.JPOSMotionPx_x = Evaluate(args[1]); }
		current_.JPOSMotionPx_y = 0; // (y を書かなければ、縦には動かさない)
	}
	if (args.size() == 3) {
		if (args[2] == "Default") { current_.JPOSDefaultPosFlag = true; }
		else { current_.JPOSMotionPx_y = Evaluate(args[2]); }
	}
}

// 判定枠の位置の並び "a~b~c" (1 つだけなら 0~a)。Default は元の位置。動かさない (0 だけ) なら空
std::vector<JposRegion::Key> TmgChartParser::JposKeys(const std::string& text) {
	std::vector<JposRegion::Key> keys;
	for (const std::string& part : Text::Split(text, '~')) {
		const std::string value = Text::Trim(part);
		if (value == "Default") { keys.push_back({ 0, true }); }
		else { keys.push_back({ Evaluate(value), false }); }
	}
	if (keys.size() == 1) {
		if (keys.front() == JposRegion::Key()) { return {}; }
		keys.insert(keys.begin(), JposRegion::Key());
	}
	return keys;
}

void TmgChartParser::JposStart(const std::string& line) {
	constexpr std::string_view command = "#JPOSSTART";
	if (jpos_) { throw PlacementError(lang_.Tr("前の #JPOSSTART が、#JPOSEND で閉じていません")); }
	const auto args = ChartSyntax::Arguments(line);
	if (args.size() < 3 || args.size() > 5) { throw FormulaError(lang_.Tr("#JPOSSTART は (進み方, 曲線, x の並び[, y の並び[, キーの時刻]]) と書いてください (例 InOut, Sine, 0~200)")); }
	JposRegion region;
	region.Motion = ReadKeyMotion(command, args[0], args[1], args.size() > 4 ? &args[4] : nullptr);
	region.X = JposKeys(args[2]);
	if (args.size() > 3) { region.Y = JposKeys(args[3]); }
	CheckKeyCount(region.Motion, region.X.size(), command);
	CheckKeyCount(region.Motion, region.Y.size(), command);
	OpenJpos open;
	open.region = (int)chart_.JposRegions.size();
	open.branchBlock = current_.BranchBlock;
	open.layerRange = LayerRangeNow();
	open.start = position_;
	jpos_ = open;
	jposStartLines_.push_back(position_);
	chart_.JposRegions.push_back(std::move(region));
	pending_.jposStarts.push_back(open.region);
}

void TmgChartParser::JposEnd(const std::string&) {
	if (!jpos_) { throw PlacementError(lang_.Tr("前に、対応する #JPOSSTART がありません")); }
	if (jpos_->branchBlock != current_.BranchBlock || jpos_->layerRange != LayerRangeNow()) {
		throw PlacementError(lang_.Tr("#JPOSSTART と #JPOSEND は、同じ段・同じ重ねる範囲の中に書いてください"));
	}
	pending_.jposEnds.push_back(jpos_->region);
	jpos_.reset();
}

bool TmgChartParser::RegionsWaiting() const { return tempoEnding_ || !pending_.jposStarts.empty() || !pending_.jposEnds.empty(); }

void TmgChartParser::AttachRegions(int note) {
	if (tempoEnding_) {
		chart_.TempoRegions[(size_t)tempoEnding_->region].Travels.push_back(tempoEnding_->position + tempoEnding_->paused);
		tempoEnding_.reset();
	}
	if (tempo_) {
		TempoRegion& region = chart_.TempoRegions[(size_t)tempo_->region];
		if (region.Travels.empty()) { region.First = note; }
		region.Travels.push_back(tempo_->position + tempo_->paused);
	}
	for (const int region : pending_.jposStarts) { chart_.JposRegions[(size_t)region].First = note; }
	for (const int region : pending_.jposEnds) { chart_.JposRegions[(size_t)region].Last = note; }
	pending_.jposStarts.clear();
	pending_.jposEnds.clear();
	if (current_.JPOSFlag != 0) {
		JposScrollSource source = chart_.JposScrolls[(size_t)pending_.jposScroll];
		if (source.Note >= 0) { // (#BRANCHSTART と最初の段の間に書いたもの: どの段の音符にも付く)
			source.Note = note;
			chart_.JposScrolls.push_back(source);
		}
		else { chart_.JposScrolls[(size_t)pending_.jposScroll].Note = note; } // (同じ音符に 2 つ書けば、後のもの)
	}
}

std::optional<ChartDiagnosis> TmgChartParser::CheckJposOverlap() {
	if (chart_.JposRegions.empty() && notices_ == nullptr) { return std::nullopt; }
	constexpr double kSame = 1e-6; // (丸めの差)
	class Move {
	public:
		double start = 0, end = 0;
		int note = 0;
		bool region = false;
		Position line;
	};
	std::vector<Move> moves;
	const auto& notes = chart_.TMGNoteDatas;
	const auto diagnose = [&](const Move& at, std::string message) { return source_->DiagnoseAt(ChartError::ParseError, at.line.file, at.line.line).Message(std::move(message)); };
	for (const JposScrollSource& scroll : chart_.JposScrolls) {
		if (scroll.Note < 0) { continue; }
		const TMGNoteData& note = notes[(size_t)scroll.Note];
		moves.push_back({ note.AbsTime, note.AbsTime + note.JPOSMotionSec, scroll.Note, false, Position{ scroll.File, scroll.Line, scroll.Include } });
	}
	for (size_t k = 0; k < chart_.JposRegions.size(); ++k) {
		const JposRegion& region = chart_.JposRegions[k];
		moves.push_back({ notes[(size_t)region.First].AbsTime, notes[(size_t)region.Last].AbsTime, region.First, true, jposStartLines_[k] });
		if (moves.back().end < moves.back().start - kSame) { return diagnose(moves.back(), TrKey("#JPOSEND の時刻が、#JPOSSTART より前です (間の #DELAY で、時刻が戻っています)")); }
	}
	std::ranges::stable_sort(moves, {}, &Move::start);
	// 同じ #BRANCHSTART の別の段なら、同時には流れない
	const auto together = [&](const Move& a, const Move& b) {
		const int blockA = notes[(size_t)a.note].BranchBlock, blockB = notes[(size_t)b.note].BranchBlock;
		return blockA < 0 || blockB < 0 || blockA == blockB || chart_.BranchBlocks[(size_t)blockA].group != chart_.BranchBlocks[(size_t)blockB].group;
	};
	std::vector<Move> open; // まだ終わっていない動き
	for (const Move& move : moves) {
		std::erase_if(open, [&](const Move& before) { return before.end <= move.start + kSame; });
		for (const Move& before : open) {
			if (!together(before, move) || (move.start - before.start <= kSame && move.end - move.start <= kSame)) { continue; } // (動き始めと同時に跳ぶのは、重ならない)
			const Move& at = before.region && !move.region ? before : move;
			if (at.region) { return diagnose(at, TrKey("#JPOSSTART〜#JPOSEND の間に、ほかの判定枠の動き (#JPOSSTART・#JPOSSCROLL) が重なっています")); }
			if (notices_ != nullptr) { notices_->Add(diagnose(at, TrKey("前の #JPOSSCROLL が終わる前に始まるので、2 つの動きが足されます (#JPOSSTART・#JPOSEND なら、重なりません)"))); }
		}
		open.push_back(move);
	}
	return std::nullopt;
}

void TmgChartParser::Lyric(const std::string& line) {
	current_.LyricChangeFlag = true;
	current_.LyricIndex = chart_.AddLyric(ChartSyntax::WholeArgument(line)); // (コンマも歌詞のうち)
}

void TmgChartParser::ChangeSeVolume(const std::string& line) {
	pending_.seVolume = Evaluate(ChartSyntax::Arguments(line).at(0));
}

void TmgChartParser::ForceEnd(const std::string&) {
	pending_.forceEnd = true;
}

void TmgChartParser::AttachSoundEvents(int note) {
	if (pending_.seVolume) {
		SeVolumeChangeData change;
		change.Note = note;
		change.Volume = *pending_.seVolume;
		chart_.SeVolumeChanges.push_back(change);
	}
	if (pending_.forceEnd) { chart_.ForceEndNotes.push_back(note); }
	pending_.seVolume.reset();
	pending_.forceEnd = false;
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
		pending_.spawns.clear(); // (同じ音符に先に書いた Spawn・Vanish もやめる)
	}
	if (args.at(0) == "Spawn" || args.at(0) == "1") {
		item.Type = NoteSpawnType::Spawn;
		item.Sec = Evaluate(args.at(1));
	}
	if (args.at(0) == "Vanish" || args.at(0) == "2") {
		item.Type = NoteSpawnType::Vanish;
		item.Sec = Evaluate(args.at(1));
	}
	// 初めに出ているかは、同じ音符に書いた中の、最初の Spawn・Vanish で決まる。
	// その前の Init は、前の音符からの Spawn・Vanish をここで止めるもの (NoteTimeline::ApplyNoteSpawn) なので、消さずに並べておく
	auto& spawns = pending_.spawns;
	if (std::all_of(spawns.begin(), spawns.end(), [](const NoteSpawnData& spawn) { return spawn.Type == NoteSpawnType::Init; })) {
		if (item.Type == NoteSpawnType::Spawn) { current_.DisplayFlag = false; }
		if (item.Type == NoteSpawnType::Vanish) { current_.DisplayFlag = true; }
	}
	spawns.push_back(item);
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
	const double defaultW = options_.Metrics.Barline.width / options_.Metrics.ChartScale();
	const double defaultH = options_.Metrics.Barline.height / options_.Metrics.ChartScale();
	if (!IsGradationSet()) {
		current_.BarlineSizeW = Evaluate(args[0]);
		current_.BarlineSizeH = Evaluate(args[1]);
		if (Evaluate(args[0]) < 0) { current_.BarlineSizeW = defaultW; }
		if (Evaluate(args[1]) < 0) { current_.BarlineSizeH = defaultH; }
		return;
	}
	SetGradationParam(GradationParamType::BarlineSizeW, args[0]);
	SetGradationParam(GradationParamType::BarlineSizeH, args[1]);
	// (GRADATION で動く変数を使う式のときは、値の並びは変数の値の並び (式に入れる値) なので、置き換えない)
	const auto useDefault = [&](GradationParamType type, double value) {
		GradationTrack& track = pending_.gradation.TrackFor(type);
		if (track.formula) { return; }
		for (auto& v : track.values) { if (v < 0) { v = value; } }
	};
	useDefault(GradationParamType::BarlineSizeW, defaultW);
	useDefault(GradationParamType::BarlineSizeH, defaultH);
}

// 雛形を初期状態に戻す (時刻・譜面分岐の段と、次の音符で 1 度だけ起こること (ゴーゴー・判定枠の移動など) は残す。BPM はヘッダーの値)
void TmgChartParser::ResetCommand(const std::string&) {
	const TMGNoteData before = current_;
	current_ = NewNote();
	current_.AbsTime = before.AbsTime;
	current_.BPM = tempo_ ? before.BPM : headerBpm_; // (BPM が少しずつ変わる区間の中では、区間が決める)
	current_.IsBranch = before.IsBranch;
	current_.BranchBlock = before.BranchBlock;
	current_.BranchStart = before.BranchStart;
	current_.Section = before.Section;
	current_.LevelHold = before.LevelHold;
	current_.GOGOFlag = before.GOGOFlag;
	current_.JPOSFlag = before.JPOSFlag;
	current_.JPOSDefaultPosFlag = before.JPOSDefaultPosFlag;
	current_.JPOSMotionSec = before.JPOSMotionSec;
	current_.JPOSMotionPx_x = before.JPOSMotionPx_x;
	current_.JPOSMotionPx_y = before.JPOSMotionPx_y;
	current_.BpmChangeFlag = before.BpmChangeFlag;
	current_.LyricChangeFlag = true; // (歌詞も消す)
	pending_.spawns.assign(1, NoteSpawnData{ 0, NoteSpawnType::Init });
	pending_.gradation = GradationData();
	pending_.gradation.Flag = GradationType::End;
	gradation_ = GradationState{ -10000 };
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

// #GRADATION(Set, ...) → 変化させたい命令を "a~b~c" 形式で並べる → #GRADATION(Start) → ... → #GRADATION(End)
void TmgChartParser::Gradation(const std::string& line) {
	const auto args = ChartSyntax::Arguments(line);
	GradationData& gradation = pending_.gradation;

	if (args.at(0) == "Set") {
		gradation.Flag = GradationType::Set;
		static_cast<KeyMotion&>(gradation) = ReadKeyMotion(kGradationSet, args.at(1), args.at(2), args.size() > 5 ? &args[5] : nullptr);
		gradation.OffsetSec = Evaluate(args.at(3));
		gradation.MotionTime = Evaluate(args.at(4));
	}
	if (args.at(0) == "Start" && gradation.Flag == GradationType::Set) {
		gradation.Flag = GradationType::Start;
		// (値が n 個なら n-1 区間に等分する: KeyMotion)
		for (const GradationTrack& track : gradation.Tracks) {
			CheckKeyCount(gradation, track.values.size()); // (Set を書き直す前に書いた値も)
		}
		gradation_.start = (int)chart_.TMGNoteDatas.size();
		gradation_.latest = gradation_.start;
		gradation_.active = true; // (#VARIABLE(Write, v, a~b) の値の並びは End まで残す: 間の命令が v を使えば、同じに動かす)
		// 各パラメータを最初の値にしておく
		for (const GradationTrack& track : gradation.Tracks) {
			if (!track.values.empty()) {
				current_.*TMGNoteData::GradationTarget(track.param) = track.Output(track.values.front());
			}
		}
	}
	if (args.at(0) == "End" && gradation_.start >= 0 && gradation_.start < (int)chart_.TMGNoteDatas.size()) {
		gradation.Flag = GradationType::End;
		// 各パラメータを最後の値にしておく
		// (一番新しい続きのもの。間の命令が足した値も入っている。複製しない)
		const int latest = gradation_.latest >= gradation_.start && gradation_.latest < (int)chart_.TMGNoteDatas.size() ? gradation_.latest : gradation_.start;
		if (const GradationData* started = chart_.GradationOf(chart_.TMGNoteDatas[(size_t)latest])) {
			for (const GradationTrack& track : started->Tracks) {
				if (!track.values.empty()) {
					current_.*TMGNoteData::GradationTarget(track.param) = track.Output(track.values.back());
				}
			}
		}
		gradation_ = GradationState{ -10000 };
		scope_.ClearGradations(); // #VARIABLE(Write, v, a~b) の値の並びは、この GRADATION だけ
	}
}

// ------------------------------------------------------------
// 命令: 重ねる
// ------------------------------------------------------------

void TmgChartParser::CheckBetweenMeasures() const {
	if (readbarflag_) { throw PlacementError(lang_.Tr("小節の途中には書けません (小節の終わりの , の後ろに書いてください)")); }
}

void TmgChartParser::CheckInLayer() const {
	if (layers_.empty()) { throw PlacementError(lang_.Tr("前に、対応する #LAYERSTART がありません")); }
}

void TmgChartParser::CheckBranchLayer() const {
	if (nowbranchstartflag_ && branchLayer_ != layers_.size()) {
		throw PlacementError(lang_.Tr("譜面分岐 (#BRANCHSTART〜#BRANCHEND) は、重ねる範囲 1 つの中に収めてください"));
	}
}

// #LAYERSTART(そろえる側): ここから #LAYEREND() までの範囲 (#LAYERAND() で区切る) を重ねる
void TmgChartParser::LayerStart(const std::string& line) {
	CheckOutsideTempo();
	CheckBetweenMeasures();
	if (layers_.size() >= kMaxLayerDepth) { throw PlacementError(lang_.Tr("#LAYERSTART の入れ子が深すぎます")); }
	const auto args = ChartSyntax::Arguments(line);
	int align = 0;
	if (!args.empty() && !Text::Trim(args[0]).empty()) {
		align = Operation(args[0], { { "Start", 0 }, { "End", 1 } });
		if (align < 0) { throw FormulaError(lang_.Tr("そろえる側は Start (0)・End (1) のどちらかです")); }
	}
	PlaceWaitingEvents();
	LayerGroup group;
	group.open = position_;
	group.alignEnd = align == 1;
	group.start = SaveFlow();
	layers_.push_back(std::move(group));
	layered_ = true;
	BeginLayerRange();
}

// #LAYERAND(): 次の範囲を、#LAYERSTART の所の時刻と状態から始める
void TmgChartParser::LayerAnd(const std::string&) {
	CheckInLayer();
	CheckOutsideTempo();
	CheckBetweenMeasures();
	EndLayerRange();
	RestoreFlow(layers_.back().start);
	BeginLayerRange();
}

// #LAYEREND(): 重ねるのをやめて、元の範囲の終わりから続ける
void TmgChartParser::LayerEnd(const std::string&) {
	CheckInLayer();
	CheckOutsideTempo();
	CheckBetweenMeasures();
	EndLayerRange();
	const LayerGroup group = std::move(layers_.back());
	layers_.pop_back();
	const double baseEnd = group.ranges[(size_t)group.base].endTime;
	for (int r = 0; r < (int)group.ranges.size(); ++r) {
		if (r == group.base) { continue; }
		const LayerRange& range = group.ranges[(size_t)r];
		const double shift = group.alignEnd ? baseEnd - range.endTime : 0;
		OverlayRange(range, std::abs(shift) > 1e-9 && std::isfinite(shift) ? shift : 0); // (同じ長さなら、丸めの差でずらさない)
	}
	if (layers_.empty()) { continued_.clear(); }
	RestoreFlow(group.end);
	if (group.base + 1 < (int)group.ranges.size()) { PlaceFlowHead(); }
}

void TmgChartParser::RestoreFlow(const SavedFlow& saved) {
	static_cast<TmgChartFlow&>(*this) = saved.flow;
	scope_.RestoreGradations(saved.gradations);
}

void TmgChartParser::BeginLayerRange() {
	LayerGroup& group = layers_.back();
	LayerRange range;
	range.firstNote = chart_.TMGNoteDatas.size();
	range.firstBar = chart_.BarlineDatas.size();
	range.firstBranch = chart_.BranchDatas.size();
	group.ranges.push_back(range);
	// (前から続いている連打は、元の範囲の中で続く。重ねる範囲の音符では終わらない)
	if (group.baseMeasured) { openRolls_.Clear(); }
	PlaceFlowHead();
}

void TmgChartParser::EndLayerRange() {
	LayerGroup& group = layers_.back();
	LayerRange& range = group.ranges.back();
	if (nowbranchstartflag_ && branchLayer_ == layers_.size()) {
		throw PlacementError(lang_.Tr("譜面分岐 (#BRANCHSTART〜#BRANCHEND) は、重ねる範囲 1 つの中に収めてください"));
	}
	// 元の範囲: 小節のある、最初の範囲 (どこにも無ければ、最初の範囲)
	const bool measured = chart_.BarlineDatas.size() > range.firstBar;
	const bool base = !group.baseMeasured && (measured || group.base < 0);
	PlaceWaitingEvents();
	// この範囲で始めたまま閉じていない連打は、範囲の終わりまで (元の範囲のものは、重ねた後の音符まで続く)
	if (!base && openRolls_.WaitingSince(chart_.TMGNoteDatas, (int)range.firstNote)) {
		PlaceBlank('8');
		openRolls_.CloseSince(chart_.TMGNoteDatas, (int)range.firstNote);
	}
	slotSpans_.Close(chart_.BarlineDatas.back()); // (時刻をずらす前に、最後の小節を閉じておく)
	range.endNote = chart_.TMGNoteDatas.size();
	range.endBar = chart_.BarlineDatas.size();
	range.endBranch = chart_.BranchDatas.size();
	range.endTime = current_.AbsTime;
	if (base) {
		group.base = (int)group.ranges.size() - 1;
		group.baseMeasured = measured;
		group.end = SaveFlow();
	}
}

void TmgChartParser::OverlayRange(const LayerRange& range, double shift) {
	++overlayCount_; // (この範囲の中で重ねたものには、もう番号がある)
	for (size_t i = range.firstNote; i < range.endNote; ++i) {
		TMGNoteData& note = chart_.TMGNoteDatas[i];
		if (note.Layer == 0) { note.Layer = overlayCount_; }
		note.AbsTime += shift;
	}
	for (size_t i = range.firstBar; i < range.endBar; ++i) {
		BarlineData& bar = chart_.BarlineDatas[i];
		if (bar.Layer == 0) { bar.Layer = overlayCount_; }
		bar.AbsTime += shift;
		for (auto& [from, to] : bar.SlotSpans) {
			from += shift;
			to += shift;
		}
	}
	if (shift == 0) { return; }
	for (size_t i = range.firstBranch; i < range.endBranch; ++i) {
		chart_.BranchDatas[i].AbsTime += shift;
		chart_.BranchDatas[i].StartTime += shift;
	}
	// 範囲の外から続いている #GRADATION・#NOTESPAWN は、時刻をずらしても、効き始める時刻は変えない
	for (const ContinuedEvent& event : continued_) {
		if ((size_t)event.note < range.firstNote || (size_t)event.note >= range.endNote || event.origin >= (int)range.firstNote) { continue; }
		if (event.kind == ContinuedEvent::Kind::Gradation) {
			TMGNoteData& note = chart_.TMGNoteDatas[(size_t)event.note];
			GradationData moved = *chart_.GradationOf(note);
			moved.OffsetSec += shift;
			note.GradationIndex = gradationPool_.Put(std::move(moved)); // (ほかの音符と同じものを指していることがある)
		}
		else { chart_.NoteSpawns[event.index].Sec += shift; }
	}
}

void TmgChartParser::PlaceWaitingEvents() {
	// (#GRADATION(Set, …) はまだ始まっていないので、付けずに残す)
	std::optional<GradationData> set;
	if (IsGradationSet()) { set = std::exchange(pending_.gradation, GradationData()); }
	if (HasWaitingEvents()) { PlaceBlank('0'); }
	if (set) { pending_.gradation = std::move(*set); }
}

void TmgChartParser::PlaceFlowHead() {
	const PendingEvents waiting = std::exchange(pending_, PendingEvents()); // (残っているのは #GRADATION(Set, …) だけ)
	if (gradation_.active) {
		if (openGradation_ != gradation_.latest) { pending_.gradation = ContinuedGradation(); }
	}
	else if (openGradation_ >= 0) { pending_.gradation.Flag = GradationType::End; }
	const SpawnEffect spawn = spawn_;
	// (出る・消える。初めに出ている (DisplayFlag) なら、消えるを先に: 譜面エディターが、1 つ目の種類で初めに出ているかを決めるので。NoteTransform::Of)
	std::array<std::pair<NoteSpawnType, const SpawnTime*>, 2> effects{ { { NoteSpawnType::Spawn, &spawn.appear }, { NoteSpawnType::Vanish, &spawn.vanish } } };
	if (current_.DisplayFlag) { std::swap(effects[0], effects[1]); }
	if (!(spawn == placedSpawn_)) {
		pending_.spawns.push_back(NoteSpawnData{ 0, NoteSpawnType::Init });
		for (const auto& [type, time] : effects) {
			if (time->time) { pending_.spawns.push_back(NoteSpawnData{ current_.AbsTime - *time->time, type }); }
		}
	}
	const bool continues = !pending_.spawns.empty();
	PlaceBlank('0');
	if (continues) {
		// (効き始める時刻は変わらないので、この流れでは、元の命令の場所のまま覚えておく)
		const TMGNoteData& head = LastNote();
		size_t index = (size_t)head.NoteSpawnFirst + 1;
		for (const auto& [type, time] : effects) {
			if (!time->time) { continue; }
			if (!layers_.empty()) { continued_.push_back({ ContinuedEvent::Kind::NoteSpawn, index, (int)chart_.TMGNoteDatas.size() - 1, time->note }); }
			++index;
		}
		spawn_ = spawn;
		placedSpawn_ = spawn;
	}
	pending_ = waiting;
}

// ------------------------------------------------------------
// ノーツ行
// ------------------------------------------------------------

// line は定数を置き換えた後の lineIndex 行目
void TmgChartParser::ReadNoteLine(const std::string& line) {
	// 音符の数字も ',' も無い行 (空の行・コメントだけの行・空白だけの行) は、音符にも小節にもならないので、小節を始めない
	// (始めると、次の行からの先読みで #IF・#LOOP に当たり、小節の途中と見なしてしまう。GitHub Issue #1)
	if (line.find_first_of("0123456789,") == std::string::npos) { return; }
	noteSource_ = position_;
	// 小節の頭なら、小節末の ',' までにノーツ文字がいくつあるか先読みする
	// (BaseTaikoProject の「',' までためてから時刻を割り振る」のと同じ結果になる)
	// ',' が見つからない (コースの最後の小節に ',' が無い) ときも、先読みはこの 1 回だけにする
	// (次の行で先読みし直すと、同じノーツを数え直して間隔が行ごとに変わってしまう)
	// 先読みは、読む場所の写しで、今の行から取り込むファイルの中まで読む (小節の途中の #INCLUDE も)
	if (!readbarflag_) {
		readbarflag_ = true;
		includesAhead_.clear();
		bool barEnd = false;
		bool valuesChange = false; // 小節の途中で、式の値を変える命令があった
		std::vector<Frame>& ahead = ahead_;
		ahead.assign(frames_.begin(), frames_.end());
		ahead.back().line = position_.line;
		while (!barEnd) {
			while (!ahead.empty() && ahead.back().line >= ahead.back().end) { ahead.pop_back(); }
			if (ahead.empty()) { break; }
			const int file = ahead.back().file, j = ahead.back().line;
			const int end = ahead.back().end;
			ahead.back().line = j + 1;
			const std::string_view text = source_->FileLine(file, j);
			if (text.empty()) { continue; }
			if (text.find("#") != std::string_view::npos) {
				const std::string_view command = Text::TrimView(text);
				if (IsControlCommand(command)) {
					throw FormulaError(lang_.Tr("小節の途中に #IF・#ELSE・#LOOP などは書けません (小節の終わりの , の後ろに書いてください)"));
				}
				if (IsBranchCommand(command)) {
					throw FormulaError(lang_.Tr("小節の途中に #BRANCHSTART・#N・#E・#M・#BRANCHEND は書けません (小節の終わりの , の後ろに書いてください)"));
				}
				if (ChartSyntax::IsCommand(command, "#VARIABLE") || ChartSyntax::IsCommand(command, "#FUNCTION")) { valuesChange = true; }
				if (ChartSource::IsIncludeLine(command)) {
					// (取り込むファイルの中も先読みする。読めないものはここでは飛ばし、その行に来たときに知らせる)
					std::string included;
					const std::vector<std::string> args = ChartSyntax::Arguments(std::string(command));
					if (valuesChange && !args.empty() && args[0].find('{') != std::string::npos) {
						throw FormulaError(lang_.Tr("小節の途中で #VARIABLE・#FUNCTION を書いた後の #INCLUDE には、{式} を使えません (#VARIABLE・#FUNCTION を、小節の始まりの前に書いてください)"));
					}
					try {
						if (!args.empty() && ahead.size() <= kMaxIncludeDepth) {
							includesAhead_.push_back(IncludeName(Text::Trim(args[0])));
							if (const std::optional<int> opened = source_->OpenInclude(file, includesAhead_.back(), included)) {
								ahead.push_back(Frame{ *opened, 0, source_->FileLineCount(*opened) });
							}
						}
					}
					catch (const std::exception&) {}
					continue;
				}
				// (命令の行。括弧の中で改行した続きの行も命令の一部なので、その数字や , を小節のものに数えない)
				std::string joined(text);
				ahead.back().line = JoinCommandLines(*source_, file, j, end, joined) + 1;
				continue;
			}
			for (char c : text) {
				if (c >= '0' && c <= '9') {
					barlinenote_++;
				}
				if (c == ',') {
					barlinecount_[0]++;
					barEnd = true;
					break;
				}
			}
		}
	}

	for (char c : line) {
		const bool isNote = c >= '0' && c <= '9';
		const bool isBarEnd = c == ',';
		// ノーツ文字と ',' 以外 (行頭の空白など) は読み飛ばす。
		// 空の小節は ',' で 1 小節分の空白として置く (前の空白をそれぞれ 1 小節と数えない)
		if (!(isNote || isBarEnd)) { continue; }
		const bool emptyBar = barlinenote_ == 0;

		if (!isBarEnd || emptyBar) { CommitNote(c, emptyBar); }

		if (isBarEnd) {
			readbarflag_ = false;
			barClosed_ = true;
			barlinenote_ = 0;
			break;
		}
	}
}

void TmgChartParser::CommitNote(char type, bool emptyBar) {
	const double barTime = 240. / current_.BPM * current_.Beat;
	const double noteTime = barTime / (barlinenote_ == 0 ? 1 : barlinenote_);
	// (BPM が少しずつ変わる区間の中では、この文字の始めと終わりの位置から)
	const double tempoLength = current_.Beat / (emptyBar || barlinenote_ == 0 ? 1 : barlinenote_);
	const double step = tempo_ ? tempo_->Seconds(tempoLength) : !emptyBar ? noteTime : barTime;
	current_.RelaTime = step;

	// 新しい小節の 1 個目なら小節線を置く
	if (barlinecount_[0] != barlinecount_[1]) {
		barlinecount_[1] = barlinecount_[0];
		barClosed_ = false;
		slotSpans_.Close(chart_.BarlineDatas.back());
		BarlineData barline;
		barline.AbsTime = current_.AbsTime;
		barline.Include = noteSource_.include;
		barline.SourceLine = noteSource_.line;
		barline.Branch = current_.IsBranch;
		barline.FirstNote = (int)chart_.TMGNoteDatas.size();
		barline.Beat = current_.Beat;
		barline.DisplayFlag = !nowbarlineoffflag_;
		chart_.BarlineDatas.push_back(barline);
		barlineTime_ = barline.AbsTime;
		current_.Barline = barline.DisplayFlag;
	}

	current_.Type = type;

	// 何も起きない空白は独立したノーツにせず、直前のノーツの間隔に足し込む
	const bool placed = current_.Barline || current_.Type != '0' || HasWaitingEvents();
	if (placed) { PlaceNote(); }
	else { LastNote().RelaTime += current_.RelaTime; }

	const double start = current_.AbsTime;
	current_.AbsTime += step;
	if (tempo_) {
		tempo_->position += tempoLength;
		current_.BPM = tempo_->Bpm();
	}
	if (!barClosed_) {
		// (今の小節の文字ごとの時刻と長さ。譜面エディター用)
		slotSpans_.Add(start, start + step);
		if (chart_.BarlineDatas.size() > 1) { chart_.BarlineDatas.back().Length = current_.AbsTime - chart_.BarlineDatas.back().AbsTime; }
	}

	if (nowbranchstartflag_) {
		branchaddtime_ += current_.RelaTime * (current_.BPM > 0 ? 1 : -1);
	}

	ClearWaitingEvents();

	// 置いたノーツへの後処理
	TMGNoteData& last = LastNote();
	if (placed && !last.DummyFlag && (last.IsBranch == BranchType::Null || last.IsBranch == BranchType::Normal) && (last.Type >= '1' && last.Type <= '4')) {
		++noteCount_;
	}
	if (placed && options_.RandomRate * 10000 > Random(999999)) {
		// ドンとカッを入れ替える
		last.Type = last.Type == '1' ? '2' : last.Type == '2' ? '1' : last.Type == '3' ? '4' : last.Type == '4' ? '3' : last.Type;
	}

	if (placed) { openRolls_.Read(chart_.TMGNoteDatas); } // 連打・風船の始点と終点を結ぶ
}

int TmgChartParser::GradationPool::Put(GradationData gradation) {
	const auto [it, added] = latest_.try_emplace(HashOf(gradation), (int)all_.size());
	if (added || !(all_[(size_t)it->second] == gradation)) {
		it->second = (int)all_.size();
		all_.push_back(std::move(gradation));
	}
	return it->second;
}

size_t TmgChartParser::GradationPool::HashOf(const GradationData& gradation) {
	size_t hash = 0;
	const auto add = [&hash](const auto& value) { hash = (hash ^ std::hash<std::decay_t<decltype(value)>>()(value)) * 1099511628211ull; };
	const auto addEase = [&](const GradationEase& ease) {
		add((int)ease.mode * 64 + (int)ease.curve);
		add(ease.custom.get());
	};
	add((int)gradation.Flag);
	addEase(gradation.Ease);
	for (const GradationEase& ease : gradation.Eases) { addEase(ease); }
	add(gradation.OffsetSec);
	add(gradation.MotionTime);
	for (const double time : gradation.KeyTimes) { add(time); }
	for (const GradationTrack& track : gradation.Tracks) {
		add((int)track.param);
		add(track.formula.get());
		for (const double value : track.values) { add(value); }
	}
	return hash;
}

void TmgChartParser::PlaceNote() {
	const int index = (int)chart_.TMGNoteDatas.size();
	chart_.TMGNoteDatas.push_back(current_);
	TMGNoteData& placed = chart_.TMGNoteDatas.back();
	// GRADATION・NOTESPAWN は譜面の一覧に移し、ノーツには添字を持たせる (置いた直後に空に戻すので、複製しない)
	if (pending_.gradation.Flag != GradationType::Null) {
		const GradationType flag = pending_.gradation.Flag;
		placed.GradationIndex = gradationPool_.Put(std::move(pending_.gradation));
		if (flag == GradationType::Start) {
			openGradation_ = index;
			if (gradation_.active) { gradation_.latest = index; }
			if (!layers_.empty() && gradation_.start != index) {
				continued_.push_back({ ContinuedEvent::Kind::Gradation, 0, index, gradation_.start });
			}
		}
		else if (flag == GradationType::End) { openGradation_ = -1; }
	}
	if (!pending_.spawns.empty()) {
		placed.NoteSpawnFirst = (int)chart_.NoteSpawns.size();
		placed.NoteSpawnCount = (int)pending_.spawns.size();
		chart_.NoteSpawns.insert(chart_.NoteSpawns.end(), pending_.spawns.begin(), pending_.spawns.end());
		for (const NoteSpawnData& spawn : pending_.spawns) {
			if (spawn.Type == NoteSpawnType::Init) { spawn_ = SpawnEffect(); }
			if (spawn.Type == NoteSpawnType::Spawn) { spawn_.appear = SpawnTime{ current_.AbsTime - spawn.Sec, index }; }
			if (spawn.Type == NoteSpawnType::Vanish) { spawn_.vanish = SpawnTime{ current_.AbsTime - spawn.Sec, index }; }
		}
		placedSpawn_ = spawn_;
		lastSpawnNote_ = index;
	}
	AttachSoundEvents(index);
	AttachRegions(index);

	// (スクロールの倍率・固定は、最後にまとめて。ApplyScrollSettings)
	if (options_.ConstantBPM != 0) { placed.BPM = options_.ConstantBPM; }
}

void TmgChartParser::PlaceBlank(char type) {
	current_.Type = type;
	current_.RelaTime = 0;
	current_.Barline = false;
	PlaceNote();
	ClearWaitingEvents();
}

bool TmgChartParser::HasWaitingEvents() const {
	return current_.BpmChangeFlag || current_.HiSpeedChangeFlag || current_.GOGOFlag != GOGOTime::Null || current_.JPOSFlag != 0 ||
		current_.LyricChangeFlag || current_.DelayTime != 0 || current_.BranchStart || current_.Section || current_.LevelHold ||
		!pending_.spawns.empty() || pending_.gradation.Flag != GradationType::Null || pending_.seVolume || pending_.forceEnd || RegionsWaiting();
}

void TmgChartParser::ClearWaitingEvents() {
	current_.Barline = false;
	current_.GOGOFlag = GOGOTime::Null;
	current_.LyricChangeFlag = false;
	current_.BpmChangeFlag = false;
	current_.HiSpeedChangeFlag = false;
	current_.BranchStart = false;
	current_.Section = false;
	current_.LevelHold = false;
	current_.JPOSDefaultPosFlag = false;
	current_.JPOSFlag = 0;
	current_.JPOSMotionSec = 0;
	current_.JPOSMotionPx_x = 0;
	current_.JPOSMotionPx_y = 0;
	pending_.spawns.clear();
	pending_.gradation = GradationData();
}

} // namespace tmg
