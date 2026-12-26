#include "Editor/ChartHighlight.h"
#include "Chart/ChartSyntax.h"
#if TMG_EDITOR

#include <cctype>

namespace tmg {

namespace {

// 色の番号 (kColors の順)
enum class Paint : std::uint8_t {
	Plain,
	Keyword,     // 命令の名前・言葉
	Number,
	String,
	Comment,
	Name,        // 式の中の名前
	KnownName,   // Math.sin など
	Header,      // ヘッダーの名前
	Blank,       // 音符の 0・記号
	Don, Ka,
	Roll,        // 5・8 (連打・連打の終わり)
	BigDon, BigKa,
	BigRoll,     // 6・7・9 (大連打・風船・くす玉)
	// (連打・風船の区間の中の 0 は、その区間の頭 (5・6・7・9) と同じ色)
};

// (Visual Studio の暗い色合いに近い色)
constexpr gui::ColorA kColors[] = {
	gui::Rgba(220, 220, 220), gui::Rgba(197, 134, 192), gui::Rgba(181, 206, 168), gui::Rgba(206, 145, 120), gui::Rgba(106, 153, 85),
	gui::Rgba(156, 220, 254), gui::Rgba(78, 201, 176), gui::Rgba(86, 156, 214), gui::Rgba(120, 120, 120),
	gui::Rgba(255, 96, 72), gui::Rgba(80, 170, 255), gui::Rgba(255, 210, 60),
	gui::Rgba(220, 40, 30), gui::Rgba(40, 110, 235), gui::Rgba(235, 140, 0),
};
static_assert(std::size(kColors) == (size_t)Paint::BigRoll + 1);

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

Paint NoteColor(char c) {
	switch (c) {
	case '0': return Paint::Blank;
	case '1': return Paint::Don;
	case '2': return Paint::Ka;
	case '3': case 'A': return Paint::BigDon;
	case '4': case 'B': return Paint::BigKa;
	case '6': case '7': case '9': return Paint::BigRoll;
	default: return IsDigit(c) ? Paint::Roll : Paint::Plain;
	}
}

// 連打・風船の区間を始める数字か (5: 連打・6: 大連打・7: 風船・9: くす玉)
bool IsRollHead(char c) { return c == '5' || c == '6' || c == '7' || c == '9'; }

// 音符だけの文 (数字・','・空白) か
bool IsNotes(std::string_view text) {
	return std::all_of(text.begin(), text.end(), [](char c) { return IsDigit(c) || c == ',' || IsSpace(c); });
}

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
	LinePainter(gui::TextLine& line, bool tmg) : text_(line.text), colors_(line.colors), tmg_(tmg) {}

