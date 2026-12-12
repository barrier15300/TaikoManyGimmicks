// 譜面エディター: テキストの入力の候補 (オートコンプリート) と、命令にマウスを乗せたときの説明
#include "EditorUi/ChartEditor.h"
#include "EditorUi/ChartEditorUi.h"
#include "App/GameContext.h"
#include "Chart/ChartSource.h"
#include "Chart/TmgChartParser.h"
#include "Util/Formula.h"
#include "Util/Text.h"

#if TMG_EDITOR
#include "Editor/ChartHighlight.h"
#include "Editor/CommandHelp.h"
#include "Editor/EditorKeys.h"
#include <imgui.h>
#include <imgui_internal.h>
#include <TextEditor.h>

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
enum class Context { None, Command, Expression };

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
	std::string line;
	const int count = doc.text->GetTotalLines();
	for (int i = 0; i < count; ++i) {
		doc.text->GetLineTextInto(i, line);
		const std::string trimmed = Text::Trim(line);
		const bool variable = trimmed.starts_with("#VARIABLE(");
		if (!variable && !trimmed.starts_with("#FUNCTION(")) { continue; }
		const size_t open = trimmed.find('(');
		const size_t close = trimmed.rfind(')');
		if (close == std::string::npos || close <= open) { continue; }
		const std::vector<std::string> args = SplitTopLevel(std::string_view(trimmed).substr(open + 1, close - open - 1));
		if (args.size() < 2 || (args[0] != "Define" && args[0] != "1")) { continue; }
		CompletionItem item;
		if (variable) {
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
	const TextEditor::Coordinates cursor = doc.text->GetCursorPosition();
	const std::string line = doc.text->GetLineText(cursor.mLine);
	const int tab = doc.text->GetTabSize();
	const WordAt at = FindWord(line, EditorUi::IndexOfColumn(line, cursor.mColumn, tab), tmg);
	// 出さない: 命令・式の場所でない。式は、名前を書き始めるまで (Ctrl+Space なら空でも)
	if (at.context == Context::None || doc.text->HasSelection() || (at.context == Context::Expression && at.word.empty() && !c.requested)) {
		c.open = false;
		return;
	}
	const int startColumn = EditorUi::ColumnOfIndex(line, at.start, tab);
	if (c.open && c.doc == &doc && c.line == cursor.mLine && c.startColumn == startColumn && c.word == at.word) { return; } // (変わっていない)
	const std::string previous = c.open && !c.items.empty() ? c.items[(size_t)std::clamp(c.selected, 0, (int)c.items.size() - 1)].label : std::string();
	c.doc = &doc;
	c.line = cursor.mLine;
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
			CompletionItem item;
			item.label = help.name;
			if (tmg) {
				item.insert = std::string(help.name) + (help.noArgument ? "()" : "(");
				item.detail = lang.Tr(help.tmg);
			}
			else {
				item.insert = std::string(help.name) + (help.noArgument ? "" : " ");
				item.detail = lang.Tr(help.tja != nullptr ? help.tja : help.tmg);
			}
			all.push_back(std::move(item));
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
	for (size_t i = 0; i < c.items.size(); ++i) {
		if (c.items[i].label == previous) { c.selected = (int)i; }
	}
	c.scrollToSelected = true;
}

void ChartEditor::AcceptCompletion(Document& doc) {
	CompletionState& c = completion_;
	if (!c.open || c.items.empty()) { return; }
	const CompletionItem& item = c.items[(size_t)std::clamp(c.selected, 0, (int)c.items.size() - 1)];
	const TextEditor::Coordinates cursor = doc.text->GetCursorPosition();
	doc.text->ReplaceRange(TextEditor::Coordinates(c.line, c.startColumn), cursor, item.insert);
	AfterProgrammaticEdit(doc);
	c.open = false;
}

void ChartEditor::CompletionBeforeRender(Document& doc, bool focused) {
	CompletionState& c = completion_;
	if (c.refocus) {
		// (マウスで候補を選んだ: テキストに入力を戻す。次の Begin (テキストの子のウィンドウ) に効く)
		c.refocus = false;
		ImGui::SetNextWindowFocus();
	}
	if (!focused || !ChartFormatOf(Encoding::ToPath(doc.path)).has_value()) { return; }
	const ImGuiID owner = ImGui::GetID("##completion");
	// キーを受け取って、テキストエディターには渡さない (このフレームだけ)
	auto take = [owner](ImGuiKey key) {
		if (!ImGui::IsKeyPressed(key)) { return false; }
		ImGui::SetKeyOwner(key, owner, ImGuiInputFlags_LockThisFrame);
		return true;
	};
	ImGuiIO& io = ImGui::GetIO();
	if (keys_->Pressed(EditorKey::Complete)) {
		c.requested = true;
		// (キーをテキストに渡さない。Ctrl+Space で入る空白も入れない)
		for (const ImGuiKeyChord chord : keys_->Chords(EditorKey::Complete)) {
			const auto key = (ImGuiKey)(chord & ~ImGuiMod_Mask_);
			ImGui::SetKeyOwner(key, owner, ImGuiInputFlags_LockThisFrame);
			if (key != ImGuiKey_Space || !ImGui::IsKeyPressed(key)) { continue; }
			for (int i = io.InputQueueCharacters.Size; i-- > 0;) {
				if (io.InputQueueCharacters[i] == ' ') { io.InputQueueCharacters.erase(io.InputQueueCharacters.Data + i); }
			}
		}
		return;
	}
	if (!c.open || c.doc != &doc || c.items.empty()) { return; }
	const int count = (int)c.items.size();
	if (take(ImGuiKey_DownArrow)) { c.selected = (c.selected + 1) % count; c.scrollToSelected = true; }
	else if (take(ImGuiKey_UpArrow)) { c.selected = (c.selected + count - 1) % count; c.scrollToSelected = true; }
	else if (take(ImGuiKey_PageDown)) { c.selected = (std::min)(count - 1, c.selected + kShownRows); c.scrollToSelected = true; }
	else if (take(ImGuiKey_PageUp)) { c.selected = (std::max)(0, c.selected - kShownRows); c.scrollToSelected = true; }
	else if (take(ImGuiKey_Enter) || take(ImGuiKey_KeypadEnter) || take(ImGuiKey_Tab)) { AcceptCompletion(doc); }
	else if (take(ImGuiKey_Escape)) { c.open = false; }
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
	const bool erased = ImGui::IsKeyPressed(ImGuiKey_Backspace) || ImGui::IsKeyPressed(ImGuiKey_Delete);
	if (doc.text->HasBoxSelection()) { c.open = false; } // (矩形に入力しているときは出さない)
	else if (c.requested || (doc.text->IsTextChanged() && (!erased || c.open)) || (c.open && c.doc == &doc)) {
		if (!c.open && !c.requested) {
			// (今入れた文字が語の文字か '#' のときだけ、新しく出す)
			const TextEditor::Coordinates cursor = doc.text->GetCursorPosition();
			const std::string line = doc.text->GetLineText(cursor.mLine);
			const size_t index = EditorUi::IndexOfColumn(line, cursor.mColumn, doc.text->GetTabSize());
			const char last = index > 0 ? line[index - 1] : 0;
			if (IsWordChar(last) || last == '#') { UpdateCompletion(doc); }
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
	const ImVec2 caret = doc.text->GetCursorScreenPosition();
	const ImGuiStyle& style = ImGui::GetStyle();
	const float rowHeight = ImGui::GetTextLineHeightWithSpacing();
	const float height = (std::min)((int)c.items.size(), kShownRows) * rowHeight + style.WindowPadding.y * 2;
	const ImGuiViewport* viewport = ImGui::GetWindowViewport();
	float y = caret.y + lineHeight;
	if (y + height > viewport->WorkPos.y + viewport->WorkSize.y) { y = caret.y - height; }
	ImGui::SetNextWindowPos(ImVec2(caret.x, y));
	ImGui::SetNextWindowSize(ImVec2(0, height));
	const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoCollapse |
		ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
	ImGui::PushStyleColor(ImGuiCol_WindowBg, ImGui::GetStyleColorVec4(ImGuiCol_PopupBg));
	if (ImGui::Begin("##completion", nullptr, flags)) {
		ImGui::BringWindowToDisplayFront(ImGui::GetCurrentWindow());
		// (名前の欄の幅をそろえる)
		float labelWidth = 0;
		for (const CompletionItem& item : c.items) { labelWidth = (std::max)(labelWidth, ImGui::CalcTextSize(item.label.c_str()).x); }
		for (int i = 0; i < (int)c.items.size(); ++i) {
			const CompletionItem& item = c.items[(size_t)i];
			ImGui::PushID(i);
			if (ImGui::Selectable("##item", i == c.selected, ImGuiSelectableFlags_AllowOverlap)) {
				c.selected = i;
				AcceptCompletion(doc);
				c.refocus = true;
			}
			if (i == c.selected && c.scrollToSelected) { ImGui::SetScrollHereY(); }
			ImGui::SameLine(style.WindowPadding.x);
			ImGui::TextUnformatted(item.label.c_str());
			if (!item.detail.empty()) {
				ImGui::SameLine(style.WindowPadding.x + labelWidth + style.ItemSpacing.x * 3);
				ImGui::TextDisabled("%s", item.detail.c_str());
			}
			ImGui::PopID();
		}
		c.scrollToSelected = false;
	}
	ImGui::End();
	ImGui::PopStyleColor();
}

void ChartEditor::DrawCommandHelp(Document& doc) {
	TextEditor::Coordinates at;
	if (!doc.text->GetHoveredCoordinates(at)) {
		hoverHelp_.key.clear();
		return;
	}
	// 行の頭の命令の名前の上か
	const std::string line = doc.text->GetLineText(at.mLine);
	const size_t index = EditorUi::IndexOfColumn(line, at.mColumn, doc.text->GetTabSize());
	size_t first = 0;
	while (first < line.size() && (line[first] == ' ' || line[first] == '\t')) { ++first; }
	size_t end = first + 1;
	while (end < line.size() && IsNameChar(line[end])) { ++end; }
	const CommandHelp* help = first < line.size() && line[first] == '#' && index >= first && index <= end ? CommandHelp::Find(std::string_view(line).substr(first, end - first)) : nullptr;
	if (help == nullptr) {
		hoverHelp_.key.clear();
		return;
	}
	const std::string key = doc.path + "#" + std::to_string(at.mLine) + help->name;
	if (key != hoverHelp_.key) {
		hoverHelp_.key = key;
		hoverHelp_.since = ImGui::GetTime();
	}
	if (ImGui::GetTime() - hoverHelp_.since < kHelpDelay) { return; }
	const Localization& lang = ctx_.lang;
	const bool tmg = IsTmgDocument(doc.path);
	ImGui::BeginTooltip();
	ImGui::PushTextWrapPos(ImGui::GetFontSize() * 32);
	ImGui::TextUnformatted(lang.Tr(tmg || help->tja == nullptr ? help->tmg : help->tja).c_str());
	ImGui::Separator();
	ImGui::TextWrapped("%s", lang.Tr(help->text).c_str());
	if (!tmg && help->tja == nullptr) { ImGui::TextDisabled("%s", lang.Tr("(.tmg の命令です。TJA では使えません)").c_str()); }
	ImGui::PopTextWrapPos();
	ImGui::EndTooltip();
}

} // namespace tmg
#endif
