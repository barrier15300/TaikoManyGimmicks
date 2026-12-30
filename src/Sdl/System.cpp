// SDL3 のラッパー: 初期化・ウィンドウ・イベント・時刻・メッセージボックス
#include "Sdl/System.h"
#include "Sdl/Audio.h"
#include "Sdl/Internal.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>
#include <dwmapi.h>
#include <psapi.h>
#else
#include <fstream>
#include <unistd.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstring>
#include <ctime>
#include <exception>
#include <filesystem>
#include <format>
#include <functional>
#include <fstream>
#include <iostream>
#include <mutex>
#include <mutex>
#include <random>
#include <thread>
#include <utility>

namespace tmg::sdl {
namespace {

#ifdef _WIN32
// 細かい時刻まで待てるタイマー (ふつうのタイマーは、15.6 ms の刻みで起きることがある)
class FineTimer {
public:
	FineTimer() : handle_(CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS)), wake_(CreateEventW(nullptr, FALSE, FALSE, nullptr)) {}
	~FineTimer() {
		if (handle_ != nullptr) { CloseHandle(handle_); }
		if (wake_ != nullptr) { CloseHandle(wake_); }
	}
	FineTimer(const FineTimer&) = delete;
	FineTimer& operator=(const FineTimer&) = delete;

	// 眠っていれば起こす (どのスレッドからでも。眠っていなければ、次の WaitWithMessages がすぐ戻る)
	void Wake() const { SetEvent(wake_); }

	// ns たつか、ウィンドウへの合図 (マウスなど) か Wake が来るまで眠る
	void WaitWithMessages(std::int64_t ns) const {
		if (handle_ == nullptr || wake_ == nullptr) { return; }
		LARGE_INTEGER due{};
		due.QuadPart = -(std::max)(ns / 100, std::int64_t{ 1 }); // (100ns 単位。負なら今から)
		if (!SetWaitableTimerEx(handle_, &due, 0, nullptr, nullptr, nullptr, 0)) { return; }
		const HANDLE handles[] = { handle_, wake_ };
		MsgWaitForMultipleObjectsEx(2, handles, INFINITE, QS_ALLINPUT, MWMO_INPUTAVAILABLE);
	}

private:
	HANDLE handle_ = nullptr;
	HANDLE wake_ = nullptr;
};
#endif

struct SystemState {
	bool initialized = false;
#ifdef _WIN32
	FineTimer waitTimer; // WaitForEvents
#endif
	std::thread::id mainThread; // Initialize を呼んだスレッド (画面に描けるスレッド)
	bool quitRequested = false; // ウィンドウを閉じる操作があった (ClearQuitRequest まで覚えている)
	// ウィンドウをつかんで動かしている間 (Windows のモーダルループ) に 1 フレーム進める処理 (sys::SetModalFrame)
	std::function<void()> modalFrame;
	bool modalFrameAllowed = false;    // メインループの PumpEvents の中にいる (ここでだけ進める。ダイアログが回している PumpEvents では進めない)
	bool inModalFrame = false;         // 進めている途中
	int modalFrames = 0;               // 1 回のモーダルループで進めたフレームの数 (抜けたらログに書く)
	std::exception_ptr modalError;     // 進めている間に投げられた例外 (SDL の中を通せないので、PumpEvents から戻るときに投げ直す)
	SDL_Window* window = nullptr;
	int screenW = 1280;
	int screenH = 720;
	bool vsync = true;
	bool callerPaces = false;
	int iconId = 0;
	std::string error;
	std::vector<std::string> args;
	std::vector<std::string> droppedFiles;
	// フォルダを選ぶ窓の結果 (SDL の呼び返しは別のスレッドから来ることがある)
	std::mutex pickMutex;
	std::string pickedFolder;
	bool folderPicked = false;

	// メモリ使用量 (MemoryMB。0.5 秒ごとに測り直す)
	std::int64_t memoryMeasuredNs = 0;
	double memoryMB = 0;

	// FPS
	std::int64_t fpsWindowStart = 0;
	int fpsFrames = 0;
	float fps = 0;
};

SystemState& Sys() {
	static SystemState state;
	return state;
}

#ifdef _WIN32
HWND NativeWindow() {
	SDL_Window* window = Sys().window;
	if (window == nullptr) { return nullptr; }
	return (HWND)SDL_GetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
}

std::string WideToUtf8(const wchar_t* text) {
	if (text == nullptr || *text == L'\0') { return ""; }
	const int length = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr); // (終わりの '\0' を含む)
	if (length <= 1) { return ""; }
	std::string utf8((size_t)length, '\0');
	if (WideCharToMultiByte(CP_UTF8, 0, text, -1, utf8.data(), length, nullptr, nullptr) != length) { return ""; }
	utf8.resize((size_t)length - 1);
	return utf8;
}
#endif

