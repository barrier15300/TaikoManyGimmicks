// 譜面エディターの画面の部品: ポップアップ・メニュー・コンボ・持って移す
#include "Gui/GuiInternal.h"

#include <algorithm>
#include <cmath>

namespace tmg::gui {

namespace {

constexpr float kInner = 4;
constexpr double kSubOpen = 0.12, kSubClose = 0.3; // 中のメニューを、マウスを乗せて開く・ほかの項目に移って閉じるまでの秒
constexpr float kDragStart = 6; // 持ったとみなす動き (px)

} // namespace

// ---------------------------------------------------------------------------
// ポップアップ
// ---------------------------------------------------------------------------
bool State::InPopup(const Window& target, std::size_t depth) const { return popups[depth].window != nullptr && Within(&target, *popups[depth].window); }

bool State::Blocked(const Window& target) const {
	for (std::size_t i = popups.size(); i-- > 0;) {
		if (popups[i].window == nullptr) { continue; } // (開いたばかりで、まだ出ていない)
		if (InPopup(target, i)) { return false; }
		if (!popups[i].menu) { return true; }
		if (i == 0) { return target.root->key != "#menubar"; } // (メニューを開いている間も、隣のメニューには移れる)
	}
	return false;
}

bool State::PopupOpenId(Id id) const { return popups.size() > popupDepth && popups[popupDepth].id == id; }

void State::OpenPopupId(Id id, const Rect& beside, bool below, bool menu) {
	ClosePopupsFrom(popupDepth);
	PopupEntry entry;
	entry.id = id;
	entry.restore = focused;
	entry.frame = entry.seen = frame;
	entry.beside = beside;
	entry.below = below;
	entry.menu = menu;
	popups.push_back(entry);
}

void State::ClosePopupsFrom(std::size_t depth) {
	if (depth >= popups.size()) { return; }
	Window* back = popups[depth].restore;
	bool inside = focused == nullptr;
	for (std::size_t i = depth; i < popups.size() && !inside; ++i) { inside = InPopup(*focused, i); }
	popups.resize(depth);
	if (inside) { focused = back != nullptr && back->frame >= frame - 1 ? back : nullptr; }
}

// フレームの初めに: 書かれなくなったもの・外を押したものを閉じる
void State::CloseStalePopups() {
	for (std::size_t i = 0; i < popups.size(); ++i) {
		if (popups[i].seen < frame - 1) {
			ClosePopupsFrom(i);
			break;
		}
	}
	if (popups.empty()) { return; }
	std::size_t keep = 0;
	for (std::size_t i = 0; i < popups.size(); ++i) {
		if (popups[i].modal || popups[i].window == nullptr) { keep = i + 1; } // (答えるまで閉じないもの)
	}
	const std::size_t pinned = keep;
	for (std::size_t i = 0; i < popups.size(); ++i) {
		if (hovered != nullptr && InPopup(*hovered, i)) { keep = (std::max)(keep, i + 1); }
	}
	const bool clicked = std::any_of(buttons.begin(), buttons.end(), [](const Button& b) { return b.clicked; });
	if (clicked && keep < popups.size()) {
		ClosePopupsFrom(keep);
		for (Button& b : buttons) { b.clicked = b.doubleClicked = false; } // (閉じるために押したものは、後ろの部品に渡さない)
	}
	else if (Pressed(Key::Escape) && edit.id == 0 && pinned < popups.size()) {
		ClosePopupsFrom(popups.size() - 1);
		keys[(std::size_t)Key::Escape].eaten = true;
	}
}

Vec2 State::PlaceBeside(Vec2 size, const Rect& from, bool below) const {
	Vec2 pos = below ? Vec2(from.min.x, from.max.y) : Vec2(from.max.x, from.min.y);
	if (below) {
		if (pos.y + size.y > io.display.y - 2 && from.min.y - size.y >= 0) { pos.y = from.min.y - size.y; }
	}
	else if (pos.x + size.x > io.display.x - 2 && from.min.x - size.x >= 0) { pos.x = from.min.x - size.x; }
	return { (std::max)((std::min)(pos.x, io.display.x - 2 - size.x), 0.f), (std::max)((std::min)(pos.y, io.display.y - 2 - size.y), 0.f) };
}

bool State::BeginPopupId(Id id, Window::Kind kind, std::string_view name, bool* open, int flags) {
	const NextWindow given = std::exchange(nextWindow, {});
	if (!PopupOpenId(id)) { return false; }
	Window& w = WindowOf(Mix(id, 0x504F50u), name);
	PopupEntry& entry = popups[popupDepth];
	entry.window = &w;
	entry.seen = frame;
	entry.modal = kind == Window::Kind::Modal;
	w.title = Shown(name);
	Enter(w, kind, flags);
	w.outerClip = { { 0, 0 }, io.display };
	w.restore = entry.restore;
	w.beside = entry.beside;
	w.below = entry.below;
	w.order = kPopupOrder + (int)popupDepth * 4;
	const bool appearing = w.appeared == frame;
	w.fitX = (flags & WindowAutoSize) != 0 || (given.size && given.size->x == 0);
	w.fitY = (flags & WindowAutoSize) != 0 || (given.size && given.size->y == 0);
	w.min = given.min.value_or(Vec2(24, 16));
	w.max = given.max.value_or(io.display);
	if (appearing || entry.frame == frame) {
		const Vec2 size = given.size && !w.fitX && !w.fitY ? Vec2((std::min)(given.size->x, io.display.x), (std::min)(given.size->y, io.display.y)) : Vec2((std::max)(w.min.x, baseSize * 14), baseSize * 6);
		const Vec2 pos = kind == Window::Kind::Modal ? (io.display - size) * 0.5f : PlaceBeside(size, w.beside, w.below);
		w.rect = { { std::floor(pos.x), std::floor(pos.y) }, { std::floor(pos.x + size.x), std::floor(pos.y + size.y) } };
		w.contentSize = {};
		w.scrollMax = {};
		Focus(&w);
	}
	if (entry.modal) { // 後ろを暗くする
		windowsLayer.Part(Mix(w.id, 1), "backdrop", { { 0, 0 }, io.display }).SetOrder(w.order);
	}
	OpenBox(w, windowsLayer, entry.modal ? "window" : "popup");
	w.view = w.rect.Grown(-1);
	titleWidth = 0;
	if (entry.modal) { TitleBar(w, open); }
	StartContent(w, entry.modal ? Vec2(12, 10) : Vec2(8, 6));
	w.box->SetOrder(w.order + 1);
	w.layout.max.x = (std::max)(w.layout.max.x, w.layout.start.x + titleWidth - w.padding.x * 2);
	++popupDepth;
	if (open != nullptr && !*open) { ClosePopupsFrom(popupDepth - 1); }
	return true;
}

void Gui::EndPopup() {
	State& s = *state_;
	s.FinishContent(*s.window);
	s.Leave();
	--s.popupDepth;
}

void Gui::OpenPopup(std::string_view id) {
	const Vec2 at = state_->io.MouseValid() ? state_->io.mouse : state_->window != nullptr ? state_->window->layout.cursor : state_->io.display * 0.5f;
	state_->OpenPopupId(state_->IdOf(id), { at, at }, true, false);
}

bool Gui::BeginPopup(std::string_view id) {
	return state_->BeginPopupId(state_->IdOf(id), Window::Kind::Popup, id, nullptr, WindowNoTitle | WindowAutoSize);
}

bool Gui::BeginModal(std::string_view title, bool* open, int flags) {
	return state_->BeginPopupId(state_->IdOf(title), Window::Kind::Modal, title, open, flags);
}

bool Gui::BeginContextItem(std::string_view id) {
	State& s = *state_;
	const Id key = id.empty() ? State::Mix(s.last.id, 0x43545854u) : s.IdOf(id);
	if (IsMouseReleased(MouseRight) && IsItemHovered()) { s.OpenPopupId(key, { s.io.mouse, s.io.mouse }, true, false); }
	return s.BeginPopupId(key, Window::Kind::Popup, "#context", nullptr, WindowNoTitle | WindowAutoSize);
}

bool Gui::BeginContextWindow(std::string_view id, bool overItems) {
	State& s = *state_;
	const Id key = s.IdOf(id);
	if (IsMouseReleased(MouseRight) && IsWindowHovered() && (overItems || !IsAnyItemHovered())) { s.OpenPopupId(key, { s.io.mouse, s.io.mouse }, true, false); }
	return s.BeginPopupId(key, Window::Kind::Popup, "#context", nullptr, WindowNoTitle | WindowAutoSize);
}

void Gui::ClosePopup() {
	State& s = *state_;
	if (s.popupDepth == 0) { return; }
	std::size_t depth = s.popupDepth - 1;
	while (depth > 0 && depth < s.popups.size() && s.popups[depth].menu && !s.popups[depth - 1].modal) { --depth; } // (メニューは、開いた元まで閉じる)
	s.ClosePopupsFrom(depth);
}

bool Gui::IsPopupOpen(std::string_view id) const { return state_->PopupOpenId(state_->IdOf(id)); }
bool Gui::IsAnyPopupOpen() const { return !state_->popups.empty(); }

// ---------------------------------------------------------------------------
// メニュー
// ---------------------------------------------------------------------------
bool Gui::BeginMainMenuBar() {
	State& s = *state_;
	Window& w = s.WindowOf(State::HashOf("#menubar", 0), "#menubar");
	const float height = s.baseSize + 8;
	s.Enter(w, Window::Kind::Bar, WindowNoDecoration | WindowNoFocusOnAppear);
	w.outerClip = { { 0, 0 }, s.io.display };
	w.rect = { 0, 0, s.io.display.x, height };
	w.order = 4;
	s.work.min.y += height;
	s.OpenBox(w, s.windowsLayer, "menubar");
	w.view = w.rect;
	s.StartContent(w, { 4, 0 });
	w.box->SetOrder(w.order);
	s.menuBar = true;
	return true;
}

void Gui::EndMainMenuBar() {
	state_->menuBar = false;
	End();
}

bool Gui::BeginBottomBar(std::string_view id, float height) {
	State& s = *state_;
	Window& w = s.WindowOf(State::HashOf(id, 0), id);
	s.Enter(w, Window::Kind::Bar, WindowNoDecoration | WindowNoFocusOnAppear);
	w.outerClip = { { 0, 0 }, s.io.display };
	s.work.max.y -= height;
	w.rect = { 0, s.work.max.y, s.io.display.x, s.work.max.y + height };
	w.order = 4;
	s.OpenBox(w, s.windowsLayer, "statusbar");
	w.view = w.rect;
	s.StartContent(w, { 8, std::floor((height - s.baseSize) / 2) });
	w.box->SetOrder(w.order);
	return true;
}

void Gui::EndBottomBar() { End(); }

// メニューの 1 行 (印・名前・ショートカットか、中のメニューの矢印)。押したら true
bool State::MenuRow(std::string_view label, std::string_view shortcut, bool on, bool sub, bool enabled, bool& hoveredRow) {
	Window& w = *window;
	const Id id = IdOf(label);
	const std::string_view text = Shown(label);
	const float mark = baseSize + 6, height = baseSize + 8, keys = shortcut.empty() ? 0 : TextWidth(shortcut) + 28;
	const Vec2 at = w.layout.cursor;
	const Rect rect(w.view.min.x, at.y, w.view.max.x, at.y + height);
	Advance({ std::ceil(mark - w.padding.x + TextWidth(text) + keys + (sub ? mark : 4)), height }, 4);
	w.layout.cursor.y -= metrics.itemSpacing.y; // (行の間を空けない)
	disabled.push_back(IsDisabled() || !enabled);
	Item(rect, id);
	bool over = false, held = false;
	const bool pressed = Press(rect, id, over, held);
	hoveredRow = over;
	const bool opened = sub && PopupOpenId(id);
	const unsigned looks = Looks(over || opened, held, on);
	PartElement& row = Part("menu-row", rect, id, 0, looks);
	row.SetText(text, { rect.min.x + mark, at.y + 4 });
	if (w.fitX) { w.stretch.push_back({ &row, { 0, rect.min.y - w.view.min.y, 0, rect.max.y - w.view.min.y }, false }); }
	if (on) { Part("menu-check", { rect.min.x + 4, at.y + 4, rect.min.x + 4 + baseSize, at.y + 4 + baseSize }, id, 1, looks); }
	if (!shortcut.empty()) {
		const float width = std::ceil(TextWidth(shortcut));
		const Rect place(rect.max.x - 8 - width, at.y + 4, rect.max.x - 8, at.y + 4 + baseSize);
		PartElement& keysPart = Part("text dim", place, id, 2, looks);
		keysPart.SetText(shortcut, place.min);
		Late(w, w.flushRight, keysPart, place);
	}
	if (sub) {
		const Rect place(rect.max.x - 4 - baseSize, at.y + 4, rect.max.x - 4, at.y + 4 + baseSize);
		Late(w, w.flushRight, Part("menu-arrow", place, id, 3, looks), place);
	}
	disabled.pop_back();
	if (over && menuHover != id) {
		menuHover = id;
		menuSince = time;
	}
	// 開いている中のメニューと別の項目に移ったら、少し待ってから閉じる (斜めに動かして中のメニューへ行けるように)
	if (over && !opened && popups.size() > popupDepth && popups[popupDepth].menu && time - menuSince > kSubClose) { ClosePopupsFrom(popupDepth); }
	return pressed;
}

bool Gui::BeginMenu(std::string_view label, bool enabled) {
	State& s = *state_;
	Window& w = *s.window;
	const Id id = s.IdOf(label);
	if (s.menuBar) {
		const std::string_view text = State::Shown(label);
		const Vec2 at(w.layout.cursor.x, w.rect.min.y);
		const Rect rect(at.x, at.y, at.x + std::ceil(s.TextWidth(text)) + 20, w.rect.max.y);
		s.Advance({ rect.Width(), rect.Height() });
		SameLine(0, 0);
		s.disabled.push_back(s.IsDisabled() || !enabled);
		s.Item(rect, id);
		bool over = false, held = false;
		const bool pressed = s.Press(rect, id, over, held, ButtonLeft | State::PressOnDown);
		// (どれかのメニューを開いている間は、マウスを乗せるだけで移る)
		if (pressed || (over && !s.PopupOpenId(id) && s.popups.size() > s.popupDepth && s.popups[s.popupDepth].menu)) { s.OpenPopupId(id, rect, true, true); }
		PartElement& title = s.Part("menu-title", rect, id, 0, State::Looks(over, false, s.PopupOpenId(id)));
		title.SetText(text, { rect.min.x + 10, at.y + 4 });
		s.disabled.pop_back();
		s.menuBar = false; // (中は、縦に並ぶメニュー)
		if (s.BeginPopupId(id, Window::Kind::Popup, label, nullptr, WindowNoTitle | WindowAutoSize)) { return true; }
		s.menuBar = true;
		return false;
	}
	bool over = false;
	const bool pressed = s.MenuRow(label, "", false, true, enabled, over);
	const Rect rect = s.last.rect;
	if (!s.PopupOpenId(id) && (pressed || (over && s.time - s.menuSince > kSubOpen))) { s.OpenPopupId(id, rect, false, true); }
	return s.BeginPopupId(id, Window::Kind::Popup, label, nullptr, WindowNoTitle | WindowAutoSize);
}

void Gui::EndMenu() {
	EndPopup();
	if (state_->window->kind == Window::Kind::Bar) { state_->menuBar = true; }
}

bool Gui::MenuItem(std::string_view label, std::string_view shortcut, bool selected, bool enabled) {
	bool over = false;
	if (!state_->MenuRow(label, shortcut, selected, false, enabled, over)) { return false; }
	ClosePopup();
	return true;
}

bool Gui::MenuItem(std::string_view label, std::string_view shortcut, bool* selected, bool enabled) {
	if (!MenuItem(label, shortcut, selected != nullptr && *selected, enabled)) { return false; }
	if (selected != nullptr) { *selected = !*selected; }
	return true;
}

// ---------------------------------------------------------------------------
// コンボ
// ---------------------------------------------------------------------------
bool Gui::BeginCombo(std::string_view label, std::string_view preview) {
	State& s = *state_;
	const Id id = s.IdOf(label), popup = State::Mix(id, 0x434F4Du);
	const float width = s.ItemWidth(), height = s.FrameHeight(), name = std::ceil(s.TextWidth(State::Shown(label)));
	const Vec2 at = s.window->layout.cursor;
	const Rect rect(at.x, at.y, at.x + width, at.y + height);
	s.Advance({ width + (name > 0 ? name + kInner : 0), height }, s.metrics.framePadding.y);
	if (!s.Item(rect, id)) { return false; }
	bool over = false, held = false;
	const bool pressed = s.Press(rect, id, over, held, ButtonLeft | State::PressOnDown);
	if (pressed && !s.PopupOpenId(popup)) { s.OpenPopupId(popup, rect, true, false); }
	const bool open = s.PopupOpenId(popup);
	const unsigned looks = State::Looks(over, held, open);
	const Vec2 pad = s.metrics.framePadding;
	PartElement& box = s.Part("combo", rect, id, 0, looks);
	box.SetText(s.Fit(preview, width - height - pad.x), { rect.min.x + pad.x, rect.min.y + pad.y });
	s.Part("combo-arrow", { rect.max.x - height, rect.min.y, rect.max.x, rect.max.y }, id, 1, looks);
	s.FieldLabel(label, rect);
	if (!open) { return false; }
	NextWindowLimits({ width, 0 }, { (std::max)(width, s.baseSize * 40), s.baseSize * 24 });
	return s.BeginPopupId(popup, Window::Kind::Popup, "#combo", nullptr, WindowNoTitle | WindowAutoSize);
}

void Gui::EndCombo() { EndPopup(); }

bool Gui::Combo(std::string_view label, int* index, std::span<const char* const> items) {
	const bool valid = *index >= 0 && *index < (int)items.size();
	bool changed = false;
	if (BeginCombo(label, valid ? items[(std::size_t)*index] : "")) {
		for (int i = 0; i < (int)items.size(); ++i) {
			PushID(i);
			if (Selectable(items[(std::size_t)i], i == *index) && i != *index) {
				*index = i;
				changed = true;
			}
			if (i == *index && IsWindowAppearing()) { ScrollHere(); }
			PopID();
		}
		EndCombo();
	}
	if (changed) { state_->MarkEdited(state_->last.id); }
	return changed;
}

// ---------------------------------------------------------------------------
// 持って移す
// ---------------------------------------------------------------------------
bool Gui::BeginDragSource() {
	State& s = *state_;
	const Id id = s.last.id;
	if (id == 0) { return false; }
	if (!s.drag.active) {
		const State::Button& button = s.buttons[MouseLeft];
		if (s.active.id != id || !button.down || button.moved < kDragStart) { return false; }
		s.drag = {};
		s.drag.active = true;
		s.drag.source = id;
	}
	if (s.drag.source != id) { return false; }
	BeginTooltip();
	return true;
}

void Gui::SetDragPayload(std::string_view type, std::string_view data) {
	state_->drag.type = type;
	state_->drag.data = data;
}

void Gui::EndDragSource() { EndTooltip(); }

bool Gui::BeginDropTarget() {
	const State& s = *state_;
	return s.drag.active && s.last.over && s.last.id != s.drag.source;
}

const std::string* Gui::AcceptDragPayload(std::string_view type) {
	State& s = *state_;
	if (!s.drag.active || s.drag.type != type) { return nullptr; }
	const LastItem last = s.last;
	s.Part("drop", last.rect, last.id, 40);
	return s.buttons[MouseLeft].released ? &s.drag.data : nullptr;
}

void Gui::EndDropTarget() {}

} // namespace tmg::gui
