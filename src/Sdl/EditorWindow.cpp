// SDL3 のラッパー: 譜面エディターのウィンドウ
#include "Sdl/EditorWindow.h"
#include "Sdl/GpuInternal.h"
#include "Sdl/Internal.h"

#include <algorithm>
#include <cstdint>

namespace tmg::sdl {
namespace {

#if TMG_EDITOR
class EditorState {
public:
	SDL_Window* window = nullptr;
	std::shared_ptr<GpuImage> target; // 描画先 (ウィンドウと同じ大きさ)
	bool closeRequested = false;  // 閉じるボタンが押された (TakeEditorCloseRequest で返す)
	bool inFrame = false;         // BeginEditorFrame の後、EndEditorFrame の前
	std::int64_t lastFrameNs = 0; // 最後に作ったフレームの時刻 (画面の更新 1 回に 1 回まで作る)
	ui::EditorWindowPlacement placement; // 最後に読んだ位置と大きさ (最大化していないときのもの)
	std::vector<EditorEvent> events;     // マウス・キー・文字のイベント (TakeEditorEvents で返す)
	std::vector<ui::EditorKeyPress> keyPresses; // 押したキー (TakeEditorKeyPresses で返す)
	// エクスプローラーに落とせる範囲 (SetEditorDropZone。フレームごとに決め直す) と、そこに落としたもの
	bool dropZoneSet = false;
	float dropLeft = 0, dropTop = 0, dropRight = 0, dropBottom = 0;
	std::vector<ui::EditorDrop> drops;
	std::int64_t dragNs = 0;      // OS から持ってきたファイルが最後に動いた時刻 (0 なら持ってきていない)
	float dragX = 0, dragY = 0;
};

EditorState& Ed() {
	static EditorState state;
	return state;
}

// 文字入力 (SDL_EVENT_TEXT_INPUT と IME) は、エディターのウィンドウが入力を受けている間だけ有効にする
// (テキストは文字入力欄ではないので、欄に入るのを待たずに受ける)
void UpdateTextInput() {
	SDL_Window* window = Ed().window;
	const bool focused = SDL_GetKeyboardFocus() == window;
	if (focused && !SDL_TextInputActive(window)) { SDL_StartTextInput(window); }
	if (!focused && SDL_TextInputActive(window)) { SDL_StopTextInput(window); }
}

// 画面に出す方式: 待たない MAILBOX (無ければ VSYNC。どちらも画面の裏の画像を待たずに取るので、ゲームの描画は待たせない)
SDL_GPUPresentMode PresentModeFor(SDL_GPUDevice* device, SDL_Window* window) {
	if (SDL_WindowSupportsGPUPresentMode(device, window, SDL_GPU_PRESENTMODE_MAILBOX)) { return SDL_GPU_PRESENTMODE_MAILBOX; }
	return SDL_GPU_PRESENTMODE_VSYNC;
}

void DestroyEditor() {
	EditorState& e = Ed();
	if (e.window == nullptr) { return; }
	if (e.inFrame) { EndTarget(); }
	SDL_GPUDevice* device = GpuDevice();
	if (device != nullptr) { SDL_WaitForGPUIdle(device); } // このウィンドウに送ったものを描き終えてから捨てる
	if (SDL_TextInputActive(e.window)) { SDL_StopTextInput(e.window); }
	if (device != nullptr) { SDL_ReleaseWindowFromGPUDevice(device, e.window); }
	SDL_DestroyWindow(e.window);
	e = EditorState{};
}
#endif

} // namespace

bool EditorHandleEvent(const SDL_Event& event) {
#if TMG_EDITOR
	EditorState& e = Ed();
	if (e.window == nullptr || SDL_GetWindowFromEvent(&event) != e.window) { return false; }
	if (TestInputState().editorPointer) { // (動作確認用にマウスを動かしてからは、本物のマウスは使わない)
		const bool mouse = event.type >= SDL_EVENT_MOUSE_MOTION && event.type <= SDL_EVENT_MOUSE_WHEEL;
		if (event.type == SDL_EVENT_WINDOW_MOUSE_LEAVE || (mouse && event.motion.which != kTestMouse)) { return true; }
	}
	switch (event.type) {
	case SDL_EVENT_DROP_BEGIN:
	case SDL_EVENT_DROP_POSITION:
		e.dragNs = NowNs();
		e.dragX = event.drop.x;
		e.dragY = event.drop.y;
		return false;
	case SDL_EVENT_DROP_COMPLETE:
		e.dragNs = 0;
		return false;
	case SDL_EVENT_DROP_FILE:
		// エクスプローラーの上に落としたものは、エディターが受け取る (そのフォルダへ写す)。ほかは、ゲームのウィンドウと同じく開く
		if (e.dropZoneSet && event.drop.data != nullptr && event.drop.x >= e.dropLeft && event.drop.x < e.dropRight &&
			event.drop.y >= e.dropTop && event.drop.y < e.dropBottom && e.drops.size() < 256) {
			e.drops.push_back({ event.drop.data, event.drop.x, event.drop.y });
			return true;
		}
		return false;
	case SDL_EVENT_DROP_TEXT:
		return false;
	case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
		e.closeRequested = true;
		return true;
	default:
		if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
			if (const int key = KeyOfScancode((int)event.key.scancode); key != 0 && e.keyPresses.size() < 64) {
				e.keyPresses.push_back({ key, (event.key.mod & SDL_KMOD_SHIFT) != 0, (event.key.mod & SDL_KMOD_CTRL) != 0 });
			}
		}
		if (e.events.size() < 4096) { // (描かれずに、たまり続けないように)
			const char* text = event.type == SDL_EVENT_TEXT_INPUT ? event.text.text : event.type == SDL_EVENT_TEXT_EDITING ? event.edit.text : nullptr;
			e.events.push_back({ event, text != nullptr ? text : "" });
		}
		return true;
	}
#else
	(void)event;
	return false;
#endif
}