// exe のリソースのアイコンをウィンドウに付ける (Windows だけ)
void ApplyWindowIcon() {
#ifdef _WIN32
	const HWND window = NativeWindow();
	if (window == nullptr || Sys().iconId == 0) { return; }
	const HINSTANCE instance = GetModuleHandleW(nullptr);
	const auto load = [&](int size) {
		return (HICON)LoadImageW(instance, MAKEINTRESOURCEW(Sys().iconId), IMAGE_ICON, size, size, LR_DEFAULTCOLOR);
	};
	// (変数名に small は使えない: Windows のヘッダーが small をマクロにしている)
	if (HICON largeIcon = load(GetSystemMetrics(SM_CXICON))) { SendMessageW(window, WM_SETICON, ICON_BIG, (LPARAM)largeIcon); }
	if (HICON smallIcon = load(GetSystemMetrics(SM_CXSMICON))) { SendMessageW(window, WM_SETICON, ICON_SMALL, (LPARAM)smallIcon); }
#endif
}

} // namespace

SDL_Window* Window() { return Sys().window; }
int ScreenWidth() { return Sys().screenW; }
int ScreenHeight() { return Sys().screenH; }

Viewport PresentViewport(int drawableW, int drawableH) {
	const SystemState& sys = Sys();
	// 縦横比を保って拡大し、余りは黒い帯にする
	const double scale = std::min((double)drawableW / sys.screenW, (double)drawableH / sys.screenH);
	Viewport vp;
	vp.w = std::max(1, (int)std::lround(sys.screenW * scale));
	vp.h = std::max(1, (int)std::lround(sys.screenH * scale));
	vp.x = (drawableW - vp.w) / 2;
	vp.y = (drawableH - vp.h) / 2;
	return vp;
}

void CountFrame() {
	SystemState& sys = Sys();
	const std::int64_t now = NowNs();
	if (sys.fpsWindowStart == 0) { sys.fpsWindowStart = now; }
	++sys.fpsFrames;
	if (now - sys.fpsWindowStart >= 1000000000LL) {
		sys.fps = (float)(sys.fpsFrames * 1e9 / (double)(now - sys.fpsWindowStart));
		sys.fpsFrames = 0;
		sys.fpsWindowStart = now;
	}
}

bool SystemReady() {
	const SystemState& sys = Sys();
	return sys.initialized && sys.window != nullptr && std::this_thread::get_id() == sys.mainThread;
}

bool InModalFrame() { return Sys().inModalFrame; }

namespace {

// WSL の中で動いているか (/proc/sys/kernel/osrelease に "microsoft" か "WSL" が入っている)
bool RunningOnWsl() {
#ifdef _WIN32
	return false;
#else
	std::ifstream file("/proc/sys/kernel/osrelease");
	std::string release;
	std::getline(file, release);
	return release.find("microsoft") != std::string::npos || release.find("Microsoft") != std::string::npos || release.find("WSL") != std::string::npos;
#endif
}

// ウィンドウを動かしている・大きさを変えている間に SDL が送る SDL_EVENT_WINDOW_EXPOSED (data1 = 1) で、ゲームを 1 フレーム進める
bool SDLCALL ModalFrameWatch(void*, SDL_Event* event) {
	SystemState& sys = Sys();
	if (event->type != SDL_EVENT_WINDOW_EXPOSED || event->window.data1 != 1) { return true; }
	if (!sys.modalFrameAllowed || sys.inModalFrame || !sys.modalFrame || std::this_thread::get_id() != sys.mainThread) { return true; }
	sys.inModalFrame = true;
	++sys.modalFrames;
	try {
		sys.modalFrame();
	}
	catch (...) {
		sys.modalError = std::current_exception();
		sys.modalFrameAllowed = false; // (投げ直すまで、もう進めない)
	}
	sys.inModalFrame = false;
	return true;
}

} // namespace

std::filesystem::path PathFromUtf8(std::string_view utf8) {
	// UTF-8 として読めない文字列 (Shift-JIS で保存したスキンのスクリプトに書いたパスなど) は、変換が例外を投げる。
	// 空のパスにして、呼んだ側の「ファイルが無い・読めない」の扱いにする
	try {
		return std::filesystem::path(std::u8string(utf8.begin(), utf8.end()));
	}
	catch (const std::exception&) {
		return {};
	}
}

std::string Utf8FromPath(const std::filesystem::path& path) {
	const std::u8string utf8 = path.u8string();
	return std::string(utf8.begin(), utf8.end());
}

