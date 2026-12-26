// 譜面エディターの画面の部品: 文字と数を入力する欄。
// 入力していない欄は、ほかの部品と同じ箱と文字だけ。入ったときに RmlUi の文字入力欄 (<input>・<textarea>) を 1 つ作って重ね、
// カーソル・選択・IME はそれに任せる
#include "Gui/GuiInternal.h"

#include <RmlUi/Core/ElementUtilities.h>
#include <RmlUi/Core/Elements/ElementFormControlInput.h>
#include <RmlUi/Core/Elements/ElementFormControlTextArea.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>

namespace tmg::gui {

namespace {

constexpr float kInner = 4;
constexpr double kUndoJoin = 0.6; // これより間を空けずに続けて入れた文字は、1 回の「元に戻す」で消す (秒)
constexpr std::size_t kUndoMax = 100;

float AreaLine(float size) { return std::round(size * 1.3f); } // 何行もの欄の、行の間隔

Rml::ElementFormControl& ControlOf(Rml::Element& input) { return static_cast<Rml::ElementFormControl&>(input); }

void Select(Rml::Element& input, bool multiline, int from, int to) {
	if (multiline) { static_cast<Rml::ElementFormControlTextArea&>(input).SetSelectionRange(from, to); }
	else { static_cast<Rml::ElementFormControlInput&>(input).SetSelectionRange(from, to); }
}

// 全角の数字・記号を半角にして、空白を除く (IME のまま入れても読めるように)
std::string Narrow(std::string_view text) {
	std::string out;
	for (std::size_t i = 0; i < text.size();) {
		char32_t c = sdl::NextCodePoint(text, i);
		if (c >= 0xFF01 && c <= 0xFF5E) { c -= 0xFEE0; }
		if (c == 0x2212 || c == 0x30FC) { c = U'-'; } // (−・ー)
		if (c > U' ' && c < 0x7F) { out += (char)c; }
	}
	return out;
}

template<class T>
std::optional<T> Parse(std::string_view typed) {
	const std::string text = Narrow(typed);
	const char* from = text.data() + (!text.empty() && text.front() == '+' ? 1 : 0);
	T value{};
	const auto result = std::from_chars(from, text.data() + text.size(), value);
	return result.ec == std::errc() ? std::optional(value) : std::nullopt;
}

std::string_view NumberPart(std::string_view format) {
	const std::size_t from = format.find('{'), to = format.find('}', from);
	return from == std::string_view::npos || to == std::string_view::npos ? std::string_view("{}") : format.substr(from, to - from + 1);
}

} // namespace

// ---------------------------------------------------------------------------
// 入力している欄
// ---------------------------------------------------------------------------
void State::StartEdit(Id id, const Rect& rect, const std::string& text, bool multiline, bool selectAll, bool byMouse) {
	StopEdit();
	Activate(id, -1);
	edit.id = id;
	edit.initial = edit.value = text;
	edit.rect = rect;
	edit.multiline = multiline;
	edit.selectAll = selectAll;
	edit.byMouse = byMouse;
	edit.frame = frame;
	view->Text().end = ui::UiView::TextEnd::None;
	view->Text().multiline = multiline; // (複数行の欄では、Enter は改行)
}

void State::StopEdit() {
	if (edit.id == 0) { return; }
	editEnded = edit.id;
	editEndedFrame = frame;
	if (Rml::Element* input = edit.input.get()) { input->Blur(); }
	if (active.id == edit.id) { Deactivate(); }
	view->Text().multiline = false;
	edit = {};
}

void State::SetEditText(const std::string& text) {
	edit.value = text;
	if (Rml::Element* input = edit.input.get()) {
		ControlOf(*input).SetValue(text);
		const int end = (int)Rml::StringUtilities::LengthUTF8(text);
		Select(*input, edit.multiline, end, end);
	}
}

// 欄に入力した文を読む。変わっていれば true
bool State::ReadEdit(std::string& text) {
	Rml::Element* input = edit.input.get();
	if (input == nullptr || !edit.ready || view->Text().Composing()) { return false; } // (変換が決まるまでは変えない)
	if (io.ctrl && (Pressed(Key::Z) || Pressed(Key::Y))) {
		std::vector<std::string>& from = Pressed(Key::Z) && !io.shift ? edit.undo : edit.redo;
		std::vector<std::string>& to = &from == &edit.undo ? edit.redo : edit.undo;
		if (from.empty()) { return false; }
		to.push_back(edit.value);
		text = from.back();
		from.pop_back();
		edit.undoTime = -10;
		SetEditText(text);
		return true;
	}
	const std::string now = ControlOf(*input).GetValue();
	if (now == edit.value) { return false; }
	if (time - edit.undoTime > kUndoJoin) {
		edit.undo.push_back(edit.value);
		if (edit.undo.size() > kUndoMax) { edit.undo.erase(edit.undo.begin()); }
	}
	edit.undoTime = time;
	edit.redo.clear();
	edit.value = text = now;
	return true;
}

// 入力している欄の要素を並べる (要素の形が決まった後に呼ぶ)
bool State::PlaceEdit() {
	Rml::Element* input = edit.id != 0 ? edit.input.get() : nullptr;
	if (input == nullptr) { return false; }
	const Vec2 size = edit.rect.Size();
	if (edit.ready && edit.placed == size) { return false; }
	edit.placed = size;
	const Rml::Vector2f offset = input->GetRelativeOffset(Rml::BoxArea::Border);
	Rml::ElementUtilities::FormatElement(input, { size.x, size.y });
	input->SetOffset(offset, input->GetParentNode());
	if (edit.ready) { return true; }
	edit.ready = true;
	input->Focus();
	Select(*input, edit.multiline, 0, 0); // (幅が決まる前に文を入れたので、文が左へ送られている。頭に戻してから選ぶ)
	if (edit.byMouse && !edit.selectAll) { // 押した所にカーソルを置く (そのまま動かせば選べる)
		ui::UiView::Pointer pointer;
		pointer.x = (int)io.mouse.x;
		pointer.y = (int)io.mouse.y;
		view->SetPointer(pointer);
		pointer.left = true;
		view->SetPointer(pointer);
	}
	else {
		const int end = (int)Rml::StringUtilities::LengthUTF8(edit.value);
		Select(*input, edit.multiline, edit.selectAll ? 0 : end, end);
	}
	return true;
}

State::FieldResult State::Field(Id id, const Rect& rect, std::string& text, bool multiline, bool selectAll, std::string_view hint, const std::string* initial) {
	FieldResult result;
	Window& w = *window;
	if (!IsDisabled()) { focusablesNow.push_back(id); }
	const bool wanted = focusNext || focusField == id;
	focusNext = false;
	if (focusField == id) { focusField = 0; }
	const bool over = Over(rect, id);
	const bool clicked = std::any_of(buttons.begin(), buttons.end(), [](const Button& b) { return b.clicked; });
	if (over) { cursor = Cursor::Text; }

	if (edit.id == id) {
		edit.frame = frame;
		edit.rect = rect;
		active.alive = true;
		if (ReadEdit(text)) {
			result.changed = true;
			MarkEdited(id);
		}
		else { text = edit.value; }
		const ui::UiView::TextEnd end = std::exchange(view->Text().end, ui::UiView::TextEnd::None);
		const bool other = active.id != id || IsDisabled();
		if (end == ui::UiView::TextEnd::Cancel) {
			result.changed = result.changed || text != edit.initial;
			text = edit.initial;
			StopEdit();
		}
		else if (end == ui::UiView::TextEnd::Accept) {
			result.entered = true;
			StopEdit();
		}
		else if (Pressed(Key::Tab)) { // 次 (Shift なら前) の欄へ
			const auto at = std::find(focusables.begin(), focusables.end(), id);
			const auto count = (std::ptrdiff_t)focusables.size();
			if (at != focusables.end()) { focusField = focusables[(std::size_t)((at - focusables.begin() + (io.shift ? count - 1 : 1)) % count)]; }
			StopEdit();
		}
		else if (other || (clicked && !(over && buttons[MouseLeft].clicked))) { StopEdit(); }
		else if (edit.ready) {
			// (入ったときに全部選んだなら、そのとき押したボタンは渡さない)
			ui::UiView::Pointer pointer;
			pointer.x = (int)io.mouse.x;
			pointer.y = (int)io.mouse.y;
			if (!buttons[MouseLeft].down) { edit.byMouse = false; }
			pointer.left = buttons[MouseLeft].down && !(edit.byMouse && edit.selectAll);
			pointer.wheel = multiline && over ? (int)std::lround(io.wheel) : 0;
			view->SetPointer(pointer);
		}
	}
	else if (!IsDisabled() && (wanted || (over && active.id == 0 && buttons[MouseLeft].clicked))) {
		StartEdit(id, rect, initial != nullptr ? *initial : text, multiline, selectAll || wanted, !wanted);
	}

	const bool editing = edit.id == id;
	PartElement& box = Part("field", rect, id, 0, (over ? PartElement::Hover : 0u) | (editing ? PartElement::Focus : 0u));
	const Vec2 pad = metrics.framePadding;
	const Rect inner(rect.min.x + pad.x, rect.min.y, rect.max.x - pad.x, rect.max.y);
	if (editing) {
		Rml::Element& input = w.layer->Field(Mix(id, 0x10000000u), multiline, rect);
		if (w.layer->Created()) {
			edit.input = input.GetObserverPtr();
			edit.ready = false;
			edit.placed = {};
			input.SetClassNames(multiline ? "typing area" : "typing");
			if (multiline) { input.SetProperty(Rml::PropertyId::LineHeight, Rml::Property(AreaLine(baseSize), Rml::Unit::PX)); }
			ControlOf(input).SetValue(edit.value);
		}
		if (edit.placed != rect.Size()) {
			input.SetProperty(Rml::PropertyId::Width, Rml::Property(rect.Width(), Rml::Unit::PX));
			input.SetProperty(Rml::PropertyId::Height, Rml::Property(rect.Height(), Rml::Unit::PX));
		}
		w.canvas = nullptr;
	}
	else if (!multiline) {
		const bool empty = text.empty();
		PartElement& label = Part(empty ? "text dim" : "text", inner, id, 1);
		label.SetText(empty ? hint : std::string_view(text), { inner.min.x, rect.min.y + pad.y });
		label.SetTextClip(inner.Clipped(w.clip));
	}
	else {
		const float line = AreaLine(baseSize);
		Vec2 at(inner.min.x, rect.min.y + pad.y + (line - baseSize) / 2);
		int number = 1;
		for (const std::string_view part : Wrap(text, inner.Width())) {
			if (at.y >= rect.max.y) { break; }
			PartElement& label = Label(part, at, id, number++);
			label.SetTextClip(rect.Clipped(w.clip));
			at.y += line;
		}
	}
	(void)box;
	return result;
}

void Gui::FocusHere() { state_->focusNext = true; }

bool Gui::InputText(std::string_view label, std::string* text, int flags, std::string_view hint) {
	State& s = *state_;
	const Id id = s.IdOf(label);
	const float width = s.ItemWidth(), name = std::ceil(s.TextWidth(State::Shown(label)));
	const Vec2 at = s.window->layout.cursor;
	const Rect rect(at.x, at.y, at.x + width, at.y + s.FrameHeight());
	s.Advance({ width + (name > 0 ? name + kInner : 0), rect.Height() }, s.metrics.framePadding.y);
	if (!s.Item(rect, id) && s.edit.id != id && s.focusField != id && !s.focusNext) { return false; }
	const State::FieldResult result = s.Field(id, rect, *text, false, (flags & InputSelectAll) != 0, hint);
	s.FieldLabel(label, rect);
	return (flags & InputEnter) != 0 ? result.entered : result.changed;
}

bool Gui::InputTextMultiline(std::string_view label, std::string* text, Vec2 size) {
	State& s = *state_;
	const Id id = s.IdOf(label);
	const Vec2 at = s.window->layout.cursor;
	size = s.ItemSize(size, { s.window->itemWidth, AreaLine(s.baseSize) * 4 + s.metrics.framePadding.y * 2 });
	const Rect rect(at, at + size);
	s.Advance(size, s.metrics.framePadding.y);
	if (!s.Item(rect, id) && s.edit.id != id && s.focusField != id && !s.focusNext) { return false; }
	return s.Field(id, rect, *text, true, false, "").changed;
}

// ---------------------------------------------------------------------------
// 数の欄
// ---------------------------------------------------------------------------
template<class T>
bool State::Number(std::string_view label, T* value, T step, T stepFast, std::string_view format, int flags) {
	const Id id = IdOf(label);
	const float height = FrameHeight(), width = ItemWidth(), name = std::ceil(TextWidth(Shown(label)));
	const bool steps = step > 0;
	const float side = height + kInner, field = steps ? (std::max)(width - side * 2, 1.f) : width;
	const Vec2 at = window->layout.cursor;
	const Rect all(at.x, at.y, at.x + width, at.y + height), rect(at.x, at.y, at.x + field, at.y + height);
	Advance({ width + (name > 0 ? name + kInner : 0), height }, metrics.framePadding.y);
	if (!Item(all, id) && edit.id != id && focusField != id && !focusNext) { return false; }
	const Id minus = Mix(id, 1), plus = Mix(id, 2);
	if (steps) { last.parts = { minus, plus }; }

	bool changed = false;
	std::string text = std::vformat(format, std::make_format_args(*value));
	const std::string number = std::vformat(NumberPart(format), std::make_format_args(*value));
	const FieldResult result = Field(id, rect, text, false, true, "", &number);
	if ((flags & InputEnter) != 0 ? result.entered : result.changed) {
		if (const std::optional<T> typed = Parse<T>(text); typed && *typed != *value) {
			*value = *typed;
			changed = true;
		}
	}
	if (steps) {
		for (const bool up : { false, true }) {
			const float x = at.x + field + kInner + (up ? side : 0);
			const Rect button(x, at.y, x + height, at.y + height);
			const Id key = up ? plus : minus;
			bool over = false, held = false;
			if (Press(button, key, over, held, ButtonLeft | PressRepeat)) {
				const T by = io.ctrl && stepFast > 0 ? stepFast : step;
				*value = up ? *value + by : *value - by;
				MarkEdited(key);
				changed = true;
			}
			Part(up ? "button plus" : "button minus", button, key, 0, Looks(over, held));
		}
	}
	FieldLabel(label, all);
	return changed || ((flags & InputEnter) != 0 && result.entered);
}

bool Gui::InputInt(std::string_view label, int* value, int step, int stepFast, int flags) { return state_->Number(label, value, step, stepFast, "{}", flags); }
bool Gui::InputFloat(std::string_view label, float* value, float step, float stepFast, std::string_view format, int flags) {
	return state_->Number(label, value, step, stepFast, format, flags);
}
bool Gui::InputDouble(std::string_view label, double* value, double step, double stepFast, std::string_view format, int flags) {
	return state_->Number(label, value, step, stepFast, format, flags);
}

} // namespace tmg::gui
