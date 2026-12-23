// 譜面エディターの画面の部品: フレーム・ウィンドウ・送り・並べ方・ID
#include "Gui/GuiInternal.h"

#include <algorithm>
#include <cmath>

namespace tmg::gui {

namespace {

constexpr float kMinThumb = 24;    // 送る棒のつまみの、一番短い長さ
constexpr float kResizeGrip = 5;   // 大きさを変えられる縁の幅
constexpr float kMaxTipWidth = 42; // 説明を折り返す幅 (文字の大きさの何倍か)
constexpr double kWheelHold = 0.7; // ホイールを回している間、マウスの下に来た別の枠を送らない秒

Vec2 Floor(Vec2 v) { return { std::floor(v.x), std::floor(v.y) }; }

// 名前の "###" の後ろ (無ければ全体)
std::string_view KeyPart(std::string_view name) {
	const std::size_t at = name.find("###");
	return at == std::string_view::npos ? name : name.substr(at + 3);
}

} // namespace

Window::Window(State& state) : draw(state) {}

State::State() = default;
State::~State() {
	for (SDL_Cursor* shape : cursors) { SDL_DestroyCursor(shape); }
}

Gui::Gui() : state_(std::make_unique<State>()) {}
Gui::~Gui() = default;

// ---------------------------------------------------------------------------
// フレーム
// ---------------------------------------------------------------------------
bool State::OpenView(int width, int height) {
	sdlWindow = sdl::EditorWindow();
	view = sdl::RmlView::Open("editor.rml", sdlWindow, { width, height }, [](Rml::Context& context) {
		sdl::RegisterRmlElement("part", std::make_unique<Rml::ElementInstancerGeneric<PartElement>>());
		sdl::RegisterRmlElement("canvas", std::make_unique<Rml::ElementInstancerGeneric<CanvasElement>>());
		context.EnableMouseCursor(false); // (カーソルの形は、この層が決める)
	});
	root = view ? view->Document().GetElementById("root") : nullptr;
	fontChanged = true;
	return root != nullptr;
}

void State::CloseView() {
	StopEdit();
	for (const auto& [id, w] : windows) {
		w->box = w->content = nullptr;
		w->canvas = nullptr;
		w->chrome.Forget();
		w->body.Forget();
	}
	windowsLayer.Forget();
	root = nullptr;
	view.reset();
	sdlWindow = nullptr;
	imeArea = {};
	events.clear();
	for (Button& b : buttons) { b = {}; }
	for (KeyState& k : keys) { k = {}; }
	io.mouse = gui::Io().mouse;
	shownCursor = Cursor::Arrow;
	lastNs = 0;
	active = {};
	focused = hovered = nullptr;
	popups.clear();
	drawn.clear();
	drawing.clear();
}

void Gui::Close() { state_->CloseView(); }

bool Gui::SetFont(const std::string& spec, float size, std::string& result) {
	State& s = *state_;
	result = sdl::ResolveFontSpec(spec);
	s.baseSize = std::clamp(std::round(size), 8.f, 64.f);
	s.fontPath = result;
	s.fontChanged = true;
	return spec.empty() || !result.empty();
}

void State::UpdateFont() {
	if (fontChanged) {
		fontChanged = false;
		++fontGeneration;
		sdl::RmlFonts().SetEditorFont(fontPath);
		Rml::ReleaseFontResources();
		root->SetProperty(Rml::PropertyId::FontSize, Rml::Property(baseSize, Rml::Unit::PX));
	}
	font = sdl::RmlFonts().GetFontFaceHandle("editor", Rml::Style::FontStyle::Normal, Rml::Style::FontWeight::Normal, (int)baseSize);
}

bool Gui::BeginFrame() {
	State& s = *state_;
	int width = 0, height = 0;
	if (s.inFrame || !ui::BeginEditorFrame(width, height)) { return false; }
	if (s.view && s.sdlWindow != sdl::EditorWindow()) { s.CloseView(); } // (ウィンドウを開き直した)
	if (!s.view && !s.OpenView(width, height)) {
		s.CloseView();
		ui::EndEditorFrame();
		return false;
	}
	s.UpdateFont();
	s.ReadInput(width, height);
	s.StartFrame();
	return true;
}

void State::StartFrame() {
	inFrame = true;
	drawn.swap(drawing);
	drawing.clear();
	stack.clear();
	window = nullptr;
	disabled.clear();
	fontSizes.clear();
	textColors.clear();
	last = {};
	next = {};
	nextWindow = {};
	popupDepth = 0;
	hoveredBefore = std::exchange(hoveredId, 0);
	cursor = Cursor::Arrow;
	// 前のフレームで書かれなかった部品は、使い終わったことにする
	if (active.id != 0 && !active.alive) { active = {}; }
	activeBefore = active;
	active.alive = false;
	if (tipFrame < frame - 1) { tipId = 0; }
	focusables.swap(focusablesNow);
	focusablesNow.clear();
	work = { { 0, 0 }, io.display };
	windowsLayer.Start(root, {}, frame);

	hovered = io.MouseValid() ? HoveredAt(io.mouse) : nullptr;
	CloseStalePopups();
	const bool clicked = std::any_of(buttons.begin(), buttons.end(), [](const Button& b) { return b.clicked; });
	// (メニューバー・状態の帯・ドッキングの枠を押しても、使っているパネルは変えない)
	if (clicked && (hovered == nullptr || (hovered->root->kind != Window::Kind::Bar && (hovered->root->flags & WindowNoFocus) == 0 && !Blocked(*hovered)))) { Focus(hovered); }
	Wheel();
	if (drag.active && !buttons[MouseLeft].down && !buttons[MouseLeft].released) { drag = {}; }
	if (keys[(std::size_t)Key::Escape].pressed && drag.active) { drag = {}; }
}

void Gui::EndFrame() {
	State& s = *state_;
	if (!s.inFrame) { return; }
	s.inFrame = false;
	if (s.drag.active && s.buttons[MouseLeft].released) { s.drag = {}; }
	if (s.edit.id != 0 && s.edit.frame != s.frame) { s.StopEdit(); } // (欄が書かれなくなった)
	s.windowsLayer.Finish();
	if (s.focused != nullptr && s.focused->frame != s.frame) { s.FocusFallback(); }
	const Rml::Vector2i size((int)s.io.display.x, (int)s.io.display.y);
	s.view->Update(size);
	if (s.PlaceEdit()) { s.view->Update(size); }
	s.view->Draw();
	s.ApplyCursor();
	ui::EndEditorFrame();
}

// カーソルの形 (マウスがエディターのウィンドウにある間だけ変える。ほかのウィンドウの形は変えない)
void State::ApplyCursor() {
	if (SDL_GetMouseFocus() != sdlWindow) {
		if (shownCursor != Cursor::Count && shownCursor != Cursor::Arrow) { SDL_SetCursor(SDL_GetDefaultCursor()); }
		shownCursor = Cursor::Count;
		return;
	}
	if (cursor == shownCursor) { return; }
	shownCursor = cursor;
	static constexpr std::array<SDL_SystemCursor, (std::size_t)Cursor::Count> shapes = {
		SDL_SYSTEM_CURSOR_DEFAULT, SDL_SYSTEM_CURSOR_TEXT, SDL_SYSTEM_CURSOR_MOVE, SDL_SYSTEM_CURSOR_NS_RESIZE, SDL_SYSTEM_CURSOR_EW_RESIZE,
		SDL_SYSTEM_CURSOR_NWSE_RESIZE, SDL_SYSTEM_CURSOR_NESW_RESIZE, SDL_SYSTEM_CURSOR_POINTER };
	SDL_Cursor*& shape = cursors[(std::size_t)cursor];
	if (shape == nullptr) { shape = SDL_CreateSystemCursor(shapes[(std::size_t)cursor]); }
	if (shape != nullptr) { SDL_SetCursor(shape); }
}

// ---------------------------------------------------------------------------
// ID
// ---------------------------------------------------------------------------
Id State::HashOf(std::string_view text, Id seed) {
	if (const std::size_t at = text.find("###"); at != std::string_view::npos) { text = text.substr(at); }
	Id hash = (seed ^ 0x811C9DC5u) * 16777619u;
	for (const char c : text) { hash = (hash ^ (unsigned char)c) * 16777619u; }
	return hash != 0 ? hash : 1;
}

Id State::Mix(Id a, Id b) {
	Id hash = (a ^ (b + 0x9E3779B9u + (a << 6) + (a >> 2))) * 16777619u;
	hash ^= hash >> 15;
	return hash != 0 ? hash : 1;
}

std::string_view State::Shown(std::string_view label) { return label.substr(0, label.find("##")); }

void Gui::PushID(std::string_view id) { state_->window->ids.push_back(state_->IdOf(id)); }
void Gui::PushID(int id) { state_->window->ids.push_back(State::Mix(state_->window->ids.back(), (Id)id)); }
void Gui::PopID() {
	auto& ids = state_->window->ids;
	if (ids.size() > 1) { ids.pop_back(); }
}
Id Gui::GetID(std::string_view id) const { return state_->IdOf(id); }

// ---------------------------------------------------------------------------
// どのウィンドウにマウスがあるか・フォーカス
// ---------------------------------------------------------------------------
Window* State::HoveredAt(Vec2 pos) const {
	Window* found = nullptr;
	for (Window* w : drawn) {
		if (w->kind == Window::Kind::Child || (w->flags & WindowNoInputs) != 0 || !w->rect.Contains(pos)) { continue; }
		if (found == nullptr || w->order >= found->order) { found = w; }
	}
	if (found != nullptr && found->kind == Window::Kind::Docked) { // 浮いている枠の縁は、大きさを変える所 (中のパネルに渡さない)
		const auto host = std::find_if(drawn.begin(), drawn.end(), [&](const Window* w) { return w->kind == Window::Kind::Bar && w->order == found->order - 1 && w->rect.Contains(pos); });
		if (host != drawn.end() && (*host)->order > 0 && !(*host)->rect.Grown(-kResizeGrip).Contains(pos)) { return *host; }
	}
	while (found != nullptr) { // 中の枠の、一番内側のもの
		const auto inner = std::find_if(drawn.rbegin(), drawn.rend(), [&](const Window* w) {
			return w->kind == Window::Kind::Child && w->parent == found && (w->flags & WindowNoInputs) == 0 && w->rect.Clipped(w->outerClip).Contains(pos);
		});
		if (inner == drawn.rend()) { break; }
		found = *inner;
	}
	return found;
}

bool State::Within(const Window* inner, const Window& outer) {
	for (; inner != nullptr; inner = inner->kind == Window::Kind::Child ? inner->parent : nullptr) {
		if (inner == &outer) { return true; }
	}
	return false;
}

void State::Focus(Window* target) {
	focused = target;
	if (target == nullptr) { return; }
	Window* top = target->root;
	if (top->kind == Window::Kind::Normal) { top->order = NextOrder(); }
	else if (top->kind == Window::Kind::Docked) { RaiseDock(top->key); }
}

// フォーカスのあったウィンドウが閉じた: 前に使っていたものに戻す
void State::FocusFallback() {
	Window* back = focused->restore;
	focused = nullptr;
	if (back != nullptr && back->frame == frame) { focused = back; }
}

void Gui::FocusWindow(std::string_view name) {
	State& s = *state_;
	const std::string key(KeyPart(name));
	DockSelect(key);
	const auto found = s.windows.find(State::HashOf(key, 0));
	if (found != s.windows.end() && found->second->frame >= s.frame - 1) { s.Focus(found->second.get()); }
	else { s.focusRequest = key; } // (まだ無ければ、出たときに)
}

void Gui::RaiseWindow() {
	Window& top = *state_->window->root;
	if (top.kind == Window::Kind::Normal) { top.order = state_->NextOrder(); }
}

bool Gui::IsWindowFocused() const { return State::Within(state_->focused, *state_->window); }
bool Gui::IsWindowHovered() const { return State::Within(state_->hovered, *state_->window) && !state_->Blocked(*state_->window); }
bool Gui::IsWindowActive() const { return state_->active.id != 0 && State::Within(state_->active.window, *state_->window); }
bool Gui::IsWindowAppearing() const { return state_->window->appeared == state_->frame; }
Vec2 Gui::WindowPos() const { return state_->window->rect.min; }
Vec2 Gui::WindowSize() const { return state_->window->rect.Size(); }
Rect Gui::WindowView() const { return state_->window->view; }
float Gui::ScrollX() const { return state_->window->scroll.x; }
float Gui::ScrollY() const { return state_->window->scroll.y; }
Vec2 Gui::ScrollMax() const { return state_->window->scrollMax; }
void Gui::SetScrollX(float x) { state_->window->wantScrollX = x; }
void Gui::SetScrollY(float y) { state_->window->wantScrollY = y; }
void Gui::ScrollHere(float ratio) {
	Window& w = *state_->window;
	const Rect& item = state_->last.rect;
	w.wantScrollY = std::floor(w.scroll.y + item.min.y + item.Height() * ratio - (w.view.min.y + w.view.Height() * ratio));
}
Rect Gui::Work() const { return state_->work; }

void Gui::NextWindowPos(Vec2 pos, When when) {
	state_->nextWindow.pos = pos;
	state_->nextWindow.posWhen = when;
}
void Gui::NextWindowSize(Vec2 size, When when) {
	state_->nextWindow.size = size;
	state_->nextWindow.sizeWhen = when;
}
void Gui::NextWindowLimits(Vec2 min, Vec2 max) {
	state_->nextWindow.min = min;
	state_->nextWindow.max = max;
}
void Gui::NextWindowFocus() { state_->nextWindow.focus = true; }

// ---------------------------------------------------------------------------
// ウィンドウ
// ---------------------------------------------------------------------------
Window& State::WindowOf(Id id, std::string_view name) {
	std::unique_ptr<Window>& slot = windows[id];
	if (!slot) {
		slot = std::make_unique<Window>(*this);
		slot->id = id;
		slot->key = KeyPart(name);
		slot->root = slot.get();
	}
	return *slot;
}

// ウィンドウを書き始める (位置と大きさ (rect) は、この後に決める)
void State::Enter(Window& w, Window::Kind kind, int flags) {
	if (w.frame != frame - 1 && w.frame != frame) {
		w.appeared = frame;
		// (ポップアップは、開くたびに頭から。パネル・タブの中身は、隠している間も送った所を覚えておく)
		const Window::Kind outer = kind == Window::Kind::Child ? window->root->kind : kind;
		if (outer == Window::Kind::Popup || outer == Window::Kind::Modal || outer == Window::Kind::Tooltip) { w.scroll = {}; }
	}
	w.kind = kind;
	w.flags = flags;
	w.frame = frame;
	w.parent = kind == Window::Kind::Child || kind == Window::Kind::Popup ? window : nullptr;
	w.root = kind == Window::Kind::Child ? window->root : &w;
	w.shown = true;
	w.fitX = w.fitY = false;
	w.ids.assign(1, w.id);
	w.parts = 0;
	w.anchor = 0;
	w.canvas = nullptr;
	w.cell = false;
	w.draw.clips_.clear();
	w.stretch.clear();
	w.flushRight.clear();
	stack.emplace_back(&w, last);
	window = &w;
}

// 枠の要素を置く (layer: 入れる所)
void State::OpenBox(Window& w, Layer& layer, std::string_view look) {
	w.box = &layer.Part(w.id, look, w.rect);
	if (layer.Created()) { w.chrome.Forget(); } // (枠を作り直したら、中の要素も無くなっている)
	w.box->SetLooks(Within(focused, *w.root) ? PartElement::Focus : 0u);
	w.chrome.Start(w.box, w.rect.min, frame);
	w.layer = &w.chrome;
	w.clip = w.rect.Clipped(w.outerClip);
	drawing.push_back(&w);
}

// 中身を書き始める。w.view: 中身の見える所 (枠・見出しを除いた所。送る棒はここで引く)
void State::StartContent(Window& w, Vec2 padding) {
	w.padding = padding;
	if (w.wantScrollX) { w.scroll.x = *w.wantScrollX; }
	if (w.wantScrollY) { w.scroll.y = *w.wantScrollY; }
	w.wantScrollX.reset();
	w.wantScrollY.reset();
	ScrollBars(w);
	w.scroll = Floor({ std::clamp(w.scroll.x, 0.f, w.scrollMax.x), std::clamp(w.scroll.y, 0.f, w.scrollMax.y) });

	w.content = &w.chrome.Part(Mix(w.id, 'v'), "view", w.view);
	if (w.chrome.Created()) { w.body.Forget(); }
	w.body.Start(w.content, w.view.min, frame);
	w.layer = &w.body;
	w.clip = w.view.Clipped(w.outerClip);
	w.canvas = nullptr;
	Layout& l = w.layout = {};
	l.start = l.cursor = l.previous = l.max = Floor(w.view.min + padding - w.scroll);
	l.right = w.view.max.x - padding.x;
	l.bottom = w.view.max.y - padding.y;
	w.contentStart = l.start;
	w.itemWidth = std::floor(w.fitX ? baseSize * 16 : w.rect.Width() * 0.65f);
}

// 送る棒 (前のフレームの中身の大きさで決める)
void State::ScrollBars(Window& w) {
	if ((w.flags & WindowNoScrollbar) != 0) { return; }
	const bool x = (w.flags & WindowHorizontalScroll) != 0 && w.scrollMax.x > 0, y = w.scrollMax.y > 0;
	const float size = metrics.scrollbar;
	const Rect outer = w.view;
	if (y) { w.view.max.x = (std::max)(w.view.max.x - size, w.view.min.x); }
	if (x) { w.view.max.y = (std::max)(w.view.max.y - size, w.view.min.y); }
	auto bar = [&](bool vertical) {
		const Rect track = vertical ? Rect(outer.max.x - size, w.view.min.y, outer.max.x, w.view.max.y) : Rect(w.view.min.x, outer.max.y - size, w.view.max.x, outer.max.y);
		const float length = vertical ? track.Height() : track.Width(), max = vertical ? w.scrollMax.y : w.scrollMax.x;
		float& scroll = vertical ? w.scroll.y : w.scroll.x;
		const float thumb = std::clamp(length * length / (length + max), (std::min)(kMinThumb, length), length), room = (std::max)(length - thumb, 1.f);
		const Id id = HashOf(vertical ? "#scrollY" : "#scrollX", w.id);
		bool over = false, held = false;
		const float at = (vertical ? io.mouse.y - track.min.y : io.mouse.x - track.min.x);
		const float place = std::clamp(scroll / max, 0.f, 1.f) * room;
		Press(track, id, over, held, ButtonLeft);
		if (held && active.frame == frame) { grab = at >= place && at < place + thumb ? at - place : thumb / 2; } // (つまみの外を押したら、そこへ)
		if (held) { scroll = std::round(std::clamp((at - grab) / room, 0.f, 1.f) * max); }
		const float start = std::floor(std::clamp(scroll / max, 0.f, 1.f) * room);
		Part("scroll", track, id, 0);
		Part("thumb", vertical ? Rect(track.min.x + 2, track.min.y + start, track.max.x - 2, track.min.y + start + thumb) : Rect(track.min.x + start, track.min.y + 2, track.min.x + start + thumb, track.max.y - 2),
			id, 1, Looks(over, held));
	};
	if (y) { bar(true); }
	if (x) { bar(false); }
}

void State::FinishContent(Window& w) {
	const Layout& l = w.layout;
	w.body.Finish();
	w.contentSize = { std::ceil(l.max.x - w.contentStart.x), std::ceil(l.max.y - w.contentStart.y) };
	if (w.fitX || w.fitY) { Fit(w); }
	const Vec2 room = w.view.Size() - w.padding * 2;
	w.scrollMax = { (std::max)(w.contentSize.x - room.x, 0.f), (std::max)(w.contentSize.y - room.y, 0.f) };
	w.chrome.Finish();
	w.layer = nullptr;
}

// 大きさを中身に合わせて、置く所を決め直す
void State::Fit(Window& w) {
	const Vec2 before = w.view.Size();
	const Vec2 frameSize = w.rect.Size() - before; // 枠・見出し・送る棒
	Vec2 size = w.rect.Size();
	if (w.fitX) { size.x = w.contentSize.x + w.padding.x * 2 + frameSize.x; }
	if (w.fitY) { size.y = w.contentSize.y + w.padding.y * 2 + frameSize.y; }
	size = { std::clamp(size.x, w.min.x, (std::max)(w.min.x, w.max.x)), std::clamp(size.y, w.min.y, (std::max)(w.min.y, w.max.y)) };
	const float tallest = io.display.y - 8;
	if (size.y > tallest) { // (画面に入らなければ、縦に送る)
		if (w.fitX && w.scrollMax.y <= 0) { size.x += metrics.scrollbar; }
		size.y = tallest;
	}
	size = { std::ceil((std::min)(size.x, io.display.x - 8)), std::ceil(size.y) };
	Vec2 pos = w.rect.min;
	if (w.kind == Window::Kind::Modal) { pos = (io.display - size) * 0.5f; }
	else if (w.kind == Window::Kind::Tooltip) { pos = PlaceTip(size); }
	else if (w.kind == Window::Kind::Popup) { pos = PlaceBeside(size, w.beside, w.below); }
	pos = Floor(pos);

	const Vec2 grow = size - w.rect.Size();
	w.view.max += grow;
	const Vec2 moved = pos - w.rect.min;
	w.rect = Rect(pos, pos + size);
	w.view = w.view.Moved(moved);
	w.box->SetPlace(w.rect);
	w.content->SetPlace(w.view.Moved({ -w.rect.min.x, -w.rect.min.y }));
	// 右端がこれで決まったので、幅いっぱいのものを伸ばし、右に寄せるものを寄せる
	const float right = w.view.Width() - w.padding.x;
	for (const Window::Late& item : w.stretch) { item.element->SetPlace({ item.rect.min.x, item.rect.min.y, (item.chrome ? w.rect.Width() - item.rect.max.x : right), item.rect.max.y }); }
	for (const Window::Late& item : w.flushRight) {
		const float to = item.chrome ? w.rect.Width() - item.rect.max.x : right;
		item.element->SetPlace({ to - item.rect.Width(), item.rect.min.y, to, item.rect.max.y });
	}
}

// 縁を持って大きさを変える。変えていれば true
bool State::ResizeByEdges(Id id, Rect& rect, Vec2 min) {
	constexpr float g = kResizeGrip;
	class Handle {
	public:
		int sides; // 1: 左・2: 右・4: 上・8: 下
		Cursor cursor;
	};
	static constexpr std::array<Handle, 8> handles{ { { 5, Cursor::ResizeNWSE }, { 6, Cursor::ResizeNESW }, { 9, Cursor::ResizeNESW }, { 10, Cursor::ResizeNWSE },
		{ 1, Cursor::ResizeEW }, { 2, Cursor::ResizeEW }, { 4, Cursor::ResizeNS }, { 8, Cursor::ResizeNS } } };
	bool changed = false;
	for (const Handle& handle : handles) {
		const bool corner = handle.sides != 1 && handle.sides != 2 && handle.sides != 4 && handle.sides != 8;
		const float size = corner ? g * 3 : g;
		Rect area = rect;
		if ((handle.sides & 1) != 0) { area.max.x = rect.min.x + size; }
		if ((handle.sides & 2) != 0) { area.min.x = rect.max.x - size; }
		if ((handle.sides & 4) != 0) { area.max.y = rect.min.y + size; }
		if ((handle.sides & 8) != 0) { area.min.y = rect.max.y - size; }
		// (角は、縁に近い所だけ。中の部品を押せるように)
		if (corner && !(io.mouse.x < rect.min.x + g || io.mouse.x >= rect.max.x - g || io.mouse.y < rect.min.y + g || io.mouse.y >= rect.max.y - g) && active.id != Mix(id, (Id)handle.sides)) { continue; }
		bool over = false, held = false;
		Press(area, Mix(id, (Id)handle.sides), over, held, ButtonLeft);
		if (over || held) { cursor = handle.cursor; }
		if (!held) { continue; }
		if ((handle.sides & 1) != 0) { rect.min.x = (std::min)(rect.min.x + io.mouseDelta.x, rect.max.x - min.x); }
		if ((handle.sides & 2) != 0) { rect.max.x = (std::max)(rect.max.x + io.mouseDelta.x, rect.min.x + min.x); }
		if ((handle.sides & 4) != 0) { rect.min.y = (std::min)(rect.min.y + io.mouseDelta.y, rect.max.y - min.y); }
		if ((handle.sides & 8) != 0) { rect.max.y = (std::max)(rect.max.y + io.mouseDelta.y, rect.min.y + min.y); }
		changed = changed || io.mouseDelta != Vec2();
	}
	return changed;
}

// 見出し (題・閉じるボタン)。closed: 閉じるボタンを押したら false にする
void State::TitleBar(Window& w, bool* open) {
	const float height = FrameHeight();
	const Rect bar(w.rect.min.x + 1, w.rect.min.y + 1, w.rect.max.x - 1, w.rect.min.y + 1 + height);
	const Id id = HashOf("#title", w.id);
	bool over = false, held = false;
	const Rect close(bar.max.x - height, bar.min.y, bar.max.x, bar.max.y);
	if (open != nullptr && w.appeared != frame) {
		const Id closeId = HashOf("#close", w.id);
		if (Press(close, closeId, over, held)) { *open = false; }
	}
	const bool closeOver = over, closeHeld = held;
	Press(bar, id, over, held);
	if (held && w.kind == Window::Kind::Normal && (w.flags & WindowNoMove) == 0 && io.mouseDelta != Vec2()) {
		w.rect = w.rect.Moved(io.mouseDelta);
		dirty = true;
	}
	PartElement& title = Part("title", bar, id, 0, Within(focused, w) ? PartElement::Focus : 0u);
	title.SetText(Fit(w.title, w.fitX ? FLT_MAX : bar.Width() - metrics.framePadding.x * 2 - (open != nullptr ? height : 0)), { bar.min.x + metrics.framePadding.x, bar.min.y + metrics.framePadding.y });
	Late(w, w.stretch, title, bar, true);
	if (open != nullptr) {
		PartElement& mark = Part("title-close", close, id, 1, Looks(closeOver, closeHeld));
		Late(w, w.flushRight, mark, close, true);
	}
	w.view.min.y = bar.max.y;
	if (w.fitX) { titleWidth = TextWidth(w.title) + metrics.framePadding.x * 2 + (open != nullptr ? height : 0); }
}

// 大きさが決まったら、右端まで伸ばす・右端に寄せるもの
void State::Late(Window& w, std::vector<Window::Late>& list, PartElement& element, const Rect& rect, bool chrome) {
	if (!w.fitX) { return; }
	// (chrome: 右端からの距離を max.x に入れておく。中身のものは、余白の内側の右端にそろえる)
	const Vec2 base = chrome ? w.rect.min : w.view.min;
	Rect local = rect.Moved({ -base.x, -base.y });
	if (chrome) {
		const float width = local.Width();
		local.max.x = w.rect.max.x - rect.max.x;
		if (&list == &w.flushRight) { local.min.x = local.max.x - width; }
	}
	list.push_back({ &element, local, chrome });
}

bool Gui::Begin(std::string_view name, bool* open, int flags) {
	State& s = *state_;
	Window& w = s.WindowOf(State::HashOf(KeyPart(name), 0), name);
	w.title = State::Shown(name);
	const NextWindow given = std::exchange(s.nextWindow, {});
	const State::Docked docked = s.DockedPlace(w.key);
	s.Enter(w, docked.docked ? Window::Kind::Docked : Window::Kind::Normal, flags);
	w.outerClip = { { 0, 0 }, s.io.display };
	const bool appearing = w.appeared == s.frame;
	if (given.focus || s.focusRequest == w.key) {
		s.focusRequest.clear();
		if (docked.docked) { DockSelect(w.key); }
		s.Focus(&w);
	}
	if (docked.docked) {
		if (!docked.shown) {
			w.shown = false;
			w.appeared = -1;
			w.frame = s.frame - 2; // (前に出たときに、出たことにする)
			return false;
		}
		w.rect = docked.rect;
		w.order = docked.order;
		s.OpenBox(w, s.windowsLayer, "panel");
		w.view = w.rect;
		s.StartContent(w, s.metrics.windowPadding);
		w.box->SetOrder(w.order);
		return true;
	}

	// 浮いているウィンドウ
	const bool known = w.placed || s.places.contains(w.key);
	if (!w.placed) {
		if (const auto saved = s.places.find(w.key); saved != s.places.end()) { w.rect = saved->second; }
		w.placed = true;
		w.order = s.NextOrder();
	}
	auto wanted = [&](When when) { return when == When::Always || (when == When::Appearing && appearing) || (when == When::First && !known); };
	Vec2 pos = w.rect.min, size = w.rect.Size();
	if (given.size && wanted(given.sizeWhen)) { size = *given.size; }
	w.fitX = (flags & WindowAutoSize) != 0 || (given.size && given.size->x == 0);
	w.fitY = (flags & WindowAutoSize) != 0 || (given.size && given.size->y == 0);
	if (w.fitX) { size.x = appearing ? s.baseSize * 20 : w.rect.Width(); }
	if (w.fitY) { size.y = appearing ? s.baseSize * 10 : w.rect.Height(); }
	w.min = given.min.value_or(Vec2(32, 32));
	w.max = given.max.value_or(s.io.display);
	const bool decorated = (flags & WindowNoTitle) == 0;
	if (given.pos && wanted(given.posWhen)) { pos = *given.pos; }
	else if (!known) { pos = (s.io.display - size) * 0.5f; }
	if (decorated) { // (見出しが画面の外に出て、つかめなくならないように)
		pos.x = std::clamp(pos.x, (std::min)(0.f, 80 - size.x), (std::max)(s.io.display.x - 80, 0.f));
		pos.y = std::clamp(pos.y, 0.f, (std::max)(s.io.display.y - 24, 0.f));
	}
	pos = Floor(pos);
	w.rect = { pos, pos + Floor(size) };
	if (appearing && (flags & (WindowNoFocusOnAppear | WindowNoFocus)) == 0) {
		w.order = s.NextOrder();
		w.restore = s.focused;
		s.Focus(&w);
	}
	s.OpenBox(w, s.windowsLayer, decorated ? "window" : "popup");
	if ((flags & WindowNoResize) == 0 && !w.fitX && !w.fitY && s.ResizeByEdges(w.id, w.rect, { 120, 80 })) { s.dirty = true; }
	w.chrome.Start(w.box, w.rect.min, s.frame); // (左・上の縁を動かしたら、中のものの元も動く)
	w.view = w.rect.Grown(-1);
	s.titleWidth = 0;
	if (decorated) { s.TitleBar(w, open); }
	w.box->SetPlace(w.rect);
	if ((flags & WindowNoSave) == 0) { s.places[w.key] = w.rect; }
	s.StartContent(w, s.metrics.windowPadding);
	w.box->SetOrder(w.order);
	w.layout.max.x = (std::max)(w.layout.max.x, w.layout.start.x + s.titleWidth - w.padding.x * 2);
	return true;
}

void State::Leave() {
	last = stack.back().second;
	stack.pop_back();
	window = stack.empty() ? nullptr : stack.back().first;
}

void Gui::End() {
	State& s = *state_;
	if (s.window->shown) { s.FinishContent(*s.window); }
	s.Leave();
}

bool Gui::BeginChild(std::string_view name, Vec2 size, int childFlags, int flags) {
	State& s = *state_;
	Window& parent = *s.window;
	const Id id = s.IdOf(name);
	const NextWindow given = std::exchange(s.nextWindow, {});
	const Vec2 room = Avail();
	if (size.x <= 0) { size.x = (std::max)(room.x + size.x, 4.f); }
	if (size.y <= 0) { size.y = (std::max)(room.y + size.y, 4.f); }
	size = Floor(size);
	const Vec2 at = parent.layout.cursor;
	s.Advance(size);
	Window& w = s.WindowOf(id, name);
	s.Enter(w, Window::Kind::Child, flags);
	w.outerClip = parent.clip;
	w.rect = { at, at + size };
	w.order = parent.order;
	parent.canvas = nullptr;
	if (given.focus) { s.Focus(&w); }
	const bool framed = (childFlags & ChildBorder) != 0;
	s.OpenBox(w, *parent.layer, framed ? "child framed" : "child");
	w.view = framed ? w.rect.Grown(-1) : w.rect;
	s.StartContent(w, framed ? s.metrics.windowPadding : Vec2());
	return w.rect.Overlaps(parent.clip);
}

void Gui::EndChild() {
	State& s = *state_;
	Window& w = *s.window;
	s.FinishContent(w);
	s.Leave();
	// (この後の「直前の部品」は、枠全体)
	s.last = {};
	s.last.id = w.id;
	s.last.rect = w.rect;
	s.last.window = s.window;
	s.last.over = s.io.MouseValid() && State::Within(s.hovered, w) && !s.Blocked(w);
}

void State::Wheel() {
	if ((io.wheel == 0 && io.wheelX == 0) || io.ctrl || hovered == nullptr || Blocked(*hovered)) { return; }
	const bool same = wheelWindow != nullptr && wheelWindow->frame >= frame - 1 && time - wheelTime < kWheelHold && stillSince < wheelStart;
	const Vec2 amount = io.shift ? Vec2(io.wheel + io.wheelX, 0) : Vec2(io.wheelX, io.wheel);
	auto turns = [&](const Window& w) { return (amount.y != 0 && w.scrollMax.y > 0) || (amount.x != 0 && w.scrollMax.x > 0 && (w.flags & WindowHorizontalScroll) != 0); };
	Window* target = same ? wheelWindow : hovered;
	while (target->kind == Window::Kind::Child && ((target->flags & WindowNoWheel) != 0 || !turns(*target))) { target = target->parent; }
	if ((target->flags & WindowNoWheel) != 0 || !turns(*target)) { return; }
	const Vec2 step((std::min)(5 * baseSize, target->view.Width() * 0.67f), (std::min)(5 * baseSize, target->view.Height() * 0.67f));
	target->scroll = { std::clamp(target->scroll.x - std::round(amount.x * step.x), 0.f, target->scrollMax.x), std::clamp(target->scroll.y - std::round(amount.y * step.y), 0.f, target->scrollMax.y) };
	if (!same) { wheelStart = time; }
	wheelWindow = target;
	wheelTime = time;
}

// ---------------------------------------------------------------------------
// 並べ方 (行は、部品の高さで決まる。同じ行に続けるときは、文字の高さをそろえる)
// ---------------------------------------------------------------------------
void State::Advance(Vec2 size, float baseline) {
	Layout& l = window->layout;
	const float shift = baseline >= 0 ? (std::max)(l.baseline - baseline, 0.f) : 0;
	const float top = l.sameLine ? l.previous.y : l.cursor.y;
	const float height = (std::max)(l.lineHeight, l.cursor.y - top + size.y + shift);
	l.previous = { l.cursor.x + size.x, top };
	l.cursor = { std::floor(l.start.x + l.indent), std::floor(top + height + metrics.itemSpacing.y) };
	l.max = { (std::max)(l.max.x, l.previous.x), (std::max)(l.max.y, l.cursor.y - metrics.itemSpacing.y) };
	l.previousLineHeight = height;
	l.lineHeight = 0;
	l.previousBaseline = (std::max)(l.baseline, baseline);
	l.baseline = 0;
	l.sameLine = false;
}

void Gui::SameLine(float x, float spacing) {
	Window& w = *state_->window;
	Layout& l = w.layout;
	if (x != 0) { l.cursor.x = w.rect.min.x - w.scroll.x + x + (std::max)(spacing, 0.f); }
	else { l.cursor.x = l.previous.x + (spacing < 0 ? state_->metrics.itemSpacing.x : spacing); }
	l.cursor.y = l.previous.y;
	l.lineHeight = l.previousLineHeight;
	l.baseline = l.previousBaseline;
	l.sameLine = true;
}

void Gui::SameLineIfFits(float width, float spacing) {
	const Layout& l = state_->window->layout;
	if (l.previous.x <= l.start.x + l.indent) { return; }
	SameLine(0, spacing);
	if (Avail().x < width) { NewLine(); }
}

void Gui::NewLine() {
	Layout& l = state_->window->layout;
	l.sameLine = false;
	state_->Advance({ 0, l.lineHeight > 0 ? 0 : FontSize() });
}

void Gui::Dummy(Vec2 size) {
	const Vec2 at = state_->window->layout.cursor;
	state_->Advance(size);
	state_->Item({ at, at + size }, 0);
}

void Gui::Indent(float width) {
	Layout& l = state_->window->layout;
	l.indent += width != 0 ? width : state_->metrics.indent;
	l.cursor.x = l.start.x + l.indent;
}
void Gui::Unindent(float width) { Indent(width != 0 ? -width : -state_->metrics.indent); }

void Gui::AlignText() {
	Layout& l = state_->window->layout;
	l.lineHeight = (std::max)(l.lineHeight, FrameHeight());
	l.baseline = (std::max)(l.baseline, state_->metrics.framePadding.y);
}

void Gui::NextItemWidth(float width) { state_->next.width = width; }

float State::ItemWidth() {
	float width = next.width.value_or(window->itemWidth);
	next.width.reset();
	if (width < 0) { width = (std::max)(window->layout.right - window->layout.cursor.x + width, 1.f); }
	return std::floor(width);
}

Vec2 State::ItemSize(Vec2 size, Vec2 fallback) const {
	const Layout& l = window->layout;
	if (size.x == 0) { size.x = fallback.x; }
	else if (size.x < 0) { size.x = (std::max)(l.right - l.cursor.x + size.x, 4.f); }
	if (size.y == 0) { size.y = fallback.y; }
	else if (size.y < 0) { size.y = (std::max)(l.bottom - l.cursor.y + size.y, 4.f); }
	return size;
}

Vec2 Gui::CursorPos() const { return state_->window->layout.cursor; }
void Gui::SetCursorPos(Vec2 pos) {
	Layout& l = state_->window->layout;
	l.cursor = pos;
	l.max = { (std::max)(l.max.x, pos.x), (std::max)(l.max.y, pos.y) };
}
float Gui::CursorX() const { return state_->window->layout.cursor.x - state_->window->rect.min.x + state_->window->scroll.x; }
void Gui::SetCursorX(float x) {
	Window& w = *state_->window;
	SetCursorPos({ w.rect.min.x - w.scroll.x + x, w.layout.cursor.y });
}

Vec2 Gui::Avail() const {
	const Layout& l = state_->window->layout;
	return { l.right - l.cursor.x, l.bottom - l.cursor.y };
}

void Gui::PushWrap(float x) {
	Window& w = *state_->window;
	w.wraps.push_back(w.layout.wrap);
	w.layout.wrap = x > 0 ? w.rect.min.x - w.scroll.x + x : 0;
}
void Gui::PopWrap() {
	Window& w = *state_->window;
	if (w.wraps.empty()) { return; }
	w.layout.wrap = w.wraps.back();
	w.wraps.pop_back();
}

float Gui::FontSize() const { return state_->CurrentSize(); }
float Gui::LineStep() const { return FontSize() + state_->metrics.itemSpacing.y; }
float State::FrameHeight() const { return baseSize + metrics.framePadding.y * 2; }
float Gui::FrameHeight() const { return state_->FrameHeight(); }
float Gui::FrameStep() const { return FrameHeight() + state_->metrics.itemSpacing.y; }
const Metrics& Gui::Style() const { return state_->metrics; }

void Gui::PushFontSize(float size) {
	State& s = *state_;
	s.fontSizes.push_back(std::clamp(std::round(size), 6.f, 96.f));
	s.textFont = sdl::RmlFonts().GetFontFaceHandle("editor-text", Rml::Style::FontStyle::Normal, Rml::Style::FontWeight::Normal, (int)s.fontSizes.back());
}
void Gui::PopFontSize() {
	State& s = *state_;
	if (!s.fontSizes.empty()) { s.fontSizes.pop_back(); }
	if (!s.fontSizes.empty()) { s.textFont = sdl::RmlFonts().GetFontFaceHandle("editor-text", Rml::Style::FontStyle::Normal, Rml::Style::FontWeight::Normal, (int)s.fontSizes.back()); }
}

float State::TextWidth(std::string_view text) const { return sdl::RmlFonts().TextWidth(CurrentFont(), text); }

Vec2 State::TextSize(std::string_view text) const {
	Vec2 size(0, CurrentSize());
	for (std::size_t start = 0;;) {
		const std::size_t end = text.find('\n', start);
		size.x = (std::max)(size.x, TextWidth(text.substr(start, end == std::string_view::npos ? end : end - start)));
		if (end == std::string_view::npos) { break; }
		start = end + 1;
		size.y += LineStepOf(CurrentSize());
	}
	size.x = std::ceil(size.x);
	return size;
}

Vec2 Gui::TextSize(std::string_view text, bool label) const { return state_->TextSize(label ? State::Shown(text) : text); }
float Gui::TextWidth(std::string_view text) const { return state_->TextWidth(text); }
std::string Gui::Fit(std::string_view text, float width) const { return state_->Fit(text, width); }
int Gui::FontVersion() const { return state_->fontGeneration * 128 + (int)state_->CurrentSize(); }

std::string State::Fit(std::string_view text, float width) const {
	if (TextWidth(text) <= width) { return std::string(text); }
	constexpr std::string_view dots = "\xE2\x80\xA6"; // …
	const float room = width - TextWidth(dots);
	float used = 0;
	std::size_t end = 0;
	for (std::size_t i = 0; i < text.size();) {
		const std::size_t from = i;
		sdl::NextCodePoint(text, i);
		used += TextWidth(text.substr(from, i - from));
		if (used > room) { break; }
		end = i;
	}
	return std::string(text.substr(0, end)) + std::string(dots);
}

// 幅 width で折り返した行 (改行でも分ける)。英語は、できるだけ空白で折り返す
std::vector<std::string_view> State::Wrap(std::string_view text, float width) const {
	std::vector<std::string_view> lines;
	std::size_t start = 0, space = std::string_view::npos;
	float used = 0;
	auto finish = [&](std::size_t end, std::size_t resume) {
		lines.push_back(text.substr(start, end - start));
		start = resume;
		space = std::string_view::npos;
		used = 0;
	};
	for (std::size_t i = 0; i < text.size();) {
		const std::size_t from = i;
		const char32_t c = sdl::NextCodePoint(text, i);
		if (c == U'\n') {
			finish(from, i);
			continue;
		}
		if (c == U' ') { space = from; }
		used += TextWidth(text.substr(from, i - from));
		if (width <= 0 || used <= width || from == start) { continue; }
		if (c == U' ') { finish(from, i); }
		else if (space != std::string_view::npos && space > start && c < 0x2E80) {
			finish(space, space + 1);
			i = start;
		}
		else {
			finish(from, from);
			i = from;
		}
	}
	lines.push_back(text.substr(start));
	return lines;
}

RowRange Gui::BeginRows(int count, float height) {
	State& s = *state_;
	TableState* t = s.TableHere();
	if (t != nullptr) {
		if (!t->laidOut) { s.LayoutTable(*t, false); }
		s.FinishRow(*t);
	}
	if (height <= 0) { height = t != nullptr ? s.baseSize + s.metrics.cellPadding.y * 2 : LineStep(); }
	const Window& w = *s.window;
	const float top = t != nullptr ? t->rowBottom : w.layout.cursor.y;
	RowRange range;
	range.first = std::clamp((int)std::floor((w.clip.min.y - top) / height), 0, count);
	range.last = std::clamp((int)std::ceil((w.clip.max.y - top) / height), range.first, count);
	s.rows.push_back({ count, height, top, t != nullptr ? t->row : 0 });
	if (t != nullptr) {
		t->rowBottom = top + (float)range.first * height;
		t->row += range.first;
	}
	else { SetCursorPos({ w.layout.cursor.x, top + (float)range.first * height }); }
	return range;
}

void Gui::EndRows() {
	State& s = *state_;
	const State::Rows rows = s.rows.back();
	s.rows.pop_back();
	if (TableState* t = s.TableHere(); t != nullptr) {
		s.FinishRow(*t);
		t->rowBottom = rows.top + (float)rows.count * rows.height;
		t->row = rows.row + rows.count;
		return;
	}
	Layout& l = s.window->layout;
	l.cursor.y = rows.top + (float)rows.count * rows.height;
	l.max.y = (std::max)(l.max.y, l.cursor.y - s.metrics.itemSpacing.y);
	l.sameLine = false;
	l.lineHeight = l.baseline = 0;
}

// ---------------------------------------------------------------------------
// 使えない部品・文字の色・覚えること
// ---------------------------------------------------------------------------
void Gui::BeginDisabled(bool disabled) { state_->disabled.push_back(state_->IsDisabled() || disabled); }
void Gui::EndDisabled() {
	if (!state_->disabled.empty()) { state_->disabled.pop_back(); }
}

void Gui::PushTextColor(ColorA color) { state_->textColors.push_back(color); }
void Gui::PopTextColor() {
	if (!state_->textColors.empty()) { state_->textColors.pop_back(); }
}

void Gui::MarkDirty() { state_->dirty = true; }
bool Gui::TakeDirty() { return std::exchange(state_->dirty, false); }

CanvasElement& State::CanvasOf(Window& w) {
	if (w.canvas == nullptr) { w.canvas = &w.layer->Canvas(Mix(Mix(w.ids.back(), w.anchor), 0x40000000u + (Id)++w.parts)); }
	return *w.canvas;
}
DrawList& Gui::Draw() { return state_->window->draw; }

Vec2 State::PlaceTip(Vec2 size) const {
	// マウスの右下。入らなければ上・左へ
	Vec2 pos = tipAt + Vec2(14, 18);
	if (pos.x + size.x > io.display.x - 4) { pos.x = io.display.x - 4 - size.x; }
	if (pos.y + size.y > io.display.y - 4) { pos.y = tipAt.y - 8 - size.y; }
	return { (std::max)(pos.x, 4.f), (std::max)(pos.y, 4.f) };
}

void Gui::BeginTooltip() {
	State& s = *state_;
	s.tips = s.tipsFrame == s.frame ? s.tips + 1 : 0; // (同じフレームに 2 つ目を出したら、別のウィンドウにして、上に重ねる)
	s.tipsFrame = s.frame;
	Window& w = s.WindowOf(State::Mix(State::HashOf("#tooltip", 0), (Id)s.tips), "#tooltip");
	if (w.frame != s.frame - 1) { w.rect = { {}, { s.baseSize * 20, s.baseSize * 4 } }; }
	s.tipAt = s.io.MouseValid() ? s.io.mouse : Vec2(8, 8);
	s.Enter(w, Window::Kind::Tooltip, WindowNoTitle | WindowNoInputs | WindowAutoSize | WindowNoScrollbar);
	w.outerClip = { { 0, 0 }, s.io.display };
	w.fitX = w.fitY = true;
	w.min = {};
	w.max = s.io.display;
	w.order = kTipOrder + s.tips;
	s.OpenBox(w, s.windowsLayer, "tooltip");
	w.view = w.rect.Grown(-1);
	s.StartContent(w, s.metrics.windowPadding);
	w.box->SetOrder(w.order);
	PushWrap(s.baseSize * kMaxTipWidth);
}

void Gui::EndTooltip() {
	PopWrap();
	End();
}

void Gui::SetTooltip(std::string_view text) {
	if (text.empty()) { return; }
	BeginTooltip();
	Text(text);
	EndTooltip();
}

} // namespace tmg::gui
