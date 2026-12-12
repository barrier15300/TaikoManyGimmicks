#include "Editor/ChartHighlight.h"
#if TMG_EDITOR

#include <cctype>

namespace tmg {

namespace {

using Palette = TextEditor::PaletteIndex;

// 音符の数字の色に使う欄 (言語に無いものの欄を借りる)
constexpr Palette NoteBlank = Palette::Punctuation;        // 0
constexpr Palette NoteDon = Palette::CharLiteral;          // 1
constexpr Palette NoteKa = Palette::MultiLineComment;      // 2
constexpr Palette NoteRoll = Palette::Preprocessor;        // 5・8 (連打・連打の終わり)
constexpr Palette NoteBigDon = Palette::Chart0;            // 3 (大ドン。濃い色)
constexpr Palette NoteBigKa = Palette::Chart1;             // 4 (大カッ。濃い色)
constexpr Palette NoteBigRoll = Palette::Chart2;           // 6・7・9 (大連打・風船・くす玉。濃い色)
// (連打・風船の区間の中の 0 は、その区間の頭 (5・6・7・9) と同じ色)
constexpr Palette HeaderName = Palette::PreprocIdentifier; // ヘッダーの名前
constexpr Palette CommandName = Palette::Keyword;          // 命令の名前

// ヘッダーの値の種類
enum class ValueKind { Expression, String, Number, NumberList, Keyword };

class HeaderKind {
public:
	std::string_view name;
	ValueKind kind;
	bool prefix; // name で始まる名前すべて (TITLEJA・NOTESDESIGNER0 など)
};

// 譜面 (Chart/ChartInfo.cpp) と、よく使われるほかのソフトのヘッダー
constexpr HeaderKind kHeaders[] = {
	{ "SUBTITLE", ValueKind::String, true },
	{ "TITLE", ValueKind::String, true },
	{ "WAVEURL", ValueKind::String, false },
	{ "WAVE", ValueKind::String, false },
	{ "GENRE", ValueKind::String, false },
	{ "MAKER", ValueKind::String, false },
	{ "NOTESDESIGNER", ValueKind::String, true },
	{ "LYRICS", ValueKind::String, false },
	{ "BGIMAGE", ValueKind::String, false },
	{ "BGMOVIE", ValueKind::String, false },
	{ "PREIMAGE", ValueKind::String, false },
	{ "SIDE", ValueKind::String, false },
	{ "SKIN", ValueKind::String, false },
	{ "BPM", ValueKind::Number, false },
	{ "OFFSET", ValueKind::Number, false },
	{ "TMGVERSION", ValueKind::Number, false },
	{ "DEMOSTART", ValueKind::Number, false },
	{ "SONGVOL", ValueKind::Number, false },
	{ "SEVOL", ValueKind::Number, false },
	{ "LEVEL", ValueKind::Number, false },
	{ "SCOREINIT", ValueKind::NumberList, false },
	{ "SCOREDIFF", ValueKind::Number, false },
	{ "SCOREMODE", ValueKind::Number, false },
	{ "TOTAL", ValueKind::Number, false },
	{ "HEADSCROLL", ValueKind::Number, false },
	{ "MOVIEOFFSET", ValueKind::Number, false },
	{ "LIFE", ValueKind::Number, false },
	{ "BALLOON", ValueKind::NumberList, true }, // (BALLOONNOR・BALLOONEXP・BALLOONMAS も)
	{ "COURSE", ValueKind::Keyword, false },
	{ "STYLE", ValueKind::Keyword, false },
	{ "GAME", ValueKind::Keyword, false },
};

// 式の中で言葉の色にする名前
constexpr std::string_view kCommonWords[] = { "true", "false" };
// TMG: #VARIABLE・#FUNCTION・#GRADATION の引数 (動作・型・イージング)
constexpr std::string_view kTmgWords[] = {
	"Define", "Write", "Undef", "Set", "Start", "End", "in", "int", "double", "bool",
	"Init", "Sec", "Pos", "Sec_Pos", "Spawn", "Vanish", "Default",
	"In", "Out", "InOut", "OutIn", "Linear", "Sine", "Quad", "Cubic", "Quart", "Quint", "Expo", "Circ", "Back", "Elastic", "Bounce",
};
constexpr std::string_view kTmgConstants[] = { "PI", "E" };
// TJA: コースの名前 (COURSE:Oni)・分岐の条件 (#BRANCHSTART p, …)
constexpr std::string_view kTjaWords[] = { "Easy", "Normal", "Hard", "Oni", "Edit", "p", "r", "s" };

bool IsDigit(char c) { return c >= '0' && c <= '9'; }
bool IsSpace(char c) { return c == ' ' || c == '\t'; }
bool IsNameStart(char c) { return std::isalpha((unsigned char)c) != 0 || c == '_'; }
bool IsNameChar(char c) { return std::isalnum((unsigned char)c) != 0 || c == '_'; }

template<size_t N>
bool Contains(const std::string_view (&list)[N], std::string_view word) {
	return std::find(std::begin(list), std::end(list), word) != std::end(list);
}

Palette NoteColor(char c) {
	switch (c) {
	case '0': return NoteBlank;
	case '1': return NoteDon;
	case '2': return NoteKa;
	case '3': case 'A': return NoteBigDon;
	case '4': case 'B': return NoteBigKa;
	case '6': case '7': case '9': return NoteBigRoll;
	default: return IsDigit(c) ? NoteRoll : Palette::Default;
	}
}

// 連打・風船の区間を始める数字か (5: 連打・6: 大連打・7: 風船・9: くす玉)
bool IsRollHead(char c) { return c == '5' || c == '6' || c == '7' || c == '9'; }

// 音符の数字 c を読んだ後の、連打・風船の区間の頭 (区間の外なら 0。0 は区間を変えない)
char RollAfter(char roll, char c) {
	if (!IsDigit(c) || c == '0') { return roll; }
	return IsRollHead(c) ? c : 0;
}

ValueKind KindOf(std::string_view key) {
	for (const HeaderKind& header : kHeaders) {
		if (header.prefix ? key.starts_with(header.name) : key == header.name) { return header.kind; }
	}
	return ValueKind::Expression;
}

// 1 行の色を決める
class LinePainter {
public:
	LinePainter(TextEditor::Line& line, bool tmg) : line_(line), tmg_(tmg) {
		text_.resize(line.size());
		for (size_t i = 0; i < line.size(); ++i) { text_[i] = (char)line[i].mChar; }
	}

