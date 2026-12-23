// 譜面エディターの画面の部品: ドッキング (パネルを、分割とタブで並べる。タブを持って、ほかの枠や、浮いた枠に移せる)
#include "Gui/GuiInternal.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <format>

namespace tmg::gui {

namespace {

using To = Gui::DockSide::To;

constexpr float kSplitter = 4;   // 枠と枠の間 (持って動かす所)
constexpr float kMinPane = 48;   // 枠の一番小さい大きさ
constexpr float kGuide = 36;     // 移す所を示す四角の大きさ
constexpr float kTear = 14;      // タブの帯からこれだけ離れたら、外して浮かせる
constexpr float kMinTab = 40;
constexpr float kEdgeRatio = 0.25f; // 画面の端に置いたときの割合
constexpr int kMaxDepth = 64;

// rect の、to の側の ratio の分
Rect SideOf(const Rect& rect, To to, float ratio) {
	Rect part = rect;
	switch (to) {
	case To::Left: part.max.x = std::floor(rect.min.x + rect.Width() * ratio); break;
	case To::Right: part.min.x = std::floor(rect.max.x - rect.Width() * ratio); break;
	case To::Up: part.max.y = std::floor(rect.min.y + rect.Height() * ratio); break;
	case To::Down: part.min.y = std::floor(rect.max.y - rect.Height() * ratio); break;
	default: break;
	}
	return part;
}

// 幅 widths のものを room に並べるときの、1 つの幅の上限 (広いものから縮める)
float TabCap(std::vector<float> widths, float room) {
	std::sort(widths.begin(), widths.end());
	for (std::size_t i = 0; i < widths.size(); ++i) {
		const float each = room / (float)(widths.size() - i);
		if (widths[i] > each) { return (std::max)(std::floor(each), kMinTab); }
		room -= widths[i];
	}
	return FLT_MAX;
}

DockNode& RootOf(DockNode& node) {
	DockNode* root = &node;
	while (root->parent != nullptr) { root = root->parent; }
	return *root;
}

// "12,34,…" を読む
std::vector<float> ReadNumbers(std::string_view text) {
	std::vector<float> values;
	const char* at = text.data();
	const char* const end = text.data() + text.size();
	while (at < end) {
		float value = 0;
		const auto result = std::from_chars(at, end, value);
		if (result.ec != std::errc()) { break; }
		values.push_back(value);
		at = result.ptr;
		if (at < end && *at == ',') { ++at; }
	}
	return values;
}

std::optional<Rect> ReadPlace(std::string_view text) {
	const std::vector<float> v = ReadNumbers(text);
	if (v.size() != 4 || !(v[2] > 0 && v[3] > 0)) { return std::nullopt; }
	return Rect(v[0], v[1], v[0] + v[2], v[1] + v[3]);
}

std::string WritePlace(const Rect& rect) { return std::format("{},{},{},{}", (int)rect.min.x, (int)rect.min.y, (int)rect.Width(), (int)rect.Height()); }

// .ini の行ごとに use(見出し, 行) を呼ぶ (見出しの行では、行は空)
void EachLine(std::string_view text, const std::function<void(std::string_view, std::string_view)>& use) {
	std::string_view section;
	for (std::size_t start = 0; start < text.size();) {
		std::size_t end = text.find('\n', start);
		if (end == std::string_view::npos) { end = text.size(); }
		std::string_view line = text.substr(start, end - start);
		start = end + 1;
		if (!line.empty() && line.back() == '\r') { line.remove_suffix(1); }
		if (line.empty()) { continue; }
		if (line.front() == '[') {
			section = line;
			use(section, {});
		}
		else { use(section, line); }
	}
}

} // namespace

// ---------------------------------------------------------------------------
// 枠の木
// ---------------------------------------------------------------------------
void State::EachLeaf(DockNode& node, const std::function<void(DockNode&)>& use) {
	if (node.Leaf()) {
		use(node);
		return;
	}
	EachLeaf(*node.a, use);
	EachLeaf(*node.b, use);
}

DockNode* State::FindDock(std::string_view panel) {
	DockNode* found = nullptr;
	auto look = [&](DockNode& leaf) {
		if (std::find(leaf.tabs.begin(), leaf.tabs.end(), panel) != leaf.tabs.end()) { found = &leaf; }
	};
	if (dock) { EachLeaf(*dock, look); }
	for (const auto& node : floats) { EachLeaf(*node, look); }
	return found;
}

const DockPanel* State::PanelOf(std::string_view id) const {
	const auto found = std::find_if(panels.begin(), panels.end(), [&](const DockPanel& panel) { return panel.id == id; });
	return found != panels.end() ? &*found : nullptr;
}

bool State::ShownPanel(std::string_view id) const {
	const DockPanel* panel = PanelOf(id);
	return panel != nullptr && (panel->open == nullptr || *panel->open);
}

// 出しているパネルがある枠か (隠したパネルも、場所は覚えておく)・選んでいるタブを決める
bool State::UpdateShown(DockNode& node) {
	if (!node.Leaf()) {
		const bool a = UpdateShown(*node.a), b = UpdateShown(*node.b);
		return node.shown = a || b;
	}
	if (!ShownPanel(node.selected)) {
		// (選んでいたものを隠したら、その右、無ければ左のものを選ぶ)
		const auto at = std::find(node.tabs.begin(), node.tabs.end(), node.selected);
		auto next = std::find_if(at, node.tabs.end(), [&](const std::string& id) { return ShownPanel(id); });
		if (next == node.tabs.end()) {
			const auto before = std::find_if(std::make_reverse_iterator(at), node.tabs.rend(), [&](const std::string& id) { return ShownPanel(id); });
			next = before == node.tabs.rend() ? node.tabs.end() : std::prev(before.base());
		}
		if (next == node.tabs.end()) { return node.shown = false; }
		node.selected = *next;
	}
	return node.shown = true;
}

std::unique_ptr<DockNode>* State::SlotOf(DockNode& node) {
	if (node.parent != nullptr) { return node.parent->a.get() == &node ? &node.parent->a : &node.parent->b; }
	if (dock.get() == &node) { return &dock; }
	const auto found = std::find_if(floats.begin(), floats.end(), [&](const auto& root) { return root.get() == &node; });
	return found != floats.end() ? &*found : nullptr;
}

// タブの無い枠を除き、片方だけになった所を詰める
void State::Prune() {
	const std::function<void(std::unique_ptr<DockNode>&)> clean = [&](std::unique_ptr<DockNode>& slot) {
		if (!slot) { return; }
		if (slot->Leaf()) {
			if (slot->tabs.empty()) { slot.reset(); }
			return;
		}
		clean(slot->a);
		clean(slot->b);
		if (slot->a && slot->b) { return; }
		std::unique_ptr<DockNode> rest = std::move(slot->a ? slot->a : slot->b);
		if (rest) {
			rest->parent = slot->parent;
			rest->order = slot->order;
			rest->place = slot->place;
		}
		slot = std::move(rest);
	};
	clean(dock);
	for (auto& node : floats) { clean(node); }
	std::erase_if(floats, [](const auto& node) { return !node; });
}

void State::RemovePanel(std::string_view panel) {
	DockNode* leaf = FindDock(panel);
	if (leaf == nullptr) { return; }
	const auto at = std::find(leaf->tabs.begin(), leaf->tabs.end(), panel);
	const auto next = leaf->tabs.erase(at);
	if (leaf->selected == panel) { leaf->selected = leaf->tabs.empty() ? std::string() : next != leaf->tabs.end() ? *next : leaf->tabs.back(); }
	Prune();
}

// node を、target の枠のタブにするか、target を分けて横に置く (target が無ければ、全体に置く)
void State::InsertNode(DockNode* target, std::unique_ptr<DockNode> node, To to, float ratio) {
	node->parent = nullptr;
	node->order = 0;
	if (target == nullptr) {
		if (!dock) {
			dock = std::move(node);
			return;
		}
		target = dock.get();
	}
	if (to == To::Tab) {
		while (!target->Leaf()) { target = target->a.get(); }
		EachLeaf(*node, [&](DockNode& leaf) { target->tabs.insert(target->tabs.end(), leaf.tabs.begin(), leaf.tabs.end()); });
		if (target->selected.empty()) { target->selected = target->tabs.front(); }
		return;
	}
	std::unique_ptr<DockNode>& slot = *SlotOf(*target);
	auto split = std::make_unique<DockNode>();
	split->id = ++dockIds;
	split->parent = target->parent;
	split->order = std::exchange(target->order, 0);
	split->place = target->place;
	split->horizontal = to == To::Left || to == To::Right;
	const bool first = to == To::Left || to == To::Up;
	split->ratio = first ? ratio : 1 - ratio;
	std::unique_ptr<DockNode> old = std::move(slot);
	old->parent = node->parent = split.get();
	split->a = first ? std::move(node) : std::move(old);
	split->b = first ? std::move(old) : std::move(node);
	slot = std::move(split);
}

std::unique_ptr<DockNode> State::NewLeaf(const std::string& panel) {
	auto leaf = std::make_unique<DockNode>();
	leaf->id = ++dockIds;
	leaf->tabs = { panel };
	leaf->selected = panel;
	return leaf;
}

void State::RaiseDock(std::string_view panel) {
	DockNode* leaf = FindDock(panel);
	if (leaf == nullptr) { return; }
	DockNode& root = RootOf(*leaf);
	if (&root != dock.get()) { root.order = NextOrder(); }
}

void State::FocusPanel(const std::string& panel) {
	Window& w = WindowOf(HashOf(panel, 0), panel);
	w.kind = Window::Kind::Docked;
	Focus(&w);
}

State::Docked State::DockedPlace(std::string_view panel) {
	Docked result;
	if (PanelOf(panel) == nullptr) { return result; }
	DockNode* leaf = FindDock(panel);
	if (leaf == nullptr) { // まだどこにも置いていないパネル: 一番大きい枠のタブにする
		DockNode* largest = nullptr;
		auto area = [](const DockNode& node) { return node.rect.Width() * node.rect.Height(); };
		if (dock) {
			EachLeaf(*dock, [&](DockNode& node) {
				if (largest == nullptr || area(node) > area(*largest)) { largest = &node; }
			});
		}
		InsertNode(largest, NewLeaf(std::string(panel)), To::Tab, 0);
		leaf = FindDock(panel);
	}
	result.docked = true;
	result.rect = { leaf->rect.min.x, leaf->rect.min.y + FrameHeight(), leaf->rect.max.x, leaf->rect.max.y };
	result.shown = leaf->shown && leaf->selected == panel && !result.rect.Empty();
	result.order = RootOf(*leaf).order + 1;
	return result;
}

// ---------------------------------------------------------------------------
// 並べて描く
// ---------------------------------------------------------------------------
void State::LayoutDock(DockNode& node, const Rect& rect) {
	node.rect = rect;
	if (node.Leaf()) { return; }
	if (!node.a->shown || !node.b->shown) {
		LayoutDock(node.a->shown ? *node.a : *node.b, rect);
		return;
	}
	const float room = (std::max)((node.horizontal ? rect.Width() : rect.Height()) - kSplitter, 2.f), least = (std::min)(kMinPane, room / 2);
	const float first = std::floor(std::clamp(room * node.ratio, least, room - least));
	Rect a = rect, b = rect;
	if (node.horizontal) {
		a.max.x = rect.min.x + first;
		b.min.x = a.max.x + kSplitter;
	}
	else {
		a.max.y = rect.min.y + first;
		b.min.y = a.max.y + kSplitter;
	}
	LayoutDock(*node.a, a);
	LayoutDock(*node.b, b);
}

void State::DrawDock(Gui& gui, DockNode& node) {
	if (!node.shown) { return; }
	if (node.Leaf()) {
		DrawTabs(gui, node);
		return;
	}
	DrawDock(gui, *node.a);
	DrawDock(gui, *node.b);
	if (!node.a->shown || !node.b->shown) { return; }
	const Rect &a = node.a->rect, &b = node.b->rect;
	const Rect grip = node.horizontal ? Rect(a.max.x, a.min.y, b.min.x, a.max.y) : Rect(a.min.x, a.max.y, a.max.x, b.min.y);
	const Id id = Mix(window->id, node.id);
	bool over = false, held = false;
	Press(grip, id, over, held);
	const float at = node.horizontal ? io.mouse.x : io.mouse.y;
	if (held && active.frame == frame) { grab = at - (node.horizontal ? grip.min.x : grip.min.y); }
	if (over || held) { cursor = node.horizontal ? Cursor::ResizeEW : Cursor::ResizeNS; }
	if (held && io.mouseDelta != Vec2()) {
		const float room = (std::max)((node.horizontal ? node.rect.Width() : node.rect.Height()) - kSplitter, 2.f), least = (std::min)(kMinPane, room / 2);
		node.ratio = std::clamp(at - grab - (node.horizontal ? node.rect.min.x : node.rect.min.y), least, room - least) / room;
		dirty = true;
	}
	Part("splitter", grip, id, 0, Looks(over, held));
}

void State::DrawTabs(Gui& gui, DockNode& leaf) {
	const float height = FrameHeight();
	const Rect bar(leaf.rect.min.x, leaf.rect.min.y, leaf.rect.max.x, (std::min)(leaf.rect.min.y + height, leaf.rect.max.y));
	const Window* owner = focused; // (開いたメニューなどは、開いた元のパネルを使っているとみなす)
	while (owner != nullptr && owner->parent != nullptr) { owner = owner->parent; }
	const bool focusHere = owner != nullptr && owner->kind == Window::Kind::Docked && owner->key == leaf.selected;
	const Id id = Mix(window->id, leaf.id);
	DockNode& root = RootOf(leaf);
	Part("dockbar", bar, id, 0, focusHere ? PartElement::Focus : 0u);

	std::vector<const DockPanel*> shown;
	std::vector<float> widths;
	for (const std::string& tab : leaf.tabs) {
		if (!ShownPanel(tab)) { continue; }
		shown.push_back(PanelOf(tab));
		widths.push_back(TabWidth(shown.back()->title, shown.back()->open != nullptr));
	}
	const float gaps = (float)shown.size() - 1, cap = TabCap(widths, bar.Width() - gaps);
	const Rect clip = window->clip;
	const bool cell = window->cell;
	window->clip = bar.Clipped(clip);
	window->cell = true;
	float x = bar.min.x;
	std::vector<Rect> places;
	for (std::size_t i = 0; i < shown.size(); ++i) {
		const float width = (std::min)(widths[i], cap);
		places.push_back({ x, bar.min.y, x + width, bar.max.y });
		x += width + 1;
	}
	std::pair<std::string, std::string> swap; // (書き終わってから入れ替える)
	for (std::size_t i = 0; i < shown.size(); ++i) {
		const DockPanel& panel = *shown[i];
		const bool selected = panel.id == leaf.selected, cut = widths[i] > cap;
		const TabResult tab = TabOf(HashOf(panel.id, id), places[i], cut ? Fit(panel.title, places[i].Width() - (widths[i] - TextWidth(panel.title))) : panel.title, selected, focusHere, panel.open != nullptr, false);
		if (cut) { gui.ItemTooltip(panel.title); }
		if (tab.pressed) {
			leaf.selected = panel.id;
			FocusPanel(panel.id);
			dirty = true;
		}
		if (tab.close) {
			*panel.open = false;
			dirty = true;
			continue;
		}
		if (!tab.held || buttons[MouseLeft].moved < 5) { continue; }
		const Vec2 offset = buttons[MouseLeft].clickedAt - places[i].min;
		if (&root != dock.get() && root.Leaf() && shown.size() == 1) { StartDockDrag(root, buttons[MouseLeft].clickedAt - root.place.min); } // (1 つだけのタブ: 枠ごと動かす)
		else if (!bar.Grown(kTear).Contains(io.mouse)) { tear = { panel.id, { (std::min)(offset.x, 120.f), offset.y }, leaf.rect.Size() }; }
		else if (i > 0 && io.mouse.x < places[i - 1].min.x + places[i].Width()) { swap = { panel.id, shown[i - 1]->id }; }
		else if (i + 1 < shown.size() && io.mouse.x > places[i + 1].max.x - places[i].Width()) { swap = { panel.id, shown[i + 1]->id }; }
	}
	if (!swap.first.empty()) {
		std::iter_swap(std::find(leaf.tabs.begin(), leaf.tabs.end(), swap.first), std::find(leaf.tabs.begin(), leaf.tabs.end(), swap.second));
		dirty = true;
	}
	window->clip = clip;
	window->cell = cell;
	// タブの無い所: 押すとパネルを使う。浮いている枠は、持って動かせる
	bool over = false, held = false;
	const Rect rest(x, bar.min.y, bar.max.x, bar.max.y);
	Press(rest, Mix(id, 1), over, held);
	if (held && active.frame == frame) { FocusPanel(leaf.selected); }
	if (held && &root != dock.get() && buttons[MouseLeft].moved >= 3) { StartDockDrag(root, buttons[MouseLeft].clickedAt - root.place.min); }
}

// ---------------------------------------------------------------------------
// 持って移す
// ---------------------------------------------------------------------------
void State::StartDockDrag(DockNode& root, Vec2 offset) {
	if (dockDrag.node != nullptr) { return; }
	if (dockDrag.before.empty()) { dockDrag.before = SaveDock(); }
	dockDrag.node = &root;
	dockDrag.offset = offset;
	Activate(HashOf("#dockdrag", 0), MouseLeft);
}

// 持っている枠を動かす・放した所に置く (フレームの初めに呼ぶ)
void State::MoveDock() {
	if (!tear.panel.empty()) { // タブを外して、浮いた枠にする
		const TearOff off = std::exchange(tear, {});
		if (FindDock(off.panel) != nullptr) {
			dockDrag = {};
			dockDrag.before = SaveDock();
			RemovePanel(off.panel);
			std::unique_ptr<DockNode> node = NewLeaf(off.panel);
			const Vec2 size((std::min)(off.size.x, io.display.x * 0.6f), (std::min)(off.size.y, io.display.y * 0.6f)), at = io.mouse - off.offset;
			node->place = { at, at + size };
			node->order = NextOrder();
			floats.push_back(std::move(node));
			StartDockDrag(*floats.back(), off.offset);
			FocusPanel(off.panel);
		}
	}
	if (dockDrag.node == nullptr) { return; }
	active.alive = true;
	const Vec2 to = io.mouse - dockDrag.offset;
	if (io.MouseValid()) { dockDrag.node->place = { to, to + dockDrag.node->place.Size() }; }
	dirty = true;
	if (keys[(std::size_t)Key::Escape].pressed) { // やめる: 始める前の並べ方に戻す
		keys[(std::size_t)Key::Escape].eaten = true;
		const std::string before = std::move(dockDrag.before);
		dockDrag = {};
		Deactivate();
		LoadDock(before);
		return;
	}
	const DropPlace place = ShowGuides();
	if (buttons[MouseLeft].down) { return; }
	if (place.found) {
		std::unique_ptr<DockNode>& slot = *SlotOf(*dockDrag.node);
		std::unique_ptr<DockNode> node = std::move(slot);
		std::erase_if(floats, [](const auto& root) { return !root; });
		std::string selected;
		EachLeaf(*node, [&](DockNode& leaf) {
			if (selected.empty()) { selected = leaf.selected; }
		});
		InsertNode(place.node, std::move(node), place.to, place.ratio);
		if (DockNode* leaf = FindDock(selected)) { leaf->selected = selected; }
		FocusPanel(selected);
	}
	dockDrag = {};
	Deactivate();
}

// 移せる所の印を出す。マウスの下にあるものを返す
State::DropPlace State::ShowGuides() {
	DropPlace place;
	if (!io.MouseValid()) { return place; }
	// マウスの下の、一番手前の枠 (持っているものは除く)
	DockNode* root = nullptr;
	for (const auto& node : floats) {
		if (node.get() != dockDrag.node && node->shown && node->place.Contains(io.mouse) && (root == nullptr || node->order > root->order)) { root = node.get(); }
	}
	const bool main = root == nullptr && work.Contains(io.mouse);
	if (main && dock && dock->shown) { root = dock.get(); }
	const Id base = HashOf("#dockguide", 0);
	int count = 0;
	auto guide = [&](Vec2 center, To to, DockNode* node, float ratio, const Rect& whole) {
		const Vec2 corner(std::floor(center.x - kGuide / 2), std::floor(center.y - kGuide / 2));
		const Rect box(corner, corner + Vec2(kGuide, kGuide));
		const bool over = !place.found && box.Contains(io.mouse);
		PartElement& frameBox = windowsLayer.Part(Mix(base, (Id)++count), "dock-guide", box);
		frameBox.SetLooks(over ? PartElement::Hover : 0u);
		frameBox.SetOrder(kDragOrder + 1);
		windowsLayer.Part(Mix(base, (Id)++count), "dock-guide-part", SideOf(box.Grown(-8), to, 0.4f)).SetOrder(kDragOrder + 2);
		if (over) { place = { node, true, to, ratio, SideOf(whole, to, ratio) }; }
	};
	if (main && root != nullptr) { // 全体の端
		const Rect& r = work;
		const Vec2 c = r.Center();
		guide({ r.min.x + kGuide, c.y }, To::Left, root, kEdgeRatio, r);
		guide({ r.max.x - kGuide, c.y }, To::Right, root, kEdgeRatio, r);
		guide({ c.x, r.min.y + kGuide }, To::Up, root, kEdgeRatio, r);
		guide({ c.x, r.max.y - kGuide }, To::Down, root, kEdgeRatio, r);
	}
	if (root != nullptr) {
		DockNode* leaf = nullptr;
		EachLeaf(*root, [&](DockNode& node) {
			if (node.shown && node.rect.Contains(io.mouse)) { leaf = &node; }
		});
		if (leaf != nullptr) {
			const Rect& r = leaf->rect;
			const Vec2 c = r.Center();
			constexpr float step = kGuide + 4;
			guide(c, To::Tab, leaf, 0, r);
			guide({ c.x - step, c.y }, To::Left, leaf, 0.5f, r);
			guide({ c.x + step, c.y }, To::Right, leaf, 0.5f, r);
			guide({ c.x, c.y - step }, To::Up, leaf, 0.5f, r);
			guide({ c.x, c.y + step }, To::Down, leaf, 0.5f, r);
			if (!place.found && io.mouse.y < r.min.y + FrameHeight()) { place = { leaf, true, To::Tab, 0, r }; } // (タブの帯の上)
		}
	}
	else if (main) { guide(work.Center(), To::Tab, nullptr, 0, work); }
	if (place.found) { windowsLayer.Part(base, "dock-preview", place.preview).SetOrder(kDragOrder); }
	return place;
}

void Gui::DockSpace(std::span<const DockPanel> panels) {
	State& s = *state_;
	s.panels.assign(panels.begin(), panels.end());
	// 新しく開いたパネルは、タブを前に出す
	std::vector<std::string> open;
	for (const DockPanel& panel : s.panels) {
		if (!s.ShownPanel(panel.id)) { continue; }
		if (s.dockFrame >= 0 && std::find(s.openPanels.begin(), s.openPanels.end(), panel.id) == s.openPanels.end()) { DockSelect(panel.id); }
		open.push_back(panel.id);
	}
	s.openPanels = std::move(open);
	s.dockFrame = s.frame;
	s.MoveDock();

	auto host = [&](Id id, const Rect& rect, int order, std::string_view look) -> Window& {
		Window& w = s.WindowOf(id, "#dock");
		s.Enter(w, Window::Kind::Bar, WindowNoDecoration);
		w.outerClip = { { 0, 0 }, s.io.display };
		w.rect = rect;
		w.order = order;
		s.OpenBox(w, s.windowsLayer, look);
		w.box->SetOrder(order);
		return w;
	};
	auto finish = [&](Window& w) {
		s.FinishContent(w);
		s.Leave();
	};
	const Id base = State::HashOf("#dock", 0);
	{
		Window& w = host(base, s.work, 0, "dock");
		w.view = w.rect;
		s.StartContent(w, {});
		if (s.dock && s.UpdateShown(*s.dock)) {
			s.dock->order = 0;
			s.LayoutDock(*s.dock, w.rect);
			s.DrawDock(*this, *s.dock);
		}
		finish(w);
	}
	for (std::size_t i = 0; i < s.floats.size(); ++i) {
		DockNode& node = *s.floats[i];
		if (!s.UpdateShown(node)) { continue; }
		const Vec2 size((std::max)(node.place.Width(), 120.f), (std::max)(node.place.Height(), 80.f)), display = s.io.display;
		Vec2 at = node.place.min;
		if (&node != s.dockDrag.node) { // (つかめない所に行かないように)
			at = { std::clamp(at.x, (std::min)(80 - size.x, 0.f), (std::max)(display.x - 80, 0.f)), std::clamp(at.y, 0.f, (std::max)(display.y - 24, 0.f)) };
		}
		at = { std::floor(at.x), std::floor(at.y) };
		node.place = { at, at + Vec2(std::floor(size.x), std::floor(size.y)) };
		const Id id = State::Mix(base, node.id);
		Window& w = host(id, node.place, node.order, "float");
		if (s.dockDrag.node == nullptr && s.ResizeByEdges(id, node.place, { 160, 100 })) { s.dirty = true; }
		w.rect = node.place;
		w.box->SetPlace(w.rect);
		w.chrome.Start(w.box, w.rect.min, s.frame); // (左・上の縁を動かしたら、中のものの元も動く)
		w.view = w.rect.Grown(-1);
		s.StartContent(w, {});
		s.LayoutDock(node, w.view);
		s.DrawDock(*this, node);
		finish(w);
	}
}

bool Gui::DockIsEmpty() const { return !state_->dock && state_->floats.empty(); }

void Gui::DockClear() {
	state_->dock.reset();
	state_->floats.clear();
	state_->dockDrag = {};
	state_->tear = {};
	state_->dirty = true;
}

void Gui::DockPlace(std::string_view panel, const DockSide& side) {
	State& s = *state_;
	s.RemovePanel(panel);
	DockNode* target = side.beside.empty() ? nullptr : s.FindDock(side.beside);
	s.InsertNode(target, s.NewLeaf(std::string(panel)), side.to, side.ratio);
	s.dirty = true;
}

void Gui::DockSelect(std::string_view panel) {
	State& s = *state_;
	DockNode* leaf = s.FindDock(panel);
	if (leaf == nullptr || leaf->selected == panel) { return; }
	leaf->selected = panel;
	s.dirty = true;
}

bool Gui::IsDocked(std::string_view panel) const { return state_->FindDock(panel) != nullptr; }

// ---------------------------------------------------------------------------
// 保存・読み込み
// ---------------------------------------------------------------------------
// 葉: [*選んでいるパネル|パネル|…]・分けた枠: (h 左の割合 左 右)・(v 上の割合 上 下)
void State::WriteDock(const DockNode& node, std::string& out) {
	if (node.Leaf()) {
		out += '[';
		for (std::size_t i = 0; i < node.tabs.size(); ++i) { out += (i > 0 ? "|" : "") + std::string(node.tabs[i] == node.selected ? "*" : "") + node.tabs[i]; }
		out += ']';
		return;
	}
	out += std::format("({} {:.4f} ", node.horizontal ? 'h' : 'v', node.ratio);
	WriteDock(*node.a, out);
	out += ' ';
	WriteDock(*node.b, out);
	out += ')';
}

// 読めなければ nullptr
std::unique_ptr<DockNode> State::ReadDock(std::string_view text, std::size_t& at, DockNode* parent, int depth) {
	while (at < text.size() && text[at] == ' ') { ++at; }
	if (at >= text.size() || depth > kMaxDepth) { return nullptr; }
	auto node = std::make_unique<DockNode>();
	node->id = ++dockIds;
	node->parent = parent;
	const char open = text[at++];
	if (open == '[') {
		const std::size_t end = text.find(']', at);
		if (end == std::string_view::npos) { return nullptr; }
		while (at < end) {
			const std::size_t next = (std::min)(text.find('|', at), end);
			std::string_view tab = text.substr(at, next - at);
			const bool selected = tab.starts_with('*');
			if (selected) { tab.remove_prefix(1); }
			if (!tab.empty()) {
				node->tabs.emplace_back(tab);
				if (selected || node->selected.empty()) { node->selected = tab; }
			}
			at = next + 1;
		}
		at = end + 1;
		return node->tabs.empty() ? nullptr : std::move(node);
	}
	if (open != '(' || at + 2 > text.size() || (text[at] != 'h' && text[at] != 'v')) { return nullptr; }
	node->horizontal = text[at] == 'h';
	at += 2;
	const auto read = std::from_chars(text.data() + at, text.data() + text.size(), node->ratio);
	if (read.ec != std::errc() || !(node->ratio > 0 && node->ratio < 1)) { return nullptr; }
	at = (std::size_t)(read.ptr - text.data());
	node->a = ReadDock(text, at, node.get(), depth + 1);
	node->b = node->a ? ReadDock(text, at, node.get(), depth + 1) : nullptr;
	while (at < text.size() && text[at] == ' ') { ++at; }
	if (!node->b || at >= text.size() || text[at] != ')') { return nullptr; }
	++at;
	return node;
}

std::string State::SaveDock() const {
	std::string out;
	if (dock) {
		out += "[Dock][Main]\nTree=";
		WriteDock(*dock, out);
		out += "\n\n";
	}
	for (const auto& node : floats) {
		out += "[Dock][Float]\nPlace=" + WritePlace(node->place) + "\nTree=";
		WriteDock(*node, out);
		out += "\n\n";
	}
	return out;
}

// 並べ方があれば読んで true
bool State::LoadDock(const std::string& text) {
	std::unique_ptr<DockNode> main;
	std::vector<std::unique_ptr<DockNode>> others;
	std::optional<Rect> place;
	EachLine(text, [&](std::string_view section, std::string_view line) {
		if (line.empty()) {
			place.reset();
			return;
		}
		const bool isMain = section == "[Dock][Main]";
		if (!isMain && section != "[Dock][Float]") { return; }
		if (line.starts_with("Place=")) { place = ReadPlace(line.substr(6)); }
		if (!line.starts_with("Tree=")) { return; }
		std::size_t at = 0;
		std::unique_ptr<DockNode> node = ReadDock(line.substr(5), at, nullptr, 0);
		if (!node) { return; }
		if (isMain) { main = std::move(node); }
		else {
			node->place = place.value_or(Rect(120, 120, 760, 600));
			node->order = NextOrder();
			others.push_back(std::move(node));
		}
	});
	if (!main && others.empty()) { return false; }
	dock = std::move(main);
	floats = std::move(others);
	dockDrag = {};
	tear = {};
	return true;
}

std::string Gui::SaveLayout() const {
	std::string out = state_->SaveDock();
	if (!state_->places.empty()) {
		out += "[Windows]\n";
		for (const auto& [key, place] : state_->places) { out += key + "=" + WritePlace(place) + "\n"; }
		out += "\n";
	}
	for (const auto& [id, table] : state_->tables) { // (列ごとに、手で変えた幅と割合)
		if (std::ranges::none_of(table.columns, [](const TableState::Column& c) { return c.width > 0 || c.share > 0; })) { continue; }
		out += std::format("[Table]\n{:08X}=", id);
		for (const TableState::Column& c : table.columns) { out += std::format("{:.3f},{:.4f},", c.width, c.share); }
		out.back() = '\n';
		out += "\n";
	}
	return out;
}

void Gui::LoadLayout(const std::string& text) {
	State& s = *state_;
	EachLine(text, [&](std::string_view section, std::string_view line) {
		const std::size_t equal = line.rfind('=');
		if (equal == std::string_view::npos) { return; }
		const std::string_view name = line.substr(0, equal), value = line.substr(equal + 1);
		if (section == "[Windows]") {
			if (const std::optional<Rect> place = ReadPlace(value)) { s.places[std::string(name)] = *place; }
		}
		else if (section == "[Table]") {
			const std::vector<float> numbers = ReadNumbers(value);
			Id id = 0;
			if (std::from_chars(name.data(), name.data() + name.size(), id, 16).ec != std::errc()) { return; }
			std::vector<TableState::Column>& columns = s.tables[id].columns;
			columns.resize(numbers.size() / 2);
			for (std::size_t i = 0; i < columns.size(); ++i) {
				columns[i].width = std::clamp(numbers[i * 2], 0.f, 1000.f);
				columns[i].share = std::clamp(numbers[i * 2 + 1], 0.f, 1000.f);
			}
		}
	});
	if (!s.LoadDock(text)) { s.ImportOldDock(text); }
}

// 前の版 (Dear ImGui) の書き方の並べ方を読む:
//   [Window][###パネル] の DockId=枠,順番 と、[Docking][Data] の DockSpace・DockNode (Parent・SizeRef・Split)
void State::ImportOldDock(const std::string& text) {
	class Old {
	public:
		std::string parent;
		Vec2 size;
		char split = 0;
		std::vector<std::string> children;
		std::map<int, std::string> tabs;
	};
	std::map<std::string, Old, std::less<>> nodes;
	std::string top;
	auto field = [](std::string_view line, std::string_view name) {
		const std::size_t at = line.find(name);
		if (at == std::string_view::npos) { return std::string_view(); }
		const std::string_view rest = line.substr(at + name.size());
		return rest.substr(0, rest.find(' '));
	};
	class Tab {
	public:
		std::string panel, node;
		int order = 0;
	};
	std::vector<Tab> tabs;
	Vec2 pos;
	EachLine(text, [&](std::string_view section, std::string_view line) {
		if (section.starts_with("[Window][###")) {
			const std::string panel(section.substr(12, section.size() - 13));
			if (line.starts_with("Pos=")) {
				if (const auto v = ReadNumbers(line.substr(4)); v.size() == 2) { pos = { v[0], v[1] }; }
			}
			else if (line.starts_with("Size=")) {
				if (const auto v = ReadNumbers(line.substr(5)); v.size() == 2 && v[0] > 0 && v[1] > 0) { places[panel] = { pos, pos + Vec2(v[0], v[1]) }; }
			}
			else if (line.starts_with("DockId=")) {
				const std::size_t comma = line.find(',');
				Tab tab{ panel, std::string(line.substr(7, comma - 7)), 0 };
				if (comma != std::string_view::npos) { std::from_chars(line.data() + comma + 1, line.data() + line.size(), tab.order); }
				tabs.push_back(tab);
				places.erase(panel);
			}
		}
		if (section != "[Docking][Data]" || line.empty()) { return; }
		const std::string id(field(line, "ID="));
		if (id.empty()) { return; }
		Old& node = nodes[id];
		node.parent = field(line, "Parent=");
		const auto size = ReadNumbers(field(line, node.parent.empty() ? " Size=" : "SizeRef="));
		if (size.size() == 2) { node.size = { size[0], size[1] }; }
		if (const std::string_view split = field(line, "Split="); !split.empty()) { node.split = split[0]; }
		if (node.parent.empty()) {
			if (top.empty() && line.find("DockSpace") != std::string_view::npos) { top = id; }
		}
		else { nodes[node.parent].children.push_back(id); }
	});
	for (const Tab& tab : tabs) {
		if (const auto found = nodes.find(tab.node); found != nodes.end()) {
			int order = tab.order;
			while (found->second.tabs.contains(order)) { ++order; }
			found->second.tabs[order] = tab.panel;
		}
	}
	const std::function<std::unique_ptr<DockNode>(const std::string&, int)> build = [&](const std::string& id, int depth) -> std::unique_ptr<DockNode> {
		const auto found = nodes.find(id);
		if (found == nodes.end() || depth > kMaxDepth) { return nullptr; }
		const Old& old = found->second;
		auto node = std::make_unique<DockNode>();
		node->id = ++dockIds;
		if (old.children.size() < 2) {
			for (const auto& [order, panel] : old.tabs) { node->tabs.push_back(panel); }
			if (node->tabs.empty()) { return nullptr; }
			node->selected = node->tabs.front();
			return node;
		}
		std::unique_ptr<DockNode> a = build(old.children[0], depth + 1), b = build(old.children[1], depth + 1);
		if (!a || !b) { return a ? std::move(a) : std::move(b); }
		const Vec2 sa = nodes[old.children[0]].size, sb = nodes[old.children[1]].size;
		node->horizontal = old.split != 'Y';
		const float first = node->horizontal ? sa.x : sa.y, second = node->horizontal ? sb.x : sb.y;
		node->ratio = first > 0 && second > 0 ? std::clamp(first / (first + second), 0.05f, 0.95f) : 0.5f;
		a->parent = b->parent = node.get();
		node->a = std::move(a);
		node->b = std::move(b);
		return node;
	};
	if (std::unique_ptr<DockNode> main = top.empty() ? nullptr : build(top, 0)) {
		dock = std::move(main);
		floats.clear();
		dirty = true; // (新しい書き方で保存し直す)
	}
}

} // namespace tmg::gui
