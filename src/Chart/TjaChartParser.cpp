#include "Util/NumberParse.h"
#include "Chart/TjaChartParser.h"
#include "Chart/ChartParseCommon.h"
#include "Chart/ChartHeader.h"
#include "Chart/JiroEnvironment.h"
#include "Util/Text.h"

namespace tmg {

TjaChartParser::TjaChartParser(const ChartReadOptions& options, ChartData& chart, unsigned int seed)
	: options_(options), chart_(chart), random_(seed) {
	commands_.Add("#BMSCROLL", &TjaChartParser::BmScroll);
	commands_.Add("#HBSCROLL", &TjaChartParser::HbScroll);
	commands_.Add("#SCROLL", &TjaChartParser::Scroll);
	commands_.Add("#BPMCHANGE", &TjaChartParser::BpmChange);
	commands_.Add("#MEASURE", &TjaChartParser::Measure);
	commands_.Add("#DELAY", &TjaChartParser::Delay);
	commands_.Add("#SECTION", &TjaChartParser::Section);
	commands_.Add("#LEVELHOLD", &TjaChartParser::LevelHold);
	commands_.Add("#BRANCHSTART", &TjaChartParser::BranchStart);
	commands_.Add("#N", &TjaChartParser::BranchNormal);
	commands_.Add("#E", &TjaChartParser::BranchExpert);
	commands_.Add("#M", &TjaChartParser::BranchMaster);
	commands_.Add("#BRANCHEND", &TjaChartParser::BranchEnd);
	commands_.Add("#BARLINEOFF", &TjaChartParser::BarlineOff);
	commands_.Add("#BARLINEON", &TjaChartParser::BarlineOn);
	commands_.Add("#GOGOSTART", &TjaChartParser::GogoStart);
	commands_.Add("#GOGOEND", &TjaChartParser::GogoEnd);
	commands_.Add("#SUDDEN", &TjaChartParser::Sudden);
	commands_.Add("#JPOSSCROLL", &TjaChartParser::JposScroll);
	commands_.Add("#LYRIC", &TjaChartParser::Lyric);
}

bool TjaChartParser::RequiresTmgConversion(const ChartSource& source) {
	constexpr const char* tmgOnlyCommands[] = {
		"#DUMMYSTART", "#DUMMYEND", "#NOTESPAWN", "#JUDGEDELAY", "#GRADATION", "#ANGLE",
		"#COLOR", "#SIZE", "#BARLINESIZE", "#RESETCOMMAND", "#HISPEED", "#ROTATE",
	};
	for (int i = 0; i < source.LineCount(); ++i) {
		const std::string_view line = source.Line(i);
		for (const char* command : tmgOnlyCommands) {
			if (line.starts_with(command)) { return true; }
		}
	}
	return false;
}

// ------------------------------------------------------------
// 全体の流れ
// ------------------------------------------------------------

ChartResult<void> TjaChartParser::Parse(const ChartSource& source, const ChartInfo& info, const CourseInfo& course) {
	current_ = TJANoteData();
	absTimeLow_ = 0;
	chart_.TJANoteDatas.push_back(TJANoteData()); // 先頭の番兵 (曲頭までの時間を持つ)
	chart_.BarlineDatas.push_back(BarlineData());
	ChartParseCommon::ReserveNoteCapacity(chart_.TJANoteDatas, chart_.BarlineDatas, source, course);

	// ヘッダとコース情報
	ChartHeader::Apply(chart_, info, source);
	current_.BPM = info.bpm;
	offset_ = -JiroSeconds(info.offset);
	balloon_ = course.balloon;
	scoreInitWritten_ = course.scoreInit;
	chart_.ScrollType = course.scrollType;
	Start();
	KeepJiroLaneScroll();

	// コースの範囲 ("#START" の次の行 ～ "#END" の前の行) だけを読む
	const long long totalLines = (long long)course.endLine - course.startLine - 1;
	for (int i = course.startLine + 1; i < course.endLine; ++i) {
		if (progress_ != nullptr && ((i - course.startLine) & 4095) == 0) {
			progress_->ReportParse(i - course.startLine - 1, totalLines, (long long)chart_.TJANoteDatas.size());
			if (progress_->Canceled()) { return ChartDiagnosis(ChartError::Canceled, ""); }
		}
		line_.assign(source.Line(i)); // 行ごとに文字列を作らず、同じ領域を使い回す
		const std::string& line = line_;
		std::optional<CommandTable<TjaChartParser>::Match> command;
		try {
			if (line.find('#') != std::string::npos) {
				command = commands_.Find(line);
				if (command) {
					const auto handler = command->handler;
					// 次郎は小節をためてから出力する。途中の拍子・小節線は先読みで適用済み。
					const bool readWithMeasure = options_.Reproduces(GameEnvironment::Taikojiro) && readbarflag_ &&
						(handler == &TjaChartParser::Measure || handler == &TjaChartParser::BarlineOn ||
							handler == &TjaChartParser::BarlineOff);
					if (handler == &TjaChartParser::BranchStart && options_.Reproduces(GameEnvironment::Taikojiro)) {
						LeaveJiroLanes();
						jiroLanes_.Start(JiroBranchTimeline::Differs(source, i + 1, course.endLine));
					}
					if (!readWithMeasure) { (this->*handler)(line); }
				}
				continue; // 知らない命令は無視する
			}
			if (auto result = ReadNoteLine(source, i, course.endLine); !result) { return result; }
		}
		catch (...) {
			if (command) {
				return source.Diagnose(ChartError::ParseError, i, command->nameLength).Message(TrKey("{0} の引数を読めません"), { line.substr(0, command->nameLength) });
			}
			return source.Diagnose(ChartError::ParseError, i).Message(TrKey("ノーツを読めません"));
		}
	}
	// (小節線の行 SourceLine は、展開した行のまま。譜面エディターが同じように展開して、#INCLUDE 先の行とも対応させる: Editor/ChartLines)
	if (progress_ != nullptr) {
		progress_->ReportParse(totalLines, totalLines, (long long)chart_.TJANoteDatas.size());
		progress_->Begin(LoadProgress::Stage::Finishing);
	}
	Finish();
	return {};
}

void TjaChartParser::Finish() {
	slotSpans_.Close(chart_.BarlineDatas.back());
	ChartParseCommon::AssignBalloonCounts(chart_.TJANoteDatas, balloon_);
	ChartParseCommon::MarkWrittenEvents(chart_.TJANoteDatas);

	if (options_.Reproduces(GameEnvironment::Taikojiro)) {
		chart_.JiroScrollStops.resize(jiroStopsPlaced_);
		QuantizeJiroTimes();
		MarkJiroDummyRolls();
		SetJiroStopTempos();
		MeasureJiroScrollSegments();
	}
	if (options_.Reproduces(GameEnvironment::TJAPlayer)) { LinkSuddenRollEnds(); }
	chart_.JiroScrollRounding = options_.Reproduces(GameEnvironment::Taikojiro);
	chart_.Environment = options_.EnvironmentMode;
	if (options_.Reproduces(GameEnvironment::Taikodaijiro)) {
		BuildDaijiroSlots();
		if (!scrollWritten_ && chart_.ScrollType == SCROLLType::Normal) { ListDaijiroBarlines(); }
	}

	chart_.TJANoteDatas[0].BpmchangeFlag = true;
	ChartParseCommon::ApplyScoring(chart_, noteCount_, branchstartfindflag_);
	if (options_.Reproduces(GameEnvironment::Taikodaijiro)) { chart_.AddScore = ChartParseCommon::ScorePerNote(DaijiroScoreNotes()); }
}

void TjaChartParser::MarkJiroDummyRolls() {
	auto& notes = chart_.TJANoteDatas;
	// 共通小節と各分岐について、直前の判定音符と巻き戻し前の位置を覚える。
	constexpr size_t branchCount = (size_t)BranchType::NotDisplay + 1;
	std::array<int, branchCount> lastHitNote;
	std::array<int, branchCount> overflowKusudama;
	std::array<double, branchCount> reached;
	lastHitNote.fill(-1);
	overflowKusudama.fill(-1);
	reached.fill(-std::numeric_limits<double>::infinity());
	const TJANoteData* tempo = &notes.front();
	double largestSpanPx = 0;
	for (int i = 1; i < (int)notes.size(); ++i) {
		auto& note = notes[i];
		if (note.BpmchangeFlag) {
			const double spanPx = (note.AbsTime - tempo->AbsTime) * tempo->BPM * JiroEnvironment::PxPerBpmSec;
			largestSpanPx = (std::max)(largestSpanPx, std::abs(spanPx));
			tempo = &note;
		}
		const auto branch = (size_t)note.IsBranch;
		if (note.Type >= '1' && note.Type <= '4') {
			lastHitNote[branch] = i;
		}
		else if (IsRollOrBalloonType(note.Type) &&
			note.RollEndIndex > (unsigned)i && note.RollEndIndex < notes.size()) {
			auto& end = notes[note.RollEndIndex];
			if (IsRollType(note.Type) && end.Type == '8' && end.AbsTime < note.AbsTime) {
				note.DummyFlag = true;
				note.JiroTimedPosition = end.JiroTimedPosition = true;
			}
			else if (note.Type == '9' && end.Type == '8') {
				const auto common = (size_t)BranchType::Null;
				const int last = (std::max)(lastHitNote[branch], lastHitNote[common]);
				const double previousTime = (std::max)(reached[branch], reached[common]);
				// 巻き戻しで大音符に重ねたくす玉。先行ノーツが判定枠に来るまで演奏位置は進まず、
				// この区間は演奏用のくす玉として扱わない。描画位置は重ね先の音符を参照する。
				if (last >= 0 && (notes[last].Type == '3' || notes[last].Type == '4') &&
					note.AbsTime == notes[last].AbsTime && end.AbsTime < previousTime) {
					note.DummyFlag = true;
					note.JiroFollowNote = last;
					// この巻き戻しの前にある整数座標用のくす玉も表示専用。
					const int overflow = (std::max)(overflowKusudama[branch], overflowKusudama[common]);
					if (overflow >= 0 && notes[overflow].RollEndIndex < (unsigned)last) {
						auto& display = notes[overflow];
						display.DummyFlag = true;
						display.JiroTimedPosition = notes[display.RollEndIndex].JiroTimedPosition = true;
						overflowKusudama[(size_t)display.IsBranch] = -1;
					}
				}
				else if (chart_.ScrollType == SCROLLType::HBScroll && note.BalloonCount == 0 &&
					largestSpanPx * std::abs(note.Scroll) >= JiroEnvironment::PixelLimit) {
					// 極端な SCROLL で過去の BPM 区間が整数座標の範囲外になるくす玉。
					overflowKusudama[branch] = i;
				}
			}
		}
		reached[branch] = (std::max)(reached[branch], note.AbsTime);
	}
}

// ------------------------------------------------------------
// 命令 (#XXX)
// ------------------------------------------------------------

std::string TjaChartParser::ArgumentText(const std::string& line, size_t nameLength) {
	return Text::Trim(line.substr(nameLength));
}

double TjaChartParser::Number(const std::string& line, size_t nameLength) {
	return NumberParse::Double(Text::ExtractNumber(ArgumentText(line, nameLength)));
}

// 先頭の空白 (C の isspace と同じ文字) を飛ばした残り
static std::string_view SkipSpaces(std::string_view text) {
	while (!text.empty() && (text.front() == ' ' || (text.front() >= '\t' && text.front() <= '\r'))) { text.remove_prefix(1); }
	return text;
}

// 太鼓さん次郎が読む、行の先頭 maxLength 文字の中の引数 (命令名 nameLength 文字の後ろ)
static std::string_view JiroArgument(const std::string& line, size_t nameLength, size_t maxLength) {
	const std::string_view head = std::string_view(line).substr(0, maxLength);
	return head.substr((std::min)(nameLength, head.size()));
}

std::optional<double> TjaChartParser::JiroCommandNumber(const std::string& line, size_t nameLength, size_t maxLength) {
	// 次郎の固定長の引数欄から、先頭の数値を読む (C の sscanf の "%lf" と同じく、前の空白は飛ばし、数の後ろは見ない)。
	const std::string_view argument = SkipSpaces(JiroArgument(line, nameLength, maxLength));
	double value = 0;
	if (NumberParse::PrefixFloat(argument, value) > 0) { return value; }
	return std::nullopt;
}

double TjaChartParser::JiroSeconds(double seconds) const {
	if (!options_.Reproduces(GameEnvironment::Taikojiro) || !std::isfinite(seconds)) { return seconds; }
	// (1.001 は 2 進では 1000.9999… 倍になるが 1.001 のまま)
	return JiroEnvironment::TruncateToMs(seconds);
}

void TjaChartParser::QuantizeJiroTimes() {
	// 次郎の時刻の原点 = 曲の頭。SongOffset (演奏者の補正) は次郎に無いので、それを除いた時刻で切り捨てる
	const double origin = chart_.BlankTime + options_.SongOffsetSec;
	auto quantize = [origin](double time) { return origin + JiroEnvironment::TruncateToMs(time - origin); };

	auto& notes = chart_.TJANoteDatas;
	// 先頭の番兵 (時刻 0。曲頭までの時間を RelaTime に持つ) は動かさない
	double prevShift = 0;
	for (size_t i = 1; i < notes.size(); ++i) {
		// かたまりの頭からの時間を切り捨てた分だけ早めてから、1ms 単位に切り捨てる
		const double lag = i < jiroNoteLag_.size() ? jiroNoteLag_[i] : 0;
		const double moved = quantize(notes[i].AbsTime - lag);
		double shift = moved - notes[i].AbsTime;
		if (std::isfinite(shift)) { notes[i].AbsTime = moved; }
		else { shift = 0; } // 時刻が有限でない (BPM 0 の後など) ノーツは動かさない
		// 前のノーツから見た「次のノーツまでの間隔」を、2 つの時刻が動いた差だけ直す
		// (分岐の切り替わりや DELAY で間隔と時刻の差が一致しないところも、元のずれ方を保つ)
		notes[i - 1].RelaTime += shift - prevShift;
		prevShift = shift;
	}
	// 小節線・分岐はかたまりの頭にあるので、間隔の切り捨ての影響は無い
	for (size_t i = 1; i < chart_.BarlineDatas.size(); ++i) { // [0] は番兵
		BarlineData& barline = chart_.BarlineDatas[i];
		const double end = barline.AbsTime + barline.Length;
		barline.AbsTime = quantize(barline.AbsTime);
		if (!std::isnan(barline.Length)) { barline.Length = quantize(end) - barline.AbsTime; } // (終わりも同じように切り捨てる。譜面エディター用)
	}
	for (auto& branch : chart_.BranchDatas) {
		branch.AbsTime = quantize(branch.AbsTime);
		branch.StartTime = quantize(branch.StartTime);
	}
	for (auto& stop : chart_.JiroScrollStops) {
		stop.start = quantize(stop.start);
	}
}

void TjaChartParser::MeasureJiroScrollSegments() {
	// BPMCHANGE 間の経過時間には #DELAY も含まれる。正の #DELAY の描画補正は NoteTimeline で別に引く。
	auto& notes = chart_.TJANoteDatas;
	double length = 0;
	int breaks = 0;
	for (size_t i = 0; i < notes.size(); ++i) {
		TJANoteData& note = notes[i];
		if (i > 0 && note.BpmchangeFlag) {
			note.JiroSegmentPx = length;
			length = 0;
			++breaks;
		}
		note.JiroBreakCount = breaks;
		length += (note.RelaTime + note.DelayTime) * note.BPM * JiroEnvironment::PxPerBpmSec;
	}
}

void TjaChartParser::PlaceJiroStops(bool newMeasure, double timingShift) {
	const int slots = newMeasure ? jiroPreviousSlots_ : (std::max)(1, barlinenote_);
	for (; jiroStopsPlaced_ < chart_.JiroScrollStops.size(); ++jiroStopsPlaced_) {
		auto& stop = chart_.JiroScrollStops[jiroStopsPlaced_];
		const double beat = JiroEnvironment::TruncateToMs(60. / stop.bpm);
		const double step = JiroEnvironment::TruncateToMs(beat * (4 * current_.Beat / slots));
		stop.start += timingShift - step + 0.005;
	}
}

void TjaChartParser::SetJiroStopTempos() {
	auto& stops = chart_.JiroScrollStops;
	std::erase_if(stops, [](const auto& stop) { return !std::isfinite(stop.start); });
	if (stops.empty()) { return; }

	// 段の中の停止には、ほかの段の BPMCHANGE は効かない
	auto affects = [this](const TJANoteData& change, const JiroScrollStop& stop) {
		const auto& blocks = chart_.BranchBlocks;
		if (stop.everyLane && change.BranchBlock >= 0 && blocks[(size_t)change.BranchBlock].group == blocks[(size_t)stop.block].group) {
			return change.BranchBlock == stop.block; // (後の段の変わり目は、最初の段のものの写し)
		}
		return stop.block < 0 || change.BranchBlock < 0 || blocks[(size_t)change.BranchBlock].branch == blocks[(size_t)stop.block].branch;
	};
	std::vector<const TJANoteData*> changes;
	for (const auto& note : chart_.TJANoteDatas) {
		if (note.BpmchangeFlag && std::isfinite(note.AbsTime)) { changes.push_back(&note); }
	}
	// 停止中に BPMCHANGE があると、次郎はその時刻を停止の開始点にする。
	for (auto& stop : stops) {
		stop.bpm = chart_.TJANoteDatas.front().BPM;
		for (const auto* change : changes) {
			if (!affects(*change, stop)) { continue; }
			if (stop.start <= change->AbsTime && change->AbsTime <= stop.start + stop.duration) {
				stop.start = change->AbsTime;
			}
			if (change->AbsTime <= stop.start) { stop.bpm = change->BPM; }
		}
	}
}

// "#START": 曲頭までの空白時間を決める
void TjaChartParser::Start() {
	chart_.BlankTime = (offset_ < 240 / current_.BPM) ? (240 / current_.BPM) - offset_ : 0;
	chart_.BlankTime += options_.SongBlankTimeSec;
	AddTime(offset_ + chart_.BlankTime + options_.SongOffsetSec);
	chart_.TJANoteDatas[0].BPM = current_.BPM;
	chart_.TJANoteDatas[0].RelaTime = current_.AbsTime;
}

void TjaChartParser::BmScroll(const std::string&) {
	if (!options_.Reproduces(GameEnvironment::Taikojiro)) { chart_.ScrollType = SCROLLType::BMScroll; }
}

void TjaChartParser::HbScroll(const std::string&) {
	if (!options_.Reproduces(GameEnvironment::Taikojiro)) { chart_.ScrollType = SCROLLType::HBScroll; }
}

void TjaChartParser::Scroll(const std::string& line) {
	scrollWritten_ = true;
	if (line.find("i") != std::string::npos) {
		// 複素数スクロール。譜面の虚部は上が正、画面座標の y は下が正なので、虚部は符号を反転して Scrolli に持つ。
		// TJAPlayer3 は読み取るときに虚部の符号が反転する (上が負) ので、TJAPlayer の再現では反転しない (+i が下向き)
		if (auto scroll = ChartSyntax::SplitComplexScroll(line)) {
			current_.Scroll = scroll->real == "" ? 0 : NumberParse::Double(Text::ExtractNumber(scroll->real));
			const double imag = scroll->imag == "" ? 1 : NumberParse::Double(Text::ExtractNumber(scroll->imag));
			const double chartImag = scroll->plus ? imag : -imag; // 譜面の表記の虚部 (上が正)
			current_.Scrolli = options_.Reproduces(GameEnvironment::TJAPlayer) ? chartImag : -chartImag;
		}
	}
	else {
		current_.Scroll = Number(line, 7);
		current_.Scrolli = 0;
	}
	KeepJiroLaneScroll();
}

// 今の #SCROLL を、読んでいる段 (分岐の外ならどの段も) の値として覚える
void TjaChartParser::KeepJiroLaneScroll() {
	current_.JiroLaneScroll = -1;
	for (const BranchType branch : { BranchType::Normal, BranchType::Expert, BranchType::Master }) {
		if (current_.IsBranch != BranchType::Null && current_.IsBranch != branch) { continue; }
		const size_t lane = JiroLaneScroll::LaneOf(branch);
		jiroLaneScroll_.x[lane] = current_.Scroll;
		jiroLaneScroll_.y[lane] = current_.Scrolli;
	}
}

// 太鼓さん次郎: 段に入ったら、その段の #SCROLL の続きから。分岐を出たら、どの段の続きかは演奏中の段で決まる (NoteTimeline)
void TjaChartParser::UseJiroLaneScroll() {
	if (!options_.Reproduces(GameEnvironment::Taikojiro)) { return; }
	const auto& [x, y] = jiroLaneScroll_;
	const size_t lane = JiroLaneScroll::LaneOf(current_.IsBranch);
	current_.Scroll = x[lane];
	current_.Scrolli = y[lane];
	current_.JiroLaneScroll = -1;
	const bool same = x[1] == x[0] && x[2] == x[0] && y[1] == y[0] && y[2] == y[0];
	if (current_.IsBranch != BranchType::Null || same || options_.ConstantSCROLL != 0) { return; }
	JiroLaneScroll scroll = jiroLaneScroll_;
	for (size_t k = 0; k < x.size(); ++k) {
		scroll.x[k] *= options_.AddSCROLL;
		scroll.y[k] *= options_.AddSCROLL;
	}
	current_.JiroLaneScroll = (int)chart_.JiroLaneScrolls.size();
	chart_.JiroLaneScrolls.push_back(scroll);
}

void TjaChartParser::BpmChange(const std::string& line) {
	if (jiroLanes_.following) { return; }
	// 太鼓さん次郎の再現のときだけ、次郎と同じく行の先頭の決まった文字数の中から、引数の先頭の数を読む (読めなければ無視)。
	// それ以外の環境では、それまでの TMG と同じく引数全体から読む (読めなければエラー)
	const std::optional<double> bpm = options_.Reproduces(GameEnvironment::Taikojiro)
		? JiroCommandNumber(line, 10, JiroEnvironment::CommandLineChars)
		: std::optional<double>(Number(line, 10));
	if (bpm) {
		current_.BPM = *bpm;
		current_.BpmchangeFlag = true;
	}
}

void TjaChartParser::Measure(const std::string& line) {
	if (options_.Reproduces(GameEnvironment::Taikojiro)) {
		// 次郎と同じく C の sscanf の "%lf/%d" のように読む: 分子 (前の空白は飛ばす)、すぐ後に '/'、分母 (前の空白は飛ばす)
		std::string_view argument = SkipSpaces(JiroArgument(line, 8, JiroEnvironment::CommandLineChars));
		double numerator = 0;
		int denominator = 0;
		int read = 0;
		if (const size_t used = NumberParse::PrefixFloat(argument, numerator); used > 0) {
			read = 1;
			argument.remove_prefix(used);
			if (!argument.empty() && argument.front() == '/' && NumberParse::PrefixInteger(SkipSpaces(argument.substr(1)), denominator) > 0) {
				read = 2;
			}
		}
		if (read < 1 || (read == 2 && denominator == 0)) { return; }
		// 分母まで変換できた場合だけ更新する。分母が無ければ (固定長の欄で途中まで切れた場合も)、次郎は前の分母を使う。
		if (read == 2) { jiroMeasureDenominator_ = static_cast<unsigned int>(denominator); }
		const double beat = numerator / jiroMeasureDenominator_;
		if (jiroLanes_.following) {
			const JiroBranchTimeline::Bar* lead = jiroLanes_.Current();
			if (lead == nullptr || !lead->measured || lead->beat != beat) { return; }
		}
		current_.Beat = beat;
		jiroLanes_.measured = true;
		return;
	}
	const auto beat = Text::Split(ArgumentText(line, 8), '/');
	current_.Beat = NumberParse::Double(Text::ExtractNumber(beat.at(0))) / NumberParse::Double(Text::ExtractNumber(beat.at(1)));
}

void TjaChartParser::Delay(const std::string& line) {
	if (jiroLanes_.following) { return; }
	// BpmChange と同じく、行の先頭の決まった文字数の中から読むのは太鼓さん次郎の再現のときだけ
	const std::optional<double> argument = options_.Reproduces(GameEnvironment::Taikojiro)
		? JiroCommandNumber(line, 6, JiroEnvironment::DelayLineChars)
		: std::optional<double>(Number(line, 6));
	if (!argument) { return; }
	const double delay = JiroSeconds(*argument);
	if (options_.Reproduces(GameEnvironment::Taikojiro) && delay > 0 && chart_.ScrollType != SCROLLType::Normal) {
		chart_.JiroScrollStops.push_back({ current_.AbsTime, delay, current_.BPM, current_.BranchBlock, jiroLanes_.on });
	}
	AddTime(delay);
	LastNote().DelayTime += delay;
}

void TjaChartParser::Section(const std::string&) {
	current_.Section = true;
}

void TjaChartParser::LevelHold(const std::string&) {
	current_.LevelHold = true;
}

void TjaChartParser::BranchStart(const std::string& line) {
	const auto args = Text::Split(ArgumentText(line, 12), ',');
	BranchData item;
	switch (args.at(0)[0]) {
	case 'p': item.Type = IfBranchType::Parfect; break;
	case 'r': item.Type = IfBranchType::Roll; break;
	case 's': item.Type = IfBranchType::Score; break;
	}
	if (item.Type != IfBranchType::Null) {
		item.ExpertBranch = NumberParse::Double(args.at(1));
		item.MasterBranch = NumberParse::Double(args.at(2));
	}
	branchcount_ = 0;
	item.AbsTime = chart_.BarlineDatas.back().AbsTime - 0.150; // 分岐する小節の 150ms 前に判定
	item.StartTime = current_.AbsTime;
	if (options_.Reproduces(GameEnvironment::Taikodaijiro)) {
		// 太鼓さん大次郎は #BRANCHSTART の 1 小節前 (#BRANCHSTART の直前の小節の頭 = 直前の小節線) に分岐を決める (段の切り替えもそこから)。
		// ただし書かれた順に決めるので、前に書かれた #BRANCHSTART より先には決めない (負の #DELAY で直前の小節線が前へ出たときなど)。
		// 確かめた方法: 太鼓さん大次郎の録画で、段が切り替わる時刻と合う (#BPMCHANGE の直後の #BRANCHSTART でも、
		// その BPM の 1 小節ではなく直前の小節の頭で切り替わる)
		item.AbsTime = chart_.BarlineDatas.back().AbsTime;
		if (!chart_.BranchDatas.empty()) { item.AbsTime = (std::max)(item.AbsTime, chart_.BranchDatas.back().AbsTime); }
	}
	item.Start = true;
	item.BranchFlag = true;
	chart_.BranchDatas.push_back(item);
	if (options_.Reproduces(GameEnvironment::Taikodaijiro)) { daijiroGroups_.emplace_back(); }
	nowbranchstartflag_ = true;
	branchstartfindflag_ = true;
	branchaddtime_ = 0;
}

void TjaChartParser::BranchNormal(const std::string&) {
	if (nowbranchstartflag_) { EnterBranch(BranchType::Normal); }
}

void TjaChartParser::BranchExpert(const std::string&) {
	if (nowbranchstartflag_) { EnterBranch(BranchType::Expert); }
}

void TjaChartParser::BranchMaster(const std::string&) {
	if (nowbranchstartflag_) { EnterBranch(BranchType::Master); }
}

void TjaChartParser::BranchEnd(const std::string&) {
	if (!nowbranchstartflag_) { return; }
	LeaveJiroLanes();
	if (branchcount_ == 0) { current_.BranchStart = true; }
	current_.IsBranch = BranchType::Null;
	current_.BranchBlock = -1;
	current_.DaijiroRange = -1;
	UseJiroLaneScroll();
	nowbranchstartflag_ = false;
	branchaddtime_ = 0;
	branchcount_ = 0;
}

// #N / #E / #M : 分岐開始時点の雛形に戻してから、その分岐のノーツを読み始める
void TjaChartParser::EnterBranch(BranchType branch) {
	if (jiroLanes_.on && branchcount_ == 1) {
		jiroLeadEnd_ = current_;
		jiroLeadEndLow_ = absTimeLow_;
		jiroLeadEndDelay_ = jiro_;
		jiroLanes_.following = true;
	}
	jiroLanes_.EnterLane();
	if (branchcount_ != 0) { PlaceLaneEndEvents(); }
	if (branchcount_ == 0) {
		branchBase_ = current_;
		branchBaseLow_ = absTimeLow_;
		jiroBranchBase_ = jiro_;
		daijiroBaseBarlineOff_ = nowbarlineoffflag_;
	}
	const double keepBeat = current_.Beat;
	current_ = branchBase_;
	absTimeLow_ = branchBaseLow_;
	jiro_ = jiroBranchBase_;
	// 太鼓さん大次郎は、2 つ目以降のまとまりでも #MEASURE を前のまとまりの最後の値のまま引き継ぐ (ほかの状態は、#BARLINEOFF も含めて分岐の開始に戻る)。
	// 確かめた方法: 太鼓さん大次郎の録画で、#MEASURE を書かないまとまり ("8,") が前のまとまりの極小の #MEASURE の長さになり、
	// 後のノーツが 1 小節分早く来る。まとまりごとに #MEASURE を書いている譜面では変わらない
	if (branchcount_ != 0 && options_.Reproduces(GameEnvironment::Taikodaijiro)) {
		current_.Beat = keepBeat;
		nowbarlineoffflag_ = daijiroBaseBarlineOff_;
	}
	if (branchcount_ != 0) { LastNote().RelaTime += -branchaddtime_; }
	if (branchcount_ == 0) { current_.BranchStart = true; }
	current_.IsBranch = branch;
	UseJiroLaneScroll();
	current_.BranchBlock = (int)chart_.BranchBlocks.size();
	chart_.BranchBlocks.push_back({ (int)chart_.BranchDatas.size() - 1, branch });
	branchaddtime_ = 0;
	++branchcount_;
	if (options_.Reproduces(GameEnvironment::Taikodaijiro) && !daijiroGroups_.empty()) {
		DaijiroBlock block;
		block.branch = branch;
		daijiroGroups_.back().push_back(std::move(block));
		// 見えるかがまとめて決まる範囲: 前のまとまりと同じ記号なら、#BRANCHSTART をまたいでも続ける
		if (daijiroRange_ < 0 || chart_.DaijiroRanges[(size_t)daijiroRange_].Branch != branch) {
			daijiroRange_ = (int)chart_.DaijiroRanges.size();
			chart_.DaijiroRanges.emplace_back().Branch = branch;
		}
		current_.DaijiroRange = daijiroRange_;
	}
}

// 段の最後の音符の後に書いたゴーゴーなどは、次の段に入ると雛形ごと失われるので、その段の終わりに空白の音符を置いて付ける
void TjaChartParser::PlaceLaneEndEvents() {
	if (current_.GOGOFlag == GOGOTime::Null && current_.JPOSFlag == 0 && !current_.Section && !current_.LevelHold) { return; }
	TJANoteData blank = current_;
	blank.Type = '0';
	blank.RelaTime = 0;
	blank.Barline = false;
	blank.BranchStart = false;
	blank.BPM = LastNote().BPM; // (段の終わりの #BPMCHANGE は、効く音符が無い)
	blank.BpmchangeFlag = false;
	chart_.TJANoteDatas.push_back(blank);
}

void TjaChartParser::MoveTo(double time, double low) {
	const double moved = (time - current_.AbsTime) + (low - absTimeLow_);
	current_.AbsTime = time;
	absTimeLow_ = low;
	if (!std::isfinite(moved) || moved == 0) { return; }
	LastNote().RelaTime += moved;
	if (nowbranchstartflag_) { branchaddtime_ += moved * (current_.BPM > 0 ? 1 : -1); }
}

void TjaChartParser::PlaceJiroTempoMarks(double until) {
	const JiroBranchTimeline::Bar* lead = jiroLanes_.Current();
	if (lead == nullptr) { return; }
	for (size_t& next = jiroLanes_.applied; next < lead->changes.size() && lead->changes[next].at < until - JiroBranchTimeline::kSamePlace; ++next) {
		MoveTo(lead->time + lead->Elapsed(lead->changes[next].at), lead->timeLow);
		current_.BPM = lead->changes[next].bpm;
		TJANoteData mark;
		mark.AbsTime = current_.AbsTime;
		mark.BPM = options_.ConstantBPM != 0 ? options_.ConstantBPM : current_.BPM;
		mark.Beat = current_.Beat;
		mark.BpmchangeFlag = true;
		mark.LyricIndex = current_.LyricIndex;
		mark.IsBranch = current_.IsBranch;
		mark.BranchBlock = current_.BranchBlock;
		chart_.TJANoteDatas.push_back(mark);
	}
}

void TjaChartParser::RecordJiroLead(bool newMeasure, bool emptyBar) {
	if (newMeasure) {
		jiroLanes_.bars.push_back({ current_.AbsTime, absTimeLow_, current_.BPM, current_.Beat, jiroLanes_.measured });
		jiroLanes_.measured = false;
		jiroLanes_.slot = 0;
	}
	if (jiroLanes_.bars.empty()) { return; }
	const int slots = emptyBar ? 1 : (std::max)(1, barlinenote_);
	if (current_.BpmchangeFlag) { jiroLanes_.bars.back().changes.push_back({ (double)jiroLanes_.slot / slots, current_.BPM }); }
	++jiroLanes_.slot;
}

TjaChartParser::JiroPlace TjaChartParser::FollowJiroLead(bool newMeasure, bool emptyBar) {
	const JiroBranchTimeline::Bar* lead = jiroLanes_.Current();
	const int slots = emptyBar ? 1 : (std::max)(1, barlinenote_);
	if (newMeasure) {
		jiroLanes_.slot = 0;
		jiroLanes_.applied = 0;
		// (最初の段より長い段は、最初の段の終わりから続く)
		if (lead != nullptr) { MoveTo(lead->time, lead->timeLow); }
		else if (jiroLanes_.bar == jiroLanes_.bars.size()) {
			MoveTo(jiroLeadEnd_.AbsTime, jiroLeadEndLow_);
			current_.BPM = jiroLeadEnd_.BPM;
			current_.BpmchangeFlag = jiroLeadEnd_.BpmchangeFlag;
		}
		if (jiroLanes_.bar > 0) { chart_.BarlineDatas.back().Length = current_.AbsTime - chart_.BarlineDatas.back().AbsTime; }
	}
	if (lead == nullptr) {
		const double step = 240. / current_.BPM * current_.Beat / slots;
		return { step, step * jiroLanes_.slot++ };
	}

	// 位置は、最初の段の小節の長さに対する割合。この段の拍子が違えば、その拍子で置く
	const double ratio = lead->beat != 0 && lead->beat != current_.Beat ? current_.Beat / lead->beat : 1;
	const double at = ratio * jiroLanes_.slot / slots;
	PlaceJiroTempoMarks(at);
	if (jiroLanes_.applied < lead->changes.size() && lead->changes[jiroLanes_.applied].at <= at + JiroBranchTimeline::kSamePlace) {
		current_.BPM = lead->changes[jiroLanes_.applied++].bpm;
		current_.BpmchangeFlag = true;
	}
	const double elapsed = lead->Elapsed(at);
	MoveTo(lead->time + elapsed, lead->timeLow);
	return { lead->Elapsed(ratio * jiroLanes_.slot++ / slots + ratio / slots) - elapsed, lead->SinceChange(at) };
}

void TjaChartParser::LeaveJiroLanes() {
	if (jiroLanes_.following) {
		jiroLanes_.following = false;
		const bool last = jiroLanes_.bar > 0 && jiroLanes_.bar == jiroLanes_.bars.size();
		MoveTo(jiroLeadEnd_.AbsTime, jiroLeadEndLow_);
		if (last) { chart_.BarlineDatas.back().Length = current_.AbsTime - chart_.BarlineDatas.back().AbsTime; }
		current_.BPM = jiroLeadEnd_.BPM;
		current_.Beat = jiroLeadEnd_.Beat;
		current_.BpmchangeFlag = jiroLeadEnd_.BpmchangeFlag;
		jiro_ = jiroLeadEndDelay_;
	}
	jiroLanes_.on = false;
}

void TjaChartParser::BarlineOff(const std::string&) {
	nowbarlineoffflag_ = true;
}

void TjaChartParser::BarlineOn(const std::string&) {
	nowbarlineoffflag_ = false;
}

void TjaChartParser::GogoStart(const std::string&) {
	current_.GOGOFlag = GOGOTime::GOGOStart;
}

void TjaChartParser::GogoEnd(const std::string&) {
	current_.GOGOFlag = GOGOTime::GOGOEnd;
}

void TjaChartParser::Sudden(const std::string& line) {
	current_.SuddenFlag = 2;
	const auto args = Text::Split(ArgumentText(line, 7), ' ');
	// ("inf" も読む。"#SUDDEN 0.1 inf" は、0.1 秒前に出て、止まらずに動く)
	current_.SuddenSpawnSec = ChartSyntax::TjaReal(args.at(0));
	current_.SuddenMotionSec = ChartSyntax::TjaReal(args.at(1));
	if (options_.Reproduces(GameEnvironment::TJAPlayer) || options_.Reproduces(GameEnvironment::OpenTaiko)) {
		// TJAPlayer3・OpenTaiko: 出現と停止は別々に効く。1ms に満たない値 (0 など) は指定なし (OpenTaiko の SetChipSudden。
		// TJAPlayer3 は ms の整数で持つ)。負の値もそのまま使う (判定の時刻より後に出る・動き出す)。
		//   両方なし: SUDDEN をやめる。出現がなし: 初めから見えていて、止まっている。停止がなし: 出現したらすぐ動く (止まらない)。
		//   停止だけがなしなら、この後の連打・風船は見えない (SuddenFlag 3。TJAPlayer3 の不具合を OpenTaiko も残している。
		//   連打・風船の始点のほかは、置くときに 2 にする (CommitNote))
		const auto given = [](double sec) { return !(std::abs(std::trunc(sec * 1000)) < 1); };
		const bool spawn = given(current_.SuddenSpawnSec);
		const bool motion = given(current_.SuddenMotionSec);
		if (!spawn && !motion) {
			current_.SuddenFlag = 0;
		}
		else if (!spawn) {
			current_.SuddenFlag = 1;
		}
		else if (!motion) {
			current_.SuddenMotionSec = current_.SuddenSpawnSec;
			current_.SuddenFlag = 3;
		}
		return;
	}
	// 0 以下かどうかも、読み取った数で決める ("#SUDDEN 2s 1s" の "2s" をそのまま数として読もうとしない)
	if (current_.SuddenSpawnSec <= 0 || current_.SuddenMotionSec <= 0) {
		current_.SuddenFlag = 0;
		current_.SuddenSpawnSec = 0;
		current_.SuddenMotionSec = 0;
	}
}

void TjaChartParser::JposScroll(const std::string& line) {
	current_.JPOSFlag = 2;
	const auto args = Text::Split(ArgumentText(line, 11), ' ');
	current_.JPOSMotionSec = ChartSyntax::TjaReal(args.at(0));
	// 距離 (px)。複素数なら虚部で縦にも動かす ("0-25i"。TJAPlayer3 v1.6・OpenTaiko)
	const auto [x, y] = ChartSyntax::TjaComplex(args.at(1));
	// 向き: 1 なら書いた向きのまま (正なら右・下)、0 なら逆 (#SCROLL の音符が流れていく向き)。省くと 0 (OpenTaiko)
	const bool forward = args.size() >= 3 && ChartSyntax::TjaReal(args[2]) == 1;
	current_.JPOSMotionPx_x = forward ? x : -x;
	current_.JPOSMotionPx_y = forward ? y : -y;
}

void TjaChartParser::Lyric(const std::string& line) {
	current_.LyricIndex = chart_.AddLyric(ArgumentText(line, 6));
}

// ------------------------------------------------------------
// ノーツ行 ("1020,")
// ------------------------------------------------------------

ChartResult<void> TjaChartParser::ReadNoteLine(const ChartSource& source, int lineIndex, int endLine) {
	noteSourceLine_ = lineIndex;
	// 音符の数字も ',' も無い行 (空の行など) では、小節の先読みを始めない。
	// (次郎の再現は先読みで #MEASURE を当てるので、空の行から始めると、その先の #N・#E・#M をまたいで別の段の拍子を当ててしまい、
	//  その段に入るときに分岐の始めの拍子へ戻される。その分岐の時刻がずれ、後ろの逆走のダミーの位置もずれる)
	const std::string_view text = source.Line(lineIndex);
	if (std::none_of(text.begin(), text.end(), [](char c) { return (c >= '0' && c <= '9') || c == ','; })) { return {}; }
	// 小節の頭なら、小節末の ',' までにノーツ文字がいくつあるか先読みする
	// (BaseTaikoProject の「',' までためてから時刻を割り振る」のと同じ結果になる)
	if (!readbarflag_) {
		readbarflag_ = true;
		bool barEnd = false;
		for (int j = lineIndex; j < endLine; ++j) {
			const std::string_view ahead = source.Line(j);
			if (ahead.find("#") != std::string_view::npos) {
				if (options_.Reproduces(GameEnvironment::Taikojiro)) {
					if (ChartSyntax::IsCommand(ahead, "#MEASURE")) {
						try { Measure(std::string(ahead)); }
						catch (const std::exception&) {
							return source.Diagnose(ChartError::ParseError, j, 8).Message(TrKey("{0} の引数を読めません"), { "#MEASURE" });
						}
					}
					else if (ChartSyntax::IsCommand(ahead, "#BARLINEOFF")) { nowbarlineoffflag_ = true; }
					else if (ChartSyntax::IsCommand(ahead, "#BARLINEON")) { nowbarlineoffflag_ = false; }
				}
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

	const std::string_view line = source.Line(lineIndex);
	for (char c : line) {
		const bool isNote = c >= '0' && c <= '9';
		const bool isBarEnd = c == ',';
		const bool emptyBar = barlinenote_ == 0; // ノーツ文字が無い小節は 1 小節分の空白として扱う
		// (音符の数字でも ',' でもない文字は読み飛ばす。空の小節で文字ごとに 1 小節を置かないように)
		if (!(isNote || isBarEnd)) { continue; }

		if (!isBarEnd || emptyBar) { CommitNote(c, emptyBar); }

		if (isBarEnd) {
			// 最後の文字とコンマの間の #DELAY も、この小節の拍子・分割数で配置する。
			if (jiroStopsPlaced_ < chart_.JiroScrollStops.size()) {
				const double lag = jiro_.chunk - JiroEnvironment::TruncateToMs(jiro_.chunk);
				PlaceJiroStops(false, -lag);
			}
			if (jiroLanes_.following) { PlaceJiroTempoMarks(1); }
			++jiroLanes_.bar;
			readbarflag_ = false;
			barClosed_ = true;
			jiroPreviousSlots_ = (std::max)(1, barlinenote_);
			barlinenote_ = 0;
			break;
		}
	}
	return {};
}

// 太鼓さん次郎の BPMCHANGE によるズレ (JiroDelay を参照)。ノーツを置く前に呼ぶ
void TjaChartParser::ApplyJiroBpmDelay(bool newMeasure) {
	// かたまりの区切り: 小節の頭と、BPMCHANGE が掛かるノーツ
	const bool change = current_.BpmchangeFlag;
	if (!newMeasure && !change) { return; }
	// 新しいかたまりのノーツは、かたまりの頭から数え直す
	jiro_.chunkSlots = 0;
	// ミリ秒未満 (0 に近い側へ切り捨てた残り。旧実装の (long) と同じく負の長さでも 0 の方へ)
	auto fraction = [](double time) { return time - JiroEnvironment::TruncateToMs(time); };
	double cut = 0;
	// 今のかたまりを閉じる: 区間の最初のかたまりならその長さを切り捨て、2 つ目以降なら区間の長さに足す
	if (jiro_.firstChunk) { cut += fraction(jiro_.chunk); }
	else if (jiro_.active) { jiro_.span += jiro_.chunk; }
	jiro_.firstChunk = false;
	jiro_.chunk = 0;
	// ここで BPMCHANGE が掛かるなら、前の区間の残りを切り捨てて新しい区間を始める
	if (change) {
		if (jiro_.active) { cut += fraction(jiro_.span); }
		jiro_.active = true;
		jiro_.firstChunk = true;
		jiro_.span = 0;
	}
	if (cut == 0) { return; }
	// 切り捨てた分だけ、これから置くノーツを早める (直前に置いたノーツの間隔も合わせて縮める)
	AddTime(-cut);
	if (!chart_.TJANoteDatas.empty()) { LastNote().RelaTime -= cut; }
	if (nowbranchstartflag_) { branchaddtime_ -= cut * (current_.BPM > 0 ? 1 : -1); }
}

// current_.AbsTime に value を足す。足した値の正確な和を、上位 (current_.AbsTime) と下位 (absTimeLow_) の 2 つの double で持つ
// (TwoSum で丸め誤差を取り出し、下位に足してから上位に戻す)。値が無限大・NaN になったら下位は 0 にする
void TjaChartParser::AddTime(double value) {
	const double a = current_.AbsTime;
	const double sum = a + value;
	if (!std::isfinite(sum)) {
		current_.AbsTime = sum;
		absTimeLow_ = 0;
		return;
	}
	const double bv = sum - a;
	const double error = (a - (sum - bv)) + (value - bv); // a + value - sum (正確)
	const double low = absTimeLow_ + error;
	const double high = sum + low;
	absTimeLow_ = low - (high - sum);
	current_.AbsTime = high;
}

// 1 文字分のノーツを確定させて current_ を次の位置へ進める
void TjaChartParser::CommitNote(char type, bool emptyBar) {
	const bool newMeasure = barlinecount_[0] != barlinecount_[1];
	const bool followsLead = jiroLanes_.following; // (太鼓さん次郎の分岐の、後の段)
	const JiroPlace followed = followsLead ? FollowJiroLead(newMeasure, emptyBar) : JiroPlace();
	const double unroundedTime = current_.AbsTime;
	if (options_.Reproduces(GameEnvironment::Taikojiro) && !followsLead) { ApplyJiroBpmDelay(newMeasure); }
	const double barTime = 240. / current_.BPM * current_.Beat;
	const double noteTime = barTime / (barlinenote_ == 0 ? 1 : barlinenote_);
	const double step = followsLead ? followed.step : !emptyBar ? noteTime : barTime;
	if (jiroLanes_.on && !followsLead) { RecordJiroLead(newMeasure, emptyBar); }
	current_.RelaTime = step;
	jiro_.chunk += step;

	// 新しい小節の 1 個目なら小節線を置く
	if (newMeasure) {
		barlinecount_[1] = barlinecount_[0];
		barClosed_ = false;
		slotSpans_.Close(chart_.BarlineDatas.back());
		BarlineData barline;
		barline.AbsTime = current_.AbsTime;
		barline.SourceLine = noteSourceLine_;
		barline.FirstNote = (int)chart_.TJANoteDatas.size();
		barline.Beat = current_.Beat;
		chart_.BarlineDatas.push_back(barline);
		current_.Barline = !nowbarlineoffflag_;
	}

	current_.Type = type;

	// 何も起きない空白は独立したノーツにせず、直前のノーツの間隔に足し込む
	const bool removeflag =
		!current_.Barline &&
		!current_.BpmchangeFlag &&
		current_.GOGOFlag == GOGOTime::Null &&
		current_.Type == '0' &&
		current_.JPOSFlag == 0 &&
		current_.LyricIndex == 0 &&
		current_.DelayTime == 0 &&
		!current_.BranchStart &&
		!current_.Section &&
		!current_.LevelHold;

	if (!removeflag) {
		chart_.TJANoteDatas.push_back(current_);
		// (出現だけを指定した #SUDDEN (TJAPlayer3・OpenTaiko) で見えないままにするのは、連打・風船の始点だけ。
		// 連打は始点が終点まで描くので、終点はほかのノーツと同じに出現・動き出す)
		TJANoteData& placed = chart_.TJANoteDatas.back();
		if (placed.SuddenFlag == 3 && !IsRollOrBalloonType(type)) { placed.SuddenFlag = 2; }
	}
	else {
		LastNote().RelaTime += current_.RelaTime;
	}
	if (options_.Reproduces(GameEnvironment::Taikojiro)) {
		// 空白を詰める前の譜面上の分割位置を基準に停止を配置する。
		const double offset = followsLead ? followed.offset : barTime * ((double)jiro_.chunkSlots / (barlinenote_ == 0 ? 1 : barlinenote_));
		const double lag = std::isfinite(offset) ? offset - JiroEnvironment::TruncateToMs(offset) : 0;
		if (jiroStopsPlaced_ < chart_.JiroScrollStops.size()) {
			PlaceJiroStops(newMeasure, current_.AbsTime - unroundedTime - lag);
		}
		// 次郎はかたまりの i 文字目を floor(小節の時間 × (i / N)) に置く。切り捨てる 1ms 未満を覚えておく (空白の 0 も 1 文字に数える)
		if (!removeflag) {
			jiroNoteLag_.resize(chart_.TJANoteDatas.size(), 0.0);
			jiroNoteLag_.back() = lag;
		}
		++jiro_.chunkSlots;
	}

	const double start = current_.AbsTime;
	AddTime(step);
	if (!barClosed_) {
		// (今の小節の文字ごとの時刻と長さ。譜面エディター用)
		slotSpans_.Add(start, start + step);
		if (chart_.BarlineDatas.size() > 1) { chart_.BarlineDatas.back().Length = current_.AbsTime - chart_.BarlineDatas.back().AbsTime; }
	}

	if (nowbranchstartflag_) {
		branchaddtime_ += current_.RelaTime * (current_.BPM > 0 ? 1 : -1);
	}

	// 1 回きりのフラグを下ろす
	current_.Barline = false;
	current_.GOGOFlag = GOGOTime::Null;
	current_.BpmchangeFlag = false;
	current_.BranchStart = false;
	current_.Section = false;
	current_.LevelHold = false;
	current_.JPOSFlag = 0;
	current_.JPOSMotionSec = 0;
	current_.JPOSMotionPx_x = 0;
	current_.JPOSMotionPx_y = 0;

	// 置いたノーツへの後処理
	TJANoteData& last = LastNote();
	if (!removeflag && !last.DummyFlag && (last.IsBranch == BranchType::Null || last.IsBranch == BranchType::Normal) && (last.Type >= '1' && last.Type <= '4')) {
		++noteCount_;
	}
	if (!removeflag && last.Type >= '1' && last.Type <= '4') {
		if (last.IsBranch == BranchType::Null) { ++commonNoteCount_; }
		else if (last.IsBranch == BranchType::Master) { ++masterNoteCount_; }
	}
	if (!removeflag && options_.RandomRate * 10000 > Random(999999)) {
		// ドンとカッを入れ替える
		last.Type = last.Type == '1' ? '2' : last.Type == '2' ? '1' : last.Type == '3' ? '4' : last.Type == '4' ? '3' : last.Type;
	}
	if (!removeflag) {
		last.Scroll *= options_.AddSCROLL;
		last.Scrolli *= options_.AddSCROLL;
	}
	if (options_.ConstantBPM != 0) {
		last.BPM = options_.ConstantBPM;
	}
	if (options_.ConstantSCROLL != 0) {
		last.Scroll = options_.ConstantSCROLL;
		last.Scrolli = 0;
	}

	// 連打・風船の始点と終点を結ぶ
	if (!removeflag) {
		const ChartParseCommon::OpenRolls::Result roll = openRolls_.Read(chart_.TJANoteDatas);
		if (options_.Reproduces(GameEnvironment::Taikodaijiro)) {
			RecordDaijiroElements((int)chart_.TJANoteDatas.size() - 1, roll.start, roll.end);
		}
	}
}

// ------------------------------------------------------------
// 太鼓さん大次郎の重なり (EnvironmentMode = Taikodaijiro。DaijiroEnvironment)
// ------------------------------------------------------------

void TjaChartParser::RecordDaijiroElements(int index, bool rollStart, bool rollEnd) {
	const TJANoteData& note = chart_.TJANoteDatas[index];
	const bool element = note.Barline || (note.Type >= '1' && note.Type <= '9');
	// 分岐の中 (#N / #E / #M のまとまり) のノーツだけ
	if (!nowbranchstartflag_ || note.IsBranch == BranchType::Null || daijiroGroups_.empty() || daijiroGroups_.back().empty()) {
		if (element) { daijiroRange_ = -1; } // 分岐の外の要素が入ると、見えるかがまとめて決まる範囲は切れる
		return;
	}
	if (element) { chart_.DaijiroRanges[(size_t)note.DaijiroRange].LastTime = note.AbsTime; }
	DaijiroBlock& block = daijiroGroups_.back().back();
	// 小節線とノーツは区別せずに数える (同じ位置なら小節線が先)
	if (note.Barline) { block.elements.push_back(DaijiroMember{ index, true }); }
	if (!(note.Type >= '1' && note.Type <= '9')) { return; }
	if (rollEnd && block.openRoll) {
		block.openRoll = false; // 連打の終点: 始点と 1 個
		return;
	}
	block.elements.push_back(DaijiroMember{ index, false });
	if (rollStart) { block.openRoll = true; }
}

// TJAPlayer3 の SUDDEN の連打・風船: 終点は始点と一緒に出現し、止まり、動き出す
// (止まっている間も連打の長さはそのまま。終点の位置 = 始点の止まる位置 + 始点から終点までの長さ)。
// 終点の出現・停止の秒を「始点の値 + 始点から終点までの秒」にすると、同じ時刻に切り替わり、止まる位置もそうなる
void TjaChartParser::LinkSuddenRollEnds() {
	auto& notes = chart_.TJANoteDatas;
	for (size_t i = 0; i < notes.size(); ++i) {
		const TJANoteData& head = notes[i];
		const bool roll = IsRollOrBalloonType(head.Type);
		if (!roll || head.SuddenFlag == 0 || head.RollEndIndex <= i || head.RollEndIndex >= notes.size()) { continue; }
		TJANoteData& end = notes[head.RollEndIndex];
		const double length = end.AbsTime - head.AbsTime;
		end.SuddenFlag = head.SuddenFlag;
		end.SuddenSpawnSec = head.SuddenSpawnSec + length;
		end.SuddenMotionSec = head.SuddenMotionSec + length;
	}
}

int TjaChartParser::DaijiroScoreNotes() const {
	return !scoreInitWritten_ && masterNoteCount_ > 0 ? commonNoteCount_ + masterNoteCount_ : noteCount_;
}

void TjaChartParser::ListDaijiroBarlines() {
	const auto& notes = chart_.TJANoteDatas;
	auto& bars = chart_.DaijiroBarlineNotes;
	for (size_t i = 0; i < notes.size(); ++i) {
		if (notes[i].Barline) { bars.push_back((int)i); }
	}
	std::stable_sort(bars.begin(), bars.end(), [&](int a, int b) { return notes[(size_t)a].AbsTime < notes[(size_t)b].AbsTime; });
}

void TjaChartParser::BuildDaijiroSlots() {
	const auto& notes = chart_.TJANoteDatas;
	// 要素の時刻。連打・風船 (始点と終点で 1 個) は終点の時刻で数える (重なる順・重なり先を決めるとき)。
	// 確かめた方法: 負のスクロールの連打が、先に書かれた 8 より始点は前・終点は後ろにある譜面で、
	// 太鼓さん大次郎の録画では 8 が消えてから連打が見える (連打が先に見えるのは、始点の時刻で並べたとき)
	auto timeOf = [&](const DaijiroMember& member) {
		const TJANoteData& note = notes[member.note];
		const bool hasEnd = !member.barline && IsRollOrBalloonType(note.Type) &&
			note.RollEndIndex > (unsigned)member.note && note.RollEndIndex < notes.size();
		return hasEnd ? notes[note.RollEndIndex].AbsTime : note.AbsTime;
	};
	std::vector<char> member(notes.size(), 0);
	for (const auto& group : daijiroGroups_) {
		for (const BranchType branch : { BranchType::Normal, BranchType::Expert, BranchType::Master }) {
			// 同じ分岐記号のまとまり (書かれた順)
			// 要素はまとまりの中で書かれた順に数える (負の #DELAY で後に書いた要素が前の時刻に来ても並べ替えない。
			// 時刻順に並べ替えると、負の #DELAY を使った連打の列が太鼓さん大次郎の録画と合わなくなる)
			std::vector<std::vector<DaijiroMember>> blocks;
			for (const auto& block : group) {
				if (block.branch == branch) { blocks.push_back(block.elements); }
			}
			if (blocks.size() < 2) { continue; }
			size_t count = 0;
			for (const auto& block : blocks) { count = (std::max)(count, block.size()); }
			for (size_t i = 0; i < count; ++i) {
				std::vector<DaijiroMember> elements;
				for (const auto& block : blocks) {
					if (i < block.size()) { elements.push_back(block[i]); }
				}
				if (elements.size() < 2) { continue; }
				// 重なり先: 時刻が一番後ろのもの (同じ時刻が複数なら、後に書かれたまとまりのもの)
				size_t target = 0;
				for (size_t k = 1; k < elements.size(); ++k) {
					if (timeOf(elements[k]) >= timeOf(elements[target]) - DaijiroEnvironment::SameTimeEpsilon) { target = k; }
				}
				const double targetTime = timeOf(elements[target]);
				// 重なるもの: 重なり先より時刻が前のもの (時刻が同じものは重ならない)。時刻順
				DaijiroSlot slot;
				for (size_t k = 0; k < elements.size(); ++k) {
					if (k != target && timeOf(elements[k]) < targetTime - DaijiroEnvironment::SameTimeEpsilon) { slot.members.push_back(elements[k]); }
				}
				if (slot.members.empty()) { continue; }
				std::stable_sort(slot.members.begin(), slot.members.end(),
					[&](const DaijiroMember& a, const DaijiroMember& b) { return timeOf(a) < timeOf(b); });
				slot.members.push_back(elements[target]);
				const int id = (int)chart_.DaijiroSlots.size();
				for (const DaijiroMember& m : slot.members) {
					TJANoteData& note = chart_.TJANoteDatas[m.note];
					(m.barline ? note.DaijiroBarlineSlot : note.DaijiroNoteSlot) = id;
					member[m.note] = 1;
				}
				chart_.DaijiroSlots.push_back(std::move(slot));
			}
		}
	}
	for (size_t i = 0; i < member.size(); ++i) {
		if (member[i]) { chart_.DaijiroMemberNotes.push_back((int)i); }
	}
}

} // namespace tmg