	const std::string& Text() const { return text_; }

	void Paint(size_t from, size_t to, Palette color) {
		for (size_t i = from; i < to && i < line_.size(); ++i) { line_[i].mColorIndex = color; }
	}

	// "//" (文字列の外) の位置。urlValue: 値の頭か空白の直後の "//" だけをコメントにする (WAVEURL: の値)
	size_t CommentStart(size_t from, bool urlValue) const {
		bool inString = false;
		for (size_t i = from; i + 1 < text_.size(); ++i) {
			const char c = text_[i];
			if (c == '"' && !urlValue) { inString = !inString; }
			if (inString || c != '/' || text_[i + 1] != '/') { continue; }
			if (urlValue && i > from && !IsSpace(text_[i - 1])) { continue; }
			return i;
		}
		return text_.size();
	}

	// 式 [from, to)
	void Expression(size_t from, size_t to) {
		size_t p = from;
		while (p < to) {
			const char c = text_[p];
			if (c == '"') {
				size_t q = p + 1;
				while (q < to && text_[q] != '"') { q += (text_[q] == '\\' && q + 1 < to) ? 2 : 1; }
				q = (std::min)(to, q + 1);
				Paint(p, q, Palette::String);
				p = q;
			}
			else if (IsDigit(c) || (c == '.' && p + 1 < to && IsDigit(text_[p + 1]))) {
				p = Number(p, to);
			}
			else if (IsNameStart(c)) {
				// (Math.sin のような '.' でつないだ名前は 1 つ)
				size_t q = p;
				for (;;) {
					while (q < to && IsNameChar(text_[q])) { ++q; }
					if (q + 1 < to && text_[q] == '.' && IsNameStart(text_[q + 1])) {
						++q;
						continue;
					}
					break;
				}
				const std::string_view name(text_.data() + p, q - p);
				Palette color = Palette::Identifier;
				if (name.starts_with("Math.") || name.starts_with("NowValue.")) { color = Palette::KnownIdentifier; }
				else if (Contains(kCommonWords, name) || (tmg_ ? Contains(kTmgWords, name) : Contains(kTjaWords, name))) { color = Palette::Keyword; }
				else if (tmg_ && Contains(kTmgConstants, name)) { color = Palette::KnownIdentifier; }
				Paint(p, q, color);
				p = q;
			}
			else {
				if (std::strchr("()[]{},~+-*/%<>=!?:&|^;", c) != nullptr) { Paint(p, p + 1, Palette::Punctuation); }
				++p;
			}
		}
	}

