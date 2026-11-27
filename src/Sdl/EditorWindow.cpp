// SDL3 のラッパー: 譜面エディターのウィンドウ (Dear ImGui。imgui_impl_sdl3 と imgui_impl_sdlgpu3 を使う)
#include "Sdl/EditorWindow.h"
#include "Sdl/GpuInternal.h"
#include "Sdl/Internal.h"

#if TMG_EDITOR
#include <imgui.h>
#include <imgui_impl_sdl3.h>
#include <imgui_impl_sdlgpu3.h>
#endif

#include <algorithm>
#include <cstdint>
#include <cstring>

namespace tmg::sdl {
namespace {

#if TMG_EDITOR
constexpr float kFontSize = 16.0f; // 文字の大きさ (px。SetEditorFont を呼ぶまで)

struct EditorState {
	SDL_Window* window = nullptr;
	ImGuiContext* context = nullptr;
	bool closeRequested = false;  // 閉じるボタンが押された (TakeEditorCloseRequest で返す)
	bool inFrame = false;         // BeginEditorFrame の後、EndEditorFrame の前
	std::int64_t lastFrameNs = 0; // 最後に作ったフレームの時刻 (画面の更新 1 回に 1 回まで作る)
	ImFont* font = nullptr;       // 今のフォント (SetEditorFont で入れ替える)
	std::vector<SDL_GPUTexture*> textures; // CreateEditorTexture で作った画像 (閉じるときにすべて捨てる)
	std::vector<SDL_GPUTexture*> released; // フレームを作っている間に捨てた画像 (このフレームの描画がまだ指しているので、描き終えてから放す)
	int generation = 0;           // 開いた回数 (EditorWindowGeneration)
	ui::EditorWindowPlacement placement; // 最後に読んだ位置と大きさ (最大化していないときのもの)
	std::vector<ui::EditorKeyPress> keyPresses; // 押したキー (TakeEditorKeyPresses で返す)
	// エクスプローラーに落とせる範囲 (SetEditorDropZone。フレームごとに決め直す) と、そこに落としたもの
	bool dropZoneSet = false;
	ImVec2 dropZoneMin, dropZoneMax;
	std::vector<ui::EditorDrop> drops;
	std::int64_t dragNs = 0;      // OS から持ってきたファイルが最後に動いた時刻 (0 なら持ってきていない)
	ImVec2 dragPosition;
	// (動作確認用) 次のフレームに渡すマウス (SetEditorTestMouse)
	bool testMouse = false;
	ImVec2 testMousePos;
	int testMouseButton = 0;
	int testMouseModifiers = 0;
	float testMouseWheel = 0;
};

EditorState& Ed() {
	static EditorState state;
	return state;
}

// IME の変換の窓の位置 (Dear ImGui が文字入力の位置を知らせてくる)。
// imgui_impl_sdl3 の既定の処理は「今キーボードの入力を受けているウィンドウ」で文字入力を始めるので、ゲームのウィンドウで IME が開いてしまう。
// そのため置き換えて、エディターのウィンドウが入力を受けているときだけ位置を伝える (文字入力の開始・終了は UpdateTextInput)
void SetImeData(ImGuiContext*, ImGuiViewport*, ImGuiPlatformImeData* data) {
	SDL_Window* window = Ed().window;
	if (window == nullptr || SDL_GetKeyboardFocus() != window || !data->WantVisible) { return; }
	const SDL_Rect rect{ (int)data->InputPos.x, (int)data->InputPos.y, 1, (int)data->InputLineHeight };
	SDL_SetTextInputArea(window, &rect, 0);
}

// 文字入力 (SDL_EVENT_TEXT_INPUT と IME) は、エディターのウィンドウが入力を受けている間だけ有効にする
// (ImGuiColorTextEdit は Dear ImGui の文字入力欄を使わないので、Dear ImGui からは文字入力を始めてもらえない)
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

// フォントを作る: main ("パス|番号"。空なら無し) に、既定のフォント (ゲームの既定のフォントと同じ。日本語の出る MS ゴシックなど) を
// 足したもの (main に無い文字は既定のフォントで出す)。Dear ImGui 1.92 はフォントの文字を使うときに作るので、文字の範囲 (グリフの範囲) は
// 指定しなくても日本語が出る。main を開けなければ false (既定のフォントだけで作る)
bool BuildFont(const std::string& main, float size) {
	EditorState& e = Ed();
	ImFontAtlas* atlas = ImGui::GetIO().Fonts;
	if (e.font != nullptr) {
		atlas->RemoveFont(e.font);
		e.font = nullptr;
	}
	auto add = [&](const std::string& spec) {
		const auto [path, index] = SplitFontFaceIndex(spec);
		ImFontConfig config;
		config.FontNo = index;
		config.MergeMode = e.font != nullptr;
		ImFont* font = atlas->AddFontFromFileTTF(path.c_str(), size, &config);
		if (e.font == nullptr) { e.font = font; }
		return font != nullptr;
	};
	const bool ok = main.empty() || add(main);
	for (const std::string& path : DefaultFontPaths()) { add(path); }
	if (e.font == nullptr) {
		Log("editor: no font could be loaded (using the Dear ImGui default font; Japanese will not be shown)");
		e.font = atlas->AddFontDefault();
	}
	ImGui::GetIO().FontDefault = e.font;
	ImGuiStyle& style = ImGui::GetStyle();
	style.FontSizeBase = size;
	style._NextFrameFontSizeBase = size; // (Dear ImGui 1.92 で、フレームの外から大きさを変えるときのやり方)
	return ok;
}

// Visual Studio の暗い色合いに近い見た目 (角を丸めない・細い枠・青い選択の印)
void ApplyVisualStudioStyle() {
	ImGui::StyleColorsDark();
	ImGuiStyle& style = ImGui::GetStyle();
	style.WindowRounding = 0;
	style.ChildRounding = 0;
	style.FrameRounding = 2;
	style.PopupRounding = 0;
	style.ScrollbarRounding = 0;
	style.GrabRounding = 2;
	style.TabRounding = 0;
	style.WindowBorderSize = 1;
	style.ChildBorderSize = 1;
	style.PopupBorderSize = 1;
	style.FrameBorderSize = 0;
	style.TabBorderSize = 0;
	style.TabBarBorderSize = 1;
	style.TabBarOverlineSize = 2;
	style.DockingSeparatorSize = 2;
	style.WindowPadding = ImVec2(6, 6);
	style.FramePadding = ImVec2(6, 3);
	style.ItemSpacing = ImVec2(6, 4);
	style.ScrollbarSize = 14;
	style.WindowMenuButtonPosition = ImGuiDir_None; // (ドッキングしたタブの左の三角は出さない)
	auto rgb = [](int r, int g, int b, float a = 1.0f) { return ImVec4(r / 255.0f, g / 255.0f, b / 255.0f, a); };
	const ImVec4 background = rgb(30, 30, 30), panel = rgb(37, 37, 38), chrome = rgb(45, 45, 48), border = rgb(63, 63, 70);
	const ImVec4 accent = rgb(0, 122, 204), hover = rgb(62, 62, 64), highlight = rgb(51, 51, 55);
	ImVec4* c = style.Colors;
	c[ImGuiCol_Text] = rgb(241, 241, 241);
	c[ImGuiCol_TextDisabled] = rgb(130, 130, 130);
	c[ImGuiCol_WindowBg] = panel;
	c[ImGuiCol_ChildBg] = background;
	c[ImGuiCol_PopupBg] = rgb(27, 27, 28);
	c[ImGuiCol_Border] = border;
	c[ImGuiCol_BorderShadow] = rgb(0, 0, 0, 0);
	c[ImGuiCol_FrameBg] = rgb(51, 51, 55);
	c[ImGuiCol_FrameBgHovered] = hover;
	c[ImGuiCol_FrameBgActive] = rgb(0, 122, 204, 0.6f);
	c[ImGuiCol_TitleBg] = chrome;
	c[ImGuiCol_TitleBgActive] = chrome;
	c[ImGuiCol_TitleBgCollapsed] = chrome;
	c[ImGuiCol_MenuBarBg] = chrome;
	c[ImGuiCol_ScrollbarBg] = rgb(30, 30, 30, 0);
	c[ImGuiCol_ScrollbarGrab] = rgb(104, 104, 104);
	c[ImGuiCol_ScrollbarGrabHovered] = rgb(158, 158, 158);
	c[ImGuiCol_ScrollbarGrabActive] = rgb(239, 235, 239);
	c[ImGuiCol_CheckMark] = rgb(255, 255, 255);
	c[ImGuiCol_SliderGrab] = accent;
	c[ImGuiCol_SliderGrabActive] = rgb(28, 151, 234);
	c[ImGuiCol_Button] = highlight;
	c[ImGuiCol_ButtonHovered] = hover;
	c[ImGuiCol_ButtonActive] = accent;
	c[ImGuiCol_Header] = highlight;
	c[ImGuiCol_HeaderHovered] = hover;
	c[ImGuiCol_HeaderActive] = rgb(0, 122, 204, 0.8f);
	c[ImGuiCol_Separator] = border;
	c[ImGuiCol_SeparatorHovered] = accent;
	c[ImGuiCol_SeparatorActive] = accent;
	c[ImGuiCol_ResizeGrip] = rgb(0, 0, 0, 0);
	c[ImGuiCol_ResizeGripHovered] = accent;
	c[ImGuiCol_ResizeGripActive] = accent;
	c[ImGuiCol_InputTextCursor] = rgb(241, 241, 241);
	c[ImGuiCol_Tab] = chrome;
	c[ImGuiCol_TabHovered] = rgb(28, 151, 234);
	c[ImGuiCol_TabSelected] = accent;
	c[ImGuiCol_TabSelectedOverline] = accent;
	c[ImGuiCol_TabDimmed] = chrome;
	c[ImGuiCol_TabDimmedSelected] = rgb(63, 63, 70);
	c[ImGuiCol_TabDimmedSelectedOverline] = rgb(63, 63, 70);
	c[ImGuiCol_DockingPreview] = rgb(0, 122, 204, 0.5f);
	c[ImGuiCol_DockingEmptyBg] = background;
	c[ImGuiCol_TableHeaderBg] = chrome;
	c[ImGuiCol_TableBorderStrong] = border;
	c[ImGuiCol_TableBorderLight] = rgb(50, 50, 54);
	c[ImGuiCol_TableRowBgAlt] = rgb(255, 255, 255, 0.03f);
	c[ImGuiCol_TextSelectedBg] = rgb(38, 79, 120);
	c[ImGuiCol_NavCursor] = accent;
	c[ImGuiCol_ModalWindowDimBg] = rgb(0, 0, 0, 0.45f);
}

// フレームを作っている間に捨てた画像を放す (そのフレームを描き終えた後に)
void ReleasePendingTextures(EditorState& e) {
	SDL_GPUDevice* device = GpuDevice();
	for (SDL_GPUTexture* texture : e.released) {
		if (device != nullptr) { SDL_ReleaseGPUTexture(device, texture); }
	}
	e.released.clear();
}

void DestroyEditor() {
	EditorState& e = Ed();
	if (e.window == nullptr) { return; }
	if (e.inFrame) { ImGui::EndFrame(); }
	SDL_GPUDevice* device = GpuDevice();
	if (device != nullptr) { SDL_WaitForGPUIdle(device); } // このウィンドウに送ったものを描き終えてから捨てる
	for (SDL_GPUTexture* texture : e.textures) {
		if (device != nullptr) { SDL_ReleaseGPUTexture(device, texture); }
	}
	ReleasePendingTextures(e);
	ImGui_ImplSDLGPU3_Shutdown();
	ImGui_ImplSDL3_Shutdown();
	ImGui::DestroyContext(e.context);
	if (SDL_TextInputActive(e.window)) { SDL_StopTextInput(e.window); }
	if (device != nullptr) { SDL_ReleaseWindowFromGPUDevice(device, e.window); }
	SDL_DestroyWindow(e.window);
	const int generation = e.generation;
	e = EditorState{};
	e.generation = generation;
}
#endif

} // namespace

bool EditorHandleEvent(const SDL_Event& event) {
#if TMG_EDITOR
	EditorState& e = Ed();
	if (e.window == nullptr || SDL_GetWindowFromEvent(&event) != e.window) { return false; }
	switch (event.type) {
	case SDL_EVENT_DROP_BEGIN:
	case SDL_EVENT_DROP_POSITION:
		e.dragNs = NowNs();
		e.dragPosition = ImVec2(event.drop.x, event.drop.y);
		return false;
	case SDL_EVENT_DROP_COMPLETE:
		e.dragNs = 0;
		return false;
	case SDL_EVENT_DROP_FILE:
		// エクスプローラーの上に落としたものは、エディターが受け取る (そのフォルダへ写す)。ほかは、ゲームのウィンドウと同じく開く
		if (e.dropZoneSet && event.drop.data != nullptr && event.drop.x >= e.dropZoneMin.x && event.drop.x < e.dropZoneMax.x &&
			event.drop.y >= e.dropZoneMin.y && event.drop.y < e.dropZoneMax.y && e.drops.size() < 256) {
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
		ImGui::SetCurrentContext(e.context);
		ImGui_ImplSDL3_ProcessEvent(&event);
		return true;
	}
#else
	(void)event;
	return false;
#endif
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

	++e.generation;
	e.context = ImGui::CreateContext();
	ImGui::SetCurrentContext(e.context);
	ImGuiIO& io = ImGui::GetIO();
	io.IniFilename = nullptr; // imgui.ini は書かない (並べ方は Editor/ChartEditor が SaveIniSettingsToMemory で editor_layout.ini に書く)
	io.LogFilename = nullptr;
	io.ConfigFlags |= ImGuiConfigFlags_DockingEnable; // ドッキング (マルチビューポートは使わない: エディターの画面は 1 つのウィンドウの中だけ)
	io.ConfigWindowsMoveFromTitleBarOnly = true;
	ApplyVisualStudioStyle();
	ImGui_ImplSDL3_InitForSDLGPU(e.window);
	ImGui_ImplSDLGPU3_InitInfo info{};
	info.Device = device;
	info.ColorTargetFormat = SDL_GetGPUSwapchainTextureFormat(device, e.window);
	info.MSAASamples = SDL_GPU_SAMPLECOUNT_1;
	ImGui_ImplSDLGPU3_Init(&info);
	ImGui::GetPlatformIO().Platform_SetImeDataFn = SetImeData;
	BuildFont("", kFontSize);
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
	e.dropZoneMin = ImVec2(left, top);
	e.dropZoneMax = ImVec2(right, bottom);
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
	x = e.dragPosition.x;
	y = e.dragPosition.y;
	return true;
}

void SetEditorTestMouse(float x, float y, int button, int modifiers, float wheel) {
	EditorState& e = Ed();
	e.testMouse = true;
	e.testMousePos = ImVec2(x, y);
	e.testMouseButton = button;
	e.testMouseModifiers = modifiers;
	e.testMouseWheel = wheel;
}

bool TakeEditorCloseRequest() {
	EditorState& e = Ed();
	const bool requested = e.closeRequested;
	e.closeRequested = false;
	return requested;
}

bool BeginEditorFrame() {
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

	ImGui::SetCurrentContext(e.context);
	e.dropZoneSet = false; // (エクスプローラーを描いたら、また決める)
	UpdateTextInput();
	ImGui_ImplSDLGPU3_NewFrame();
	ImGui_ImplSDL3_NewFrame();
	if (e.testMouse) {
		// (本当のマウスの知らせ (ImGui_ImplSDL3_NewFrame) より後に入れて、こちらを使わせる)
		e.testMouse = false;
		ImGui::GetIO().AddMousePosEvent(e.testMousePos.x, e.testMousePos.y);
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Left, e.testMouseButton == 1);
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Right, e.testMouseButton == 2);
		ImGui::GetIO().AddMouseButtonEvent(ImGuiMouseButton_Middle, e.testMouseButton == 3);
		if (e.testMouseWheel != 0) { ImGui::GetIO().AddMouseWheelEvent(0, e.testMouseWheel); }
		ImGui::GetIO().AddKeyEvent(ImGuiMod_Ctrl, (e.testMouseModifiers & 1) != 0);
		ImGui::GetIO().AddKeyEvent(ImGuiMod_Shift, (e.testMouseModifiers & 2) != 0);
		ImGui::GetIO().AddKeyEvent(ImGuiMod_Alt, (e.testMouseModifiers & 4) != 0);
	}
	ImGui::NewFrame();
	e.inFrame = true;
	return true;
}

