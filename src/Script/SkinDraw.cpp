#include "Script/SkinDraw.h"
#include "App/GameContext.h"
#include "Script/SkinElements.h"

namespace tmg {

namespace {

// 今の重ね方 (gfx.blend で決めたもの。濃さだけを変える Alpha は Normal)
gfx::Blend CurrentBlend() {
	const gfx::Blend blend = gfx::GetBlend();
	return blend == gfx::Blend::Alpha ? gfx::Blend::Normal : blend;
}

// 描いても何も変わらないか (濃さ 0。ただしマスクは、濃さ 0 なら下の絵を全部消すので、描く)
bool NothingToDraw(const SkinDrawOptions& o) { return o.alpha == 0 && o.blend.value_or(CurrentBlend()) != gfx::Blend::Mask; }

// 描き方の重ね方・濃さ (0〜255)・エフェクトで描く間だけ、描く設定を変える。
// エフェクトがあれば、描いたものをレイヤーにためて、エフェクトをかけてから重ねる (中は普通に描き、重ね方と濃さは重ねるときに使う)。
// マスクもレイヤーにためる (描いていない所も消すのは、重ねるときなので: gfx::EndLayer)
class DrawScope {
public:
	explicit DrawScope(const SkinDrawOptions& o) : options_(o), blend_(o.blend.value_or(CurrentBlend())), layer_(!o.effects.empty() || blend_ == gfx::Blend::Mask) {
		previous_ = gfx::GetBlend(&previousAlpha_);
		if (layer_) {
			gfx::BeginLayer();
			gfx::SetBlend(gfx::Blend::Normal);
			return;
		}
		if (blend_ == gfx::Blend::Normal) { gfx::SetBlend(o.alpha < 255 ? gfx::Blend::Alpha : gfx::Blend::Normal, o.alpha); }
		else { gfx::SetBlend(blend_, o.alpha); }
	}
	~DrawScope() {
		gfx::SetBlend(previous_, previousAlpha_);
		if (layer_) { gfx::EndLayer(options_.effects, blend_, options_.alpha); }
	}
	DrawScope(const DrawScope&) = delete;
	DrawScope& operator=(const DrawScope&) = delete;

private:
	const SkinDrawOptions& options_;
	gfx::Blend blend_;
	bool layer_; // レイヤーにためてから重ねる
	gfx::Blend previous_ = gfx::Blend::Normal;
	int previousAlpha_ = 255;
};

constexpr const char* kBlendNames[] = { "normal", "add", "subtract", "multiply", "screen", "lighten", "darken", "mask", "erase" };
constexpr gfx::Blend kBlendValues[] = { gfx::Blend::Normal, gfx::Blend::Add, gfx::Blend::Subtract, gfx::Blend::Multiply, gfx::Blend::Screen,
	gfx::Blend::Lighten, gfx::Blend::Darken, gfx::Blend::Mask, gfx::Blend::Erase };
static_assert(std::size(kBlendNames) == std::size(kBlendValues));
constexpr const char* kEffectNames[] = { "blur", "glow", "shadow", "outline", "color", "mono", "shader" };
constexpr const char* kEffectKeys[] = { "radius", "strength radius threshold color only", "x y radius color alpha", "size radius color alpha",
	"brightness contrast saturation hue", "color strength", "shader params images padding" };
static_assert(std::size(kEffectNames) == (size_t)SkinEffect::Kind::Shader + 1 && std::size(kEffectKeys) == std::size(kEffectNames));

// 省いた (・数でない) 値は fallback にし、範囲に収める
float Value(const std::optional<double>& value, double fallback, double low, double high) {
	return (float)std::clamp(value && std::isfinite(*value) ? *value : fallback, low, high);
}

// 色の行列 (gfx::Effect::matrix の形)
using ColorMatrix = std::array<float, 12>;
// 明るさの重み (SVG の feColorMatrix と同じ)
constexpr float kLumaR = 0.213f, kLumaG = 0.715f, kLumaB = 0.072f;
// 掛けて足す (c × scale + offset)
ColorMatrix ScaleMatrix(float scale, float offset) { return { scale, 0, 0, offset, 0, scale, 0, offset, 0, 0, scale, offset }; }
// 彩度 (0 で灰色、1 でそのまま)
ColorMatrix SaturationMatrix(float s) {
	return { kLumaR + (1 - kLumaR) * s, kLumaG - kLumaG * s, kLumaB - kLumaB * s, 0,
		kLumaR - kLumaR * s, kLumaG + (1 - kLumaG) * s, kLumaB - kLumaB * s, 0,
		kLumaR - kLumaR * s, kLumaG - kLumaG * s, kLumaB + (1 - kLumaB) * s, 0 };
}
// 色相を degrees 度回す (SVG の hueRotate と同じ)
ColorMatrix HueMatrix(double degrees) {
	const float c = (float)std::cos(degrees * std::numbers::pi / 180), s = (float)std::sin(degrees * std::numbers::pi / 180);
	return { kLumaR + c * (1 - kLumaR) - s * kLumaR, kLumaG - c * kLumaG - s * kLumaG, kLumaB - c * kLumaB + s * (1 - kLumaB), 0,
		kLumaR - c * kLumaR + s * 0.143f, kLumaG + c * (1 - kLumaG) + s * 0.140f, kLumaB - c * kLumaB - s * 0.283f, 0,
		kLumaR - c * kLumaR - s * (1 - kLumaR), kLumaG - c * kLumaG + s * kLumaG, kLumaB + c * (1 - kLumaB) + s * kLumaB, 0 };
}
// 明るさに color を掛けた単色に、strength (0〜1) の割合で近づける
ColorMatrix MonoMatrix(Color color, float strength) {
	const float rgb[3] = { ((color >> 16) & 0xFF) / 255.f, ((color >> 8) & 0xFF) / 255.f, (color & 0xFF) / 255.f };
	ColorMatrix m{};
	for (size_t row = 0; row < 3; ++row) {
		m[row * 4 + 0] = strength * rgb[row] * kLumaR;
		m[row * 4 + 1] = strength * rgb[row] * kLumaG;
		m[row * 4 + 2] = strength * rgb[row] * kLumaB;
		m[row * 4 + row] += 1 - strength;
	}
	return m;
}

constexpr const char* kEaseModes[] = { "in", "out", "inout", "outin" };
constexpr const char* kEaseCurves[] = { "linear", "sine", "quad", "cubic", "quart", "quint", "expo", "circ", "back", "elastic", "bounce" };
constexpr EaseMode kEaseModeValues[] = { EaseMode::In, EaseMode::Out, EaseMode::InOut, EaseMode::OutIn };
constexpr EaseCurve kEaseCurveValues[] = { EaseCurve::Linear, EaseCurve::Sine, EaseCurve::Quad, EaseCurve::Cubic, EaseCurve::Quart, EaseCurve::Quint,
	EaseCurve::Expo, EaseCurve::Circ, EaseCurve::Back, EaseCurve::Elastic, EaseCurve::Bounce };
static_assert(std::size(kEaseModes) == std::size(kEaseModeValues) && std::size(kEaseCurves) == std::size(kEaseCurveValues));

} // namespace

bool SkinDraw::Finite(std::initializer_list<double> values) {
	return std::all_of(values.begin(), values.end(), [](double v) { return std::isfinite(v) && std::abs(v) <= kMaxCoordinate; });
}

int SkinDraw::ToInt(double value, int low, int high) {
	if (!(value >= low)) { return low; }
	return value >= high ? high : (int)std::floor(value);
}

// ---- 読むもの ----

const ScriptImage* SkinDraw::LoadImage(SkinElements& elements, std::string_view relative, int dx, int dy,
	std::optional<double> width, std::optional<double> height, bool& loaded) {
	const std::optional<std::string> path = elements.ResolvePath(relative);
	if (!path) { return nullptr; }
	return &elements.Resources().Image(*path, std::clamp(dx, 1, kMaxSheet), std::clamp(dy, 1, kMaxSheet), width, height, loaded);
}

const ScriptFont* SkinDraw::LoadFont(SkinElements& elements, std::string_view file, const std::string& name,
	double size, double thick, double edge, double space, bool& loaded) {
	std::string path;
	if (!file.empty()) {
		const std::optional<std::string> resolved = elements.ResolvePath(file);
		if (!resolved) { return nullptr; }
		path = *resolved;
	}
	auto clamped = [](double value, double fallback, double low, double high) { return (int)std::clamp(std::isfinite(value) ? value : fallback, low, high); };
	// (thick は半分にして使う。12 が標準)
	return &elements.Resources().Font(path, name, clamped(size, 16, 1, kMaxFontSize), clamped(thick, 12, 0, 128) / 2,
		clamped(edge, 0, 0, 64), clamped(space, 0, -256, 256), loaded);
}

namespace {

// シェーダーのパス (拡張子を除く。HLSL のファイルを書いても、変換したものを読む)
std::optional<std::string> ShaderPath(SkinElements& elements, std::string_view relative) {
	for (const std::string_view extension : { ".hlsl", ".spv", ".dxil" }) {
		if (relative.size() > extension.size() && relative.ends_with(extension)) {
			relative.remove_suffix(extension.size());
			break;
		}
	}
	return elements.ResolvePath(relative);
}

// 奥行きのあるメッシュの法線を、面の向き (画面で反時計回りに並ぶ面が表) から作る (頂点を共有する面の平均)
void ComputeNormals(SkinMesh& mesh) {
	std::vector<gfx::MeshVertex>& v = mesh.vertices;
	for (gfx::MeshVertex& vertex : v) { vertex.nx = vertex.ny = vertex.nz = 0; }
	const size_t count = mesh.indices.empty() ? v.size() / 3 * 3 : mesh.indices.size() / 3 * 3;
	auto index = [&](size_t i) { return mesh.indices.empty() ? (std::uint32_t)i : mesh.indices[i]; };
	for (size_t i = 0; i < count; i += 3) {
		if (index(i) >= v.size() || index(i + 1) >= v.size() || index(i + 2) >= v.size()) { continue; }
		gfx::MeshVertex& a = v[index(i)];
		gfx::MeshVertex& b = v[index(i + 1)];
		gfx::MeshVertex& c = v[index(i + 2)];
		const float ux = b.x - a.x, uy = b.y - a.y, uz = b.z - a.z, wx = c.x - a.x, wy = c.y - a.y, wz = c.z - a.z;
		const float nx = uy * wz - uz * wy, ny = uz * wx - ux * wz, nz = ux * wy - uy * wx;
		for (gfx::MeshVertex* p : { &a, &b, &c }) {
			p->nx += nx;
			p->ny += ny;
			p->nz += nz;
		}
	}
	for (gfx::MeshVertex& vertex : v) {
		if (vertex.nx == 0 && vertex.ny == 0 && vertex.nz == 0) { vertex.nz = -1; } // (面に使われていない頂点は手前向き)
	}
}

} // namespace

const ScriptShader* SkinDraw::LoadShader(SkinElements& elements, std::string_view relative, std::string& error) {
	const std::optional<std::string> path = ShaderPath(elements, relative);
	if (!path) { return nullptr; }
	const ScriptShader& shader = elements.Resources().Shader(*path);
	error = shader.error;
	return &shader;
}

const ScriptVertexShader* SkinDraw::LoadVertexShader(SkinElements& elements, std::string_view relative, std::string& error) {
	const std::optional<std::string> path = ShaderPath(elements, relative);
	if (!path) { return nullptr; }
	const ScriptVertexShader& shader = elements.Resources().VertexShader(*path);
	error = shader.error;
	return &shader;
}

const ScriptModel* SkinDraw::LoadModel(SkinElements& elements, std::string_view relative) {
	const std::optional<std::string> path = elements.ResolvePath(relative);
	if (!path) { return nullptr; }
	return &elements.Resources().Model(*path);
}

const ScriptImage* SkinDraw::LoadCanvas(SkinElements& elements, const std::string& name, std::optional<double> width, std::optional<double> height, std::string& error) {
	const Localization& lang = elements.Context().lang;
	const double w = std::floor(width.value_or(gfx::ScreenWidth())), h = std::floor(height.value_or(gfx::ScreenHeight()));
	if (!(w >= 1 && w <= kMaxCanvasSize && h >= 1 && h <= kMaxCanvasSize)) {
		error = lang.Format("キャンバスの大きさは、縦・横とも 1〜{0} px にしてください", kMaxCanvasSize);
		return nullptr;
	}
	const ScriptImage& image = elements.Resources().Canvas(name, (int)w, (int)h);
	if (image.width != w || image.height != h) {
		error = lang.Format("キャンバス「{0}」は、もう {1}×{2} px で作ってあります (同じ名前なら、同じ大きさにしてください)", name, (int)image.width, (int)image.height);
		return nullptr;
	}
	image.canvas->screens |= 1u << (int)elements.CurrentScreen();
	return &image;
}

// ---- 描く ----

void SkinDraw::Image(const ScriptImage& image, double x, double y, const SkinDrawOptions& o) {
	const Texture* frame = image.Frame(o.frame);
	if (frame == nullptr || NothingToDraw(o)) { return; }
	Texture part;
	double width = image.width * o.scaleX, height = image.height * o.scaleY;
	if (o.rect) {
		// (元の範囲は、コマの中に収める)
		const auto& r = *o.rect;
		const int sx = ToInt(r[0], 0, frame->Width()), sy = ToInt(r[1], 0, frame->Height());
		const int sw = ToInt(r[2], 0, frame->Width() - sx), sh = ToInt(r[3], 0, frame->Height() - sy);
		if (sw <= 0 || sh <= 0) { return; }
		part = frame->Sub(sx, sy, sw, sh);
		frame = &part;
		width = sw * o.scaleX;
		height = sh * o.scaleY;
	}
	if (!Finite({ x, y, width, height, o.angle, o.anchorX, o.anchorY }) || frame->Width() <= 0 || frame->Height() <= 0) { return; }
	const DrawScope scope(o);
	if (o.angle == 0 && width > 0 && height > 0) {
		const double left = x - width * o.anchorX, top = y - height * o.anchorY;
		frame->DrawExtend((float)left, (float)top, (float)(left + width), (float)(top + height));
		return;
	}
	frame->DrawRotate3((float)x, (float)y, (float)(frame->Width() * o.anchorX), (float)(frame->Height() * o.anchorY),
		width / frame->Width(), height / frame->Height(), o.angle * std::numbers::pi / 180);
}

void SkinDraw::Number(const ScriptImage& image, double value, double x, double y, const SkinDrawOptions& o) {
	const double width = image.width * o.scaleX, height = image.height * o.scaleY;
	const double step = o.step.value_or(image.width) * o.scaleX;
	if (NothingToDraw(o) || image.frames.size() < 10 || !std::isfinite(value) || !Finite({ x, y, step, width, height, o.stretch * height })) { return; }
	// (符号は描かない。大きすぎる数は収める)
	const std::string digits = std::to_string((long long)(std::min)(std::floor(std::abs(value)), 9e15));
	// x は、左そろえなら左端の数字・右そろえなら右端の数字・中央そろえなら全体の、真ん中
	const double span = step * (double)(digits.size() - 1);
	const SkinDrawOptions::Align align = o.align.value_or(SkinDrawOptions::Align::Right);
	const double first = align == SkinDrawOptions::Align::Left ? x : align == SkinDrawOptions::Align::Center ? x - span / 2 : x - span;
	const DrawScope scope(o);
	// 1 の位から順に描く (左の数字ほど手前)
	for (size_t i = digits.size(); i-- > 0;) {
		const Texture* texture = image.Frame(digits[i] - '0');
		const double center = first + step * (double)i;
		if (texture != nullptr) {
			texture->DrawExtend((float)(center - width / 2), (float)(y - height / 2 - height * o.stretch), (float)(center + width / 2), (float)(y + height / 2));
		}
	}
}

void SkinDraw::Text(const ScriptFont& font, const std::string& text, double x, double y, const SkinDrawOptions& o) {
	if (!font.font.IsValid() || NothingToDraw(o) || !Finite({ x, y })) { return; }
	if (o.align && *o.align != SkinDrawOptions::Align::Left) { x -= font.font.Width(text) * (*o.align == SkinDrawOptions::Align::Center ? 0.5 : 1.0); }
	const DrawScope scope(o);
	font.font.Draw((float)x, (float)y, text, o.color.value_or(Rgb(255, 255, 255)), o.edge.value_or(Rgb(0, 0, 0)));
}

int SkinDraw::TextWidth(const ScriptFont& font, const std::string& text) { return font.font.IsValid() ? font.font.Width(text) : 0; }

void SkinDraw::DefaultText(const std::string& text, double x, double y, Color color, int alpha) {
	SkinDrawOptions o;
	o.alpha = alpha;
	if (NothingToDraw(o) || !Finite({ x, y })) { return; }
	const DrawScope scope(o);
	gfx::DrawString((float)x, (float)y, text, color);
}

void SkinDraw::Rect(double x1, double y1, double x2, double y2, Color color, const SkinDrawOptions& o) {
	if (NothingToDraw(o) || !Finite({ x1, y1, x2, y2 })) { return; }
	const DrawScope scope(o);
	gfx::DrawBox((int)std::floor(x1), (int)std::floor(y1), (int)std::floor(x2), (int)std::floor(y2), color, o.fill);
}

void SkinDraw::Line(double x1, double y1, double x2, double y2, Color color, const SkinDrawOptions& o) {
	if (NothingToDraw(o) || !Finite({ x1, y1, x2, y2, o.thickness }) || o.thickness <= 0) { return; }
	const DrawScope scope(o);
	gfx::DrawLine((float)x1, (float)y1, (float)x2, (float)y2, color, (float)o.thickness);
}

void SkinDraw::Circle(double x, double y, double radius, Color color, const SkinDrawOptions& o) {
	if (NothingToDraw(o) || !Finite({ x, y, radius, o.thickness }) || radius <= 0) { return; }
	const DrawScope scope(o);
	gfx::DrawCircle((float)x, (float)y, (float)radius, color, o.fill, (float)o.thickness);
}

void SkinDraw::Bright(int r, int g, int b) { gfx::SetBright(std::clamp(r, 0, 255), std::clamp(g, 0, 255), std::clamp(b, 0, 255)); }
void SkinDraw::AddColor(int r, int g, int b) { gfx::SetAddColor(std::clamp(r, -255, 255), std::clamp(g, -255, 255), std::clamp(b, -255, 255)); }

void SkinDraw::Clip(double x1, double y1, double x2, double y2) {
	const int limit = (int)kMaxCoordinate;
	gfx::SetClip(ToInt(x1, -limit, limit), ToInt(y1, -limit, limit), ToInt(x2, -limit, limit), ToInt(y2, -limit, limit));
}
void SkinDraw::ResetClip() { gfx::ResetClip(); }

void SkinDraw::SetBlend(gfx::Blend blend) { gfx::SetBlend(blend, 255); }

bool SkinDraw::BeginLayer(SkinElements& elements, SkinDrawOptions o) {
	std::vector<SkinLayer>& layers = elements.Layers();
	if ((int)layers.size() >= kMaxLayers) { return false; }
	SkinLayer layer;
	layer.effects = std::move(o.effects);
	layer.blend = o.blend.value_or(CurrentBlend());
	layer.alpha = std::clamp(o.alpha, 0, 255);
	gfx::BeginLayer();
	layers.push_back(std::move(layer));
	return true;
}

bool SkinDraw::EndLayer(SkinElements& elements, std::optional<SkinLayer::Kind> kind) {
	std::vector<SkinLayer>& layers = elements.Layers();
	if (layers.empty() || (kind && layers.back().kind != *kind)) { return false; }
	const SkinLayer layer = std::move(layers.back()); // (キャンバスなら、壊すときに描く設定が戻る)
	layers.pop_back();
	if (layer.canvas != nullptr) { layer.canvas->canvas->target.EndDraw(); }
	else { gfx::EndLayer(layer.effects, layer.blend, layer.alpha); }
	return true;
}

bool SkinDraw::Begin3D(SkinElements& elements, gfx::Camera camera, const gfx::Light& light, SkinDrawOptions o) {
	std::vector<SkinLayer>& layers = elements.Layers();
	if ((int)layers.size() >= kMaxLayers) { return false; }
	// (おかしな位置は省いたことにする)
	for (std::optional<float>* value : { &camera.x, &camera.y, &camera.z, &camera.lookX, &camera.lookY, &camera.lookZ }) {
		if (*value && !Finite({ **value })) { value->reset(); }
	}
	SkinLayer layer;
	layer.effects = std::move(o.effects);
	layer.blend = o.blend.value_or(CurrentBlend());
	layer.alpha = std::clamp(o.alpha, 0, 255);
	layer.kind = SkinLayer::Kind::Scene3D;
	gfx::Begin3D(camera, light);
	layers.push_back(std::move(layer));
	return true;
}

namespace {

// キャンバスに前に描いてからの秒数 (前の絵を薄める時間)。同じ画面の時刻が進んでいれば、その分 (FPS が変わっても・録画の書き出しでも、同じ絵になる)。
// 進んでいないとき (一時停止・譜面エディターで止めている間・画面が変わったとき) は実時間 (描き足した絵が、たまり続けないように)
double SecondsSinceDrawn(const SkinElements& elements, const ScriptCanvas& canvas) {
	if (!canvas.drawn) { return 0; }
	const double now = elements.Source().now;
	if (canvas.drawn->screen == elements.CurrentScreen() && now > canvas.drawn->now) { return now - canvas.drawn->now; }
	return elements.IsExporting() ? 0 : (std::max)(Clock::NowSec() - canvas.drawn->clock, 0.0);
}

// 描けるキャンバスでなければ、理由の文
std::optional<std::string> CanvasProblem(SkinElements& elements, const ScriptImage& canvas) {
	const Localization& lang = elements.Context().lang;
	const std::vector<SkinLayer>& layers = elements.Layers();
	if (canvas.canvas == nullptr) { return lang.Tr("キャンバスではない画像には描けません (load で作ったキャンバスを渡してください)"); }
	if (std::any_of(layers.begin(), layers.end(), [&](const SkinLayer& layer) { return layer.canvas == &canvas; })) {
		return lang.Tr("このキャンバスには、もう描いている途中です (閉じてからにしてください)");
	}
	return std::nullopt;
}

} // namespace

std::optional<std::string> SkinDraw::BeginCanvas(SkinElements& elements, const ScriptImage& canvas, const SkinCanvasMode& mode) {
	if (std::optional<std::string> problem = CanvasProblem(elements, canvas)) { return problem; }
	std::vector<SkinLayer>& layers = elements.Layers();
	if ((int)layers.size() >= kMaxLayers) { return elements.Context().lang.Format("レイヤーの入れ子は {0} までです", kMaxLayers); }
	ScriptCanvas& target = *canvas.canvas;
	// 前の絵を残す割合。薄めるのは 256 分の 1 以上になってから (それより少しずつ掛けると、端数の丸めで消えきらない跡が残る。FPS が高いときに、描く量も減る)
	constexpr double kStep = 255.0 / 256;
	double keep = mode.keep ? 1 : 0;
	if (mode.fade) {
		target.keep *= *mode.fade > 0 ? std::pow(0.5, SecondsSinceDrawn(elements, target) / *mode.fade) : 0;
		keep = target.keep <= kStep ? target.keep : 1;
	}
	if (keep < 1) { target.keep = 1; }
	target.drawn = ScriptCanvas::Drawn{ elements.CurrentScreen(), elements.Source().now, Clock::NowSec() };
	SkinLayer layer;
	layer.kind = SkinLayer::Kind::Canvas;
	layer.canvas = &canvas;
	layer.before = std::make_unique<gfx::StateScope>();
	ResetState();
	target.target.BeginDraw((float)keep);
	layers.push_back(std::move(layer));
	return std::nullopt;
}

std::optional<std::string> SkinDraw::CopyScreen(SkinElements& elements, const ScriptImage& canvas) {
	if (std::optional<std::string> problem = CanvasProblem(elements, canvas)) { return problem; }
	canvas.canvas->target.CopyScreen();
	return std::nullopt;
}

Matrix4 SkinTransform::Matrix() const {
	constexpr double kDegree = std::numbers::pi / 180;
	return Matrix4::Translate((float)x, (float)y, (float)z) * Matrix4::RotateZ((float)(rz * kDegree)) * Matrix4::RotateY((float)(ry * kDegree)) *
		Matrix4::RotateX((float)(rx * kDegree)) * Matrix4::Scale((float)scaleX, (float)scaleY, (float)scaleZ);
}

bool SkinTransform::IsFinite() const { return SkinDraw::Finite({ x, y, z, rx, ry, rz, scaleX, scaleY, scaleZ }); }

void SkinMesh::SetVertices(int dimensions, std::span<const double> positions, std::span<const double> uvs, std::span<const double> normals,
	std::span<const double> colors, std::span<const double> alphas, Color color) {
	const size_t d = (size_t)dimensions;
	vertices.resize(positions.size() / d);
	for (size_t i = 0; i < vertices.size(); ++i) {
		gfx::MeshVertex& v = vertices[i];
		v.x = (float)positions[i * d];
		v.y = (float)positions[i * d + 1];
		v.z = d == 3 ? (float)positions[i * d + 2] : 0.f;
		if (!uvs.empty()) {
			v.u = (float)uvs[i * 2];
			v.v = (float)uvs[i * 2 + 1];
		}
		const Color c = colors.empty() ? color : (Color)SkinDraw::ToInt(colors[i], 0, 0xFFFFFF);
		v.r = ((c >> 16) & 0xFF) / 255.f;
		v.g = ((c >> 8) & 0xFF) / 255.f;
		v.b = (c & 0xFF) / 255.f;
		v.a = alphas.empty() ? 1.f : (float)std::clamp(alphas[i], 0.0, 255.0) / 255.f;
		if (!normals.empty()) {
			v.nx = (float)normals[i * 3];
			v.ny = (float)normals[i * 3 + 1];
			v.nz = (float)normals[i * 3 + 2];
		}
	}
	hasNormals = !normals.empty();
	hasDepth = d == 3;
}

void SkinDraw::Mesh(SkinElements& elements, SkinMesh& m, const SkinDrawOptions& o) {
	if (NothingToDraw(o) || m.vertices.empty() || !m.transform.IsFinite()) { return; }
	if (!m.hasNormals && m.hasDepth) { ComputeNormals(m); }
	gfx::Mesh mesh;
	mesh.vertices = m.vertices;
	mesh.indices = m.indices;
	if (m.image != nullptr) {
		const Texture* frame = m.image->Frame(m.frame);
		if (frame == nullptr) { return; } // (読めていない画像は描かない。画像の関数と同じ)
		mesh.texture = *frame;
	}
	mesh.repeat = m.repeat;
	mesh.model = m.transform.Matrix();
	if (m.shader != nullptr) { mesh.shader = m.shader->shader; }
	mesh.params = m.params;
	mesh.time = (float)elements.Source().now;
	mesh.cull = m.cull;
	mesh.depthTest = m.depth;
	mesh.depthWrite = m.depth && m.depthWrite;
	mesh.lit = m.lit;
	const DrawScope scope(o);
	gfx::DrawMesh(mesh);
}

void SkinDraw::DrawModel(SkinElements& elements, const ScriptModel& model, const SkinModelDraw& d, const SkinDrawOptions& o) {
	if (!model.model || NothingToDraw(o) || !d.transform.IsFinite() || !std::isfinite(d.time)) { return; }
	Model::DrawOptions options;
	options.transform = d.transform.Matrix();
	options.animation = d.animation;
	options.time = d.time;
	options.loop = d.loop;
	options.poses = d.poses;
	if (d.shader != nullptr) { options.shader = d.shader->shader; }
	options.params = d.params;
	options.shaderTime = (float)elements.Source().now;
	options.lit = d.lit;
	const DrawScope scope(o);
	model.model->Draw(options);
}

// ---- 重ね方・エフェクト ----

std::span<const char* const> SkinDraw::BlendNames() { return kBlendNames; }
gfx::Blend SkinDraw::BlendAt(int index) { return kBlendValues[(size_t)std::clamp(index, 0, (int)std::size(kBlendValues) - 1)]; }
std::span<const char* const> SkinDraw::EffectNames() { return kEffectNames; }
std::string_view SkinDraw::EffectKeys(SkinEffect::Kind kind) { return kEffectKeys[(size_t)kind]; }

gfx::Effect SkinDraw::ToEffect(const SkinEffect& e, double now) {
	gfx::Effect out;
	auto color = [&](Color fallback) {
		out.color = e.color.value_or(fallback);
		out.hasColor = e.color.has_value();
	};
	switch (e.kind) {
	case SkinEffect::Kind::Blur:
		out.kind = gfx::Effect::Kind::Blur;
		out.radius = Value(e.radius, 4, 0, 256);
		break;
	case SkinEffect::Kind::Glow:
		out.kind = gfx::Effect::Kind::Glow;
		out.strength = Value(e.strength, 1, 0, 16);
		out.radius = Value(e.radius, 8, 0, 256);
		out.threshold = Value(e.threshold, 0, 0, 1);
		color(Rgb(255, 255, 255));
		out.only = e.only;
		break;
	case SkinEffect::Kind::Shadow:
		out.kind = gfx::Effect::Kind::Shadow;
		out.x = Value(e.x, 4, -1024, 1024);
		out.y = Value(e.y, 4, -1024, 1024);
		out.radius = Value(e.radius, 4, 0, 256);
		color(Rgb(0, 0, 0));
		out.alpha = Value(e.alpha, 128, 0, 255) / 255;
		break;
	case SkinEffect::Kind::Outline:
		out.kind = gfx::Effect::Kind::Outline;
		out.size = Value(e.size, 2, 0, 128);
		out.radius = Value(e.radius, 0, 0, 256);
		color(Rgb(0, 0, 0));
		out.alpha = Value(e.alpha, 255, 0, 255) / 255;
		break;
	case SkinEffect::Kind::Color: {
		// 明るさ → コントラスト → 彩度 → 色相 の順
		out.kind = gfx::Effect::Kind::Matrix;
		const float contrast = Value(e.contrast, 1, 0, 16);
		ColorMatrix m = ScaleMatrix(Value(e.brightness, 1, 0, 16), 0);
		m = gfx::ComposeColorMatrix(m, ScaleMatrix(contrast, 0.5f * (1 - contrast)));
		m = gfx::ComposeColorMatrix(m, SaturationMatrix(Value(e.saturation, 1, 0, 16)));
		out.matrix = gfx::ComposeColorMatrix(m, HueMatrix(Value(e.hue, 0, -1e6, 1e6)));
		break;
	}
	case SkinEffect::Kind::Mono:
		out.kind = gfx::Effect::Kind::Matrix;
		out.matrix = MonoMatrix(e.color.value_or(Rgb(255, 255, 255)), Value(e.strength, 1, 0, 1));
		break;
	case SkinEffect::Kind::Shader:
		out.kind = gfx::Effect::Kind::Shader;
		if (e.shader != nullptr) { out.shader = e.shader->shader; }
		out.params = e.params;
		for (size_t i = 0; i < e.images.size(); ++i) {
			const Texture* image = e.images[i] != nullptr ? e.images[i]->Frame(0) : nullptr;
			if (image != nullptr) { out.images[i] = *image; }
		}
		out.padding = Value(e.padding, 0, 0, 1024);
		out.time = (float)now;
		break;
	}
	return out;
}

void SkinDraw::Notes(SkinElements& elements, const ScriptImage& image, const SkinDrawOptions& o) {
	NoteLook look;
	look.frames = image.frames;
	if (o.barline) { look.barline = *o.barline; }
	if (o.branchBarline) { look.branchBarline = *o.branchBarline; }
	elements.DrawNotes(look);
}

void SkinDraw::ResetState() {
	gfx::SetBlend(gfx::Blend::Normal);
	gfx::SetBright(255, 255, 255);
	gfx::SetAddColor(0, 0, 0);
	gfx::SetFilter(gfx::Filter::Bilinear);
	gfx::ResetClip();
}

// ---- 読む ----

std::optional<ScriptNote> SkinDraw::NextNote(const SkinElements& elements, size_t& next, double x1, double y1, double x2, double y2) {
	const ScreenView* view = elements.View();
	if (view == nullptr) { return std::nullopt; }
	auto inside = [&](const NoteSprite& sprite) {
		const double x = view->originX + sprite.x, y = view->originY + sprite.y;
		if (!(y >= y1 && y <= y2)) { return false; }
		if (sprite.type == '5' || sprite.type == '6') {
			const double end = view->originX + sprite.rollEndX;
			return (std::min)(x, end) <= x2 && (std::max)(x, end) >= x1;
		}
		return x >= x1 && x <= x2;
	};
	size_t i = next;
	while (i < view->notes.size() && (!view->notes[i].IsNote() || !inside(view->notes[i]))) { ++i; }
	next = i + 1;
	if (i >= view->notes.size()) {
		next = view->notes.size();
		return std::nullopt;
	}
	const NoteSprite& sprite = view->notes[i];
	ScriptNote note;
	note.type = sprite.type;
	note.x = view->originX + sprite.x;
	note.y = view->originY + sprite.y;
	note.size = sprite.size;
	const std::vector<std::int8_t>& names = elements.Context().session.seNotes;
	if (sprite.index >= 0 && sprite.index < (int)names.size() && names[(size_t)sprite.index] >= 0) { note.name = names[(size_t)sprite.index]; }
	if (sprite.type == '5' || sprite.type == '6') {
		note.endX = view->originX + sprite.rollEndX;
		note.endY = view->originY + sprite.rollEndY;
	}
	return note;
}

void SkinDraw::AddClickArea(SkinElements& elements, const ClickArea& area) {
	if (Finite({ area.x1, area.y1, area.x2, area.y2 }) && elements.ClickAreaCount() < kMaxClickAreas) { elements.AddClickArea(area); }
}

double SkinDraw::Ease(double rate, int mode, int curve) {
	mode = std::clamp(mode, 0, (int)std::size(kEaseModeValues) - 1);
	curve = std::clamp(curve, 0, (int)std::size(kEaseCurveValues) - 1);
	return Easing::Rate(rate, kEaseModeValues[mode], kEaseCurveValues[curve]);
}
std::span<const char* const> SkinDraw::EaseModeNames() { return kEaseModes; }
std::span<const char* const> SkinDraw::EaseCurveNames() { return kEaseCurves; }

} // namespace tmg
