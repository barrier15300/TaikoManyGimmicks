// SDL3 のラッパー: 入力 (キーボード・マウス・文字入力欄)
#include "Sdl/Input.h"
#include "Sdl/Font.h"
#include "Sdl/Graphics.h"
#include "Sdl/Internal.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <utility>
#include <vector>

namespace tmg::sdl {

// 文字入力欄の中身
struct TextBox {
	std::string text;
	size_t cursor = 0;       // バイト位置
	size_t maxChars = 0;     // 文字数の上限 (0 なら無し)
	bool cancelable = true;
	TextInput::Status state = TextInput::Status::Editing;
	std::string composition; // IME で変換中の文字
};

namespace {

// SDL のスキャンコード (キーの物理的な位置) → キーコード。配列で変わらないキー
struct KeyMap {
	SDL_Scancode scancode;
	int key;
};
constexpr KeyMap kCommonKeys[] = {
	{ SDL_SCANCODE_BACKSPACE, Key::Back }, { SDL_SCANCODE_TAB, Key::Tab }, { SDL_SCANCODE_RETURN, Key::Return },
	{ SDL_SCANCODE_LSHIFT, Key::LShift }, { SDL_SCANCODE_RSHIFT, Key::RShift },
	{ SDL_SCANCODE_LCTRL, Key::LControl }, { SDL_SCANCODE_RCTRL, Key::RControl },
	{ SDL_SCANCODE_ESCAPE, Key::Escape }, { SDL_SCANCODE_SPACE, Key::Space },
	{ SDL_SCANCODE_PAGEUP, Key::PgUp }, { SDL_SCANCODE_PAGEDOWN, Key::PgDn },
	{ SDL_SCANCODE_END, Key::End }, { SDL_SCANCODE_HOME, Key::Home },
	{ SDL_SCANCODE_LEFT, Key::Left }, { SDL_SCANCODE_UP, Key::Up }, { SDL_SCANCODE_RIGHT, Key::Right },
	{ SDL_SCANCODE_DOWN, Key::Down }, { SDL_SCANCODE_INSERT, Key::Insert }, { SDL_SCANCODE_DELETE, Key::Delete },
	{ SDL_SCANCODE_MINUS, Key::Minus }, { SDL_SCANCODE_INTERNATIONAL3, Key::Yen },
	{ SDL_SCANCODE_PERIOD, Key::Period }, { SDL_SCANCODE_SLASH, Key::Slash }, { SDL_SCANCODE_COMMA, Key::Comma },
	{ SDL_SCANCODE_SEMICOLON, Key::Semicolon },
	{ SDL_SCANCODE_LALT, Key::LAlt }, { SDL_SCANCODE_RALT, Key::RAlt },
	{ SDL_SCANCODE_SCROLLLOCK, Key::Scroll },
	{ SDL_SCANCODE_INTERNATIONAL4, Key::Convert }, { SDL_SCANCODE_INTERNATIONAL5, Key::NoConvert },
	{ SDL_SCANCODE_INTERNATIONAL2, Key::Kana }, { SDL_SCANCODE_LANG3, Key::Kana },
	{ SDL_SCANCODE_APPLICATION, Key::Apps }, { SDL_SCANCODE_CAPSLOCK, Key::CapsLock },
	{ SDL_SCANCODE_PRINTSCREEN, Key::SysRq }, { SDL_SCANCODE_PAUSE, Key::Pause },
	{ SDL_SCANCODE_LGUI, Key::LWin }, { SDL_SCANCODE_RGUI, Key::RWin },
	{ SDL_SCANCODE_NUMLOCKCLEAR, Key::NumLock },
	{ SDL_SCANCODE_KP_0, Key::Numpad0 }, { SDL_SCANCODE_KP_1, Key::Numpad1 }, { SDL_SCANCODE_KP_2, Key::Numpad2 },
	{ SDL_SCANCODE_KP_3, Key::Numpad3 }, { SDL_SCANCODE_KP_4, Key::Numpad4 }, { SDL_SCANCODE_KP_5, Key::Numpad5 },
	{ SDL_SCANCODE_KP_6, Key::Numpad6 }, { SDL_SCANCODE_KP_7, Key::Numpad7 }, { SDL_SCANCODE_KP_8, Key::Numpad8 },
	{ SDL_SCANCODE_KP_9, Key::Numpad9 }, { SDL_SCANCODE_KP_MULTIPLY, Key::Multiply }, { SDL_SCANCODE_KP_PLUS, Key::Add },
	{ SDL_SCANCODE_KP_MINUS, Key::Subtract }, { SDL_SCANCODE_KP_PERIOD, Key::Decimal },
	{ SDL_SCANCODE_KP_DIVIDE, Key::Divide }, { SDL_SCANCODE_KP_ENTER, Key::NumpadEnter },
	{ SDL_SCANCODE_F1, Key::F1 }, { SDL_SCANCODE_F2, Key::F2 }, { SDL_SCANCODE_F3, Key::F3 },
	{ SDL_SCANCODE_F4, Key::F4 }, { SDL_SCANCODE_F5, Key::F5 }, { SDL_SCANCODE_F6, Key::F6 },
	{ SDL_SCANCODE_F7, Key::F7 }, { SDL_SCANCODE_F8, Key::F8 }, { SDL_SCANCODE_F9, Key::F9 },
	{ SDL_SCANCODE_F10, Key::F10 }, { SDL_SCANCODE_F11, Key::F11 }, { SDL_SCANCODE_F12, Key::F12 },
	{ SDL_SCANCODE_A, Key::A }, { SDL_SCANCODE_B, Key::B }, { SDL_SCANCODE_C, Key::C }, { SDL_SCANCODE_D, Key::D },
	{ SDL_SCANCODE_E, Key::E }, { SDL_SCANCODE_F, Key::F }, { SDL_SCANCODE_G, Key::G }, { SDL_SCANCODE_H, Key::H },
	{ SDL_SCANCODE_I, Key::I }, { SDL_SCANCODE_J, Key::J }, { SDL_SCANCODE_K, Key::K }, { SDL_SCANCODE_L, Key::L },
	{ SDL_SCANCODE_M, Key::M }, { SDL_SCANCODE_N, Key::N }, { SDL_SCANCODE_O, Key::O }, { SDL_SCANCODE_P, Key::P },
	{ SDL_SCANCODE_Q, Key::Q }, { SDL_SCANCODE_R, Key::R }, { SDL_SCANCODE_S, Key::S }, { SDL_SCANCODE_T, Key::T },
	{ SDL_SCANCODE_U, Key::U }, { SDL_SCANCODE_V, Key::V }, { SDL_SCANCODE_W, Key::W }, { SDL_SCANCODE_X, Key::X },
	{ SDL_SCANCODE_Y, Key::Y }, { SDL_SCANCODE_Z, Key::Z },
	{ SDL_SCANCODE_0, Key::D0 }, { SDL_SCANCODE_1, Key::D1 }, { SDL_SCANCODE_2, Key::D2 }, { SDL_SCANCODE_3, Key::D3 },
	{ SDL_SCANCODE_4, Key::D4 }, { SDL_SCANCODE_5, Key::D5 }, { SDL_SCANCODE_6, Key::D6 }, { SDL_SCANCODE_7, Key::D7 },
	{ SDL_SCANCODE_8, Key::D8 }, { SDL_SCANCODE_9, Key::D9 },
};

// 配列で変わるキー。DirectInput は日本語キーボードのとき、記号のキーを日本語用のキーコードにする
constexpr KeyMap kJapaneseKeys[] = {
	{ SDL_SCANCODE_GRAVE, Key::Kanji },          // 半角/全角
	{ SDL_SCANCODE_EQUALS, Key::Circumflex },    // ^
	{ SDL_SCANCODE_LEFTBRACKET, Key::At },       // @
	{ SDL_SCANCODE_RIGHTBRACKET, Key::LBracket }, // [
	{ SDL_SCANCODE_BACKSLASH, Key::RBracket },   // ]
	{ SDL_SCANCODE_NONUSHASH, Key::RBracket },
	{ SDL_SCANCODE_APOSTROPHE, Key::Colon },     // :
	{ SDL_SCANCODE_INTERNATIONAL1, Key::Backslash }, // \ (ろ)
	{ SDL_SCANCODE_NONUSBACKSLASH, Key::Oem102 },
};
constexpr KeyMap kOtherKeys[] = { // 英語配列など
	{ SDL_SCANCODE_GRAVE, Key::Grave },
	{ SDL_SCANCODE_EQUALS, Key::Equals },
	{ SDL_SCANCODE_LEFTBRACKET, Key::LBracket },
	{ SDL_SCANCODE_RIGHTBRACKET, Key::RBracket },
	{ SDL_SCANCODE_BACKSLASH, Key::Backslash },
	{ SDL_SCANCODE_NONUSHASH, Key::Backslash },
	{ SDL_SCANCODE_APOSTROPHE, Key::Apostrophe },
	{ SDL_SCANCODE_INTERNATIONAL1, Key::AbntC1 },
	{ SDL_SCANCODE_NONUSBACKSLASH, Key::Oem102 },
};

struct InputState {
	std::array<SDL_Scancode, Key::Count> scancodeOf{}; // キーコード → スキャンコード (SDL_SCANCODE_UNKNOWN なら無し)
	std::array<int, SDL_SCANCODE_COUNT> keyOf{};      // スキャンコード → キーコード
	bool mapped = false;
	// 前に KeyboardState を読んでから、ゲームのウィンドウで押したキー (押した順)
	struct Tap {
		SDL_Scancode scancode = SDL_SCANCODE_UNKNOWN;
		std::int64_t ns = 0;
	};
	std::vector<Tap> taps;
	int clicked = 0;          // 前に MouseButtons(true) を読んでから、ゲームのウィンドウで押したボタン
	int wheel = 0;
	float wheelRemainder = 0; // 回した量のうち、まだ 1 に満たない分 (タッチパッドなどは、細かい量を何度も送ってくる)
	std::weak_ptr<TextBox> active;
};

InputState& I() {
	static InputState state;
	return state;
}

// 今のキーボードの配列に合わせて、スキャンコードとキーコードの対応を作る
void BuildKeyMap() {
	InputState& in = I();
	// 「P の右のキー」が @ なら日本語配列
	const bool japanese = SDL_GetKeyFromScancode(SDL_SCANCODE_LEFTBRACKET, SDL_KMOD_NONE, false) == (SDL_Keycode)'@';
	in.scancodeOf.fill(SDL_SCANCODE_UNKNOWN);
	in.keyOf.fill(Key::None);
	auto add = [&](const KeyMap& map) {
		in.keyOf[(size_t)map.scancode] = map.key;
		if (in.scancodeOf[(size_t)map.key] == SDL_SCANCODE_UNKNOWN) { in.scancodeOf[(size_t)map.key] = map.scancode; }
	};
	for (const auto& map : kCommonKeys) { add(map); }
	if (japanese) { for (const auto& map : kJapaneseKeys) { add(map); } }
	else { for (const auto& map : kOtherKeys) { add(map); } }
	in.mapped = true;
}

const InputState& Mapped() {
	if (!I().mapped) { BuildKeyMap(); }
	return I();
}

size_t CountChars(const std::string& text) {
	size_t count = 0;
	for (unsigned char c : text) { if ((c & 0xC0) != 0x80) { ++count; } }
	return count;
}

size_t PrevCharStart(const std::string& text, size_t pos) {
	if (pos == 0) { return 0; }
	--pos;
	while (pos > 0 && ((unsigned char)text[pos] & 0xC0) == 0x80) { --pos; }
	return pos;
}

size_t NextCharStart(const std::string& text, size_t pos) {
	if (pos >= text.size()) { return text.size(); }
	++pos;
	while (pos < text.size() && ((unsigned char)text[pos] & 0xC0) == 0x80) { ++pos; }
	return pos;
}

// 文字数の上限に収まるだけ足す (UTF-8 の文字の途中では切らない)
void InsertText(TextBox& box, std::string typed) {
	if (box.maxChars > 0) {
		const size_t room = box.maxChars > CountChars(box.text) ? box.maxChars - CountChars(box.text) : 0;
		size_t end = 0, chars = 0;
		while (end < typed.size() && chars < room) {
			end = NextCharStart(typed, end);
			++chars;
		}
		typed.resize(end);
	}
	box.text.insert(box.cursor, typed);
	box.cursor += typed.size();
}

// 動作確認用: TMG_DEBUG_INPUT=1 で、受け取ったキーとカーソルの表示の変わり目を標準エラーに出す
bool DebugInput() {
	static const bool debug = std::getenv("TMG_DEBUG_INPUT") != nullptr;
	return debug;
}

// ゲームのウィンドウへのイベントか (どのウィンドウへのものか分からない (0) ときも: OtherWindowHasKeyboard と同じく、ほかのウィンドウのときだけ外す)
bool IsGameEvent(SDL_WindowID id) { return Window() != nullptr && (id == 0 || SDL_GetWindowID(Window()) == id); }

// キーを押した時刻 (NowNs の時計)
std::int64_t PressedAt(const SDL_KeyboardEvent& key) {
	const std::int64_t now = NowNs();
#ifdef _WIN32
	// (キーボードの番号があるのは、生の入力で届いたものだけ。ウィンドウのメッセージで届いたものは、時刻が粗いので使わない)
	if (key.which == 0) { return now; }
#endif
	constexpr std::int64_t kOldest = 1'000'000'000;
	return now - std::clamp<std::int64_t>((std::int64_t)SDL_GetTicksNS() - (std::int64_t)key.timestamp, 0, kOldest);
}

// SDL のマウスのボタン → Mouse::Left などの OR
int ButtonsOf(SDL_MouseButtonFlags buttons) {
	int result = 0;
	if (buttons & SDL_BUTTON_MASK(SDL_BUTTON_LEFT)) { result |= Mouse::Left; }
	if (buttons & SDL_BUTTON_MASK(SDL_BUTTON_RIGHT)) { result |= Mouse::Right; }
	if (buttons & SDL_BUTTON_MASK(SDL_BUTTON_MIDDLE)) { result |= Mouse::Middle; }
	return result;
}

void StopTextInput() {
	if (Window() != nullptr) { SDL_StopTextInput(Window()); }
}

void Finish(TextBox& box, TextInput::Status status) {
	box.state = status;
	box.composition.clear();
	I().active.reset();
	StopTextInput();
}

void HandleKeyForBox(TextBox& box, const SDL_KeyboardEvent& key) {
	if (!box.composition.empty()) { return; } // IME の変換中のキーは IME が使う
	switch (key.key) {
	case SDLK_RETURN:
	case SDLK_KP_ENTER:
		Finish(box, TextInput::Status::Accepted);
		break;
	case SDLK_ESCAPE:
		if (box.cancelable) { Finish(box, TextInput::Status::Canceled); }
		break;
	case SDLK_BACKSPACE:
		if (box.cursor > 0) {
			const size_t start = PrevCharStart(box.text, box.cursor);
			box.text.erase(start, box.cursor - start);
			box.cursor = start;
		}
		break;
	case SDLK_DELETE:
		if (box.cursor < box.text.size()) { box.text.erase(box.cursor, NextCharStart(box.text, box.cursor) - box.cursor); }
		break;
	case SDLK_LEFT: box.cursor = PrevCharStart(box.text, box.cursor); break;
	case SDLK_RIGHT: box.cursor = NextCharStart(box.text, box.cursor); break;
	case SDLK_HOME: box.cursor = 0; break;
	case SDLK_END: box.cursor = box.text.size(); break;
	case SDLK_V:
		if ((key.mod & SDL_KMOD_CTRL) != 0) {
			std::string pasted = ClipboardText();
			pasted.erase(std::remove_if(pasted.begin(), pasted.end(), [](char c) { return c == '\r' || c == '\n'; }), pasted.end());
			InsertText(box, pasted);
		}
		break;
	default:
		break;
	}
}

} // namespace

void InputHandleEvent(const SDL_Event& event) {
	InputState& in = I();
	if (DebugInput() && (event.type == SDL_EVENT_KEY_DOWN || event.type == SDL_EVENT_KEY_UP)) {
		Log(std::string("key ") + (event.type == SDL_EVENT_KEY_DOWN ? "down" : "up") + " scancode=" +
			std::to_string((int)event.key.scancode) + " (" + SDL_GetScancodeName(event.key.scancode) + ") key=" +
			std::to_string(Mapped().keyOf[(size_t)event.key.scancode]) + " repeat=" + (event.key.repeat ? "1" : "0"));
	}
	if (DebugInput() && event.type == SDL_EVENT_TEXT_INPUT) { Log(std::string("text '") + event.text.text + "'"); }
	if (UiHandleEvent(event)) { return; } // (UI の文書の文字入力欄に入力している)

	switch (event.type) {
	case SDL_EVENT_KEYMAP_CHANGED:
		BuildKeyMap();
		break;
	case SDL_EVENT_MOUSE_WHEEL: {
		const float y = event.wheel.direction == SDL_MOUSEWHEEL_FLIPPED ? -event.wheel.y : event.wheel.y;
		// 奥へ回すと正。1 回ごとに丸めると、細かい量を何度も送る装置 (タッチパッドなど) では、いつも 0 になって動かない
		in.wheelRemainder += y;
		const float whole = std::trunc(in.wheelRemainder);
		in.wheel += (int)whole;
		in.wheelRemainder -= whole;
		break;
	}
	case SDL_EVENT_TEXT_INPUT: {
		auto box = in.active.lock();
		if (!box || box->state != TextInput::Status::Editing) { break; }
		box->composition.clear();
		InsertText(*box, event.text.text != nullptr ? event.text.text : "");
		break;
	}
	case SDL_EVENT_TEXT_EDITING: {
		if (auto box = in.active.lock()) { box->composition = event.edit.text != nullptr ? event.edit.text : ""; }
		break;
	}
	case SDL_EVENT_MOUSE_BUTTON_DOWN:
		if (IsGameEvent(event.button.windowID)) { in.clicked |= ButtonsOf(SDL_BUTTON_MASK(event.button.button)); }
		break;
	case SDL_EVENT_KEY_DOWN: {
		if (!event.key.repeat && event.key.scancode < SDL_SCANCODE_COUNT && IsGameEvent(event.key.windowID)) { in.taps.push_back({ event.key.scancode, PressedAt(event.key) }); }
		auto box = in.active.lock();
		if (box && box->state == TextInput::Status::Editing) { HandleKeyForBox(*box, event.key); }
		break;
	}
	default:
		break;
	}
}

void InputShutdown() {
	I().active.reset();
}

// (SDL のキーボードの状態は、入力を受けているウィンドウのもの。ゲームのウィンドウが入力を受けていないときは、SDL がもう放している)
bool OtherWindowHasKeyboard() {
	SDL_Window* focus = SDL_GetKeyboardFocus();
	return focus != nullptr && focus != Window();
}

int KeyOfScancode(int scancode) {
	const auto& keyOf = Mapped().keyOf;
	return scancode >= 0 && scancode < (int)keyOf.size() ? keyOf[(size_t)scancode] : 0;
}

bool OtherWindowHasMouse() {
	SDL_Window* focus = SDL_GetMouseFocus();
	return focus != nullptr && focus != Window();
}

} // namespace tmg::sdl