	void Set(size_t from, size_t to, Paint color) {
		for (size_t i = from; i < to && i < colors_.size(); ++i) { colors_[i] = (std::uint8_t)color; }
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
				Set(p, q, Paint::String);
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
				Paint color = Paint::Name;
				if (name.starts_with("Math.") || name.starts_with("NowValue.")) { color = Paint::KnownName; }
				else if (Contains(kCommonWords, name) || (tmg_ ? Contains(kTmgWords, name) : Contains(kTjaWords, name))) { color = Paint::Keyword; }
				else if (tmg_ && Contains(kTmgConstants, name)) { color = Paint::KnownName; }
				Set(p, q, color);
				p = q;
			}
			else {
				if (std::strchr("()[]{},~+-*/%<>=!?:&|^;", c) != nullptr) { Set(p, p + 1, Paint::Blank); }
				++p;
			}
		}
	}

	// #INCLUDE の引数 [from, to): 括弧は記号、ファイル名は文字列、その中の {式} は数式 (読み込むときに計算してファイル名にする)
	void IncludeArguments(size_t from, size_t to) {
		for (size_t p = from; p < to;) {
			const char c = text_[p];
			if (c == '(' || c == ')' || c == ',') {
				Set(p, p + 1, Paint::Blank);
				++p;
				continue;
			}
			if (c == '{') {
				size_t close = p + 1;
				while (close < to && text_[close] != '}') { ++close; }
				Set(p, p + 1, Paint::Blank);
				Expression(p + 1, close);
				if (close < to) { Set(close, close + 1, Paint::Blank); }
				p = (std::min)(to, close + 1);
				continue;
			}
			if (!IsSpace(c)) { Set(p, p + 1, Paint::String); }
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
		Set(p, q, Paint::Number);
		return q;
	}

	// 数の並び (BALLOON:5,5,10 など)
	void NumberList(size_t from, size_t to) {
		size_t p = from;
		while (p < to) {
			const char c = text_[p];
			if (IsDigit(c) || c == '.') { p = Number(p, to); }
			else {
				if (c == ',' || c == '-' || c == '+') { Set(p, p + 1, c == ',' ? Paint::Blank : Paint::Number); }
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
		Set(start, q + 1, Paint::Header);
		const ValueKind kind = KindOf(key);
		const size_t value = q + 1;
		const size_t comment = CommentStart(value, key == "WAVEURL");
		Set(comment, text_.size(), Paint::Comment);
		switch (kind) {
		case ValueKind::String:
			Set(value, comment, Paint::String);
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
			else { Set(value, comment, Paint::Keyword); }
			break;
		}
		case ValueKind::Expression:
		default:
			Expression(value, comment);
			break;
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
			const size_t q = start + ChartSyntax::LineCommand(std::string_view(text_).substr(start)).size();
			Set(start, q, Paint::Keyword);
			const size_t comment = CommentStart(q, false);
			Set(comment, text_.size(), Paint::Comment);
			if (tmg_ && std::string_view(text_.data() + start, q - start) == "#INCLUDE") { IncludeArguments(q, comment); }
			else { Expression(q, comment); }
			return;
		}
		// ヘッダー (#START〜#END の外だけ)
		if (!inside && Header(start)) { return; }
		const size_t comment = CommentStart(start, false);
		Set(comment, text_.size(), Paint::Comment);
		// 音符
		if (inside && IsNotes(std::string_view(text_).substr(0, comment))) {
			for (size_t i = start; i < comment; ++i) {
				const char c = text_[i];
				if (c == ',') { Set(i, i + 1, Paint::Blank); }
				else if (c == '0' && roll != 0) { Set(i, i + 1, NoteColor(roll)); } // (区間の頭と同じ色)
				else if (!IsSpace(c)) { Set(i, i + 1, NoteColor(c)); }
				roll = RollAfter(roll, c);
			}
			return;
		}
		Expression(start, comment);
	}

private:
	const std::string& text_;
	std::vector<std::uint8_t>& colors_;
	bool tmg_;
};

// 行の命令の名前 (行頭の空白の後の '#' に続く名前。命令でなければ空)
std::string_view CommandNameOf(std::string_view line) {
	size_t p = 0;
	while (p < line.size() && IsSpace(line[p])) { ++p; }
	if (p >= line.size() || line[p] != '#') { return {}; }
	size_t end = ++p;
	while (end < line.size() && IsNameChar(line[end])) { ++end; }
	return line.substr(p, end - p);
}

// line 行目が #START〜#END の中か (前の行をさかのぼって、一番近い #START か #END を探す)
bool InsideBlock(const std::vector<gui::TextLine>& lines, int line) {
	for (int i = line - 1; i >= 0; --i) {
		const std::string_view name = CommandNameOf(lines[(size_t)i].text);
		if (name == "START") { return true; }
		if (name == "END") { return false; }
	}
	return false;
}

// line 行目の頭で入っている連打・風船の区間の頭の数字 (外なら 0。前の行をさかのぼって、#START までの一番近い 0 でない音符の数字で決める)
char RollAt(const std::vector<gui::TextLine>& lines, int line) {
	for (int i = line - 1; i >= 0; --i) {
		const std::string_view text = lines[(size_t)i].text;
		const std::string_view name = CommandNameOf(text);
		if (name == "START" || name == "END") { return 0; }
		if (!name.empty()) { continue; }
		// (音符の行だけ: 後ろから見て、最初の 0 でない数字)
		const std::string_view notes = text.substr(0, text.find("//"));
		if (!IsNotes(notes)) { continue; }
		for (size_t c = notes.size(); c-- > 0;) {
			if (IsDigit(notes[c]) && notes[c] != '0') { return RollAfter(0, notes[c]); }
		}
	}
	return 0;
}

template<bool tmg>
void Colorize(std::vector<gui::TextLine>& lines, int from, int to) {
	bool inside = InsideBlock(lines, from);
	char roll = inside ? RollAt(lines, from) : 0;
	for (int i = from; i < to; ++i) {
		gui::TextLine& line = lines[(size_t)i];
		std::fill(line.colors.begin(), line.colors.end(), (std::uint8_t)Paint::Plain);
		const std::string_view name = CommandNameOf(line.text);
		LinePainter(line, tmg).Line(inside, roll);
		if (name == "START" || name == "END") {
			inside = name == "START";
			roll = 0;
		}
	}
}

} // namespace

gui::TextEditor::Colorizer ChartHighlight::Colorizer(bool tmg) { return tmg ? Colorize<true> : Colorize<false>; }

gui::TextColors ChartHighlight::Colors() {
	gui::TextColors colors;
	colors.text.assign(std::begin(kColors), std::end(kColors));
	colors.background = gui::Rgba(30, 30, 30);
	colors.lineNumber = gui::Rgba(43, 145, 175);
	colors.line = gui::Rgba(255, 255, 255, 12);
	colors.lineInactive = gui::Rgba(255, 255, 255, 6);
	colors.lineEdge = gui::Rgba(70, 70, 70);
	colors.selection = gui::Rgba(38, 79, 120);
	colors.cursor = gui::Rgba(220, 220, 220);
	colors.error = gui::Rgba(255, 32, 0, 96);
	colors.notice = gui::Rgba(255, 200, 0, 60);
	return colors;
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
	const std::string_view notes = line.substr(0, line.find("//"));
	if (!IsNotes(notes)) { return; }
	for (const char c : notes) { roll = RollAfter(roll, c); }
}

bool ChartHighlight::IsBlockBoundary(std::string_view line) {
	const std::string_view name = CommandNameOf(line);
	return name == "START" || name == "END";
}

} // namespace tmg

#endif
