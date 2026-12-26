#pragma once
// SDL3 ラッパーの内部で共有するもの (ゲームのコードからは使わない)

#include <SDL3/SDL.h>

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace tmg::sdl {

// ---------------------------------------------------------------------------
// ウィンドウ (System.cpp)
// ---------------------------------------------------------------------------
SDL_Window* Window();
// 描画の座標系の大きさ (ゲームの画面。sys::Initialize で決める)
int ScreenWidth();
int ScreenHeight();

// 画面 (ゲームの画面) をウィンドウに描くときの位置 (ウィンドウの画素)。マウス座標の変換にも使う
struct Viewport {
	int x = 0, y = 0, w = 1, h = 1;
};
// drawableW / drawableH: スワップチェーン (ウィンドウの画素) の大きさ
Viewport PresentViewport(int drawableW, int drawableH);

// ---------------------------------------------------------------------------
// 各部の初期化 (System.cpp から呼ぶ)
// ---------------------------------------------------------------------------
// driver: 描画エンジン (WindowSettings::renderDriver。作れなければ SDL が選ぶものに戻す)
bool GraphicsInit(bool vsync, const std::string& driver);
void GraphicsShutdown();
// ゲームの画面を、今の大きさ (ScreenWidth × ScreenHeight) で作り直す (sys::SetScreenSize)
bool GraphicsResizeScreen();
void GraphicsSetVSync(bool vsync);
bool FontInit();
void FontShutdown();
void InputHandleEvent(const SDL_Event& event);
void InputShutdown();
// 動作確認用の入力 (環境変数 TMG_TEST_INPUT。TestInput.cpp。無ければ何も起きない)。RunTestInput は PumpEvents の最初に呼ぶ
class TestInput {
public:
	bool pointer = false; // マウスを動かしたか (それからは、本物のマウスの代わりに x・y・buttons を使う)
	int x = 0, y = 0;     // ゲームの画面の座標
	int buttons = 0;
	std::array<bool, SDL_SCANCODE_COUNT> keys{}; // 押しているキー (本物のキーに足す)
	std::string shot; // 次に出す画面を撮るときの名前 (空なら撮らない。Graphics.cpp が、撮ったら空にする)
	bool editorPointer = false; // エディターのウィンドウのマウスを動かしたか (それからは、kTestMouse のイベントだけを使う)
	std::string editorShot;     // 次に出すエディターのウィンドウを撮るときの名前
};
constexpr SDL_MouseID kTestMouse = 0x7E57;
void RunTestInput();
TestInput& TestInputState();
// クリップボードの文字 (UTF-8。無ければ空)。UsePrivateClipboard の後は、OS のものを使わない
// (動作確認で、ユーザーのクリップボードを書き換えないように。TMG_TEST_INPUT があれば、初めからそうする)
std::string ClipboardText();
void SetClipboardText(const std::string& text);
void UsePrivateClipboard();
// 動作確認の間 (UsePrivateClipboard を呼んだ後) なら、what をログに書いて true (OS のほかのアプリを開く・ごみ箱へ移すことを、しないで済ませる)
bool Rehearsal(const std::string& what);
// UI の文書の画面 (UiView.cpp): 文字入力欄に入力しているか・その間のキーと文字のイベントを欄に渡す (使ったら true)
bool UiTextActive();
bool UiHandleEvent(const SDL_Event& event);
void UiShutdown(); // (画面をすべて閉じた後、FontShutdown より前に)
// rate: 混ぜる周波数 (Hz)
bool AudioInit(int rate = 48000);
// 音の出力だけを閉じる (鳴っている音はミキサーに残す。AudioInit で開き直せる: sys::ReopenAudio)
void AudioCloseOutput();
void AudioShutdown();
// 譜面エディターのウィンドウ (EditorWindow.cpp)。PumpEvents が最初に渡し、エディターのウィンドウのイベントなら受け取って true
bool EditorHandleEvent(const SDL_Event& event);
void EditorShutdown(); // 開いていれば閉じる (GraphicsShutdown より前に)
SDL_Window* EditorWindow(); // (開いていなければ nullptr)
// エディターのウィンドウのマウス・キー・文字のイベント (起きた順。前に呼んでから)
class EditorEvent {
public:
	SDL_Event event;
	std::string text; // 文字のイベントの文字 (event の指すものは、もう無いかもしれないので使わない)
};
std::vector<EditorEvent> TakeEditorEvents();
// 画面の VSync を別のスレッドで待って測った、直近の VSync の時刻 (NowNs の時計) と周期 (ns) (VBlankTracker.cpp。Windows だけ。
// 最初に呼んだときに測り始め、当てはめられるまで (1 秒足らず)・測れないときは false)
bool TrackedVBlank(void* nativeWindow, std::int64_t& vblankNs, std::int64_t& periodNs);
void VBlankTrackerShutdown(); // (ウィンドウを壊す前に)
// 計算シェーダー (GpuCompute.cpp) を放す (GraphicsShutdown が、デバイスを壊す前に。計算している途中なら終わるのを待ち、その後は CPU で計算させる)
void ComputeShutdown();

// ゲームのウィンドウ以外 (譜面エディター) がキーボード・マウスを受けているか (Input.cpp。その間はゲームからは何も押していないように見せる)
bool OtherWindowHasKeyboard();
bool OtherWindowHasMouse();
// IME の候補の窓を出す所を OS に伝える (Input.cpp。ゲームの画面の座標。(x, y) は入力している文字の左上、cursor はそこからカーソルまでの幅)
void SetImeArea(double x, double y, double height, double cursor);
// スキャンコードの、ゲームのキーコード (Key::xx。無ければ 0。Input.cpp)
int KeyOfScancode(int scancode);
// 既定のフォントのファイル (Font.cpp。FontInit で探したもの。日本語・欧文の順)
const std::vector<std::string>& DefaultFontPaths();
// 文字の幅のそろった、日本語の文字もあるフォント ("パス|番号")。既定のフォントで足りる (Windows の MS ゴシック・TMG_FONT) か、無ければ空
const std::string& FixedFontPath();
// 今のコンソール風のフォントのファイル (Font.cpp。gfx::SetConsoleFont で決めたもの。"パス|番号"。既定のフォントなら空)
const std::string& ConsoleFontPath();
// UI の文書 (RmlUi) の文字を作り直す (コンソール風のフォントを変えたとき。UiView.cpp)
void ReloadUiFonts();
// フォントの指定 (フォントの名前 (ファミリー名・フルネーム。どの言語の名前でも) か、フォントファイルのパス。前後の空白は無視) から、
// 使うファイル ("パス|番号"。番号は .ttc の何番目か) を探す (Font.cpp。名前で探すときはフォントのフォルダを調べるので遅い)。
// 見つからない・空なら空。コンソールのフォント (gfx::SetConsoleFont) と譜面エディターのフォント (EditorWindow.cpp) で使う
std::string ResolveFontSpec(const std::string& spec);
// "パス|番号" をパスと番号 (番号が無ければ 0) に分ける
std::pair<std::string, int> SplitFontFaceIndex(const std::string& spec);

// フレームの終わり (gfx::Present の後) に System が呼ぶ: FPS の計測
void CountFrame();

// ---------------------------------------------------------------------------
// ファイル・文字列
// ---------------------------------------------------------------------------
// UTF-8 の文字列 ⇔ std::filesystem::path
// (Windows の std::filesystem::path(std::string) は ANSI コードページとして読むので、必ずこちらを使う)
std::filesystem::path PathFromUtf8(std::string_view utf8);
std::string Utf8FromPath(const std::filesystem::path& path);
// ファイルを探す (UTF-8)。'\\' と '/' はどちらでもよい。
// 見つからなければ大文字小文字を無視して探す (Windows 用の譜面・スキンを Linux で読むため)
std::string ResolvePath(std::string_view path);
// ファイルを丸ごと読む (path は UTF-8)
bool ReadWholeFile(const std::string& path, std::vector<unsigned char>& out);
// UTF-8 の 1 文字を取り出す (不正なバイトは U+FFFD)。i を次の文字へ進める
char32_t NextCodePoint(std::string_view text, size_t& i);

// 時刻 (ns。std::chrono::steady_clock)
inline std::int64_t NowNs() {
	return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

// ログ (sys::OpenLog のファイルと標準エラー) に書く (Log.cpp。printf 形式は使わない。どのスレッドからでも)
void Log(std::string_view message);

// sys::Initialize が終わっていて、今のスレッドからゲームの画面に描けるか (System.cpp)
bool SystemReady();
// ウィンドウを動かしている間に、ゲームのフレームを進めている途中か (System.cpp。sys::SetModalFrame)
bool InModalFrame();

} // namespace tmg::sdl

namespace tmg::sys {

// 知らせ (PostNotice) の中身と、それを描くフォントを捨てる (MessageBox.cpp)。
// 知らせは静的なものに入っているので、sys::Shutdown で、フォント・画像の後始末より前に呼ぶ
// (呼ばないと、プログラムの最後にフォントが捨てられ、後始末の済んだ FreeType を触って落ちる)
void NoticeShutdown();

} // namespace tmg::sys
