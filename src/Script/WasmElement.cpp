#include "Script/WasmElement.h"
#include "App/GameContext.h"
#include "Script/ScriptValues.h"
#include "Script/SkinDraw.h"
#include "Script/SkinElements.h"
#include "Script/SkinSound.h"

#include <numbers>
#include <wasmtime.hh>

namespace tmg {

// ============================================================
// 本体の関数 (WebAssembly のモジュール "tmg")
// ============================================================
//
// 書き方 (引数の並び・構造体の形) は Skins/Default/Wasm/tmg_skin.h と同じにする (SKIN_SCRIPT.md の「WebAssembly で書く」)。
// 関数は「R 名前(Host&, 引数…)」の形で書き、DefineAll でリンカーに入れる (引数・戻り値の型から、wasmtime が WebAssembly の関数の形を作る)。
// 文字列は (.wasm のメモリの位置, バイト数) で受け取る (UTF-8)。構造体は (位置, 大きさ) で受け取り、決めた位置から読み書きする
// (どちらも、範囲が .wasm のメモリの中かを確かめる。大きさが足りなければエラー)。

namespace {

constexpr const char* kHostError = "tmg: host error";

// 本体の関数が呼ばれたときの様子 (呼んだ要素・見つけた間違い)
class Host {
public:
	explicit Host(WasmElement& element) : element(element), lang(element.Elements().Context().lang) {}
	WasmElement& element;
	const Localization& lang;
	bool failed = false;

