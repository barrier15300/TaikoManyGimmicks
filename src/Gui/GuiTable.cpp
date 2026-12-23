// 譜面エディターの画面の部品: タブと表
#include "Gui/GuiInternal.h"

#include <algorithm>
#include <cmath>

namespace tmg::gui {

namespace {

constexpr float kTabPad = 10;    // タブの文字の左右
constexpr float kTabGap = 1;     // タブとタブの間
constexpr float kColumnGrip = 4; // 列の境目を持てる幅 (左右それぞれ)
constexpr float kMinColumn = 24; // 手で変えられる、一番狭い列

} // namespace

// ---------------------------------------------------------------------------
// タブ
// ---------------------------------------------------------------------------
float State::TabWidth(std::string_view text, bool mark) const { return std::ceil(TextWidth(text)) + kTabPad * 2 + (mark ? baseSize : 0); }

// タブ 1 つ (押したときにすぐ選ぶ。真ん中のボタンでも閉じる)
State::TabResult State::TabOf(Id id, const Rect& rect, std::string_view text, bool selected, bool focused, bool closable, bool unsaved) {
	TabResult result;
	Item(rect, id);
	const float size = baseSize, middle = std::floor(rect.Center().y);
	const Rect close(rect.max.x - size - 5, middle - size / 2, rect.max.x - 5, middle + size / 2);
	const Id closeId = Mix(id, 0x436C6F73u);
	last.parts[0] = closeId;
	bool closeOver = false, closeHeld = false;
	if (closable) { result.close = Press(close, closeId, closeOver, closeHeld); }
	result.pressed = Press(rect, id, result.over, result.held, ButtonLeft | PressOnDown);
	const bool over = result.over || closeOver;
	if (closable && over && buttons[MouseMiddle].clicked) { result.close = true; }
	const unsigned focus = focused ? PartElement::Focus : 0u;
	Part("tab", rect, id, 0, Looks(over, result.held, selected) | focus).SetText(text, { rect.min.x + kTabPad, middle - std::floor(baseSize / 2) });
	if (unsaved && !over) { Part("tab-dot", close, id, 1, Looks(false, false, selected) | focus); }
	else if (closable && (selected || over)) { Part("tab-close", close, id, 2, Looks(closeOver, closeHeld, selected) | focus); }
	return result;
}

bool Gui::BeginTabBar(std::string_view id, int flags) {
	State& s = *state_;
	Window& w = *s.window;
	const Id key = s.IdOf(id);
	TabBar& bar = s.tabBars[key];
	const float height = s.FrameHeight();
	const Vec2 at = w.layout.cursor;
	float x = 0;
	for (TabBar::Tab& tab : bar.tabs) {
		tab.x = x;
		x += tab.width + kTabGap;
	}
	bar.bar = { at.x, at.y, w.fitX ? (std::max)(w.layout.right, at.x + x + s.baseSize * 40) : w.layout.right, at.y + height };
	s.Advance({ w.fitX ? x : 0, height });
	bar.window = &w;
	bar.flags = flags;
	bar.frame = s.frame;
	if (bar.wanted != 0) {
		bar.reveal = bar.selected != bar.wanted;
		bar.selected = std::exchange(bar.wanted, 0);
	}
	// 入りきらなければ、ホイールで横に送る。選んだタブは、いつも見える所に
	const float room = bar.bar.Width(), scrollMax = (std::max)(x - room, 0.f);
	if (scrollMax > 0 && s.hovered == &w && bar.bar.Contains(s.io.mouse) && !s.Blocked(w)) { bar.scroll -= std::round((s.io.wheel + s.io.wheelX) * s.baseSize * 5); }
	if (bar.reveal) {
		bar.reveal = false;
		for (const TabBar::Tab& tab : bar.tabs) {
			if (tab.id == bar.selected) { bar.scroll = std::clamp(bar.scroll, tab.x + tab.width - room, tab.x); }
		}
	}
	bar.scroll = std::floor(std::clamp(bar.scroll, 0.f, scrollMax));
	const Rect line(at.x, bar.bar.max.y - 1, w.layout.right, bar.bar.max.y);
	s.Late(w, w.stretch, s.Part("tabbar", line, key), line);
	w.ids.push_back(key);
	s.tabStack.push_back(&bar);
	return true;
}

void Gui::EndTabBar() {
	State& s = *state_;
	TabBar& bar = *s.tabStack.back();
	s.tabStack.pop_back();
	s.window->ids.pop_back();
	// 書かれなくなったタブを除く。選んでいたものが無くなったら、その隣を選ぶ
	const auto selected = std::find_if(bar.tabs.begin(), bar.tabs.end(), [&](const TabBar::Tab& tab) { return tab.id == bar.selected; });
	const bool gone = selected == bar.tabs.end() || selected->frame != s.frame;
	const auto index = std::count_if(bar.tabs.begin(), selected, [&](const TabBar::Tab& tab) { return tab.frame == s.frame; });
	std::erase_if(bar.tabs, [&](const TabBar::Tab& tab) { return tab.frame != s.frame; });
	if (gone && bar.wanted == 0) {
		bar.selected = bar.tabs.empty() ? 0 : bar.tabs[(std::min)((std::size_t)index, bar.tabs.size() - 1)].id;
		bar.reveal = true;
	}
}

bool Gui::BeginTab(std::string_view label, bool* open, int flags) {
	State& s = *state_;
	Window& w = *s.window;
	TabBar& bar = *s.tabStack.back();
	const Id id = s.IdOf(label);
	const std::string_view text = State::Shown(label);
	auto found = std::find_if(bar.tabs.begin(), bar.tabs.end(), [&](const TabBar::Tab& tab) { return tab.id == id; });
	if (found == bar.tabs.end()) {
		TabBar::Tab tab;
		tab.id = id;
		tab.x = bar.tabs.empty() ? 0 : bar.tabs.back().x + bar.tabs.back().width + kTabGap;
		found = bar.tabs.insert(bar.tabs.end(), tab);
	}
	const auto index = (std::size_t)(found - bar.tabs.begin());
	found->frame = s.frame;
	const bool unsaved = (flags & TabUnsaved) != 0;
	found->width = s.TabWidth(text, open != nullptr || unsaved);
	if (bar.selected == 0) { bar.selected = id; }
	if ((flags & TabSelect) != 0 && bar.selected != id) { bar.wanted = id; }

	const float x = bar.bar.min.x + found->x - bar.scroll;
	const Rect rect(x, bar.bar.min.y, x + found->width, bar.bar.max.y);
	const Rect clip = w.clip;
	const bool cell = w.cell;
	w.clip = bar.bar.Clipped(clip); // (帯からはみ出さない)
	w.cell = true;
	const State::TabResult result = s.TabOf(id, rect, text, bar.selected == id, true, open != nullptr, unsaved);
	w.clip = clip;
	w.cell = cell;
	if (result.pressed) { bar.wanted = id; }
	if (result.close && open != nullptr) { *open = false; }
	if (result.held && (bar.flags & TabBarReorder) != 0 && IsMouseDragging(MouseLeft)) { // 隣と入れ替える (入れ替えた後も、マウスの下に来るときだけ)
		const float at = s.io.mouse.x - bar.bar.min.x + bar.scroll, width = bar.tabs[index].width;
		if (index > 0 && at < bar.tabs[index - 1].x + width) { std::swap(bar.tabs[index], bar.tabs[index - 1]); }
		else if (index + 1 < bar.tabs.size() && at > bar.tabs[index + 1].x + bar.tabs[index + 1].width - width) { std::swap(bar.tabs[index], bar.tabs[index + 1]); }
	}
	if (bar.selected != id) { return false; }
	w.ids.push_back(id);
	return true;
}

void Gui::EndTab() { PopID(); }

// ---------------------------------------------------------------------------
// 表
// ---------------------------------------------------------------------------
TableState* State::TableHere() const { return !tableStack.empty() && tableStack.back()->window == window ? tableStack.back() : nullptr; }

bool Gui::BeginTable(std::string_view id, int columns, int flags, float height) {
	State& s = *state_;
	Window& w = *s.window;
	const Vec2 at = w.layout.cursor;
	const bool scroll = (flags & TableScroll) != 0;
	Rect rect(at.x, at.y, w.layout.right, at.y);
	if (scroll) {
		rect.max.y += std::floor(height > 0 ? height : (std::max)(w.layout.bottom - at.y + height, s.FrameHeight() * 2));
		s.Advance(rect.Size());
		if (!rect.Overlaps(w.clip)) { return false; }
	}
	Id key = s.IdOf(id);
	while (s.tables.contains(key) && s.tables[key].frame == s.frame) { key = State::Mix(key, 1); } // (同じ名前の表を続けて書いた)
	TableState& t = s.tables[key];
	t.id = key;
	t.frame = s.frame;
	t.flags = flags;
	t.columns.resize((std::size_t)columns);
	for (TableState::Column& c : t.columns) {
		c.content = std::exchange(c.contentNext, 0.f);
		c.name.clear();
		c.flags = ColumnStretch;
		c.weight = 1;
	}
	t.declared = 0;
	t.laidOut = false;
	t.window = &w;
	t.rect = rect;
	t.row = t.column = -1;
	t.nextColumn = 0;
	t.rowOpen = false;
	t.rowPart = t.rowOver = nullptr;
	s.tableStack.push_back(&t);
	return true;
}

void Gui::TableColumn(std::string_view name, int flags, float widthOrWeight) {
	TableState& t = *state_->tableStack.back();
	if (t.declared >= t.columns.size()) { return; }
	TableState::Column& c = t.columns[t.declared++];
	c.name = name;
	c.flags = flags;
	c.weight = widthOrWeight > 0 ? widthOrWeight : (flags & ColumnFixed) != 0 ? 0.f : 1.f;
}

// 列の幅を決めて、行を書き始められるようにする (送れる表なら、ここで中の枠を開く。headers: 上に見出しの分を空ける)
void State::LayoutTable(TableState& t, bool headers) {
	t.laidOut = true;
	const float header = headers ? baseSize + metrics.cellPadding.y * 2 + 2 : 0;
	const bool child = (t.flags & TableScroll) != 0;
	if (child) {
		Window& outer = *window;
		Window& w = WindowOf(t.id, "#table");
		Enter(w, Window::Kind::Child, 0);
		w.outerClip = outer.clip;
		w.rect = t.rect;
		w.order = outer.order;
		outer.canvas = nullptr;
		OpenBox(w, *outer.layer, "child");
		w.view = w.rect;
		w.view.min.y += header;
		StartContent(w, {});
		t.window = &w;
	}
	else { window->ids.push_back(t.id); }
	Window& w = *t.window;
	t.outer = w.layout;
	t.outerClip = w.clip;
	t.outerCell = w.cell;
	t.outerItemWidth = w.itemWidth;
	t.left = w.layout.cursor.x;
	t.right = child ? w.view.max.x : w.layout.right;
	t.top = child ? w.rect.min.y : w.layout.cursor.y;
	t.rowBottom = w.layout.cursor.y + (child ? 0 : header);

	// 列の幅: 決まった幅・中身に合わせる幅を先に引いて、残りを割合で分ける (x2 に、決まった幅を入れておく。0 なら割合で分ける列)
	const float pad = metrics.cellPadding.x * 2, room = t.right - t.left;
	auto fixed = [&](const TableState::Column& c) { return (c.flags & ColumnFixed) != 0 || w.fitX; };
	auto share = [](const TableState::Column& c) { return c.share > 0 ? c.share : c.weight; };
	auto title = [&](const TableState::Column& c) { return headers ? std::ceil(TextWidth(Shown(c.name))) : 0.f; };
	float used = 0, weights = 0;
	for (TableState::Column& c : t.columns) {
		c.x2 = 0;
		if (fixed(c)) {
			const float own = (c.flags & ColumnFixed) != 0 && c.weight > 0 ? c.weight : (std::max)(c.content, title(c));
			c.x2 = std::ceil(c.width > 0 ? c.width * baseSize : own + pad);
			used += c.x2;
		}
		else { weights += share(c); }
	}
	// 割合で分けると見出しが入らない列は、見出しの幅にする (手で変えた列は、そのまま。全部の見出しが入らない狭い表では、割合だけで分ける)
	float titles = used;
	for (const TableState::Column& c : t.columns) { titles += c.x2 > 0 ? 0 : title(c) + pad; }
	for (bool again = headers && titles < room; again;) {
		again = false;
		for (TableState::Column& c : t.columns) {
			if (c.x2 > 0 || c.share > 0 || title(c) + pad <= (room - used) * c.weight / weights) { continue; }
			c.x2 = title(c) + pad;
			used += c.x2;
			weights -= c.weight;
			again = true; // (残りが減ったので、ほかの列も確かめ直す)
		}
	}
	const float rest = (std::max)(room - used, 0.f);
	float x = t.left, shared = 0;
	for (TableState::Column& c : t.columns) {
		float width = c.x2;
		if (width <= 0) { // (端数をためて、右端をそろえる)
			const float before = shared;
			shared += rest * share(c) / weights;
			width = std::floor(shared + 0.01f) - std::floor(before + 0.01f);
		}
		c.x1 = x;
		x += width;
		c.x2 = x;
	}
	if (w.fitX) { t.right = x; }

	if ((t.flags & TableResize) != 0) { // 列の境目を持って、幅を変える
		w.clip = w.rect.Clipped(w.outerClip);
		for (std::size_t i = 0; i + 1 < t.columns.size(); ++i) {
			TableState::Column &a = t.columns[i], &b = t.columns[i + 1];
			const Id id = Mix(t.id, 0x47726970u + (Id)i);
			bool over = false, held = false;
			Press({ a.x2 - kColumnGrip, t.top, a.x2 + kColumnGrip, child ? w.rect.max.y : t.top + (std::max)(t.height, header) }, id, over, held);
			if (over || held) { cursor = Cursor::ResizeEW; }
			if (!held) { continue; }
			dirty = true;
			const float to = std::clamp(io.mouse.x, a.x1 + kMinColumn, (std::max)(b.x2 - kMinColumn, a.x1 + kMinColumn));
			if (fixed(a)) { a.width = (to - a.x1) / baseSize; }
			else if (fixed(b)) { b.width = (b.x2 - to) / baseSize; }
			else {
				const float sum = (a.share > 0 ? a.share : a.weight) + (b.share > 0 ? b.share : b.weight);
				a.share = sum * (to - a.x1) / (b.x2 - a.x1);
				b.share = sum - a.share;
			}
		}
		w.clip = t.outerClip;
	}
	if (!headers) { return; }

	// 見出し (送れる表では、送っても残るように、中身の外に置く)
	Layer* const layer = w.layer;
	if (child) { w.layer = &w.chrome; }
	const Rect bar(t.left, t.top, child ? w.rect.max.x : t.right, t.top + header), clip = w.rect.Clipped(w.outerClip);
	w.clip = child ? clip : t.outerClip;
	Part("table-head", bar, Mix(t.id, 0x48656164u));
	w.cell = true;
	for (std::size_t i = 0; i < t.columns.size(); ++i) {
		const TableState::Column& c = t.columns[i];
		const std::string_view name = Shown(c.name);
		if (name.empty()) { continue; }
		w.clip = Rect(c.x1, bar.min.y, c.x2 - 2, bar.max.y).Clipped(child ? clip : t.outerClip);
		Label(name, { c.x1 + metrics.cellPadding.x, bar.min.y + metrics.cellPadding.y + 1 }, Mix(t.id, 0x48656164u), (int)i + 1, "text head");
	}
	w.cell = t.outerCell;
	w.clip = t.outerClip;
	w.layer = layer;
	w.canvas = nullptr;
}

void State::EnterCell(TableState& t, int column) {
	Window& w = *t.window;
	const TableState::Column& c = t.columns[(std::size_t)column];
	t.column = column;
	Layout& l = w.layout = {};
	l.start = l.cursor = l.previous = l.max = Vec2(c.x1 + metrics.cellPadding.x, t.rowTop + metrics.cellPadding.y);
	l.right = c.x2 - metrics.cellPadding.x;
	l.bottom = t.outer.bottom;
	l.baseline = t.baseline; // (同じ行の枠どうしで、文字の高さをそろえる)
	w.clip = { (std::max)(c.x1, t.outerClip.min.x), t.outerClip.min.y, (std::min)(c.x2, t.outerClip.max.x), t.outerClip.max.y };
	w.cell = true;
	w.itemWidth = std::floor((c.x2 - c.x1) * 0.65f);
	w.canvas = nullptr;
}

void State::LeaveCell(TableState& t) {
	if (t.column < 0) { return; }
	Window& w = *t.window;
	const Layout& l = w.layout;
	TableState::Column& c = t.columns[(std::size_t)t.column];
	c.contentNext = (std::max)(c.contentNext, std::ceil(l.max.x - c.x1 - metrics.cellPadding.x));
	t.rowBottom = (std::max)(t.rowBottom, std::ceil(l.max.y + metrics.cellPadding.y));
	t.baseline = (std::max)(t.baseline, l.previousBaseline);
	t.column = -1;
	w.layout = t.outer;
	w.clip = t.outerClip;
	w.cell = t.outerCell;
	w.itemWidth = t.outerItemWidth;
	w.canvas = nullptr;
}

// 今の行を終える (高さが決まったので、行の色を伸ばす)
void State::FinishRow(TableState& t) {
	if (!t.rowOpen) { return; }
	LeaveCell(t);
	t.rowOpen = false;
	const Rect row = Rect(t.left, t.rowTop, t.right, t.rowBottom).Moved({ -t.window->view.min.x, -t.window->view.min.y });
	for (PartElement* part : { t.rowPart, t.rowOver }) {
		if (part != nullptr) { part->SetPlace(row); }
	}
	t.rowPart = t.rowOver = nullptr;
	if ((t.flags & TableLinesH) != 0) {
		Part("table-line", { t.left, t.rowBottom, t.right, t.rowBottom + 1 }, Mix(t.id, (Id)t.row), 2);
		t.rowBottom += 1;
	}
}

void Gui::TableHeaders() {
	State& s = *state_;
	TableState& t = *s.tableStack.back();
	if (!t.laidOut) { s.LayoutTable(t, true); }
}

void Gui::TableNextRow() {
	State& s = *state_;
	TableState& t = *s.tableStack.back();
	if (!t.laidOut) { s.LayoutTable(t, false); }
	s.FinishRow(t);
	++t.row;
	t.rowOpen = true;
	t.nextColumn = 0;
	t.baseline = 0;
	t.rowTop = t.rowBottom;
	t.rowBottom = t.rowTop + s.metrics.cellPadding.y * 2;
	Window& w = *t.window;
	w.anchor = State::Mix(t.id, (Id)t.row); // (ID の無い部品を、行ごとに見分ける)
	w.parts = 0;
	s.last = {};
	s.last.window = &w;
	s.last.rect = { t.left, t.rowTop, t.right, t.rowTop + s.baseSize };
	if ((t.flags & TableStripes) != 0 && t.row % 2 == 1) { t.rowPart = &s.Part("table-stripe", s.last.rect, w.anchor); }
}

bool Gui::TableNextColumn() {
	State& s = *state_;
	TableState& t = *s.tableStack.back();
	if (!t.rowOpen || t.nextColumn >= (int)t.columns.size()) { TableNextRow(); }
	s.LeaveCell(t);
	s.EnterCell(t, t.nextColumn++);
	return true;
}

void Gui::TableRowColor(ColorA color, bool over) {
	State& s = *state_;
	TableState& t = *s.tableStack.back();
	PartElement*& part = over ? t.rowOver : t.rowPart;
	if (part == nullptr) {
		if ((color >> 24) == 0 || !t.rowOpen || t.column >= 0) { return; } // (色は、行の部品より先に書く)
		part = &s.Part("table-row", { t.left, t.rowTop, t.right, t.rowTop + s.baseSize }, State::Mix(t.id, (Id)t.row), over ? 1 : 0, 0, color);
	}
	else { part->SetFill(color); }
}

void Gui::EndTable() {
	State& s = *state_;
	TableState& t = *s.tableStack.back();
	if (t.laidOut) {
		s.FinishRow(t);
		Window& w = *t.window;
		const bool child = (t.flags & TableScroll) != 0;
		if ((t.flags & TableLinesV) != 0) {
			const float bottom = child ? (std::min)((std::max)(t.rowBottom, w.view.min.y), w.view.max.y) : t.rowBottom, top = child ? w.view.min.y : t.top;
			for (std::size_t i = 0; i + 1 < t.columns.size() && bottom > top; ++i) {
				s.Part("table-line", { t.columns[i].x2 - 1, top, t.columns[i].x2, bottom }, State::Mix(t.id, 0x4C696E65u), (int)i);
			}
		}
		t.height = t.rowBottom - t.top;
		if (child) {
			w.layout.max.y = (std::max)(w.layout.max.y, t.rowBottom);
			s.FinishContent(w);
			s.Leave();
		}
		else {
			w.ids.pop_back();
			s.Advance({ w.fitX ? t.right - t.left : 0, t.height });
			t.rect = { t.left, t.top, t.right, t.rowBottom };
		}
	}
	s.tableStack.pop_back();
	s.Item(t.rect, t.id);
}

} // namespace tmg::gui