namespace tmg {

using namespace tmg::sdl;

namespace input {

void KeyboardState(std::array<char, Key::Count>& state, std::vector<KeyPress>* presses) {
	state.fill(0);
	const auto taps = std::exchange(I().taps, {});
	if (OtherWindowHasKeyboard()) { return; } // 譜面エディターで打っているキーはゲームに渡さない
	int count = 0;
	const bool* pressed = SDL_GetKeyboardState(&count);
	const InputState& in = Mapped();
	const auto& test = TestInputState().keys;
	for (int scancode = 0; scancode < count && scancode < (int)in.keyOf.size(); ++scancode) {
		if (in.keyOf[(size_t)scancode] == Key::None) { continue; }
		char& key = state[(size_t)in.keyOf[(size_t)scancode]];
		if ((pressed[scancode] || test[(size_t)scancode]) && key == 0) { key = 1; }
	}
	for (const InputState::Tap& tap : taps) {
		const int key = in.keyOf[(size_t)tap.scancode];
		if (key == Key::None) { continue; }
		state[(size_t)key] = KeyTapped;
		if (presses != nullptr) { presses->push_back({ key, tap.ns }); }
	}
}

void SetPrecisePressTime(bool precise) { SDL_SetHint(SDL_HINT_WINDOWS_RAW_KEYBOARD, precise ? "1" : "0"); }

std::string KeyName(int key) {
	if (key <= 0 || key >= Key::Count) { return ""; }
	const SDL_Scancode scancode = Mapped().scancodeOf[(size_t)key];
	if (scancode == SDL_SCANCODE_UNKNOWN) {
		// この配列のキーボードには無いキー
		const std::string hex = "0123456789ABCDEF";
		return std::string("0x") + hex[(size_t)(key >> 4) & 0xF] + hex[(size_t)key & 0xF];
	}
	// 文字のキーはその文字、それ以外はキーの名前 (英語)
	const SDL_Keycode keycode = SDL_GetKeyFromScancode(scancode, SDL_KMOD_NONE, false);
	const char* name = SDL_GetKeyName(keycode);
	if (name != nullptr && *name != '\0') { return name; }
	const char* scancodeName = SDL_GetScancodeName(scancode);
	return scancodeName != nullptr ? scancodeName : "";
}

int MouseButtons(bool takeClicks) {
	const int clicked = takeClicks ? std::exchange(I().clicked, 0) : 0;
	if (const TestInput& test = TestInputState(); test.pointer) { return test.buttons; }
	if (OtherWindowHasMouse()) { return 0; } // 譜面エディターのウィンドウの上のマウスはゲームに渡さない
	return ButtonsOf(SDL_GetMouseState(nullptr, nullptr)) | clicked;
}

namespace {

// ウィンドウの座標 (SDL のマウスの座標) と、ゲームの画面の座標の対応 (Present で縦横比を保って拡大して描いている)
class ScreenMapping {
public:
	explicit ScreenMapping(SDL_Window* window) {
		int windowW = 1, windowH = 1, pixelW = 1, pixelH = 1;
		if (window != nullptr) {
			SDL_GetWindowSize(window, &windowW, &windowH);
			SDL_GetWindowSizeInPixels(window, &pixelW, &pixelH);
		}
		density_ = windowW > 0 && pixelW > 0 ? (double)pixelW / windowW : 1.0;
		vp_ = PresentViewport(pixelW, pixelH);
	}
	// ウィンドウ → ゲームの画面
	double ToScreenX(double wx) const { return (wx * density_ - vp_.x) * ScreenWidth() / vp_.w; }
	double ToScreenY(double wy) const { return (wy * density_ - vp_.y) * ScreenHeight() / vp_.h; }
	// ゲームの画面 → ウィンドウ
	double ToWindowX(double x) const { return (x * vp_.w / ScreenWidth() + vp_.x) / density_; }
	double ToWindowY(double y) const { return (y * vp_.h / ScreenHeight() + vp_.y) / density_; }

private:
	double density_ = 1; // ウィンドウの座標 1 あたりの画素
	Viewport vp_;
};

} // namespace

void MousePosition(int& x, int& y) {
	if (const TestInput& test = TestInputState(); test.pointer) {
		x = test.x;
		y = test.y;
		return;
	}
	if (OtherWindowHasMouse()) {
		// 譜面エディターのウィンドウの上 (SDL の座標はそのウィンドウのもの): ゲームの画面の外にいることにする
		x = y = -1;
		return;
	}
	float wx = 0, wy = 0;
	SDL_GetMouseState(&wx, &wy);
	const ScreenMapping mapping(Window());
	x = (int)std::floor(mapping.ToScreenX(wx));
	y = (int)std::floor(mapping.ToScreenY(wy));
}

bool SetMousePosition(double x, double y) {
	SDL_Window* window = Window();
	if (window == nullptr || !std::isfinite(x) || !std::isfinite(y)) { return false; }
	const SDL_WindowFlags flags = SDL_GetWindowFlags(window);
	if ((flags & SDL_WINDOW_INPUT_FOCUS) == 0 || (flags & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_HIDDEN)) != 0) { return false; }
	// 画面の中に収めて、その画素の真ん中へ (MousePosition で読むと (x, y) になるように)
	x = std::clamp(std::floor(x), 0.0, ScreenWidth() - 1.0) + 0.5;
	y = std::clamp(std::floor(y), 0.0, ScreenHeight() - 1.0) + 0.5;
	const ScreenMapping mapping(window);
	SDL_WarpMouseInWindow(window, (float)mapping.ToWindowX(x), (float)mapping.ToWindowY(y));
	return true;
}

void SetCursorVisible(bool visible) {
	SDL_Window* window = Window();
	// (SDL はアプリのどのウィンドウの上でも隠すので、譜面エディターのウィンドウの上では出す。動作確認でマウスを動かしていれば、ゲームの上にあるとする)
	const bool inGame = TestInputState().pointer ||
		(window != nullptr && (SDL_GetWindowFlags(window) & SDL_WINDOW_INPUT_FOCUS) != 0 && !OtherWindowHasMouse());
	const bool show = visible || !inGame;
	if (show == SDL_CursorVisible()) { return; }
	if (show) { SDL_ShowCursor(); }
	else { SDL_HideCursor(); }
	if (DebugInput()) { Log(show ? "cursor shown" : "cursor hidden"); }
}

int MouseWheel(bool reset) {
	const int value = I().wheel;
	if (reset) { I().wheel = 0; }
	return value;
}

} // namespace input