std::string ResolvePath(std::string_view path) {
	std::string p(path);
	std::replace(p.begin(), p.end(), '\\', '/');
	std::error_code error;
	if (p.empty() || std::filesystem::exists(PathFromUtf8(p), error)) { return p; }

	// Windows はファイル名の大文字小文字を区別しないので、ほかの OS では 1 段ずつ大文字小文字を無視して探す
	auto lower = [](std::string s) {
		std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return (char)std::tolower(c); });
		return s;
	};
	const std::filesystem::path whole = PathFromUtf8(p);
	std::filesystem::path current = whole.has_root_path() ? whole.root_path() : std::filesystem::path(".");
	for (const auto& part : whole.relative_path()) {
		const std::string name = Utf8FromPath(part);
		if (name.empty() || name == ".") { continue; }
		std::filesystem::path next = current / part;
		if (!std::filesystem::exists(next, error)) {
			bool found = false;
			for (std::filesystem::directory_iterator it(current, error), end; !error && it != end; it.increment(error)) {
				if (lower(Utf8FromPath(it->path().filename())) == lower(name)) {
					next = it->path();
					found = true;
					break;
				}
			}
			if (!found) { return p; } // 見つからない: 元のパスのまま (呼び出し側で失敗する)
		}
		current = next;
	}
	std::string result = Utf8FromPath(std::filesystem::path(current.generic_u8string()));
	if (result.starts_with("./") && !p.starts_with("./")) { result = result.substr(2); }
	return result;
}

bool ReadWholeFile(const std::string& path, std::vector<unsigned char>& out) {
	// (普通のファイルだけ: フォルダなどは、OS によっては開けてしまい、大きさがでたらめになる)
	const std::filesystem::path filePath = PathFromUtf8(path);
	std::error_code fileError;
	if (!std::filesystem::is_regular_file(filePath, fileError)) { return false; }
	std::ifstream file(filePath, std::ios::binary);
	if (!file) { return false; }
	file.seekg(0, std::ios::end);
	const std::streamoff size = file.tellg();
	if (size < 0) { return false; }
	file.seekg(0, std::ios::beg);
	out.resize((size_t)size);
	if (size > 0) { file.read(reinterpret_cast<char*>(out.data()), size); }
	return (bool)file || file.eof();
}

char32_t NextCodePoint(std::string_view text, size_t& i) {
	const unsigned char c = (unsigned char)text[i];
	int follow = 0;
	char32_t cp = 0;
	if (c < 0x80) { ++i; return c; }
	if ((c & 0xE0) == 0xC0) { follow = 1; cp = c & 0x1F; }
	else if ((c & 0xF0) == 0xE0) { follow = 2; cp = c & 0x0F; }
	else if ((c & 0xF8) == 0xF0) { follow = 3; cp = c & 0x07; }
	else { ++i; return 0xFFFD; }
	if (i + follow >= text.size()) { i = text.size(); return 0xFFFD; } // 途中で切れている
	for (int k = 1; k <= follow; ++k) {
		const unsigned char next = (unsigned char)text[i + k];
		if ((next & 0xC0) != 0x80) { i += k; return 0xFFFD; }
		cp = (cp << 6) | (next & 0x3F);
	}
	i += follow + 1;
	return cp;
}

} // namespace tmg::sdl

