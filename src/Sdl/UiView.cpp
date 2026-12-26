// SDL3 のラッパー: UI の文書で作る画面 (RmlUi)。RmlUi の用意と後始末・マウスと文字の入力・文書のファイル
#include "Sdl/UiView.h"
#include "Sdl/Graphics.h"
#include "Sdl/Internal.h"
#include "Sdl/RmlInternal.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <map>

namespace tmg::sdl {
namespace {

class RmlSystem final : public Rml::SystemInterface {
public:
	~RmlSystem() override {
		for (const auto& [shape, cursor] : cursors_) { SDL_DestroyCursor(cursor); }
	}
	double GetElapsedTime() override { return (double)(NowNs() - start_) * 1e-9; }
	void JoinPath(Rml::String& joined, const Rml::String&, const Rml::String& path) override { joined = path; } // (文書のフォルダは 1 つだけ)
	bool LogMessage(Rml::Log::Type type, const Rml::String& message) override {
		if (type == Rml::Log::LT_ERROR || type == Rml::Log::LT_ASSERT || type == Rml::Log::LT_WARNING) { Log("ui: " + message); }
		return true;
	}
	void SetMouseCursor(const Rml::String& name) override {
		static const std::map<std::string, SDL_SystemCursor, std::less<>> shapes = {
			{ "pointer", SDL_SYSTEM_CURSOR_POINTER }, { "text", SDL_SYSTEM_CURSOR_TEXT }, { "move", SDL_SYSTEM_CURSOR_MOVE },
			{ "ew-resize", SDL_SYSTEM_CURSOR_EW_RESIZE }, { "ns-resize", SDL_SYSTEM_CURSOR_NS_RESIZE },
		};
		const auto found = shapes.find(name);
		const SDL_SystemCursor shape = found != shapes.end() ? found->second : SDL_SYSTEM_CURSOR_DEFAULT;
		SDL_Cursor*& cursor = cursors_[shape];
		if (cursor == nullptr) { cursor = SDL_CreateSystemCursor(shape); }
		if (cursor != nullptr) { SDL_SetCursor(cursor); }
	}
	void SetClipboardText(const Rml::String& text) override { sdl::SetClipboardText(text); }
	void GetClipboardText(Rml::String& text) override { text = ClipboardText(); }
	// (文字入力欄のカーソルが動いたとき) IME の候補の窓を、その近くに出す
	void ActivateKeyboard(Rml::Vector2f caret, float lineHeight) override {
		if (window == nullptr || window == Window()) { SetImeArea(caret.x, caret.y, lineHeight, 0); }
		else {
			const SDL_Rect area{ (int)caret.x, (int)caret.y, 1, (int)lineHeight };
			SDL_SetTextInputArea(window, &area, 0);
		}
	}

	SDL_Window* window = nullptr; // 今、処理している画面のウィンドウ (RmlScope が決める)

private:
	std::int64_t start_ = NowNs();
	std::map<SDL_SystemCursor, SDL_Cursor*> cursors_;
};

// 文書のファイル (埋め込んだものか、TMG_UI_DIR のフォルダのもの)
class RmlFiles final : public Rml::FileInterface {
public:
	std::span<const ui::UiFile> files;

	Rml::FileHandle Open(const Rml::String& path) override {
		auto reader = std::make_unique<Reader>();
		return Read(path, reader->text) ? reinterpret_cast<Rml::FileHandle>(reader.release()) : 0;
	}
	void Close(Rml::FileHandle file) override { delete reinterpret_cast<Reader*>(file); }
	size_t Read(void* buffer, size_t size, Rml::FileHandle file) override {
		auto& reader = *reinterpret_cast<Reader*>(file);
		const size_t count = std::min(size, reader.text.size() - reader.at);
		std::copy_n(reader.text.data() + reader.at, count, static_cast<char*>(buffer));
		reader.at += count;
		return count;
	}
	bool Seek(Rml::FileHandle file, long offset, int origin) override {
		auto& reader = *reinterpret_cast<Reader*>(file);
		const long base = origin == SEEK_SET ? 0 : origin == SEEK_CUR ? (long)reader.at : (long)reader.text.size();
		const long target = base + offset;
		if (target < 0 || target > (long)reader.text.size()) { return false; }
		reader.at = (size_t)target;
		return true;
	}
	size_t Tell(Rml::FileHandle file) override { return reinterpret_cast<const Reader*>(file)->at; }

private:
	class Reader {
	public:
		std::string text;
		size_t at = 0;
	};

