#pragma once
// SDL3 のラッパー: 初期化・ウィンドウ・イベント・時刻・メッセージボックス
//
// 描画 (Sdl/Graphics.h)・文字 (Sdl/Font.h)・入力 (Sdl/Input.h)・音 (Sdl/Audio.h) は sys::Initialize の後に使う。
// OS ごとの違い (アイコン・コマンドライン引数・DWM の時刻) はこのラッパーの中だけで #ifdef _WIN32 で分ける。

#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace tmg::sys {

// 時計 (Windows では QueryPerformanceCounter、Linux では CLOCK_MONOTONIC を使う)
using Clock = std::chrono::steady_clock;
// 今の時刻 (ns。Clock の起点からの値。差だけに意味がある)
std::int64_t NowNs();

struct WindowSettings {
	std::string title;
	int screenWidth = 1280;  // 描画の座標系の大きさ (ゲームの画面)
	int screenHeight = 720;
	int windowWidth = 0;     // ウィンドウの大きさ (0 以下なら screen と同じ)
	int windowHeight = 0;
	bool fullscreen = false; // フルスクリーン (画面の解像度のまま、枠の無いウィンドウを画面いっぱいに。ゲームの画面は縦横比を保って映す)
	bool vsync = true;       // 画面を出すときに垂直同期を待つ
	bool callerPaces = false; // 垂直同期を待たないとき、描く間隔は呼ぶ側が決めている (FastInput。SetCallerPaces)
	int iconResourceId = 0;  // Windows: exe のリソースのアイコンの ID (0 なら付けない)
	std::string audioDriver; // 音を出す仕組み (SDL のオーディオドライバの名前。空か "Auto" なら SDL の既定。開けなければ既定に戻す)
	int audioBufferFrames = 0; // 音のバッファの大きさ (SDL に頼む長さ。48kHz でのフレーム数。0 以下なら自動: 512 (lowLatencyAudio なら 144)、WSL では 2048)
	bool lowLatencyAudio = false; // 音の遅れを減らす: 装置の周波数のままで開き、短い長さを頼む
	std::string renderDriver; // 描画エンジン (SDL_GPU のドライバの名前。空か "Auto" なら SDL が選ぶ。作れなければ SDL が選ぶものに戻す。
	                          // 環境変数 SDL_GPU_DRIVER があれば、そちらが勝つ)
};

// SDL・ウィンドウ・GPU・音・文字を初期化する。失敗したら false (理由は LastError)
bool Initialize(const WindowSettings& settings);
// 描画の座標系 (ゲームの画面) の大きさを変える (スキンを読み直して rx・ry が変わったとき・設定画面の出入り)。ウィンドウの大きさは変えない (縦横比を保って映す)。
// 失敗したら false (前の大きさのまま。理由は LastError)
bool SetScreenSize(int width, int height);
void Shutdown();
const std::string& LastError();

// イベントを処理する。ウィンドウを閉じる操作があれば false (ClearQuitRequest を呼ぶまで、false を返し続ける)。
// mainLoop: メインループから呼ぶ (この中でウィンドウを動かしている間は、SetModalFrame の処理でゲームを進める)
bool PumpEvents(bool mainLoop = false);
// キー・マウスなどのイベントが来るか、時刻 untilNs (NowNs の時計) になるまで眠る。イベントは取り出さない (この後の PumpEvents で)。
// 細かく待てない環境 (Windows 10 の 1803 より前) では、眠らずにすぐ戻る
void WaitForEvents(std::int64_t untilNs);
// ウィンドウをタイトルバーでつかんで動かしている間 (Windows では、その間 PumpEvents から戻らない) に、
// 1 フレーム分を進める処理 (メインループの 1 回分から、イベントの処理を除いたもの。空なら止まったまま)。
// その中で PumpEvents を呼んでも、イベントは取り出さない (たまったものは、動かし終えてから取り出す)
void SetModalFrame(std::function<void()> frame);
// ウィンドウを閉じる操作を取り消す (終わる前に確かめて、やめたとき)
void ClearQuitRequest();