namespace tmg::sys {

using namespace tmg::sdl;

std::int64_t NowNs() { return sdl::NowNs(); }

namespace {

// 音の出力を開く (Initialize・ReopenAudio)。音を出す仕組みを決めていれば、それで開く (開けなければ SDL の既定に戻して開き直す)。
// 音はなくても動く (音の出力を開けなければ、音は読み込めない = Sound が無効になる)
bool OpenAudio(const std::string& driver, int bufferFrames, bool lowLatency) {
	const bool chosen = !driver.empty() && driver != "Auto";
	if (chosen) { SDL_SetHint(SDL_HINT_AUDIO_DRIVER, driver.c_str()); }
	else { SDL_ResetHint(SDL_HINT_AUDIO_DRIVER); }
	const auto open = [&] {
		if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) { return false; }
		constexpr int kRate = 48000;
		int rate = kRate;
		// 1 回に取りに来る長さ (48kHz のフレーム数)。512 (約 10ms) を頼む。WSL (WSLg の PulseAudio) では、512 だと先に用意しておける音が 8ms しかなく、
		// 音を作るスレッドが少し待たされるだけで途切れる (CPU が混んでいると 20 秒で 200 回ほど) ので、2048 (約 32ms) にする。
		// (設定 AudioBufferFrames で決めることもできる。環境変数 SDL_AUDIO_DEVICE_SAMPLE_FRAMES があれば、そちらが勝つ)
		int frames = RunningOnWsl() ? 2048 : 512;
		// 音の遅れを減らす (設定 LowLatencyAudio): 装置の周波数のままで開き、短い長さを頼む。
		// WASAPI では、48kHz でない装置を 48kHz で開くと Windows の変換を通り、何を頼んでも 10ms ごとになる (その先に積まれる音も長くなる)。
		// DirectSound は、短い長さを頼むと途切れやすいので、いつもの開き方のまま
		const char* current = SDL_GetCurrentAudioDriver();
		if (lowLatency && current != nullptr && std::string_view(current) != "directsound") {
			SDL_AudioSpec device{};
			if (SDL_GetAudioDeviceFormat(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &device, nullptr) && device.freq >= 8000) { rate = device.freq; }
			if (!RunningOnWsl()) { frames = kRate * 3 / 1000; }
		}
		if (bufferFrames > 0) { frames = bufferFrames; }
		SDL_SetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES, std::to_string((std::max)(1LL, (long long)frames * rate / kRate)).c_str());
		if (AudioInit(rate)) { return true; }
		const std::string error = SDL_GetError();
		SDL_QuitSubSystem(SDL_INIT_AUDIO);
		SDL_SetError("%s", error.c_str());
		return false;
	};
	bool opened = open();
	if (!opened && chosen) {
		Log("audio driver '" + driver + "' failed (" + SDL_GetError() + "), using the default");
		SDL_ResetHint(SDL_HINT_AUDIO_DRIVER);
		opened = open();
	}
	if (!opened) {
		Log(std::string("audio initialization failed (sound is disabled): ") + SDL_GetError());
		return false;
	}
	const char* name = SDL_GetCurrentAudioDriver();
	const char* hint = SDL_GetHint(SDL_HINT_AUDIO_DEVICE_SAMPLE_FRAMES);
	// 頼んだ大きさは約束ではない (WASAPI では、装置の決めた 10 ms ごとになることがある) ので、本当の値も出す
	const audio::OutputFormat output = audio::CurrentOutput();
	Log(std::format("audio driver: {} (buffer: {} frames requested; device: {} Hz, {} frames = {:.1f} ms)", name != nullptr ? name : "?", hint != nullptr ? hint : "?", output.rate, output.frames, output.Milliseconds()));
	return true;
}

} // namespace

bool Initialize(const WindowSettings& settings) {
	SystemState& sys = Sys();
	if (sys.initialized) { return true; }
	sys.screenW = std::max(1, settings.screenWidth);
	sys.screenH = std::max(1, settings.screenHeight);
	sys.vsync = settings.vsync;
	sys.callerPaces = settings.callerPaces;
	sys.iconId = settings.iconResourceId;

	SDL_SetHint(SDL_HINT_VIDEO_X11_NET_WM_BYPASS_COMPOSITOR, "0");
	SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
	if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
		sys.error = std::string("SDL_Init: ") + SDL_GetError();
		Log(sys.error);
		return false;
	}

#ifdef _WIN32
	// 押した時刻を正確に取るとき (input::SetPrecisePressTime)、キーは SDL が別のスレッドで受け取って、イベントに足す。
	// そのときウィンドウへの合図は来ない (先に来て、まだイベントが無いこともある) ので、足したときに WaitForEvents を起こす
	SDL_AddEventWatch([](void*, SDL_Event* event) {
		if (event->type == SDL_EVENT_KEY_DOWN || event->type == SDL_EVENT_KEY_UP) { Sys().waitTimer.Wake(); }
		return true;
	}, nullptr);
#endif

	const int windowW = settings.windowWidth > 0 ? settings.windowWidth : sys.screenW;
	const int windowH = settings.windowHeight > 0 ? settings.windowHeight : sys.screenH;
	// 大きさは設定 (WindowSizeWidth/Height) で決める。マウスでは変えさせない。フルスクリーンは、画面の解像度を変えない (デスクトップの大きさの、枠の無いウィンドウ)
	const SDL_WindowFlags windowFlags = SDL_WINDOW_HIGH_PIXEL_DENSITY | (settings.fullscreen ? SDL_WINDOW_FULLSCREEN : 0);
	sys.window = SDL_CreateWindow(settings.title.c_str(), windowW, windowH, windowFlags);
	if (sys.window == nullptr) {
		sys.error = std::string("SDL_CreateWindow: ") + SDL_GetError();
		Log(sys.error);
		SDL_Quit();
		return false;
	}
	ApplyWindowIcon();
	// 文字入力は入力欄 (TextInput) が有効なときだけ受け付ける
	SDL_StopTextInput(sys.window);

	if (!GraphicsInit(sys.vsync, settings.renderDriver)) {
		sys.error = std::string("GPU: ") + SDL_GetError();
		Log(sys.error);
		SDL_DestroyWindow(sys.window);
		sys.window = nullptr;
		SDL_Quit();
		return false;
	}
	if (!FontInit()) { Log("font initialization failed (text will not be drawn)"); }
	OpenAudio(settings.audioDriver, settings.audioBufferFrames, settings.lowLatencyAudio);
	sys.mainThread = std::this_thread::get_id();
	sys.initialized = true;
	SDL_AddEventWatch(ModalFrameWatch, nullptr);
	return true;
}