void EndEditorFrame() {
	EditorState& e = Ed();
	if (!e.inFrame) { return; }
	e.inFrame = false;
	ImGui::Render();
	ImDrawData* drawData = ImGui::GetDrawData();
	SDL_GPUDevice* device = GpuDevice();
	SDL_GPUCommandBuffer* commandBuffer = device != nullptr ? SDL_AcquireGPUCommandBuffer(device) : nullptr;
	if (commandBuffer == nullptr) {
		ReleasePendingTextures(e);
		return;
	}
	const bool empty = drawData->DisplaySize.x <= 0 || drawData->DisplaySize.y <= 0;
	// 頂点と画像 (フォントの文字など) はレンダーパスの前に送る
	if (!empty) { ImGui_ImplSDLGPU3_PrepareDrawData(drawData, commandBuffer); }
	// 画面の裏の画像は待たずに取る (空いていなければ、このフレームは出さない)
	SDL_GPUTexture* swapchain = nullptr;
	if (!empty && SDL_AcquireGPUSwapchainTexture(commandBuffer, e.window, &swapchain, nullptr, nullptr) && swapchain != nullptr) {
		SDL_GPUColorTargetInfo target{};
		target.texture = swapchain;
		target.clear_color = SDL_FColor{ 0.08f, 0.08f, 0.10f, 1.0f };
		target.load_op = SDL_GPU_LOADOP_CLEAR;
		target.store_op = SDL_GPU_STOREOP_STORE;
		SDL_GPURenderPass* pass = SDL_BeginGPURenderPass(commandBuffer, &target, 1, nullptr);
		ImGui_ImplSDLGPU3_RenderDrawData(drawData, commandBuffer, pass);
		SDL_EndGPURenderPass(pass);
	}
	SDL_SubmitGPUCommandBuffer(commandBuffer);
	ReleasePendingTextures(e); // (送った後なら、GPU が使い終わってから解放される)
}