	SkinElements& Elements() const { return element.Elements(); }
	// 間違いを知らせて、呼び出しを止める (戻ったら、何もせずに戻ること)
	void Fail(std::string message) {
		if (failed) { return; }
		element.SetHostError(std::move(message));
		failed = true;
	}
	// .wasm のメモリの [offset, offset + size) (範囲の外なら間違いにして nullptr)
	std::uint8_t* Bytes(std::uint32_t offset, std::uint64_t size) {
		std::uint8_t* bytes = element.Memory(offset, size);
		if (bytes == nullptr) { Fail(lang.Format("WebAssembly のメモリの範囲の外です ({0} から {1} バイト)", (long long)offset, (long long)size)); }
		return bytes;
	}
	std::string Text(std::uint32_t offset, std::uint32_t size) {
		const std::uint8_t* bytes = Bytes(offset, size);
		return bytes != nullptr ? std::string(reinterpret_cast<const char*>(bytes), size) : std::string();
	}
	// 文字を .wasm の buffer (大きさ capacity) に写す (入る分だけ)。全体のバイト数を返す
	std::int32_t CopyOut(std::string_view text, std::uint32_t buffer, std::int32_t capacity) {
		const size_t size = (std::min)((size_t)(std::max)(capacity, 0), text.size());
		std::uint8_t* out = Bytes(buffer, size);
		if (out == nullptr) { return -1; }
		std::memcpy(out, text.data(), size);
		return (std::int32_t)(std::min)(text.size(), (size_t)INT32_MAX);
	}
	// 構造体の置き場 (大きさ size が needed より小さければ間違い)
	std::uint8_t* Struct(std::uint32_t offset, std::int32_t size, std::uint32_t needed, const char* what) {
		if (size < 0 || (std::uint32_t)size < needed) {
			Fail(lang.Format("{0} の大きさが足りません ({1} バイト。{2} バイト要ります。tmg_skin.h を使ってください)", what, (int)size, (int)needed));
			return nullptr;
		}
		return Bytes(offset, needed);
	}
};

bool RequireDrawing(Host& h) {
	if (h.Elements().IsDrawing()) { return true; }
	h.Fail(h.lang.Tr("描く関数は draw の中でだけ使えます"));
	return false;
}
bool RequireLoading(Host& h) {
	if (h.element.IsLoading()) { return true; }
	h.Fail(h.lang.Tr("読む関数 (tmg_load_image など) は tmg_load の中でだけ使えます"));
	return false;
}

std::optional<double> Optional(double value) { return std::isfinite(value) ? std::optional(value) : std::nullopt; }
std::optional<Color> OptColor(std::int32_t color) { return color >= 0 ? std::optional((Color)(std::min)(color, 0xFFFFFF)) : std::nullopt; }
Color ColorOr(std::int32_t color, Color fallback) { return OptColor(color).value_or(fallback); }

// 構造体の読み書き (WebAssembly は little endian。決めた位置から読み書きする)
template<class T>
T Read(const void* data, size_t offset) {
	T value;
	std::memcpy(&value, static_cast<const std::uint8_t*>(data) + offset, sizeof(T));
	return value;
}
template<class T>
void Write(void* data, size_t offset, T value) { std::memcpy(static_cast<std::uint8_t*>(data) + offset, &value, sizeof(T)); }

const ScriptImage* ImageArg(Host& h, std::int32_t handle) {
	const ScriptImage* image = h.element.Images().At(handle);
	if (image == nullptr) { h.Fail(h.lang.Format("画像の番号 {0} はありません (tmg_load_image の戻り値を使ってください)", (int)handle)); }
	return image;
}
const ScriptFont* FontArg(Host& h, std::int32_t handle) {
	const ScriptFont* font = h.element.Fonts().At(handle);
	if (font == nullptr) { h.Fail(h.lang.Format("フォントの番号 {0} はありません (tmg_load_font の戻り値を使ってください)", (int)handle)); }
	return font;
}
SkinDrawOptions::Align AlignOf(std::int32_t align) {
	return align == 1 ? SkinDrawOptions::Align::Center : align == 2 ? SkinDrawOptions::Align::Right : SkinDrawOptions::Align::Left;
}

// ---- 読むもの ----

std::int32_t LoadImage(Host& h, std::uint32_t path, std::uint32_t pathSize, std::int32_t dx, std::int32_t dy, double width, double height) {
	if (!RequireLoading(h)) { return -1; }
	const std::string relative = h.Text(path, pathSize);
	if (h.failed) { return -1; }
	bool loaded = false;
	const ScriptImage* image = SkinDraw::LoadImage(h.Elements(), relative, dx, dy, Optional(width), Optional(height), loaded);
	if (image == nullptr) {
		h.element.LoadProblems().push_back(h.element.Name() + ": " + h.lang.Format("「{0}」は使えません (スキンのフォルダの中のパスを / で区切って書いてください)", relative));
		return -1;
	}
	if (!loaded) { h.element.LoadProblems().push_back(h.element.Name() + ": " + h.lang.Format("画像「{0}」を読めませんでした", *h.Elements().ResolvePath(relative))); }
	return h.element.Images().Add(image);
}

// キャンバス (大きさが 0 以下なら画面の大きさ)。番号は画像と同じ並び
std::int32_t LoadCanvas(Host& h, std::uint32_t name, std::uint32_t nameSize, std::int32_t width, std::int32_t height) {
	if (!RequireLoading(h)) { return -1; }
	const std::string canvasName = h.Text(name, nameSize);
	if (h.failed) { return -1; }
	auto size = [](std::int32_t value) { return value > 0 ? std::optional<double>(value) : std::nullopt; };
	std::string error;
	const ScriptImage* canvas = SkinDraw::LoadCanvas(h.Elements(), canvasName, size(width), size(height), error);
	if (canvas == nullptr) {
		h.element.LoadProblems().push_back(h.element.Name() + ": " + error);
		return -1;
	}
	return h.element.Images().Add(canvas);
}

std::int32_t LoadFont(Host& h, std::uint32_t file, std::uint32_t fileSize, std::uint32_t name, std::uint32_t nameSize,
	double size, double thick, double edge, double space) {
	if (!RequireLoading(h)) { return -1; }
	const std::string path = h.Text(file, fileSize);
	const std::string fontName = h.Text(name, nameSize);
	if (h.failed) { return -1; }
	bool loaded = false;
	const ScriptFont* font = SkinDraw::LoadFont(h.Elements(), path, fontName, size, thick, edge, space, loaded);
	if (font == nullptr) {
		h.element.LoadProblems().push_back(h.element.Name() + ": " + h.lang.Format("「{0}」は使えません (スキンのフォルダの中のパスを / で区切って書いてください)", path));
		return -1;
	}
	// (フォントのファイルは、一緒に配れないことも多い。既定のフォントで描けるので、ダイアログでは知らせない)
	if (!loaded) { h.Elements().WriteLog(h.element.Name() + ": " + h.lang.Format("フォント「{0}」を読めませんでした (既定のフォントで描きます)", path)); }
	return h.element.Fonts().Add(font);
}

// シェーダー・モデルを読む共通のところ: パスを読み、load(パス, 問題) で読んで list に足し、番号を返す
// (load が nullptr ならパスがおかしい。問題 (読めなかった理由) があれば、読み込みの問題として知らせる。無効なものでも番号は返す)
template<class T, class Load>
std::int32_t LoadInto(Host& h, std::uint32_t path, std::uint32_t pathSize, WasmElement::Handles<T>& list, Load load) {
	if (!RequireLoading(h)) { return -1; }
	const std::string relative = h.Text(path, pathSize);
	if (h.failed) { return -1; }
	std::string problem;
	const T* item = load(relative, problem);
	if (item == nullptr) {
		h.element.LoadProblems().push_back(h.element.Name() + ": " + h.lang.Format("「{0}」は使えません (スキンのフォルダの中のパスを / で区切って書いてください)", relative));
		return -1;
	}
	if (!problem.empty()) { h.element.LoadProblems().push_back(h.element.Name() + ": " + problem); }
	return list.Add(item);
}

std::int32_t LoadShader(Host& h, std::uint32_t path, std::uint32_t pathSize) {
	return LoadInto(h, path, pathSize, h.element.Shaders(), [&](const std::string& relative, std::string& problem) {
		std::string error;
		const ScriptShader* shader = SkinDraw::LoadShader(h.Elements(), relative, error);
		if (!error.empty()) { problem = h.lang.Format("シェーダー「{0}」を読めませんでした ({1})", relative, error); }
		return shader;
	});
}
std::int32_t LoadVertexShader(Host& h, std::uint32_t path, std::uint32_t pathSize) {
	return LoadInto(h, path, pathSize, h.element.VertexShaders(), [&](const std::string& relative, std::string& problem) {
		std::string error;
		const ScriptVertexShader* shader = SkinDraw::LoadVertexShader(h.Elements(), relative, error);
		if (!error.empty()) { problem = h.lang.Format("頂点シェーダー「{0}」を読めませんでした ({1})", relative, error); }
		return shader;
	});
}
std::int32_t LoadModel(Host& h, std::uint32_t path, std::uint32_t pathSize) {
	return LoadInto(h, path, pathSize, h.element.Models(), [&](const std::string& relative, std::string& problem) {
		const ScriptModel* model = SkinDraw::LoadModel(h.Elements(), relative);
		if (model != nullptr && !model->model) { problem = h.lang.Format("モデル「{0}」を読めませんでした ({1})", relative, model->error); }
		return model;
	});
}

std::int32_t LoadSound(Host& h, std::uint32_t path, std::uint32_t pathSize, std::int32_t voices) {
	return LoadInto(h, path, pathSize, h.element.Sounds(), [&](const std::string& relative, std::string& problem) {
		const ScriptSound* sound = SkinSound::Load(h.Elements(), relative, voices);
		if (sound != nullptr && !sound->loaded) { problem = h.lang.Format("音「{0}」を読めませんでした", relative); }
		return sound;
	});
}

double ImageWidth(Host& h, std::int32_t handle) {
	const ScriptImage* image = ImageArg(h, handle);
	return image != nullptr ? image->width : 0;
}
double ImageHeight(Host& h, std::int32_t handle) {
	const ScriptImage* image = ImageArg(h, handle);
	return image != nullptr ? image->height : 0;
}
std::int32_t ImageFrames(Host& h, std::int32_t handle) {
	const ScriptImage* image = ImageArg(h, handle);
	return image != nullptr ? (std::int32_t)image->frames.size() : 0;
}
std::int32_t FontSize(Host& h, std::int32_t handle) {
	const ScriptFont* font = FontArg(h, handle);
	return font != nullptr ? font->size : 0;
}

const ScriptShader* ShaderArg(Host& h, std::int32_t handle) {
	const ScriptShader* shader = h.element.Shaders().At(handle);
	if (shader == nullptr) { h.Fail(h.lang.Format("シェーダーの番号 {0} はありません (tmg_load_shader の戻り値を使ってください)", (int)handle)); }
	return shader;
}
const ScriptVertexShader* VertexShaderArg(Host& h, std::int32_t handle) {
	const ScriptVertexShader* shader = h.element.VertexShaders().At(handle);
	if (shader == nullptr) { h.Fail(h.lang.Format("頂点シェーダーの番号 {0} はありません (tmg_load_vertex_shader の戻り値を使ってください)", (int)handle)); }
	return shader;
}
// 読めたか (1・0)
std::int32_t ShaderValid(Host& h, std::int32_t handle) {
	const ScriptShader* shader = ShaderArg(h, handle);
	return shader != nullptr && shader->shader.IsValid() ? 1 : 0;
}
std::int32_t VertexShaderValid(Host& h, std::int32_t handle) {
	const ScriptVertexShader* shader = VertexShaderArg(h, handle);
	return shader != nullptr && shader->shader.IsValid() ? 1 : 0;
}
const ScriptModel* ModelArg(Host& h, std::int32_t handle) {
	const ScriptModel* model = h.element.Models().At(handle);
	if (model == nullptr) { h.Fail(h.lang.Format("モデルの番号 {0} はありません (tmg_load_model の戻り値を使ってください)", (int)handle)); }
	return model;
}

const ScriptSound* SoundArg(Host& h, std::int32_t handle) {
	const ScriptSound* sound = h.element.Sounds().At(handle);
	if (sound == nullptr) { h.Fail(h.lang.Format("音の番号 {0} はありません (tmg_load_sound の戻り値を使ってください)", (int)handle)); }
	return sound;
}
// 音を鳴らす・止める (SkinSound)
void SoundPlay(Host& h, std::int32_t handle, double volume, double speed, std::int32_t loop) {
	if (const ScriptSound* sound = SoundArg(h, handle)) { SkinSound::Play(h.Elements(), *sound, volume, speed, loop != 0); }
}
void SoundStop(Host& h, std::int32_t handle) {
	if (const ScriptSound* sound = SoundArg(h, handle)) { SkinSound::Stop(h.Elements(), *sound); }
}
// 鳴っているか (1・0)。読めていない音なら -1
std::int32_t SoundPlaying(Host& h, std::int32_t handle) {
	const ScriptSound* sound = SoundArg(h, handle);
	if (sound == nullptr || !sound->loaded) { return -1; }
	return SkinSound::Playing(h.Elements(), *sound) ? 1 : 0;
}
double SoundLength(Host& h, std::int32_t handle) {
	const ScriptSound* sound = SoundArg(h, handle);
	return sound != nullptr ? sound->seconds : 0;
}

// モデルの名前の並び (which: 0 アニメーション・1 ボーン)。読めていないモデルなら nullptr
const std::vector<std::string>* ModelNames(Host& h, std::int32_t handle, std::int32_t which) {
	const ScriptModel* model = ModelArg(h, handle);
	if (model == nullptr || !model->model) { return nullptr; }
	if (which != 0 && which != 1) {
		h.Fail(h.lang.Format("モデルの名前の種類 {0} はありません (0 アニメーション・1 ボーン)", (int)which));
		return nullptr;
	}
	return which == 0 ? &model->model->Animations() : &model->model->Bones();
}
// 名前の数 (読めていないモデルなら -1)
std::int32_t ModelCount(Host& h, std::int32_t handle, std::int32_t which) {
	const std::vector<std::string>* names = ModelNames(h, handle, which);
	return names != nullptr ? (std::int32_t)names->size() : -1;
}
std::int32_t ModelName(Host& h, std::int32_t handle, std::int32_t which, std::int32_t index, std::uint32_t buffer, std::int32_t capacity) {
	const std::vector<std::string>* names = ModelNames(h, handle, which);
	if (names == nullptr || index < 0 || index >= (std::int32_t)names->size()) { return -1; }
	return h.CopyOut((*names)[(size_t)index], buffer, capacity);
}
// 名前からアニメーションの番号・ノードの番号 (無ければ -1)
std::int32_t ModelAnimation(Host& h, std::int32_t handle, std::uint32_t name, std::uint32_t size) {
	const ScriptModel* model = ModelArg(h, handle);
	const std::string text = h.Text(name, size);
	return model != nullptr && model->model && !h.failed ? model->model->FindAnimation(text) : -1;
}
std::int32_t ModelNode(Host& h, std::int32_t handle, std::uint32_t name, std::uint32_t size) {
	const ScriptModel* model = ModelArg(h, handle);
	const std::string text = h.Text(name, size);
	return model != nullptr && model->model && !h.failed ? model->model->FindNode(text) : -1;
}
// アニメーションの長さ (秒。無ければ 0)
double ModelLength(Host& h, std::int32_t handle, std::int32_t animation) {
	const ScriptModel* model = ModelArg(h, handle);
	return model != nullptr && model->model ? model->model->AnimationLength(animation) : 0;
}

// ---- 描く ----

void ImageDraw(Host& h, std::int32_t handle, double x, double y, std::int32_t frame) {
	if (!RequireDrawing(h)) { return; }
	const ScriptImage* image = ImageArg(h, handle);
	if (image == nullptr) { return; }
	SkinDrawOptions o;
	o.frame = frame;
	SkinDraw::Image(*image, x, y, o);
}

// tmg_draw_params: frame(i32) alpha(i32) scale_x scale_y angle anchor_x anchor_y (f64) has_rect(i32) (4 バイト空き) rect[4](f64)
constexpr std::uint32_t kDrawParamsSize = 88;
void ImageDrawEx(Host& h, std::int32_t handle, double x, double y, std::uint32_t at, std::int32_t size) {
	if (!RequireDrawing(h)) { return; }
	const std::uint8_t* params = h.Struct(at, size, kDrawParamsSize, "tmg_draw_params");
	const ScriptImage* image = params != nullptr ? ImageArg(h, handle) : nullptr;
	if (image == nullptr) { return; }
	SkinDrawOptions o;
	o.frame = Read<std::int32_t>(params, 0);
	o.alpha = std::clamp(Read<std::int32_t>(params, 4), 0, 255);
	o.scaleX = Read<double>(params, 8);
	o.scaleY = Read<double>(params, 16);
	o.angle = Read<double>(params, 24);
	o.anchorX = Read<double>(params, 32);
	o.anchorY = Read<double>(params, 40);
	if (Read<std::int32_t>(params, 48) != 0) { o.rect = { Read<double>(params, 56), Read<double>(params, 64), Read<double>(params, 72), Read<double>(params, 80) }; }
	SkinDraw::Image(*image, x, y, o);
}

// tmg_number_params: step stretch scale_x scale_y (f64。step が NaN なら画像の幅) align(i32。-1 なら右) alpha(i32)
constexpr std::uint32_t kNumberParamsSize = 40;
void ImageNumber(Host& h, std::int32_t handle, double value, double x, double y, std::uint32_t at, std::int32_t size) {
	if (!RequireDrawing(h)) { return; }
	const std::uint8_t* params = h.Struct(at, size, kNumberParamsSize, "tmg_number_params");
	const ScriptImage* image = params != nullptr ? ImageArg(h, handle) : nullptr;
	if (image == nullptr) { return; }
	SkinDrawOptions o;
	o.step = Optional(Read<double>(params, 0));
	o.stretch = Read<double>(params, 8);
	o.scaleX = Read<double>(params, 16);
	o.scaleY = Read<double>(params, 24);
	if (const std::int32_t align = Read<std::int32_t>(params, 32); align >= 0) { o.align = AlignOf(align); }
	o.alpha = std::clamp(Read<std::int32_t>(params, 36), 0, 255);
	SkinDraw::Number(*image, value, x, y, o);
}

void FontDraw(Host& h, std::int32_t handle, std::uint32_t text, std::uint32_t size, double x, double y,
	std::int32_t color, std::int32_t edge, std::int32_t align, std::int32_t alpha) {
	if (!RequireDrawing(h)) { return; }
	const ScriptFont* font = FontArg(h, handle);
	const std::string content = h.Text(text, size);
	if (font == nullptr || h.failed) { return; }
	SkinDrawOptions o;
	o.color = OptColor(color);
	o.edge = OptColor(edge);
	if (align >= 0) { o.align = AlignOf(align); }
	o.alpha = std::clamp(alpha, 0, 255);
	SkinDraw::Text(*font, content, x, y, o);
}
std::int32_t FontWidth(Host& h, std::int32_t handle, std::uint32_t text, std::uint32_t size) {
	const ScriptFont* font = FontArg(h, handle);
	const std::string content = h.Text(text, size);
	return font != nullptr && !h.failed ? SkinDraw::TextWidth(*font, content) : 0;
}

void DefaultText(Host& h, std::uint32_t text, std::uint32_t size, double x, double y, std::int32_t color, std::int32_t alpha) {
	if (!RequireDrawing(h)) { return; }
	const std::string content = h.Text(text, size);
	if (!h.failed) { SkinDraw::DefaultText(content, x, y, ColorOr(color, Rgb(255, 255, 255)), std::clamp(alpha, 0, 255)); }
}
SkinDrawOptions ShapeOptions(std::int32_t alpha, std::int32_t fill, double thickness) {
	SkinDrawOptions o;
	o.alpha = std::clamp(alpha, 0, 255);
	o.fill = fill != 0;
	o.thickness = thickness;
	return o;
}
void Rect(Host& h, double x1, double y1, double x2, double y2, std::int32_t color, std::int32_t alpha, std::int32_t fill) {
	if (RequireDrawing(h)) { SkinDraw::Rect(x1, y1, x2, y2, ColorOr(color, Rgb(255, 255, 255)), ShapeOptions(alpha, fill, 1)); }
}
void Line(Host& h, double x1, double y1, double x2, double y2, std::int32_t color, std::int32_t alpha, double thickness) {
	if (RequireDrawing(h)) { SkinDraw::Line(x1, y1, x2, y2, ColorOr(color, Rgb(255, 255, 255)), ShapeOptions(alpha, 1, thickness)); }
}
void Circle(Host& h, double x, double y, double radius, std::int32_t color, std::int32_t alpha, std::int32_t fill, double thickness) {
	if (RequireDrawing(h)) { SkinDraw::Circle(x, y, radius, ColorOr(color, Rgb(255, 255, 255)), ShapeOptions(alpha, fill, thickness)); }
}
void Bright(Host& h, std::int32_t r, std::int32_t g, std::int32_t b) {
	if (RequireDrawing(h)) { SkinDraw::Bright(r, g, b); }
}
void AddColor(Host& h, std::int32_t r, std::int32_t g, std::int32_t b) {
	if (RequireDrawing(h)) { SkinDraw::AddColor(r, g, b); }
}
void Clip(Host& h, double x1, double y1, double x2, double y2) {
	if (RequireDrawing(h)) { SkinDraw::Clip(x1, y1, x2, y2); }
}
void ClipReset(Host& h) {
	if (RequireDrawing(h)) { SkinDraw::ResetClip(); }
}
void DrawNotes(Host& h, std::int32_t handle, std::int32_t barline, std::int32_t branchBarline) {
	if (!RequireDrawing(h)) { return; }
	const ScriptImage* image = ImageArg(h, handle);
	if (image == nullptr) { return; }
	SkinDrawOptions o;
	o.barline = OptColor(barline);
	o.branchBarline = OptColor(branchBarline);
	SkinDraw::Notes(h.Elements(), *image, o);
}

// ---- 重ね方・レイヤー ----

// 重ね方の番号 (tmg_skin.h の Blend。負なら nullopt (今の重ね方))
std::optional<gfx::Blend> BlendArg(Host& h, std::int32_t blend) {
	const int count = (int)SkinDraw::BlendNames().size();
	if (blend < 0) { return std::nullopt; }
	if (blend >= count) {
		h.Fail(h.lang.Format("重ね方の番号 {0} はありません (0〜{1})", (int)blend, count - 1));
		return std::nullopt;
	}
	return SkinDraw::BlendAt(blend);
}
void Blend(Host& h, std::int32_t blend) {
	if (!RequireDrawing(h)) { return; }
	const std::optional<gfx::Blend> mode = BlendArg(h, blend);
	if (!h.failed) { SkinDraw::SetBlend(mode.value_or(gfx::Blend::Normal)); }
}


// tmg_effect: kind color shader flags (i32) v[4] padding (f64) params[16] (f32)。v の意味は種類ごと (NaN は既定)
// (params は 16 個のまま。シェーダーには 64 個まで渡せるが、残りは 0)
// 後から足したもの (構造体の大きさが足りなければ、古い tmg_skin.h で作った .wasm なので読まない): images[3] (i32。ほかの画像の番号。負なら無し) (4 バイト空き)
constexpr std::uint32_t kWasmEffectParams = 16;
constexpr std::uint32_t kEffectSize = 56 + kWasmEffectParams * 4;
constexpr std::uint32_t kEffectImagesSize = kEffectSize + (std::uint32_t)gfx::kEffectImages * 4 + 4;
// params (f32 が kWasmEffectParams 個。数でないものは 0)
void ReadParams(const std::uint8_t* data, std::array<float, gfx::kEffectParams>& params) {
	for (size_t i = 0; i < kWasmEffectParams; ++i) {
		const float value = Read<float>(data, i * 4);
		params[i] = std::isfinite(value) ? value : 0.f;
	}
}
// 構造体の並び (base から、1 つの大きさが size) の index 番目 (大きさが needed より小さい・範囲の外なら間違いにして nullptr)
const std::uint8_t* StructAt(Host& h, std::uint32_t base, std::int32_t index, std::int32_t size, std::uint32_t needed, const char* what) {
	const std::uint64_t at = (std::uint64_t)base + (std::uint64_t)index * (std::uint64_t)(std::max)(size, 0);
	return at <= UINT32_MAX ? h.Struct((std::uint32_t)at, size, needed, what) : h.Bytes(UINT32_MAX, 1);
}
// size: data に読める大きさ (kEffectSize か kEffectImagesSize)
SkinEffect ReadEffect(Host& h, const std::uint8_t* data, std::uint32_t size) {
	SkinEffect effect;
	const std::int32_t kind = Read<std::int32_t>(data, 0);
	if (kind < 0 || kind > (int)SkinEffect::Kind::Shader) {
		h.Fail(h.lang.Format("エフェクトの種類 {0} はありません (0〜{1})", (int)kind, (int)SkinEffect::Kind::Shader));
		return effect;
	}
	effect.kind = (SkinEffect::Kind)kind;
	effect.color = OptColor(Read<std::int32_t>(data, 4));
	effect.only = (Read<std::int32_t>(data, 12) & 1) != 0;
	std::optional<double> v[4];
	for (size_t i = 0; i < 4; ++i) { v[i] = Optional(Read<double>(data, 16 + i * 8)); }
	effect.padding = Optional(Read<double>(data, 48));
	ReadParams(data + 56, effect.params);
	switch (effect.kind) {
	case SkinEffect::Kind::Blur:
		effect.radius = v[0];
		break;
	case SkinEffect::Kind::Glow:
		effect.strength = v[0];
		effect.radius = v[1];
		effect.threshold = v[2];
		break;
	case SkinEffect::Kind::Shadow:
		effect.x = v[0];
		effect.y = v[1];
		effect.radius = v[2];
		effect.alpha = v[3];
		break;
	case SkinEffect::Kind::Outline:
		effect.size = v[0];
		effect.radius = v[1];
		effect.alpha = v[2];
		break;
	case SkinEffect::Kind::Color:
		effect.brightness = v[0];
		effect.contrast = v[1];
		effect.saturation = v[2];
		effect.hue = v[3];
		break;
	case SkinEffect::Kind::Mono:
		effect.strength = v[0];
		break;
	case SkinEffect::Kind::Shader:
		effect.shader = ShaderArg(h, Read<std::int32_t>(data, 8));
		for (size_t i = 0; size >= kEffectImagesSize && i < effect.images.size(); ++i) {
			const std::int32_t handle = Read<std::int32_t>(data, kEffectSize + i * 4);
			if (handle >= 0) { effect.images[i] = ImageArg(h, handle); }
		}
		break;
	}
	return effect;
}

// レイヤー・3D の場面の重ね方: effects (tmg_effect が count 個。1 つの大きさは size)、重ね方 blend (負なら今の重ね方)、濃さ alpha。間違いがあれば nullopt
std::optional<SkinDrawOptions> LayerOptions(Host& h, std::uint32_t effects, std::int32_t count, std::int32_t size, std::int32_t blend, std::int32_t alpha) {
	if (count < 0 || count > (std::int32_t)SkinDraw::kMaxEffects) {
		h.Fail(h.lang.Format("エフェクトは {0} 個までです", (int)SkinDraw::kMaxEffects));
		return std::nullopt;
	}
	SkinDrawOptions o;
	o.blend = BlendArg(h, blend);
	o.alpha = std::clamp(alpha, 0, 255);
	for (std::int32_t i = 0; i < count && !h.failed; ++i) {
		const std::uint32_t readable = size >= (std::int32_t)kEffectImagesSize ? kEffectImagesSize : kEffectSize;
		const std::uint8_t* data = StructAt(h, effects, i, size, readable, "tmg_effect");
		if (data != nullptr) { o.effects.push_back(SkinDraw::ToEffect(ReadEffect(h, data, readable), h.Elements().Source().now)); }
	}
	if (h.failed) { return std::nullopt; }
	return o;
}

// レイヤーを開く (重ね方は LayerOptions)
void LayerBegin(Host& h, std::uint32_t effects, std::int32_t count, std::int32_t size, std::int32_t blend, std::int32_t alpha) {
	if (!RequireDrawing(h)) { return; }
	std::optional<SkinDrawOptions> o = LayerOptions(h, effects, count, size, blend, alpha);
	if (o && !SkinDraw::BeginLayer(h.Elements(), std::move(*o))) { h.Fail(h.lang.Format("レイヤーの入れ子は {0} までです", SkinDraw::kMaxLayers)); }
}
void LayerEnd(Host& h) {
	if (!RequireDrawing(h)) { return; }
	if (!SkinDraw::EndLayer(h.Elements(), SkinLayer::Kind::Layer)) { h.Fail(h.lang.Tr("閉じるレイヤーがありません (tmg_layer_begin と対にしてください)")); }
}

// キャンバスに描き始める (keep: 0 でなければ、前の絵を残したまま。fade: 前の絵が半分に薄まる秒数 (NaN なら薄めない))
void CanvasBegin(Host& h, std::int32_t handle, std::int32_t keep, double fade) {
	if (!RequireDrawing(h)) { return; }
	const ScriptImage* canvas = ImageArg(h, handle);
	if (canvas == nullptr) { return; }
	SkinCanvasMode mode;
	mode.keep = keep != 0;
	if (!std::isnan(fade)) { mode.fade = fade; }
	if (std::optional<std::string> problem = SkinDraw::BeginCanvas(h.Elements(), *canvas, mode)) { h.Fail(std::move(*problem)); }
}
void CanvasEnd(Host& h) {
	if (!RequireDrawing(h)) { return; }
	if (!SkinDraw::EndLayer(h.Elements(), SkinLayer::Kind::Canvas)) { h.Fail(h.lang.Tr("閉じるキャンバスがありません (tmg_canvas_begin と対にしてください)")); }
}
void CopyScreen(Host& h, std::int32_t handle) {
	if (!RequireDrawing(h)) { return; }
	const ScriptImage* canvas = ImageArg(h, handle);
	if (canvas == nullptr) { return; }
	if (std::optional<std::string> problem = SkinDraw::CopyScreen(h.Elements(), *canvas)) { h.Fail(std::move(*problem)); }
}

// ---- 3D (メッシュ・3D の場面・モデル) ----

// tmg_camera (tmg_skin.h の Camera): x y z look_x look_y look_z fov near far roll (f64。NaN は既定) ortho light (i32)
//   light_x light_y light_z (f64。NaN は既定) light_color (i32。-1 は白) (4 バイト空き) ambient (f64。NaN は既定)
constexpr std::uint32_t kCameraSize = 128;
// 3D の場面を開く (camera: tmg_camera。重ね方は LayerOptions)
void Begin3D(Host& h, std::uint32_t at, std::int32_t cameraSize, std::uint32_t effects, std::int32_t count, std::int32_t size, std::int32_t blend, std::int32_t alpha) {
	if (!RequireDrawing(h)) { return; }
	const std::uint8_t* data = h.Struct(at, cameraSize, kCameraSize, "tmg_camera");
	if (data == nullptr) { return; }
	gfx::Camera camera;
	gfx::Light light;
	auto set = [&](size_t offset, float& out) {
		if (const std::optional<double> value = Optional(Read<double>(data, offset))) { out = (float)*value; }
	};
	std::optional<float>* const points[] = { &camera.x, &camera.y, &camera.z, &camera.lookX, &camera.lookY, &camera.lookZ };
	for (size_t i = 0; i < std::size(points); ++i) {
		if (const std::optional<double> value = Optional(Read<double>(data, i * 8))) { *points[i] = (float)*value; }
	}
	set(48, camera.fov);
	set(56, camera.nearZ);
	set(64, camera.farZ);
	set(72, camera.roll);
	camera.ortho = Read<std::int32_t>(data, 80) != 0;
	light.enabled = Read<std::int32_t>(data, 84) != 0;
	set(88, light.x);
	set(96, light.y);
	set(104, light.z);
	light.color = ColorOr(Read<std::int32_t>(data, 112), Rgb(255, 255, 255));
	set(120, light.ambient);
	std::optional<SkinDrawOptions> o = LayerOptions(h, effects, count, size, blend, alpha);
	if (o && !SkinDraw::Begin3D(h.Elements(), camera, light, std::move(*o))) { h.Fail(h.lang.Format("レイヤーの入れ子は {0} までです", SkinDraw::kMaxLayers)); }
}
void End3D(Host& h) {
	if (!RequireDrawing(h)) { return; }
	if (!SkinDraw::EndLayer(h.Elements(), SkinLayer::Kind::Scene3D)) { h.Fail(h.lang.Tr("閉じる 3D の場面がありません (tmg_begin_3d と対にしてください)")); }
}

// tmg_transform: x y z rx ry rz scale_x scale_y scale_z (f64。角度は度)
constexpr std::uint32_t kTransformSize = 72;
SkinTransform ReadTransform(const std::uint8_t* data) {
	SkinTransform t;
	double* const values[] = { &t.x, &t.y, &t.z, &t.rx, &t.ry, &t.rz, &t.scaleX, &t.scaleY, &t.scaleZ };
	for (size_t i = 0; i < std::size(values); ++i) { *values[i] = Read<double>(data, i * 8); }
	return t;
}
// Mesh・ModelParams の flags (tmg_skin.h の Flags3D)
constexpr std::int32_t kFlagRepeat = 1, kFlagNoDepth = 2, kFlagNoDepthWrite = 4, kFlagUnlit = 8, kFlagNoLoop = 16;

// .wasm のメモリの at から T の数を count 個 (at が 0 (nullptr) なら空。範囲の外なら間違いにして空)
template<class T>
std::vector<double> ReadNumbers(Host& h, std::uint32_t at, std::uint64_t count) {
	std::vector<double> numbers;
	if (at == 0) { return numbers; }
	const std::uint8_t* data = h.Bytes(at, count * sizeof(T));
	if (data == nullptr) { return numbers; }
	numbers.resize((size_t)count);
	for (size_t i = 0; i < numbers.size(); ++i) { numbers[i] = (double)Read<T>(data, i * sizeof(T)); }
	return numbers;
}

// tmg_mesh (tmg_skin.h の Mesh): positions (位置) dimensions vertex_count (i32) uv normals colors alphas indices (位置) index_count (i32)
//   color image frame shader cull flags alpha (i32) transform (tmg_transform) params[16] (f32)。
//   位置が 0 (nullptr) のものは無い。positions・uv・normals は f32、colors は i32 (0xRRGGBB)、alphas は u8、indices は u32 (0 から)
constexpr std::uint32_t kMeshSize = 64 + kTransformSize + kWasmEffectParams * 4;
void MeshDraw(Host& h, std::uint32_t at, std::int32_t size) {
	if (!RequireDrawing(h)) { return; }
	const std::uint8_t* data = h.Struct(at, size, kMeshSize, "tmg_mesh");
	if (data == nullptr) { return; }
	const std::int32_t dimensions = Read<std::int32_t>(data, 4), count = Read<std::int32_t>(data, 8), indexCount = Read<std::int32_t>(data, 32);
	const std::uint32_t positionsAt = Read<std::uint32_t>(data, 0), indicesAt = Read<std::uint32_t>(data, 28);
	if (dimensions != 2 && dimensions != 3) {
		h.Fail(h.lang.Format("tmg_mesh の dimensions は 2 か 3 にしてください ({0})", (int)dimensions));
		return;
	}
	if (count < 0 || (size_t)count > SkinDraw::kMaxMeshVertices || (count > 0 && positionsAt == 0)) {
		h.Fail(h.lang.Format("tmg_mesh には、頂点 (0〜{0} 個) の位置 positions を書いてください ({1} 個)", (long long)SkinDraw::kMaxMeshVertices, (int)count));
		return;
	}
	if (indexCount < 0 || (size_t)indexCount > SkinDraw::kMaxMeshIndices || indexCount % 3 != 0 || (indexCount > 0 && indicesAt == 0)) {
		h.Fail(h.lang.Format("tmg_mesh の indices には、三角形ごとに 3 つずつ頂点の番号を並べてください (index_count: {0})", (int)indexCount));
		return;
	}
	const std::uint64_t n = (std::uint64_t)count;
	const std::vector<double> positions = ReadNumbers<float>(h, positionsAt, n * (std::uint64_t)dimensions);
	const std::vector<double> uvs = ReadNumbers<float>(h, Read<std::uint32_t>(data, 12), n * 2);
	const std::vector<double> normals = ReadNumbers<float>(h, Read<std::uint32_t>(data, 16), n * 3);
	const std::vector<double> colors = ReadNumbers<std::int32_t>(h, Read<std::uint32_t>(data, 20), n);
	const std::vector<double> alphas = ReadNumbers<std::uint8_t>(h, Read<std::uint32_t>(data, 24), n);
	const std::vector<double> indices = ReadNumbers<std::uint32_t>(h, indicesAt, (std::uint64_t)indexCount);
	if (h.failed) { return; }
	SkinMesh mesh;
	mesh.indices.reserve(indices.size());
	for (size_t i = 0; i < indices.size(); ++i) {
		if (indices[i] >= (double)count) {
			h.Fail(h.lang.Format("tmg_mesh の indices の {0} 番目 ({1}) は、0〜{2} の頂点の番号にしてください", (long long)i, (long long)indices[i], (long long)count - 1));
			return;
		}
		mesh.indices.push_back((std::uint32_t)indices[i]);
	}
	mesh.SetVertices(dimensions, positions, uvs, normals, colors, alphas, ColorOr(Read<std::int32_t>(data, 36), Rgb(255, 255, 255)));
	if (const std::int32_t image = Read<std::int32_t>(data, 40); image >= 0) {
		mesh.image = ImageArg(h, image);
		if (mesh.image == nullptr) { return; }
	}
	mesh.frame = Read<std::int32_t>(data, 44);
	if (const std::int32_t shader = Read<std::int32_t>(data, 48); shader >= 0) {
		mesh.shader = VertexShaderArg(h, shader);
		if (mesh.shader == nullptr) { return; }
	}
	const std::int32_t cull = Read<std::int32_t>(data, 52);
	if (cull < 0 || cull > 2) {
		h.Fail(h.lang.Format("tmg_mesh の cull は 0〜2 にしてください ({0})", (int)cull));
		return;
	}
	mesh.cull = (gfx::Mesh::Cull)cull;
	const std::int32_t flags = Read<std::int32_t>(data, 56);
	mesh.repeat = (flags & kFlagRepeat) != 0;
	mesh.depth = (flags & kFlagNoDepth) == 0;
	mesh.depthWrite = (flags & kFlagNoDepthWrite) == 0;
	mesh.lit = (flags & kFlagUnlit) == 0;
	SkinDrawOptions o;
	o.alpha = std::clamp(Read<std::int32_t>(data, 60), 0, 255);
	mesh.transform = ReadTransform(data + 64);
	ReadParams(data + 64 + kTransformSize, mesh.params);
	// (画面のはるか外の位置があれば描かない。ほかの描く関数と同じ)
	if (!std::all_of(positions.begin(), positions.end(), [](double v) { return SkinDraw::Finite({ v }); })) { return; }
	SkinDraw::Mesh(h.Elements(), mesh, o);
}

// tmg_model_params (tmg_skin.h の ModelParams): transform (tmg_transform) animation flags (i32) time (f64) shader alpha (i32)
//   poses (位置) pose_count pose_size (i32) (4 バイト空き) params[16] (f32)
// tmg_pose (tmg_skin.h の Pose): node (i32) (4 バイト空き) rx ry rz x y z scale (f64。角度は度)
constexpr std::uint32_t kModelParamsSize = kTransformSize + 40 + kWasmEffectParams * 4;
constexpr std::uint32_t kPoseSize = 64;
constexpr std::int32_t kMaxPoses = 1024;
void ModelDraw(Host& h, std::int32_t handle, std::uint32_t at, std::int32_t size) {
	if (!RequireDrawing(h)) { return; }
	const std::uint8_t* data = h.Struct(at, size, kModelParamsSize, "tmg_model_params");
	const ScriptModel* model = data != nullptr ? ModelArg(h, handle) : nullptr;
	if (model == nullptr) { return; }
	SkinModelDraw d;
	d.transform = ReadTransform(data);
	d.animation = Read<std::int32_t>(data, kTransformSize);
	const std::int32_t flags = Read<std::int32_t>(data, kTransformSize + 4);
	d.loop = (flags & kFlagNoLoop) == 0;
	d.lit = (flags & kFlagUnlit) == 0;
	d.time = Read<double>(data, kTransformSize + 8);
	if (const std::int32_t shader = Read<std::int32_t>(data, kTransformSize + 16); shader >= 0) {
		d.shader = VertexShaderArg(h, shader);
		if (d.shader == nullptr) { return; }
	}
	SkinDrawOptions o;
	o.alpha = std::clamp(Read<std::int32_t>(data, kTransformSize + 20), 0, 255);
	const std::uint32_t poses = Read<std::uint32_t>(data, kTransformSize + 24);
	const std::int32_t poseCount = Read<std::int32_t>(data, kTransformSize + 28), poseSize = Read<std::int32_t>(data, kTransformSize + 32);
	ReadParams(data + kTransformSize + 40, d.params);
	if (!model->model) { return; } // (読めていないモデル。描かない)
	const int animations = (int)model->model->Animations().size();
	if (d.animation < -1 || d.animation >= animations) {
		h.Fail(h.lang.Format("アニメーションの番号 {0} はありません (-1〜{1})", (int)d.animation, animations - 1));
		return;
	}
	if (poseCount < 0 || poseCount > kMaxPoses) {
		h.Fail(h.lang.Format("姿勢 (poses) は {0} 個までです", (int)kMaxPoses));
		return;
	}
	constexpr double kDegree = std::numbers::pi / 180;
	for (std::int32_t i = 0; i < poseCount; ++i) {
		const std::uint8_t* pose = StructAt(h, poses, i, poseSize, kPoseSize, "tmg_pose");
		if (pose == nullptr) { return; }
		const std::int32_t node = Read<std::int32_t>(pose, 0);
		if (node < 0 || node >= model->model->NodeCount()) {
			h.Fail(h.lang.Format("ノードの番号 {0} はありません (Model::node の戻り値を使ってください)", (int)node));
			return;
		}
		double v[7];
		for (size_t k = 0; k < std::size(v); ++k) { v[k] = Read<double>(pose, 8 + k * 8); }
		if (!SkinDraw::Finite({ v[0], v[1], v[2], v[3], v[4], v[5], v[6] })) {
			h.Fail(h.lang.Tr("tmg_pose の値には数を書いてください"));
			return;
		}
		Model::Pose p;
		p.rx = (float)(v[0] * kDegree);
		p.ry = (float)(v[1] * kDegree);
		p.rz = (float)(v[2] * kDegree);
		p.x = (float)v[3];
		p.y = (float)v[4];
		p.z = (float)v[5];
		p.scale = (float)v[6];
		d.poses.emplace_back(node, p);
	}
	SkinDraw::DrawModel(h.Elements(), *model, d, o);
}

void Clickable(Host& h, double x1, double y1, double x2, double y2, std::int32_t kind, std::int32_t value) {
	if (!RequireDrawing(h)) { return; }
	ClickArea area;
	area.x1 = x1;
	area.y1 = y1;
	area.x2 = x2;
	area.y2 = y2;
	switch (kind) {
	case 0:
		area.kind = ClickArea::Kind::Box;
		area.value = std::clamp(value, -SkinDraw::kMaxBoxes, SkinDraw::kMaxBoxes);
		break;
	case 1:
		area.kind = ClickArea::Kind::Course;
		if (value < 0 || value >= (int)ScriptValues::CourseNames().size()) {
			h.Fail(h.lang.Format("コースの番号 {0} はありません (0〜{1})", (int)value, (int)ScriptValues::CourseNames().size() - 1));
			return;
		}
		area.value = value;
		break;
	case 2: area.kind = ClickArea::Kind::Back; break;
	case 3:
		area.kind = ClickArea::Kind::Pause;
		area.value = std::clamp(value, 1, PlaySession::PauseMenu::ItemCount) - 1;
		break;
	default:
		h.Fail(h.lang.Format("クリックできる範囲の種類 {0} はありません (0〜3)", (int)kind));
		return;
	}
	SkinDraw::AddClickArea(h.Elements(), area);
}

// ---- 読む ----

// tmg_note: x y size end_x end_y (f64。連打でなければ end_x・end_y は NaN) type(i32。'1' など) name(i32。無ければ -1)
constexpr std::uint32_t kNoteSize = 48;
// 範囲の中の音符を、from 番目から探して書く。続きを探す番号を返す (無ければ -1)。どこまで見たかは呼ぶ側が持つ (入れ子に使えるように)
std::int32_t NotesFrom(Host& h, std::int32_t from, double x1, double y1, double x2, double y2, std::uint32_t at, std::int32_t size) {
	std::uint8_t* out = h.Struct(at, size, kNoteSize, "tmg_note");
	if (out == nullptr || from < 0) { return -1; }
	size_t next = (size_t)from;
	const std::optional<ScriptNote> note = SkinDraw::NextNote(h.Elements(), next, x1, y1, x2, y2);
	if (!note) { return -1; }
	constexpr double kNone = std::numeric_limits<double>::quiet_NaN();
	Write(out, 0, note->x);
	Write(out, 8, note->y);
	Write(out, 16, note->size);
	Write(out, 24, note->endX.value_or(kNone));
	Write(out, 32, note->endY.value_or(kNone));
	Write(out, 40, (std::int32_t)(unsigned char)note->type);
	Write(out, 44, (std::int32_t)note->name.value_or(-1));
	return (std::int32_t)next;
}
// 前の形 (どこまで見たかを本体が 1 つだけ持つ)。前のヘッダーで作った .wasm のために残す
void NotesBegin(Host& h, double x1, double y1, double x2, double y2) { h.element.Notes() = WasmElement::NoteCursor{ 0, x1, y1, x2, y2 }; }
std::int32_t NotesNext(Host& h, std::uint32_t at, std::int32_t size) {
	WasmElement::NoteCursor& cursor = h.element.Notes();
	cursor.next = NotesFrom(h, cursor.next, cursor.x1, cursor.y1, cursor.x2, cursor.y2, at, size);
	return cursor.next >= 0 ? 1 : 0;
}

std::optional<ScriptBox> BoxAt(Host& h, std::int32_t index) {
	const ScreenView* view = h.Elements().View();
	if (view == nullptr || !view->box || index < -SkinDraw::kMaxBoxes || index > SkinDraw::kMaxBoxes) { return std::nullopt; }
	return view->box(index);
}

// tmg_box_info: offset(i32) flags(i32。1 ジャンル・2 開いている・4 曲) position bpm (f64) r g b(i32) levels[5](i32。無いコースは -1)
constexpr std::uint32_t kBoxSize = 56;
std::int32_t Box(Host& h, std::int32_t index, std::uint32_t at, std::int32_t size) {
	std::uint8_t* out = h.Struct(at, size, kBoxSize, "tmg_box_info");
	if (out == nullptr) { return 0; }
	const std::optional<ScriptBox> item = BoxAt(h, index);
	if (!item) { return 0; }
	const bool genre = item->box->IsGenre();
	const bool song = !genre && item->song != nullptr;
	Write(out, 0, (std::int32_t)item->offset);
	Write(out, 4, (std::int32_t)((genre ? 1 : 0) | (genre && item->box->genre->open ? 2 : 0) | (song ? 4 : 0)));
	Write(out, 8, item->position);
	Write(out, 16, song ? item->song->bpm : 0.0);
	Write(out, 24, (std::int32_t)item->box->addR);
	Write(out, 28, (std::int32_t)item->box->addG);
	Write(out, 32, (std::int32_t)item->box->addB);
	for (int course = 0; course < SongData::kCourseCount; ++course) {
		Write(out, 36 + 4 * (size_t)course, (std::int32_t)(song && item->song->course[course] ? item->song->level[course] : -1));
	}
	return 1;
}

// which: 0 題名・1 副題・2 ジャンルの説明
std::int32_t BoxText(Host& h, std::int32_t index, std::int32_t which, std::uint32_t buffer, std::int32_t capacity) {
	const std::optional<ScriptBox> item = BoxAt(h, index);
	if (!item) { return -1; }
	if (item->box->IsGenre()) {
		if (which == 0) { return h.CopyOut(item->box->genre->name, buffer, capacity); }
		if (which == 2) { return h.CopyOut(item->box->genre->caption, buffer, capacity); }
		return -1;
	}
	if (item->song == nullptr) { return -1; }
	if (which == 0) { return h.CopyOut(item->song->title, buffer, capacity); }
	if (which == 1) { return h.CopyOut(item->song->subtitle, buffer, capacity); }
	return -1;
}

// 本体の値・スキンの設定 1 つを受け取る (ScriptOut)
class WasmValue : public ScriptOut {
public:
	ScriptScalar scalar;
	std::optional<ScriptTable> table;
	void Nil() override { scalar = std::monostate(); }
	void Bool(bool value) override { scalar = value; }
	void Integer(long long value) override { scalar = value; }
	void Number(double value) override { scalar = value; }
	void String(std::string_view value) override { scalar = std::string(value); }
	void Table(const ScriptTable& value) override { table = value; }