void Shutdown() {
	SystemState& sys = Sys();
	SDL_RemoveEventWatch(ModalFrameWatch, nullptr);
	sys.modalFrame = nullptr;
	VBlankTrackerShutdown();
	EditorShutdown();
	NoticeShutdown(); // (知らせのフォント: フォントと画像の後始末より前に)
	AudioShutdown();
	UiShutdown(); // (フォントと画像の後始末より前に)
	FontShutdown();
	InputShutdown();
	GraphicsShutdown();
	if (sys.window != nullptr) {
		SDL_DestroyWindow(sys.window);
		sys.window = nullptr;
	}
	SDL_Quit();
	sys.initialized = false;
}

const std::string& LastError() { return Sys().error; }

bool SetScreenSize(int width, int height) {
	SystemState& sys = Sys();
	width = std::max(1, width);
	height = std::max(1, height);
	if (width == sys.screenW && height == sys.screenH) { return true; }
	const int oldW = sys.screenW, oldH = sys.screenH;
	sys.screenW = width;
	sys.screenH = height;
	if (!GraphicsResizeScreen()) {
		sys.error = std::string("screen: ") + SDL_GetError();
		Log(sys.error);
		sys.screenW = oldW;
		sys.screenH = oldH;
		return false;
	}
	Log("screen: " + std::to_string(width) + "x" + std::to_string(height));
	return true;
}

bool PumpEvents(bool mainLoop) {
	SystemState& sys = Sys();
	// (ウィンドウを動かしている間に進めているフレームの中: イベントは取り出さない。Windows のモーダルループのメッセージ
	//  (ドラッグの終わりなど) を横から取ってしまうので。たまったイベントは、モーダルループを抜けた後に取り出す)
	if (sys.inModalFrame) { return !sys.quitRequested; }
	sys.modalFrameAllowed = mainLoop;
	RunTestInput();
	SDL_Event event;
	bool keepRunning = true;
	while (SDL_PollEvent(&event)) {
		// 譜面エディターのウィンドウのイベント (キー・マウス・ウィンドウの操作) はエディターへ (ゲームには渡さない)
		if (EditorHandleEvent(event)) { continue; }
		switch (event.type) {
		case SDL_EVENT_QUIT:
			keepRunning = false;
			break;
		case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
			// ゲームのウィンドウを閉じる操作 (譜面エディターのウィンドウも開いているときは SDL_EVENT_QUIT が来ないので、ここで終える)
			if (Sys().window != nullptr && event.window.windowID == SDL_GetWindowID(Sys().window)) { keepRunning = false; }
			break;
		case SDL_EVENT_DROP_FILE:
			if (event.drop.data != nullptr) { Sys().droppedFiles.emplace_back(event.drop.data); } // SDL は UTF-8 で渡す
			break;
		default:
			InputHandleEvent(event);
			break;
		}
	}
	sys.modalFrameAllowed = false;
	if (sys.modalFrames > 0) {
		Log("frames while moving the window: " + std::to_string(sys.modalFrames));
		sys.modalFrames = 0;
	}
	if (sys.modalError) { std::rethrow_exception(std::exchange(sys.modalError, nullptr)); }
	// (終わる操作は覚えておく: ゲームの中のダイアログがイベントを処理している間に閉じられても、メインループが気づけるように)
	if (!keepRunning) { sys.quitRequested = true; }
	return !sys.quitRequested;
}

void WaitForEvents(std::int64_t untilNs) {
	const std::int64_t left = untilNs - NowNs();
	if (left <= 0) { return; }
#ifdef _WIN32
	Sys().waitTimer.WaitWithMessages(left);
#else
	// (SDL が待てるのはミリ秒きざみ。端数は眠るだけ)
	constexpr std::int64_t kMs = 1'000'000;
	if (left >= kMs) { SDL_WaitEventTimeout(nullptr, (Sint32)(std::min<std::int64_t>)(left / kMs, 1000)); }
	else { SDL_DelayNS((Uint64)left); }
#endif
}

void SetModalFrame(std::function<void()> frame) { Sys().modalFrame = std::move(frame); }

void ClearQuitRequest() { Sys().quitRequested = false; }

void SetCommandLine(int argc, char** argv) {
	auto& args = Sys().args;
	args.clear();
	for (int i = 0; i < argc; ++i) { args.emplace_back(argv[i] != nullptr ? argv[i] : ""); }
}