void sdl::SetImeArea(double x, double y, double height, double cursor) {
	SDL_Window* window = Window();
	if (window == nullptr) { return; }
	const input::ScreenMapping mapping(window);
	const double left = mapping.ToWindowX(x), top = mapping.ToWindowY(y);
	const SDL_Rect area{ (int)left, (int)top, 1, (int)(mapping.ToWindowY(y + height) - top) };
	SDL_SetTextInputArea(window, &area, (int)(mapping.ToWindowX(x + cursor) - left));
}

// ============================================================================
// TextInput
// ============================================================================

TextInput TextInput::Make(size_t maxChars, bool cancelable) {
	TextInput input;
	input.box_ = std::make_shared<TextBox>();
	input.box_->maxChars = maxChars;
	input.box_->cancelable = cancelable;
	return input;
}

void TextInput::Activate() const {
	if (!box_) { return; }
	box_->state = Status::Editing;
	box_->composition.clear();
	I().active = box_;
	if (Window() != nullptr) { SDL_StartTextInput(Window()); }
}

void TextInput::Deactivate() const {
	if (box_ && I().active.lock() == box_) {
		I().active.reset();
		box_->composition.clear();
		StopTextInput();
	}
}

bool TextInput::IsActive() const { return box_ && I().active.lock() == box_; }