SDL_Window* EditorWindow() {
#if TMG_EDITOR
	return Ed().window;
#else
	return nullptr;
#endif
}

std::vector<EditorEvent> TakeEditorEvents() {
	std::vector<EditorEvent> events;
#if TMG_EDITOR
	events.swap(Ed().events);
#endif
	return events;
}

void EditorShutdown() {
#if TMG_EDITOR
	DestroyEditor();
#endif
}

} // namespace tmg::sdl

namespace tmg::ui {

using namespace tmg::sdl;

#if TMG_EDITOR

bool EditorAvailable() { return true; }

namespace {

// (x, y, w, h) のタイトルバーのあたりが、どれかの画面の使える範囲に入っているか (外した画面に残った位置で開かないように)
bool OnSomeDisplay(int x, int y, int w, int h) {
	int count = 0;
	SDL_DisplayID* displays = SDL_GetDisplays(&count);
	if (displays == nullptr) { return false; }
	bool found = false;
	const SDL_Rect title{ x + 8, y, (std::max)(1, (std::min)(w, 200) - 16), 24 };
	for (int i = 0; i < count && !found; ++i) {
		SDL_Rect bounds{};
		if (!SDL_GetDisplayUsableBounds(displays[i], &bounds)) { continue; }
		SDL_Rect overlap{};
		found = SDL_GetRectIntersection(&title, &bounds, &overlap) && overlap.w >= 40 && overlap.h >= 8;
	}
	SDL_free(displays);
	return found;
}

} // namespace

bool OpenEditorWindow(const std::string& title, const EditorWindowPlacement& placement, bool activate, std::string& error) {
	EditorState& e = Ed();
	if (e.window != nullptr) {
		if (activate) { SDL_RaiseWindow(e.window); }
		return true;
	}
	SDL_GPUDevice* device = GpuDevice();
	if (device == nullptr) {
		error = "no GPU device";
		return false;
	}
	// 隠して作り、位置・大きさ・最大化を決めてから出す
	const int width = (std::max)(placement.width, 320), height = (std::max)(placement.height, 240);
	e.window = SDL_CreateWindow(title.c_str(), width, height, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN);
	if (e.window == nullptr) {
		error = std::string("SDL_CreateWindow: ") + SDL_GetError();
		return false;
	}
	if (placement.hasPosition && OnSomeDisplay(placement.x, placement.y, width, height)) { SDL_SetWindowPosition(e.window, placement.x, placement.y); }
	else { SDL_SetWindowPosition(e.window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED); }
	if (placement.maximized) { SDL_MaximizeWindow(e.window); }
	// activate が false なら、出しても入力を受けるウィンドウにしない (起動時に --editor で開くとき。ゲームのウィンドウから入力を奪わない)
	SDL_SetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN, activate ? "1" : "0");
	SDL_ShowWindow(e.window);
	SDL_ResetHint(SDL_HINT_WINDOW_ACTIVATE_WHEN_SHOWN);
	e.placement = placement;
	e.placement.width = width;
	e.placement.height = height;
	if (!SDL_ClaimWindowForGPUDevice(device, e.window)) {
		error = std::string("SDL_ClaimWindowForGPUDevice: ") + SDL_GetError();
		SDL_DestroyWindow(e.window);
		e.window = nullptr;
		return false;
	}
	SDL_SetGPUSwapchainParameters(device, e.window, SDL_GPU_SWAPCHAINCOMPOSITION_SDR, PresentModeFor(device, e.window));