	// #INCLUDE の引数 [from, to): 括弧は記号、ファイル名は文字列、その中の {式} は数式 (読み込むときに計算してファイル名にする)
	void IncludeArguments(size_t from, size_t to) {
		for (size_t p = from; p < to;) {
			const char c = text_[p];
			if (c == '(' || c == ')' || c == ',') {
				Paint(p, p + 1, Palette::Punctuation);
				++p;
				continue;
			}
			if (c == '{') {
				size_t close = p + 1;
				while (close < to && text_[close] != '}') { ++close; }
				Paint(p, p + 1, Palette::Punctuation);
				Expression(p + 1, close);
				if (close < to) { Paint(close, close + 1, Palette::Punctuation); }
				p = (std::min)(to, close + 1);
				continue;
			}
			if (!IsSpace(c)) { Paint(p, p + 1, Palette::String); }
			++p;
		}
	}

	// 数 (1.5・1e-3 など) を塗って、その後ろの位置を返す
	size_t Number(size_t p, size_t to) {
		size_t q = p;
		while (q < to && IsDigit(text_[q])) { ++q; }
		if (q < to && text_[q] == '.') {
			++q;
			while (q < to && IsDigit(text_[q])) { ++q; }
		}
		if (q < to && (text_[q] == 'e' || text_[q] == 'E')) {
			size_t e = q + 1;
			if (e < to && (text_[e] == '+' || text_[e] == '-')) { ++e; }
			if (e < to && IsDigit(text_[e])) {
				q = e;
				while (q < to && IsDigit(text_[q])) { ++q; }
			}
		}
		Paint(p, q, Palette::Number);
		return q;
	}

	// 数の並び (BALLOON:5,5,10 など)
	void NumberList(size_t from, size_t to) {
		size_t p = from;
		while (p < to) {
			const char c = text_[p];
			if (IsDigit(c) || c == '.') { p = Number(p, to); }
			else {
				if (c == ',' || c == '-' || c == '+') { Paint(p, p + 1, c == ',' ? Palette::Punctuation : Palette::Number); }
				++p;
			}
		}
	}

	// ヘッダーの行なら塗って true
	bool Header(size_t start) {
		size_t q = start;
		if (q >= text_.size() || !IsNameStart(text_[q])) { return false; }
		while (q < text_.size() && IsNameChar(text_[q])) { ++q; }
		const std::string_view key(text_.data() + start, q - start);
		while (q < text_.size() && IsSpace(text_[q])) { ++q; }
		if (q >= text_.size() || text_[q] != ':') { return false; }
		Paint(start, q + 1, HeaderName);
		const ValueKind kind = KindOf(key);
		const size_t value = q + 1;
		const size_t comment = CommentStart(value, key == "WAVEURL");
		Paint(comment, text_.size(), Palette::Comment);
		switch (kind) {
		case ValueKind::String:
			Paint(value, comment, Palette::String);
			break;
		case ValueKind::Number:
		case ValueKind::NumberList:
			NumberList(value, comment);
			break;
		case ValueKind::Keyword: {
			// (COURSE:Oni は言葉、COURSE:3 は数)
			size_t first = value;
			while (first < comment && IsSpace(text_[first])) { ++first; }
			if (first < comment && IsDigit(text_[first])) { NumberList(value, comment); }
			else { Paint(value, comment, Palette::Keyword); }
			break;
		}
		case ValueKind::Expression:
		default:
			Expression(value, comment);
			break;
		}
		return true;
	}

	// 音符だけの行 (数字・','・空白) か (コメントの前まで)
	bool IsNoteLine(size_t end) const {
		for (size_t i = 0; i < end; ++i) {
			const char c = text_[i];
			if (!IsDigit(c) && c != ',' && !IsSpace(c)) { return false; }
		}
		return true;
	}

