// 譜面エディター: ノーツエディター (1 次元。時間軸の上で音符を置く・消す) と、GUI のエディターが譜面を書き換えるときの共通の処理
#include "EditorUi/ChartEditor.h"
#include "App/GameContext.h"
#include "EditorUi/ChartEditorUi.h"

#if TMG_EDITOR
#include "EditorUi/ChartEditorDraw.h"
#include "Chart/ChartCommand.h"
#include "Chart/TempoCurve.h"
#include "Editor/EditorKeys.h"
#include "Gui/TextEditor.h"
#include "Util/Text.h"
#include <numeric>

namespace tmg {

namespace {

// よく使う分割数 (ボタン。ほかの数は入力する)
constexpr int kDivisionPresets[] = { 4, 8, 12, 16, 24, 32, 48 };
constexpr int kBeatsPerMeasure = 4; // 拍で出すとき (osu! 風) の 1 小節の拍の数 (4/4 として数える)

// 分割数の出し方: 拍で出す (osu! 風: 1 小節の 16 等分 = 1/4) なら "1/N"、割り切れなければ "÷分割数"
std::string DivisionLabel(int division, bool beats) {
	if (!beats) { return std::to_string(division); }
	if (division % kBeatsPerMeasure == 0) { return "1/" + std::to_string(division / kBeatsPerMeasure); }
	return "\xC3\xB7" + std::to_string(division); // (÷)
}

class NoteChoice {
public:
	char type;
	const char* label; // 訳す文
};
// 置ける音符 (連打・風船の終わりは、2 回目に置いた位置で決まるので選ばない。消すのは右クリック)
constexpr NoteChoice kNoteChoices[] = {
	{ '1', TrKey("ドン") }, { '2', TrKey("カッ") }, { '3', TrKey("大ドン") }, { '4', TrKey("大カッ") },
	{ '5', TrKey("連打") }, { '6', TrKey("大連打") }, { '7', TrKey("風船") },
};

constexpr int kSearchMeasures = 400; // 連打の始まり・終わりを探す小節の数
constexpr int kCommandListRows = 20;       // 命令の印の一覧に一度に出す行の数 (入りきらなければスクロール)
constexpr double kCommandListGrace = 0.3;  // マウスが印・一覧から離れてから、一覧を消すまでの秒数

// 置ける命令 (ノーツエディターの「命令」。番号は ChartEditor::noteCommand_)
class CommandChoice {
public:
	const char* name;  // 命令の名前
	const char* label; // 訳す文
	ColorA color;
};
constexpr CommandChoice kCommandChoices[] = {
	{ "", TrKey("音符"), 0 },
	{ "#BPMCHANGE", TrKey("BPM"), Rgba(255, 120, 120) },
	{ "#MEASURE", TrKey("拍子"), Rgba(200, 160, 255) },
	{ "#SCROLL", TrKey("スクロール"), Rgba(120, 220, 120) },
};
constexpr std::string_view kCommandKinds[] = { "#BPMCHANGE", "#MEASURE", "#SCROLL" };

// 音符の種類 ('1'〜'7')・命令 (1〜3。kCommandChoices の番号) を選ぶキー
EditorKey NoteKeyOf(char type) { return (EditorKey)((int)EditorKey::NoteDon + (type - '1')); }
EditorKey CommandKeyOf(int command) { return (EditorKey)((int)EditorKey::CommandBpm + (command - 1)); }

using MeasureList = std::vector<const ChartSourceMap::Measure*>;

// 小節 sequence[index] を grid 等分した position より前にある、'0' でない最初の音符の文字 (無ければ nullopt)
std::optional<ChartSourceMap::Slot> PreviousNote(const std::vector<std::string>& lines, const MeasureList& sequence, size_t index, int grid, int position) {
	for (int searched = 0; searched < kSearchMeasures; ++searched) {
		const std::vector<ChartSourceMap::Slot> slots = ChartSourceMap::SlotsOf(lines, *sequence[index]);
		const auto count = (long long)slots.size();
		// 1 つ目の小節は position より前の文字から、その前の小節は最後の文字から
		long long i = searched == 0 ? (position * count + grid - 1) / grid - 1 : count - 1;
		for (; i >= 0; --i) {
			if (lines[(size_t)slots[(size_t)i].line][slots[(size_t)i].column] != '0') { return slots[(size_t)i]; }
		}
		if (index == 0) { break; }
		--index;
	}
	return std::nullopt;
}

// 同じく、position より後ろにある最初の音符の文字
std::optional<ChartSourceMap::Slot> NextNote(const std::vector<std::string>& lines, const MeasureList& sequence, size_t index, int grid, int position) {
	for (int searched = 0; searched < kSearchMeasures && index < sequence.size(); ++searched, ++index) {
		const std::vector<ChartSourceMap::Slot> slots = ChartSourceMap::SlotsOf(lines, *sequence[index]);
		const auto count = (long long)slots.size();
		for (long long i = searched == 0 ? position * count / grid + 1 : 0; i < count; ++i) {
			if (lines[(size_t)slots[(size_t)i].line][slots[(size_t)i].column] != '0') { return slots[(size_t)i]; }
		}
	}
	return std::nullopt;
}

char CharAt(const std::vector<std::string>& lines, const ChartSourceMap::Slot& slot) { return lines[(size_t)slot.line][slot.column]; }

// 時間の重なった小節を並べる段 (UpdateNotesSnapshot)
constexpr double kLaneEpsilon = 1e-4; // (これより小さい重なり・長さは無いものとする)
class LaneSpan {
public:
	LaneSpan(double from, double to) : low(from), high(to) {}
	void Add(double from, double to) {
		low = (std::min)(low, from);
		high = (std::max)(high, to);
	}
	bool Long() const { return high - low > kLaneEpsilon; }
	bool Overlaps(const LaneSpan& other) const { return low < other.high - kLaneEpsilon && other.low < high - kLaneEpsilon; }
	double low, high; // 時間の範囲
};
class LaneUse {
public:
	double end = 0;              // 最後に置いた小節の終わり
	std::vector<LaneSpan> spans; // 置いた小節
	void Add(const LaneSpan& span) {
		end = (std::max)(end, span.high);
		spans.push_back(span);
	}
	bool Free(const LaneSpan& span) const { return std::none_of(spans.begin(), spans.end(), [&](const LaneSpan& used) { return used.Overlaps(span); }); }
};

// BPM が少しずつ変わる区間 region (曲の時刻 start から seconds 秒) を、短い区間ごとの平均の BPM にして changes に足す
void AddTempoRegion(std::vector<std::pair<double, double>>& changes, const TempoRegion& region, double start, double seconds) {
	constexpr double kStepsPerBar = 16;
	const int steps = std::clamp((int)std::ceil(region.Curve->Length() * kStepsPerBar), 8, 4096);
	if (!(seconds > 0)) { return; }
	double travel = 0;
	for (int k = 0; k < steps; ++k) {
		const double next = region.At(seconds * (k + 1) / steps).travel;
		changes.emplace_back(start + seconds * k / steps, (next - travel) / (seconds / steps) * 240);
		travel = next;
	}
}

} // namespace

// ------------------------------------------------------------
// 譜面の書き換え (音符のエディター・トランスフォームで共通)
// ------------------------------------------------------------

bool ChartEditor::CanEditChart(std::string& reason, bool draft) const {
	const ChartData& cd = ctx_.session.chart;
	const Localization& lang = ctx_.lang;
	if (!ctx_.scene.Is(SceneId::Playing) || !cd.ChartCreateMode || ChartDocument() == nullptr) {
		reason = lang.Tr("書き換えられるのは、譜面制作モードで止めているときだけです");
		return false;
	}
	if (ChartDirty() && draft) {
		// (保存していない文: 裏で読み終えていれば、それで書き換える)
		if (DraftFailed()) {
			reason = lang.Format("書き方の誤りがあるので書き換えられません (直すと書き換えられます): {0}", draftFailed_->error);
			return false;
		}
		if (!DraftCurrent()) {
			reason = lang.Tr("譜面の文を読んでいます");
			return false;
		}
	}
	else if (reloadRequested_ || mapStale_) {
		reason = lang.Tr("譜面を読み直しています");
		return false;
	}
	else if (ChartDirty()) {
		reason = lang.Tr("譜面のテキストに未保存の変更があります (保存すると書き換えられます)");
		return false;
	}
	if (!NotesMap().Valid()) {
		reason = lang.Tr("譜面の文と時刻を対応させられません (旧形式の .tja など)");
		return false;
	}
	return true;
}

bool ChartEditor::CommitChartEdit(NoteEditing::Error error, const NoteEditing::Edit& edit, const std::string& done, const std::string& nothing, bool save) {
	std::string reason;
	Document* doc = ChartDocument();
	if (doc == nullptr || !CanEditChart(reason, !save)) {
		SetStatus(reason, true);
		return false;
	}
	switch (error) {
	case NoteEditing::Error::None:
		break;
	case NoteEditing::Error::NothingToDo:
		SetStatus(nothing);
		return false;
	case NoteEditing::Error::TooFine:
		SetStatus(ctx_.lang.Format("小節の文字の数が {0} を超えるので、置けません (分割数を変えてください)", NoteEditing::MaxSlots), true);
		return false;
	case NoteEditing::Error::TextChanged:
	default:
		SetStatus(ctx_.lang.Tr("譜面の文が読み込んだときと違うので、書き換えられません"), true);
		return false;
	}
	if (NotesSource().Included()) {
		// (#INCLUDE で取り込むファイルもある: ファイルごとの文に戻して書く)
		if (!CommitIncludedEdit(NotesSource(), edit)) { return false; }
	}
	else {
		std::string joined;
		for (size_t i = 0; i < edit.lines.size(); ++i) {
			if (i > 0) { joined += '\n'; }
			joined += edit.lines[i];
		}
		// (テキストの「元に戻す」で戻せるように、エディターの文を置き換えてから保存する)
		doc->text->ReplaceRange(gui::TextPos(edit.firstLine, 0), gui::TextPos(edit.lastLine, (std::numeric_limits<int>::max)()), joined);
		AfterProgrammaticEdit(*doc);
		// (この書き換えを覚えておく: テキストの欄の外の Ctrl+Z は、これを戻す)
		lastChartEdit_ = ChartEditGroup();
		lastChartEdit_.docs.emplace_back(doc, doc->editVersion);
		includeNotice_.clear();
	}
	const std::string notice = includeNotice_.empty() ? std::string() : "  " + includeNotice_;
	if (!save) {
		// (保存しない: 文は裏で読み直す。ゲームへは、保存・再生のときに)
		SetStatus(done.empty() ? done : done + "  " + ctx_.lang.Tr("保存すると、ゲームに反映") + KeyHint(EditorKey::Save, "{0}") + notice);
		return true;
	}
	if (!Save(*doc)) { return false; }
	SetStatus(done + notice);
	return true;
}

bool ChartEditor::CommitIncludedEdit(const ChartLines& source, const NoteEditing::Edit& edit) {
	const Localization& lang = ctx_.lang;
	// ファイルごとの今の文 (開いていなければ、タブを選ばずに開く)
	std::vector<Document*> files;
	std::vector<std::vector<std::string>> current;
	for (const std::string& path : source.paths) {
		std::string error;
		Document* doc = FindDocument(path);
		if (doc == nullptr) { doc = OpenDocument(path, false, error); }
		if (doc == nullptr) {
			SetStatus(error, true);
			return false;
		}
		files.push_back(doc);
		current.push_back(CurrentLines(*doc));
	}
	std::map<int, std::vector<std::string>> changed;
	const ChartLines::SplitError error = source.Split(NoteEditing::Applied(source.lines, edit), current, changed);
	if (error.kind == ChartLines::SplitError::Kind::SharedFile) {
		SetStatus(lang.Format("{0} を何か所かで取り込んでいるので、ここだけを書き換えられません", EditorUi::FileNameOf(error.path)), true);
		return false;
	}
	if (error.kind != ChartLines::SplitError::Kind::None) {
		SetStatus(lang.Tr("譜面の文が読み込んだときと違うので、書き換えられません"), true);
		return false;
	}
	lastChartEdit_ = ChartEditGroup();
	includeNotice_.clear();
	for (auto& [file, lines] : changed) {
		Document& doc = *files[(size_t)file];
		ReplaceDocumentLines(doc, current[(size_t)file], lines);
		lastChartEdit_.docs.emplace_back(&doc, doc.editVersion);
		// (何か所でも取り込んでいるファイルなら、どこも変わることを知らせる)
		int uses = 0;
		for (size_t i = 0; i < source.files.size(); ++i) {
			if (source.files[i] == file && (i == 0 || source.files[i - 1] != file || source.fileLines[i] != source.fileLines[i - 1] + 1)) { ++uses; }
		}
		if (uses > 1) { includeNotice_ = lang.Format("{0} は {1} か所で取り込んでいるので、どこも変わります", EditorUi::FileNameOf(doc.path), uses); }
	}
	return true;
}

bool ChartEditor::CommitNotesEdit(NoteEditing::Error error, const NoteEditing::Edit& edit, const std::string& done, const std::string& nothing) {
	return CommitChartEdit(error, edit, done, nothing, false);
}

int ChartEditor::TicksOf(const ChartSourceMap::Measure& m) const {
	// 分割数は 4/4 の 1 小節あたり。拍子を掛けて整数になれば、それ (3/4 で 16 分割なら 12)。ならなければ小節を分割数で等分
	const double ticks = division_ * std::abs(m.beat);
	const long long rounded = std::llround(ticks);
	if (rounded >= 1 && rounded <= NoteEditing::MaxSlots && std::abs(ticks - (double)rounded) < 1e-6) { return (int)rounded; }
	return division_;
}

// ------------------------------------------------------------
// 音符を置く・消す
// ------------------------------------------------------------

bool ChartEditor::SnapToGrid(double songTime, const ChartSourceMap::Measure*& measure, int& position, double& snappedSongTime) const {
	const ChartData& cd = ctx_.session.chart;
	const double chartTime = songTime + cd.BlankTime;
	measure = MeasureForEdit(chartTime);
	if (measure == nullptr || measure->end == measure->start) { return false; } // (長さ 0 の小節には置けない)
	const int grid = TicksOf(*measure);
	position = (int)std::lround(measure->FractionAt(chartTime) * grid);
	if (position >= grid) {
		// 次の小節の頭
		// (小節の終わりは頭 + 長さなので、次の小節の頭とは、足し算の丸めの分ずれることがある: 少し後ろの時刻で探す)
		constexpr double kSameTime = 1e-6;
		if (const ChartSourceMap::Measure* next = MeasureForEdit(measure->end + kSameTime); next != nullptr && next != measure) {
			measure = next;
			position = 0;
		}
		else { position = grid - 1; }
	}
	snappedSongTime = measure->TimeAt((double)position / grid) - cd.BlankTime;
	return true;
}

const ChartSourceMap::Measure* ChartEditor::MeasureForEdit(double chartTime) const {
	const BranchType branch = NotesBranch();
	const NoteLanes& lanes = snap_.lanes[(size_t)branch];
	if (notesLane_ < 0 || lanes.count <= 1) { return NotesMap().MeasureAt(chartTime, branch); }
	for (const ChartSourceMap::Measure& m : NotesMap().Measures()) {
		if (m.branch != BranchType::Null && m.branch != branch) { continue; }
		if (lanes.LaneOf(m.barline) == notesLane_ && chartTime >= m.Low() && chartTime < m.High()) { return &m; }
	}
	return nullptr;
}

bool ChartEditor::PositionAfterEnd(double songTime, int& count, int& position, double& start, double& length) const {
	const ChartData& cd = ctx_.session.chart;
	const MeasureList sequence = NotesMap().Sequence(NotesBranch());
	if (sequence.empty()) { return false; }
	const ChartSourceMap::Measure& last = *sequence.back();
	length = last.end - last.start;
	const double chartTime = songTime + cd.BlankTime;
	if (!(length > 0) || chartTime < last.end) { return false; }
	auto index = (long long)std::floor((chartTime - last.end) / length); // (足す小節の何個目か。0 から)
	const int grid = TicksOf(last);
	position = (int)std::lround((chartTime - (last.end + length * (double)index)) / length * grid);
	if (position >= grid) {
		++index;
		position = 0;
	}
	if (index >= 64) { return false; } // (遠すぎるところには足さない)
	count = (int)index + 1;
	start = last.end + length * (double)index;
	return true;
}

bool ChartEditor::AppendMeasures(int count, int position, char type) {
	const Localization& lang = ctx_.lang;
	const MeasureList sequence = NotesMap().Sequence(NotesBranch());
	if (sequence.empty() || count <= 0) {
		SetStatus(lang.Tr("その時刻の小節が見つかりません"), true);
		return false;
	}
	const ChartSourceMap::Measure& last = *sequence.back();
	// (最後の小節の後ろに、ほかの分岐の小節が書いてあれば足さない: 分岐の前に入って、分岐の小節がずれる)
	for (const BranchType branch : { BranchType::Normal, BranchType::Expert, BranchType::Master }) {
		for (const ChartSourceMap::Measure* m : NotesMap().Sequence(branch)) {
			if (m->firstLine > last.endLine) {
				SetStatus(lang.Tr("この段の最後の小節の後ろに、ほかの分岐の小節があるので、小節を足せません (テキストで足してください)"), true);
				return false;
			}
		}
	}
	const int grid = TicksOf(last); // (足す小節は最後の小節と同じ拍子)
	// (最後の小節が重ねる範囲・#LOOP・#IF の中なら、それを閉じる行の後ろに足す: 重ねた範囲の長さや、そろえる位置を変えない。#LOOP の回数だけ増えない)
	const int after = NotesMap().BlockEndLine(last.endLine);
	if (last.endLine < 0 || after >= (int)NotesLines().size()) {
		SetStatus(lang.Tr("譜面の文が読み込んだときと違うので、書き換えられません"), true);
		return false;
	}
	// 最後の小節の ',' の行 (か、範囲を閉じる行) の後ろに、空の小節 (",") と、音符を置く小節を足す (字下げはその行と同じ)
	const std::string& endLine = NotesLines()[(size_t)after];
	const std::string indent = endLine.substr(0, endLine.find_first_not_of(" \t") == std::string::npos ? 0 : endLine.find_first_not_of(" \t"));
	NoteEditing::Edit edit;
	edit.firstLine = edit.lastLine = after;
	edit.lines = { endLine };
	for (int k = 0; k < count; ++k) {
		if (k + 1 < count || type == '0') {
			edit.lines.push_back(indent + ",");
			continue;
		}
		std::string notes((size_t)grid, '0');
		notes[(size_t)std::clamp(position, 0, grid - 1)] = type;
		edit.lines.push_back(indent + notes + ",");
	}
	return CommitNotesEdit(NoteEditing::Error::None, edit,
		type == '0' ? lang.Format("小節を {0} 個足しました", count) : lang.Format("小節を {0} 個足して、{1}/{2} に音符を置きました", count, position, grid), "");
}

bool ChartEditor::PlaceNote(const ChartSourceMap::Measure& measure, int grid, int position, char type) {
	NoteEditing::Edit edit;
	const NoteEditing::Error error = NoteEditing::SetNote(NotesLines(), measure, grid, position, type, edit);
	const Localization& lang = ctx_.lang;
	return CommitNotesEdit(error, edit,
		type == '0' ? lang.Format("小節 {0} の {1}/{2} の音符を消しました", measure.barline, position, grid) : lang.Format("小節 {0} の {1}/{2} に音符を置きました", measure.barline, position, grid),
		type == '0' ? lang.Tr("そこには音符がありません") : lang.Tr("もう同じ音符があります"));
}

bool ChartEditor::PlaceRoll(const ChartSourceMap::Measure& a, int aGrid, int aPosition, const ChartSourceMap::Measure& b, int bGrid, int bPosition, char type) {
	const Localization& lang = ctx_.lang;
	// 2 つの位置を時刻の順に (どちらを先に置いてもよい)
	auto timeOf = [](const ChartSourceMap::Measure& m, int grid, int position) { return m.TimeAt((double)position / grid); };
	const double aTime = timeOf(a, aGrid, aPosition), bTime = timeOf(b, bGrid, bPosition);
	if (aTime == bTime) {
		SetStatus(lang.Tr("連打の始まりと終わりが同じ位置です (別の位置に置いてください)"), true);
		return false;
	}
	const bool swapped = aTime > bTime;
	const ChartSourceMap::Measure& first = swapped ? b : a;
	const ChartSourceMap::Measure& last = swapped ? a : b;
	const int firstGrid = swapped ? bGrid : aGrid, firstPosition = swapped ? bPosition : aPosition;
	const int lastGrid = swapped ? aGrid : bGrid, lastPosition = swapped ? aPosition : bPosition;
	if (first.layer != last.layer) {
		SetStatus(lang.Tr("連打の始まりと終わりは、同じ範囲に置いてください (#LAYERSTART で重ねた、別の範囲の小節です)"), true);
		return false;
	}

	const MeasureList sequence = NotesMap().Sequence(NotesBranch(), first.layer);
	const auto firstIt = std::find(sequence.begin(), sequence.end(), &first);
	const auto lastIt = std::find(sequence.begin(), sequence.end(), &last);
	NoteEditing::Edit edit;
	NoteEditing::Error error = NoteEditing::Error::TextChanged;
	if (firstIt != sequence.end() && lastIt != sequence.end() && firstIt <= lastIt) {
		// #LOOP の中の小節は、何回目でも同じ文。始まり・終わりの小節が間にもう一度出てくる連打や、
		// ほかの回で始まりの後に終わりが来ない連打は、文に書けない
		bool repeats = std::any_of(firstIt, lastIt, [&](const ChartSourceMap::Measure* m) { return (m != &first && m->firstLine == first.firstLine) || m->firstLine == last.firstLine; });
		bool open = false;
		for (const ChartSourceMap::Measure* m : sequence) {
			if (first.firstLine == last.firstLine) { break; }
			if (m->firstLine == last.firstLine) { open = false; }
			if (m->firstLine == first.firstLine) {
				repeats = repeats || open;
				open = true;
			}
		}
		if (repeats || open) {
			SetStatus(lang.Tr("#LOOP で繰り返す小節なので、次の回までまたぐ連打は置けません"), true);
			return false;
		}
		// 前からある連打・風船の途中には置かない: 始まりの前に閉じていない連打があると、置いた始まりがその終わりとして読まれ、
		// 終わりの後ろに前の連打の終わりが残ると、それが次の音符になって、頼んだのと違う形になる
		const std::optional<ChartSourceMap::Slot> before = PreviousNote(NotesLines(), sequence, (size_t)(firstIt - sequence.begin()), firstGrid, firstPosition);
		const std::optional<ChartSourceMap::Slot> after = NextNote(NotesLines(), sequence, (size_t)(lastIt - sequence.begin()), lastGrid, lastPosition);
		if ((before && EditorDraw::IsRollStart(CharAt(NotesLines(), *before))) || (after && CharAt(NotesLines(), *after) == '8')) {
			SetStatus(lang.Tr("連打・風船の途中には置けません (前からある連打を、先に右クリックで消してください)"), true);
			return false;
		}
		// 始まりから終わりまでの間の音符は消す (間に音符があると、そこで連打が終わる)
		std::vector<NoteEditing::MeasureChange> changes;
		if (firstIt == lastIt) {
			const long long grid = std::lcm((long long)firstGrid, (long long)lastGrid);
			if (grid > NoteEditing::MaxSlots) { error = NoteEditing::Error::TooFine; }
			else {
				NoteEditing::MeasureChange change;
				change.measure = &first;
				change.grid = (int)grid;
				change.clearFrom = (int)(firstPosition * (grid / firstGrid));
				change.clearTo = (int)(lastPosition * (grid / lastGrid));
				change.notes = { { change.clearFrom, type }, { change.clearTo, '8' } };
				changes.push_back(std::move(change));
			}
		}
		else {
			NoteEditing::MeasureChange head;
			head.measure = &first;
			head.grid = firstGrid;
			head.clearFrom = firstPosition;
			head.clearTo = firstGrid;
			head.notes = { { firstPosition, type } };
			changes.push_back(std::move(head));
			for (auto it = firstIt + 1; it != lastIt; ++it) {
				NoteEditing::MeasureChange middle;
				middle.measure = *it;
				middle.clearTo = 1;
				changes.push_back(std::move(middle));
			}
			NoteEditing::MeasureChange tail;
			tail.measure = &last;
			tail.grid = lastGrid;
			tail.clearTo = lastPosition;
			tail.notes = { { lastPosition, '8' } };
			changes.push_back(std::move(tail));
		}
		if (!changes.empty()) { error = NoteEditing::Apply(NotesLines(), changes, edit); }
	}
	// (風船・くす玉の打数は BALLOON: に、書いた順に並んでいる。足すと、後ろの風船の打数がずれる)
	const std::string balloonNote = type == '7' || type == '9' ? "  " + lang.Tr("(BALLOON: の打数の並びを確かめてください)") : std::string();
	return CommitNotesEdit(error, edit,
		lang.Format("小節 {0} の {1}/{2} から、小節 {3} の {4}/{5} まで連打を置きました", first.barline, firstPosition, firstGrid, last.barline, lastPosition, lastGrid) + balloonNote,
		lang.Tr("もう同じ連打があります"));
}

bool ChartEditor::EraseAt(const ChartSourceMap::Measure& measure, int grid, int position) {
	const Localization& lang = ctx_.lang;
	const MeasureList sequence = NotesMap().Sequence(NotesBranch(), measure.layer);
	const auto it = std::find(sequence.begin(), sequence.end(), &measure);
	if (it == sequence.end()) {
		SetStatus(lang.Tr("その時刻の小節が見つかりません"), true);
		return false;
	}
	const auto index = (size_t)(it - sequence.begin());
	const std::vector<ChartSourceMap::Slot> slots = ChartSourceMap::SlotsOf(NotesLines(), measure);
	const auto count = (long long)slots.size();
	const bool onSlot = count > 0 && (position * count) % grid == 0;
	const char here = onSlot ? CharAt(NotesLines(), slots[(size_t)(position * count / grid)]) : '0';

	// 消す文字: その位置の音符。連打・風船は始まりと終わりを一緒に (間をクリックしても、その連打を消す)
	std::vector<ChartSourceMap::Slot> targets;
	bool roll = false;
	const std::optional<ChartSourceMap::Slot> next = NextNote(NotesLines(), sequence, index, grid, position);
	const std::optional<ChartSourceMap::Slot> previous = PreviousNote(NotesLines(), sequence, index, grid, position);
	if (here != '0') { targets.push_back(slots[(size_t)(position * count / grid)]); }
	if (EditorDraw::IsRollStart(here)) {
		roll = true;
		if (next && CharAt(NotesLines(), *next) == '8') { targets.push_back(*next); }
	}
	else if (here == '8' || here == '0') {
		if (previous && EditorDraw::IsRollStart(CharAt(NotesLines(), *previous))) {
			roll = true;
			targets.push_back(*previous);
			if (here == '0' && next && CharAt(NotesLines(), *next) == '8') { targets.push_back(*next); }
		}
	}
	NoteEditing::Edit edit;
	const NoteEditing::Error error = targets.empty() ? NoteEditing::Error::NothingToDo : NoteEditing::ClearSlots(NotesLines(), targets, edit);
	// (風船・くす玉を消すと、BALLOON: の後ろの打数がずれる)
	const bool balloon = std::any_of(targets.begin(), targets.end(), [&](const ChartSourceMap::Slot& s) { const char c = CharAt(NotesLines(), s); return c == '7' || c == '9'; });
	const std::string balloonNote = balloon ? "  " + lang.Tr("(BALLOON: の打数の並びを確かめてください)") : std::string();
	return CommitNotesEdit(error, edit,
		(roll ? lang.Format("小節 {0} の {1}/{2} の連打を消しました", measure.barline, position, grid) : lang.Format("小節 {0} の {1}/{2} の音符を消しました", measure.barline, position, grid)) + balloonNote,
		lang.Tr("そこには音符がありません"));
}

bool ChartEditor::PlaceCommandAt(double songTime, bool remove) {
	const Localization& lang = ctx_.lang;
	const ChartData& cd = NotesChart(); // (BPM の値が空なら、ノーツエディターの譜面のその時刻の BPM)
	std::string reason;
	if (!CanEditChart(reason, true)) {
		SetStatus(reason, true);
		return false;
	}
	const ChartSourceMap::Measure* measure = nullptr;
	int position = 0;
	double snapped = 0;
	if (!SnapToGrid(songTime, measure, position, snapped)) {
		SetStatus(lang.Tr("その時刻の小節が見つかりません"), true);
		return false;
	}
	const int kind = std::clamp(noteCommand_, 1, (int)std::size(kCommandChoices) - 1);
	const CommandChoice& choice = kCommandChoices[(size_t)kind];
	if (kind == 2) { position = 0; } // (拍子は小節の頭で変える)
	if (kind == 1 && !remove) {
		// (BPM が少しずつ変わる区間の中には、#BPMCHANGE を書けない)
		const double time = snapped + cd.BlankTime;
		const bool inside = std::ranges::any_of(cd.TempoRegions, [&](const TempoRegion& region) {
			const TMGNoteData& first = cd.TMGNoteDatas[(size_t)region.First];
			return first.Layer == measure->layer && (first.IsBranch == BranchType::Null || first.IsBranch == measure->branch) &&
				time >= first.AbsTime - 1e-6 && time < cd.TMGNoteDatas[(size_t)region.Last()].AbsTime - 1e-6;
		});
		if (inside) {
			SetStatus(lang.Tr("BPM が少しずつ変わる区間 (#TEMPOSTART〜#TEMPOEND) の中には、BPM の命令を置けません"), true);
			return false;
		}
	}
	// その位置に文字が無ければ、小節の文字を増やして作る (どの時刻も変わらない)
	NoteEditing::MeasureChange change;
	change.measure = measure;
	const int grid = TicksOf(*measure);
	change.grid = grid;
	change.notes = { { position, '0' } };
	change.ensureSlots = !remove;
	std::vector<std::string> lines = NotesLines();
	ChartSourceMap::Measure m = *measure;
	if (!remove) {
		NoteEditing::Edit expanded;
		if (const NoteEditing::Error error = NoteEditing::Apply(NotesLines(), std::span<const NoteEditing::MeasureChange>(&change, 1), expanded);
			error == NoteEditing::Error::TooFine || error == NoteEditing::Error::TextChanged) {
			return CommitNotesEdit(error, expanded, "", "");
		}
		else if (error == NoteEditing::Error::None) { lines = NoteEditing::Applied(NotesLines(), expanded); }
	}
	// 位置の文字 (並べ直した後の文で数え直す。空の小節なら ',')
	const std::vector<ChartSourceMap::Slot> slots = ChartSourceMap::SlotsOf(lines, m);
	ChartSourceMap::Slot slot;
	const auto count = (long long)slots.size();
	if (count > 0 && ((long long)position * count) % grid == 0) { slot = slots[(size_t)((long long)position * count / grid)]; }
	else if (count == 0 && position == 0) {
		const std::string_view notes = ChartSourceMap::NotePart(lines[(size_t)m.endLine]);
		const size_t comma = notes.find(',');
		if (comma == std::string_view::npos) { return CommitNotesEdit(NoteEditing::Error::TextChanged, {}, "", ""); }
		slot = { m.endLine, comma };
	}
	else {
		SetStatus(lang.Tr("そこには命令がありません"));
		return false;
	}
	// 命令の行 (.tmg は括弧、.tja は空白で値を書く)
	NoteEditing::CommandInsert item;
	item.slot = slot;
	if (remove) { item.removed = { choice.name }; }
	else {
		std::string value = Text::Trim(commandValue_[kind]);
		if (value.empty() && kind == 1) {
			// (BPM の値が空なら、その時刻の BPM: その小節までに書いた、同じ流れ (#LAYERSTART) の音符のうち、その時刻までの、最後のもの。
			//  時刻の重なった小節では、後ろに書いた音符のほうが先の時刻のことがあるので、全部を見る)
			cd.ForEachNoteList([&](const auto& notes) {
				const auto next = (size_t)measure->barline + 1;
				const size_t end = next < cd.BarlineDatas.size() ? (size_t)(std::max)(cd.BarlineDatas[next].FirstNote, 0) : notes.size();
				std::optional<double> bpm;
				for (size_t i = 0; i < (std::min)(end, notes.size()); ++i) {
					if (notes[i].Layer == measure->layer && notes[i].AbsTime <= snapped + cd.BlankTime + 1e-9 && cd.OnPlayableBranch((int)i)) { bpm = notes[i].BPM; }
				}
				if (bpm) { value = NumberParse::ToTrimmed(*bpm, 3); }
			});
		}
		if (value.empty()) {
			SetStatus(lang.Tr("命令の値を入れてください"), true);
			return false;
		}
		item.before = { cd.IsTmg() ? std::string(choice.name) + "(" + value + ")" : std::string(choice.name) + " " + value };
	}
	NoteEditing::Edit inserted;
	NoteEditing::Error error = NoteEditing::InsertCommands(lines, std::span<const NoteEditing::CommandInsert>(&item, 1), kCommandKinds, inserted);
	NoteEditing::Edit edit;
	if (error == NoteEditing::Error::None && !NoteEditing::Diff(NotesLines(), NoteEditing::Applied(lines, inserted), edit)) { error = NoteEditing::Error::NothingToDo; }
	const std::string label = lang.Tr(choice.label);
	return CommitNotesEdit(error, edit,
		remove ? lang.Format("小節 {0} の {1}/{2} の {3} の命令を消しました", measure->barline, position, grid, label)
			: lang.Format("小節 {0} の {1}/{2} に {3} の命令を置きました", measure->barline, position, grid, label),
		remove ? lang.Format("そこには {0} の命令がありません", label) : lang.Tr("もう同じ命令があります"));
}

void ChartEditor::ClickNote(double songTime) {
	const Localization& lang = ctx_.lang;
	std::string reason;
	if (!CanEditChart(reason, true)) {
		SetStatus(reason, true);
		return;
	}
	const ChartSourceMap::Measure* measure = nullptr;
	int position = 0;
	double snapped = 0;
	if (!SnapToGrid(songTime, measure, position, snapped)) {
		// 最後の小節より後ろなら、そこまで小節を足して置く (連打・風船は、小節を足すだけ)
		int count = 0, after = 0;
		double start = 0, length = 0;
		if (PositionAfterEnd(songTime, count, after, start, length)) {
			rollStart_.reset();
			AppendMeasures(count, after, EditorDraw::IsRollStart(noteType_) ? '0' : noteType_);
			return;
		}
		SetStatus(lang.Tr("その時刻の小節が見つかりません"), true);
		return;
	}
	if (!EditorDraw::IsRollStart(noteType_)) {
		rollStart_.reset();
		PlaceNote(*measure, TicksOf(*measure), position, noteType_);
		return;
	}
	// 連打・風船: 1 回目で始まり、2 回目で終わり (2 回続けて置いた間が連打になる)
	if (!rollStart_) {
		rollStart_ = RollStart{ measure->barline, TicksOf(*measure), position };
		SetStatus(lang.Tr("連打の片方の端を決めました。もう片方の端をクリックしてください (右クリック・Esc でやめる)"));
		return;
	}
	const RollStart start = *std::exchange(rollStart_, std::nullopt);
	const ChartSourceMap::Measure* first = NotesMap().MeasureOfBarline(start.barline);
	if (first == nullptr) {
		SetStatus(lang.Tr("その時刻の小節が見つかりません"), true);
		return;
	}
	PlaceRoll(*first, start.grid, start.position, *measure, TicksOf(*measure), position, noteType_);
}

void ChartEditor::EraseNote(double songTime) {
	const Localization& lang = ctx_.lang;
	if (rollStart_) {
		rollStart_.reset();
		SetStatus(lang.Tr("連打を置くのをやめました"));
		return;
	}
	std::string reason;
	if (!CanEditChart(reason, true)) {
		SetStatus(reason, true);
		return;
	}
	const ChartSourceMap::Measure* measure = nullptr;
	int position = 0;
	double snapped = 0;
	if (!SnapToGrid(songTime, measure, position, snapped)) {
		SetStatus(lang.Tr("その時刻の小節が見つかりません"), true);
		return;
	}
	EraseAt(*measure, TicksOf(*measure), position);
}

// ------------------------------------------------------------
// 画面
// ------------------------------------------------------------

BranchType ChartEditor::NotesBranch() const {
	if (rowBranch_ != BranchType::Null) { return rowBranch_; } // (並べて出しているときは、マウスのある段)
	if (notesBranch_ != BranchType::Null) { return notesBranch_; }
	const BranchType playing = ctx_.session.chart.NowBranchFlag;
	return playing != BranchType::Null ? playing : BranchType::Normal; // (譜面を読み直している間は、まだ決まっていない)
}

bool ChartEditor::ChartHasBranches() const {
	return std::any_of(NotesMap().Measures().begin(), NotesMap().Measures().end(), [](const ChartSourceMap::Measure& m) { return m.branch != BranchType::Null; });
}

// 書き換える分岐を選ぶ欄と、譜面分岐のパネルを開くボタン (譜面分岐を統合したもの)
void ChartEditor::DrawNotesBranchChoice() {
	const Localization& lang = ctx_.lang;
	const bool branches = ChartHasBranches();
	const std::string names[] = {
		lang.Format("演奏中の分岐 ({0})", lang.Tr(ctx_.session.chart.NowBranchFlag == BranchType::Expert ? "玄人" : ctx_.session.chart.NowBranchFlag == BranchType::Master ? "達人" : "普通")),
		lang.Tr("普通 (#N)"), lang.Tr("玄人 (#E)"), lang.Tr("達人 (#M)"),
	};
	ui_->AlignText();
	ui_->Text(lang.Tr("分岐"));
	ui_->SameLine();
	ui_->BeginDisabled(!branches);
	int index = (int)notesBranch_; // (Null・Normal・Expert・Master の順)
	ui_->NextItemWidth(ui_->TextSize(names[0]).x + ui_->FrameHeight() * 2);
	if (ui_->BeginCombo("##notesBranch", names[(size_t)std::clamp(index, 0, 3)])) {
		for (int i = 0; i < 4; ++i) {
			if (ui_->Selectable(names[(size_t)i] + "###notesBranch" + std::to_string(i), index == i)) {
				notesBranch_ = (BranchType)i;
				rollStart_.reset();
			}
		}
		ui_->EndCombo();
	}
	ui_->EndDisabled();
	ui_->ItemTooltip(branches ? lang.Tr("ノーツエディターで見る・書き換える分岐 (#N・#E・#M の段)。B キーで切り替え") : lang.Tr("譜面に分岐がありません"));
	ui_->SameLine();
	if (ui_->SmallButton(EditorUi::Label(lang.Tr("小節を足す"), "appendMeasure"))) { AppendMeasures(1, 0, '0'); }
	ui_->ItemTooltip(lang.Tr("最後の小節の後ろに、空の小節 (同じ長さ) を足す。最後の小節より後ろをクリックしても、そこまで小節を足して音符を置く"));
	ui_->SameLine();
	ui_->BeginDisabled(!branches);
	if (ui_->Checkbox(EditorUi::Label(lang.Tr("並べて出す"), "notesParallel"), &notesParallel_)) { ui_->MarkDirty(); }
	ui_->EndDisabled();
	ui_->ItemTooltip(lang.Tr("普通・玄人・達人を 3 段に並べて出す (分岐の外の音符はどの段にも出す)。マウスのある段の分岐に置く・消す"));
}

void ChartEditor::DrawNotesToolbar() {
	const Localization& lang = ctx_.lang;
	// 分割数 (1 小節を何等分するか。自由に決められる)。拍で出す (osu! 風) なら、1 拍を何等分するか (1/4 = 1 小節の 16 等分)
	ui_->AlignText();
	if (ui_->SmallButton(EditorUi::Label(beatDivisor_ ? lang.Tr("拍") : lang.Tr("分割数"), "divisionMode"))) {
		beatDivisor_ = !beatDivisor_;
		ui_->MarkDirty();
	}
	ui_->ItemTooltip((beatDivisor_ ? lang.Tr("1 拍を何等分するか (osu! 風。1/4 = 1 小節の 16 等分。1 小節を 4 拍として数える)") : lang.Tr("1 小節を何等分するか")) + "\n" + lang.Tr("クリックで出し方を切り替える"));
	ui_->SameLine();
	ui_->NextItemWidth(ui_->TextSize("00000").x + ui_->FrameHeight() * 2 + 8);
	if (beatDivisor_) {
		// 拍で入力する: 1/N の N (1 拍を何等分するか)。1 小節では N × 4 等分
		int perBeat = (std::max)(1, division_ / kBeatsPerMeasure);
		if (ui_->InputInt("##beatDivisor", &perBeat, 1, 2)) { division_ = std::clamp(perBeat, 1, NoteEditing::MaxSlots / kBeatsPerMeasure) * kBeatsPerMeasure; }
		ui_->ItemTooltip(lang.Format("1/{0} (1 小節の {1} 等分)", perBeat, division_));
	}
	else {
		ui_->InputInt("##division", &division_, 1, 4);
		ui_->ItemTooltip(lang.Format("1 小節を何等分した位置に置くか (1〜{0})", NoteEditing::MaxSlots));
	}
	division_ = std::clamp(division_, 1, NoteEditing::MaxSlots);
	for (int preset : kDivisionPresets) {
		ui_->SameLineIfFits(ui_->TextSize(DivisionLabel(preset, beatDivisor_)).x + ui_->Style().framePadding.x * 2, 2);
		if (ui_->ToggleButton(DivisionLabel(preset, beatDivisor_) + "###division" + std::to_string(preset), division_ == preset, true)) { division_ = preset; }
	}
	// 拡大率 (時間軸の px/秒) と音符の大きさ (入らなければ次の行へ)
	float zoom = (float)pxPerSec_;
	if (EditorDraw::SliderWithInput(*ui_, EditorUi::Label(lang.Tr("拡大"), "zoom"), zoom, (float)MinPxPerSec, (float)MaxPxPerSec, "{:.0f} px/s", 100, 56, gui::SliderLog, "{:.0f}").changed) {
		// (今の時刻の位置を動かさずに拡大・縮小する)
		const double now = AxisNow();
		const double offset = (now - viewStart_) * pxPerSec_;
		pxPerSec_ = zoom;
		viewStart_ = now - offset / pxPerSec_;
		followTarget_ = std::numeric_limits<double>::quiet_NaN();
	}
	ui_->ItemTooltip(lang.Tr("ノーツエディターの拡大率 (1 秒の幅。波形・タイムラインとは別。ホイールでも変えられる)"));
	ui_->SameLineIfFits(ui_->TextSize(lang.Tr("BPM で流す")).x + 30);
	if (ui_->Checkbox(EditorUi::Label(lang.Tr("BPM で流す"), "bpmFlow"), &notesBpmFlow_)) {
		followTarget_ = std::numeric_limits<double>::quiet_NaN();
		ui_->MarkDirty();
	}
	ui_->ItemTooltip(lang.Tr("ゲームの画面と同じく、BPM が速いところほど速く流れる (音符の間が広い) ように並べる。基準は最初の BPM。拡大率は、その BPM での 1 秒の幅"));
	if (EditorDraw::SliderWithInput(*ui_, EditorUi::Label(lang.Tr("音符"), "noteZoom"), noteZoom_, 0.25f, 4.0f, "x{:.2f}", 80, 48, gui::SliderLog).changed) { ui_->MarkDirty(); }
	ui_->ItemTooltip(lang.Tr("音符の大きさの倍率"));
	// 置くもの: 音符か命令 (BPM・拍子・スクロール。8・9・0 のキーでも選べる)。いつも次の行から
	for (int i = 0; i < (int)std::size(kCommandChoices); ++i) {
		const CommandChoice& choice = kCommandChoices[(size_t)i];
		const bool selected = noteCommand_ == i, colored = choice.color != 0 && !selected;
		if (colored) { ui_->PushTextColor(choice.color); }
		if (ui_->ToggleButton(lang.Tr(choice.label) + "###mode" + std::to_string(i), selected, true)) {
			noteCommand_ = i;
			rollStart_.reset();
		}
		if (colored) { ui_->PopTextColor(); }
		if (i > 0 && ui_->IsItemHovered(gui::HoverDelay)) {
			std::string tip = lang.Format("左クリックで {0} の命令を置く・右クリックで消す", choice.name);
			if (const std::string key = keys_->Name(CommandKeyOf(i)); !key.empty()) { tip += "\n" + lang.Format("{0} キー (選んでいるときに押すと、値の欄へ)", key); }
			ui_->SetTooltip(tip);
		}
		ui_->SameLine(0, 2);
	}
	if (noteCommand_ > 0) {
		// 命令の値 (式も書ける。.tmg なら括弧の中、.tja なら命令の後ろ)
		const std::string blank = noteCommand_ == 1 ? lang.Tr("(空ならその時刻の BPM)") : std::string();
		ui_->NextItemWidth((std::max)(110.0f, std::ceil(ui_->TextSize(blank).x + ui_->Style().framePadding.x * 2) + 2));
		if (commandValueFocus_) {
			// (選んでいる命令のキーをもう一度押した: 値の欄に入力する。Enter で戻る)
			ui_->FocusHere();
			commandValueFocus_ = false;
		}
		ui_->InputText("##commandValue", &commandValue_[noteCommand_], 0, blank);
		if (ui_->IsItemHovered(gui::HoverDelay)) {
			const char* hint = noteCommand_ == 1 ? TrKey("BPM の値 (空なら、置く時刻の BPM)") : noteCommand_ == 2 ? TrKey("拍子 (4/4・3/4 など。小節の頭に置く)") : TrKey("スクロールの値 (1.5 など。.tmg は 1, 0.5 のように複素数も)");
			ui_->SetTooltip(lang.Tr(hint));
		}
		ui_->NewLine();
		return;
	}
	ui_->SameLineIfFits(ui_->TextSize(lang.Tr("演奏中の分岐 ({0})")).x + 160, 16);
	DrawNotesBranchChoice();
	// 音符の種類 (入らなければ次の行へ。1〜7 のキーでも選べる)
	float typesWidth = 0;
	for (const NoteChoice& choice : kNoteChoices) { typesWidth += ui_->TextSize(lang.Tr(choice.label)).x + ui_->Style().framePadding.x * 2 + 2; }
	ui_->SameLineIfFits(typesWidth, 12);
	for (const NoteChoice& choice : kNoteChoices) {
		ColorA color = Rgba(150, 150, 150);
		float radius = 0;
		EditorDraw::NoteLook(choice.type, color, radius);
		const bool selected = noteType_ == choice.type;
		ui_->PushTextColor(selected ? Rgba(255, 255, 255) : color);
		if (ui_->ToggleButton(lang.Tr(choice.label) + "###type" + choice.type, selected, true)) {
			noteType_ = choice.type;
			rollStart_.reset();
		}
		ui_->PopTextColor();
		if (const std::string key = keys_->Name(NoteKeyOf(choice.type)); !key.empty() && ui_->IsItemHovered(gui::HoverDelay)) { ui_->SetTooltip(lang.Format("{0} キー", key)); }
		ui_->SameLine(0, 2);
	}
	ui_->NewLine();
}

void ChartEditor::NotesClick(double songTime, bool erase) {
	if (noteCommand_ > 0) { PlaceCommandAt(songTime, erase); }
	else if (erase) { EraseNote(songTime); }
	else { ClickNote(songTime); }
}

void ChartEditor::UpdateNotesSnapshot() {
	// 写しの元: 読み込んでいる譜面のタブに未保存の変更があれば、その文を裏で読んだもの (読んでいる途中・読めなければ前の写しのまま)。
	// 無ければゲームが読んだもの (読み直している間は前の写しのまま)
	// (譜面のファイルのどれか (取り込むファイルも) に未保存の変更があれば、下書きの写し。写しの元 (NotesChart) と同じ決め方にする:
	//  譜面のタブだけを見ると、取り込むファイルに置いた音符が、保存するまで出ない)
	int key = 0;
	if (ChartDirty()) {
		if (!DraftCurrent()) { return; }
		key = -(draftGeneration_ + 2);
	}
	else {
		const ChartData& game = ctx_.session.chart;
		if (reloadRequested_ || mapStale_ || !ctx_.scene.Is(SceneId::Playing) || game.BarlineDatas.empty()) { return; }
		key = mapGeneration_;
	}
	if (snap_.generation == key) {
		if (snap_.branch != ctx_.session.chart.NowBranchFlag) { UpdateSnapshotTempo(); } // (演奏中に分岐が変わった)
		return;
	}
	snap_.generation = key;
	rollStart_.reset(); // (小節が変わったかもしれないので、置きかけの連打はやめる)
	const ChartData& cd = NotesChart();
	const ChartSourceMap& map = NotesMap();
	const ChartLines& source = NotesSource();
	snap_.measures = map.Measures();
	snap_.notes.clear();
	snap_.markers.clear();
	cd.ForEachNoteList([&](const auto& notes) {
		snap_.notes.reserve(notes.size());
		for (const auto& note : notes) {
			SnapNote item;
			item.AbsTime = note.AbsTime;
			item.Type = note.Type;
			item.IsBranch = note.IsBranch;
			item.DummyFlag = note.DummyFlag;
			item.RollEndIndex = note.RollEndIndex;
			snap_.notes.push_back(item);
		}
	});
	UpdateSnapshotTempo();
	// 時間の範囲が重なった小節を並べる段 (分岐ごと)
	for (size_t b = 0; b < snap_.lanes.size(); ++b) {
		NoteLanes& lanes = snap_.lanes[b];
		lanes = NoteLanes();
		lanes.ofNote.assign(snap_.notes.size(), 0);
		// (元の流れの小節を先に、文の順に。その後ろに、#LAYERSTART で重ねた範囲を 1 つずつ)
		std::vector<const ChartSourceMap::Measure*> order;
		std::map<int, LaneSpan> layers; // (重ねた範囲ごとの、時間の範囲)
		for (const ChartSourceMap::Measure& m : snap_.measures) {
			if (m.branch != BranchType::Null && (size_t)m.branch != b) { continue; }
			order.push_back(&m);
			if (m.layer != 0) { layers.try_emplace(m.layer, m.Low(), m.High()).first->second.Add(m.Low(), m.High()); }
		}
		std::stable_sort(order.begin(), order.end(), [](const ChartSourceMap::Measure* x, const ChartSourceMap::Measure* y) {
			return x->layer != y->layer ? x->layer < y->layer : x->barline < y->barline;
		});
		std::vector<LaneUse> uses;    // (段ごとの、使っている時間)
		std::map<int, int> layerLane; // (重ねた範囲を置いた段)
		// 元の流れの小節 (low から) を置く段・重ねた範囲の span を置く段 (元の流れの一番上の段には入れない)
		auto mainLane = [&](double low) {
			size_t l = 0;
			while (l < uses.size() && uses[l].end > low + kLaneEpsilon) { ++l; }
			return (std::min)((int)l, MaxNoteLanes - 1);
		};
		auto overlayLane = [&](const LaneSpan& span) {
			size_t l = 1;
			while (l < uses.size() && !uses[l].Free(span)) { ++l; }
			return (std::min)((int)l, MaxNoteLanes - 1);
		};
		for (const ChartSourceMap::Measure* m : order) {
			const bool known = m->barline > 0 && m->barline < (int)cd.BarlineDatas.size(); // (cd: ノーツエディターの譜面)
			// (小節の範囲。負の拍子の小節は、終わりから頭まで。ChartSourceMap の小節の長さで決めたもの)
			const LaneSpan span(m->Low(), m->High());
			int lane = 0;
			if (m->layer != 0) {
				// (範囲の中の小節が全部入る段に)
				const LaneSpan& whole = layers.at(m->layer);
				if (!layerLane.contains(m->layer)) { layerLane[m->layer] = whole.Long() ? overlayLane(whole) : 0; }
				lane = layerLane[m->layer];
			}
			if (span.Long()) {
				if (m->layer == 0) { lane = mainLane(span.low); }
				else if (lane < (int)uses.size() && !uses[(size_t)lane].Free(span)) { lane = overlayLane(span); } // (範囲の中でも重なっている小節 (負の #DELAY))
				if (lane >= (int)uses.size()) { uses.resize((size_t)lane + 1); }
				uses[(size_t)lane].Add(span);
			}
			if (m->barline >= (int)lanes.ofBarline.size()) { lanes.ofBarline.resize((size_t)m->barline + 1, 0); }
			lanes.ofBarline[(size_t)m->barline] = (unsigned char)lane;
			// 音符: この小節線の FirstNote から、次の小節線の FirstNote の前まで
			if (lane == 0 || !known) { continue; }
			const int first = cd.BarlineDatas[(size_t)m->barline].FirstNote;
			const int last = m->barline + 1 < (int)cd.BarlineDatas.size() ? cd.BarlineDatas[(size_t)m->barline + 1].FirstNote : (int)snap_.notes.size();
			for (int i = (std::max)(first, 0); i < (std::min)(last, (int)snap_.notes.size()); ++i) { lanes.ofNote[(size_t)i] = (unsigned char)lane; }
		}
		lanes.count = (std::max)(1, (int)uses.size());
	}
	// 命令の印: 譜面の文に書いてある命令 (#START・#END と分岐の段の印を除く) と、それが効く時刻
	std::vector<BranchType> branchOf; // (小節線の番号 → 分岐)
	for (const ChartSourceMap::Measure& m : snap_.measures) {
		if (m.barline >= (int)branchOf.size()) { branchOf.resize((size_t)m.barline + 1, BranchType::Null); }
		branchOf[(size_t)m.barline] = m.branch;
	}
	// (文には、ほかの難易度も書いてある: 読み込んだ難易度の所 (前の #END の後ろから、その #END まで) だけを見る)
	const std::vector<std::string>& lines = source.lines;
	auto isEnd = [&lines](int i) { return NoteEditing::CommandNameOf(lines[(size_t)i]) == "#END"; };
	int first = (int)lines.size(), last = -1;
	for (const ChartSourceMap::Measure& m : snap_.measures) {
		first = (std::min)(first, m.firstLine);
		last = (std::max)(last, m.endLine);
	}
	while (first > 0 && !isEnd(first - 1)) { --first; }
	while (last >= 0 && last + 1 < (int)lines.size() && !isEnd(last)) { ++last; }
	for (int i = first; i <= last; ++i) {
		const std::string_view name = NoteEditing::CommandNameOf(lines[(size_t)i]);
		const ChartCommand* command = ChartCommand::Find(name);
		if (name.empty() || (command != nullptr && !command->marker)) { continue; }
		int barline = 0;
		double time = 0;
		if (!map.PositionOfLine(lines, i, barline, time)) { continue; }
		SnapMarker marker;
		marker.time = time;
		marker.text = Text::Trim(lines[(size_t)i]);
		marker.label = ChartLineLabel(source, i);
		marker.branch = barline >= 0 && barline < (int)branchOf.size() ? branchOf[(size_t)barline] : BranchType::Null;
		marker.color = name == "#BPMCHANGE" || (command != nullptr && command->block == ChartCommand::Block::Tempo) ? Rgba(255, 120, 120) : name == "#MEASURE" ? Rgba(200, 160, 255)
			: name == "#SCROLL" ? Rgba(120, 220, 120) : Rgba(197, 134, 192);
		snap_.markers.push_back(std::move(marker));
	}
	std::stable_sort(snap_.markers.begin(), snap_.markers.end(), [](const SnapMarker& a, const SnapMarker& b) { return a.time < b.time; });
}

void ChartEditor::UpdateSnapshotTempo() {
	const ChartData& cd = NotesChart();
	const ChartData& game = ctx_.session.chart; // (演奏中の分岐は、ゲームのもの)
	snap_.branch = game.NowBranchFlag;
	snap_.bpm.clear();
	snap_.tempoNotes.clear();
	cd.ForEachNoteList([&](const auto& notes) {
		double bpm = std::numeric_limits<double>::quiet_NaN();
		// (拍の位置: 前のノーツからの時刻の差 (#DELAY の分を除く。戻るときは引く) × 前のノーツの BPM ÷ 60 を足していく。
		//  BPM の変わるところ・#DELAY は空白でもノーツとして残っているので、区間ごとの BPM で数えられる。
		//  区間: BPM が変わる・1ms より長い #DELAY・時刻が戻るところで分ける)
		using Note = std::decay_t<decltype(notes.front())>;
		const Note* previous = nullptr;
		double beat = 0;
		int segment = 0;
		for (const auto& note : notes) {
			// 今の分岐の、BPM の変わるところ (BPM で流すのに使う。#LAYERSTART で重ねたノーツの BPM は、元の流れの速さではないので除く)
			if (note.IsBranch != BranchType::Null && note.IsBranch != snap_.branch) { continue; }
			const TempoRegion* region = nullptr; // (BPM が少しずつ変わる区間の中)
			if constexpr (std::is_same_v<Note, TMGNoteData>) { region = cd.TempoRegionOf((int)(&note - notes.data())); }
			if (region != nullptr && !note.Overlay()) {
				// (区間の始めで、区間の間の分をまとめて)
				if (&note == &notes[(size_t)region->First]) { AddTempoRegion(snap_.bpm, *region, note.AbsTime - cd.BlankTime, notes[(size_t)region->Last()].AbsTime - note.AbsTime); }
				bpm = std::numeric_limits<double>::quiet_NaN();
			}
			else if (note.BPM != bpm && !note.Overlay()) {
				snap_.bpm.emplace_back(note.AbsTime - cd.BlankTime, note.BPM);
				bpm = note.BPM;
			}
			if (previous != nullptr) {
				const double gap = note.AbsTime - previous->AbsTime - previous->DelayTime;
				beat += gap * std::abs(previous->BPM) / 60;
				if (note.BPM != previous->BPM || std::abs(previous->DelayTime) > 1e-3 || gap < -1e-3 || region != nullptr) { ++segment; } // (BPM が変わり続ける間は、1 つずつ)
			}
			previous = &note;
			const bool hit = (note.Type >= '1' && note.Type <= '4') || note.Type == 'A' || note.Type == 'B';
			if (hit && !note.DummyFlag) { snap_.tempoNotes.push_back({ note.AbsTime - cd.BlankTime, beat, segment }); }
		}
	});
	// (時刻の順に。同じ区間の同時のノーツは 1 つに)
	std::stable_sort(snap_.tempoNotes.begin(), snap_.tempoNotes.end(), [](const TempoEstimate::NoteAnchor& x, const TempoEstimate::NoteAnchor& y) { return x.time < y.time; });
	snap_.tempoNotes.erase(std::unique(snap_.tempoNotes.begin(), snap_.tempoNotes.end(), [](const TempoEstimate::NoteAnchor& x, const TempoEstimate::NoteAnchor& y) {
		return x.segment == y.segment && std::abs(x.time - y.time) <= 1e-3;
	}), snap_.tempoNotes.end());
	snap_.warp.Build(snap_.bpm);
}

void ChartEditor::DrawNotesPanel() {
	if (!ui_->Begin(EditorUi::PanelWindowName(ctx_.lang, Panel::Notes), &panelOpen_[(size_t)Panel::Notes], EditorDraw::TimePanelFlags)) {
		ui_->End();
		return;
	}
	// ノーツエディターは、ほかの時間軸のパネル (波形・タイムラインなど) と別の拡大率と送り位置を持つ:
	// このパネルを描く間だけ、時間軸の値をノーツエディターのものと入れ替える (今の時刻の追いかけも、このパネルの幅で)
	struct AxisSwap {
		ChartEditor& e;
		explicit AxisSwap(ChartEditor& editor) : e(editor) { Swap(); }
		~AxisSwap() { Swap(); }
		void Swap() {
			std::swap(e.viewStart_, e.notesAxis_.viewStart);
			std::swap(e.pxPerSec_, e.notesAxis_.pxPerSec);
			std::swap(e.followOffset_, e.notesAxis_.followOffset);
			std::swap(e.followTarget_, e.notesAxis_.followTarget);
			std::swap(e.followClock_, e.notesAxis_.followClock);
			std::swap(e.axisWidth_, e.notesAxis_.width);
			std::swap(e.wheelStep_, e.notesAxis_.wheelStep);
		}
	} axisSwap(*this);
	// BPM で流す: このパネルの時間軸を、BPM に比例して伸び縮みさせる (描く間だけ)
	UpdateNotesSnapshot();
	struct WarpScope {
		ChartEditor& e;
		WarpScope(ChartEditor& editor, const TimeWarp* warp) : e(editor) { e.axisWarp_ = warp; }
		~WarpScope() { e.axisWarp_ = nullptr; }
	} warpScope(*this, notesBpmFlow_ && !snap_.warp.knots.empty() ? &snap_.warp : nullptr);
	FollowPlayhead();
	const Localization& lang = ctx_.lang;
	DrawNotesToolbar();
	const Vec2 size = ui_->Avail();
	const float width = (std::max)(size.x, 1.0f), height = (std::max)(size.y, 1.0f);
	axisWidth_ = width; // (次のフレームの追いかけに使う)
	const Vec2 p0 = ui_->CursorPos();
	const Vec2 p1(p0.x + width, p0.y + height);
	ui_->InvisibleButton("##notes", Vec2(width, height), gui::ButtonLeft | gui::ButtonRight);
	double mouseTime = 0;
	// (段のスクロールバーをつまんでいる間は、時間軸を動かさず、放しても置かない)
	const bool barHeld = laneBarBranch_ >= 0;
	const bool clicked = HandleTimeAxisInput(p0.x, width, mouseTime, !barHeld) && !barHeld;
	if (axisWarp_ != nullptr) { mouseTime = axisWarp_->Unmap(mouseTime); } // (伸び縮みした時間軸から、曲の時刻へ)
	const bool hovered = ui_->IsItemHovered();
	gui::DrawList* draw = &ui_->Draw();
	draw->Fill(p0, p1, EditorDraw::Background);
	draw->PushClip(p0, p1);

	const ChartData& cd = ctx_.session.chart;
	const float lineHeight = ui_->LineHeight();
	TimeAxisView view;
	FillAxisView(view, p0.x, p0.y, p1.x, p1.y);

	// 段: 分岐を並べて出すなら 普通・玄人・達人 の 3 段 (分岐の外の音符はどの段にも)、そうでなければ書き換える分岐の 1 段
	rowBranch_ = BranchType::Null;
	const BranchType editing = NotesBranch();
	const bool parallel = notesParallel_ && ChartHasBranches();
	std::vector<BranchType> rows;
	if (parallel) { rows = { BranchType::Normal, BranchType::Expert, BranchType::Master }; }
	else { rows = { editing }; }
	bool splitLanes = false; // (重なった小節を上下に分けている段がある)
	for (BranchType b : rows) { splitLanes = splitLanes || snap_.lanes[(size_t)b].count > 1; }
	const float bandTop = p0.y + lineHeight;
	const float bandBottom = parallel || splitLanes ? p1.y - lineHeight - 4 : p1.y; // (並べる・分けるときは、下の端の使い方の行と重ねない)
	const float rowHeight = (std::max)((bandBottom - bandTop) / (float)rows.size(), 8.0f);
	// (時間の重なった小節があれば、段の中をさらに上下に分ける: 小節の段 l の音符の高さ。
	// VisibleNoteLanes 段より多ければ、その段の数の高さで出し、laneScroll_ の分だけ縦に送る)
	auto lanesOf = [&](size_t row) -> const NoteLanes& { return snap_.lanes[(size_t)rows[row]]; };
	auto scrollable = [&](size_t row) { return lanesOf(row).count > VisibleNoteLanes; };
	auto subHeight = [&](size_t row) { return rowHeight / (float)(std::min)(lanesOf(row).count, VisibleNoteLanes); };
	auto maxScroll = [&](size_t row) { return (float)(std::max)(lanesOf(row).count - VisibleNoteLanes, 0); };
	auto laneScroll = [&](size_t row) { return std::clamp(laneScroll_[(size_t)rows[row]], 0.0f, maxScroll(row)); };
	auto rowTopOf = [&](size_t row) { return bandTop + rowHeight * (float)row; };
	auto laneTop = [&](size_t row, int lane) { return rowTopOf(row) + subHeight(row) * ((float)lane - laneScroll(row)); };
	auto laneAt = [&](size_t row, int lane) { return laneTop(row, lane) + subHeight(row) * 0.5f; };
	auto laneOf = [&](size_t row) { return laneAt(row, 0); };
	const float markerY = rowTopOf(0) + subHeight(0) * 0.5f; // (命令の印をつなぐ高さ。段を送っても動かさない)
	// (段を縦に送れるときは、段の外へはみ出したものを切る。切ったら true)
	auto pushRowClip = [&](size_t row) {
		if (!scrollable(row)) { return false; }
		draw->PushClip(Vec2(p0.x, rowTopOf(row)), Vec2(p1.x, rowTopOf(row) + rowHeight));
		return true;
	};
	float smallest = rowHeight; // (いちばん低い段の高さ)
	for (size_t r = 0; r < rows.size(); ++r) { smallest = (std::min)(smallest, subHeight(r)); }
	view.noteScale = std::clamp(smallest / 44, parallel || smallest < rowHeight ? 0.6f : 1.2f, 3.0f) * noteZoom_;
	const float tick = 8 * view.noteScale; // 分割の線の半分の長さ
	// 下の段の小節の番号は、その段の上の端に書く (線や音符と重ならない高さがあれば。無ければ、いちばん上の行に)
	auto numbered = [&](size_t row) { return subHeight(row) * 0.5f - tick * 1.6f >= lineHeight; };
	// マウスのある段 (並べているときは、その段の分岐に置く・消す)。いなければ書き換える分岐の段
	size_t activeRow = 0;
	for (size_t r = 0; r < rows.size(); ++r) {
		if (rows[r] == editing) { activeRow = r; }
	}
	if (parallel && hovered) {
		activeRow = (size_t)std::clamp((int)((ui_->Io().mouse.y - bandTop) / rowHeight), 0, (int)rows.size() - 1);
		rowBranch_ = rows[activeRow];
	}
	// Alt + ホイール: マウスのある段の、重なった小節の段を縦に送る
	if (hovered && ui_->Io().alt && ui_->Io().wheel != 0 && scrollable(activeRow)) {
		laneScroll_[(size_t)rows[activeRow]] = std::clamp(laneScroll(activeRow) - ui_->Io().wheel, 0.0f, maxScroll(activeRow));
	}
	// 右の端のスクロールバー: つまんで縦に送る (つまみの外を押したら、そこがつまみの真ん中になるよう送ってから、つまむ)
	{
		const Vec2 mouse = ui_->Io().mouse;
		auto barLane = [&](size_t row) { return (mouse.y - rowTopOf(row)) / rowHeight * (float)lanesOf(row).count; }; // (バーの上の位置を、段の数で)
		if (!ui_->IsMouseDown(gui::MouseLeft)) { laneBarBranch_ = -1; }
		const bool onBar = hovered && scrollable(activeRow) && mouse.x >= p1.x - LaneBarWidth && mouse.y >= rowTopOf(activeRow) && mouse.y < rowTopOf(activeRow) + rowHeight;
		if (onBar && ui_->IsMouseClicked(gui::MouseLeft)) {
			const float lane = barLane(activeRow);
			float& scroll = laneScroll_[(size_t)rows[activeRow]];
			scroll = laneScroll(activeRow);
			if (lane < scroll || lane > scroll + VisibleNoteLanes) { scroll = std::clamp(lane - VisibleNoteLanes * 0.5f, 0.0f, maxScroll(activeRow)); }
			laneBarBranch_ = (int)rows[activeRow];
			laneBarGrab_ = lane - scroll;
		}
		for (size_t r = 0; r < rows.size(); ++r) {
			if ((int)rows[r] == laneBarBranch_ && scrollable(r)) { laneScroll_[(size_t)rows[r]] = std::clamp(barLane(r) - laneBarGrab_, 0.0f, maxScroll(r)); }
		}
		if (onBar || laneBarBranch_ >= 0) { ui_->SetCursor(gui::Cursor::ResizeNS); }
	}
	// (重なった小節の段: マウスのある段の小節に置く・消す)
	notesLane_ = -1;
	if (hovered && lanesOf(activeRow).count > 1) {
		const float lane = (ui_->Io().mouse.y - rowTopOf(activeRow)) / subHeight(activeRow) + laneScroll(activeRow);
		notesLane_ = std::clamp((int)std::floor(lane), 0, lanesOf(activeRow).count - 1);
	}

	std::string reason;
	const bool canEdit = CanEditChart(reason, true);
	// (読み直している・保存していない文を読んでいる間は、理由ではなく使い方を出したまま)
	const Document* chartDoc = ChartDocument();
	const bool drafting = chartDoc != nullptr && ChartDirty() && !DraftCurrent() && !DraftFailed();
	const bool reloading = reloadRequested_ || mapStale_ || !ctx_.scene.Is(SceneId::Playing) || drafting;
	UpdateNotesSnapshot();
	if (parallel) {
		// 段の名前 (左上) と、書き換える分岐の段を少し明るく
		for (size_t r = 0; r < rows.size(); ++r) {
			const float top = bandTop + rowHeight * (float)r;
			if (rows[r] == editing) { draw->Fill(Vec2(p0.x, top), Vec2(p1.x, top + rowHeight), Rgba(255, 255, 255, 10)); }
			if (r > 0) { draw->Line(Vec2(p0.x, top), Vec2(p1.x, top), Rgba(255, 255, 255, 30)); }
		}
	}
	if (!snap_.measures.empty()) {
		// 小節 (分岐の外と、段の分岐) と、その分割の線 (詰まりすぎるなら拍だけ・小節線だけ)。
		// 譜面を読み直している間も、前に読んだものを出しておく (置いたときに点滅しない)
		for (size_t r = 0; r < rows.size(); ++r) {
			const float rowTop = parallel ? bandTop + rowHeight * (float)r : bandTop;
			const float rowBottom = parallel ? rowTop + rowHeight : p1.y;
			const NoteLanes& lanes = lanesOf(r);
			const bool clipped = pushRowClip(r);
			if (lanes.count > 1) {
				// (重なった小節の段の区切り)
				for (int l = 1; l < lanes.count; ++l) {
					const float y = laneTop(r, l);
					for (float x = p0.x; x < p1.x; x += 10) { draw->Line(Vec2(x, y), Vec2((std::min)(x + 5, p1.x), y), Rgba(255, 255, 255, 30)); }
				}
			}
			BranchType previous = BranchType::Null;
			std::vector<LabelSpots> laneSpots((size_t)lanes.count);
			for (const ChartSourceMap::Measure& m : snap_.measures) {
				if (m.branch != BranchType::Null && m.branch != rows[r]) { continue; }
				const bool branchStart = m.branch != previous;
				previous = m.branch;
				const float x0 = view.X(m.start), x1 = view.X(m.end);
				const float xLow = (std::min)(x0, x1), xHigh = (std::max)(x0, x1); // (負の拍子の小節は、終わりが左)
				if (xHigh < p0.x || xLow > p1.x) { continue; }
				if (m.branch != BranchType::Null) {
					// 分岐の段の中: 段の色を薄く敷き、(1 段のときは) 始まりに段の名前を出す
					const ColorA branchColor = EditorDraw::BranchColor(m.branch);
					draw->Fill(Vec2(xLow, rowTop), Vec2(xHigh, rowBottom), (branchColor & 0x00FFFFFF) | 0x22000000);
					if (branchStart && !parallel) {
						const char* name = m.branch == BranchType::Normal ? TrKey("普通 (#N)") : m.branch == BranchType::Expert ? TrKey("玄人 (#E)") : TrKey("達人 (#M)");
						// (上の行の、小節の番号の右に。段を送れるときの切り取りの外)
						draw->PushClip(p0, p1, false);
						draw->Text(Vec2(x0 + ui_->TextSize(std::to_string(m.barline)).x + 8, p0.y), branchColor, lang.Tr(name));
						draw->PopClip();
					}
				}
				const int lane = lanes.LaneOf(m.barline);
				const float laneY = laneAt(r, lane);
				// (マス目は拍子に合わせる: 3/4 で 16 分割なら 12 マス。拍 (4 分音符) ごとに長い線)
				const int ticks = TicksOf(m);
				const int perBeat = ticks == division_ * std::abs(m.beat) && division_ % 4 == 0 ? division_ / 4 : 0;
				const float spacing = std::abs(x1 - x0) / ticks;
				const int step = spacing >= 4 ? 1 : (perBeat > 0 && spacing * perBeat >= 4 ? perBeat : ticks);
				for (int g = step; g < ticks; g += step) {
					const float x = view.X(m.TimeAt((double)g / ticks));
					const bool beat = perBeat > 0 && g % perBeat == 0;
					draw->Line(Vec2(x, laneY - tick * (beat ? 1.5f : 1.0f)), Vec2(x, laneY + tick * (beat ? 1.5f : 1.0f)), beat ? EditorDraw::BarlineColor : EditorDraw::GridColor);
				}
				// 小節線と番号 (分岐の外の小節は、どの段にも通して 1 回。分岐の小節は、その段の中だけ。番号は書き換える分岐のもの。
				// 重なった小節を分けているときは、その小節の段の中だけ)
				const bool common = m.branch == BranchType::Null && lanes.count == 1;
				if (common && r > 0) { continue; }
				const bool cursor = m.barline == cd.BarlineIndex && cd.ChartCreateMode;
				const float lineTop = lanes.count > 1 ? laneTop(r, lane) : common ? bandTop : rowTop;
				const float lineBottom = lanes.count > 1 ? lineTop + subHeight(r) : common ? p1.y : rowBottom;
				draw->Line(Vec2(x0, lineTop), Vec2(x0, lineBottom), cursor ? EditorDraw::CursorBarColor : EditorDraw::BarlineColor, cursor ? 2.0f : 1.0f);
				if (lane > 0 && numbered(r)) {
					const std::string number = std::to_string(m.barline);
					if (laneSpots[(size_t)lane].Take(x0 + 2, ui_->TextSize(number).x + 6) || cursor) {
						draw->Text(Vec2(x0 + 2, lineTop), cursor ? EditorDraw::CursorBarColor : EditorDraw::DimTextColor, number);
					}
				}
			}
			if (clipped) { draw->PopClip(); }
		}
		// 小節の番号 (分岐の外と、書き換える分岐の小節。下の段のものは、上でその段に書いていなければ)。
		// 重なるなら書かない。先に場所を取るのは、カーソルの小節・いちばん上の段の小節・下の段の小節の順
		const size_t editRow = (size_t)std::distance(rows.begin(), std::find(rows.begin(), rows.end(), editing));
		std::array<std::vector<const ChartSourceMap::Measure*>, 3> labelled;
		for (const ChartSourceMap::Measure& m : snap_.measures) {
			if (m.branch != BranchType::Null && m.branch != editing) { continue; }
			const float x0 = view.X(m.start), x1 = view.X(m.end);
			if ((std::max)(x0, x1) < p0.x || (std::min)(x0, x1) > p1.x) { continue; }
			const bool lower = lanesOf(editRow).LaneOf(m.barline) > 0;
			if (lower && numbered(editRow)) { continue; }
			labelled[m.barline == cd.BarlineIndex && cd.ChartCreateMode ? 0 : lower ? 2 : 1].push_back(&m);
		}
		LabelSpots spots;
		for (size_t order = 0; order < labelled.size(); ++order) {
			for (const ChartSourceMap::Measure* m : labelled[order]) {
				const float x = view.X(m->start) + 2;
				const std::string number = std::to_string(m->barline);
				if (spots.Take(x, ui_->TextSize(number).x + 6)) { draw->Text(Vec2(x, p0.y), order == 0 ? EditorDraw::CursorBarColor : EditorDraw::DimTextColor, number); }
			}
		}
	}
	else {
		DrawBarlinesAndPlayhead(p0.x, p0.y + lineHeight, p1.x, p1.y);
	}
	for (size_t r = 0; r < rows.size(); ++r) {
		const bool clipped = pushRowClip(r);
		for (int l = 0; l < lanesOf(r).count; ++l) { draw->Line(Vec2(p0.x, laneAt(r, l)), Vec2(p1.x, laneAt(r, l)), Rgba(255, 255, 255, 40)); }
		if (clipped) { draw->PopClip(); }
	}
	// 命令の印 (小節の番号の下。分岐の外と、書き換える分岐のもの)。
	// 近い (6px の中の) ものは 1 つにまとめ、2 つまでならそのまま、もっと多ければ「最初の命令 +N」と出す。
	// 名前は 2 段に、重ならないように置き (入らなければ印だけ)、マウスを乗せると、まとめた命令の一覧を出す
	const SnapMarker* hoveredFirst = nullptr;
	size_t hoveredCount = 0;
	{
		const Vec2 mouse = ui_->Io().mouse;
		const float labelTop = p0.y + lineHeight + 2;
		float rowEnd[2] = { -FLT_MAX, -FLT_MAX };
		size_t i = 0;
		while (i < snap_.markers.size()) {
			const SnapMarker& first = snap_.markers[i];
			if (first.branch != BranchType::Null && first.branch != editing) {
				++i;
				continue;
			}
			const float x = view.X(first.time);
			// (まとめるもの: 同じ分岐の印で、6px の中)
			size_t end = i + 1, count = 1;
			std::string label = first.text;
			while (end < snap_.markers.size() && view.X(snap_.markers[end].time) - x < 6) {
				const SnapMarker& next = snap_.markers[end];
				if (next.branch == BranchType::Null || next.branch == editing) {
					if (++count == 2) { label += " / " + next.text; }
				}
				++end;
			}
			if (count > 2) { label = first.text + " " + lang.Format("+{0}", (int)count - 1); }
			if (view.Visible(x, 200)) {
				draw->Line(Vec2(x, labelTop), Vec2(x, markerY - tick * 1.6f), (first.color & 0x00FFFFFF) | 0x90000000, count > 1 ? 2.0f : 1.0f);
				const float width = ui_->TextSize(label).x;
				int row = -1;
				for (int r = 0; r < 2 && row < 0; ++r) {
					if (rowEnd[r] <= x) { row = r; }
				}
				if (row >= 0) {
					rowEnd[row] = x + width + 8;
					draw->Text(Vec2(x + 2, labelTop + lineHeight * (float)row), first.color, label);
				}
				else { draw->Disc(Vec2(x, labelTop + 3), 3, first.color); } // (名前が入らない: 印だけ)
				// マウス: 印の線の近く (上の段から音符の段の上まで)
				const float labelEnd = row >= 0 ? x + width + 2 : x + 4;
				if (hovered && mouse.y >= labelTop && mouse.y <= markerY && mouse.x >= x - 4 && mouse.x <= (std::max)(labelEnd, x + 4)) {
					hoveredFirst = &first;
					hoveredCount = end - i;
					draw->Line(Vec2(x, labelTop), Vec2(x, p1.y), Rgba(255, 255, 255, 120), 1);
				}
			}
			i = end;
		}
	}
	// 音符 (段ごとに、その分岐と分岐の外のもの)
	for (size_t r = 0; r < rows.size(); ++r) {
		view.laneY = laneOf(r);
		view.branch = rows[r];
		const bool clipped = pushRowClip(r);
		if (!snap_.notes.empty()) {
			// (重なった小節を分けているときは、音符をその小節の段に)
			const NoteLanes& lanes = lanesOf(r);
			view.noteLanes = lanes.count > 1 ? &lanes.ofNote : nullptr;
			view.laneStep = subHeight(r);
			EditorDraw::Notes(snap_.notes, view);
			view.noteLanes = nullptr;
		}
		else { cd.ForEachNoteList([&view](const auto& notes) { EditorDraw::Notes(notes, view); }); }
		if (clipped) {
			draw->PopClip();
			// 縦に送った位置 (右の端の細い棒)
			const float top = rowTopOf(r), count = (float)lanesOf(r).count;
			const float thumbTop = top + rowHeight * laneScroll(r) / count;
			const bool held = (int)rows[r] == laneBarBranch_;
			draw->Fill(Vec2(p1.x - LaneBarWidth, top), Vec2(p1.x - 1, top + rowHeight), Rgba(255, 255, 255, 20));
			draw->Fill(Vec2(p1.x - LaneBarWidth + 1, thumbTop), Vec2(p1.x - 2, thumbTop + rowHeight * VisibleNoteLanes / count), Rgba(255, 255, 255, held ? 200 : 110), 3);
		}
	}
	if (parallel) {
		// 段の名前 (音符の上に)
		for (size_t r = 0; r < rows.size(); ++r) {
			const char* name = rows[r] == BranchType::Normal ? TrKey("普通 (#N)") : rows[r] == BranchType::Expert ? TrKey("玄人 (#E)") : TrKey("達人 (#M)");
			const ColorA color = EditorDraw::BranchColor(rows[r]);
			draw->Text(Vec2(p0.x + 4, bandTop + rowHeight * (float)r + 2), rows[r] == editing ? color : (color & 0x00FFFFFF) | 0x90000000, lang.Tr(name));
		}
	}
	view.laneY = laneAt(activeRow, (std::max)(notesLane_, 0)); // (置く印・置きかけの連打は、マウスのある段に)
	view.branch = rows[activeRow];
	if (cd.BarlineDatas.empty() && snap_.measures.empty()) { draw->Text(Vec2(p0.x + 8, view.laneY - 8), EditorDraw::DimTextColor, lang.Tr("譜面を読み込んでいません")); }
	// 下の端: 置けない理由・置きかけの連打・使い方 (読み直している間は、使い方のまま)
	{
		const Vec2 at(p0.x + 6, p1.y - lineHeight - 3);
		if (noteCommand_ > 0 && (canEdit || reloading)) { draw->Text(at, EditorDraw::DimTextColor, lang.Format("左クリックで {0} の命令を置く・右クリックで消す (拍子は小節の頭)", kCommandChoices[(size_t)noteCommand_].name)); }
		else if (!canEdit && !reloading) { draw->Text(at, Rgba(255, 153, 102), reason); }
		else if (rollStart_) { draw->Text(at, Rgba(255, 217, 77), lang.Tr("連打のもう片方の端をクリック (右クリック・Esc でやめる)")); }
		else if (scrollable(activeRow)) { draw->Text(at, EditorDraw::DimTextColor, lang.Tr("左クリックで置く・右クリックで消す (連打・風船は 2 回クリックした間)。Alt + ホイール・右の端の棒で重なった小節の段を送る")); }
		else { draw->Text(at, EditorDraw::DimTextColor, lang.Tr("左クリックで置く・右クリックで消す (連打・風船は 2 回クリックした間)")); }
	}

	// マウスの位置に合う分割の位置と、置く音符の印
	const ChartSourceMap::Measure* measure = nullptr;
	int position = 0;
	double snapped = 0;
	const bool snappedOk = canEdit && hovered && SnapToGrid(mouseTime, measure, position, snapped);
	ColorA color = Rgba(200, 200, 200);
	float radius = 6;
	EditorDraw::NoteLook(noteType_, color, radius);
	radius *= view.noteScale;
	const ColorA ghost = (color & 0x00FFFFFF) | 0x90000000;
	// 連打の 1 つ目の端 (と、マウスまでの帯)
	if (rollStart_ && canEdit) {
		if (const ChartSourceMap::Measure* first = NotesMap().MeasureOfBarline(rollStart_->barline)) {
			const float x = view.X(first->TimeAt((double)rollStart_->position / rollStart_->grid));
			if (snappedOk) {
				const float xMouse = view.X(snapped + cd.BlankTime);
				draw->Fill(Vec2((std::min)(x, xMouse), view.laneY - radius * 0.6f), Vec2((std::max)(x, xMouse), view.laneY + radius * 0.6f), (color & 0x00FFFFFF) | 0x60000000);
			}
			draw->Disc(Vec2(x, view.laneY), radius, color);
			draw->Circle(Vec2(x, view.laneY), radius + 3, Rgba(255, 255, 255, 220), 2);
		}
		else { rollStart_.reset(); }
	}
	if (snappedOk && noteCommand_ > 0) {
		// 命令を置く位置 (拍子は小節の頭)
		const ColorA commandColor = kCommandChoices[(size_t)noteCommand_].color;
		const float x = noteCommand_ == 2 ? view.X(measure->start) : view.X(snapped + cd.BlankTime);
		draw->Line(Vec2(x, p0.y + lineHeight), Vec2(x, p1.y), commandColor, 2);
	}
	else if (snappedOk) { draw->Disc(Vec2(view.X(snapped + cd.BlankTime), view.laneY), radius + 1, ghost); }
	else if (canEdit && hovered && noteCommand_ == 0) {
		// 最後の小節より後ろ: 足す小節の枠 (点線) と、置く音符の印
		int count = 0, after = 0;
		double start = 0, length = 0;
		if (PositionAfterEnd(mouseTime, count, after, start, length)) {
			const double first = start - length * (count - 1);
			for (int k = 0; k < count; ++k) {
				const float x0 = view.X(first + length * k), x1 = view.X(first + length * (k + 1));
				for (float y = p0.y + lineHeight; y < p1.y; y += 8) { draw->Line(Vec2(x0, y), Vec2(x0, (std::min)(y + 4, p1.y)), Rgba(200, 200, 200, 120)); }
				draw->Fill(Vec2(x0, p0.y + lineHeight), Vec2(x1, p1.y), Rgba(255, 255, 255, 12));
			}
			if (!EditorDraw::IsRollStart(noteType_)) {
				const MeasureList sequence = NotesMap().Sequence(NotesBranch());
				const int grid = sequence.empty() ? division_ : TicksOf(*sequence.back());
				draw->Disc(Vec2(view.X(start + length * after / grid), view.laneY), radius + 1, ghost);
			}
			ui_->SetTooltip(lang.Format("小節を {0} 個足して置く", count));
		}
	}

	const float now = view.X(cd.NowTime);
	draw->Line(Vec2(now, p0.y), Vec2(now, p1.y), EditorDraw::PlayheadColor, 2);
	draw->PopClip();

	// 左クリック: 置く (連打・風船は 2 回)。右クリック: 消す (連打を置いている途中なら、やめる)
	const bool rightClicked = hovered && ui_->IsMouseReleased(gui::MouseRight) && ui_->IsMouseStill(gui::MouseRight);
	if (parallel && hovered && (clicked || rightClicked)) { notesBranch_ = rows[activeRow]; } // (並べているときは、押した段の分岐を書き換える分岐にする)
	if (clicked || rightClicked) { NotesClick(mouseTime, !clicked); }
	// キー (パネルを選んでいて、欄に入力していないとき): 1〜7 で音符の種類、8・9・0 で命令 (選んでいる命令なら、その値の欄へ)、
	// B で書き換える分岐を切り替える
	if (ui_->IsWindowFocused() && !ui_->Io().wantText) {
		for (const NoteChoice& choice : kNoteChoices) {
			if (keys_->Pressed(*ui_, NoteKeyOf(choice.type))) {
				noteType_ = choice.type;
				noteCommand_ = 0;
				rollStart_.reset();
			}
		}
		for (int i = 1; i < (int)std::size(kCommandChoices); ++i) {
			if (keys_->Pressed(*ui_, CommandKeyOf(i))) {
				commandValueFocus_ = noteCommand_ == i;
				noteCommand_ = i;
				rollStart_.reset();
			}
		}
		if (keys_->Pressed(*ui_, EditorKey::NotesBranch) && ChartHasBranches()) {
			notesBranch_ = (BranchType)(((int)notesBranch_ + 1) % 4); // (演奏中 → 普通 → 玄人 → 達人 → 演奏中)
			rollStart_.reset();
		}
	}
	if (rollStart_ && ui_->IsWindowFocused() && keys_->Pressed(*ui_, EditorKey::NotesCancel)) {
		rollStart_.reset();
		SetStatus(lang.Tr("連打を置くのをやめました"));
	}
	if (hoveredFirst != nullptr) {
		// 命令の印にマウスを乗せている: まとめた命令の一覧
		const size_t first = (size_t)(hoveredFirst - snap_.markers.data());
		ShowCommandList(first, hoveredCount, editing, view.X(hoveredFirst->time) - 4, p0.y + lineHeight + 2, markerY);
	}
	else if (snappedOk) { ui_->SetTooltip(lang.Format("小節 {0} の {1}/{2}", measure->barline, position, TicksOf(*measure))); }
	DrawCommandList();
	rowBranch_ = BranchType::Null; // (段のマウスは、このパネルの中だけ)
	notesLane_ = -1;
	ui_->End();
}

void ChartEditor::ShowCommandList(size_t first, size_t count, BranchType branch, float x, float above, float below) {
	CommandListState& list = commandList_;
	const double time = snap_.markers[first].time - ctx_.session.chart.BlankTime;
	std::vector<SnapMarker> items;
	for (size_t k = first; k < first + count && k < snap_.markers.size(); ++k) {
		if (snap_.markers[k].branch == BranchType::Null || snap_.markers[k].branch == branch) { items.push_back(snap_.markers[k]); }
	}
	list.fresh = list.fresh || time != list.time || items.size() != list.items.size();
	list.items = std::move(items);
	list.time = time;
	list.x = x;
	list.above = above;
	list.below = below;
	list.until = ui_->Time() + kCommandListGrace;
}

void ChartEditor::DrawCommandList() {
	CommandListState& list = commandList_;
	if (ui_->Time() > list.until) { list.items.clear(); }
	if (list.items.empty()) { return; }
	// 大きさ: 行の数 (kCommandListRows まで) と一番長い行。画面に入らなければ、印の上と下の広いほうに入るだけ
	const gui::Metrics& style = ui_->Style();
	const gui::Rect work = ui_->Work();
	const float rowHeight = ui_->LineStep();
	const std::string header = ctx_.lang.Format("{0} 秒", EditorUi::Short(list.time));
	float contentWidth = ui_->TextSize(header).x;
	const float numberWidth = ui_->TextSize("00000").x + style.itemSpacing.x;
	for (const SnapMarker& marker : list.items) { contentWidth = (std::max)(contentWidth, numberWidth + ui_->TextSize(marker.text).x); }
	const float contentHeight = (float)(list.items.size() + 1) * rowHeight;
	const float fullHeight = (std::min)(contentHeight, (float)kCommandListRows * rowHeight) + style.windowPadding.y * 2;
	const float roomAbove = list.above - work.min.y, roomBelow = work.max.y - list.below;
	const bool above = roomAbove >= fullHeight || roomAbove >= roomBelow;
	float height = (std::min)(fullHeight, (std::max)(above ? roomAbove : roomBelow, rowHeight * 3));
	const bool tall = contentHeight + style.windowPadding.y * 2 > height + 1;
	const float fullWidth = contentWidth + style.windowPadding.x * 2 + (tall ? style.scrollbar : 0);
	const float width = (std::min)(fullWidth, work.Width() * 0.6f);
	const bool wide = fullWidth > width + 1;
	if (wide) { height = (std::min)(height + style.scrollbar, above ? roomAbove : roomBelow); }
	ui_->NextWindowPos(Vec2(std::clamp(list.x, work.min.x, (std::max)(work.min.x, work.max.x - width)), above ? list.above - height : list.below));
	ui_->NextWindowSize(Vec2(width, height));
	// (入りきっているときは、マウスを受け取らない: 下のパネルの邪魔をしない)
	const int flags = gui::WindowNoTitle | gui::WindowNoResize | gui::WindowNoMove | gui::WindowNoSave | gui::WindowNoFocus |
		(tall || wide ? 0 : gui::WindowNoInputs | gui::WindowNoScrollbar) | (wide ? gui::WindowHorizontalScroll : 0);
	if (ui_->Begin("##commandList", nullptr, flags)) {
		ui_->RaiseWindow();
		if (list.fresh) {
			list.fresh = false;
			ui_->SetScrollX(0);
			ui_->SetScrollY(0);
		}
		ui_->TextDisabled(header);
		for (const SnapMarker& marker : list.items) {
			ui_->TextDisabled(std::format("{:>5}", marker.label));
			ui_->SameLine(style.windowPadding.x + numberWidth);
			ui_->TextColored(marker.color, marker.text);
		}
		// (マウスが一覧の中にある・スクロールバーを動かしている間は、出しておく)
		if ((tall || wide) && (ui_->IsWindowHovered() || ui_->IsWindowActive())) { list.until = ui_->Time() + kCommandListGrace; }
	}
	ui_->End();
}

} // namespace tmg

#endif
