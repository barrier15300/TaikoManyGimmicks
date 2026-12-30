// 譜面エディター: テキストの入力の候補 (オートコンプリート) と、命令にマウスを乗せたときの説明
#include "EditorUi/ChartEditor.h"
#include "EditorUi/ChartEditorUi.h"
#include "App/GameContext.h"
#include "Chart/ChartCommand.h"
#include "Chart/ChartSource.h"
#include "Chart/ChartSyntax.h"
#include "Chart/TmgChartParser.h"
#include "Util/Formula.h"
#include "Util/Text.h"

#if TMG_EDITOR
#include "Editor/ChartHighlight.h"
#include "Editor/CommandHelp.h"
#include "Editor/EditorKeys.h"
#include "Gui/TextEditor.h"

#include <algorithm>
#include <cctype>

namespace tmg {

namespace {

constexpr size_t kMaxItems = 60;      // 出す候補の数の上限
constexpr int kShownRows = 10;        // 一度に見せる候補の行の数 (多ければ送る)
constexpr double kHelpDelay = 0.35;   // 命令にマウスを止めてから説明を出すまで (秒)

bool IsNameStart(char c) { return std::isalpha((unsigned char)c) || c == '_'; }
bool IsNameChar(char c) { return std::isalnum((unsigned char)c) || c == '_'; }
// 候補の語の文字 (Math.sin・NowValue.Scroll のように '.' でつなぐ)
bool IsWordChar(char c) { return IsNameChar(c) || c == '.'; }

// 大文字小文字を問わずに、text が prefix で始まるか・含むか
bool StartsWithNoCase(std::string_view text, std::string_view prefix) {
	return text.size() >= prefix.size() && Text::EqualsIgnoreCase(std::string(text.substr(0, prefix.size())), std::string(prefix));
}
bool ContainsNoCase(std::string_view text, std::string_view part) {
	if (part.empty()) { return true; }
	for (size_t i = 0; i + part.size() <= text.size(); ++i) {
		if (StartsWithNoCase(text.substr(i), part)) { return true; }
	}
	return false;
}

// 括弧の外の ',' で分ける (前後の空白は取る)
std::vector<std::string> SplitTopLevel(std::string_view text) {
	std::vector<std::string> parts;
	int depth = 0;
	std::string current;
	for (char c : text) {
		if (c == '(') { ++depth; }
		if (c == ')') { --depth; }
		if (c == ',' && depth == 0) {
			parts.push_back(Text::Trim(current));
			current.clear();
			continue;
		}
		current += c;
	}
	parts.push_back(Text::Trim(current));
	return parts;
}

// 入力の候補を出す場所の種類
enum class Context { None, Command, Expression, Course };

// カーソルの前の語と、その場所の種類
class WordAt {
public:
	Context context = Context::None;
	size_t start = 0; // 置き換える文の始まり (命令なら '#' から)
	std::string word; // 置き換える文 (カーソルまで)
};

WordAt FindWord(std::string_view line, size_t cursor, bool tmg) {
	WordAt result;
	size_t start = cursor;
	while (start > 0 && IsWordChar(line[start - 1])) { --start; }
	size_t first = 0;
	while (first < line.size() && (line[first] == ' ' || line[first] == '\t')) { ++first; }
	// 行の頭の '#' の直後: 命令
	if (start > 0 && line[start - 1] == '#' && start - 1 == first) {
		result.context = Context::Command;
		result.start = start - 1;
		result.word = std::string(line.substr(result.start, cursor - result.start));
		return result;
	}
	// COURSE: の後ろ: 難易度の名前
	if (constexpr std::string_view header = "COURSE:"; line.substr(first).starts_with(header) && cursor >= first + header.size()) {
		result.start = (std::min)(line.find_first_not_of(" \t", first + header.size()), cursor);
		result.context = Context::Course;
		result.word = std::string(line.substr(result.start, cursor - result.start));
		return result;
	}
	// .tmg の命令の括弧の中: 式 (名前の始まりの文字から)
	const std::string_view word = line.substr(start, cursor - start);
	if (tmg && first < line.size() && line[first] == '#' && line.substr(0, start).find('(') != std::string_view::npos && (word.empty() || IsNameStart(word[0]))) {
		result.context = Context::Expression;
		result.start = start;
		result.word = std::string(word);
	}
	return result;
}

bool IsTmgDocument(const std::string& path) { return ChartFormatOf(Encoding::ToPath(path)) == ChartFormat::Tmg; }

} // namespace

const std::vector<ChartEditor::CompletionItem>& ChartEditor::DefinedNamesOf(const Document& doc) {
	if (definedNames_.doc == &doc && definedNames_.version == doc.editVersion) { return definedNames_.items; }
	definedNames_.doc = &doc;
	definedNames_.version = doc.editVersion;
	definedNames_.items.clear();
	const Localization& lang = ctx_.lang;
	const int count = doc.text->GetTotalLines();
	for (int i = 0; i < count; ++i) {
		std::string trimmed = Text::Trim(doc.text->GetLineText(i));
		const bool variable = trimmed.starts_with("#VARIABLE("), curve = trimmed.starts_with("#CURVE(");
		if (!variable && !curve && !trimmed.starts_with("#FUNCTION(")) { continue; }
		// (行をまたいで書いたものは、つないで読む)
		if (const int end = ChartSourceMap::CommandEndLine(count, i, [&doc](int at) -> const std::string& { return doc.text->GetLineText(at); }); end > i) {
			trimmed = Text::RemoveComment(trimmed);
			for (int next = i + 1; next <= end; ++next) { trimmed += Text::Trim(Text::RemoveComment(doc.text->GetLineText(next))); }
		}
		const size_t open = trimmed.find('(');
		const size_t close = trimmed.rfind(')');
		if (close == std::string::npos || close <= open) { continue; }
		const std::vector<std::string> args = SplitTopLevel(std::string_view(trimmed).substr(open + 1, close - open - 1));
		if (args.size() < 2 || (args[0] != "Define" && args[0] != "1")) { continue; }
		CompletionItem item;
		item.curve = curve;
		if (curve) {
			item.label = item.insert = args[1];
			item.detail = lang.Format("変化の曲線 ({0} 行目)", i + 1);
		}
		else if (variable) {
			// "名前 in 型"
			const std::string& spec = args[1];
			size_t end = 0;
			while (end < spec.size() && IsNameChar(spec[end])) { ++end; }
			item.label = spec.substr(0, end);
			const size_t in = spec.find(" in ");
			item.insert = item.label;
			item.detail = lang.Format("変数 ({0}・{1} 行目)", in != std::string::npos ? Text::Trim(spec.substr(in + 4)) : std::string("double"), i + 1);
		}
		else {
			// "名前(引数 in 型, …) -> 型"
			const std::string& spec = args[1];
			const size_t paren = spec.find('(');
			item.label = Text::Trim(spec.substr(0, paren));
			item.insert = item.label + "(";
			item.detail = lang.Format("{0} ({1} 行目)", spec, i + 1);
		}
		if (item.label.empty() || !IsNameStart(item.label[0])) { continue; }
		// (同じ名前 (関数のオーバーロード) は最初のものだけ)
		const bool seen = std::any_of(definedNames_.items.begin(), definedNames_.items.end(), [&item](const CompletionItem& other) { return other.label == item.label; });
		if (!seen) { definedNames_.items.push_back(std::move(item)); }
	}
	return definedNames_.items;
}

void ChartEditor::UpdateCompletion(Document& doc) {
	CompletionState& c = completion_;
	const bool tmg = IsTmgDocument(doc.path);
	const gui::TextPos cursor = doc.text->GetCursorPosition();
	const std::string line = doc.text->GetLineText(cursor.line);
	const int tab = doc.text->GetTabSize();
	const WordAt at = FindWord(line, EditorUi::IndexOfColumn(line, cursor.column, tab), tmg);
	// 出さない: 命令・式の場所でない。式は、名前を書き始めるまで (Ctrl+Space なら空でも)
	if (at.context == Context::None || doc.text->HasSelection() || (at.context == Context::Expression && at.word.empty() && !c.requested)) {
		c.open = false;
		return;
	}
	const int startColumn = EditorUi::ColumnOfIndex(line, at.start, tab);
	if (c.open && c.doc == &doc && c.line == cursor.line && c.startColumn == startColumn && c.word == at.word) { return; } // (変わっていない)
	const std::string previous = c.open && !c.items.empty() ? c.items[(size_t)std::clamp(c.selected, 0, (int)c.items.size() - 1)].label : std::string();
	c.doc = &doc;
	c.line = cursor.line;
	c.startColumn = startColumn;
	c.word = at.word;
	c.items.clear();

	// 候補の元 (名前の始まりが合うものを先に、含むものを後に)
	const Localization& lang = ctx_.lang;
	std::vector<CompletionItem> all;
	std::string key = at.word;
	if (at.context == Context::Command) {
		key = at.word.substr(1); // ('#' の後)
		for (const CommandHelp& help : CommandHelp::All()) {
			if (!tmg && help.tja == nullptr) { continue; } // (.tja では読まない、.tmg だけの命令)
			const ChartCommand* command = ChartCommand::Find(help.name);
			const bool bare = command != nullptr && command->noArgument; // (引数を取らないなら、"()" まで入れる)
			CompletionItem item;
			item.label = help.name;
			if (tmg) {
				item.insert = std::string(help.name) + (bare ? "()" : "(");
				item.detail = lang.Tr(help.tmg);
			}
			else {
				item.insert = std::string(help.name) + (bare ? "" : " ");
				item.detail = lang.Tr(help.tja);
			}
			all.push_back(std::move(item));
		}
	}
	else if (at.context == Context::Course) {
		// (まだ書いていない難易度を先に)
		for (const bool written : { false, true }) {
			for (int course = 0; course < SongData::kCourseCount; ++course) {
				const auto it = std::ranges::find(doc.courses, course, &ChartLint::Course::course);
				if ((it != doc.courses.end()) != written) { continue; }
				const std::string name = EditorUi::CourseName(course);
				all.push_back(CompletionItem{ name, name, !written ? lang.Tr("まだ書いていない難易度") : it->startLine >= 0 ? lang.Format("({0} 行目)", it->startLine + 1) : std::string() });
			}
		}
	}
	else {
		for (const CompletionItem& item : DefinedNamesOf(doc)) { all.push_back(item); }
		for (const Formula::BuiltinName& name : Formula::BuiltinNames()) {
			CompletionItem item;
			item.label = name.name;
			item.insert = std::string(name.name) + (name.arguments >= 0 ? "(" : "");
			item.detail = name.arguments < 0 ? lang.Tr("定数") : name.arguments == 1 ? "(x)" : "(x, y)";
			all.push_back(std::move(item));
		}
		for (std::string_view name : TmgChartParser::SubstitutedNames()) {
			all.push_back(CompletionItem{ std::string(name), std::string(name), lang.Tr("行を読む前に数に置き換わる名前") });
		}
		for (std::string_view word : ChartHighlight::Keywords(true)) {
			all.push_back(CompletionItem{ std::string(word), std::string(word), lang.Tr("言葉") });
		}
	}
	for (int pass = 0; pass < 2 && c.items.size() < kMaxItems; ++pass) {
		for (const CompletionItem& item : all) {
			const std::string_view label = at.context == Context::Command ? std::string_view(item.label).substr(1) : std::string_view(item.label);
			const bool match = pass == 0 ? StartsWithNoCase(label, key) : (!StartsWithNoCase(label, key) && ContainsNoCase(label, key));
			if (match && c.items.size() < kMaxItems) { c.items.push_back(item); }
		}
	}
	// (書いた語そのものしか無ければ出さない)
	if (c.items.empty() || (c.items.size() == 1 && c.items[0].label == at.word)) {
		c.open = false;
		return;
	}
	c.open = true;
	c.selected = 0;
	// (書いた語と同じ名前の候補があれば、それを選ぶ: #E と書き終えて Enter を押したときに、#ELSE などが入らないように)
	const auto select = [&c](const std::string& label) {
		const auto it = std::find_if(c.items.begin(), c.items.end(), [&](const CompletionItem& item) { return item.label == label; });
		if (it != c.items.end()) { c.selected = (int)(it - c.items.begin()); }
		return it != c.items.end();
	};
	if (!select(at.word)) { select(previous); }
	c.scrollToSelected = true;
}

void ChartEditor::AcceptCompletion(Document& doc) {
	CompletionState& c = completion_;
	if (!c.open || c.items.empty()) { return; }
	const CompletionItem& item = c.items[(size_t)std::clamp(c.selected, 0, (int)c.items.size() - 1)];
	const gui::TextPos cursor = doc.text->GetCursorPosition();
	doc.text->ReplaceRange(gui::TextPos(c.line, c.startColumn), cursor, item.insert);
	AfterProgrammaticEdit(doc);
	c.open = false;
}

void ChartEditor::CompletionBeforeRender(Document& doc, bool focused) {
	CompletionState& c = completion_;
	if (!focused || !ChartFormatOf(Encoding::ToPath(doc.path)).has_value()) { return; }
	if (keys_->Pressed(*ui_, EditorKey::Complete)) {
		c.requested = true;
		for (const gui::KeyChord chord : keys_->Chords(EditorKey::Complete)) { ui_->EatKey(gui::KeyOf(chord)); } // (テキストには渡さない)
		return;
	}
	// キーを受け取って、テキストエディターには渡さない (このフレームだけ)
	auto take = [this](gui::Key key) {
		if (!ui_->IsKeyPressed(key)) { return false; }
		ui_->EatKey(key);
		return true;
	};
	if (!c.open || c.doc != &doc || c.items.empty()) { return; }
	const int count = (int)c.items.size();
	// (入れても文が変わらない候補なら、Enter は改行に使う)
	const bool written = c.items[(size_t)std::clamp(c.selected, 0, count - 1)].insert == c.word;
	if (written && (ui_->IsKeyPressed(gui::Key::Enter) || ui_->IsKeyPressed(gui::Key::KeypadEnter))) { c.open = false; }
	else if (take(gui::Key::DownArrow)) { c.selected = (c.selected + 1) % count; c.scrollToSelected = true; }
	else if (take(gui::Key::UpArrow)) { c.selected = (c.selected + count - 1) % count; c.scrollToSelected = true; }
	else if (take(gui::Key::PageDown)) { c.selected = (std::min)(count - 1, c.selected + kShownRows); c.scrollToSelected = true; }
	else if (take(gui::Key::PageUp)) { c.selected = (std::max)(0, c.selected - kShownRows); c.scrollToSelected = true; }
	else if (take(gui::Key::Enter) || take(gui::Key::KeypadEnter) || take(gui::Key::Tab)) { AcceptCompletion(doc); }
	else if (take(gui::Key::Escape)) { c.open = false; }
}

void ChartEditor::CompletionAfterRender(Document& doc, bool focused) {
	CompletionState& c = completion_;
	const bool chart = ChartFormatOf(Encoding::ToPath(doc.path)).has_value();
	if (!chart || !focused) {
		if (c.doc == &doc || !focused) { c.open = false; }
		c.requested = false;
		if (chart) { DrawCommandHelp(doc); }
		return;
	}
	// 入力したら候補を作る (消したときは、出していれば作り直すだけ)。カーソルを動かしたら、出していれば作り直す (語の外なら閉じる)
	const bool erased = ui_->IsKeyPressed(gui::Key::Backspace) || ui_->IsKeyPressed(gui::Key::Delete);
	if (doc.text->HasManyCursors()) { c.open = false; } // (いくつものカーソルで入力しているときは出さない)
	else if (c.requested || (doc.text->IsTextChanged() && (!erased || c.open)) || (c.open && c.doc == &doc)) {
		if (!c.open && !c.requested) {
			// (今入れた文字が語の文字・'#'・COURSE: の ':' のときだけ、新しく出す)
			const gui::TextPos cursor = doc.text->GetCursorPosition();
			const std::string line = doc.text->GetLineText(cursor.line);
			const size_t index = EditorUi::IndexOfColumn(line, cursor.column, doc.text->GetTabSize());
			const char last = index > 0 ? line[index - 1] : 0;
			if (IsWordChar(last) || last == '#' || last == ':') { UpdateCompletion(doc); }
		}
		else { UpdateCompletion(doc); }
	}
	c.requested = false;
	if (!c.open || c.doc != &doc) {
		DrawCommandHelp(doc);
		return;
	}

	// 候補の窓 (カーソルの下。下に入らなければ上)
	const float lineHeight = doc.text->GetLineHeight();
	const gui::Vec2 caret = doc.text->GetCursorScreenPosition();
	const gui::Metrics& style = ui_->Style();
	const float rowHeight = ui_->LineStep();
	const float height = (std::min)((int)c.items.size(), kShownRows) * rowHeight + style.windowPadding.y * 2;
	float y = caret.y + lineHeight;
	if (y + height > ui_->Work().max.y) { y = caret.y - height; }
	ui_->NextWindowPos({ caret.x, y });
	ui_->NextWindowSize({ 0, height });
	if (ui_->Begin("##completion", nullptr, gui::WindowNoTitle | gui::WindowNoResize | gui::WindowNoMove | gui::WindowNoSave | gui::WindowNoFocus)) {
		ui_->RaiseWindow();
		// (名前の欄の幅をそろえる)
		float labelWidth = 0;
		for (const CompletionItem& item : c.items) { labelWidth = (std::max)(labelWidth, ui_->TextSize(item.label).x); }
		for (int i = 0; i < (int)c.items.size(); ++i) {
			const CompletionItem& item = c.items[(size_t)i];
			ui_->PushID(i);
			if (ui_->Selectable("##item", i == c.selected)) {
				c.selected = i;
				AcceptCompletion(doc);
			}
			if (i == c.selected && c.scrollToSelected) { ui_->ScrollHere(); }
			ui_->SameLine(style.windowPadding.x);
			ui_->Text(item.label);
			if (!item.detail.empty()) {
				ui_->SameLine(style.windowPadding.x + labelWidth + style.itemSpacing.x * 3);
				ui_->TextDisabled(item.detail);
			}
			ui_->PopID();
		}
		c.scrollToSelected = false;
	}
	ui_->End();
}

void ChartEditor::DrawCommandHelp(Document& doc) {
	const std::optional<gui::TextPos>& hovered = doc.text->GetHovered();
	if (!hovered) {
		hoverHelp_.key.clear();
		return;
	}
	const gui::TextPos at = *hovered;
	// 行の頭の命令の名前の上か
	const std::string line = doc.text->GetLineText(at.line);
	const size_t index = EditorUi::IndexOfColumn(line, at.column, doc.text->GetTabSize());
	const std::string_view name = ChartSyntax::LineCommand(line);
	const size_t first = name.empty() ? 0 : (size_t)(name.data() - line.data());
	const CommandHelp* help = !name.empty() && index >= first && index <= first + name.size() ? CommandHelp::Find(name) : nullptr;
	if (help == nullptr) {
		hoverHelp_.key.clear();
		return;
	}
	const std::string key = doc.path + "#" + std::to_string(at.line) + help->name;
	if (key != hoverHelp_.key) {
		hoverHelp_.key = key;
		hoverHelp_.since = ui_->Time();
	}
	if (ui_->Time() - hoverHelp_.since < kHelpDelay) { return; }
	const Localization& lang = ctx_.lang;
	const bool tmg = IsTmgDocument(doc.path);
	ui_->BeginTooltip();
	ui_->PushWrap(ui_->FontSize() * 32);
	ui_->Text(lang.Tr(tmg || help->tja == nullptr ? help->tmg : help->tja));
	ui_->Separator();
	ui_->TextWrapped(lang.Tr(help->text));
	if (!tmg && help->tja == nullptr) { ui_->TextDisabled(lang.Tr("(.tmg の命令です。TJA では使えません)")); }
	ui_->PopWrap();
	ui_->EndTooltip();
}

} // namespace tmg
#endif