	// 1 行全体。inside: #START〜#END の中。roll: 連打・風船の区間の頭の数字 (区間の外なら 0。音符の行を読んで進める)
	void Line(bool inside, char& roll) {
		size_t start = 0;
		while (start < text_.size() && IsSpace(text_[start])) { ++start; }
		if (start >= text_.size()) { return; }
		// 命令
		if (text_[start] == '#') {
			size_t q = start + 1;
			while (q < text_.size() && IsNameChar(text_[q])) { ++q; }
			Paint(start, q, CommandName);
			const size_t comment = CommentStart(q, false);
			Paint(comment, text_.size(), Palette::Comment);
			if (tmg_ && std::string_view(text_.data() + start, q - start) == "#INCLUDE") { IncludeArguments(q, comment); }
			else { Expression(q, comment); }
			return;
		}
		// ヘッダー (#START〜#END の外だけ)
		if (!inside && Header(start)) { return; }
		const size_t comment = CommentStart(start, false);
		Paint(comment, text_.size(), Palette::Comment);
		// 音符
		if (inside && IsNoteLine(comment)) {
			for (size_t i = start; i < comment; ++i) {
				const char c = text_[i];
				if (c == ',') { Paint(i, i + 1, Palette::Punctuation); }
				else if (c == '0' && roll != 0) { Paint(i, i + 1, NoteColor(roll)); } // (区間の頭と同じ色)
				else if (!IsSpace(c)) { Paint(i, i + 1, NoteColor(c)); }
				roll = RollAfter(roll, c);
			}
			return;
		}
		Expression(start, comment);
	}

private:
	TextEditor::Line& line_;
	bool tmg_;
	std::string text_;
};

// 行の命令の名前 (行頭の空白の後の '#' に続く名前。命令でなければ空)
std::string_view CommandNameOf(const TextEditor::Line& line, std::string& buffer) {
	size_t p = 0;
	while (p < line.size() && IsSpace((char)line[p].mChar)) { ++p; }
	if (p >= line.size() || line[p].mChar != '#') { return {}; }
	buffer.clear();
	for (++p; p < line.size() && IsNameChar((char)line[p].mChar) && buffer.size() < 16; ++p) { buffer += (char)line[p].mChar; }
	return buffer;
}

// line 行目が #START〜#END の中か (前の行をさかのぼって、一番近い #START か #END を探す)
bool InsideBlock(const TextEditor::Lines& lines, int line) {
	std::string buffer;
	for (int i = line - 1; i >= 0; --i) {
		const std::string_view name = CommandNameOf(lines[i], buffer);
		if (name == "START") { return true; }
		if (name == "END") { return false; }
	}
	return false;
}

// line 行目の頭で入っている連打・風船の区間の頭の数字 (外なら 0。前の行をさかのぼって、#START までの一番近い 0 でない音符の数字で決める)
char RollAt(const TextEditor::Lines& lines, int line) {
	std::string buffer;
	for (int i = line - 1; i >= 0; --i) {
		const std::string_view name = CommandNameOf(lines[i], buffer);
		if (name == "START" || name == "END") { return 0; }
		if (!name.empty()) { continue; }
		// (音符の行だけ: 後ろから見て、最初の 0 でない数字)
		const TextEditor::Line& text = lines[i];
		size_t end = text.size();
		for (size_t c = 0; c + 1 < text.size(); ++c) {
			if (text[c].mChar == '/' && text[c + 1].mChar == '/') { end = c; break; }
		}
		bool noteLine = true;
		for (size_t c = 0; c < end && noteLine; ++c) {
			const auto ch = (char)text[c].mChar;
			noteLine = IsDigit(ch) || ch == ',' || IsSpace(ch);
		}
		if (!noteLine) { continue; }
		for (size_t c = end; c-- > 0;) {
			const auto ch = (char)text[c].mChar;
			if (IsDigit(ch) && ch != '0') { return RollAfter(0, ch); }
		}
	}
	return 0;
}

void ColorizeRange(TextEditor::Lines& lines, int from, int to, bool tmg) {
	bool inside = InsideBlock(lines, from);
	char roll = inside ? RollAt(lines, from) : 0;
	std::string buffer;
	for (int i = from; i < to; ++i) {
		TextEditor::Line& line = lines[i];
		for (TextEditor::Glyph& glyph : line) { glyph.mColorIndex = Palette::Default; }
		const std::string_view name = CommandNameOf(line, buffer);
		LinePainter(line, tmg).Line(inside, roll);
		if (name == "START" || name == "END") {
			inside = name == "START";
			roll = 0;
		}
	}
}

void ColorizeTja(TextEditor::Lines& lines, int from, int to) { ColorizeRange(lines, from, to, false); }
void ColorizeTmg(TextEditor::Lines& lines, int from, int to) { ColorizeRange(lines, from, to, true); }

} // namespace

TextEditor::LanguageDefinition ChartHighlight::Language(bool tmg) {
	TextEditor::LanguageDefinition lang;
	lang.mName = tmg ? "TMG" : "TJA";
	lang.mColorizeRange = tmg ? ColorizeTmg : ColorizeTja;
	// コメント・文字列・プリプロセッサは自分で色を付けるので、ImGuiColorTextEdit には見つけさせない
	// (空にすると全部の文字がコメントの始まりに見えるので、譜面に出てこない制御文字にしておく)
	lang.mSingleLineComment = "\x1E\x1F";
	lang.mCommentStart = "\x1E\x1F";
	lang.mCommentEnd = "\x1F\x1E";
	lang.mPreprocChar = '\x1E';
	lang.mAutoIndentation = false;
	lang.mCaseSensitive = true;
	return lang;
}

TextEditor::Palette ChartHighlight::Colors() {
	TextEditor::Palette palette = TextEditor::GetDarkPalette();
	auto set = [&palette](Palette index, ImU32 color) { palette[(size_t)index] = color; };
	// (Visual Studio の暗い色合いに近い色)
	set(Palette::Default, IM_COL32(220, 220, 220, 255));
	set(Palette::Keyword, IM_COL32(197, 134, 192, 255));           // 命令・言葉
	set(Palette::Number, IM_COL32(181, 206, 168, 255));            // 数
	set(Palette::String, IM_COL32(206, 145, 120, 255));            // 文字列
	set(Palette::Comment, IM_COL32(106, 153, 85, 255));            // コメント
	set(Palette::Identifier, IM_COL32(156, 220, 254, 255));        // 名前
	set(Palette::KnownIdentifier, IM_COL32(78, 201, 176, 255));    // Math.sin など
	set(HeaderName, IM_COL32(86, 156, 214, 255));                  // ヘッダーの名前
	set(NoteBlank, IM_COL32(120, 120, 120, 255));                  // 音符 0・記号
	set(NoteDon, IM_COL32(255, 96, 72, 255));                      // ドン
	set(NoteKa, IM_COL32(80, 170, 255, 255));                      // カッ
	set(NoteRoll, IM_COL32(255, 210, 60, 255));                    // 連打
	set(NoteBigDon, IM_COL32(220, 40, 30, 255));                   // 大ドン (濃い赤)
	set(NoteBigKa, IM_COL32(40, 110, 235, 255));                   // 大カッ (濃い青)
	set(NoteBigRoll, IM_COL32(235, 140, 0, 255));                  // 大連打・風船 (濃い橙)
	set(Palette::Background, IM_COL32(30, 30, 30, 255));
	set(Palette::LineNumber, IM_COL32(43, 145, 175, 255));
	set(Palette::CurrentLineFill, IM_COL32(255, 255, 255, 12));
	set(Palette::CurrentLineFillInactive, IM_COL32(255, 255, 255, 6));
	set(Palette::CurrentLineEdge, IM_COL32(70, 70, 70, 255));
	set(Palette::Selection, IM_COL32(38, 79, 120, 255));
	set(Palette::Cursor, IM_COL32(220, 220, 220, 255));
	return palette;
}

std::vector<std::string_view> ChartHighlight::Keywords(bool tmg) {
	std::vector<std::string_view> words(std::begin(kCommonWords), std::end(kCommonWords));
	if (tmg) { words.insert(words.end(), std::begin(kTmgWords), std::end(kTmgWords)); }
	else { words.insert(words.end(), std::begin(kTjaWords), std::end(kTjaWords)); }
	return words;
}

void ChartHighlight::AdvanceRoll(std::string_view line, bool inside, char& roll) {
	if (!inside) { return; }
	size_t p = 0;
	while (p < line.size() && IsSpace(line[p])) { ++p; }
	if (p < line.size() && line[p] == '#') { return; }
	const size_t comment = line.find("//");
	const std::string_view notes = line.substr(0, comment);
	for (char c : notes) {
		if (!IsDigit(c) && c != ',' && !IsSpace(c)) { return; } // (音符の行でない)
	}
	for (char c : notes) { roll = RollAfter(roll, c); }
}

bool ChartHighlight::IsBlockBoundary(std::string_view line) {
	size_t p = 0;
	while (p < line.size() && IsSpace(line[p])) { ++p; }
	if (p >= line.size() || line[p] != '#') { return false; }
	size_t q = p + 1;
	while (q < line.size() && IsNameChar(line[q])) { ++q; }
	const std::string_view name = line.substr(p + 1, q - p - 1);
	return name == "START" || name == "END";
}

} // namespace tmg

#endif
