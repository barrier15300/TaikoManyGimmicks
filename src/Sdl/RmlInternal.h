#pragma once
// SDL3 のラッパーの内部: UI の文書 (RML・RCSS) を並べて描く RmlUi に渡すもの
//   描画 (RmlRender.cpp)・文字 (RmlFont.cpp)・アイコン (RmlIcon.cpp)。まとめて使うのは UiView.cpp
#include "Sdl/FontInternal.h"
#include "Sdl/GpuInternal.h"
#include "Sdl/UiView.h"

#include <RmlUi/Core.h>
#include <RmlUi/Core/TextInputContext.h>
#include <RmlUi/Core/TextInputHandler.h>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <tuple>
#include <vector>

namespace tmg::sdl {

// RmlUi に渡す画像 (Rml::TextureHandle の指すもの)
class RmlTexture {
public:
	std::shared_ptr<GpuImage> image;
};

// 文字。フォントは RCSS の font-family の名前で選ぶ:
//   "ui"   … 画面の文字 (下の UiFontPaths)。知らない名前もこれにする
//   "mono" … 等幅 (コマンドコンソールと同じ探し方。日本語は "ui" と同じ)
//   "editor"・"editor-text" … 譜面エディターの部品の文字と、テキスト。設定で選んだフォント (SetEditorFont) で、
//     選んでいなければ、部品は "ui" と同じ、テキストはゲームの既定のフォント (MS ゴシックなど。文字の幅のそろったもの)
// 太さ (font-weight) は普通と太字 (600 以上) の 2 つ。斜体は無い
class RmlFontEngine final : public Rml::FontEngineInterface {
public:
	RmlFontEngine();
	~RmlFontEngine() override;

	// (フォントは自分で探すので、文書からは読まない)
	bool LoadFontFace(const Rml::String&, int, bool, Rml::Style::FontWeight) override { return false; }
	bool LoadFontFace(const Rml::String&, int, const Rml::String&, Rml::Style::FontStyle, Rml::Style::FontWeight, bool) override { return false; }
	bool LoadFontFace(Rml::Span<const Rml::byte>, int, const Rml::String&, Rml::Style::FontStyle, Rml::Style::FontWeight, bool) override { return false; }
	Rml::FontFaceHandle GetFontFaceHandle(const Rml::String& family, Rml::Style::FontStyle style, Rml::Style::FontWeight weight, int size) override;
	Rml::FontEffectsHandle PrepareFontEffects(Rml::FontFaceHandle, const Rml::FontEffectList&) override { return 0; }
	const Rml::FontMetrics& GetFontMetrics(Rml::FontFaceHandle handle) override;
	int GetStringWidth(Rml::FontFaceHandle handle, Rml::StringView text, const Rml::TextShapingContext& shaping, Rml::Character previous) override;
	int GenerateString(Rml::RenderManager& renderManager, Rml::FontFaceHandle handle, Rml::FontEffectsHandle effects, Rml::StringView text,
		Rml::Vector2f position, Rml::ColourbPremultiplied color, float opacity, const Rml::TextShapingContext& shaping, Rml::TexturedMeshList& meshes) override;
	int GetVersion(Rml::FontFaceHandle) override { return version_; } // (フォントを作り直すたびに変わる。変わったら、文字の形を作り直す)
	void ReleaseFontResources() override;
	void Shutdown() override { ReleaseFontResources(); }

	// 文字列の文字を、1 文字ずつ置く: 文字の画像のページ・画面の位置 (x・y は左上、大きさ w・h)・ページの中の範囲 (uv) を add に渡す。
	// (x, top) は 1 行目の左上 (top から 1 em 下までに文字の枠が来る)。返すのは進んだ幅
	using GlyphSink = std::function<void(const std::shared_ptr<GpuImage>& page, float x, float y, float w, float h, float u0, float v0, float u1, float v1)>;
	float PlaceGlyphs(Rml::FontFaceHandle handle, std::string_view text, float x, float top, const GlyphSink& add);
	// 文字列の幅 (丸めない)
	float TextWidth(Rml::FontFaceHandle handle, std::string_view text) const;
	// 譜面エディターのフォント ("パス|番号"。空なら選んでいない)。作ってあるフォントは、ReleaseFontResources で作り直す
	void SetEditorFont(const std::string& path) { editorFont_ = path; }

	// 図形を塗るときに貼る、白い所 (文字のページの中に置き、文字と図形をまとめて描けるようにする)
	class White {
	public:
		std::shared_ptr<GpuImage> image;
		float u = 0, v = 0;
	};
	const White& WhitePixel();

private:
	class Face {
	public:
		std::shared_ptr<FontData> font; // (フォントが 1 つも開けなければ nullptr。文字は出ない)
		Rml::FontMetrics metrics{};
	};
	enum class Family { Ui, Mono, Editor, EditorText };
	using FaceKey = std::tuple<Family, bool, int>; // 種類・太字か・大きさ (px)