	return true;
}

void CloseEditorWindow() { DestroyEditor(); }

bool GetEditorWindowPlacement(EditorWindowPlacement& placement) {
	EditorState& e = Ed();
	if (e.window == nullptr) { return false; }
	const SDL_WindowFlags flags = SDL_GetWindowFlags(e.window);
	e.placement.maximized = (flags & SDL_WINDOW_MAXIMIZED) != 0;
	// 最大化・最小化しているときの位置と大きさは覚えない (元に戻したときのものを残す)
	if ((flags & (SDL_WINDOW_MAXIMIZED | SDL_WINDOW_MINIMIZED)) == 0) {
		int x = 0, y = 0, w = 0, h = 0;
		if (SDL_GetWindowPosition(e.window, &x, &y) && SDL_GetWindowSize(e.window, &w, &h) && w > 0 && h > 0) {
			e.placement.x = x;
			e.placement.y = y;
			e.placement.width = w;
			e.placement.height = h;
			e.placement.hasPosition = true;
		}
	}
	placement = e.placement;
	return true;
}

bool EditorWindowIsOpen() { return Ed().window != nullptr; }

std::vector<EditorKeyPress> TakeEditorKeyPresses() {
	std::vector<EditorKeyPress> presses;
	presses.swap(Ed().keyPresses);
	return presses;
}

void SetEditorDropZone(float left, float top, float right, float bottom) {
	EditorState& e = Ed();
	e.dropZoneSet = true;
	e.dropLeft = left;
	e.dropTop = top;
	e.dropRight = right;
	e.dropBottom = bottom;
}

std::vector<EditorDrop> TakeEditorDrops() {
	std::vector<EditorDrop> drops;
	drops.swap(Ed().drops);
	return drops;
}

bool EditorDragPosition(float& x, float& y) {
	EditorState& e = Ed();
	// (外へ持ち出したときに知らせが来ないことがあるので、少し動かなければ、持ってきていないことにする)
	if (e.dragNs == 0 || NowNs() - e.dragNs > 400'000'000) { return false; }
	x = e.dragX;
	y = e.dragY;
	return true;
}

bool TakeEditorCloseRequest() {
	EditorState& e = Ed();
	const bool requested = e.closeRequested;
	e.closeRequested = false;
	return requested;
}

bool BeginEditorFrame(int& width, int& height) {
	EditorState& e = Ed();
	if (e.window == nullptr || e.inFrame) { return false; }
	if ((SDL_GetWindowFlags(e.window) & SDL_WINDOW_MINIMIZED) != 0) { return false; }
	// 画面の更新 1 回に 1 回まで (ゲームが VSync を待たずに何度も描くときも、エディターは描きすぎない)
	const std::int64_t now = NowNs();
	const SDL_DisplayMode* mode = SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(e.window));
	const double refresh = mode != nullptr && mode->refresh_rate > 0 ? mode->refresh_rate : 60.0;
	const auto period = (std::int64_t)(1e9 / refresh);
	if (e.lastFrameNs != 0 && now - e.lastFrameNs < period * 9 / 10) { return false; }
	e.lastFrameNs = now;

	if (!SDL_GetWindowSizeInPixels(e.window, &width, &height) || width <= 0 || height <= 0) { return false; }
	if (!e.target || e.target->width != width || e.target->height != height) {
		e.target = CreateSmoothTarget(width, height);
		if (!e.target) { return false; }
	}
	e.dropZoneSet = false; // (エクスプローラーを描いたら、また決める)
	UpdateTextInput();
	BeginTarget(e.target, 0.12f, 0.12f, 0.12f);
	e.inFrame = true;
	return true;
}

void EndEditorFrame() {
	EditorState& e = Ed();
	if (!e.inFrame) { return; }
	e.inFrame = false;
	EndTarget();
	PresentTo(e.window, *e.target);
}

#else

bool EditorAvailable() { return false; }
bool OpenEditorWindow(const std::string&, const EditorWindowPlacement&, bool, std::string& error) {
	error = "this build has no editor (TMG_EDITOR=OFF)";
	return false;
}
bool GetEditorWindowPlacement(EditorWindowPlacement&) { return false; }
void CloseEditorWindow() {}
bool EditorWindowIsOpen() { return false; }
bool TakeEditorCloseRequest() { return false; }
std::vector<EditorKeyPress> TakeEditorKeyPresses() { return {}; }
void SetEditorDropZone(float, float, float, float) {}
std::vector<EditorDrop> TakeEditorDrops() { return {}; }
bool EditorDragPosition(float&, float&) { return false; }
bool BeginEditorFrame(int&, int&) { return false; }
void EndEditorFrame() {}

#endif

} // namespace tmg::ui
