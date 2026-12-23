#pragma once
// 譜面エディターの画面の部品 (gui::Gui) で使う型: 位置・色・キー・部品の指定
#include "Platform.h"

#include <algorithm>
#include <cfloat>
#include <cstdint>
#include <string>
#include <vector>

namespace tmg::gui {

// ウィンドウの画素 (左上が (0, 0)、右下へ正)
class Vec2 {
public:
	float x = 0, y = 0;
	constexpr Vec2() = default;
	constexpr Vec2(float px, float py) : x(px), y(py) {}
	constexpr Vec2 operator+(Vec2 o) const { return { x + o.x, y + o.y }; }
	constexpr Vec2 operator-(Vec2 o) const { return { x - o.x, y - o.y }; }
	constexpr Vec2 operator*(float s) const { return { x * s, y * s }; }
	constexpr Vec2 operator/(float s) const { return { x / s, y / s }; }
	constexpr Vec2& operator+=(Vec2 o) { x += o.x; y += o.y; return *this; }
	constexpr Vec2& operator-=(Vec2 o) { x -= o.x; y -= o.y; return *this; }
	constexpr bool operator==(const Vec2&) const = default;
};

class Rect {
public:
	Vec2 min, max;
	constexpr Rect() = default;
	constexpr Rect(Vec2 a, Vec2 b) : min(a), max(b) {}
	constexpr Rect(float x1, float y1, float x2, float y2) : min(x1, y1), max(x2, y2) {}
	constexpr float Width() const { return max.x - min.x; }
	constexpr float Height() const { return max.y - min.y; }
	constexpr Vec2 Size() const { return max - min; }
	constexpr Vec2 Center() const { return { (min.x + max.x) / 2, (min.y + max.y) / 2 }; }
	constexpr bool Empty() const { return !(min.x < max.x && min.y < max.y); }
	constexpr bool Contains(Vec2 p) const { return p.x >= min.x && p.y >= min.y && p.x < max.x && p.y < max.y; }
	constexpr bool Overlaps(const Rect& o) const { return min.x < o.max.x && max.x > o.min.x && min.y < o.max.y && max.y > o.min.y; }
	constexpr Rect Moved(Vec2 d) const { return { min + d, max + d }; }
	constexpr Rect Grown(float d) const { return { min.x - d, min.y - d, max.x + d, max.y + d }; }
	constexpr Rect Clipped(const Rect& o) const {
		return { (std::max)(min.x, o.min.x), (std::max)(min.y, o.min.y), (std::min)(max.x, o.max.x), (std::min)(max.y, o.max.y) };
	}
	constexpr bool operator==(const Rect&) const = default;
};

// 色と濃さ (0xAABBGGRR。上の 8 ビットが濃さなので、(color & 0x00FFFFFF) | (濃さ << 24) で濃さだけを変えられる)
using ColorA = std::uint32_t;
constexpr ColorA Rgba(int r, int g, int b, int a = 255) { return (ColorA)r | ((ColorA)g << 8) | ((ColorA)b << 16) | ((ColorA)a << 24); }

using Id = std::uint32_t;

// ---------------------------------------------------------------------------
// キー
// ---------------------------------------------------------------------------
// (名前 (Gui::KeyName) は editor_layout.ini に書くので、変えないこと。前に使っていた Dear ImGui のキーの名前と同じ)
enum class Key : int {
	None, Tab, LeftArrow, RightArrow, UpArrow, DownArrow, PageUp, PageDown, Home, End, Insert, Delete, Backspace, Space, Enter, Escape,
	LeftCtrl, LeftShift, LeftAlt, LeftSuper, RightCtrl, RightShift, RightAlt, RightSuper, Menu,
	D0, D1, D2, D3, D4, D5, D6, D7, D8, D9,
	A, B, C, D, E, F, G, H, I, J, K, L, M, N, O, P, Q, R, S, T, U, V, W, X, Y, Z,
	F1, F2, F3, F4, F5, F6, F7, F8, F9, F10, F11, F12, F13, F14, F15, F16, F17, F18, F19, F20, F21, F22, F23, F24,
	Apostrophe, Comma, Minus, Period, Slash, Semicolon, Equal, LeftBracket, Backslash, RightBracket, GraveAccent,
	CapsLock, ScrollLock, NumLock, PrintScreen, Pause,
	Keypad0, Keypad1, Keypad2, Keypad3, Keypad4, Keypad5, Keypad6, Keypad7, Keypad8, Keypad9,
	KeypadDecimal, KeypadDivide, KeypadMultiply, KeypadSubtract, KeypadAdd, KeypadEnter, KeypadEqual,
	AppBack, AppForward, Oem102,
	Count
};
// 修飾キーとキーの組 (Mod を | で合わせて、キーを足す: Ctrl | Key::S)
using KeyChord = int;
enum Mod : int { Ctrl = 1 << 12, Shift = 1 << 13, Alt = 1 << 14, Super = 1 << 15, ModMask = 0xF000 };
constexpr KeyChord operator|(KeyChord mods, Key key) { return mods | (int)key; }
constexpr KeyChord operator|(Mod a, Mod b) { return (int)a | (int)b; }
constexpr KeyChord operator|(Mod mod, Key key) { return (int)mod | (int)key; }
constexpr Key KeyOf(KeyChord chord) { return (Key)(chord & ~ModMask); }

enum MouseButton : int { MouseLeft = 0, MouseRight = 1, MouseMiddle = 2 };
constexpr int kMouseButtons = 3;

enum class Cursor { Arrow, Text, ResizeAll, ResizeNS, ResizeEW, ResizeNWSE, ResizeNESW, Hand, Count };

// ---------------------------------------------------------------------------
// 部品の指定 (| で合わせる)
// ---------------------------------------------------------------------------
enum WindowFlags : int {
	WindowNoTitle = 1 << 0,
	WindowNoResize = 1 << 1,
	WindowNoMove = 1 << 2,
	WindowNoScrollbar = 1 << 3,
	WindowNoWheel = 1 << 4,          // ホイールで送らない
	WindowAutoSize = 1 << 5,         // 大きさを中身に合わせる
	WindowNoInputs = 1 << 6,         // マウスを受けない (下のウィンドウに通す)
	WindowNoFocusOnAppear = 1 << 7,  // 出たときにフォーカスを取らない
	WindowHorizontalScroll = 1 << 8, // 横にも送れる
	WindowNoSave = 1 << 9,           // 位置と大きさを覚えない
	WindowNoFocus = 1 << 10,         // 出たときも、押したときも、フォーカスを取らない (キーは、使っていた所が受け続ける)
	WindowNoDecoration = WindowNoTitle | WindowNoResize | WindowNoScrollbar,
};
enum ChildFlags : int { ChildBorder = 1 << 0 };
enum HoverFlags : int {
	HoverDelay = 1 << 0,     // 少し止まってから
	HoverDisabled = 1 << 1,  // 使えない部品でも
};
enum ButtonFlags : int { ButtonLeft = 1 << 0, ButtonRight = 1 << 1, ButtonMiddle = 1 << 2 };
enum InputFlags : int {
	InputEnter = 1 << 0,     // 変えたときでなく、Enter を押したときに true
	InputSelectAll = 1 << 1, // 入ったときに全部選ぶ
};
enum SliderFlags : int { SliderLog = 1 << 0 }; // 対数の目盛り
enum TreeFlags : int {
	TreeSelected = 1 << 0,
	TreeOpen = 1 << 1,          // 初めは開いておく
	TreeLeaf = 1 << 2,          // 開けない (三角を出さない)
	TreeNoPush = 1 << 3,        // 開いても字下げしない (TreePop を呼ばない)
	TreeOpenByArrow = 1 << 4,   // 三角を押したときだけ開く
	TreeOpenByDouble = 1 << 5,  // ダブルクリックでも開く (TreeOpenByArrow と一緒に)
};
enum SelectFlags : int {
	SelectAllColumns = 1 << 0,  // 表の行の幅いっぱい
	SelectKeepPopup = 1 << 1,   // 押してもポップアップを閉じない
};
enum TabFlags : int { TabSelect = 1 << 0, TabUnsaved = 1 << 1 }; // このタブを選ぶ・保存していない印
enum TabBarFlags : int { TabBarReorder = 1 << 0 };               // 持って並べ替えられる
enum TableFlags : int {
	TableStripes = 1 << 0,   // 1 行おきに色を付ける
	TableScroll = 1 << 1,    // 縦に送る (高さを決める)
	TableLinesV = 1 << 2,    // 縦の線
	TableLinesH = 1 << 3,    // 横の線
	TableResize = 1 << 4,    // 列の幅を変えられる
};
enum ColumnFlags : int { ColumnFixed = 1 << 0, ColumnStretch = 1 << 1 }; // 決まった幅 (0 なら中身に合わせる)・残りを分ける
enum PopupFlags : int { PopupRight = 1 << 0, PopupNotOverItems = 1 << 1 };
enum class When { Always, First, Appearing }; // いつも・初めて開いたとき・出たとき

// 部品の間の幅など
class Metrics {
public:
	Vec2 windowPadding{ 8, 8 };
	Vec2 framePadding{ 7, 3 };
	Vec2 itemSpacing{ 6, 4 };
	Vec2 cellPadding{ 4, 2 };
	float indent = 16;
	float scrollbar = 12;
};

// このフレームの入力
class Io {
public:
	Vec2 mouse{ -FLT_MAX, -FLT_MAX }; // マウスの位置 (ウィンドウの外なら -FLT_MAX)
	Vec2 mouseDelta;
	float wheel = 0, wheelX = 0;      // 回した量 (奥・左が正)
	bool ctrl = false, shift = false, alt = false, super = false;
	bool wantText = false;            // 文字入力欄・テキストに入力している (1 文字のショートカットを使わない)
	float deltaTime = 1.0f / 60;      // 前のフレームからの秒
	std::string typed;                // 入力された文字 (UTF-8。文字入力欄に入ったものは除く)
	Vec2 display;                     // ウィンドウの大きさ

	bool MouseValid() const { return mouse.x > -FLT_MAX / 2; }
	bool HasMods(int mods) const { return ((ctrl ? Ctrl : 0) | (shift ? Shift : 0) | (alt ? Alt : 0) | (super ? Super : 0)) == mods; }
	int Mods() const { return (ctrl ? Ctrl : 0) | (shift ? Shift : 0) | (alt ? Alt : 0) | (super ? Super : 0); }
};

// 一覧の、見えている行 (Gui::BeginRows)
class RowRange {
public:
	int first = 0, last = 0; // last は含まない
};

} // namespace tmg::gui
