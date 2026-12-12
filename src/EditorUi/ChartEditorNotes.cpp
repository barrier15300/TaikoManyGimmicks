// 譜面エディター: ノーツエディター (1 次元。時間軸の上で音符を置く・消す) と、GUI のエディターが譜面を書き換えるときの共通の処理
#include "EditorUi/ChartEditor.h"
#include "App/GameContext.h"
#include "EditorUi/ChartEditorUi.h"

#if TMG_EDITOR
#include "EditorUi/ChartEditorDraw.h"
#include "Editor/EditorKeys.h"
#include <imgui.h>
#include <imgui_internal.h>
#include <TextEditor.h>
#include <misc/cpp/imgui_stdlib.h>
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
	ImU32 color;
};
constexpr CommandChoice kCommandChoices[] = {
	{ "", TrKey("音符"), 0 },
	{ "#BPMCHANGE", TrKey("BPM"), IM_COL32(255, 120, 120, 255) },
	{ "#MEASURE", TrKey("拍子"), IM_COL32(200, 160, 255, 255) },
	{ "#SCROLL", TrKey("スクロール"), IM_COL32(120, 220, 120, 255) },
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

} // namespace

// ------------------------------------------------------------
// 譜面の書き換え (音符のエディター・トランスフォームで共通)
// ------------------------------------------------------------

bool ChartEditor::CanEditChart(std::string& reason, bool draft) const {
	const ChartData& cd = ctx_.session.chart;
	const Localization& lang = ctx_.lang;
	const auto it = std::find_if(docs_.begin(), docs_.end(), [&cd](const auto& doc) { return doc->path == cd.SourcePath; });
	if (!ctx_.scene.Is(SceneId::Playing) || !cd.ChartCreateMode || it == docs_.end()) {
		reason = lang.Tr("書き換えられるのは、譜面制作モードで止めているときだけです");
		return false;
	}
	if (ChartDirty() && draft) {
		// (保存していない文: 裏で読み終えていれば、それで書き換える)
		if (draft_.failedVersion == ChartEditVersion()) {
			reason = lang.Format("書き方の誤りがあるので書き換えられません (直すと書き換えられます): {0}", draft_.error);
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
		doc->text->ReplaceRange(TextEditor::Coordinates(edit.firstLine, 0), TextEditor::Coordinates(edit.lastLine, (std::numeric_limits<int>::max)()), joined);
		AfterProgrammaticEdit(*doc);
		// (この書き換えを覚えておく: テキストの欄の外の Ctrl+Z は、これを戻す)
		lastChartEdit_ = ChartEditGroup();
		lastChartEdit_.docs.emplace_back(doc, doc->editVersion);
		includeNotice_.clear();
	}
	const std::string notice = includeNotice_.empty() ? std::string() : "  " + includeNotice_;
	if (!save) {
		// (保存しない: 文は裏で読み直す。ゲームへは Ctrl+S・F5 で)
		SetStatus(done.empty() ? done : done + "  " + ctx_.lang.Tr("(Ctrl+S で保存して、ゲームに反映)") + notice);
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
		if (const ChartSourceMap::Measure* next = MeasureForEdit(measure->end); next != nullptr && next != measure) {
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
	const NoteLanes& lanes = snapLanes_[(size_t)branch];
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
	if (last.endLine < 0 || last.endLine >= (int)NotesLines().size()) {
		SetStatus(lang.Tr("譜面の文が読み込んだときと違うので、書き換えられません"), true);
		return false;
	}
	// 最後の小節の ',' の行の後ろに、空の小節 (",") と、音符を置く小節を足す (字下げは最後の小節の行と同じ)
	const std::string& endLine = NotesLines()[(size_t)last.endLine];
	const std::string indent = endLine.substr(0, endLine.find_first_not_of(" \t") == std::string::npos ? 0 : endLine.find_first_not_of(" \t"));
	NoteEditing::Edit edit;
	edit.firstLine = edit.lastLine = last.endLine;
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

	const MeasureList sequence = NotesMap().Sequence(NotesBranch());
	const auto firstIt = std::find(sequence.begin(), sequence.end(), &first);
	const auto lastIt = std::find(sequence.begin(), sequence.end(), &last);
	NoteEditing::Edit edit;
	NoteEditing::Error error = NoteEditing::Error::TextChanged;
	if (firstIt != sequence.end() && lastIt != sequence.end() && firstIt <= lastIt) {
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
	const MeasureList sequence = NotesMap().Sequence(NotesBranch());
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
		const size_t comma = notes.find(',', m.endLine == m.firstLine ? m.firstColumn : 0);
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
			// (BPM の値が空なら、その時刻の BPM)
			cd.ForEachNoteList([&](const auto& notes) {
				for (const auto& note : notes) {
					if (note.AbsTime > snapped + cd.BlankTime + 1e-9) { break; }
					if (cd.OnPlayableBranch(note)) { value = NumberParse::ToTrimmed(note.BPM, 3); }
				}
			});
		}
		if (value.empty()) {
			SetStatus(lang.Tr("命令の値を入れてください"), true);
			return false;
		}
		item.before = { cd.TMGChartFlag ? std::string(choice.name) + "(" + value + ")" : std::string(choice.name) + " " + value };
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
			rollPending_ = false;
			AppendMeasures(count, after, EditorDraw::IsRollStart(noteType_) ? '0' : noteType_);
			return;
		}
		SetStatus(lang.Tr("その時刻の小節が見つかりません"), true);
		return;
	}
	if (!EditorDraw::IsRollStart(noteType_)) {
		rollPending_ = false;
		PlaceNote(*measure, TicksOf(*measure), position, noteType_);
		return;
	}
	// 連打・風船: 1 回目で始まり、2 回目で終わり (2 回続けて置いた間が連打になる)
	if (!rollPending_) {
		rollPending_ = true;
		rollBarline_ = measure->barline;
		rollGrid_ = TicksOf(*measure);
		rollPosition_ = position;
		SetStatus(lang.Tr("連打の片方の端を決めました。もう片方の端をクリックしてください (右クリック・Esc でやめる)"));
		return;
	}
	rollPending_ = false;
	const ChartSourceMap::Measure* first = NotesMap().MeasureOfBarline(rollBarline_);
	if (first == nullptr) {
		SetStatus(lang.Tr("その時刻の小節が見つかりません"), true);
		return;
	}
	PlaceRoll(*first, rollGrid_, rollPosition_, *measure, TicksOf(*measure), position, noteType_);
}

void ChartEditor::EraseNote(double songTime) {
	const Localization& lang = ctx_.lang;
	if (rollPending_) {
		rollPending_ = false;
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
	return notesBranch_ != BranchType::Null ? notesBranch_ : ctx_.session.chart.NowBranchFlag;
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
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted(lang.Tr("分岐").c_str());
	ImGui::SameLine();
	ImGui::BeginDisabled(!branches);
	int index = (int)notesBranch_; // (Null・Normal・Expert・Master の順)
	ImGui::SetNextItemWidth(ImGui::CalcTextSize(names[0].c_str()).x + ImGui::GetFrameHeight() * 2);
	if (ImGui::BeginCombo("##notesBranch", names[(size_t)std::clamp(index, 0, 3)].c_str())) {
		for (int i = 0; i < 4; ++i) {
			if (ImGui::Selectable((names[(size_t)i] + "###notesBranch" + std::to_string(i)).c_str(), index == i)) {
				notesBranch_ = (BranchType)i;
				rollPending_ = false;
			}
		}
		ImGui::EndCombo();
	}
	ImGui::EndDisabled();
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_AllowWhenDisabled)) {
		ImGui::SetTooltip("%s", (branches ? lang.Tr("ノーツエディターで見る・書き換える分岐 (#N・#E・#M の段)。B キーで切り替え") : lang.Tr("譜面に分岐がありません")).c_str());
	}
	ImGui::SameLine();
	if (ImGui::SmallButton(EditorUi::Label(lang.Tr("小節を足す"), "appendMeasure").c_str())) { AppendMeasures(1, 0, '0'); }
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
		ImGui::SetTooltip("%s", lang.Tr("最後の小節の後ろに、空の小節 (同じ長さ) を足す。最後の小節より後ろをクリックしても、そこまで小節を足して音符を置く").c_str());
	}
	ImGui::SameLine();
	ImGui::BeginDisabled(!branches);
	if (ImGui::Checkbox(EditorUi::Label(lang.Tr("並べて出す"), "notesParallel").c_str(), &notesParallel_)) { ImGui::MarkIniSettingsDirty(); }
	ImGui::EndDisabled();
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_AllowWhenDisabled)) {
		ImGui::SetTooltip("%s", lang.Tr("普通・玄人・達人を 3 段に並べて出す (分岐の外の音符はどの段にも出す)。マウスのある段の分岐に置く・消す").c_str());
	}
}