// 本体のログ (path のファイルと標準エラー)。前の回のログは「名前.prev.拡張子」に 1 つだけ残す。
// 開いた後は、処理されなかった例外 (落ちたとき) の番号・場所もログに書く。OpenLog の前の Log は標準エラーにだけ出る
void OpenLog(const std::string& path);
void CloseLog();
// ログに 1 つ書く (時刻を付ける。どのスレッドからでも)
void Log(std::string_view message);

// コマンドライン引数 (UTF-8。[0] は exe)。Windows 以外は main の引数を SetCommandLine で渡しておく
void SetCommandLine(int argc, char** argv);
std::vector<std::string> CommandLine();
// 作業フォルダを exe のあるフォルダにする (Skins・Songs・config.json などを exe の横から読むため。
// exe のアイコンに譜面を落としたとき・ショートカットから起動したときなど、作業フォルダが exe のフォルダでないことがある)。
// できなければ false (作業フォルダはそのまま)
bool MoveToExecutableFolder();

// ウィンドウに落とされたファイル (UTF-8 のパス)。受け取った分を返して空にする
std::vector<std::string> TakeDroppedFiles();

// フォルダを選ぶ窓 (OS のもの) を出す (メインスレッドから。すぐ戻る)。選んだら TakePickedFolder で受け取る (やめたら何も来ない)
void PickFolder(const std::string& defaultPath);
// 選んだフォルダ (UTF-8 のパス)。選んでいれば true を返して空にする
bool TakePickedFolder(std::string& path);

// 選べる音を出す仕組み (SDL のオーディオドライバの名前。音を出さないもの (dummy・disk) は除く)・今使っているもの (無ければ空)
std::vector<std::string> AudioDrivers();
std::string CurrentAudioDriver();
// 音の出力を閉じて、driver・bufferFrames・lowLatency (WindowSettings と同じ意味) で開き直す。鳴っている音 (Sound) はそのまま続く。開けなければ false
bool ReopenAudio(const std::string& driver, int bufferFrames, bool lowLatency);
// 選べる描画エンジン (SDL_GPU のドライバの名前。ゲームのシェーダー (SPIR-V・DXIL) を読めるもの)。今使っているものは gfx::DriverName
std::vector<std::string> RenderDrivers();
// 動いている実行ファイルの絶対パス (UTF-8。分からなければ空)
std::string ExecutablePath();

// ファイル・フォルダを OS のごみ箱へ移す (Windows だけ。ほかの OS では移さずに false)。できなければ false (error に短い理由)
bool MoveToTrash(const std::string& path, std::string& error);
// OS のファイルの一覧 (Windows ならエクスプローラー) を開く。select なら path を選んだ状態で (その親のフォルダを)、でなければ path のフォルダそのものを
void RevealInFileManager(const std::string& path, bool select);
// ファイルを OS の既定のアプリで開く (Windows ならダブルクリックと同じ)
void OpenWithDefaultApp(const std::string& path);

void SetWindowTitle(const std::string& title);
void SetWindowSize(int width, int height);
// ウィンドウの中の画素の数 (フルスクリーンなら画面の画素の数)。最小化しているなど、分からなければ false (width・height はそのまま)
bool WindowPixels(int& width, int& height);
// フルスクリーンにする・やめる (やめると、前のウィンドウの大きさに戻る)。できなければ false (理由は LastError)
bool SetFullscreen(bool fullscreen);
bool IsFullscreen();
// 垂直同期を待つかどうか (Initialize の後に変えてもよい)
void SetVSync(bool vsync);
bool VSync();
// 垂直同期を待たないとき、描く間隔を呼ぶ側が画面の更新に合わせて決めているか (FastInput)。
// false なら gfx::Present が画面に出すのを画面の更新 1 回に 1 回までに間引く。true なら毎回出す (間引くと、描く時刻のわずかなずれで 1 回おきに出せなくなる)。
// Vulkan では、true のときの表示の方式を VSYNC (FIFO) にする (変えたら選び直す)
void SetCallerPaces(bool callerPaces);
bool CallerPaces();
// 画面のリフレッシュレート (Hz。取れなければ 60)
int RefreshRate();
// 直近 1 秒の描画回数
float Fps();
// このプロセスのメモリ使用量 (MB。Windows はワーキングセット、Linux は常駐。取れなければ 0)。毎回は測らず 0.5 秒ごとに測り直す
double MemoryMB();