	bool Read(const std::string& name, std::string& text) const {
		if (const char* folder = std::getenv("TMG_UI_DIR"); folder != nullptr && *folder != '\0') {
			std::vector<unsigned char> bytes;
			if (ReadWholeFile(Utf8FromPath(PathFromUtf8(folder) / PathFromUtf8(name)), bytes)) {
				text.assign(bytes.begin(), bytes.end());
				return true;
			}
		}
		const auto found = std::find_if(files.begin(), files.end(), [&](const ui::UiFile& file) { return file.name == name; });
		if (found == files.end()) { return false; }
		text = found->text;
		return true;
	}
};

// RmlUi に渡すもの一式。作ると RmlUi を用意し、壊すと片付ける
class Runtime {
public:
	explicit Runtime(std::span<const ui::UiFile> uiFiles) {
		files.files = uiFiles;
		Rml::SetSystemInterface(&system);
		Rml::SetFileInterface(&files);
		Rml::SetFontEngineInterface(&fonts);
		Rml::SetRenderInterface(&renderer);
		ready = Rml::Initialise();
		if (ready) { icon = RegisterRmlIcon(); }
		else { Log("ui: RmlUi could not be initialized"); }
	}
	~Runtime() {
		if (ready) { Rml::Shutdown(); }
	}
	Runtime(const Runtime&) = delete;
	Runtime& operator=(const Runtime&) = delete;

