#pragma once
// SDL3 のラッパー: 入力 (キーボード・マウス・文字入力欄)
//
// キーは DirectInput のキーコード (DIK。DxLib の KEY_INPUT_xx と同じ値) で表す (キー設定のファイルと互換)。
// キーボードの配列 (日本語 / 英語など) は OS の設定から調べて、その配列で DirectInput が返すのと同じキーコードにする。

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace tmg {

// キーコード (DIK)
namespace Key {
enum : int {
	None = 0x00,
	Escape = 0x01, D1 = 0x02, D2 = 0x03, D3 = 0x04, D4 = 0x05, D5 = 0x06, D6 = 0x07, D7 = 0x08, D8 = 0x09, D9 = 0x0A, D0 = 0x0B,
	Minus = 0x0C, Equals = 0x0D, Back = 0x0E, Tab = 0x0F,
	Q = 0x10, W = 0x11, E = 0x12, R = 0x13, T = 0x14, Y = 0x15, U = 0x16, I = 0x17, O = 0x18, P = 0x19,
	LBracket = 0x1A, RBracket = 0x1B, Return = 0x1C, LControl = 0x1D,
	A = 0x1E, S = 0x1F, D = 0x20, F = 0x21, G = 0x22, H = 0x23, J = 0x24, K = 0x25, L = 0x26,
	Semicolon = 0x27, Apostrophe = 0x28, Grave = 0x29, LShift = 0x2A, Backslash = 0x2B,
	Z = 0x2C, X = 0x2D, C = 0x2E, V = 0x2F, B = 0x30, N = 0x31, M = 0x32, Comma = 0x33, Period = 0x34, Slash = 0x35,
	RShift = 0x36, Multiply = 0x37, LAlt = 0x38, Space = 0x39, CapsLock = 0x3A,
	F1 = 0x3B, F2 = 0x3C, F3 = 0x3D, F4 = 0x3E, F5 = 0x3F, F6 = 0x40, F7 = 0x41, F8 = 0x42, F9 = 0x43, F10 = 0x44,
	NumLock = 0x45, Scroll = 0x46,
	Numpad7 = 0x47, Numpad8 = 0x48, Numpad9 = 0x49, Subtract = 0x4A, Numpad4 = 0x4B, Numpad5 = 0x4C, Numpad6 = 0x4D, Add = 0x4E,
	Numpad1 = 0x4F, Numpad2 = 0x50, Numpad3 = 0x51, Numpad0 = 0x52, Decimal = 0x53,
	Oem102 = 0x56, F11 = 0x57, F12 = 0x58,
	Kana = 0x70, AbntC1 = 0x73, Convert = 0x79, NoConvert = 0x7B, Yen = 0x7D,
	Circumflex = 0x90, At = 0x91, Colon = 0x92, Kanji = 0x94,
	NumpadEnter = 0x9C, RControl = 0x9D, Divide = 0xB5, SysRq = 0xB7, RAlt = 0xB8, Pause = 0xC5,
	Home = 0xC7, Up = 0xC8, PgUp = 0xC9, Left = 0xCB, Right = 0xCD, End = 0xCF, Down = 0xD0, PgDn = 0xD1,
	Insert = 0xD2, Delete = 0xD3, LWin = 0xDB, RWin = 0xDC, Apps = 0xDD,
};
inline constexpr int Count = 256;
} // namespace Key

// マウスのボタン (ビット)
namespace Mouse {
enum : int { Left = 1, Right = 2, Middle = 4 };
} // namespace Mouse

namespace input {

// 今押されているキー (キーコードの位置が 1)。前に読んでから今までに押して離したキーも、1 回だけ 1 にする (短く叩いた入力を落とさない)
// (0: 離している・1: 押している・KeyTapped: 前に呼んだときより後に、新しく押された)
// presses: 前に呼んだときより後に押されたキーを、押した順に足す (同じキーを何回も押していれば、その数だけ)
class KeyPress {
public:
	int key = Key::None;
	std::int64_t ns = 0; // 押した時刻 (sys::NowNs の時計)。正確な時刻が分からなければ、イベントを取り出した時刻
};
void KeyboardState(std::array<char, Key::Count>& state, std::vector<KeyPress>* presses = nullptr);
inline constexpr char KeyTapped = 2;
// 押した時刻を正確に取るか。Windows では、別のスレッドで生の入力 (Raw Input) を受け取って、押した瞬間の時刻を付ける
// (ウィンドウのメッセージに付いてくる時刻は、約 16 ミリ秒きざみしかない)。ほかの OS では、いつも正確
void SetPrecisePressTime(bool precise);
// キーの名前 (表示用。今のキーボードの配列で、そのキーで入力される文字など)
std::string KeyName(int key);

// 押されているマウスのボタン (Mouse::Left などの OR)。takeClicks: 前に takeClicks で読んでから今までに押して離したボタンも、1 回だけ入れる
int MouseButtons(bool takeClicks = false);
// マウスの位置 (ゲームの画面の座標)
void MousePosition(int& x, int& y);
// マウスをゲームの画面の (x, y) へ動かす (画面の外は端に収める)。
// ゲームのウィンドウが前に無い (ほかのアプリ・譜面エディターのウィンドウを使っている)・しまってあるときは、動かさずに false
bool SetMousePosition(double x, double y);
// ゲームの画面の上で、マウスのカーソルを出すか (毎フレーム呼ぶ)。ゲームのウィンドウが前に無い (ほかのアプリ・譜面エディターを使っている) ときは、いつも出す
void SetCursorVisible(bool visible);
// ホイールを奥へ回した量 (前に読んでからの合計)。reset なら 0 に戻す
int MouseWheel(bool reset = true);

} // namespace input

namespace sdl { struct TextBox; }
class Font;

// 文字入力欄 (1 行)。有効にしている間は文字入力 (IME を含む) を受け付ける。同時に有効にできるのは 1 つ
class TextInput {
public:
	enum class Status { Editing, Accepted, Canceled };

	TextInput() = default;
	// maxChars: 文字数の上限 (0 なら無し)。cancelable: Esc で取り消せる
	static TextInput Make(size_t maxChars = 0, bool cancelable = true);

	bool IsValid() const { return box_ != nullptr; }
	explicit operator bool() const { return IsValid(); }
	// 受け付けるのをやめて、空 (無効) にする
	void Reset() {
		Deactivate();
		box_.reset();
	}

	// 入力を受け付け始める (状態は Editing に戻る)
	void Activate() const;
	// 入力を受け付けるのをやめる
	void Deactivate() const;
	bool IsActive() const;
	// Enter で Accepted、Esc で Canceled になり、受け付けるのをやめる
	Status State() const;
	std::string Text() const;
	// 文字列を置き換える (カーソルは末尾)
	void SetText(const std::string& text) const;
	// IME で変換中か (そのキーは IME が使う)
	bool IsComposing() const;
	// 表示する文字列 (入力した文字の、カーソルの所に、IME で変換中の文字を入れたもの)
	std::string ShownText() const;
	// ShownText をコンソール風の文字 (gfx::DrawConsoleString) で (x, y) に描いた上に、カーソルと、変換中の文字の下線を描く。IME の候補の窓の場所も決める
	void DrawConsoleCaret(float x, float y) const;

	// どれかの入力欄 (UI の文書 (UiView) のものも) が有効か
	static bool AnyActive();

private:
	std::shared_ptr<sdl::TextBox> box_;
};

} // namespace tmg