	// 0 無い・1 真偽・2 数・3 文字・4 表
	std::int32_t Kind() const {
		if (table) { return 4; }
		switch (scalar.index()) {
		case 1: return 1;
		case 2:
		case 3: return 2;
		case 4: return 3;
		default: return 0;
		}
	}
	static double NumberOf(const ScriptScalar& value) {
		if (const bool* b = std::get_if<bool>(&value)) { return *b ? 1 : 0; }
		if (const long long* i = std::get_if<long long>(&value)) { return (double)*i; }
		if (const double* d = std::get_if<double>(&value)) { return *d; }
		return std::numeric_limits<double>::quiet_NaN();
	}
};

// 番号 id の本体の値 (読めない画面では無い)
std::optional<WasmValue> ValueOf(Host& h, std::int32_t id) {
	const auto values = ScriptValues::All();
	if (id < 0 || id >= (std::int32_t)values.size()) {
		h.Fail(h.lang.Format("本体の値の番号 {0} はありません (tmg_value の戻り値を使ってください)", (int)id));
		return std::nullopt;
	}
	WasmValue value;
	const ScriptValues::Source& source = h.Elements().Source();
	if (ScriptValues::Readable(values[(size_t)id], source)) { values[(size_t)id].write(value, source); }
	return value;
}

std::int32_t ValueId(Host& h, std::uint32_t name, std::uint32_t size) {
	const std::string text = h.Text(name, size);
	const auto values = ScriptValues::All();
	for (size_t i = 0; i < values.size() && !h.failed; ++i) {
		if (text == values[i].name) { return (std::int32_t)i; }
	}
	return -1;
}
std::int32_t ValueKind(Host& h, std::int32_t id) {
	const std::optional<WasmValue> value = ValueOf(h, id);
	return value ? value->Kind() : 0;
}
double ValueNumber(Host& h, std::int32_t id) {
	const std::optional<WasmValue> value = ValueOf(h, id);
	return value ? WasmValue::NumberOf(value->scalar) : std::numeric_limits<double>::quiet_NaN();
}
std::int32_t ValueString(Host& h, std::int32_t id, std::uint32_t buffer, std::int32_t capacity) {
	const std::optional<WasmValue> value = ValueOf(h, id);
	const std::string* text = value ? std::get_if<std::string>(&value->scalar) : nullptr;
	return text != nullptr ? h.CopyOut(*text, buffer, capacity) : -1;
}
double ValueField(Host& h, std::int32_t id, std::uint32_t key, std::uint32_t size) {
	const std::optional<WasmValue> value = ValueOf(h, id);
	const std::string name = h.Text(key, size);
	if (value && value->table && !h.failed) {
		for (const auto& [field, item] : value->table->fields) {
			if (field == name) { return WasmValue::NumberOf(item); }
		}
	}
	return std::numeric_limits<double>::quiet_NaN();
}
std::int32_t ValueItem(Host& h, std::int32_t id, std::int32_t index, std::uint32_t buffer, std::int32_t capacity) {
	const std::optional<WasmValue> value = ValueOf(h, id);
	if (!value || !value->table || index < 0 || index >= (std::int32_t)value->table->items.size()) { return -1; }
	const std::string* text = std::get_if<std::string>(&value->table->items[(size_t)index]);
	return text != nullptr ? h.CopyOut(*text, buffer, capacity) : -1;
}

std::optional<WasmValue> SettingOf(Host& h, std::uint32_t name, std::uint32_t size) {
	const std::string text = h.Text(name, size);
	WasmValue value;
	if (h.failed || !ScriptValues::Setting(h.Elements().Context(), text, value)) { return std::nullopt; }
	return value;
}
std::int32_t SettingKind(Host& h, std::uint32_t name, std::uint32_t size) {
	const std::optional<WasmValue> value = SettingOf(h, name, size);
	return value ? value->Kind() : 0;
}
double SettingNumber(Host& h, std::uint32_t name, std::uint32_t size) {
	const std::optional<WasmValue> value = SettingOf(h, name, size);
	return value ? WasmValue::NumberOf(value->scalar) : std::numeric_limits<double>::quiet_NaN();
}
std::int32_t SettingString(Host& h, std::uint32_t name, std::uint32_t size, std::uint32_t buffer, std::int32_t capacity) {
	const std::optional<WasmValue> value = SettingOf(h, name, size);
	const std::string* text = value ? std::get_if<std::string>(&value->scalar) : nullptr;
	return text != nullptr ? h.CopyOut(*text, buffer, capacity) : -1;
}

double Ease(Host&, double rate, std::int32_t mode, std::int32_t curve) { return SkinDraw::Ease(rate, mode, curve); }
double Random(Host& h) { return h.element.Random(); }
// マウスを動かす (動かしたら 1)
std::int32_t SetMouse(Host& h, double x, double y) { return h.Elements().SetMouse(x, y) ? 1 : 0; }
// このフレームの間、マウスのカーソルを隠す
void HideCursor(Host& h) {
	if (RequireDrawing(h)) { h.Elements().HideCursor(); }
}
// キー・マウスのボタンの状態 (what: 0 押しているか・1 このフレームで押したか・2 離したか。FrameInput::Query の順)
std::int32_t InputIs(Host& h, int index, std::int32_t what) {
	if (what < 0 || what > (std::int32_t)FrameInput::Query::Released) {
		h.Fail(h.lang.Format("状態の番号 {0} はありません", (int)what));
		return 0;
	}
	return h.Elements().Context().frameInput.Is(index, (FrameInput::Query)what) ? 1 : 0;
}
std::int32_t KeyIs(Host& h, std::uint32_t name, std::uint32_t size, std::int32_t what) {
	const std::string text = h.Text(name, size);
	if (h.failed) { return 0; }
	const std::optional<int> key = h.Elements().KeyIndex(text);
	if (!key) {
		h.Fail(h.lang.Format("「{0}」というキーはありません (設定画面と同じ名前で書いてください)", text));
		return 0;
	}
	return InputIs(h, *key, what);
}
std::int32_t MouseIs(Host& h, std::int32_t button, std::int32_t what) {
	if (button < 0 || button >= FrameInput::Count - FrameInput::MouseLeft) {
		h.Fail(h.lang.Format("マウスのボタン {0} はありません", (int)button));
		return 0;
	}
	return InputIs(h, FrameInput::MouseLeft + button, what);
}
void Print(Host& h, std::uint32_t text, std::uint32_t size) {
	const std::string content = h.Text(text, size);
	if (!h.failed) { h.Elements().WriteLog(content); }
}

// ============================================================
// 最小の WASI (モジュール "wasi_snapshot_preview1")
// ============================================================
//
// C・C++ の標準ライブラリ (wasi-sdk の libc・libc++) や Rust の std は、使わなくても標準出力・時計などの WASI の関数を入れることがある
// (異常終了のときのメッセージを stderr に書く処理など)。それで読めなくならないように、害の無いものだけを用意する:
//   - 標準出力・標準エラー (1・2) に書いたものは Skin.log へ (行ごと)。ほかの番号は無い (ファイル・ネットワークは開けない: path_open などは用意しない)
//   - 時計は本体の時計 (演奏画面は演奏の時計。録画の書き出しでも同じ絵になるように)、乱数は tmg_random と同じ並び
//   - 引数・環境変数は無い。proc_exit は、その呼び出しを止める

constexpr std::int32_t kWasiSuccess = 0;
constexpr std::int32_t kWasiBadFile = 8;   // EBADF
constexpr std::int32_t kWasiFault = 21;    // EFAULT
constexpr std::int32_t kWasiNotSupported = 58; // ENOTSUP
constexpr std::int32_t kWasiNoSeek = 70;   // ESPIPE

bool IsStdout(std::int32_t fd) { return fd == 1 || fd == 2; }

// fd_write(fd, iovs, iovs の数, 書いたバイト数の置き場)。iovs は { 先頭 (u32), バイト数 (u32) } の並び
std::int32_t WasiFdWrite(Host& h, std::int32_t fd, std::uint32_t iovs, std::uint32_t count, std::uint32_t written) {
	if (!IsStdout(fd)) { return kWasiBadFile; }
	const std::uint8_t* list = h.element.Memory(iovs, (std::uint64_t)count * 8);
	if (list == nullptr || h.element.Memory(written, 4) == nullptr) { return kWasiFault; }
	std::uint32_t total = 0;
	for (std::uint32_t i = 0; i < count; ++i) {
		const std::uint32_t at = Read<std::uint32_t>(list, (size_t)i * 8), size = Read<std::uint32_t>(list, (size_t)i * 8 + 4);
		const std::uint8_t* data = h.element.Memory(at, size);
		if (data == nullptr) { return kWasiFault; }
		h.element.Output(std::string_view(reinterpret_cast<const char*>(data), size));
		total += size;
	}
	Write(h.element.Memory(written, 4), 0, total); // (書いた後で取り直す: Output はメモリを動かさないが、念のため)
	return kWasiSuccess;
}
std::int32_t WasiFdRead(Host&, std::int32_t, std::uint32_t, std::uint32_t, std::uint32_t) { return kWasiBadFile; }
std::int32_t WasiFdClose(Host&, std::int32_t fd) { return fd >= 0 && fd <= 2 ? kWasiSuccess : kWasiBadFile; }
std::int32_t WasiFdSeek(Host&, std::int32_t fd, std::int64_t, std::int32_t, std::uint32_t) { return fd >= 0 && fd <= 2 ? kWasiNoSeek : kWasiBadFile; }
// fd_fdstat_get(fd, 置き場): { 種類 (u8)・フラグ (u16)・使える操作 (u64)・受け継ぐ操作 (u64) } (24 バイト)。標準出力は文字のデバイスで、書けるだけ
std::int32_t WasiFdFdstatGet(Host& h, std::int32_t fd, std::uint32_t at) {
	if (!IsStdout(fd)) { return kWasiBadFile; }
	std::uint8_t* out = h.element.Memory(at, 24);
	if (out == nullptr) { return kWasiFault; }
	std::memset(out, 0, 24);
	Write(out, 0, (std::uint8_t)2);        // (CHARACTER_DEVICE)
	Write(out, 8, (std::uint64_t)1 << 6);  // (RIGHTS_FD_WRITE)
	return kWasiSuccess;
}
std::int32_t WasiFdPrestatGet(Host&, std::int32_t, std::uint32_t) { return kWasiBadFile; } // (開けるフォルダは無い)
std::int32_t WasiFdPrestatDirName(Host&, std::int32_t, std::uint32_t, std::uint32_t) { return kWasiBadFile; }
// poll_oneoff(待つもの, 起きたことの置き場, 数, 起きた数の置き場): 眠る・待つ処理。要素は待てない (ゲームごと止まる) ので、できないと答える (すぐ続きへ進む)
// (WASI SDK 35 の標準ライブラリは、printf・std::string などを使うだけで、これを求める)
std::int32_t WasiPollOneoff(Host&, std::uint32_t, std::uint32_t, std::uint32_t, std::uint32_t) { return kWasiNotSupported; }
// clock_time_get(時計の種類, 細かさ, 置き場): 本体の時計 (ナノ秒)
std::int32_t WasiClockTimeGet(Host& h, std::int32_t, std::int64_t, std::uint32_t at) {
	std::uint8_t* out = h.element.Memory(at, 8);
	if (out == nullptr) { return kWasiFault; }
	const double now = (std::max)(h.Elements().Source().now, 0.0);
	Write(out, 0, (std::uint64_t)std::llround(now * 1e9));
	return kWasiSuccess;
}
std::int32_t WasiRandomGet(Host& h, std::uint32_t at, std::uint32_t size) {
	std::uint8_t* out = h.element.Memory(at, size);
	if (out == nullptr) { return kWasiFault; }
	for (std::uint32_t i = 0; i < size; ++i) { out[i] = (std::uint8_t)(h.element.Random() * 256); }
	return kWasiSuccess;
}
void WasiProcExit(Host& h, std::int32_t code) { h.Fail(h.lang.Format("終わりました (proc_exit({0}))", (int)code)); }
// 引数・環境変数は無い (数 0、大きさ 0)
std::int32_t WasiSizesGet(Host& h, std::uint32_t count, std::uint32_t size) {
	std::uint8_t* a = h.element.Memory(count, 4);
	std::uint8_t* b = h.element.Memory(size, 4);
	if (a == nullptr || b == nullptr) { return kWasiFault; }
	Write(a, 0, (std::uint32_t)0);
	Write(b, 0, (std::uint32_t)0);
	return kWasiSuccess;
}
std::int32_t WasiGet(Host&, std::uint32_t, std::uint32_t) { return kWasiSuccess; }
std::int32_t WasiSchedYield(Host&) { return kWasiSuccess; }

// ============================================================
// 本体の関数を wasmtime に渡す形にする (Wasmtime の C++ の API。wasmtime.hh)
// ============================================================

// エポックの数 (時間 limit の分)
std::uint64_t Ticks(std::chrono::milliseconds limit) { return (std::uint64_t)(limit / WasmRuntime::kEpochTick) + 1; }

// 本体の関数 F (R F(Host&, 引数…)) を、wasmtime が呼ぶ形 (Caller と引数を受け取り、戻り値か trap を返す関数) にする。
// 引数・戻り値の C++ の型 (std::int32_t・std::uint32_t・std::int64_t・double) から、wasmtime が WebAssembly の関数の形を作り、
// 値をその型のまま受け渡す (Linker::func_wrap。値の並び (wasmtime_val_t) を作らない、速い呼び方)
template<auto F>
class Native;
template<class R, class... Args, R (*F)(Host&, Args...)>
class Native<F> {
public:
	using Returns = std::conditional_t<std::is_void_v<R>, std::monostate, R>;
	static wasmtime::Result<Returns, wasmtime::Trap> Call(wasmtime::Caller caller, Args... args) {
		// (呼んだ要素は、ストアに持たせてある: WasmElement::Instantiate)
		WasmElement& element = *std::any_cast<WasmElement*>(caller.context().get_data());
		Host host(element);
		const auto start = element.IsLoading() ? std::chrono::steady_clock::now() : std::chrono::steady_clock::time_point{};
		Returns result{};
		if constexpr (std::is_void_v<R>) { F(host, args...); }
		else { result = F(host, args...); }
		if (host.failed) { return wasmtime::Trap(kHostError); }
		if (element.IsLoading()) { caller.context().set_epoch_deadline(Ticks(element.LoadTimeLeft(std::chrono::steady_clock::now() - start))); }
		return result;
	}
};

// 本体の関数を 1 つリンカーに入れる。失敗したら false
template<auto F>
bool Define(wasmtime::Linker& linker, std::string_view module, std::string_view name) {
	return (bool)linker.func_wrap(module, name, &Native<F>::Call);
}

constexpr std::string_view kModuleName = "tmg";
constexpr std::string_view kWasiModuleName = "wasi_snapshot_preview1";

// 本体の関数と最小の WASI をリンカーに入れる
bool DefineAll(wasmtime::Linker& l) {
	constexpr std::string_view t = kModuleName, w = kWasiModuleName;
	return Define<LoadImage>(l, t, "tmg_load_image") && Define<LoadFont>(l, t, "tmg_load_font") &&
		Define<ImageWidth>(l, t, "tmg_image_width") && Define<ImageHeight>(l, t, "tmg_image_height") &&
		Define<ImageFrames>(l, t, "tmg_image_frames") && Define<FontSize>(l, t, "tmg_font_size") &&
		Define<ImageDraw>(l, t, "tmg_image_draw") && Define<ImageDrawEx>(l, t, "tmg_image_draw_ex") &&
		Define<ImageNumber>(l, t, "tmg_image_number") && Define<FontDraw>(l, t, "tmg_font_draw") &&
		Define<FontWidth>(l, t, "tmg_font_width") && Define<DefaultText>(l, t, "tmg_text") &&
		Define<Rect>(l, t, "tmg_rect") && Define<Line>(l, t, "tmg_line") && Define<Circle>(l, t, "tmg_circle") &&
		Define<Bright>(l, t, "tmg_bright") && Define<AddColor>(l, t, "tmg_add_color") &&
		Define<Clip>(l, t, "tmg_clip") && Define<ClipReset>(l, t, "tmg_clip_reset") &&
		Define<DrawNotes>(l, t, "tmg_draw_notes") && Define<Clickable>(l, t, "tmg_clickable") &&
		Define<LoadShader>(l, t, "tmg_load_shader") && Define<Blend>(l, t, "tmg_blend") &&
		Define<LayerBegin>(l, t, "tmg_layer_begin") && Define<LayerEnd>(l, t, "tmg_layer_end") &&
		Define<LoadCanvas>(l, t, "tmg_load_canvas") && Define<CanvasBegin>(l, t, "tmg_canvas_begin") &&
		Define<CanvasEnd>(l, t, "tmg_canvas_end") && Define<CopyScreen>(l, t, "tmg_copy_screen") &&
		Define<LoadVertexShader>(l, t, "tmg_load_vertex_shader") && Define<LoadModel>(l, t, "tmg_load_model") &&
		Define<ModelCount>(l, t, "tmg_model_count") && Define<ModelName>(l, t, "tmg_model_name") &&
		Define<ModelAnimation>(l, t, "tmg_model_animation") && Define<ModelNode>(l, t, "tmg_model_node") &&
		Define<ModelLength>(l, t, "tmg_model_length") && Define<MeshDraw>(l, t, "tmg_mesh") && Define<ModelDraw>(l, t, "tmg_model_draw") &&
		Define<LoadSound>(l, t, "tmg_load_sound") && Define<SoundPlay>(l, t, "tmg_sound_play") && Define<SoundStop>(l, t, "tmg_sound_stop") &&
		Define<SoundPlaying>(l, t, "tmg_sound_playing") && Define<SoundLength>(l, t, "tmg_sound_length") &&
		Define<Begin3D>(l, t, "tmg_begin_3d") && Define<End3D>(l, t, "tmg_end_3d") &&
		Define<NotesFrom>(l, t, "tmg_notes_from") && Define<NotesBegin>(l, t, "tmg_notes_begin") && Define<NotesNext>(l, t, "tmg_notes_next") &&
		Define<ShaderValid>(l, t, "tmg_shader_valid") && Define<VertexShaderValid>(l, t, "tmg_vertex_shader_valid") &&
		Define<Box>(l, t, "tmg_box") && Define<BoxText>(l, t, "tmg_box_text") &&
		Define<ValueId>(l, t, "tmg_value") && Define<ValueKind>(l, t, "tmg_value_kind") &&
		Define<ValueNumber>(l, t, "tmg_value_number") && Define<ValueString>(l, t, "tmg_value_string") &&
		Define<ValueField>(l, t, "tmg_value_field") && Define<ValueItem>(l, t, "tmg_value_item") &&
		Define<SettingKind>(l, t, "tmg_setting_kind") && Define<SettingNumber>(l, t, "tmg_setting_number") &&
		Define<SettingString>(l, t, "tmg_setting_string") && Define<Ease>(l, t, "tmg_ease") &&
		Define<Random>(l, t, "tmg_random") && Define<Print>(l, t, "tmg_print") && Define<SetMouse>(l, t, "tmg_set_mouse") &&
		Define<HideCursor>(l, t, "tmg_hide_cursor") && Define<KeyIs>(l, t, "tmg_key") && Define<MouseIs>(l, t, "tmg_mouse") &&
		Define<WasiFdWrite>(l, w, "fd_write") && Define<WasiFdRead>(l, w, "fd_read") && Define<WasiFdClose>(l, w, "fd_close") &&
		Define<WasiFdSeek>(l, w, "fd_seek") && Define<WasiFdFdstatGet>(l, w, "fd_fdstat_get") && Define<WasiFdPrestatGet>(l, w, "fd_prestat_get") &&
		Define<WasiFdPrestatDirName>(l, w, "fd_prestat_dir_name") && Define<WasiPollOneoff>(l, w, "poll_oneoff") &&
		Define<WasiClockTimeGet>(l, w, "clock_time_get") && Define<WasiRandomGet>(l, w, "random_get") && Define<WasiProcExit>(l, w, "proc_exit") &&
		Define<WasiSizesGet>(l, w, "args_sizes_get") && Define<WasiGet>(l, w, "args_get") &&
		Define<WasiSizesGet>(l, w, "environ_sizes_get") && Define<WasiGet>(l, w, "environ_get") &&
		Define<WasiSchedYield>(l, w, "sched_yield");
}

// .wasm が書く (export する) 関数の名前 (WasmElement::Export の順。形 (引数の型) は WasmElement::Impl の exports)
constexpr const char* kExportNames[] = { "tmg_start", "tmg_update", "tmg_hit", "tmg_draw" };
static_assert(std::size(kExportNames) == (size_t)WasmElement::Export::Count);

// エンジンの設定: 終わらないループを止められるようにする (エポック)。機械語は速さを優先して作る
wasmtime::Config EngineConfig() {
	wasmtime::Config config;
	config.epoch_interruption(true);
	config.cranelift_opt_level(wasmtime::OptLevel::Speed);
	return config;
}

// 呼び出しが失敗したときの理由 (hostError: 本体の関数で見つけた間違い。あれば、その文)
std::string Describe(const wasmtime::TrapError& failure, const std::string& hostError, const Localization& lang) {
	if (!hostError.empty()) { return hostError; }
	if (const wasmtime::Trap* trap = std::get_if<wasmtime::Trap>(&failure.data); trap != nullptr && trap->code() == WASMTIME_TRAP_CODE_INTERRUPT) {
		return lang.Tr("処理が長すぎるので止めました (終わらないループになっていないか確かめてください)");
	}
	// wasmtime の文は、呼び出しの履歴の後ろに「wasm trap: 理由」がある。理由の 1 行だけにする
	std::string text = failure.message();
	if (const size_t at = text.rfind("wasm trap: "); at != std::string::npos) {
		text = text.substr(at + 11);
		text = text.substr(0, text.find('\n'));
	}
	return text;
}

} // namespace

// ============================================================
// WasmRuntime
// ============================================================

class WasmRuntime::Impl {
public:
	Impl() : engine(EngineConfig()), linker(engine) {}
	wasmtime::Engine engine;
	wasmtime::Linker linker;
	bool valid = false;
};

WasmRuntime::WasmRuntime() : impl_(std::make_unique<Impl>()) {
	if (!DefineAll(impl_->linker)) { return; }
	impl_->valid = true;
	// エポックを決まった間隔で進める (呼び出しの時間の上限は、このエポックの数で決める)
	ticker_ = std::jthread([&engine = impl_->engine](std::stop_token stop) {
		while (!stop.stop_requested()) {
			std::this_thread::sleep_for(kEpochTick);
			engine.increment_epoch();
		}
	});
}

WasmRuntime::~WasmRuntime() {
	if (ticker_.joinable()) {
		ticker_.request_stop();
		ticker_.join();
	}
}

bool WasmRuntime::IsValid() const { return impl_->valid; }

// ============================================================
// WasmElement
// ============================================================

class WasmElement::Impl {
public:
	// .wasm が書いた関数 (引数の型 Params・戻り値は無し。形を確かめたもの)
	template<class Params>
	using Function = std::optional<wasmtime::TypedFunc<Params, std::monostate>>;