	std::map<FaceKey, std::unique_ptr<Face>> faces_;
	std::string editorFont_;
	std::shared_ptr<GlyphPages> pages_;
	std::vector<Rml::CallbackTextureSource> pageTextures_; // ページの画像 (RmlUi に渡すもの)
	White white_;
	int version_ = 0;
};

// 描画: Graphics.cpp の三角形にためる。使えるのは、背景色・枠・角丸・文字・vertical-gradient / horizontal-gradient・transform・アイコン (RmlIcon) で、
// 画像のファイル・filter・box-shadow・mask-image・linear-gradient などは使えない (使わないので作っていない)
class RmlRenderer final : public Rml::RenderInterface {
public:
	explicit RmlRenderer(RmlFontEngine& fonts) : fonts_(fonts) {}

	Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex> vertices, Rml::Span<const int> indices) override;
	void RenderGeometry(Rml::CompiledGeometryHandle handle, Rml::Vector2f translation, Rml::TextureHandle texture) override;
	void ReleaseGeometry(Rml::CompiledGeometryHandle handle) override;
	Rml::TextureHandle LoadTexture(Rml::Vector2i& size, const Rml::String& source) override;
	Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte> pixels, Rml::Vector2i size) override;
	void ReleaseTexture(Rml::TextureHandle texture) override;
	void EnableScissorRegion(bool enable) override;
	void SetScissorRegion(Rml::Rectanglei region) override;
	void SetTransform(const Rml::Matrix4f* transform) override;

private:
	void ApplyClip() const;

	RmlFontEngine& fonts_;
	std::vector<Vertex> triangles_; // (描くときの作業用)
	std::optional<Rml::Matrix4f> transform_;
	bool clipping_ = false;
	Rml::Rectanglei clip_ = Rml::Rectanglei::MakeInvalid();
};

// 線のアイコンを描く decorator: icon(<名前> <線の太さ>) を登録する (Rml::Initialise の後に。色は文字の色 (color))。
// 返すものは、Rml::Shutdown まで持っておく
std::unique_ptr<Rml::DecoratorInstancer> RegisterRmlIcon();

// 文字入力欄 (<input type="text">・<textarea>) への入力 (画面ごとに 1 つ)。欄に入ると RmlUi が OnActivate を呼ぶ
class RmlTextField final : public Rml::TextInputHandler {
public:
	SDL_Window* window = nullptr; // 欄のあるウィンドウ
	Rml::Context* context = nullptr;
	bool multiline = false;       // Enter で改行する (でなければ、Enter で終わる)
	ui::UiView::TextEnd end = ui::UiView::TextEnd::None;

	bool Active() const { return input_ != nullptr; }
	bool Composing() const { return composeStart_ != composeEnd_; } // IME で変換している
	void OnActivate(Rml::TextInputContext* input) override;
	void OnDeactivate(Rml::TextInputContext* input) override;
	void OnDestroy(Rml::TextInputContext* input) override { OnDeactivate(input); }
	// キーと文字のイベントを欄に渡す (使ったら true)
	bool HandleEvent(const SDL_Event& event);

private:
	void Compose(const SDL_TextEditingEvent& event);

	Rml::TextInputContext* input_ = nullptr;
	int composeStart_ = 0, composeEnd_ = 0; // IME で変換中の文字の範囲 (同じなら変換していない)
};

// RmlUi の画面 1 つ (コンテキストと文書)。ゲームの画面は UiView、譜面エディターのウィンドウは Gui (src/Gui) が使う
class RmlView {
public:
	// 文書 document を開いて出す (size: 画面の大きさ)。prepare: 文書を読む前に呼ぶ。開けなければ nullptr (ログに理由)
	static std::unique_ptr<RmlView> Open(const std::string& document, SDL_Window* window, Rml::Vector2i size, const std::function<void(Rml::Context&)>& prepare);
	~RmlView();
	RmlView(const RmlView&) = delete;
	RmlView& operator=(const RmlView&) = delete;

	Rml::Context& Context() const { return *context_; }
	Rml::ElementDocument& Document() const { return *document_; }
	RmlTextField& Text() { return text_; }
	void SetPointer(const ui::UiView::Pointer& pointer);
	void Update(Rml::Vector2i size);
	// 今の描画先に描く (縁はなめらかにする)
	void Draw();

private:
	RmlView() = default;

	std::string name_; // RmlUi のコンテキストの名前
	Rml::Context* context_ = nullptr;
	Rml::ElementDocument* document_ = nullptr;
	RmlTextField text_;
	ui::UiView::Pointer pointer_;
};

// 自分で作った要素の種類 tag を登録する (RmlUi を片付けるまで持っておく。もう登録してあれば何もしない)。RmlView::Open の prepare の中で呼ぶ
void RegisterRmlElement(const std::string& tag, std::unique_ptr<Rml::ElementInstancer> instancer);
RmlFontEngine& RmlFonts();

} // namespace tmg::sdl
