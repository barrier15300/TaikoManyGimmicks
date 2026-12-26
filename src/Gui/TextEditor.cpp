// 譜面エディターのテキスト欄: 文・カーソル・書き換え・元に戻す・行の畳み (キー・マウス・描画は TextEditorView.cpp)
#include "Gui/TextEditor.h"
#include "Util/TextLines.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <limits>

namespace tmg::gui {

namespace {

constexpr int kColorizeLines = 4000; // 1 フレームに色分けする行の数

// UTF-8 の、index から始まる 1 文字の次の位置
std::size_t NextIndex(std::string_view text, std::size_t index) {
	const auto c = (unsigned char)text[index];
	const std::size_t length = c < 0x80 ? 1 : (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 1;
	return (std::min)(index + length, text.size());
}

// index の前の 1 文字の始まり
std::size_t PreviousIndex(std::string_view text, std::size_t index) {
	do { --index; } while (index > 0 && ((unsigned char)text[index] & 0xC0) == 0x80);
	return index;
}

// 文字の種類: 空白・語の文字 (英数・'_'・日本語など。UTF-8 の 2 バイト目からも)・記号
enum class CharKind { Space, Word, Symbol };
CharKind KindOf(char value) {
	const auto c = (unsigned char)value;
	if (c == ' ' || c == '\t') { return CharKind::Space; }
	return c >= 0x80 || std::isalnum(c) != 0 || c == '_' ? CharKind::Word : CharKind::Symbol;
}

std::vector<std::string> SplitLines(std::string_view text) {
	std::vector<std::string> lines;
	for (const std::string_view line : TextLines(text)) {
		lines.emplace_back(line);
		std::erase(lines.back(), '\r'); // (行の途中のものも除く)
	}
	return lines;
}

} // namespace

// ---------------------------------------------------------------------------
// 位置
// ---------------------------------------------------------------------------
int TextEditor::IndexOf(TextPos at) const {
	const std::string_view text = LineView(at.line);
	std::size_t index = 0;
	for (int column = 0; index < text.size() && column < at.column; index = NextIndex(text, index)) { column = text[index] == '\t' ? NextStop(column) : column + 1; }
	return (int)index;
}

int TextEditor::ColumnOf(int line, int index) const {
	const std::string_view text = LineView(line);
	int column = 0;
	for (std::size_t i = 0; i < text.size() && i < (std::size_t)index; i = NextIndex(text, i)) { column = text[i] == '\t' ? NextStop(column) : column + 1; }
	return column;
}

TextPos TextEditor::Clamp(TextPos at) const {
	if (at.line < 0) { return {}; }
	if (at.line > LastLine()) { return LineEnd(LastLine()); }
	return { at.line, std::clamp(at.column, 0, MaxColumn(at.line)) };
}

std::string TextEditor::TextOf(TextPos start, TextPos end) const {
	const int first = IndexOf(start), last = IndexOf(end);
	if (start.line == end.line) { return std::string(LineView(start.line).substr((std::size_t)first, (std::size_t)(std::max)(last - first, 0))); }
	std::string text(LineView(start.line).substr((std::size_t)first));
	for (int line = start.line + 1; line < end.line; ++line) { (text += '\n') += LineView(line); }
	return (text += '\n') += LineView(end.line).substr(0, (std::size_t)last);
}

// 1 文字置いた後の横の位置
float TextEditor::Step(float x, std::string_view character) const {
	if (character != "\t") { return x + ui_.TextWidth(character); }
	const float stop = spaceWidth_ * (float)tab_;
	return (std::floor((x + 1) / stop) + 1) * stop;
}

float TextEditor::XOf(TextPos at) const {
	const std::string_view text = LineView(at.line);
	float x = 0;
	int column = 0;
	for (std::size_t i = 0; i < text.size() && column < at.column;) {
		const std::size_t next = NextIndex(text, i);
		column = text[i] == '\t' ? NextStop(column) : column + 1;
		x = Step(x, text.substr(i, next - i));
		i = next;
	}
	return x;
}

int TextEditor::ColumnAt(int line, float x) const {
	const std::string_view text = LineView(line);
	float left = 0;
	int column = 0;
	for (std::size_t i = 0; i < text.size();) {
		const std::size_t next = NextIndex(text, i);
		const float right = Step(left, text.substr(i, next - i));
		if ((left + right) / 2 > x) { break; }
		column = text[i] == '\t' ? NextStop(column) : column + 1;
		left = right;
		i = next;
	}
	return column;
}

float TextEditor::WidthOf(int line) {
	float& width = lines_[(std::size_t)line].width_;
	if (width < 0) { width = XOf({ line, (std::numeric_limits<int>::max)() }); }
	return width;
}

int TextEditor::NextColumn(TextPos at, int direction) const {
	const std::string_view text = LineView(at.line);
	const auto index = (std::size_t)IndexOf(at);
	if (direction > 0 ? index >= text.size() : index == 0) { return at.column; }
	return ColumnOf(at.line, (int)(direction > 0 ? NextIndex(text, index) : PreviousIndex(text, index)));
}

// 空白を飛ばして、同じ種類の文字が続くところまで。語の頭に付いた 1 つだけの記号 (#MEASURE の #・3/4 の / など) では止まらない (VS Code と同じ)
int TextEditor::WordColumn(TextPos at, int direction) const {
	const std::string_view text = LineView(at.line);
	int index = IndexOf(at);
	// direction の向きに、今の位置から数えて steps つ目の文字の種類 (0 が次の文字・-1 が通り過ぎた文字)。行の外なら無い
	auto ahead = [&](int steps) {
		const int i = direction > 0 ? index + steps : index - 1 - steps;
		return i >= 0 && i < (int)text.size() ? std::optional(KindOf(text[(std::size_t)i])) : std::nullopt;
	};
	auto skip = [&](CharKind kind) {
		while (ahead(0) == kind) { index += direction; }
	};
	skip(CharKind::Space);
	const bool before = direction > 0 ? ahead(1) == CharKind::Word : ahead(-1) == CharKind::Word && ahead(1) != CharKind::Symbol;
	if (ahead(0) == CharKind::Symbol && before) {
		index += direction;
		skip(CharKind::Space);
	}
	if (const auto kind = ahead(0)) { skip(*kind); }
	return ColumnOf(at.line, index);
}

// (at が語の終わりなら、その前の語)
std::pair<TextPos, TextPos> TextEditor::WordAt(TextPos at) const {
	const std::string_view text = LineView(at.line);
	auto isWord = [&](int index) { return index >= 0 && index < (int)text.size() && KindOf(text[(std::size_t)index]) == CharKind::Word; };
	int first = IndexOf(at), last = first;
	while (isWord(first - 1)) { --first; }
	while (isWord(last)) { ++last; }
	return { { at.line, ColumnOf(at.line, first) }, { at.line, ColumnOf(at.line, last) } };
}

bool TextEditor::IsWholeWord(TextPos start, TextPos end) const { return start.line == end.line && start < end && WordAt(start) == std::pair(start, end); }

// text のあるところ全部 (文の順。大文字と小文字は区別する。wholeWord: 前後が語の文字でないところだけ)
std::vector<std::pair<TextPos, TextPos>> TextEditor::FindAll(const std::string& text, bool wholeWord) const {
	std::vector<std::pair<TextPos, TextPos>> found;
	if (text.empty()) { return found; }
	// (文全体を、行を '\n' でつないで探す)
	std::string all;
	std::vector<std::size_t> heads;
	for (const TextLine& line : lines_) {
		if (!heads.empty()) { all += '\n'; }
		heads.push_back(all.size());
		all += line.text;
	}
	auto isWord = [&](std::size_t index) { return index < all.size() && all[index] != '\n' && KindOf(all[index]) == CharKind::Word; };
	auto place = [&](std::size_t offset) {
		const int line = (int)(std::upper_bound(heads.begin(), heads.end(), offset) - heads.begin()) - 1;
		return TextPos(line, ColumnOf(line, (int)(offset - heads[(std::size_t)line])));
	};
	for (std::size_t start = all.find(text); start != std::string::npos; start = all.find(text, start + 1)) {
		const std::size_t end = start + text.size();
		if (wholeWord && ((start > 0 && isWord(start - 1)) || isWord(end))) { continue; }
		found.emplace_back(place(start), place(end));
	}
	return found;
}

// ---------------------------------------------------------------------------
// 文
// ---------------------------------------------------------------------------
const std::string& TextEditor::GetLineText(int line) const {
	static const std::string kNone;
	return line >= 0 && line <= LastLine() ? lines_[(std::size_t)line].text : kNone;
}

std::vector<std::string> TextEditor::GetTextLines() const {
	std::vector<std::string> lines;
	lines.reserve(lines_.size());
	for (const TextLine& line : lines_) { lines.push_back(line.text); }
	return lines;
}

void TextEditor::SetText(std::string_view text) {
	folded_.clear();
	regions_.clear();
	cursors_.assign(1, {});
	SetTextKeepView(text);
	toTop_ = true;
}

void TextEditor::SetTextKeepView(std::string_view text) {
	lines_.clear();
	for (std::string& line : SplitLines(text)) { lines_.emplace_back(std::move(line)); }
	records_.clear();
	undoIndex_ = 0;
	rowsDirty_ = true;
	widest_ = -1;
	box_.active = false;
	SetCursors(cursors_); // (文の外に出たら、端へ)
	Recolorize();
}

void TextEditor::ReplaceRange(TextPos start, TextPos end, std::string text) {
	// (元に戻したときは、替えたところを選んで見せる)
	SetSelection(start, end);
	Apply({ { Primary().Start(), Primary().End(), std::move(text) } }, After::Collapse);
}

void TextEditor::ReplaceSelections(const std::string& text) { Type(text, false); }

// ---------------------------------------------------------------------------
// 色分け
// ---------------------------------------------------------------------------
void TextEditor::SetColorizer(Colorizer colorizer) {
	colorizer_ = colorizer;
	Recolorize();
}

void TextEditor::Colorize(int from, int to) {
	from = (std::max)(from, 0);
	to = (std::min)(to, (int)lines_.size());
	if (colorFrom_ < colorTo_) { // (まだ残っていれば、合わせる)
		from = (std::min)(from, colorFrom_);
		to = (std::max)(to, colorTo_);
	}
	colorFrom_ = from;
	colorTo_ = to;
}

void TextEditor::ColorizeSome() {
	colorTo_ = (std::min)(colorTo_, (int)lines_.size());
	if (colorizer_ == nullptr || colorFrom_ >= colorTo_) { return; }
	const int to = (std::min)(colorFrom_ + kColorizeLines, colorTo_);
	colorizer_(lines_, colorFrom_, to);
	colorFrom_ = to;
}

// ---------------------------------------------------------------------------
// 書き換え
// ---------------------------------------------------------------------------
// edits (文の順。重なっていれば詰める) をまとめて書き換え、1 つの「元に戻す」の記録にする。cursors: 書き換えた後のカーソル (無ければ after で決める)
void TextEditor::Apply(std::vector<Edit> edits, After after, const std::vector<Cursor>* cursors) {
	if (edits.empty()) { return; }
	box_.active = false;
	for (std::size_t i = 1; i < edits.size(); ++i) {
		edits[i].start = (std::max)(edits[i].start, edits[i - 1].end);
		edits[i].end = (std::max)(edits[i].end, edits[i].start);
	}
	// 変わる行を 1 つの文にして、その中のバイトの位置で考える
	const int first = edits.front().start.line, last = edits.back().end.line;
	Record record;
	record.line = first;
	record.before = cursors_;
	std::string old;
	std::vector<std::size_t> heads;
	for (int line = first; line <= last; ++line) {
		if (line > first) { old += '\n'; }
		heads.push_back(old.size());
		old += LineView(line);
		record.removed.emplace_back(LineView(line));
	}
	auto offsetOf = [&](TextPos at) { return heads[(std::size_t)(at.line - first)] + (std::size_t)IndexOf(at); };
	class Span {
	public:
		std::size_t start, end, newEnd;
	};
	std::vector<Span> spans;
	std::string text;
	std::size_t copied = 0;
	for (Edit& edit : edits) {
		std::erase(edit.text, '\r');
		const std::size_t start = offsetOf(edit.start), end = offsetOf(edit.end);
		text.append(old, copied, start - copied) += edit.text;
		spans.push_back({ start, end, text.size() });
		copied = end;
	}
	text.append(old, copied);
	// 書き換えた後の位置。inclusive: そこに入れた文の後ろ
	auto moved = [&](std::size_t at, bool inclusive) {
		const auto next = std::partition_point(spans.begin(), spans.end(), [&](const Span& span) { return span.start < at || (inclusive && span.start == at); });
		if (next == spans.begin()) { return at; }
		const Span& span = *std::prev(next);
		return at >= span.end ? at - span.end + span.newEnd : span.newEnd; // (消した中なら、入れた文の終わり)
	};
	record.added = SplitLines(text);
	const int delta = (int)record.added.size() - (int)record.removed.size();
	std::vector<std::size_t> newHeads(1, 0);
	for (const std::string& line : record.added) { newHeads.push_back(newHeads.back() + line.size() + 1); }
	class Place {
	public:
		int line = 0;
		int index = -1; // 行の中のバイトの位置 (-1 なら column)
		int column = 0;
	};
	auto placeOf = [&](std::size_t offset) {
		const auto line = (std::size_t)(std::upper_bound(newHeads.begin(), newHeads.end(), offset) - newHeads.begin()) - 1;
		return Place{ first + (int)line, (int)(offset - newHeads[line]) };
	};
	auto follow = [&](TextPos at, bool inclusive) {
		if (at.line < first) { return Place{ at.line, -1, at.column }; }
		if (at.line > last) { return Place{ at.line + delta, -1, at.column }; }
		return placeOf(moved(offsetOf(at), inclusive));
	};
	std::vector<std::pair<Place, Place>> places; // カーソルごとの、選び始めた位置と今の位置
	for (std::size_t i = 0; i < cursors_.size() && cursors == nullptr; ++i) {
		const Cursor& cursor = cursors_[i];
		if (after == After::Collapse && i < spans.size()) {
			places.emplace_back(placeOf(spans[i].newEnd), placeOf(spans[i].newEnd));
			continue;
		}
		auto inclusive = [&](TextPos at) { return after == After::Push || (after == After::Carry && !cursor.Empty() && at == cursor.Start()); };
		places.emplace_back(follow(cursor.anchor, inclusive(cursor.anchor)), follow(cursor.caret, inclusive(cursor.caret)));
	}

	ReplaceLines(first, last - first + 1, record.added);
	std::vector<Cursor> next = cursors != nullptr ? *cursors : cursors_;
	auto posOf = [&](const Place& place) { return TextPos(place.line, place.index >= 0 ? ColumnOf(place.line, place.index) : place.column); };
	for (std::size_t i = 0; i < places.size(); ++i) {
		next[i].anchor = posOf(places[i].first);
		next[i].caret = posOf(places[i].second);
		next[i].x = -1;
	}
	SetCursors(std::move(next));
	ShowLater(Primary().caret);
	if (record.added == record.removed) { return; }
	record.after = cursors_;
	records_.resize(undoIndex_);
	records_.push_back(std::move(record));
	++undoIndex_;
}

// 行 [line, line + count) を with に替える
void TextEditor::ReplaceLines(int line, int count, const std::vector<std::string>& with) {
	// (前と後ろの同じ行は触らない: 色・畳みなどがそのまま残る)
	const int size = (int)with.size(), common = (std::min)(count, size);
	int head = 0, tail = 0;
	while (head < common && LineView(line + head) == with[(std::size_t)head]) { ++head; }
	while (tail < common - head && LineView(line + count - 1 - tail) == with[(std::size_t)(size - 1 - tail)]) { ++tail; }
	const int from = line + head, old = count - head - tail, fresh = size - head - tail, shared = (std::min)(old, fresh), delta = fresh - old;
	if (old == 0 && fresh == 0) { return; }
	const auto begin = lines_.begin() + from;
	for (int i = 0; i < shared; ++i) { begin[i] = TextLine(with[(std::size_t)(head + i)]); }
	if (delta < 0) { lines_.erase(begin + fresh, begin + old); }
	else if (delta > 0) {
		std::vector<TextLine> more;
		for (int i = shared; i < fresh; ++i) { more.emplace_back(with[(std::size_t)(head + i)]); }
		lines_.insert(begin + old, std::make_move_iterator(more.begin()), std::make_move_iterator(more.end()));
	}
	if (delta != 0) {
		// 後ろの行の印と畳みをずらす (消えた行のものは捨てる)
		auto moved = [&](int at) { return at < from + shared ? at : at >= from + old ? at + delta : -1; };
		std::map<int, LineMark> marks;
		for (auto& [at, mark] : marks_) {
			if (moved(at) >= 0) { marks.emplace(moved(at), std::move(mark)); }
		}
		marks_ = std::move(marks);
		std::unordered_set<int> folded;
		for (const int at : folded_) {
			if (moved(at) >= 0) { folded.insert(moved(at)); }
		}
		folded_ = std::move(folded);
		std::vector<std::pair<int, int>> regions;
		for (const auto& [first, last] : regions_) {
			if (moved(first) >= 0) { regions.emplace_back(moved(first), (std::max)(moved(last), moved(first))); }
		}
		regions_ = std::move(regions);
		if (colorFrom_ < colorTo_) { colorTo_ = (int)lines_.size(); }
		rowsDirty_ = true;
	}
	Colorize(from - 1, from + fresh + 1);
	changed_ = true;
	widest_ = -1;
}

void TextEditor::Restore(const Record& record, bool redo) {
	const std::vector<std::string>& now = redo ? record.removed : record.added;
	ReplaceLines(record.line, (int)now.size(), redo ? record.added : record.removed);
	box_.active = false;
	SetCursors(redo ? record.after : record.before);
	ShowLater(Primary().caret);
}

void TextEditor::Undo() {
	if (CanUndo()) { Restore(records_[--undoIndex_], false); }
}

void TextEditor::Redo() {
	if (CanRedo()) { Restore(records_[undoIndex_++], true); }
}

// カーソルごとに、選んでいるところを text に替える (overwrite: 選んでいなければ、次の 1 文字も)
void TextEditor::Type(std::string_view text, bool overwrite) {
	std::vector<Edit> edits;
	for (const Cursor& cursor : cursors_) {
		TextPos end = cursor.End();
		if (overwrite && cursor.Empty()) { end.column = NextColumn(end, 1); }
		edits.push_back({ cursor.Start(), end, std::string(text) });
	}
	Apply(std::move(edits), After::Collapse);
}

// 何行も選んでいれば、その行の字下げを足す (outdent: 選んでいなくても、行の字下げを減らす)
void TextEditor::Tab(bool outdent) {
	if (!outdent && std::none_of(cursors_.begin(), cursors_.end(), [](const Cursor& cursor) { return cursor.anchor.line != cursor.caret.line; })) {
		Type("\t", false);
		return;
	}
	std::vector<Edit> edits;
	int previous = -1;
	for (const Cursor& cursor : cursors_) {
		// (選んだ終わりが行の頭なら、その行は含めない)
		const TextPos start = cursor.Start(), end = cursor.End();
		const int last = end.column == 0 && end.line > start.line ? end.line - 1 : end.line;
		for (int line = (std::max)(start.line, previous + 1); line <= last; ++line) {
			previous = line;
			const std::string_view text = LineView(line);
			if (!outdent) { edits.push_back({ { line, 0 }, { line, 0 }, "\t" }); }
			else if (text.starts_with('\t')) { edits.push_back({ { line, 0 }, { line, tab_ }, {} }); }
			else if (const int spaces = (int)(std::min)(text.find_first_not_of(' '), text.size()); spaces > 0) { edits.push_back({ { line, 0 }, { line, (std::min)(spaces, tab_) }, {} }); }
		}
	}
	Apply(std::move(edits), After::Keep);
}

// Backspace (-1)・Delete (1): 選んでいればその中を、選んでいなければ隣の 1 文字 (行の端なら改行) を消す
void TextEditor::Erase(int direction) {
	std::vector<Edit> edits;
	for (const Cursor& cursor : cursors_) {
		Edit edit{ cursor.Start(), cursor.End(), {} };
		if (const TextPos at = cursor.caret; cursor.Empty()) {
			if (direction < 0) {
				if (at.column > 0) { edit.start.column = NextColumn(at, -1); }
				else if (at.line > 0) { edit.start = LineEnd(at.line - 1); }
			}
			else if (at.column < MaxColumn(at.line)) { edit.end.column = NextColumn(at, 1); }
			else if (at.line < LastLine()) { edit.end = { at.line + 1, 0 }; }
		}
		edits.push_back(std::move(edit));
	}
	Apply(std::move(edits), After::Collapse);
}

// ---------------------------------------------------------------------------
// 写す・切り取る・貼り付ける
// ---------------------------------------------------------------------------
// 選んでいるところを改行でつないで写す (選んでいないカーソルは、その行。同じ行は 1 度だけ)。
// どのカーソルも選んでいなければ行ごと写す (行のそれぞれの後ろに改行を付け、その文を覚えておく)
void TextEditor::Copy() {
	const bool lines = !HasSelection();
	std::string text;
	int previous = -1;
	for (const Cursor& cursor : cursors_) {
		const int line = cursor.caret.line;
		if (cursor.Empty() && line == previous) { continue; }
		if (previous >= 0 && !lines) { text += '\n'; }
		previous = line;
		text += cursor.Empty() ? std::string(LineView(line)) : TextOf(cursor.Start(), cursor.End());
		if (lines) { text += '\n'; }
	}
	if (text.empty()) { return; }
	ui_.SetClipboardText(text);
	LineClip() = lines ? std::move(text) : std::string();
}

void TextEditor::Cut() {
	Copy();
	if (HasSelection()) {
		Type({}, false);
		return;
	}
	// 行ごと消す (カーソルは、同じ列のまま次の行へ。最後の行なら前の行へ)
	std::vector<int> lines;
	for (const Cursor& cursor : cursors_) {
		if (lines.empty() || lines.back() != cursor.caret.line) { lines.push_back(cursor.caret.line); }
	}
	std::vector<Edit> edits;
	for (const int line : lines) {
		if (line < LastLine()) { edits.push_back({ { line, 0 }, { line + 1, 0 }, {} }); }
		else { edits.push_back({ line > 0 ? LineEnd(line - 1) : TextPos(), LineEnd(line), {} }); }
	}
	std::vector<Cursor> next = cursors_;
	for (Cursor& cursor : next) {
		const int line = cursor.caret.line, before = (int)(std::lower_bound(lines.begin(), lines.end(), line) - lines.begin());
		cursor.caret.line = (std::max)(line - before - (line == LastLine() && line > 0 ? 1 : 0), 0);
		cursor.anchor = cursor.caret;
	}
	Apply(std::move(edits), After::Keep, &next);
}

void TextEditor::Paste() { Paste(ui_.ClipboardText()); }

// 行の数がカーソルの数と同じなら 1 行ずつ、違えばそれぞれに全部。行ごと写した文を、選んでいないカーソルに貼るなら、その行の頭に入れる
void TextEditor::Paste(std::string text) {
	std::erase(text, '\r');
	if (text.empty()) { return; }
	const bool lines = text == LineClip() && !HasSelection();
	std::vector<std::string> pieces = SplitLines(text);
	if (pieces.size() > 1 && pieces.back().empty()) { pieces.pop_back(); } // (終わりの改行は数えない)
	const bool each = cursors_.size() > 1 && pieces.size() == cursors_.size();
	std::vector<Edit> edits;
	for (std::size_t i = 0; i < cursors_.size(); ++i) {
		const Cursor& cursor = cursors_[i];
		const TextPos head(cursor.caret.line, 0);
		edits.push_back({ lines ? head : cursor.Start(), lines ? head : cursor.End(), each ? pieces[i] + (lines ? "\n" : "") : text });
	}
	Apply(std::move(edits), lines ? After::Push : After::Collapse);
}

// ---------------------------------------------------------------------------
// 行・文を移す
// ---------------------------------------------------------------------------
// (畳んだ行は、中も一緒に移す・またぐ)
void TextEditor::MoveLines(int direction) {
	// 移す行のまとまり (隣り合うものは 1 つに) と、入れ替える相手の行
	class Block {
	public:
		int first = 0, last = 0, otherFirst = 0, otherLast = -1;
		int Size() const { return last - first + 1; }
		int OtherSize() const { return otherLast - otherFirst + 1; }
	};
	std::vector<Block> blocks;
	std::vector<std::size_t> blockOf; // (カーソルごと)
	for (const Cursor& cursor : cursors_) {
		// (選んだ終わりが行の頭なら、その行は含めない)
		const TextPos start = cursor.Start(), end = cursor.End();
		const int first = LineOf(RowOf(start.line)), last = RowEnd(end.column == 0 && end.line > start.line ? end.line - 1 : end.line);
		if (blocks.empty() || first > blocks.back().last + 1) { blocks.push_back({ first, last }); }
		else { blocks.back().last = (std::max)(blocks.back().last, last); }
		blockOf.push_back(blocks.size() - 1);
	}
	std::vector<Edit> edits;
	for (Block& block : blocks) {
		const TextPos head(block.first, 0), end = LineEnd(block.last);
		if (direction < 0 && block.first > 0) {
			block.otherLast = block.first - 1;
			block.otherFirst = LineOf(RowOf(block.otherLast));
			const TextPos other(block.otherFirst, 0);
			edits.push_back({ other, head, {} });
			edits.push_back({ end, end, "\n" + TextOf(other, LineEnd(block.otherLast)) });
		}
		else if (direction > 0 && block.last < LastLine()) {
			block.otherFirst = block.last + 1;
			block.otherLast = RowEnd(block.otherFirst);
			const TextPos otherEnd = LineEnd(block.otherLast);
			edits.push_back({ head, head, TextOf({ block.otherFirst, 0 }, otherEnd) + "\n" });
			edits.push_back({ end, otherEnd, {} });
		}
	}
	if (edits.empty()) { return; }
	std::vector<Cursor> next = cursors_;
	for (std::size_t i = 0; i < next.size(); ++i) {
		const int shift = direction * blocks[blockOf[i]].OtherSize();
		next[i].anchor.line += shift;
		next[i].caret.line += shift;
	}
	// 畳んでいる範囲も、行と一緒に移す
	auto moved = [&](int line) {
		for (const Block& block : blocks) {
			if (line >= block.first && line <= block.last) { return line + direction * block.OtherSize(); }
			if (line >= block.otherFirst && line <= block.otherLast) { return line - direction * block.Size(); }
		}
		return line;
	};
	std::unordered_set<int> folded;
	for (const int line : folded_) { folded.insert(moved(line)); }
	std::vector<std::pair<int, int>> regions;
	for (const auto& [first, last] : regions_) {
		if (moved(last) > moved(first)) { regions.emplace_back(moved(first), moved(last)); }
	}
	Apply(std::move(edits), After::Keep, &next);
	folded_ = std::move(folded);
	SetFoldRegions(std::move(regions));
}

// 選んでいるところを、隣の 1 文字の向こうへ移す (行の端では止まる)
void TextEditor::MoveText(int direction) {
	std::vector<Edit> edits;
	for (std::size_t i = 0; i < cursors_.size(); ++i) {
		const TextPos start = cursors_[i].Start();
		// (続けて選んでいるものは、まとめて)
		while (i + 1 < cursors_.size() && cursors_[i].End() == cursors_[i + 1].Start()) { ++i; }
		const TextPos end = cursors_[i].End();
		if (start == end) { continue; }
		if (direction < 0 && start.column > 0) {
			const TextPos previous(start.line, NextColumn(start, -1));
			edits.push_back({ previous, start, {} });
			edits.push_back({ end, end, TextOf(previous, start) });
		}
		else if (direction > 0 && end.column < MaxColumn(end.line)) {
			const TextPos next(end.line, NextColumn(end, 1));
			edits.push_back({ start, start, TextOf(end, next) });
			edits.push_back({ end, next, {} });
		}
	}
	Apply(std::move(edits), After::Carry);
}

// ---------------------------------------------------------------------------
// カーソル
// ---------------------------------------------------------------------------
const TextEditor::Cursor& TextEditor::Primary() const {
	const auto primary = std::find_if(cursors_.begin(), cursors_.end(), [](const Cursor& cursor) { return cursor.primary; });
	return primary != cursors_.end() ? *primary : cursors_.front();
}

// カーソルを決める: 文の中に収めて文の順に並べ、重なったものは 1 つにまとめる
void TextEditor::SetCursors(std::vector<Cursor> next) {
	for (Cursor& cursor : next) {
		cursor.anchor = Clamp(cursor.anchor);
		cursor.caret = Clamp(cursor.caret);
	}
	std::stable_sort(next.begin(), next.end(), [](const Cursor& a, const Cursor& b) { return std::pair(a.Start(), a.End()) < std::pair(b.Start(), b.End()); });
	std::vector<Cursor> merged;
	for (const Cursor& cursor : next) {
		// (どちらかが選んでいなければ、触れたら重なり。両方選んでいれば、中が重なったら)
		const bool overlaps = !merged.empty() && (merged.back().Empty() || cursor.Empty() ? cursor.Start() <= merged.back().End() : cursor.Start() < merged.back().End());
		if (!overlaps) {
			merged.push_back(cursor);
			continue;
		}
		Cursor& last = merged.back();
		const TextPos start = last.Start(), end = (std::max)(last.End(), cursor.End());
		const bool forward = cursor.Empty() ? last.anchor <= last.caret : cursor.anchor <= cursor.caret;
		last.anchor = forward ? start : end;
		last.caret = forward ? end : start;
		last.primary = last.primary || cursor.primary;
	}
	if (merged.empty()) { merged.emplace_back(); }
	if (std::none_of(merged.begin(), merged.end(), [](const Cursor& cursor) { return cursor.primary; })) { merged.front().primary = true; }
	const bool same = std::equal(merged.begin(), merged.end(), cursors_.begin(), cursors_.end(), [](const Cursor& a, const Cursor& b) { return a.anchor == b.anchor && a.caret == b.caret && a.primary == b.primary; });
	cursors_ = std::move(merged);
	if (same) { return; }
	++selectionVersion_;
	restBlink_ = true;
}

void TextEditor::SetSelection(TextPos anchor, TextPos caret) { SetSelections({ { anchor, caret } }); }

void TextEditor::SetSelections(const std::vector<std::pair<TextPos, TextPos>>& ranges) {
	std::vector<Cursor> next;
	for (const auto& [anchor, caret] : ranges) { next.push_back({ anchor, caret, -1, next.empty() }); }
	box_.active = false;
	SetCursors(std::move(next));
	ShowLater(Primary().caret);
}

void TextEditor::SelectAll() {
	box_.active = false;
	SetCursors({ { {}, LineEnd(LastLine()) } }); // (見ている所は動かさない)
}

bool TextEditor::HasSelection() const {
	return std::any_of(cursors_.begin(), cursors_.end(), [](const Cursor& cursor) { return !cursor.Empty(); });
}

std::string TextEditor::GetSelectedText() const {
	std::string text;
	bool first = true;
	for (const Cursor& cursor : cursors_) {
		if (cursor.Empty()) { continue; }
		if (!std::exchange(first, false)) { text += '\n'; }
		text += TextOf(cursor.Start(), cursor.End());
	}
	return text;
}

// 次に見えるように送る (畳んだ中なら開く)
void TextEditor::ShowLater(TextPos at) {
	show_ = at;
	restBlink_ = true;
	Reveal(at.line);
}

// カーソルを足して、それを主なカーソルに
void TextEditor::AddPrimary(Cursor cursor) {
	std::vector<Cursor> next = cursors_;
	for (Cursor& other : next) { other.primary = false; }
	cursor.primary = true;
	next.push_back(cursor);
	box_.active = false;
	SetCursors(std::move(next));
}

void TextEditor::ToggleCursor(TextPos at) {
	const auto same = std::find_if(cursors_.begin(), cursors_.end(), [&](const Cursor& cursor) { return cursor.Start() <= at && at <= cursor.End(); });
	if (same == cursors_.end()) { AddPrimary({ at, at }); }
	else if (HasManyCursors()) {
		std::vector<Cursor> next = cursors_;
		next.erase(next.begin() + (same - cursors_.begin()));
		box_.active = false;
		SetCursors(std::move(next));
	}
}

// それぞれのカーソルの、上 (下) の行にもカーソルを足す
void TextEditor::AddCursors(int direction) {
	std::vector<Cursor> next = cursors_;
	std::optional<TextPos> seen;
	for (const Cursor& cursor : cursors_) {
		const int anchorRow = RowOf(cursor.anchor.line) + direction, caretRow = RowOf(cursor.caret.line) + direction;
		if ((std::min)(anchorRow, caretRow) < 0 || (std::max)(anchorRow, caretRow) >= RowCount()) { continue; }
		const float x = cursor.x >= 0 ? cursor.x : XOf(cursor.caret);
		auto place = [&](int row, float at) { return TextPos(LineOf(row), ColumnAt(LineOf(row), at)); };
		next.push_back({ place(anchorRow, cursor.Empty() ? x : XOf(cursor.anchor)), place(caretRow, x), x, false });
		if (!seen || direction > 0) { seen = next.back().caret; } // (足した向きの、端のもの)
	}
	box_.active = false;
	SetCursors(std::move(next));
	ShowLater(seen.value_or(Primary().caret));
}

// Ctrl+D: 選んでいなければ、カーソルのところの語を選ぶ。選んでいれば、主なカーソルの文と同じ次のところにカーソルを足す
void TextEditor::AddNextOccurrence() {
	const Cursor primary = Primary();
	if (primary.Empty()) {
		std::vector<Cursor> next = cursors_;
		for (Cursor& cursor : next) {
			if (cursor.Empty()) { std::tie(cursor.anchor, cursor.caret) = WordAt(cursor.caret); }
		}
		box_.active = false;
		SetCursors(std::move(next));
		return;
	}
	const auto found = FindAll(TextOf(primary.Start(), primary.End()), IsWholeWord(primary.Start(), primary.End()));
	// (主なカーソルの後ろから探し、終わりまで行ったら頭から。もう選んでいるところに重なるものは飛ばす: 選ぶと 1 つにまとまってしまう)
	auto fresh = [&](const std::pair<TextPos, TextPos>& range) {
		return std::none_of(cursors_.begin(), cursors_.end(), [&](const Cursor& cursor) { return cursor.Start() < range.second && range.first < cursor.End(); });
	};
	auto next = std::find_if(found.begin(), found.end(), [&](const auto& range) { return range.first >= primary.End() && fresh(range); });
	if (next == found.end()) { next = std::find_if(found.begin(), found.end(), fresh); }
	if (next == found.end()) { return; }
	AddPrimary({ next->first, next->second });
	ShowLater(Primary().caret);
}

// Ctrl+Shift+L: 選んでいる文 (選んでいなければ、カーソルのところの語) と同じところを、全部選ぶ
void TextEditor::SelectAllOccurrences() {
	const Cursor primary = Primary();
	const auto [start, end] = primary.Empty() ? WordAt(primary.caret) : std::pair(primary.Start(), primary.End());
	// (重なるもの (「0000」の中の「00」など) は、前のものだけ: 両方を選ぶと 1 つにまとまってしまう。今のところは必ず入れる)
	std::vector<std::pair<TextPos, TextPos>> found;
	for (const auto& range : FindAll(TextOf(start, end), primary.Empty() || IsWholeWord(start, end))) {
		const bool overlapsHere = range.first != start && range.first < end && start < range.second;
		if (!overlapsHere && (found.empty() || range.first >= found.back().second)) { found.push_back(range); }
	}
	if (found.empty()) { return; }
	// (今のところを主なカーソルに)
	if (const auto here = std::find_if(found.begin(), found.end(), [&](const auto& range) { return range.first == start; }); here != found.end()) { std::rotate(found.begin(), here, here + 1); }
	SetSelections(found);
}

// cursor を動かした先 (x: 上下へ動かすときの横の位置)
TextPos TextEditor::Moved(const Cursor& cursor, Move move, bool select, bool word, float& x) const {
	const bool collapse = !select && !cursor.Empty(); // (選んでいるところをやめる)
	const TextPos at = cursor.caret;
	const int row = RowOf(at.line);
	switch (move) {
	case Move::Left:
		if (collapse && !word) { return cursor.Start(); }
		if (at.column > 0) { return { at.line, word ? WordColumn(at, -1) : NextColumn(at, -1) }; }
		return row > 0 ? LineEnd(LineOf(row - 1)) : at;
	case Move::Right:
		if (collapse && !word) { return cursor.End(); }
		if (at.column < MaxColumn(at.line)) { return { at.line, word ? WordColumn(at, 1) : NextColumn(at, 1) }; }
		return row + 1 < RowCount() ? TextPos(LineOf(row + 1), 0) : at;
	case Move::Up:
	case Move::Down:
	case Move::PageUp:
	case Move::PageDown: {
		const bool up = move == Move::Up || move == Move::PageUp;
		const TextPos from = collapse ? (up ? cursor.Start() : cursor.End()) : at;
		x = cursor.x >= 0 && from == at ? cursor.x : XOf(from);
		const int amount = move == Move::PageUp || move == Move::PageDown ? PageRows() : 1, start = RowOf(from.line), to = start + (up ? -amount : amount);
		// (文の始まりより上は始まりへ、終わりより下は終わりへ)
		if (to < 0 && start == 0) { return {}; }
		if (to >= RowCount() && start == RowCount() - 1) { return LineEnd(from.line); }
		const int line = LineOf(std::clamp(to, 0, RowCount() - 1));
		return { line, ColumnAt(line, x) };
	}
	case Move::Home: return { at.line, 0 };
	case Move::End: return LineEnd(at.line);
	case Move::Top: return {};
	default: return LineEnd(LastLine());
	}
}

void TextEditor::MoveCursors(Move move, bool select, bool word) {
	std::vector<Cursor> next = cursors_;
	for (Cursor& cursor : next) {
		float x = -1;
		cursor.caret = Moved(cursor, move, select, word, x);
		cursor.x = x;
		if (!select) { cursor.anchor = cursor.caret; }
	}
	box_.active = false;
	SetCursors(std::move(next));
	ShowLater(Primary().caret);
}

// ---------------------------------------------------------------------------
// 矩形
// ---------------------------------------------------------------------------
void TextEditor::PrepareBox() {
	if (box_.active) { return; }
	const Cursor& primary = Primary();
	box_ = { true, primary.anchor.line, primary.caret.line, XOf(primary.anchor), XOf(primary.caret) };
}

// (始まりの行が主なカーソル)
void TextEditor::UpdateBox() {
	const float half = charWidth_ / 2, low = (std::min)(box_.fromX, box_.toX), high = (std::max)(box_.fromX, box_.toX);
	const int step = box_.toLine >= box_.fromLine ? 1 : -1;
	std::vector<Cursor> next;
	auto place = [&](bool all) {
		for (int line = box_.fromLine; line != box_.toLine + step; line += step) {
			if (LineOf(RowOf(line)) != line) { continue; } // (畳んだ中)
			const TextPos anchor(line, ColumnAt(line, box_.fromX)), caret(line, ColumnAt(line, box_.toX));
			if (!all && XOf((std::max)(anchor, caret)) < low - half) { continue; }
			next.push_back({ anchor, caret, box_.toX, next.empty() });
		}
	};
	// (幅があるときは、短くて届かない行を飛ばす。どの行も届かなければ・幅が無ければ、行の終わりに置く)
	place(high - low <= half);
	if (next.empty()) { place(true); }
	SetCursors(std::move(next));
}

// 伸び縮みさせる (横は 1 文字の幅ずつ。矩形の行の一番長いところまで)
void TextEditor::ExtendBox(int dx, int dy) {
	PrepareBox();
	if (dy != 0) { box_.toLine = LineOf(std::clamp(RowOf(box_.toLine) + dy, 0, RowCount() - 1)); }
	if (dx != 0) {
		float width = 0;
		for (int line = (std::min)(box_.fromLine, box_.toLine); line <= (std::max)(box_.fromLine, box_.toLine); ++line) { width = (std::max)(width, WidthOf(line)); }
		box_.toX = std::clamp(box_.toX + (float)dx * charWidth_, 0.f, (std::max)(width, box_.toX));
	}
	UpdateBox();
	ShowLater({ box_.toLine, ColumnAt(box_.toLine, box_.toX) });
}

// ---------------------------------------------------------------------------
// 行の畳み
// ---------------------------------------------------------------------------
int TextEditor::RegionEnd(int line) const {
	int end = -1;
	for (auto it = std::lower_bound(regions_.begin(), regions_.end(), std::pair(line, -1)); it != regions_.end() && it->first == line; ++it) { end = (std::max)(end, it->second); }
	return end;
}

void TextEditor::SetFoldRegions(std::vector<std::pair<int, int>> regions) {
	regions_ = std::move(regions);
	std::sort(regions_.begin(), regions_.end());
	std::erase_if(folded_, [&](int line) { return RegionEnd(line) <= line; });
	rowsDirty_ = true;
}

void TextEditor::ToggleFold(int line) {
	const int last = RegionEnd(line);
	if (last <= line) { return; }
	rowsDirty_ = true;
	if (folded_.erase(line) != 0) { return; }
	folded_.insert(line);
	box_.active = false; // (畳んだ中の行を指しているかもしれない: 続けて伸ばすときは、今のカーソルから始める)
	// (畳んだ中にカーソルがあれば、範囲の始まりの行へ)
	std::vector<Cursor> next = cursors_;
	for (Cursor& cursor : next) {
		auto hidden = [&](TextPos at) { return at.line > line && at.line <= last; };
		if (hidden(cursor.caret) || hidden(cursor.anchor)) { cursor = { { line, 0 }, { line, 0 }, -1, cursor.primary }; }
	}
	SetCursors(std::move(next));
}

void TextEditor::FoldAll() {
	const auto regions = regions_;
	for (const auto& [first, last] : regions) {
		if (!IsFolded(first)) { ToggleFold(first); }
	}
}

void TextEditor::UnfoldAll() {
	folded_.clear();
	rowsDirty_ = true;
}

void TextEditor::Reveal(int line) {
	if (std::erase_if(folded_, [&](int start) { return line > start && line <= RegionEnd(start); }) > 0) { rowsDirty_ = true; }
}

void TextEditor::UpdateRows() const {
	if (!rowsDirty_) { return; }
	rowsDirty_ = false;
	rowLine_.clear();
	lineRow_.clear();
	if (folded_.empty()) { return; }
	int hidden = -1; // (この行までは畳んだ中)
	for (int line = 0; line <= LastLine(); ++line) {
		if (line > hidden) {
			rowLine_.push_back(line);
			if (IsFolded(line)) { hidden = (std::max)(hidden, RegionEnd(line)); }
		}
		lineRow_.push_back((int)rowLine_.size() - 1);
	}
}

int TextEditor::RowOf(int line) const {
	UpdateRows();
	return lineRow_.empty() ? line : lineRow_[(std::size_t)std::clamp(line, 0, LastLine())];
}

int TextEditor::LineOf(int row) const {
	UpdateRows();
	return rowLine_.empty() ? row : rowLine_[(std::size_t)std::clamp(row, 0, RowCount() - 1)];
}

int TextEditor::RowCount() const {
	UpdateRows();
	return rowLine_.empty() ? (int)lines_.size() : (int)rowLine_.size();
}

int TextEditor::RowEnd(int line) const {
	const int row = RowOf(line);
	return row + 1 < RowCount() ? LineOf(row + 1) - 1 : LastLine();
}

} // namespace tmg::gui