int EditorWindowGeneration() { return Ed().generation; }

bool SetEditorFont(const std::string& spec, float size, std::string& result) {
	EditorState& e = Ed();
	result.clear();
	if (e.window == nullptr || e.inFrame) { return false; }
	ImGui::SetCurrentContext(e.context);
	const std::string chosen = ResolveFontSpec(spec);
	const bool found = !chosen.empty() || spec.find_first_not_of(" \t") == std::string::npos;
	const bool opened = BuildFont(chosen, std::clamp(size, 6.0f, 96.0f));
	if (!chosen.empty() && opened) { result = chosen; }
	Log("editor font: " + (result.empty() ? std::string("(default font)") : result));
	return found && opened;
}

std::uint64_t CreateEditorTexture(int width, int height, const std::uint32_t* rgba) {
	EditorState& e = Ed();
	SDL_GPUDevice* device = GpuDevice();
	if (e.window == nullptr || device == nullptr || width <= 0 || height <= 0 || rgba == nullptr) { return 0; }
	SDL_GPUTextureCreateInfo info{};
	info.type = SDL_GPU_TEXTURETYPE_2D;
	info.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
	info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
	info.width = (Uint32)width;
	info.height = (Uint32)height;
	info.layer_count_or_depth = 1;
	info.num_levels = 1;
	info.sample_count = SDL_GPU_SAMPLECOUNT_1;
	SDL_GPUTexture* texture = SDL_CreateGPUTexture(device, &info);
	if (texture == nullptr) {
		Log(std::string("editor: SDL_CreateGPUTexture: ") + SDL_GetError());
		return 0;
	}
	// 送る (コピーのパスだけのコマンドバッファをすぐ出す。後で描くコマンドバッファより先に GPU で行われる)
	const auto size = (Uint32)((size_t)width * (size_t)height * 4);
	SDL_GPUTransferBufferCreateInfo transferInfo{};
	transferInfo.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
	transferInfo.size = size;
	SDL_GPUTransferBuffer* transfer = SDL_CreateGPUTransferBuffer(device, &transferInfo);
	void* mapped = transfer != nullptr ? SDL_MapGPUTransferBuffer(device, transfer, false) : nullptr;
	SDL_GPUCommandBuffer* commands = mapped != nullptr ? SDL_AcquireGPUCommandBuffer(device) : nullptr;
	if (commands == nullptr) {
		if (mapped != nullptr) { SDL_UnmapGPUTransferBuffer(device, transfer); }
		if (transfer != nullptr) { SDL_ReleaseGPUTransferBuffer(device, transfer); }
		SDL_ReleaseGPUTexture(device, texture);
		Log(std::string("editor: texture upload failed: ") + SDL_GetError());
		return 0;
	}
	std::memcpy(mapped, rgba, size);
	SDL_UnmapGPUTransferBuffer(device, transfer);
	SDL_GPUCopyPass* pass = SDL_BeginGPUCopyPass(commands);
	SDL_GPUTextureTransferInfo source{};
	source.transfer_buffer = transfer;
	SDL_GPUTextureRegion region{};
	region.texture = texture;
	region.w = (Uint32)width;
	region.h = (Uint32)height;
	region.d = 1;
	SDL_UploadToGPUTexture(pass, &source, &region, false);
	SDL_EndGPUCopyPass(pass);
	SDL_SubmitGPUCommandBuffer(commands);
	SDL_ReleaseGPUTransferBuffer(device, transfer); // (GPU が使い終わってから解放される)
	e.textures.push_back(texture);
	return (std::uint64_t)(std::uintptr_t)texture;
}

