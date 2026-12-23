// 譜面エディターの画面の部品: 文字・ボタン・チェック・選ぶ行・見出しと木・つまみ
#include "Gui/GuiInternal.h"
#include "Sdl/Graphics.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>

namespace tmg::gui {

namespace {

constexpr float kInner = 4;            // 部品と、その右の名前の間
constexpr double kTipDelay = 0.4;      // 説明を出すまでの秒
constexpr double kTipShare = 0.25;     // 説明を出していた部品から移ってきたら、すぐに出す秒
constexpr double kRepeatDelay = 0.35, kRepeatRate = 0.06; // 押し続けたときの繰り返し

// "{:.2f} px" の、数だけの部分 ("{:.2f}")
std::string_view NumberPart(std::string_view format) {
	const std::size_t from = format.find('{'), to = format.find('}', from);
	return from == std::string_view::npos || to == std::string_view::npos ? std::string_view("{}") : format.substr(from, to - from + 1);
}

template<class T>
std::string Print(std::string_view format, T value) { return std::vformat(format, std::make_format_args(value)); }

// 見せる桁に丸めた値
template<class T>
T Rounded(std::string_view format, T value) {
	const std::string text = Print(NumberPart(format), value);
	T result = value;
	std::from_chars(text.data(), text.data() + text.size(), result);
	return result;
}

} // namespace

// ---------------------------------------------------------------------------
// 当たり判定
// ---------------------------------------------------------------------------
bool State::Item(const Rect& rect, Id id) {
	next = {};
	last = {};
	last.id = id;
	last.rect = rect;
	last.window = window;
	last.disabled = IsDisabled();
	const bool visible = rect.Overlaps(window->clip);
	last.over = visible && io.MouseValid() && hovered == window && rect.Clipped(window->clip).Contains(io.mouse) && !Blocked(*window);
	return visible;
}

bool State::Over(const Rect& rect, Id id) {
	if (!io.MouseValid() || hovered != window || !rect.Clipped(window->clip).Contains(io.mouse) || Blocked(*window)) { return false; }
	if ((active.id != 0 && active.id != id) || (hoveredId != 0 && hoveredId != id)) { return false; }
	hoveredId = id; // (使えない部品でも、後ろのものには渡さない)
	return !IsDisabled();
}

void State::Activate(Id id, int button) {
	active = {};
	active.id = id;
	active.window = window;
	active.button = button;
	active.alive = true;
	active.frame = frame;
}

void State::MarkEdited(Id id) {
	if (active.id == id) { active.edited = true; }
	if (activeBefore.id == id) { activeBefore.edited = true; }
}

bool State::Press(const Rect& rect, Id id, bool& over, bool& held, int flags) {
	over = Over(rect, id);
	held = false;
	bool pressed = false;
	if (over && active.id == 0) {
		for (int i = 0; i < kMouseButtons; ++i) {
			if ((flags & (1 << i)) == 0 || !buttons[(std::size_t)i].clicked) { continue; }
			Activate(id, i);
			active.repeatAt = time + kRepeatDelay;
			pressed = (flags & (PressOnDown | PressRepeat)) != 0 || ((flags & PressOnDouble) != 0 && buttons[(std::size_t)i].doubleClicked);
			break;
		}
	}
	if (active.id != id) { return pressed; }
	active.alive = true;
	if (active.button < 0) { return pressed; }
	if (IsDisabled()) {
		Deactivate();
		return false;
	}
	if (buttons[(std::size_t)active.button].down) {
		held = true;
		if ((flags & PressRepeat) != 0 && over && time >= active.repeatAt) {
			active.repeatAt = time + kRepeatRate;
			pressed = true;
		}
		return pressed;
	}
	if (over && (flags & (PressOnDown | PressRepeat | PressOnDouble)) == 0) { pressed = true; }
	Deactivate();
	return pressed;
}

// ---------------------------------------------------------------------------
// 見た目
// ---------------------------------------------------------------------------
PartElement& State::Part(std::string_view look, const Rect& rect, Id key, int part, unsigned looks, std::optional<ColorA> fill) {
	Window& w = *window;
	if (key == 0) { key = Mix(Mix(w.ids.back(), w.anchor), (Id)++w.parts); }
	else {
		if (w.anchor != key) {
			w.anchor = key;
			w.parts = 0;
		}
		key = Mix(key, 0x20000000u + (Id)part);
	}
	Rect shown = rect;
	if (w.cell) { // (表の枠から、隣にはみ出さない)
		shown.min.x = std::clamp(rect.min.x, w.clip.min.x, w.clip.max.x);
		shown.max.x = std::clamp(rect.max.x, shown.min.x, (std::max)(w.clip.max.x, shown.min.x));
	}
	PartElement& element = w.layer->Part(key, look, shown);
	element.SetLooks(looks | (IsDisabled() ? PartElement::Disabled : 0u));
	element.SetFill(fill);
	if (w.cell) { element.SetTextClip(w.clip); }
	if (!textColors.empty()) { element.SetTextColor(textColors.back()); }
	w.canvas = nullptr;
	return element;
}

PartElement& State::Label(std::string_view text, Vec2 at, Id key, int part, std::string_view look, unsigned looks) {
	PartElement& element = Part(look, { at, { at.x + TextWidth(text), at.y + CurrentSize() } }, key, part, looks);
	element.SetText(text, at);
	return element;
}

// ---------------------------------------------------------------------------
// 文字
// ---------------------------------------------------------------------------
void State::PlainText(std::string_view text, std::string_view look, std::optional<ColorA> color) {
	const Layout& l = window->layout;
	const Vec2 at(l.cursor.x, l.cursor.y + l.baseline);
	const float line = CurrentSize();
	// (前後の、見えない行は作らない)
	std::vector<std::string_view> lines;
	if (l.wrap >= 0) { lines = Wrap(text, (l.wrap > 0 ? l.wrap : l.right) - at.x); }
	else {
		for (std::size_t start = 0;;) {
			const std::size_t end = text.find('\n', start);
			lines.push_back(text.substr(start, end == std::string_view::npos ? end : end - start));
			if (end == std::string_view::npos) { break; }
			start = end + 1;
		}
	}
	float width = 0;
	for (const std::string_view part : lines) { width = (std::max)(width, TextWidth(part)); }
	const float step = LineStepOf(line); // (何行もある文は、行の間を少し空ける)
	const Vec2 size(std::ceil(width), line + step * (float)(lines.size() - 1));
	Advance(size, 0);
	if (!Item({ at, at + size }, 0)) { return; }
	for (std::size_t i = 0; i < lines.size(); ++i) {
		const Vec2 place(at.x, at.y + step * (float)i);
		if (lines[i].empty() || place.y + line * 1.5f < window->clip.min.y || place.y > window->clip.max.y) { continue; }
		PartElement& element = Label(lines[i], place, 0, 0, look);
		if (color) { element.SetTextColor(*color); }
	}
}

void Gui::Text(std::string_view text) { state_->PlainText(text, "text", std::nullopt); }
void Gui::TextDisabled(std::string_view text) { state_->PlainText(text, "text dim", std::nullopt); }
void Gui::TextColored(ColorA color, std::string_view text) { state_->PlainText(text, "text", color); }
void Gui::TextWrapped(std::string_view text) {
	PushWrap(0);
	Text(text);
	PopWrap();
}

void Gui::Separator() {
	State& s = *state_;
	const Layout& l = s.window->layout;
	const Rect rect(l.cursor.x, l.cursor.y, l.right, l.cursor.y + 1);
	s.Advance({ 0, 1 });
	if (!s.Item(rect, 0) && !s.window->fitX) { return; }
	s.Late(*s.window, s.window->stretch, s.Part("separator", rect), rect);
}

void Gui::SeparatorText(std::string_view text) {
	State& s = *state_;
	const Layout& l = s.window->layout;
	const std::string_view shown = State::Shown(text);
	const float height = s.baseSize + 6, width = s.TextWidth(shown);
	const Vec2 at = l.cursor;
	const Rect rect(at.x, at.y, l.right, at.y + height);
	s.Advance({ width + 40, height }, 3);
	if (!s.Item(rect, 0)) { return; }
	const float middle = std::floor(at.y + height / 2);
	s.Part("separator", { at.x, middle, at.x + 14, middle + 1 });
	s.Label(shown, { at.x + 20, at.y + 3 }, 0, 0, "text head");
	const float from = at.x + 26 + width;
	if (from < rect.max.x) {
		const Rect line(from, middle, rect.max.x, middle + 1);
		s.Late(*s.window, s.window->stretch, s.Part("separator", line), line);
	}
}

// ---------------------------------------------------------------------------
// ボタン
// ---------------------------------------------------------------------------
bool State::ButtonOf(std::string_view label, Vec2 size, std::string_view look, bool on, bool compact, int flags) {
	const Id id = IdOf(label);
	const std::string_view text = Shown(label);
	const float width = TextWidth(text), padX = metrics.framePadding.x, padY = compact ? 2 : metrics.framePadding.y;
	const Layout& l = window->layout;
	Vec2 at = l.cursor;
	if (padY < l.baseline && padY < metrics.framePadding.y) { at.y += l.baseline - padY; } // (小さいボタン: 文字の高さをそろえる)
	size = ItemSize(size, { std::ceil(width) + padX * 2, baseSize + padY * 2 });
	const Rect rect(at, at + size);
	Advance(size, padY);
	if (!Item(rect, id)) { return false; }
	bool over = false, held = false;
	const bool pressed = Press(rect, id, over, held, flags);
	PartElement& element = Part(look, rect, id, 0, Looks(over, held, on));
	const std::string shown = Fit(text, size.x - 2);
	element.SetText(shown, { rect.min.x + (std::max)((size.x - TextWidth(shown)) / 2, 1.f), rect.min.y + (size.y - baseSize) / 2 });
	return pressed;
}

bool Gui::Button(std::string_view label, Vec2 size) { return state_->ButtonOf(label, size, "button"); }
bool Gui::SmallButton(std::string_view label) { return state_->ButtonOf(label, {}, "button", false, true); }
bool Gui::StrongButton(std::string_view label) { return state_->ButtonOf(label, {}, "button strong"); }
bool Gui::ToggleButton(std::string_view label, bool on, bool compact) { return state_->ButtonOf(label, {}, "button", on, compact); }
bool Gui::RepeatButton(std::string_view label, Vec2 size) { return state_->ButtonOf(label, size, "button", false, false, ButtonLeft | State::PressRepeat); }

bool Gui::InvisibleButton(std::string_view label, Vec2 size, int flags) {
	State& s = *state_;
	const Id id = s.IdOf(label);
	const Vec2 at = s.window->layout.cursor;
	size = s.ItemSize(size, { 1, 1 });
	const Rect rect(at, at + size);
	s.Advance(size);
	if (!s.Item(rect, id) && s.active.id != id) { return false; }
	bool over = false, held = false;
	return s.Press(rect, id, over, held, flags);
}

// 四角・丸の印と、その右の名前
bool State::CheckOf(std::string_view label, std::string_view look, bool on) {
	const Id id = IdOf(label);
	const std::string_view text = Shown(label);
	const float height = FrameHeight(), width = std::ceil(TextWidth(text));
	const Vec2 at = window->layout.cursor;
	const Vec2 size(height + (text.empty() ? 0 : kInner + width), height);
	const Rect rect(at, at + size);
	Advance(size, metrics.framePadding.y);
	if (!Item(rect, id)) { return false; }
	bool over = false, held = false;
	const bool pressed = Press(rect, id, over, held);
	const float inset = std::floor(metrics.framePadding.y / 2);
	Part(look, Rect(at.x, at.y, at.x + height, at.y + height).Grown(-inset), id, 0, Looks(over, held, on));
	if (!text.empty()) { Label(text, { at.x + height + kInner, at.y + metrics.framePadding.y }, id, 1); }
	return pressed;
}

bool Gui::Checkbox(std::string_view label, bool* value, bool mixed) {
	State& s = *state_;
	const Id id = s.IdOf(label);
	if (!s.CheckOf(label, mixed ? "check mixed" : "check", *value || mixed)) { return false; }
	*value = mixed || !*value; // (値が混ざっているときは、押すと全部入れる)
	s.MarkEdited(id);
	return true;
}

bool Gui::RadioButton(std::string_view label, bool on) { return state_->CheckOf(label, "radio", on); }

void Gui::Picture(const tmg::Texture& texture, Vec2 size) {
	const Vec2 at = CursorPos();
	state_->Advance(size);
	if (state_->Item({ at, at + size }, 0)) { Draw().Picture(texture, at, at + size); }
}

// ---------------------------------------------------------------------------
// 選ぶ行・木
// ---------------------------------------------------------------------------
bool Gui::Selectable(std::string_view label, bool selected, int flags, Vec2 size) {
	State& s = *state_;
	Window& w = *s.window;
	const Id id = s.IdOf(label);
	const std::string_view text = State::Shown(label);
	const Vec2 textSize = s.TextSize(text);
	const Vec2 at(w.layout.cursor.x, w.layout.cursor.y + w.layout.baseline);
	const bool full = size.x == 0;
	const bool all = (flags & SelectAllColumns) != 0 && !s.tableStack.empty();
	size = s.ItemSize(size, { (std::max)(textSize.x, w.layout.right - at.x), textSize.y });
	s.Advance({ full ? textSize.x : size.x, size.y }, 0);
	// (行と行の間に、押せない隙間を残さない)
	const Vec2 half(std::floor(s.metrics.itemSpacing.x / 2), std::floor(s.metrics.itemSpacing.y / 2));
	Rect rect(at.x - (all ? 0 : half.x), at.y - half.y, at.x + size.x + (all ? 0 : half.x), at.y + size.y + s.metrics.itemSpacing.y - half.y);
	const Rect clip = w.clip;
	const bool cell = w.cell;
	if (all) {
		const TableState& t = *s.tableStack.back();
		rect.min.x = t.left;
		rect.max.x = t.right;
		w.clip.min.x = t.left; // (この行だけ、枠の外まで)
		w.clip.max.x = t.right;
		w.cell = false;
	}
	bool pressed = false;
	const bool visible = s.Item(rect, id);
	if (visible || w.fitX) {
		bool over = false, held = false;
		pressed = s.Press(rect, id, over, held);
		PartElement& row = s.Part("row", rect, id, 0, State::Looks(over, held, selected));
		if (full) { s.Late(w, w.stretch, row, rect); }
	}
	w.clip = clip;
	w.cell = cell;
	if (visible && !text.empty()) { s.Label(text, at, id, 1); }
	if (pressed && (flags & SelectKeepPopup) == 0 && s.popupDepth > 0 && !s.popups[s.popupDepth - 1].modal) { ClosePopup(); }
	return pressed;
}

// 開いているか (初めは byDefault。NextItemOpen があればそれ)。toggle: 入れ替える
bool State::ToggleOpen(Id id, bool byDefault, bool toggle) {
	const auto found = window->opened.find(id);
	bool open = found != window->opened.end() ? found->second : byDefault;
	if (toggle) { open = !open; }
	if (toggle || found == window->opened.end()) { window->opened[id] = open; }
	return open;
}

void Gui::NextItemOpen(bool open, When when) {
	state_->next.open = open;
	state_->next.openWhen = when;
}

bool Gui::CollapsingHeader(std::string_view label, bool open) {
	State& s = *state_;
	Window& w = *s.window;
	const Id id = s.IdOf(label);
	if (s.next.open && (s.next.openWhen == When::Always || !w.opened.contains(id))) { w.opened[id] = *s.next.open; }
	const Vec2 at = w.layout.cursor;
	const float height = s.FrameHeight();
	const Rect rect(at.x, at.y, w.layout.right, at.y + height);
	s.Advance({ s.TextWidth(State::Shown(label)) + height + s.metrics.framePadding.x, height }, s.metrics.framePadding.y);
	if (!s.Item(rect, id)) { return s.ToggleOpen(id, open, false); }
	bool over = false, held = false;
	const bool now = s.ToggleOpen(id, open, s.Press(rect, id, over, held));
	const unsigned looks = State::Looks(over, held, now);
	PartElement& bar = s.Part("header", rect, id, 0, looks);
	s.Part("arrow", { at.x + 2, at.y, at.x + 2 + height, at.y + height }, id, 1, looks);
	bar.SetText(s.Fit(State::Shown(label), rect.Width() - height - s.metrics.framePadding.x), { at.x + height + 2, at.y + s.metrics.framePadding.y });
	return now;
}

bool Gui::TreeNode(std::string_view label, int flags) {
	State& s = *state_;
	Window& w = *s.window;
	const Id id = s.IdOf(label);
	const std::string_view text = State::Shown(label);
	const bool leaf = (flags & TreeLeaf) != 0;
	if (s.next.open && (s.next.openWhen == When::Always || !w.opened.contains(id))) { w.opened[id] = *s.next.open; }
	const float padY = (std::min)(w.layout.baseline, s.metrics.framePadding.y);
	const float height = (std::max)((std::min)(w.layout.lineHeight, s.FrameHeight()), s.baseSize + padY * 2), arrow = s.baseSize;
	const Vec2 at = w.layout.cursor;
	const Vec2 half(std::floor(s.metrics.itemSpacing.x / 2), std::floor(s.metrics.itemSpacing.y / 2));
	const Rect rect(at.x, at.y - half.y, w.layout.right, at.y + height + s.metrics.itemSpacing.y - half.y);
	s.Advance({ arrow + kInner * 2 + s.TextWidth(text), height }, padY);
	const bool visible = s.Item(rect, id);
	bool open = s.ToggleOpen(id, (flags & TreeOpen) != 0, false);
	if (visible) {
		bool over = false, held = false;
		const bool pressed = s.Press(rect, id, over, held);
		const bool byArrow = (flags & TreeOpenByArrow) != 0;
		const bool onArrow = s.io.mouse.x < at.x + arrow + kInner;
		const bool twice = byArrow && (flags & TreeOpenByDouble) != 0 && over && !onArrow && s.buttons[MouseLeft].doubleClicked;
		if (!leaf && ((pressed && (!byArrow || onArrow)) || twice)) { open = s.ToggleOpen(id, open, true); }
		s.Part("row", rect, id, 0, State::Looks(over, held, (flags & TreeSelected) != 0));
		if (!leaf) { s.Part("arrow", { at.x, at.y, at.x + arrow, at.y + height }, id, 1, State::Looks(over, held, open)); }
		s.Label(text, { at.x + arrow + kInner, at.y + padY + (height - padY * 2 - s.baseSize) / 2 }, id, 2);
	}
	if (leaf) { open = true; }
	if (open && (flags & TreeNoPush) == 0) {
		Indent();
		w.ids.push_back(id);
	}
	return open;
}

void Gui::TreePop() {
	Unindent();
	PopID();
}

// ---------------------------------------------------------------------------
// つまみを動かす欄
// ---------------------------------------------------------------------------
// 部品の右の名前
void State::FieldLabel(std::string_view label, const Rect& rect) {
	const std::string_view text = Shown(label);
	if (!text.empty()) { Label(text, { rect.max.x + kInner, rect.min.y + metrics.framePadding.y }, last.id, 30); }
}

bool State::Slide(std::string_view label, Id id, float& ratio, const std::function<std::string()>& text) {
	const float width = ItemWidth(), name = std::ceil(TextWidth(Shown(label)));
	const Vec2 at = window->layout.cursor;
	const Rect rect(at.x, at.y, at.x + width, at.y + FrameHeight());
	Advance({ width + (name > 0 ? name + kInner : 0), rect.Height() }, metrics.framePadding.y);
	if (!Item(rect, id)) { return false; }
	bool over = false, held = false, changed = false;
	Press(rect, id, over, held);
	if (over && (buttons[MouseLeft].doubleClicked || (buttons[MouseLeft].clicked && io.ctrl))) { // 数を入力する
		focusField = id;
		Deactivate();
		held = false;
	}
	constexpr float knob = 4;
	const float room = (std::max)(width - knob - 2, 1.f);
	if (held) {
		const float at01 = std::clamp((io.mouse.x - rect.min.x - 1 - knob / 2) / room, 0.f, 1.f);
		changed = at01 != ratio;
		ratio = at01;
		if (changed) { MarkEdited(id); }
	}
	const unsigned looks = Looks(over, held);
	Part("slider", rect, id, 0, looks);
	const float x = std::round(rect.min.x + 1 + std::clamp(ratio, 0.f, 1.f) * room);
	Part("fill", { rect.min.x + 1, rect.min.y + 1, x + knob / 2, rect.max.y - 1 }, id, 1, looks);
	Part("knob", { x, rect.min.y + 1, x + knob, rect.max.y - 1 }, id, 3, looks);
	const std::string shown = text();
	Label(shown, { rect.min.x + (width - TextWidth(shown)) / 2, rect.min.y + metrics.framePadding.y }, id, 2);
	FieldLabel(label, rect);
	return changed;
}

bool Gui::SliderFloat(std::string_view label, float* value, float min, float max, std::string_view format, int flags) {
	State& s = *state_;
	// 対数: 0 をまたがない範囲だけ (この編集画面では、いつも正の範囲)
	const bool log = (flags & SliderLog) != 0 && min > 0 && max > min;
	auto toRatio = [&](float v) { return max <= min ? 0.f : log ? std::log((std::max)(v, min) / min) / std::log(max / min) : (v - min) / (max - min); };
	auto toValue = [&](float r) { return log ? min * std::pow(max / min, r) : min + (max - min) * r; };
	const Id id = s.IdOf(label);
	const float before = *value;
	if (s.edit.id == id || s.focusField == id) { // (数を入力している)
		InputFloat(label, value, 0, 0, format);
		*value = std::clamp(*value, min, max);
		return *value != before;
	}
	float ratio = toRatio(*value);
	if (s.Slide(label, id, ratio, [&] { return Print(format, *value); })) { *value = Rounded(format, toValue(ratio)); }
	return *value != before;
}

bool Gui::SliderInt(std::string_view label, int* value, int min, int max, std::string_view format, int flags) {
	State& s = *state_;
	const bool log = (flags & SliderLog) != 0 && min > 0 && max > min;
	const float low = (float)min, range = (float)(max - min);
	auto toRatio = [&](int v) { return max <= min ? 0.f : log ? std::log((float)(std::max)(v, min) / low) / std::log((float)max / low) : (float)(v - min) / range; };
	auto toValue = [&](float r) { return (int)std::lround(log ? low * std::pow((float)max / low, r) : low + range * r); };
	const Id id = s.IdOf(label);
	const int before = *value;
	if (s.edit.id == id || s.focusField == id) {
		InputInt(label, value, 0);
		*value = std::clamp(*value, min, max);
		return *value != before;
	}
	float ratio = toRatio(*value);
	if (s.Slide(label, id, ratio, [&] { return Print(format, *value); })) { *value = toValue(ratio); }
	return *value != before;
}

// ---------------------------------------------------------------------------
// 直前の部品
// ---------------------------------------------------------------------------
bool Gui::IsItemHovered(int flags) const {
	State& s = *state_;
	const LastItem& item = s.last;
	if (!item.over || (s.active.id != 0 && !item.Owns(s.active.id)) || (item.disabled && (flags & HoverDisabled) == 0)) { return false; }
	if ((flags & HoverDelay) == 0) { return true; }
	const Id key = item.id != 0 ? item.id : State::Mix((Id)item.rect.min.x, State::Mix((Id)item.rect.min.y, item.window->id));
	if (s.tipId != key) {
		s.tipSince = s.time - s.tipShown < kTipShare ? -10 : s.time;
		s.tipId = key;
	}
	s.tipFrame = s.frame;
	if (s.time - s.tipSince < kTipDelay) { return false; }
	s.tipShown = s.time;
	return true;
}

bool Gui::IsItemActive() const { return state_->last.Owns(state_->active.id); }
bool Gui::IsItemActivated() const { return state_->last.Owns(state_->active.id) && !state_->last.Owns(state_->activeBefore.id); }
bool Gui::IsItemDeactivated() const { return state_->last.Owns(state_->activeBefore.id) && !state_->last.Owns(state_->active.id); }
bool Gui::IsItemDeactivatedAfterEdit() const { return IsItemDeactivated() && state_->activeBefore.edited; }
bool Gui::IsItemClicked(int button) const { return IsMouseClicked(button) && IsItemHovered(); }
bool Gui::IsItemFocused() const {
	const State& s = *state_;
	return s.last.Owns(s.edit.id) || (s.editEndedFrame == s.frame && s.last.Owns(s.editEnded));
}
bool Gui::IsAnyItemHovered() const { return state_->hoveredId != 0 || state_->hoveredBefore != 0; }
bool Gui::IsAnyItemActive() const { return state_->active.id != 0; }
Rect Gui::ItemRect() const { return state_->last.rect; }

void Gui::ItemTooltip(std::string_view text) {
	if (!text.empty() && IsItemHovered(HoverDelay | HoverDisabled)) { SetTooltip(text); }
}

} // namespace tmg::gui
