#include "Editor/NoteEditing.h"
#include "Util/Text.h"

#include <numeric>

namespace tmg {

namespace {

bool IsDigit(char c) { return c >= '0' && c <= '9'; }

bool IsBlank(std::string_view text) {
	return std::all_of(text.begin(), text.end(), [](char c) { return c == ' ' || c == '\t' || c == '\r'; });
}

// 小節 1 つを書き換える (window: 書き換える行の写し。小節の行は base だけ前にずらして見る)
NoteEditing::Error ApplyToMeasure(std::vector<std::string>& window, int base, const NoteEditing::MeasureChange& change) {
	ChartSourceMap::Measure measure = *change.measure;
	measure.firstLine -= base;
	measure.endLine -= base;
	std::vector<ChartSourceMap::Slot> slots = ChartSourceMap::SlotsOf(window, measure);
	if ((int)slots.size() != measure.slots) { return NoteEditing::Error::TextChanged; }
	auto count = (long long)slots.size();
	const auto grid = (long long)change.grid;

	// 消す: 位置 i / count が [clearFrom, clearTo) / grid の中の文字
	for (long long i = 0; i < count; ++i) {
		if (change.clearFrom * count <= i * grid && i * grid < change.clearTo * count) { window[(size_t)slots[(size_t)i].line][slots[(size_t)i].column] = '0'; }
	}
	if (change.notes.empty()) { return NoteEditing::Error::None; }
	const bool placing = std::any_of(change.notes.begin(), change.notes.end(), [](const auto& note) { return note.second != '0'; });

	// 空の小節: grid 個の文字を ',' の前に入れる
	if (count == 0) {
		if (!placing) { return NoteEditing::Error::None; }
		std::string& line = window[(size_t)measure.endLine];
		const std::string_view notes = ChartSourceMap::NotePart(line);
		const size_t comma = notes.find(',', measure.endLine == measure.firstLine ? measure.firstColumn : 0);
		if (comma == std::string_view::npos) { return NoteEditing::Error::TextChanged; }
		std::string fill((size_t)grid, '0');
		for (const auto& [position, type] : change.notes) { fill[(size_t)position] = type; }
		line.insert(comma, fill);
		return NoteEditing::Error::None;
	}

	// 今の文字と重ならない位置に置くなら、文字の数を grid との最小公倍数にそろえる (文字ごとに後ろへ '0' を足す)
	const bool expand = std::any_of(change.notes.begin(), change.notes.end(), [&](const auto& note) { return (note.second != '0' || change.ensureSlots) && (note.first * count) % grid != 0; });
	if (expand) {
		const long long total = std::lcm(count, grid);
		if (total > NoteEditing::MaxSlots) { return NoteEditing::Error::TooFine; }
		const auto factor = (size_t)(total / count);
		bool closed = false;
		for (int i = measure.firstLine; i <= measure.endLine && !closed; ++i) {
			if (const int end = ChartSourceMap::CommandEndLine(window, i); end > i) {
				i = end; // (行をまたぐ命令: 続きの行の数字は、音符ではない)
				continue;
			}
			const std::string original = window[(size_t)i];
			const size_t noteEnd = ChartSourceMap::NotePart(original).size();
			const size_t from = i == measure.firstLine ? measure.firstColumn : 0;
			std::string expanded;
			expanded.reserve(original.size() * factor);
			for (size_t c = 0; c < original.size(); ++c) {
				const char ch = original[c];
				expanded += ch;
				if (c < from || c >= noteEnd || closed) { continue; }
				if (ch == ',') { closed = true; }
				else if (IsDigit(ch)) { expanded.append(factor - 1, '0'); }
			}
			window[(size_t)i] = std::move(expanded);
		}
		slots = ChartSourceMap::SlotsOf(window, measure);
		if ((long long)slots.size() != total) { return NoteEditing::Error::TextChanged; }
		count = total;
	}
	for (const auto& [position, type] : change.notes) {
		if ((position * count) % grid != 0) { continue; } // (文字の間を消す: 何も無い)
		if (change.ensureSlots && type == '0') { continue; } // (位置を作るだけ: 今の文字はそのまま)
		const ChartSourceMap::Slot& slot = slots[(size_t)(position * count / grid)];
		window[(size_t)slot.line][slot.column] = type;
	}
	return NoteEditing::Error::None;
}

} // namespace

char NoteEditing::NoteAt(const std::vector<std::string>& lines, const ChartSourceMap::Measure& measure, int grid, int position) {
	const std::vector<ChartSourceMap::Slot> slots = ChartSourceMap::SlotsOf(lines, measure);
	const auto count = (long long)slots.size();
	if (count == 0 || grid <= 0 || ((long long)position * count) % grid != 0) { return '0'; }
	const auto slot = (size_t)((long long)position * count / grid);
	if (slot >= slots.size()) { return '0'; }
	return lines[(size_t)slots[slot].line][slots[slot].column];
}

NoteEditing::Error NoteEditing::Apply(const std::vector<std::string>& lines, std::span<const MeasureChange> changes, Edit& edit) {
	if (changes.empty()) { return Error::NothingToDo; }
	int first = (std::numeric_limits<int>::max)(), last = -1;
	for (const MeasureChange& change : changes) {
		if (change.measure == nullptr || change.grid <= 0 || change.measure->endLine >= (int)lines.size()) { return Error::NothingToDo; }
		for (const auto& [position, type] : change.notes) {
			if (position < 0 || position >= change.grid) { return Error::NothingToDo; }
		}
		first = (std::min)(first, change.measure->firstLine);
		last = (std::max)(last, change.measure->endLine);
	}
	edit.firstLine = first;
	edit.lastLine = last;
	edit.lines.assign(lines.begin() + first, lines.begin() + last + 1);
	// 後ろの小節から (同じ行に小節がいくつかあっても、前の小節の文字の位置は変わらない)
	for (size_t i = changes.size(); i-- > 0;) {
		if (const Error error = ApplyToMeasure(edit.lines, first, changes[i]); error != Error::None) { return error; }
	}
	const bool same = std::equal(edit.lines.begin(), edit.lines.end(), lines.begin() + first);
	return same ? Error::NothingToDo : Error::None;
}

NoteEditing::Error NoteEditing::SetNote(const std::vector<std::string>& lines, const ChartSourceMap::Measure& measure, int grid, int position, char type, Edit& edit) {
	MeasureChange change;
	change.measure = &measure;
	change.grid = grid;
	change.notes.emplace_back(position, type);
	return Apply(lines, std::span<const MeasureChange>(&change, 1), edit);
}

NoteEditing::Error NoteEditing::ClearSlots(const std::vector<std::string>& lines, std::span<const ChartSourceMap::Slot> slots, Edit& edit) {
	if (slots.empty()) { return Error::NothingToDo; }
	int first = (std::numeric_limits<int>::max)(), last = -1;
	for (const ChartSourceMap::Slot& slot : slots) {
		if (slot.line < 0 || slot.line >= (int)lines.size() || slot.column >= lines[(size_t)slot.line].size() || !IsDigit(lines[(size_t)slot.line][slot.column])) { return Error::TextChanged; }
		first = (std::min)(first, slot.line);
		last = (std::max)(last, slot.line);
	}
	edit.firstLine = first;
	edit.lastLine = last;
	edit.lines.assign(lines.begin() + first, lines.begin() + last + 1);
	bool changed = false;
	for (const ChartSourceMap::Slot& slot : slots) {
		char& c = edit.lines[(size_t)(slot.line - first)][slot.column];
		changed = changed || c != '0';
		c = '0';
	}
	return changed ? Error::None : Error::NothingToDo;
}

std::vector<std::string> NoteEditing::Applied(const std::vector<std::string>& lines, const Edit& edit) {
	std::vector<std::string> out(lines.begin(), lines.begin() + edit.firstLine);
	out.insert(out.end(), edit.lines.begin(), edit.lines.end());
	out.insert(out.end(), lines.begin() + edit.lastLine + 1, lines.end());
	return out;
}

bool NoteEditing::Diff(const std::vector<std::string>& before, const std::vector<std::string>& after, Edit& edit) {
	if (before == after || before.empty()) { return false; }
	size_t prefix = 0;
	while (prefix < before.size() && prefix < after.size() && before[prefix] == after[prefix]) { ++prefix; }
	prefix = (std::min)(prefix, before.size() - 1);
	size_t suffix = 0;
	while (suffix < before.size() - prefix - 1 && suffix < after.size() - (std::min)(prefix, after.size()) &&
		before[before.size() - 1 - suffix] == after[after.size() - 1 - suffix]) { ++suffix; }
	edit.firstLine = (int)prefix;
	edit.lastLine = (int)(before.size() - 1 - suffix);
	edit.lines.assign(after.begin() + (std::ptrdiff_t)(std::min)(prefix, after.size()), after.end() - (std::ptrdiff_t)suffix);
	if (edit.lines.empty()) {
		if (edit.lastLine + 1 < (int)before.size()) {
			++edit.lastLine;
			edit.lines.push_back(before[(size_t)edit.lastLine]);
		}
		else if (edit.firstLine > 0) {
			--edit.firstLine;
			edit.lines.push_back(before[(size_t)edit.firstLine]);
		}
	}
	return true;
}

std::string_view NoteEditing::CommandNameOf(std::string_view line) {
	size_t p = 0;
	while (p < line.size() && (line[p] == ' ' || line[p] == '\t')) { ++p; }
	if (p >= line.size() || line[p] != '#') { return {}; }
	size_t q = p + 1;
	while (q < line.size() && (std::isalnum((unsigned char)line[q]) != 0 || line[q] == '_')) { ++q; }
	return line.substr(p, q - p);
}

std::vector<std::string_view> NoteEditing::CommandsBetween(const std::vector<std::string>& lines, const ChartSourceMap::Slot& a, const ChartSourceMap::Slot& b) {
	std::vector<std::string_view> names;
	const int first = (std::min)(a.line, b.line), last = (std::max)(a.line, b.line);
	for (int i = first + 1; i < last && i < (int)lines.size(); ++i) {
		const std::string_view name = CommandNameOf(lines[(size_t)i]);
		if (!name.empty()) { names.push_back(name); }
	}
	return names;
}

bool NoteEditing::IsBoundary(std::string_view name) {
	constexpr std::string_view names[] = {
		"#GRADATION", "#RESETCOMMAND", "#INCLUDE", "#VARIABLE", "#FUNCTION", "#BRANCHSTART", "#BRANCHEND", "#N", "#E", "#M", "#START", "#END",
		"#IF", "#ELSEIF", "#ELSE", "#IFEND", "#LOOP", "#LOOPEND", "#LAYERSTART", "#LAYERAND", "#LAYEREND",
	};
	return std::find(std::begin(names), std::end(names), name) != std::end(names);
}

namespace {

constexpr std::string_view kGradation = "#GRADATION";

// #GRADATION(名前, …) の行か (name: "Set"・"Start"・"End")
bool IsGradation(std::string_view line, std::string_view name) {
	if (NoteEditing::CommandNameOf(line) != kGradation) { return false; }
	size_t p = line.find('(');
	if (p == std::string_view::npos) { return false; }
	++p;
	while (p < line.size() && (line[p] == ' ' || line[p] == '\t')) { ++p; }
	return line.substr(p, name.size()) == name;
}

// 行の頭の空白 (字下げ)
std::string IndentOf(std::string_view line) {
	const size_t first = line.find_first_not_of(" \t");
	return std::string(line.substr(0, first == std::string_view::npos ? 0 : first));
}

// existing の行のうち、commands と同じ名前の命令を書き換える (字下げはそのまま。同じ名前がいくつもあれば前から順に。余った古い行は消す)。
// 同じ名前の行が無い命令は added に入れる
void MergeCommands(std::vector<std::string>& existing, std::span<const std::string> commands, std::vector<std::string>& added) {
	std::vector<std::string_view> done;
	for (const std::string& command : commands) {
		const std::string_view name = NoteEditing::CommandNameOf(command);
		if (std::find(done.begin(), done.end(), name) != done.end()) { continue; }
		done.push_back(name);
		std::vector<const std::string*> fresh;
		for (const std::string& other : commands) {
			if (NoteEditing::CommandNameOf(other) == name) { fresh.push_back(&other); }
		}
		size_t used = 0;
		for (size_t i = 0; i < existing.size();) {
			if (NoteEditing::CommandNameOf(existing[i]) != name) { ++i; }
			else if (used < fresh.size()) {
				// (字下げと、行の終わりのコメントは残す)
				const size_t comment = existing[i].find("//");
				const std::string kept = comment == std::string::npos ? std::string() : " " + existing[i].substr(comment);
				existing[i] = IndentOf(existing[i]) + *fresh[used++] + kept;
				++i;
			}
			else { existing.erase(existing.begin() + (std::ptrdiff_t)i); }
		}
		for (; used < fresh.size(); ++used) { added.push_back(*fresh[used]); }
	}
}

// work (書き換えている途中の文) の、item.slot の文字の前後に命令を入れる
NoteEditing::Error InsertOne(std::vector<std::string>& work, const NoteEditing::CommandInsert& item, std::span<const std::string_view> kinds) {
	const ChartSourceMap::Slot& slot = item.slot;
	if (slot.line < 0 || slot.line >= (int)work.size() || slot.column >= work[(size_t)slot.line].size()) { return NoteEditing::Error::TextChanged; }
	const std::string line = work[(size_t)slot.line];
	const std::string head = line.substr(0, slot.column);
	const std::string tail = line.substr(slot.column + 1);
	const bool headBlank = IsBlank(head);
	// (後ろに音符が無ければ、行を分けずに、後ろに入れる命令はその行の後ろへ)
	const bool tailQuiet = NoteEditing::QuietAfter(line, slot.column);
	const bool hasAfter = !item.after.empty() || !item.afterBlock.empty() || item.gradationEnd;
	auto isKind = [&kinds](std::string_view text) {
		const std::string_view name = NoteEditing::CommandNameOf(text);
		return !name.empty() && std::find(kinds.begin(), kinds.end(), name) != kinds.end();
	};
	// 命令を探すときに通ってよい行: 空の行・コメント・命令 (値が並び (GRADATION の a~b) のものと、効き目が切れるものは除く)
	auto passable = [&](std::string_view text) {
		if (IsBlank(text)) { return true; }
		const std::string_view name = NoteEditing::CommandNameOf(text);
		if (!name.empty()) { return !NoteEditing::IsBoundary(name) && text.find('~') == std::string_view::npos; }
		return text.substr(text.find_first_not_of(" 	")).starts_with("//");
	};
	// GRADATION を入れ直すときに、上へたどってよい行: #GRADATION の行と、値が並びの命令
	auto gradationLine = [&](std::string_view text) { return item.gradation && (NoteEditing::CommandNameOf(text) == kGradation || isKind(text)); };

	// すぐ上・下に続いている、書き換えてよい命令の行 (間の空の行は飛ばす。端の空の行は含めない)
	int first = slot.line, last = slot.line;
	if (headBlank) {
		while (first > 0 && (passable(work[(size_t)first - 1]) || gradationLine(work[(size_t)first - 1]))) { --first; }
		while (first < slot.line && NoteEditing::CommandNameOf(work[(size_t)first]).empty()) { ++first; }
	}
	if (tailQuiet && hasAfter) {
		auto below = [&](std::string_view text) { return passable(text) || (item.gradationEnd && IsGradation(text, "End")); };
		while (last + 1 < (int)work.size() && below(work[(size_t)last + 1])) { ++last; }
		while (last > slot.line && NoteEditing::CommandNameOf(work[(size_t)last]).empty()) { --last; }
	}
	std::vector<std::string> above(work.begin() + first, work.begin() + slot.line);
	std::vector<std::string> below(work.begin() + slot.line + 1, work.begin() + last + 1);
	if (item.gradation) {
		// 前に入れた GRADATION (#GRADATION(Set, …) から #GRADATION(Start) まで) と、その終わりを取り除く
		int set = -1, start = -1;
		for (int i = 0; i < (int)above.size(); ++i) {
			if (IsGradation(above[(size_t)i], "Set")) { set = i; }
			if (IsGradation(above[(size_t)i], "Start")) { start = i; }
		}
		if (set >= 0 && start > set) {
			// (取り除くのは、#GRADATION の 2 行と、その間の、値が並び (a~b) の命令だけ: 新しい GRADATION の中に書き直す。
			//  間にあるほかの命令 (#BPMCHANGE・#DELAY・#MEASURE など) やコメントまで消すと、譜面の時刻などが変わってしまう。
			//  値が 1 つの命令は残す: 書き直すものは、下の MergeCommands が同じ名前の行を書き換える)
			std::vector<std::string> kept;
			for (int i = 0; i < (int)above.size(); ++i) {
				const bool inside = i >= set && i <= start;
				const bool series = NoteEditing::CommandNameOf(above[(size_t)i]) != kGradation && Text::RemoveCommentView(above[(size_t)i]).find('~') != std::string_view::npos;
				if (!inside || (i != set && i != start && !series)) { kept.push_back(above[(size_t)i]); }
			}
			above = std::move(kept);
		}
	}
	if (item.gradationEnd) { std::erase_if(below, [](const std::string& text) { return IsGradation(text, "End"); }); }

	// 消す命令 (すぐ上に続いている行のうち、その名前のもの)
	std::erase_if(above, [&item](const std::string& text) {
		const std::string_view name = NoteEditing::CommandNameOf(text);
		return !name.empty() && std::find(item.removed.begin(), item.removed.end(), name) != item.removed.end();
	});
	std::vector<std::string> out;
	// (足す行の字下げは、音符の行に合わせる)
	const std::string indent = IndentOf(line);
	auto put = [&out, &indent](const std::vector<std::string>& commands) {
		for (const std::string& command : commands) { out.push_back(indent + command); }
	};
	// 前に命令を入れるなら、音符の行を、その文字の前で分ける (前の音符には命令が掛からないように)
	const bool split = !headBlank && (!item.before.empty() || !item.block.empty());
	if (split) { out.push_back(head); }
	const std::string kept = split ? std::string() : head; // 音符の文字と同じ行に残す、前の部分
	std::vector<std::string> added;
	MergeCommands(above, item.before, added);
	out.insert(out.end(), above.begin(), above.end());
	put(added);
	put(item.block);
	const std::string noteIndent = split ? indent : std::string(); // (分けた音符の行も、字下げをそろえる)
	out.push_back(noteIndent + kept + (!hasAfter || tailQuiet ? line.substr(slot.column) : std::string(1, line[slot.column])));
	if (hasAfter) {
		put(item.afterBlock);
		added.clear();
		MergeCommands(below, item.after, added);
		// (足す命令は音符の行のすぐ後ろに。前からある命令は、その後ろのまま)
		put(added);
		out.insert(out.end(), below.begin(), below.end());
		if (!tailQuiet) { out.push_back(indent + tail); }
	}
	work.erase(work.begin() + first, work.begin() + last + 1);
	work.insert(work.begin() + first, out.begin(), out.end());
	return NoteEditing::Error::None;
}

} // namespace

bool NoteEditing::QuietAfter(std::string_view line, size_t column) {
	const std::string_view tail = line.substr((std::min)(column + 1, line.size()));
	const std::string_view notes = tail.substr(0, tail.find("//"));
	return notes.find_first_not_of("0, \t\r") == std::string_view::npos && std::count(tail.begin(), tail.end(), ',') <= 1;
}

NoteEditing::Error NoteEditing::InsertCommands(const std::vector<std::string>& lines, std::span<const CommandInsert> items, std::span<const std::string_view> kinds, Edit& edit) {
	// 後ろの音符から入れる (前の音符の文字の位置が変わらないように)
	std::vector<const CommandInsert*> order;
	for (const CommandInsert& item : items) {
		if (!item.before.empty() || !item.block.empty() || !item.afterBlock.empty() || !item.after.empty() || !item.removed.empty() || item.gradation || item.gradationEnd) { order.push_back(&item); }
	}
	if (order.empty()) { return Error::NothingToDo; }
	std::sort(order.begin(), order.end(), [](const CommandInsert* a, const CommandInsert* b) {
		return a->slot.line != b->slot.line ? a->slot.line > b->slot.line : a->slot.column > b->slot.column;
	});
	std::vector<std::string> work = lines;
	for (const CommandInsert* item : order) {
		if (const Error error = InsertOne(work, *item, kinds); error != Error::None) { return error; }
	}
	// (変わったところだけを書き換えにする。行を消しただけのときは、隣の変わらない行を 1 つ含めて、行ごと消えるようにする)
	if (!Diff(lines, work, edit)) { return Error::NothingToDo; }
	return Error::None;
}

} // namespace tmg