TextInput::Status TextInput::State() const { return box_ ? box_->state : Status::Canceled; }

std::string TextInput::Text() const { return box_ ? box_->text : std::string(); }

void TextInput::SetText(const std::string& text) const {
	if (!box_) { return; }
	box_->text = text;
	box_->cursor = text.size();
}

bool TextInput::IsComposing() const { return box_ && !box_->composition.empty(); }

std::string TextInput::ShownText() const {
	return box_ ? std::string(box_->text).insert(box_->cursor, box_->composition) : std::string();
}

void TextInput::DrawConsoleCaret(float x, float y) const {
	if (!IsActive()) { return; }
	const Color white = Rgb(255, 255, 255);
	const int height = gfx::ConsoleLineHeight(), line = height / 16; // (下線とカーソルの太さ)
	const std::string before = box_->text.substr(0, box_->cursor);
	const int left = (int)x, top = (int)y;
	const int start = left + gfx::ConsoleStringWidth(before), cursor = left + gfx::ConsoleStringWidth(before + box_->composition);
	if (cursor > start) { gfx::DrawBox(start, top + height - line, cursor, top + height, white); } // 変換中の文字に下線
	// カーソルは 0.5 秒ごとに点滅
	if ((NowNs() / 500000000LL) % 2 == 0) { gfx::DrawBox(cursor, top, cursor + 2 * line, top + height, white); }
	SetImeArea(x, y, height, cursor - left); // (IME の候補の窓をカーソルの近くに出す)
}

bool TextInput::AnyActive() { return !I().active.expired() || UiTextActive(); }

} // namespace tmg