	RmlSystem system;
	RmlFiles files;
	RmlFontEngine fonts;
	RmlRenderer renderer{ fonts };
	std::unique_ptr<Rml::DecoratorInstancer> icon;
	std::map<std::string, std::unique_ptr<Rml::ElementInstancer>> elements; // 自分で作った要素の種類 (RegisterRmlElement)
	bool ready = false;
};

class UiState {
public:
	std::span<const ui::UiFile> files;
	std::unique_ptr<Runtime> runtime; // (初めて画面を開いたときに作る)
	RmlTextField* field = nullptr;    // 今、入力を受けている文字入力欄 (ゲームのウィンドウのもの)
	int views = 0;                    // 開いている画面の数
	int opened = 0;                   // 今までに開いた数 (RmlUi のコンテキストの名前を分ける)
};

UiState& S() {
	static UiState state;
	return state;
}

// これがある間、RmlUi からの知らせ (IME の位置) を window のものにする
class RmlScope {
public:
	explicit RmlScope(SDL_Window* window) {
		if (S().runtime) { S().runtime->system.window = window; }
	}
	~RmlScope() {
		if (S().runtime) { S().runtime->system.window = nullptr; }
	}
	RmlScope(const RmlScope&) = delete;
	RmlScope& operator=(const RmlScope&) = delete;
};

int KeyModifiers() {
	const SDL_Keymod mod = SDL_GetModState();
	int result = 0;
	if ((mod & SDL_KMOD_CTRL) != 0) { result |= Rml::Input::KM_CTRL; }
	if ((mod & SDL_KMOD_SHIFT) != 0) { result |= Rml::Input::KM_SHIFT; }
	if ((mod & SDL_KMOD_ALT) != 0) { result |= Rml::Input::KM_ALT; }
	if ((mod & SDL_KMOD_NUM) != 0) { result |= Rml::Input::KM_NUMLOCK; }
	return result;
}

// 文字入力欄で使うキー (ほかは KI_UNKNOWN)
Rml::Input::KeyIdentifier ToRmlKey(SDL_Keycode key) {
	switch (key) {
	case SDLK_LEFT: return Rml::Input::KI_LEFT;
	case SDLK_RIGHT: return Rml::Input::KI_RIGHT;
	case SDLK_UP: return Rml::Input::KI_UP;
	case SDLK_DOWN: return Rml::Input::KI_DOWN;
	case SDLK_HOME: return Rml::Input::KI_HOME;
	case SDLK_END: return Rml::Input::KI_END;
	case SDLK_BACKSPACE: return Rml::Input::KI_BACK;
	case SDLK_DELETE: return Rml::Input::KI_DELETE;
	case SDLK_KP_1: return Rml::Input::KI_NUMPAD1;
	case SDLK_KP_4: return Rml::Input::KI_NUMPAD4;
	case SDLK_KP_6: return Rml::Input::KI_NUMPAD6;
	case SDLK_KP_7: return Rml::Input::KI_NUMPAD7;
	case SDLK_KP_PERIOD: return Rml::Input::KI_DECIMAL;
	case SDLK_A: return Rml::Input::KI_A;
	case SDLK_C: return Rml::Input::KI_C;
	case SDLK_V: return Rml::Input::KI_V;
	case SDLK_X: return Rml::Input::KI_X;
	case SDLK_RETURN: return Rml::Input::KI_RETURN;
	case SDLK_KP_ENTER: return Rml::Input::KI_NUMPADENTER;
	case SDLK_PAGEUP: return Rml::Input::KI_PRIOR;
	case SDLK_PAGEDOWN: return Rml::Input::KI_NEXT;
	default: return Rml::Input::KI_UNKNOWN;
	}
}

} // namespace

void RmlTextField::OnActivate(Rml::TextInputContext* input) {
	input_ = input;
	composeStart_ = composeEnd_ = 0;
	end = ui::UiView::TextEnd::None;
	if (window == nullptr || window != Window()) { return; } // (譜面エディターのウィンドウは、いつも文字を受けている)
	S().field = this;
	SDL_StartTextInput(window);
}

void RmlTextField::OnDeactivate(Rml::TextInputContext* input) {
	if (input_ != input) { return; }
	input_ = nullptr;
	composeStart_ = composeEnd_ = 0;
	if (S().field != this) { return; }
	S().field = nullptr;
	if (window != nullptr) { SDL_StopTextInput(window); }
}

bool RmlTextField::HandleEvent(const SDL_Event& event) {
	if (!Active() || context == nullptr) { return false; }
	const RmlScope scope(window);
	switch (event.type) {
	case SDL_EVENT_KEY_DOWN: {
		if (Composing()) { return true; } // (IME の変換中のキーは IME が使う)
		const bool enter = event.key.key == SDLK_RETURN || event.key.key == SDLK_KP_ENTER;
		if (enter && !multiline) { end = ui::UiView::TextEnd::Accept; }
		else if (enter) { context->ProcessTextInput('\n'); } // (RmlUi は、改行も文字の入力として受ける)
		else if (event.key.key == SDLK_ESCAPE) { end = ui::UiView::TextEnd::Cancel; }
		else if (const auto key = ToRmlKey(event.key.key); key != Rml::Input::KI_UNKNOWN) { context->ProcessKeyDown(key, KeyModifiers()); }
		return true;
	}
	case SDL_EVENT_TEXT_INPUT:
		context->ProcessTextInput(Rml::String(event.text.text != nullptr ? event.text.text : ""));
		return true;
	case SDL_EVENT_TEXT_EDITING:
		Compose(event.edit);
		return true;
	default:
		return false;
	}
}

// IME の変換中の文字を欄に入れる (決まった文字は、この後に空の変換と SDL_EVENT_TEXT_INPUT で来る)
void RmlTextField::Compose(const SDL_TextEditingEvent& event) {
	const std::string text = event.text != nullptr ? event.text : "";
	const int length = (int)Rml::StringUtilities::LengthUTF8(text);
	const bool composing = Composing();
	if (!composing) { input_->GetSelectionRange(composeStart_, composeEnd_); }
	if (composing || length > 0) { input_->SetText(text, composeStart_, composeEnd_); }
	composeEnd_ = composeStart_ + length;
	input_->SetCompositionRange(composeStart_, composeEnd_);
	if (length > 0 && event.start >= 0 && event.length >= 0) { input_->SetSelectionRange(composeStart_ + event.start, composeStart_ + event.start + event.length); }
	else if (composing || length > 0) { input_->SetCursorPosition(composeEnd_); }
	if (composing && length == 0) { input_->CommitComposition({}); }
}

std::unique_ptr<RmlView> RmlView::Open(const std::string& document, SDL_Window* window, Rml::Vector2i size, const std::function<void(Rml::Context&)>& prepare) {
	UiState& s = S();
	if (!s.runtime) { s.runtime = std::make_unique<Runtime>(s.files); }
	if (!s.runtime->ready) { return nullptr; }
	const RmlScope scope(window);
	std::unique_ptr<RmlView> view(new RmlView());
	view->name_ = "view" + std::to_string(++s.opened);
	view->text_.window = window;
	view->context_ = Rml::CreateContext(view->name_, size, nullptr, &view->text_);
	++s.views; // (この後で失敗したら、壊すときに片付ける)
	if (view->context_ == nullptr) { return nullptr; }
	view->text_.context = view->context_;
	if (prepare) { prepare(*view->context_); }
	view->document_ = view->context_->LoadDocument(document);
	if (view->document_ == nullptr) {
		Log("ui: could not open the document: " + document);
		return nullptr;
	}
	view->document_->Show(Rml::ModalFlag::None, Rml::FocusFlag::None);
	return view;
}

RmlView::~RmlView() {
	UiState& s = S();
	if (!s.runtime || !s.runtime->ready) { return; }
	const RmlScope scope(text_.window);
	Rml::RemoveContext(name_);
	s.runtime->system.SetMouseCursor("");
	if (--s.views == 0) { Rml::ReleaseFontResources(); } // (文字の画像を持ち続けない)
}

void RmlView::SetPointer(const ui::UiView::Pointer& pointer) {
	const RmlScope scope(text_.window);
	const int modifiers = KeyModifiers();
	if (pointer.x != pointer_.x || pointer.y != pointer_.y) { context_->ProcessMouseMove(pointer.x, pointer.y, modifiers); }
	auto button = [&](int index, bool down, bool before) {
		if (down && !before) { context_->ProcessMouseButtonDown(index, modifiers); }
		if (!down && before) { context_->ProcessMouseButtonUp(index, modifiers); }
	};
	button(0, pointer.left, pointer_.left);
	button(1, pointer.right, pointer_.right);
	button(2, pointer.middle, pointer_.middle);
	if (pointer.wheel != 0) { context_->ProcessMouseWheel(Rml::Vector2f(0, -(float)pointer.wheel), modifiers); }
	pointer_ = pointer;
}

void RmlView::Update(Rml::Vector2i size) {
	const RmlScope scope(text_.window);
	context_->SetDimensions(size);
	context_->Update();
}

void RmlView::Draw() {
	const gfx::StateScope state;
	gfx::SetBlend(gfx::Blend::Alpha);
	gfx::SetBright(255, 255, 255);
	gfx::SetAddColor(0, 0, 0);
	gfx::SetFilter(gfx::Filter::Bilinear);
	gfx::SetAlphaTest(gfx::AlphaTest::Default);
	gfx::ResetClip();
	const bool layer = !TargetIsSmooth();
	if (layer) { gfx::BeginSmoothLayer(); }
	context_->Render();
	gfx::ResetClip();
	if (layer) { gfx::EndLayer({}, gfx::Blend::Normal, 255); }
}

void RegisterRmlElement(const std::string& tag, std::unique_ptr<Rml::ElementInstancer> instancer) {
	auto& elements = S().runtime->elements;
	if (elements.contains(tag)) { return; }
	Rml::Factory::RegisterElementInstancer(tag, instancer.get());
	elements.emplace(tag, std::move(instancer));
}

RmlFontEngine& RmlFonts() { return S().runtime->fonts; }

void ReloadUiFonts() {
	if (S().views > 0) { Rml::ReleaseFontResources(); } // (次に使うときに作り直す)
}

bool UiTextActive() { return S().field != nullptr; }

bool UiHandleEvent(const SDL_Event& event) { return S().field != nullptr && S().field->HandleEvent(event); }

void UiShutdown() { S().runtime.reset(); }

} // namespace tmg::sdl