// Windows: 直近の垂直同期の時刻 (NowNs と同じ時計) と周期 (ns)。取れなければ false (Windows 以外は常に false)。
// ウィンドウのある画面の VSync を別のスレッドで待って測る (最初に呼んだときに始める。測れるまでと測れないときは DWM の合成の時刻)
bool LastVBlank(std::int64_t& vblankNs, std::int64_t& periodNs);
// LastVBlank のうち、VSync を待って測ったものだけ (DWM の合成の時刻は使わない。測れていなければ false)。最初に呼んだときに測り始める
bool MeasuredVBlank(std::int64_t& vblankNs, std::int64_t& periodNs);

// 知らせ・確かめのダイアログ。ゲームの画面の中に描く (MessageBox.cpp)。選ぶまで戻らない (その間、ゲームは止まる)。
//   - Enter・Space: 選んでいるボタン。Esc: 取り消し。← →・Tab: ボタンを選ぶ。↑ ↓・ホイール: 長い文を送る。マウスでも押せる
//   - 画面を作る前・作れなかったとき (Initialize の失敗) と、メインスレッド以外からは、OS のメッセージボックスで出す
//   - 中身と選んだボタンは、ログにも書く
//   - 動作確認用: 環境変数 TMG_TEST_NODIALOG があれば出さない (取り消しを選んだことにする)
enum class MessageKind { Information, Warning, Error };
void ShowMessage(const std::string& text, const std::string& title, MessageKind kind);
// 知らせ (止めない)。画面の下に出して、数秒たつと消える (長い文ほど長く。続きはログ)。ログにも書く。メインスレッドから。
// action: 押したときにすること (DismissNoticeAt が返す。空なら閉じるだけ)。あるものは長く出し、同じ action の前の知らせは消す
void PostNotice(const std::string& text, const std::string& title, MessageKind kind, const std::string& action = {});
// 知らせを描く (毎フレーム、画面を出す前に。SceneDirector)
void DrawNotices();
// 位置 (x, y。画面の座標) にある知らせを閉じる (クリック。最後に描いた範囲で見る)。閉じたら、その知らせの action を返す
// (右上の × を押したときは空。そのクリックは画面に渡さない)。知らせが無ければ nullopt
std::optional<std::string> DismissNoticeAt(int x, int y);
// OK / キャンセルを選ぶ。OK なら true。cancel はキャンセルのボタンの文字
bool Confirm(const std::string& text, const std::string& title, const std::string& cancel);
// エラーを出して、再試行するかを選ぶ。再試行なら true。retry・back はボタンの文字
bool AskRetry(const std::string& text, const std::string& title, const std::string& retry, const std::string& back);

// OS で選んでいる言語 (ISO 639 の小文字。"ja"・"en" など。よく使う順。分からなければ空)
std::vector<std::string> PreferredLanguages();

// 0..max の乱数 (max も含む。max が 0 以下なら 0)。メインスレッドから使う
int Random(int max);

// 今の日時 (ローカル時刻)
struct DateTime {
	int year = 0, month = 0, day = 0, hour = 0, minute = 0, second = 0;
};
DateTime Now();

} // namespace tmg::sys