void ChartEditor::DrawNotesToolbar() {
	const Localization& lang = ctx_.lang;
	// 分割数 (1 小節を何等分するか。自由に決められる)。拍で出す (osu! 風) なら、1 拍を何等分するか (1/4 = 1 小節の 16 等分)
	ImGui::AlignTextToFramePadding();
	if (ImGui::SmallButton(EditorUi::Label(beatDivisor_ ? lang.Tr("拍") : lang.Tr("分割数"), "divisionMode").c_str())) {
		beatDivisor_ = !beatDivisor_;
		ImGui::MarkIniSettingsDirty();
	}
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
		ImGui::SetTooltip("%s", ((beatDivisor_ ? lang.Tr("1 拍を何等分するか (osu! 風。1/4 = 1 小節の 16 等分。1 小節を 4 拍として数える)") : lang.Tr("1 小節を何等分するか")) + "\n" + lang.Tr("クリックで出し方を切り替える")).c_str());
	}
	ImGui::SameLine();
	ImGui::SetNextItemWidth(ImGui::CalcTextSize("00000").x + ImGui::GetFrameHeight() * 2 + 8);
	if (beatDivisor_) {
		// 拍で入力する: 1/N の N (1 拍を何等分するか)。1 小節では N × 4 等分
		int perBeat = (std::max)(1, division_ / kBeatsPerMeasure);
		if (ImGui::InputInt("##beatDivisor", &perBeat, 1, 2)) { division_ = std::clamp(perBeat, 1, NoteEditing::MaxSlots / kBeatsPerMeasure) * kBeatsPerMeasure; }
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) { ImGui::SetTooltip("%s", lang.Format("1/{0} (1 小節の {1} 等分)", perBeat, division_).c_str()); }
	}
	else {
		ImGui::InputInt("##division", &division_, 1, 4);
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) { ImGui::SetTooltip("%s", lang.Format("1 小節を何等分した位置に置くか (1〜{0})", NoteEditing::MaxSlots).c_str()); }
	}
	division_ = std::clamp(division_, 1, NoteEditing::MaxSlots);
	for (int preset : kDivisionPresets) {
		EditorDraw::SameLineIfFits(ImGui::CalcTextSize(DivisionLabel(preset, beatDivisor_).c_str()).x + ImGui::GetStyle().FramePadding.x * 2, 2);
		const bool selected = division_ == preset;
		ImGui::PushStyleColor(ImGuiCol_Button, selected ? EditorDraw::AccentColor : IM_COL32(51, 51, 55, 255));
		if (ImGui::SmallButton((DivisionLabel(preset, beatDivisor_) + "###division" + std::to_string(preset)).c_str())) { division_ = preset; }
		ImGui::PopStyleColor();
	}
	// 拡大率 (時間軸の px/秒) と音符の大きさ (入らなければ次の行へ)
	EditorDraw::SameLineIfFits(ImGui::CalcTextSize(lang.Tr("拡大").c_str()).x + 180, 16);
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted(lang.Tr("拡大").c_str());
	ImGui::SameLine();
	float zoom = (float)pxPerSec_;
	if (EditorDraw::SliderWithInput("zoom", zoom, (float)MinPxPerSec, (float)MaxPxPerSec, "%.0f px/s", 100, 56, ImGuiSliderFlags_Logarithmic, "%.0f").changed) {
		// (今の時刻の位置を動かさずに拡大・縮小する)
		const double now = AxisNow();
		const double offset = (now - viewStart_) * pxPerSec_;
		pxPerSec_ = zoom;
		viewStart_ = now - offset / pxPerSec_;
		followTarget_ = std::numeric_limits<double>::quiet_NaN();
	}
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) { ImGui::SetTooltip("%s", lang.Tr("ノーツエディターの拡大率 (1 秒の幅。波形・タイムラインとは別。ホイールでも変えられる)").c_str()); }
	EditorDraw::SameLineIfFits(ImGui::CalcTextSize(lang.Tr("BPM で流す").c_str()).x + 30);
	if (ImGui::Checkbox(EditorUi::Label(lang.Tr("BPM で流す"), "bpmFlow").c_str(), &notesBpmFlow_)) {
		followTarget_ = std::numeric_limits<double>::quiet_NaN();
		ImGui::MarkIniSettingsDirty();
	}
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) { ImGui::SetTooltip("%s", lang.Tr("ゲームの画面と同じく、BPM が速いところほど速く流れる (音符の間が広い) ように並べる。基準は最初の BPM。拡大率は、その BPM での 1 秒の幅").c_str()); }
	EditorDraw::SameLineIfFits(ImGui::CalcTextSize(lang.Tr("音符").c_str()).x + 150);
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted(lang.Tr("音符").c_str());
	ImGui::SameLine();
	if (EditorDraw::SliderWithInput("noteZoom", noteZoom_, 0.25f, 4.0f, "x%.2f", 80, 48, ImGuiSliderFlags_Logarithmic).changed) { ImGui::MarkIniSettingsDirty(); }
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) { ImGui::SetTooltip("%s", lang.Tr("音符の大きさの倍率").c_str()); }
	// 置くもの: 音符か命令 (BPM・拍子・スクロール。8・9・0 のキーでも選べる)
	float modeWidth = 0;
	for (const CommandChoice& choice : kCommandChoices) { modeWidth += ImGui::CalcTextSize(lang.Tr(choice.label).c_str()).x + ImGui::GetStyle().FramePadding.x * 2 + 2; }
	(void)modeWidth; // (置くもののボタンは、いつも次の行から)
	for (int i = 0; i < (int)std::size(kCommandChoices); ++i) {
		const CommandChoice& choice = kCommandChoices[(size_t)i];
		const bool selected = noteCommand_ == i;
		ImGui::PushStyleColor(ImGuiCol_Button, selected ? EditorDraw::AccentColor : IM_COL32(51, 51, 55, 255));
		if (choice.color != 0 && !selected) { ImGui::PushStyleColor(ImGuiCol_Text, choice.color); }
		if (ImGui::SmallButton((lang.Tr(choice.label) + "###mode" + std::to_string(i)).c_str())) {
			noteCommand_ = i;
			rollPending_ = false;
		}
		if (choice.color != 0 && !selected) { ImGui::PopStyleColor(); }
		ImGui::PopStyleColor();
		if (i > 0 && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
			std::string tip = lang.Format("左クリックで {0} の命令を置く・右クリックで消す", choice.name);
			if (const std::string key = keys_->Name(CommandKeyOf(i)); !key.empty()) { tip += "\n" + lang.Format("{0} キー (選んでいるときに押すと、値の欄へ)", key); }
			ImGui::SetTooltip("%s", tip.c_str());
		}
		ImGui::SameLine(0, 2);
	}
	if (noteCommand_ > 0) {
		// 命令の値 (式も書ける。.tmg なら括弧の中、.tja なら命令の後ろ)
		ImGui::SetNextItemWidth(110);
		if (commandValueFocus_) {
			// (選んでいる命令のキーをもう一度押した: 値の欄に入力する。Enter で戻る)
			ImGui::SetKeyboardFocusHere();
			commandValueFocus_ = false;
		}
		ImGui::InputTextWithHint("##commandValue", noteCommand_ == 1 ? lang.Tr("(空ならその時刻の BPM)").c_str() : "", &commandValue_[noteCommand_]);
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
			const char* hint = noteCommand_ == 1 ? TrKey("BPM の値 (空なら、置く時刻の BPM)") : noteCommand_ == 2 ? TrKey("拍子 (4/4・3/4 など。小節の頭に置く)") : TrKey("スクロールの値 (1.5 など。.tmg は 1, 0.5 のように複素数も)");
			ImGui::SetTooltip("%s", lang.Tr(hint).c_str());
		}
		ImGui::NewLine();
		return;
	}
	EditorDraw::SameLineIfFits(ImGui::CalcTextSize(lang.Tr("演奏中の分岐 ({0})").c_str()).x + 160, 16);
	DrawNotesBranchChoice();
	// 音符の種類 (入らなければ次の行へ。1〜7 のキーでも選べる)
	float typesWidth = 0;
	for (const NoteChoice& choice : kNoteChoices) { typesWidth += ImGui::CalcTextSize(lang.Tr(choice.label).c_str()).x + ImGui::GetStyle().FramePadding.x * 2 + 2; }
	EditorDraw::SameLineIfFits(typesWidth, 12);
	for (const NoteChoice& choice : kNoteChoices) {
		ImU32 color = IM_COL32(150, 150, 150, 255);
		float radius = 0;
		EditorDraw::NoteLook(choice.type, color, radius);
		const bool selected = noteType_ == choice.type;
		ImGui::PushStyleColor(ImGuiCol_Button, selected ? EditorDraw::AccentColor : IM_COL32(51, 51, 55, 255));
		ImGui::PushStyleColor(ImGuiCol_Text, selected ? IM_COL32(255, 255, 255, 255) : color);
		const std::string label = lang.Tr(choice.label) + "###type" + choice.type;
		if (ImGui::SmallButton(label.c_str())) {
			noteType_ = choice.type;
			rollPending_ = false;
		}
		ImGui::PopStyleColor(2);
		if (const std::string key = keys_->Name(NoteKeyOf(choice.type)); !key.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) { ImGui::SetTooltip("%s", lang.Format("{0} キー", key).c_str()); }
		ImGui::SameLine(0, 2);
	}
	ImGui::NewLine();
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
		key = -(draft_.generation + 2);
	}
	else {
		const ChartData& game = ctx_.session.chart;
		if (reloadRequested_ || mapStale_ || !ctx_.scene.Is(SceneId::Playing) || game.BarlineDatas.empty()) { return; }
		key = mapGeneration_;
	}
	if (snapGeneration_ == key) { return; }
	snapGeneration_ = key;
	rollPending_ = false; // (小節が変わったかもしれないので、置きかけの連打はやめる)
	const ChartData& cd = NotesChart();
	const ChartData& game = ctx_.session.chart; // (演奏中の分岐は、ゲームのもの)
	snapMeasures_ = NotesMap().Measures();
	snapNotes_.clear();
	snapMarkers_.clear();
	cd.ForEachNoteList([&](const auto& notes) {
		snapNotes_.reserve(notes.size());
		double bpm = std::numeric_limits<double>::quiet_NaN();
		snapBpm_.clear();
		snapTempoNotes_.clear();
		// (拍の位置: 前のノーツからの時刻の差 (#DELAY の分を除く。戻るときは引く) × 前のノーツの BPM ÷ 60 を足していく。
		//  BPM の変わるところ・#DELAY は空白でもノーツとして残っているので、区間ごとの BPM で数えられる。
		//  区間: BPM が変わる・1ms より長い #DELAY・時刻が戻るところで分ける)
		using Note = std::decay_t<decltype(notes.front())>;
		const Note* previous = nullptr;
		double beat = 0;
		int segment = 0;
		for (const auto& note : notes) {
			SnapNote item;
			item.AbsTime = note.AbsTime;
			item.Type = note.Type;
			item.IsBranch = note.IsBranch;
			item.DummyFlag = note.DummyFlag;
			item.RollFlag = note.RollFlag;
			item.RollEndIndex = note.RollEndIndex;
			snapNotes_.push_back(item);
			// 今の分岐の、BPM の変わるところ (BPM で流すのに使う)
			if (!game.OnPlayableBranch(note)) { continue; }
			if (note.BPM != bpm) {
				snapBpm_.emplace_back(note.AbsTime - cd.BlankTime, note.BPM);
				bpm = note.BPM;
			}
			if (previous != nullptr) {
				const double gap = note.AbsTime - previous->AbsTime - previous->DelayTime;
				beat += gap * std::abs(previous->BPM) / 60;
				if (note.BPM != previous->BPM || std::abs(previous->DelayTime) > 1e-3 || gap < -1e-3) { ++segment; }
			}
			previous = &note;
			const bool hit = (note.Type >= '1' && note.Type <= '4') || note.Type == 'A' || note.Type == 'B';
			if (hit && !note.DummyFlag) { snapTempoNotes_.push_back({ note.AbsTime - cd.BlankTime, beat, segment }); }
		}
	});
	// (時刻の順に。同じ区間の同時のノーツは 1 つに)
	std::stable_sort(snapTempoNotes_.begin(), snapTempoNotes_.end(), [](const TempoEstimate::NoteAnchor& x, const TempoEstimate::NoteAnchor& y) { return x.time < y.time; });
	snapTempoNotes_.erase(std::unique(snapTempoNotes_.begin(), snapTempoNotes_.end(), [](const TempoEstimate::NoteAnchor& x, const TempoEstimate::NoteAnchor& y) {
		return x.segment == y.segment && std::abs(x.time - y.time) <= 1e-3;
	}), snapTempoNotes_.end());
	notesWarp_.Build(snapBpm_);
	// 時間の範囲が重なった小節を並べる段 (分岐ごと)
	for (size_t b = 0; b < snapLanes_.size(); ++b) {
		NoteLanes& lanes = snapLanes_[b];
		lanes = NoteLanes();
		lanes.ofNote.assign(snapNotes_.size(), 0);
		std::vector<const ChartSourceMap::Measure*> order;
		for (const ChartSourceMap::Measure& m : snapMeasures_) {
			if (m.branch == BranchType::Null || (size_t)m.branch == b) { order.push_back(&m); }
		}
		std::stable_sort(order.begin(), order.end(), [](const ChartSourceMap::Measure* x, const ChartSourceMap::Measure* y) { return x->barline < y->barline; });
		constexpr double kEpsilon = 1e-4; // (これより小さい重なり・長さは無いものとする)
		std::vector<double> laneEnd; // (段ごとの、最後に置いた小節の終わり)
		for (const ChartSourceMap::Measure* m : order) {
			const bool known = m->barline > 0 && m->barline < (int)cd.BarlineDatas.size(); // (cd: ノーツエディターの譜面)
			// (小節の範囲。負の拍子の小節は、終わりから頭まで。ChartSourceMap の小節の長さで決めたもの)
			const double low = m->Low(), high = m->High();
			int lane = 0;
			if (high - low > kEpsilon) {
				lane = -1;
				for (size_t l = 0; l < laneEnd.size() && lane < 0; ++l) {
					if (laneEnd[l] <= low + kEpsilon) { lane = (int)l; }
				}
				if (lane < 0) {
					lane = (std::min)((int)laneEnd.size(), MaxNoteLanes - 1);
					if (lane == (int)laneEnd.size()) { laneEnd.push_back(0); }
				}
				laneEnd[(size_t)lane] = (std::max)(laneEnd[(size_t)lane], high);
			}
			if (m->barline >= (int)lanes.ofBarline.size()) { lanes.ofBarline.resize((size_t)m->barline + 1, 0); }
			lanes.ofBarline[(size_t)m->barline] = (unsigned char)lane;
			// 音符: この小節線の FirstNote から、次の小節線の FirstNote の前まで
			if (lane == 0 || !known) { continue; }
			const int first = cd.BarlineDatas[(size_t)m->barline].FirstNote;
			const int last = m->barline + 1 < (int)cd.BarlineDatas.size() ? cd.BarlineDatas[(size_t)m->barline + 1].FirstNote : (int)snapNotes_.size();
			for (int i = (std::max)(first, 0); i < (std::min)(last, (int)snapNotes_.size()); ++i) { lanes.ofNote[(size_t)i] = (unsigned char)lane; }
		}
		lanes.count = (std::max)(1, (int)laneEnd.size());
	}
	// 命令の印: 譜面の文に書いてある命令 (#START・#END と分岐の段の印を除く) と、それが効く時刻
	std::vector<BranchType> branchOf; // (小節線の番号 → 分岐)
	for (const ChartSourceMap::Measure& m : snapMeasures_) {
		if (m.barline >= (int)branchOf.size()) { branchOf.resize((size_t)m.barline + 1, BranchType::Null); }
		branchOf[(size_t)m.barline] = m.branch;
	}
	for (int i = 0; i < (int)NotesLines().size(); ++i) {
		const std::string_view name = NoteEditing::CommandNameOf(NotesLines()[(size_t)i]);
		if (name.empty() || name == "#START" || name == "#END" || name == "#N" || name == "#E" || name == "#M" || name == "#BRANCHEND") { continue; }
		int barline = 0;
		double time = 0;
		if (!NotesMap().PositionOfLine(NotesLines(), i, barline, time)) { continue; }
		SnapMarker marker;
		marker.time = time;
		marker.text = Text::Trim(NotesLines()[(size_t)i]);
		marker.line = i;
		marker.label = ChartLineLabel(NotesSource(), i);
		marker.branch = barline >= 0 && barline < (int)branchOf.size() ? branchOf[(size_t)barline] : BranchType::Null;
		marker.color = name == "#BPMCHANGE" ? IM_COL32(255, 120, 120, 255) : name == "#MEASURE" ? IM_COL32(200, 160, 255, 255)
			: name == "#SCROLL" ? IM_COL32(120, 220, 120, 255) : IM_COL32(197, 134, 192, 255);
		snapMarkers_.push_back(std::move(marker));
	}
	std::stable_sort(snapMarkers_.begin(), snapMarkers_.end(), [](const SnapMarker& a, const SnapMarker& b) { return a.time < b.time; });
}

