// 譜面エディターの画面の部品: マウス・キー・文字の入力
#include "Gui/GuiInternal.h"

#include <algorithm>
#include <cmath>

namespace tmg::gui {

namespace {

constexpr double kDoubleClickTime = 0.3; // 2 回続けて押したとみなす秒
constexpr float kDoubleClickMove = 6;
constexpr float kStill = 3; // ほとんど動かしていないとみなす px

constexpr std::array<const char*, (std::size_t)Key::Count> kKeyNames = {
	"None", "Tab", "LeftArrow", "RightArrow", "UpArrow", "DownArrow", "PageUp", "PageDown", "Home", "End", "Insert", "Delete", "Backspace", "Space", "Enter", "Escape",
	"LeftCtrl", "LeftShift", "LeftAlt", "LeftSuper", "RightCtrl", "RightShift", "RightAlt", "RightSuper", "Menu",
	"0", "1", "2", "3", "4", "5", "6", "7", "8", "9",
	"A", "B", "C", "D", "E", "F", "G", "H", "I", "J", "K", "L", "M", "N", "O", "P", "Q", "R", "S", "T", "U", "V", "W", "X", "Y", "Z",
	"F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12", "F13", "F14", "F15", "F16", "F17", "F18", "F19", "F20", "F21", "F22", "F23", "F24",
	"Apostrophe", "Comma", "Minus", "Period", "Slash", "Semicolon", "Equal", "LeftBracket", "Backslash", "RightBracket", "GraveAccent",
	"CapsLock", "ScrollLock", "NumLock", "PrintScreen", "Pause",
	"Keypad0", "Keypad1", "Keypad2", "Keypad3", "Keypad4", "Keypad5", "Keypad6", "Keypad7", "Keypad8", "Keypad9",
	"KeypadDecimal", "KeypadDivide", "KeypadMultiply", "KeypadSubtract", "KeypadAdd", "KeypadEnter", "KeypadEqual",
	"AppBack", "AppForward", "Oem102",
};

Key Offset(Key first, int by) { return (Key)((int)first + by); }

// 文字のキーは配列に合わせた文字で、記号は (配列で文字が変わるので) 場所で決める
Key FromSdl(SDL_Keycode code, SDL_Scancode scan) {
	switch (scan) {
	case SDL_SCANCODE_KP_0: return Key::Keypad0;
	case SDL_SCANCODE_KP_PERIOD: return Key::KeypadDecimal;
	case SDL_SCANCODE_KP_DIVIDE: return Key::KeypadDivide;
	case SDL_SCANCODE_KP_MULTIPLY: return Key::KeypadMultiply;
	case SDL_SCANCODE_KP_MINUS: return Key::KeypadSubtract;
	case SDL_SCANCODE_KP_PLUS: return Key::KeypadAdd;
	case SDL_SCANCODE_KP_ENTER: return Key::KeypadEnter;
	case SDL_SCANCODE_KP_EQUALS: return Key::KeypadEqual;
	default: break;
	}
	if (scan >= SDL_SCANCODE_KP_1 && scan <= SDL_SCANCODE_KP_9) { return Offset(Key::Keypad1, scan - SDL_SCANCODE_KP_1); }
	if (code >= SDLK_0 && code <= SDLK_9) { return Offset(Key::D0, (int)(code - SDLK_0)); }
	if (code >= SDLK_A && code <= SDLK_Z) { return Offset(Key::A, (int)(code - SDLK_A)); }
	if (code >= SDLK_F1 && code <= SDLK_F12) { return Offset(Key::F1, (int)(code - SDLK_F1)); }
	if (code >= SDLK_F13 && code <= SDLK_F24) { return Offset(Key::F13, (int)(code - SDLK_F13)); }
	switch (code) {
	case SDLK_TAB: return Key::Tab;
	case SDLK_LEFT: return Key::LeftArrow;
	case SDLK_RIGHT: return Key::RightArrow;
	case SDLK_UP: return Key::UpArrow;
	case SDLK_DOWN: return Key::DownArrow;
	case SDLK_PAGEUP: return Key::PageUp;
	case SDLK_PAGEDOWN: return Key::PageDown;
	case SDLK_HOME: return Key::Home;
	case SDLK_END: return Key::End;
	case SDLK_INSERT: return Key::Insert;
	case SDLK_DELETE: return Key::Delete;
	case SDLK_BACKSPACE: return Key::Backspace;
	case SDLK_SPACE: return Key::Space;
	case SDLK_RETURN: return Key::Enter;
	case SDLK_ESCAPE: return Key::Escape;
	case SDLK_COMMA: return Key::Comma;
	case SDLK_PERIOD: return Key::Period;
	case SDLK_SEMICOLON: return Key::Semicolon;
	case SDLK_CAPSLOCK: return Key::CapsLock;
	case SDLK_SCROLLLOCK: return Key::ScrollLock;
	case SDLK_NUMLOCKCLEAR: return Key::NumLock;
	case SDLK_PRINTSCREEN: return Key::PrintScreen;
	case SDLK_PAUSE: return Key::Pause;
	case SDLK_LCTRL: return Key::LeftCtrl;
	case SDLK_LSHIFT: return Key::LeftShift;
	case SDLK_LALT: return Key::LeftAlt;
	case SDLK_LGUI: return Key::LeftSuper;
	case SDLK_RCTRL: return Key::RightCtrl;
	case SDLK_RSHIFT: return Key::RightShift;
	case SDLK_RALT: return Key::RightAlt;
	case SDLK_RGUI: return Key::RightSuper;
	case SDLK_APPLICATION: return Key::Menu;
	case SDLK_AC_BACK: return Key::AppBack;
	case SDLK_AC_FORWARD: return Key::AppForward;
	default: break;
	}
	switch (scan) {
	case SDL_SCANCODE_GRAVE: return Key::GraveAccent;
	case SDL_SCANCODE_MINUS: return Key::Minus;
	case SDL_SCANCODE_EQUALS: return Key::Equal;
	case SDL_SCANCODE_LEFTBRACKET: return Key::LeftBracket;
	case SDL_SCANCODE_RIGHTBRACKET: return Key::RightBracket;
	case SDL_SCANCODE_NONUSBACKSLASH: return Key::Oem102;
	case SDL_SCANCODE_BACKSLASH: return Key::Backslash;
	case SDL_SCANCODE_SEMICOLON: return Key::Semicolon;
	case SDL_SCANCODE_APOSTROPHE: return Key::Apostrophe;
	case SDL_SCANCODE_COMMA: return Key::Comma;
	case SDL_SCANCODE_PERIOD: return Key::Period;
	case SDL_SCANCODE_SLASH: return Key::Slash;
	default: return Key::None;
	}
}

// 押すと文字になるキーか (修飾キーなし・Shift だけのとき)
bool TypesText(Key key) {
	return key == Key::Space || (key >= Key::D0 && key <= Key::Z) || (key >= Key::Apostrophe && key <= Key::GraveAccent) || (key >= Key::Keypad0 && key <= Key::KeypadAdd) || key == Key::KeypadEqual || key == Key::Oem102;
}

// 文字入力欄が使うキー (欄に入力している間は、ショートカットに渡さない)
bool EditsText(KeyChord chord) {
	const int mods = chord & ModMask;
	const Key key = KeyOf(chord);
	if ((mods & (Ctrl | Alt | Super)) == 0 && TypesText(key)) { return true; }
	if (mods == Ctrl && (key == Key::A || key == Key::C || key == Key::V || key == Key::X || key == Key::Z || key == Key::Y)) { return true; }
	if ((mods & (Alt | Super)) != 0) { return false; }
	return (key >= Key::LeftArrow && key <= Key::DownArrow) || key == Key::Home || key == Key::End || key == Key::Delete || key == Key::Backspace || key == Key::Enter ||
		key == Key::KeypadEnter || key == Key::Escape || key == Key::Tab;
}

float Distance(Vec2 a, Vec2 b) { return std::hypot(a.x - b.x, a.y - b.y); }

} // namespace

void State::SetButton(int index, bool down) {
	Button& b = buttons[(std::size_t)index];
	if (b.down == down) { return; }
	b.down = down;
	b.changed = true;
	if (!down) {
		b.released = true;
		return;
	}
	b.clicked = true;
	b.doubleClicked = time - b.clickedTime < kDoubleClickTime && Distance(io.mouse, b.clickedAt) < kDoubleClickMove;
	b.second = b.doubleClicked;
	b.clickedTime = b.doubleClicked ? -10 : time; // (3 回目は、また 1 回目)
	b.clickedAt = io.mouse;
	b.moved = 0;
}

void State::SetKey(Key key, bool down, bool repeat) {
	if (key == Key::None) { return; }
	KeyState& k = keys[(std::size_t)key];
	if (down && k.down) { k.repeated = k.repeated || repeat; }
	if (k.down == down) { return; }
	k.down = down;
	k.changed = true;
	if (down) { k.pressed = true; }
}

// イベント 1 つを使う。同じフレームに入れると取りこぼすもの (押してすぐ離した など) は、false を返して次のフレームに回す
bool State::HandleEvent(sdl::EditorEvent& item) {
	SDL_Event& event = item.event;
	const float density = SDL_GetWindowPixelDensity(sdlWindow);
	const bool buttonChanged = std::any_of(buttons.begin(), buttons.end(), [](const Button& b) { return b.changed; });
	auto field = [&] { return edit.id != 0 && view->Text().Active(); };
	switch (event.type) {
	case SDL_EVENT_MOUSE_MOTION:
		if (buttonChanged || io.wheel != 0) { return false; }
		io.mouse = { std::floor(event.motion.x * density), std::floor(event.motion.y * density) };
		return true;
	case SDL_EVENT_MOUSE_BUTTON_DOWN:
	case SDL_EVENT_MOUSE_BUTTON_UP: {
		const int index = event.button.button == SDL_BUTTON_LEFT ? MouseLeft : event.button.button == SDL_BUTTON_RIGHT ? MouseRight : event.button.button == SDL_BUTTON_MIDDLE ? MouseMiddle : -1;
		if (index < 0) { return true; }
		const Vec2 at(std::floor(event.button.x * density), std::floor(event.button.y * density));
		if (buttons[(std::size_t)index].changed || (buttonChanged && at != io.mouse)) { return false; }
		io.mouse = at;
		SetButton(index, event.type == SDL_EVENT_MOUSE_BUTTON_DOWN);
		return true;
	}
	case SDL_EVENT_MOUSE_WHEEL:
		if (buttonChanged) { return false; }
		io.wheel += event.wheel.y;
		io.wheelX -= event.wheel.x;
		return true;
	case SDL_EVENT_WINDOW_MOUSE_LEAVE:
		if (std::none_of(buttons.begin(), buttons.end(), [](const Button& b) { return b.down; })) { io.mouse = gui::Io().mouse; }
		return true;
	case SDL_EVENT_WINDOW_FOCUS_LOST:
		for (int i = 0; i < (int)Key::Count; ++i) { SetKey((Key)i, false, false); }
		return true;
	case SDL_EVENT_KEY_DOWN:
	case SDL_EVENT_KEY_UP: {
		const bool down = event.type == SDL_EVENT_KEY_DOWN;
		if (down && field() && view->Text().Composing()) { return true; } // (IME の変換に使ったキー)
		const Key key = FromSdl(event.key.key, event.key.scancode);
		if (key != Key::None && keys[(std::size_t)key].changed && keys[(std::size_t)key].down != down) { return false; }
		SetKey(key, down, event.key.repeat);
		if (down && field() && key != Key::Tab) { view->Text().HandleEvent(event); }
		return true;
	}
	case SDL_EVENT_TEXT_INPUT:
	case SDL_EVENT_TEXT_EDITING:
		if (field()) {
			if (event.type == SDL_EVENT_TEXT_INPUT) { event.text.text = item.text.c_str(); }
			else { event.edit.text = item.text.c_str(); }
			view->Text().HandleEvent(event);
		}
		else if (event.type == SDL_EVENT_TEXT_INPUT) {
			// (Ctrl + Space はショートカットなので、空白を入れない)
			const bool shortcut = item.text == " " && (SDL_GetModState() & SDL_KMOD_CTRL) != 0 && (SDL_GetModState() & SDL_KMOD_ALT) == 0;
			if (!shortcut) { io.typed += item.text; }
		}
		return true;
	default:
		return true;
	}
}

void State::ReadInput(int width, int height) {
	const std::int64_t now = sdl::NowNs();
	io.deltaTime = lastNs != 0 ? std::clamp((float)((double)(now - lastNs) * 1e-9), 1e-4f, 1.f) : 1.f / 60;
	lastNs = now;
	time += io.deltaTime;
	++frame;
	io.display = { (float)width, (float)height };
	io.wheel = io.wheelX = 0;
	io.typed.clear();
	const Vec2 before = io.mouse;
	const bool validBefore = io.MouseValid();
	for (Button& b : buttons) { b.clicked = b.released = b.doubleClicked = b.changed = false; }
	for (KeyState& k : keys) { k.pressed = k.repeated = k.eaten = k.changed = false; }

	for (sdl::EditorEvent& event : sdl::TakeEditorEvents()) {
		// (動作確認用にマウスを動かしてからは、本物のマウスは使わない)
		if (!testPointer || event.event.type < SDL_EVENT_MOUSE_MOTION || event.event.type > SDL_EVENT_MOUSE_WHEEL) { events.push_back(std::move(event)); }
	}
	while (!events.empty() && HandleEvent(events.front())) { events.pop_front(); }
	auto down = [&](Key left, Key right) { return keys[(std::size_t)left].down || keys[(std::size_t)right].down; };
	io.ctrl = down(Key::LeftCtrl, Key::RightCtrl);
	io.shift = down(Key::LeftShift, Key::RightShift);
	io.alt = down(Key::LeftAlt, Key::RightAlt);
	io.super = down(Key::LeftSuper, Key::RightSuper);

	io.mouseDelta = validBefore && io.MouseValid() ? io.mouse - before : Vec2();
	if (io.mouseDelta != Vec2() || io.MouseValid() != validBefore) { stillSince = time; }
	for (Button& b : buttons) {
		if (b.down || b.released) { b.moved = (std::max)(b.moved, Distance(io.mouse, b.clickedAt)); }
	}
	io.wantText = edit.id != 0;
}

// 動作確認用の入力を、本物と同じイベントにして、本物の後ろに並べる
void State::QueueTest(const Gui::TestInput& input) {
	const float density = (std::max)(SDL_GetWindowPixelDensity(sdlWindow), 0.01f);
	auto queue = [&](SDL_Event event, std::string text = {}) { events.push_back({ event, std::move(text) }); };
	auto key = [&](Key target, bool down) {
		SDL_Event event{};
		event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
		event.key.down = down;
		event.key.mod = (SDL_Keymod)((testMods & Ctrl ? SDL_KMOD_LCTRL : 0) | (testMods & Shift ? SDL_KMOD_LSHIFT : 0) | (testMods & Alt ? SDL_KMOD_LALT : 0));
		for (int scan = 1; scan < SDL_SCANCODE_COUNT; ++scan) {
			event.key.scancode = (SDL_Scancode)scan;
			event.key.key = SDL_GetKeyFromScancode(event.key.scancode, SDL_KMOD_NONE, false);
			if (FromSdl(event.key.key, event.key.scancode) == target) {
				queue(event);
				return;
			}
		}
	};
	auto mods = [&](int wanted) {
		for (const auto& [mod, target] : { std::pair(Ctrl, Key::LeftCtrl), std::pair(Shift, Key::LeftShift), std::pair(Alt, Key::LeftAlt) }) {
			if (((testMods ^ wanted) & mod) == 0) { continue; }
			testMods ^= mod;
			key(target, (wanted & mod) != 0);
		}
	};
	mods(input.mods);
	if (input.mouse) {
		testPointer = true;
		SDL_Event event{};
		event.type = SDL_EVENT_MOUSE_MOTION;
		event.motion.x = input.mouse->x / density;
		event.motion.y = input.mouse->y / density;
		queue(event);
		for (int i = 0; i < kMouseButtons; ++i) {
			const bool down = input.button == i + 1;
			if (testButtons[(std::size_t)i] == down) { continue; }
			testButtons[(std::size_t)i] = down;
			event = {};
			event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
			event.button.button = (Uint8)(i == MouseLeft ? SDL_BUTTON_LEFT : i == MouseRight ? SDL_BUTTON_RIGHT : SDL_BUTTON_MIDDLE);
			event.button.x = input.mouse->x / density;
			event.button.y = input.mouse->y / density;
			queue(event);
		}
	}
	if (input.wheel != 0) {
		SDL_Event event{};
		event.type = SDL_EVENT_MOUSE_WHEEL;
		event.wheel.y = input.wheel;
		queue(event);
	}
	for (const Key target : input.keys) {
		key(target, true);
		key(target, false);
	}
	if (!input.text.empty()) {
		SDL_Event event{};
		event.type = SDL_EVENT_TEXT_INPUT;
		queue(event, input.text);
	}
	if (!input.mouse) { mods(0); } // (キーは、押して離すところまで)
}

const gui::Io& Gui::Io() const { return state_->io; }
double Gui::Time() const { return state_->time; }
int Gui::Frame() const { return state_->frame; }
void Gui::Test(const TestInput& input) { state_->QueueTest(input); }
void Gui::CaptureText() { state_->io.wantText = true; }

const char* Gui::KeyName(Key key) { return kKeyNames[(std::size_t)key]; }

bool Gui::IsKeyPressed(Key key, bool repeat) const {
	const State::KeyState& k = state_->keys[(std::size_t)key];
	return !k.eaten && (k.pressed || (repeat && k.repeated));
}
bool Gui::IsKeyDown(Key key) const { return state_->keys[(std::size_t)key].down; }

bool Gui::Shortcut(KeyChord chord, bool repeat) const {
	if (state_->edit.id != 0 && EditsText(chord)) { return false; }
	return state_->io.HasMods(chord & ModMask) && IsKeyPressed(KeyOf(chord), repeat);
}

void Gui::EatKey(Key key) { state_->keys[(std::size_t)key].eaten = true; }

bool Gui::IsMouseDown(int button) const { return state_->buttons[(std::size_t)button].down; }
bool Gui::IsMouseClicked(int button) const { return state_->buttons[(std::size_t)button].clicked; }
bool Gui::IsMouseReleased(int button) const { return state_->buttons[(std::size_t)button].released; }
bool Gui::IsMouseDoubleClicked(int button) const { return state_->buttons[(std::size_t)button].doubleClicked; }
bool Gui::IsMouseDragging(int button, float threshold) const {
	const State::Button& b = state_->buttons[(std::size_t)button];
	return b.down && b.moved >= threshold;
}
bool Gui::IsMouseStill(int button) const { return state_->buttons[(std::size_t)button].moved < kStill; }
bool Gui::IsMouseSecond(int button) const { return state_->buttons[(std::size_t)button].second; }

Vec2 Gui::MousePressed(int button) const { return state_->buttons[(std::size_t)button].clickedAt; }

bool Gui::IsMouseIn(const Rect& rect, bool clip) const {
	const State& s = *state_;
	return s.io.MouseValid() && (clip && s.window != nullptr ? rect.Clipped(s.window->clip) : rect).Contains(s.io.mouse);
}

void Gui::SetCursor(Cursor cursor) { state_->cursor = cursor; }

std::string Gui::ClipboardText() const { return sdl::ClipboardText(); }
void Gui::SetClipboardText(const std::string& text) { sdl::SetClipboardText(text); }

void Gui::SetImeArea(Vec2 at, float height) {
	State& s = *state_;
	const Rect area = Rect(at, at + Vec2(1, height)).Clipped({ {}, s.io.display });
	if (area == s.imeArea) { return; }
	s.imeArea = area;
	const float density = (std::max)(SDL_GetWindowPixelDensity(s.sdlWindow), 0.01f);
	const SDL_Rect rect{ (int)(area.min.x / density), (int)(area.min.y / density), 1, (std::max)((int)(area.Height() / density), 1) };
	SDL_SetTextInputArea(s.sdlWindow, &rect, 0);
}

void Gui::TestClipboard() { sdl::UsePrivateClipboard(); }

std::string Gui::FocusedWindow() const { return state_->focused != nullptr ? state_->focused->key : std::string(); }

} // namespace tmg::gui