namespace tmg::ui {

using namespace tmg::sdl;

class UiView::Impl {
public:
	std::unique_ptr<RmlView> view;
};

void SetUiFiles(std::span<const UiFile> files) { S().files = files; }

std::unique_ptr<UiView> UiView::Open(const std::string& document, const std::function<void(Rml::Context&)>& prepare) {
	auto impl = std::make_unique<Impl>();
	impl->view = RmlView::Open(document, Window(), { gfx::ScreenWidth(), gfx::ScreenHeight() }, prepare);
	return impl->view ? std::unique_ptr<UiView>(new UiView(std::move(impl))) : nullptr;
}

UiView::UiView(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
UiView::~UiView() = default;

Rml::Context& UiView::Context() const { return impl_->view->Context(); }
Rml::ElementDocument& UiView::Document() const { return impl_->view->Document(); }

void UiView::SetScale(float scale) { Context().SetDensityIndependentPixelRatio(std::max(scale, 0.1f)); }
void UiView::SetPointer(const Pointer& pointer) { impl_->view->SetPointer(pointer); }

bool UiView::EditingText() const { return impl_->view->Text().Active(); }
UiView::TextEnd UiView::TakeTextEnd() { return std::exchange(impl_->view->Text().end, TextEnd::None); }

void UiView::Update() { impl_->view->Update({ gfx::ScreenWidth(), gfx::ScreenHeight() }); }

void UiView::Draw() {
	Update();
	impl_->view->Draw();
}

} // namespace tmg::ui