	explicit Impl(wasmtime::Engine& engine) : store(engine) {}
	wasmtime::Store store;
	std::optional<wasmtime::Memory> memory;
	// 書いた関数 (Export の順: tmg_start()・tmg_update(delta)・tmg_hit(判定, 音符の種類, 点, 時刻)・tmg_draw())
	std::tuple<Function<std::monostate>, Function<double>, Function<std::tuple<std::int32_t, std::int32_t, std::int32_t, double>>, Function<std::monostate>> exports;

	// .wasm が書いた関数 name を function に入れる (無ければ空)。形が違えば空にして false
	template<class Params>
	bool Find(Function<Params>& function, wasmtime::Instance& instance, std::string_view name) {
		function.reset();
		const std::optional<wasmtime::Extern> item = instance.get(store.context(), name);
		if (!item) { return true; }
		const wasmtime::Func* func = std::get_if<wasmtime::Func>(&*item);
		if (func == nullptr) { return false; }
		auto typed = func->typed<Params, std::monostate>(store.context());
		if (!typed) { return false; }
		function = typed.ok();
		return true;
	}

	// 書いた関数 which を呼ぶ (書いていなければ何もしない)。limit: 時間の上限。
	// 失敗したら false (error に理由。その関数は外す: 毎フレーム同じエラーを出し続けないように)
	template<Export which, class Params>
	bool Call(WasmElement& element, const Params& params, std::chrono::milliseconds limit, std::string& error) {
		auto& function = std::get<(size_t)which>(exports);
		if (!function) { return true; }
		store.context().set_epoch_deadline(Ticks(limit));
		element.hostError_.clear();
		auto result = function->call(store.context(), params);
		if (result) { return true; }
		error = Describe(result.err(), element.hostError_, element.elements_.Context().lang);
		function.reset();
		return false;
	}
};

WasmElement::WasmElement(WasmRuntime& runtime, SkinElements& elements, std::string name)
	: runtime_(runtime), elements_(elements), name_(std::move(name)), impl_(std::make_unique<Impl>(runtime.Get().engine)) {}

WasmElement::~WasmElement() = default;

std::unique_ptr<WasmElement> WasmElement::Load(WasmRuntime& runtime, SkinElements& elements, const std::string& name, std::span<const std::uint8_t> bytes,
	std::vector<std::string>& problems) {
	std::unique_ptr<WasmElement> element(new WasmElement(runtime, elements, name));
	if (!element->Instantiate(bytes, problems)) { return nullptr; }
	return element;
}

bool WasmElement::Instantiate(std::span<const std::uint8_t> bytes, std::vector<std::string>& problems) {
	const Localization& lang = elements_.Context().lang;
	WasmRuntime::Impl& runtime = runtime_.Get();
	// (読むときに機械語にする。wasmtime は中身を書き換えない: C++ の API の引数が const でないだけ)
	auto module = wasmtime::Module::compile(runtime.engine, std::span<std::uint8_t>(const_cast<std::uint8_t*>(bytes.data()), bytes.size()));
	if (!module) {
		problems.push_back(name_ + ": " + lang.Format("WebAssembly として読めませんでした ({0})", module.err().message()));
		return false;
	}
	wasmtime::Store::Context context = impl_->store.context();
	context.set_data(this); // (本体の関数は、呼んだ要素をここから見つける: Native)
	impl_->store.limiter(MaxMemory, -1, -1, -1, -1);

	// 本体に無いものを使っていれば読まない (ファイル・OS のもの。WASI は害の無いものだけを用意している)
	bool linked = true;
	for (const wasmtime::ImportType::Ref import : module.ok_ref().imports()) {
		if (runtime.linker.get(context, import.module(), import.name())) { continue; }
		problems.push_back(name_ + ": " + lang.Format("本体に無いもの「{0}.{1}」を使っています (使えるのは tmg_skin.h の関数と、標準出力・時計などの一部の WASI の関数だけです。ファイルは使えません)",
			std::string(import.module()), std::string(import.name())));
		linked = false;
	}
	if (!linked) { return false; }

	context.set_epoch_deadline(Ticks(LoadLimit)); // (作る間も時間を数える。決めないと 0 で、すぐ止まる)
	auto instance = runtime.linker.instantiate(context, module.ok_ref());
	if (!instance) {
		problems.push_back(name_ + ": " + lang.Format("WebAssembly を動かせませんでした ({0})", Describe(instance.err(), hostError_, lang)));
		return false;
	}
	if (const std::optional<wasmtime::Extern> memory = instance.ok_ref().get(context, "memory")) {
		if (const wasmtime::Memory* found = std::get_if<wasmtime::Memory>(&*memory)) { impl_->memory = *found; }
	}

	// 書いた関数 (形が違えば、その関数は使わない)
	auto wrongShape = [&](std::string_view name) {
		problems.push_back(name_ + ": " + lang.Format("{0} の引数・戻り値の形が違います (tmg_skin.h の TMG_EXPORT_… を使ってください)", std::string(name)));
	};
	const std::array shaped = std::apply([&](auto&... function) {
		size_t index = 0;
		return std::array{ impl_->Find(function, instance.ok_ref(), kExportNames[index++])... };
	}, impl_->exports);
	for (size_t i = 0; i < shaped.size(); ++i) {
		if (!shaped[i]) { wrongShape(kExportNames[i]); }
	}

	// 初めの処理 (C++ のグローバルの初期化など。wasi-sdk の reactor の _initialize) と、読むもの (tmg_load)
	problems_ = &problems;
	loading_ = true;
	bool ok = true;
	for (const char* name : { "_initialize", "tmg_load" }) {
		Impl::Function<std::monostate> function;
		if (!impl_->Find(function, instance.ok_ref(), name)) {
			wrongShape(name);
			ok = false;
			break;
		}
		if (!function) { continue; }
		context.set_epoch_deadline(Ticks(LoadLimit));
		loadStart_ = std::chrono::steady_clock::now();
		loadHostTime_ = {};
		hostError_.clear();
		if (auto result = function->call(context, std::monostate()); !result) {
			problems.push_back(name_ + " " + name + ": " + Describe(result.err(), hostError_, lang));
			ok = false;
			break;
		}
	}
	loading_ = false;
	problems_ = nullptr;
	return ok;
}

std::chrono::milliseconds WasmElement::LoadTimeLeft(std::chrono::steady_clock::duration hostTime) {
	loadHostTime_ += hostTime;
	const auto used = std::chrono::steady_clock::now() - loadStart_ - loadHostTime_;
	return (std::max)(std::chrono::duration_cast<std::chrono::milliseconds>(LoadLimit - used), std::chrono::milliseconds{ 0 });
}

bool WasmElement::Has(Export which) const {
	const std::array has = std::apply([](const auto&... function) { return std::array{ function.has_value()... }; }, impl_->exports);
	return has[(size_t)which];
}

bool WasmElement::Start(std::string& error) { return impl_->Call<Export::Start>(*this, std::monostate(), CallLimit, error); }

bool WasmElement::Update(double delta, std::string& error) { return impl_->Call<Export::Update>(*this, delta, CallLimit, error); }

bool WasmElement::Hit(const HitRecord& hit, std::string& error) {
	std::int32_t judge = 3; // (0 良・1 可・2 不可・3 連打)
	switch (hit.kind) {
	case HitKind::Good: judge = 0; break;
	case HitKind::Ok:   judge = 1; break;
	case HitKind::Bad:  judge = 2; break;
	case HitKind::Roll: judge = 3; break;
	}
	const std::tuple<std::int32_t, std::int32_t, std::int32_t, double> args(judge, (unsigned char)hit.noteType, hit.score, hit.time);
	return impl_->Call<Export::Hit>(*this, args, CallLimit, error);
}

bool WasmElement::Draw(std::string& error) {
	constexpr double kAll = std::numeric_limits<double>::infinity();
	notes_ = NoteCursor{ 0, -kAll, -kAll, kAll, kAll };
	return impl_->Call<Export::Draw>(*this, std::monostate(), CallLimit, error);
}

std::uint8_t* WasmElement::Memory(std::uint32_t offset, std::uint64_t size) const {
	if (!impl_->memory) { return nullptr; }
	const std::span<std::uint8_t> data = impl_->memory->data(impl_->store.context());
	if ((std::uint64_t)offset + size > data.size()) { return nullptr; }
	return data.data() + offset;
}

void WasmElement::Output(std::string_view text) {
	constexpr size_t kMaxLine = 4096; // (改行の来ない書き方でも、溜め続けないように)
	output_ += text;
	size_t start = 0;
	for (size_t end = output_.find('\n'); end != std::string::npos; end = output_.find('\n', start)) {
		elements_.WriteLog(name_ + ": " + output_.substr(start, end - start));
		start = end + 1;
	}
	output_.erase(0, start);
	if (output_.size() > kMaxLine) {
		elements_.WriteLog(name_ + ": " + output_);
		output_.clear();
	}
}

} // namespace tmg