void DestroyEditorTexture(std::uint64_t texture) {
	EditorState& e = Ed();
	auto* pointer = (SDL_GPUTexture*)(std::uintptr_t)texture;
	const auto it = std::find(e.textures.begin(), e.textures.end(), pointer);
	if (pointer == nullptr || it == e.textures.end()) { return; }
	e.textures.erase(it);
	// フレームを作っている間は、まだ放さない: このフレームの描画の一覧が、もうこの画像を指しているかもしれない
	// (スペクトログラムのタイルを描いた後、同じフレームの中で設定を変えて作り直すときなど。放すと、解放済みの画像で描くことになる)
	if (e.inFrame) { e.released.push_back(pointer); }
	else if (SDL_GPUDevice* device = GpuDevice()) { SDL_ReleaseGPUTexture(device, pointer); }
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
void SetEditorTestMouse(float, float, int, int, float) {}
bool BeginEditorFrame() { return false; }
void EndEditorFrame() {}
int EditorWindowGeneration() { return 0; }
bool SetEditorFont(const std::string&, float, std::string& result) {
	result.clear();
	return false;
}
std::uint64_t CreateEditorTexture(int, int, const std::uint32_t*) { return 0; }
void DestroyEditorTexture(std::uint64_t) {}

#endif

} // namespace tmg::ui