void ChartEditor::DrawNotesPanel() {
	DockBesideOnFirstUse(Panel::Timeline);
	if (!ImGui::Begin(EditorUi::PanelWindowName(ctx_.lang, Panel::Notes).c_str(), &panelOpen_[(size_t)Panel::Notes], EditorDraw::TimePanelFlags)) {
		ImGui::End();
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
	} warpScope(*this, notesBpmFlow_ && !notesWarp_.knots.empty() ? &notesWarp_ : nullptr);
	FollowPlayhead();
	const Localization& lang = ctx_.lang;
	DrawNotesToolbar();
	const ImVec2 size = ImGui::GetContentRegionAvail();
	const float width = (std::max)(size.x, 1.0f), height = (std::max)(size.y, 1.0f);
	axisWidth_ = width; // (次のフレームの追いかけに使う)
	const ImVec2 p0 = ImGui::GetCursorScreenPos();
	const ImVec2 p1(p0.x + width, p0.y + height);
	ImGui::InvisibleButton("##notes", ImVec2(width, height), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
	double mouseTime = 0;
	// (段のスクロールバーをつまんでいる間は、時間軸を動かさず、放しても置かない)
	const bool barHeld = laneBarBranch_ >= 0;
	const bool clicked = HandleTimeAxisInput(p0.x, width, mouseTime, !barHeld) && !barHeld;
	if (axisWarp_ != nullptr) { mouseTime = axisWarp_->Unmap(mouseTime); } // (伸び縮みした時間軸から、曲の時刻へ)
	const bool hovered = ImGui::IsItemHovered();
	ImDrawList* draw = ImGui::GetWindowDrawList();
	draw->AddRectFilled(p0, p1, EditorDraw::Background);
	draw->PushClipRect(p0, p1, true);

	const ChartData& cd = ctx_.session.chart;
	const float lineHeight = ImGui::GetTextLineHeight();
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
	for (BranchType b : rows) { splitLanes = splitLanes || snapLanes_[(size_t)b].count > 1; }
	const float bandTop = p0.y + lineHeight;
	const float bandBottom = parallel || splitLanes ? p1.y - lineHeight - 4 : p1.y; // (並べる・分けるときは、下の端の使い方の行と重ねない)
	const float rowHeight = (std::max)((bandBottom - bandTop) / (float)rows.size(), 8.0f);
	// (時間の重なった小節があれば、段の中をさらに上下に分ける: 小節の段 l の音符の高さ。
	// VisibleNoteLanes 段より多ければ、その段の数の高さで出し、laneScroll_ の分だけ縦に送る)
	auto lanesOf = [&](size_t row) -> const NoteLanes& { return snapLanes_[(size_t)rows[row]]; };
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
		draw->PushClipRect(ImVec2(p0.x, rowTopOf(row)), ImVec2(p1.x, rowTopOf(row) + rowHeight), true);
		return true;
	};
	float smallest = rowHeight;
	for (size_t r = 0; r < rows.size(); ++r) { smallest = (std::min)(smallest, subHeight(r)); }
	view.noteScale = std::clamp(smallest / 44, parallel || smallest < rowHeight ? 0.6f : 1.2f, 3.0f) * noteZoom_;
	const float tick = 8 * view.noteScale; // 分割の線の半分の長さ
	// マウスのある段 (並べているときは、その段の分岐に置く・消す)。いなければ書き換える分岐の段
	size_t activeRow = 0;
	for (size_t r = 0; r < rows.size(); ++r) {
		if (rows[r] == editing) { activeRow = r; }
	}
	if (parallel && hovered) {
		activeRow = (size_t)std::clamp((int)((ImGui::GetIO().MousePos.y - bandTop) / rowHeight), 0, (int)rows.size() - 1);
		rowBranch_ = rows[activeRow];
	}
	// Alt + ホイール: マウスのある段の、重なった小節の段を縦に送る
	if (hovered && ImGui::GetIO().KeyAlt && ImGui::GetIO().MouseWheel != 0 && scrollable(activeRow)) {
		laneScroll_[(size_t)rows[activeRow]] = std::clamp(laneScroll(activeRow) - ImGui::GetIO().MouseWheel, 0.0f, maxScroll(activeRow));
	}
	// 右の端のスクロールバー: つまんで縦に送る (つまみの外を押したら、そこがつまみの真ん中になるよう送ってから、つまむ)
	{
		const ImVec2 mouse = ImGui::GetIO().MousePos;
		auto barLane = [&](size_t row) { return (mouse.y - rowTopOf(row)) / rowHeight * (float)lanesOf(row).count; }; // (バーの上の位置を、段の数で)
		if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) { laneBarBranch_ = -1; }
		const bool onBar = hovered && scrollable(activeRow) && mouse.x >= p1.x - LaneBarWidth && mouse.y >= rowTopOf(activeRow) && mouse.y < rowTopOf(activeRow) + rowHeight;
		if (onBar && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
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
		if (onBar || laneBarBranch_ >= 0) { ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS); }
	}
	// (重なった小節の段: マウスのある段の小節に置く・消す)
	notesLane_ = -1;
	if (hovered && lanesOf(activeRow).count > 1) {
		const float lane = (ImGui::GetIO().MousePos.y - rowTopOf(activeRow)) / subHeight(activeRow) + laneScroll(activeRow);
		notesLane_ = std::clamp((int)std::floor(lane), 0, lanesOf(activeRow).count - 1);
	}

	std::string reason;
	const bool canEdit = CanEditChart(reason, true);
	// (読み直している・保存していない文を読んでいる間は、理由ではなく使い方を出したまま)
	const Document* chartDoc = ChartDocument();
	const bool drafting = chartDoc != nullptr && ChartDirty() && !DraftCurrent() && draft_.failedVersion != ChartEditVersion();
	const bool reloading = reloadRequested_ || mapStale_ || !ctx_.scene.Is(SceneId::Playing) || drafting;
	UpdateNotesSnapshot();
	if (parallel) {
		// 段の名前 (左上) と、書き換える分岐の段を少し明るく
		for (size_t r = 0; r < rows.size(); ++r) {
			const float top = bandTop + rowHeight * (float)r;
			if (rows[r] == editing) { draw->AddRectFilled(ImVec2(p0.x, top), ImVec2(p1.x, top + rowHeight), IM_COL32(255, 255, 255, 10)); }
			if (r > 0) { draw->AddLine(ImVec2(p0.x, top), ImVec2(p1.x, top), IM_COL32(255, 255, 255, 30)); }
		}
	}
	if (!snapMeasures_.empty()) {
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
					for (float x = p0.x; x < p1.x; x += 10) { draw->AddLine(ImVec2(x, y), ImVec2((std::min)(x + 5, p1.x), y), IM_COL32(255, 255, 255, 30)); }
				}
			}
			BranchType previous = BranchType::Null;
			for (const ChartSourceMap::Measure& m : snapMeasures_) {
				if (m.branch != BranchType::Null && m.branch != rows[r]) { continue; }
				const bool branchStart = m.branch != previous;
				previous = m.branch;
				const float x0 = view.X(m.start), x1 = view.X(m.end);
				const float xLow = (std::min)(x0, x1), xHigh = (std::max)(x0, x1); // (負の拍子の小節は、終わりが左)
				if (xHigh < p0.x || xLow > p1.x) { continue; }
				if (m.branch != BranchType::Null) {
					// 分岐の段の中: 段の色を薄く敷き、(1 段のときは) 始まりに段の名前を出す
					const ImU32 branchColor = EditorDraw::BranchColor(m.branch);
					draw->AddRectFilled(ImVec2(xLow, rowTop), ImVec2(xHigh, rowBottom), (branchColor & 0x00FFFFFF) | 0x22000000);
					if (branchStart && !parallel) {
						const char* name = m.branch == BranchType::Normal ? TrKey("普通 (#N)") : m.branch == BranchType::Expert ? TrKey("玄人 (#E)") : TrKey("達人 (#M)");
						// (上の行の、小節の番号の右に。段を送れるときの切り取りの外)
						draw->PushClipRect(p0, p1, false);
						draw->AddText(ImVec2(x0 + ImGui::CalcTextSize(std::to_string(m.barline).c_str()).x + 8, p0.y), branchColor, lang.Tr(name).c_str());
						draw->PopClipRect();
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
					draw->AddLine(ImVec2(x, laneY - tick * (beat ? 1.5f : 1.0f)), ImVec2(x, laneY + tick * (beat ? 1.5f : 1.0f)), beat ? EditorDraw::BarlineColor : EditorDraw::GridColor);
				}
				// 小節線と番号 (分岐の外の小節は、どの段にも通して 1 回。分岐の小節は、その段の中だけ。番号は書き換える分岐のもの。
				// 重なった小節を分けているときは、その小節の段の中だけ)
				const bool common = m.branch == BranchType::Null && lanes.count == 1;
				if (common && r > 0) { continue; }
				const bool cursor = m.barline == cd.BarlineIndex && cd.ChartCreateMode;
				const float lineTop = lanes.count > 1 ? laneTop(r, lane) : common ? bandTop : rowTop;
				const float lineBottom = lanes.count > 1 ? lineTop + subHeight(r) : common ? p1.y : rowBottom;
				draw->AddLine(ImVec2(x0, lineTop), ImVec2(x0, lineBottom), cursor ? EditorDraw::CursorBarColor : EditorDraw::BarlineColor, cursor ? 2.0f : 1.0f);
			}
			if (clipped) { draw->PopClipRect(); }
		}
		// 小節の番号 (分岐の外と、書き換える分岐の小節。前の番号と重なるなら書かない。カーソルの小節はいつも)
		float numberEnd = -FLT_MAX;
		for (const ChartSourceMap::Measure& m : snapMeasures_) {
			if (m.branch != BranchType::Null && m.branch != editing) { continue; }
			const float x0 = view.X(m.start);
			if ((std::max)(x0, view.X(m.end)) < p0.x || (std::min)(x0, view.X(m.end)) > p1.x) { continue; }
			const bool cursor = m.barline == cd.BarlineIndex && cd.ChartCreateMode;
			if (x0 + 2 < numberEnd && !cursor) { continue; }
			const std::string number = std::to_string(m.barline);
			draw->AddText(ImVec2(x0 + 2, p0.y), cursor ? EditorDraw::CursorBarColor : EditorDraw::DimTextColor, number.c_str());
			numberEnd = x0 + 2 + ImGui::CalcTextSize(number.c_str()).x + 6;
		}
	}
	else {
		DrawBarlinesAndPlayhead(p0.x, p0.y + lineHeight, p1.x, p1.y);
	}
	for (size_t r = 0; r < rows.size(); ++r) {
		const bool clipped = pushRowClip(r);
		for (int l = 0; l < lanesOf(r).count; ++l) { draw->AddLine(ImVec2(p0.x, laneAt(r, l)), ImVec2(p1.x, laneAt(r, l)), IM_COL32(255, 255, 255, 40)); }
		if (clipped) { draw->PopClipRect(); }
	}
	// 命令の印 (小節の番号の下。分岐の外と、書き換える分岐のもの)。
	// 近い (6px の中の) ものは 1 つにまとめ、2 つまでならそのまま、もっと多ければ「最初の命令 +N」と出す。
	// 名前は 2 段に、重ならないように置き (入らなければ印だけ)、マウスを乗せると、まとめた命令の一覧を出す
	const SnapMarker* hoveredFirst = nullptr;
	size_t hoveredCount = 0;
	{
		const ImVec2 mouse = ImGui::GetIO().MousePos;
		const float labelTop = p0.y + lineHeight + 2;
		float rowEnd[2] = { -FLT_MAX, -FLT_MAX };
		size_t i = 0;
		while (i < snapMarkers_.size()) {
			const SnapMarker& first = snapMarkers_[i];
			if (first.branch != BranchType::Null && first.branch != editing) {
				++i;
				continue;
			}
			const float x = view.X(first.time);
			// (まとめるもの: 同じ分岐の印で、6px の中)
			size_t end = i + 1, count = 1;
			std::string label = first.text;
			while (end < snapMarkers_.size() && view.X(snapMarkers_[end].time) - x < 6) {
				const SnapMarker& next = snapMarkers_[end];
				if (next.branch == BranchType::Null || next.branch == editing) {
					if (++count == 2) { label += " / " + next.text; }
				}
				++end;
			}
			if (count > 2) { label = first.text + " " + lang.Format("+{0}", (int)count - 1); }
			if (view.Visible(x, 200)) {
				draw->AddLine(ImVec2(x, labelTop), ImVec2(x, markerY - tick * 1.6f), (first.color & 0x00FFFFFF) | 0x90000000, count > 1 ? 2.0f : 1.0f);
				const float width = ImGui::CalcTextSize(label.c_str()).x;
				int row = -1;
				for (int r = 0; r < 2 && row < 0; ++r) {
					if (rowEnd[r] <= x) { row = r; }
				}
				if (row >= 0) {
					rowEnd[row] = x + width + 8;
					draw->AddText(ImVec2(x + 2, labelTop + lineHeight * (float)row), first.color, label.c_str());
				}
				else { draw->AddCircleFilled(ImVec2(x, labelTop + 3), 3, first.color); } // (名前が入らない: 印だけ)
				// マウス: 印の線の近く (上の段から音符の段の上まで)
				const float labelEnd = row >= 0 ? x + width + 2 : x + 4;
				if (hovered && mouse.y >= labelTop && mouse.y <= markerY && mouse.x >= x - 4 && mouse.x <= (std::max)(labelEnd, x + 4)) {
					hoveredFirst = &first;
					hoveredCount = end - i;
					draw->AddLine(ImVec2(x, labelTop), ImVec2(x, p1.y), IM_COL32(255, 255, 255, 120), 1);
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
		if (!snapNotes_.empty()) {
			// (重なった小節を分けているときは、音符をその小節の段に)
			const NoteLanes& lanes = lanesOf(r);
			view.noteLanes = lanes.count > 1 ? &lanes.ofNote : nullptr;
			view.laneStep = subHeight(r);
			EditorDraw::Notes(snapNotes_, view);
			view.noteLanes = nullptr;
		}
		else { cd.ForEachNoteList([&view](const auto& notes) { EditorDraw::Notes(notes, view); }); }
		if (clipped) {
			draw->PopClipRect();
			// 縦に送った位置 (右の端の細い棒)
			const float top = rowTopOf(r), count = (float)lanesOf(r).count;
			const float thumbTop = top + rowHeight * laneScroll(r) / count;
			const bool held = (int)rows[r] == laneBarBranch_;
			draw->AddRectFilled(ImVec2(p1.x - LaneBarWidth, top), ImVec2(p1.x - 1, top + rowHeight), IM_COL32(255, 255, 255, 20));
			draw->AddRectFilled(ImVec2(p1.x - LaneBarWidth + 1, thumbTop), ImVec2(p1.x - 2, thumbTop + rowHeight * VisibleNoteLanes / count), IM_COL32(255, 255, 255, held ? 200 : 110), 3);
		}
	}
	if (parallel) {
		// 段の名前 (音符の上に)
		for (size_t r = 0; r < rows.size(); ++r) {
			const char* name = rows[r] == BranchType::Normal ? TrKey("普通 (#N)") : rows[r] == BranchType::Expert ? TrKey("玄人 (#E)") : TrKey("達人 (#M)");
			const ImU32 color = EditorDraw::BranchColor(rows[r]);
			draw->AddText(ImVec2(p0.x + 4, bandTop + rowHeight * (float)r + 2), rows[r] == editing ? color : (color & 0x00FFFFFF) | 0x90000000, lang.Tr(name).c_str());
		}
	}
	view.laneY = laneAt(activeRow, (std::max)(notesLane_, 0)); // (置く印・置きかけの連打は、マウスのある段に)
	view.branch = rows[activeRow];
	if (cd.BarlineDatas.empty() && snapMeasures_.empty()) { draw->AddText(ImVec2(p0.x + 8, view.laneY - 8), EditorDraw::DimTextColor, lang.Tr("譜面を読み込んでいません").c_str()); }
	// 下の端: 置けない理由・置きかけの連打・使い方 (読み直している間は、使い方のまま)
	{
		const ImVec2 at(p0.x + 6, p1.y - lineHeight - 3);
		if (noteCommand_ > 0 && (canEdit || reloading)) { draw->AddText(at, EditorDraw::DimTextColor, lang.Format("左クリックで {0} の命令を置く・右クリックで消す (拍子は小節の頭)", kCommandChoices[(size_t)noteCommand_].name).c_str()); }
		else if (!canEdit && !reloading) { draw->AddText(at, IM_COL32(255, 153, 102, 255), reason.c_str()); }
		else if (rollPending_) { draw->AddText(at, IM_COL32(255, 217, 77, 255), lang.Tr("連打のもう片方の端をクリック (右クリック・Esc でやめる)").c_str()); }
		else if (scrollable(activeRow)) { draw->AddText(at, EditorDraw::DimTextColor, lang.Tr("左クリックで置く・右クリックで消す (連打・風船は 2 回クリックした間)。Alt + ホイール・右の端の棒で重なった小節の段を送る").c_str()); }
		else { draw->AddText(at, EditorDraw::DimTextColor, lang.Tr("左クリックで置く・右クリックで消す (連打・風船は 2 回クリックした間)").c_str()); }
	}

	// マウスの位置に合う分割の位置と、置く音符の印
	const ChartSourceMap::Measure* measure = nullptr;
	int position = 0;
	double snapped = 0;
	const bool snappedOk = canEdit && hovered && SnapToGrid(mouseTime, measure, position, snapped);
	ImU32 color = IM_COL32(200, 200, 200, 255);
	float radius = 6;
	EditorDraw::NoteLook(noteType_, color, radius);
	radius *= view.noteScale;
	const ImU32 ghost = (color & 0x00FFFFFF) | 0x90000000;
	// 連打の 1 つ目の端 (と、マウスまでの帯)
	if (rollPending_ && canEdit) {
		if (const ChartSourceMap::Measure* first = NotesMap().MeasureOfBarline(rollBarline_)) {
			const float x = view.X(first->TimeAt((double)rollPosition_ / rollGrid_));
			if (snappedOk) {
				const float xMouse = view.X(snapped + cd.BlankTime);
				draw->AddRectFilled(ImVec2((std::min)(x, xMouse), view.laneY - radius * 0.6f), ImVec2((std::max)(x, xMouse), view.laneY + radius * 0.6f), (color & 0x00FFFFFF) | 0x60000000);
			}
			draw->AddCircleFilled(ImVec2(x, view.laneY), radius, color);
			draw->AddCircle(ImVec2(x, view.laneY), radius + 3, IM_COL32(255, 255, 255, 220), 0, 2);
		}
		else { rollPending_ = false; }
	}
	if (snappedOk && noteCommand_ > 0) {
		// 命令を置く位置 (拍子は小節の頭)
		const ImU32 commandColor = kCommandChoices[(size_t)noteCommand_].color;
		const float x = noteCommand_ == 2 ? view.X(measure->start) : view.X(snapped + cd.BlankTime);
		draw->AddLine(ImVec2(x, p0.y + lineHeight), ImVec2(x, p1.y), commandColor, 2);
	}
	else if (snappedOk) { draw->AddCircleFilled(ImVec2(view.X(snapped + cd.BlankTime), view.laneY), radius + 1, ghost); }
	else if (canEdit && hovered && noteCommand_ == 0) {
		// 最後の小節より後ろ: 足す小節の枠 (点線) と、置く音符の印
		int count = 0, after = 0;
		double start = 0, length = 0;
		if (PositionAfterEnd(mouseTime, count, after, start, length)) {
			const double first = start - length * (count - 1);
			for (int k = 0; k < count; ++k) {
				const float x0 = view.X(first + length * k), x1 = view.X(first + length * (k + 1));
				for (float y = p0.y + lineHeight; y < p1.y; y += 8) { draw->AddLine(ImVec2(x0, y), ImVec2(x0, (std::min)(y + 4, p1.y)), IM_COL32(200, 200, 200, 120)); }
				draw->AddRectFilled(ImVec2(x0, p0.y + lineHeight), ImVec2(x1, p1.y), IM_COL32(255, 255, 255, 12));
			}
			if (!EditorDraw::IsRollStart(noteType_)) {
				const MeasureList sequence = NotesMap().Sequence(NotesBranch());
				const int grid = sequence.empty() ? division_ : TicksOf(*sequence.back());
				draw->AddCircleFilled(ImVec2(view.X(start + length * after / grid), view.laneY), radius + 1, ghost);
			}
			ImGui::SetTooltip("%s", lang.Format("小節を {0} 個足して置く", count).c_str());
		}
	}

	const float now = view.X(cd.NowTime);
	draw->AddLine(ImVec2(now, p0.y), ImVec2(now, p1.y), EditorDraw::PlayheadColor, 2);
	draw->PopClipRect();

	// 左クリック: 置く (連打・風船は 2 回)。右クリック: 消す (連打を置いている途中なら、やめる)
	const bool rightClicked = hovered && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && ImGui::GetIO().MouseDragMaxDistanceSqr[ImGuiMouseButton_Right] < 9;
	if (parallel && hovered && (clicked || rightClicked)) { notesBranch_ = rows[activeRow]; } // (並べているときは、押した段の分岐を書き換える分岐にする)
	if (clicked || rightClicked) { NotesClick(mouseTime, !clicked); }
	// キー (パネルを選んでいて、欄に入力していないとき): 1〜7 で音符の種類、8・9・0 で命令 (選んでいる命令なら、その値の欄へ)、
	// B で書き換える分岐を切り替える
	if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput) {
		for (const NoteChoice& choice : kNoteChoices) {
			if (keys_->Pressed(NoteKeyOf(choice.type))) {
				noteType_ = choice.type;
				noteCommand_ = 0;
				rollPending_ = false;
			}
		}
		for (int i = 1; i < (int)std::size(kCommandChoices); ++i) {
			if (keys_->Pressed(CommandKeyOf(i))) {
				commandValueFocus_ = noteCommand_ == i;
				noteCommand_ = i;
				rollPending_ = false;
			}
		}
		if (keys_->Pressed(EditorKey::NotesBranch) && ChartHasBranches()) {
			notesBranch_ = (BranchType)(((int)notesBranch_ + 1) % 4); // (演奏中 → 普通 → 玄人 → 達人 → 演奏中)
			rollPending_ = false;
		}
	}
	if (rollPending_ && ImGui::IsWindowFocused() && keys_->Pressed(EditorKey::NotesCancel)) {
		rollPending_ = false;
		SetStatus(lang.Tr("連打を置くのをやめました"));
	}
	if (hoveredFirst != nullptr) {
		// 命令の印にマウスを乗せている: まとめた命令の一覧
		const size_t first = (size_t)(hoveredFirst - snapMarkers_.data());
		ShowCommandList(first, hoveredCount, editing, view.X(hoveredFirst->time) - 4, p0.y + lineHeight + 2, markerY);
	}
	else if (snappedOk) { ImGui::SetTooltip("%s", lang.Format("小節 {0} の {1}/{2}", measure->barline, position, TicksOf(*measure)).c_str()); }
	DrawCommandList();
	rowBranch_ = BranchType::Null; // (段のマウスは、このパネルの中だけ)
	notesLane_ = -1;
	ImGui::End();
}

void ChartEditor::ShowCommandList(size_t first, size_t count, BranchType branch, float x, float above, float below) {
	CommandListState& list = commandList_;
	const double time = snapMarkers_[first].time - ctx_.session.chart.BlankTime;
	std::vector<SnapMarker> items;
	for (size_t k = first; k < first + count && k < snapMarkers_.size(); ++k) {
		if (snapMarkers_[k].branch == BranchType::Null || snapMarkers_[k].branch == branch) { items.push_back(snapMarkers_[k]); }
	}
	list.fresh = list.fresh || time != list.time || items.size() != list.items.size();
	list.items = std::move(items);
	list.time = time;
	list.x = x;
	list.above = above;
	list.below = below;
	list.until = ImGui::GetTime() + kCommandListGrace;
}

void ChartEditor::DrawCommandList() {
	CommandListState& list = commandList_;
	if (ImGui::GetTime() > list.until) { list.items.clear(); }
	if (list.items.empty()) { return; }
	// 大きさ: 行の数 (kCommandListRows まで) と一番長い行。画面に入らなければ、印の上と下の広いほうに入るだけ
	const ImGuiStyle& style = ImGui::GetStyle();
	const ImGuiViewport* viewport = ImGui::GetWindowViewport();
	const ImVec2 screen0 = viewport->WorkPos;
	const ImVec2 screen1(screen0.x + viewport->WorkSize.x, screen0.y + viewport->WorkSize.y);
	const float rowHeight = ImGui::GetTextLineHeightWithSpacing();
	const std::string header = ctx_.lang.Format("{0} 秒", EditorUi::Short(list.time));
	float contentWidth = ImGui::CalcTextSize(header.c_str()).x;
	const float numberWidth = ImGui::CalcTextSize("00000").x + style.ItemSpacing.x;
	for (const SnapMarker& marker : list.items) { contentWidth = (std::max)(contentWidth, numberWidth + ImGui::CalcTextSize(marker.text.c_str()).x); }
	const float contentHeight = (float)(list.items.size() + 1) * rowHeight;
	const float fullHeight = (std::min)(contentHeight, (float)kCommandListRows * rowHeight) + style.WindowPadding.y * 2;
	const float roomAbove = list.above - screen0.y, roomBelow = screen1.y - list.below;
	const bool above = roomAbove >= fullHeight || roomAbove >= roomBelow;
	float height = (std::min)(fullHeight, (std::max)(above ? roomAbove : roomBelow, rowHeight * 3));
	const bool tall = contentHeight + style.WindowPadding.y * 2 > height + 1;
	const float fullWidth = contentWidth + style.WindowPadding.x * 2 + (tall ? style.ScrollbarSize : 0);
	const float width = (std::min)(fullWidth, viewport->WorkSize.x * 0.6f);
	const bool wide = fullWidth > width + 1;
	if (wide) { height = (std::min)(height + style.ScrollbarSize, above ? roomAbove : roomBelow); }
	ImGui::SetNextWindowPos(ImVec2(std::clamp(list.x, screen0.x, (std::max)(screen0.x, screen1.x - width)), above ? list.above - height : list.below));
	ImGui::SetNextWindowSize(ImVec2(width, height));
	// (入りきっているときは、マウスを受け取らない: 下のパネルの邪魔をしない)
	const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
		ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav |
		(tall || wide ? 0 : ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoScrollbar) | (wide ? ImGuiWindowFlags_HorizontalScrollbar : 0);
	ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::GetStyleColorVec4(ImGuiCol_PopupBg));
	if (ImGui::Begin("##commandList", nullptr, flags)) {
		ImGuiWindow* window = ImGui::GetCurrentWindow();
		ImGui::BringWindowToDisplayFront(window);
		if (list.fresh) {
			list.fresh = false;
			ImGui::SetScrollX(0);
			ImGui::SetScrollY(0);
		}
		ImGui::TextDisabled("%s", header.c_str());
		for (const SnapMarker& marker : list.items) {
			ImGui::TextDisabled("%5s", marker.label.c_str());
			ImGui::SameLine(style.WindowPadding.x + numberWidth);
			ImGui::PushStyleColor(ImGuiCol_Text, marker.color);
			ImGui::TextUnformatted(marker.text.c_str());
			ImGui::PopStyleColor();
		}
		// (マウスが一覧の中にある・スクロールバーを動かしている間は、出しておく)
		if ((tall || wide) && (ImGui::IsWindowHovered() || ImGui::GetCurrentContext()->ActiveIdWindow == window)) { list.until = ImGui::GetTime() + kCommandListGrace; }
	}
	ImGui::End();
	ImGui::PopStyleColor();
}

} // namespace tmg

#endif