bool MoveToExecutableFolder() {
	// (SDL_GetBasePath は SDL_Init の前でも使える。末尾に区切りの付いた UTF-8 のパス)
	const char* base = SDL_GetBasePath();
	if (base == nullptr || *base == '\0') { return false; }
	std::error_code error;
	std::filesystem::current_path(sdl::PathFromUtf8(base), error);
	return !error;
}

std::vector<std::string> CommandLine() {
#ifdef _WIN32
	// Windows: main の引数は ANSI コードページなので、GetCommandLineW から UTF-8 にする
	std::vector<std::string> args;
	int argc = 0;
	LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
	if (argv == nullptr) { return Sys().args; }
	for (int i = 0; i < argc; ++i) { args.push_back(WideToUtf8(argv[i])); }
	LocalFree(argv);
	return args;
#else
	return Sys().args;
#endif
}

std::vector<std::string> TakeDroppedFiles() {
	std::vector<std::string> files;
	files.swap(Sys().droppedFiles);
	return files;
}

void PickFolder(const std::string& defaultPath) {
	// (filelist: 選んだもの。null なら失敗、空ならやめた)
	SDL_ShowOpenFolderDialog([](void*, const char* const* filelist, int) {
		if (filelist == nullptr || filelist[0] == nullptr) { return; }
		SystemState& sys = Sys();
		const std::lock_guard lock(sys.pickMutex);
		sys.pickedFolder = filelist[0];
		sys.folderPicked = true;
	}, nullptr, Sys().window, defaultPath.empty() ? nullptr : defaultPath.c_str(), false);
}

bool TakePickedFolder(std::string& path) {
	SystemState& sys = Sys();
	const std::lock_guard lock(sys.pickMutex);
	if (!sys.folderPicked) { return false; }
	path = std::move(sys.pickedFolder);
	sys.pickedFolder.clear();
	sys.folderPicked = false;
	return true;
}

namespace {
// UTF-8 の文字列のパス
std::filesystem::path PathOf(const std::string& utf8) { return PathFromUtf8(utf8); }

// 絶対パスにして、区切りを OS のものにそろえる (できなければ空)
std::filesystem::path AbsolutePathOf(const std::string& utf8) {
	std::error_code error;
	const std::filesystem::path absolute = std::filesystem::absolute(PathOf(utf8), error);
	if (error || !absolute.is_absolute()) { return {}; }
	return absolute.lexically_normal().make_preferred();
}
} // namespace

std::vector<std::string> AudioDrivers() {
	std::vector<std::string> drivers;
	for (int i = 0; i < SDL_GetNumAudioDrivers(); ++i) {
		const std::string name = SDL_GetAudioDriver(i);
		if (name != "dummy" && name != "disk") { drivers.push_back(name); }
	}
	return drivers;
}

std::string CurrentAudioDriver() {
	const char* driver = SDL_GetCurrentAudioDriver();
	return driver != nullptr ? driver : "";
}

bool ReopenAudio(const std::string& driver, int bufferFrames, bool lowLatency) {
	if (!Sys().initialized) { return false; }
	// (鳴っている音 (Sound) はミキサーに残したまま、出力だけを閉じて開き直す)
	AudioCloseOutput();
	if (SDL_WasInit(SDL_INIT_AUDIO) != 0) { SDL_QuitSubSystem(SDL_INIT_AUDIO); }
	return OpenAudio(driver, bufferFrames, lowLatency);
}

std::vector<std::string> RenderDrivers() {
	// (作れるかは、作るときに確かめる: GraphicsInit)
	std::vector<std::string> drivers;
	for (int i = 0; i < SDL_GetNumGPUDrivers(); ++i) {
		const std::string name = SDL_GetGPUDriver(i);
		if (name == "direct3d12" || name == "vulkan") { drivers.push_back(name); }
	}
	return drivers;
}

std::string ExecutablePath() {
#ifdef _WIN32
	std::wstring path(MAX_PATH, L'\0');
	for (;;) {
		const DWORD length = GetModuleFileNameW(nullptr, path.data(), (DWORD)path.size());
		if (length == 0) { return {}; }
		if (length < path.size()) {
			path.resize(length);
			return WideToUtf8(path.c_str());
		}
		path.resize(path.size() * 2); // (長いパス: 広げて読み直す)
	}
#else
	std::error_code error;
	const std::filesystem::path path = std::filesystem::read_symlink("/proc/self/exe", error);
	return error ? std::string() : path.string();
#endif
}

bool MoveToTrash(const std::string& path, std::string& error) {
	if (Rehearsal("trash " + path)) {
		error = "TMG_TEST_INPUT";
		return false;
	}
#ifdef _WIN32
	// 絶対パスで渡す: 相対パス (既定の "Songs\…" など) だと、SHFileOperation は FOF_ALLOWUNDO を無視して、
	// ごみ箱へ入れずに消してしまう
	const std::filesystem::path absolute = AbsolutePathOf(path);
	if (absolute.empty()) {
		error = "not an absolute path";
		return false;
	}
	// (SHFileOperation の pFrom は、\0 を 2 つ続けて終える)
	std::wstring from = absolute.wstring();
	from.push_back(L'\0');
	SHFILEOPSTRUCTW operation{};
	operation.wFunc = FO_DELETE;
	operation.pFrom = from.c_str();
	operation.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI;
	const int result = SHFileOperationW(&operation);
	if (result != 0 || operation.fAnyOperationsAborted) {
		error = "SHFileOperation " + std::to_string(result);
		return false;
	}
	return true;
#else
	(void)path;
	error = "no trash on this OS";
	return false;
#endif
}

void OpenWithDefaultApp(const std::string& path) {
	if (Rehearsal("open " + path)) { return; }
#ifdef _WIN32
	ShellExecuteW(nullptr, L"open", PathOf(path).wstring().c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#else
	const std::u8string url = u8"file://" + PathOf(path).u8string();
	SDL_OpenURL(reinterpret_cast<const char*>(url.c_str()));
#endif
}

void RevealInFileManager(const std::string& path, bool select) {
	if (Rehearsal("reveal " + path)) { return; }
#ifdef _WIN32
	// (エクスプローラーには、絶対パスを \ の区切りで渡す。相対パスや / の区切りだと、別のフォルダが開くことがある)
	const std::filesystem::path absolute = AbsolutePathOf(path);
	const std::wstring wide = (absolute.empty() ? PathOf(path) : absolute).wstring();
	if (select) {
		const std::wstring arguments = L"/select,\"" + wide + L"\"";
		ShellExecuteW(nullptr, L"open", L"explorer.exe", arguments.c_str(), nullptr, SW_SHOWNORMAL);
	}
	else { ShellExecuteW(nullptr, L"open", wide.c_str(), nullptr, nullptr, SW_SHOWNORMAL); }
#else
	const std::filesystem::path folder = select ? PathOf(path).parent_path() : PathOf(path);
	const std::u8string url = u8"file://" + folder.u8string();
	SDL_OpenURL(reinterpret_cast<const char*>(url.c_str()));
#endif
}

void SetWindowTitle(const std::string& title) {
	if (Sys().window != nullptr) { SDL_SetWindowTitle(Sys().window, title.c_str()); }
}

void SetWindowSize(int width, int height) {
	if (Sys().window != nullptr && width > 0 && height > 0) { SDL_SetWindowSize(Sys().window, width, height); }
}

bool WindowPixels(int& width, int& height) {
	SDL_Window* window = Sys().window;
	int w = 0, h = 0;
	if (window == nullptr || (SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) != 0 || !SDL_GetWindowSizeInPixels(window, &w, &h) || w <= 0 || h <= 0) { return false; }
	width = w;
	height = h;
	return true;
}

bool SetFullscreen(bool fullscreen) {
	SDL_Window* window = Sys().window;
	if (window == nullptr) { return false; }
	// (画面の解像度は変えない: SDL_SetWindowFullscreenMode を呼ばないと、デスクトップの大きさのフルスクリーンになる)
	if (!SDL_SetWindowFullscreen(window, fullscreen)) {
		Sys().error = std::string("SDL_SetWindowFullscreen: ") + SDL_GetError();
		Log(Sys().error);
		return false;
	}
	Log(fullscreen ? "fullscreen: on" : "fullscreen: off");
	return true;
}

bool IsFullscreen() {
	return Sys().window != nullptr && (SDL_GetWindowFlags(Sys().window) & SDL_WINDOW_FULLSCREEN) != 0;
}

void SetVSync(bool vsync) {
	Sys().vsync = vsync;
	if (Sys().window != nullptr) { GraphicsSetVSync(vsync); }
}

bool VSync() { return Sys().vsync; }

void SetCallerPaces(bool callerPaces) {
	SystemState& sys = Sys();
	const bool changed = sys.callerPaces != callerPaces;
	sys.callerPaces = callerPaces;
	// 表示の方式は呼ぶ側が間隔を決めるかでも変わるので (Vulkan: ChoosePresentModeFor)、変わったら選び直す
	if (changed && sys.window != nullptr) { GraphicsSetVSync(sys.vsync); }
}

bool CallerPaces() { return Sys().callerPaces; }

int RefreshRate() {
	SDL_Window* window = Sys().window;
	const SDL_DisplayID display = window != nullptr ? SDL_GetDisplayForWindow(window) : SDL_GetPrimaryDisplay();
	const SDL_DisplayMode* mode = display != 0 ? SDL_GetCurrentDisplayMode(display) : nullptr;
	if (mode != nullptr && mode->refresh_rate > 0) { return (int)std::lround(mode->refresh_rate); }
	return 60;
}

float Fps() { return Sys().fps; }

double MemoryMB() {
	SystemState& sys = Sys();
	constexpr std::int64_t interval = 500'000'000;
	const std::int64_t now = NowNs();
	if (sys.memoryMeasuredNs != 0 && now - sys.memoryMeasuredNs < interval) { return sys.memoryMB; }
	sys.memoryMeasuredNs = now;
#ifdef _WIN32
	PROCESS_MEMORY_COUNTERS counters{};
	counters.cb = sizeof(counters);
	if (K32GetProcessMemoryInfo(GetCurrentProcess(), &counters, sizeof(counters))) { sys.memoryMB = counters.WorkingSetSize / (1024.0 * 1024.0); }
#else
	// /proc/self/statm の 2 つ目 (常駐しているページ数)
	std::ifstream statm("/proc/self/statm");
	long long size = 0, resident = 0;
	if (statm >> size >> resident) { sys.memoryMB = resident * (double)sysconf(_SC_PAGESIZE) / (1024.0 * 1024.0); }
#endif
	return sys.memoryMB;
}

bool MeasuredVBlank(std::int64_t& vblankNs, std::int64_t& periodNs) {
#ifdef _WIN32
	const HWND window = NativeWindow();
	return window != nullptr && TrackedVBlank(window, vblankNs, periodNs);
#else
	(void)vblankNs;
	(void)periodNs;
	return false;
#endif
}

bool LastVBlank(std::int64_t& vblankNs, std::int64_t& periodNs) {
#ifdef _WIN32
	const HWND window = NativeWindow();
	if (window == nullptr) { return false; }
	// ウィンドウのある画面の VSync を待って測ったもの (VBlankTracker.cpp)。測れるまでは DWM の合成の時刻
	if (TrackedVBlank(window, vblankNs, periodNs)) { return true; }
	// DWM の時刻は QueryPerformanceCounter の値なので、今の QPC と NowNs の差から NowNs の時計に直す
	const HMONITOR monitor = MonitorFromWindow(window, MONITOR_DEFAULTTOPRIMARY);
	const HMONITOR primary = MonitorFromPoint(POINT{}, MONITOR_DEFAULTTOPRIMARY);
	if (monitor != primary) { return false; } // DWM の時刻は主モニターのもの
	DWM_TIMING_INFO timing{};
	timing.cbSize = sizeof(timing);
	if (FAILED(DwmGetCompositionTimingInfo(nullptr, &timing)) || timing.qpcVBlank == 0 || timing.qpcRefreshPeriod == 0) { return false; }
	LARGE_INTEGER frequency{}, qpcNow{};
	QueryPerformanceFrequency(&frequency);
	QueryPerformanceCounter(&qpcNow);
	const std::int64_t now = NowNs();
	if (frequency.QuadPart <= 0) { return false; }
	const auto toNs = [&](std::int64_t ticks) { return (std::int64_t)((long double)ticks * 1e9L / (long double)frequency.QuadPart); };
	vblankNs = now - toNs((std::int64_t)qpcNow.QuadPart - (std::int64_t)timing.qpcVBlank);
	periodNs = toNs((std::int64_t)timing.qpcRefreshPeriod);
	return periodNs > 0;
#else
	(void)vblankNs;
	(void)periodNs;
	return false;
#endif
}

std::vector<std::string> PreferredLanguages() {
	std::vector<std::string> languages;
	int count = 0;
	if (SDL_Locale** locales = SDL_GetPreferredLocales(&count)) {
		for (int i = 0; i < count; ++i) {
			if (locales[i] != nullptr && locales[i]->language != nullptr) { languages.emplace_back(locales[i]->language); }
		}
		SDL_free(locales);
	}
	return languages;
}

int Random(int max) {
	if (max <= 0) { return 0; }
	static std::mt19937 engine{ std::random_device{}() };
	std::uniform_int_distribution<int> dist(0, max);
	return dist(engine);
}

DateTime Now() {
	const std::time_t now = std::time(nullptr);
	std::tm local{};
#ifdef _WIN32
	localtime_s(&local, &now);
#else
	localtime_r(&now, &local);
#endif
	DateTime result;
	result.year = local.tm_year + 1900;
	result.month = local.tm_mon + 1;
	result.day = local.tm_mday;
	result.hour = local.tm_hour;
	result.minute = local.tm_min;
	result.second = local.tm_sec;
	return result;
}

} // namespace tmg::sys
