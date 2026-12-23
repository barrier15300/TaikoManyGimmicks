// SDL3 のラッパー: UI の文書 (RmlUi) の描画
#include "Sdl/RmlInternal.h"
#include "Sdl/Graphics.h"

#include <algorithm>

namespace tmg::sdl {
namespace {

// 覚えておく形 (三角形ごとに 3 頂点)
class Geometry {
public:
	std::vector<Vertex> triangles;
	float x1 = 0, y1 = 0, x2 = 0, y2 = 0; // 囲む四角形
	RmlFontEngine::White white;           // triangles の u・v に入れた、白い画素の位置 (画像の無い形)
};

// RmlUi の頂点の色は透明度を掛けた形なので、掛けていない形に戻す
Vertex ToVertex(const Rml::Vertex& v) {
	const float a = v.colour.alpha / 255.f;
	const float scale = v.colour.alpha != 0 ? 1.f / v.colour.alpha : 0.f;
	return Vertex{ v.position.x, v.position.y, v.tex_coord.x, v.tex_coord.y,
		std::min(v.colour.red * scale, 1.f), std::min(v.colour.green * scale, 1.f), std::min(v.colour.blue * scale, 1.f), a };
}

} // namespace

Rml::CompiledGeometryHandle RmlRenderer::CompileGeometry(Rml::Span<const Rml::Vertex> vertices, Rml::Span<const int> indices) {
	auto geometry = std::make_unique<Geometry>();
	geometry->triangles.reserve(indices.size());
	for (const int index : indices) { geometry->triangles.push_back(ToVertex(vertices[(size_t)index])); }
	if (geometry->triangles.empty()) { return 0; }
	geometry->x1 = geometry->x2 = geometry->triangles.front().x;
	geometry->y1 = geometry->y2 = geometry->triangles.front().y;
	for (const Vertex& v : geometry->triangles) {
		geometry->x1 = std::min(geometry->x1, v.x);
		geometry->y1 = std::min(geometry->y1, v.y);
		geometry->x2 = std::max(geometry->x2, v.x);
		geometry->y2 = std::max(geometry->y2, v.y);
	}
	return reinterpret_cast<Rml::CompiledGeometryHandle>(geometry.release());
}

void RmlRenderer::ReleaseGeometry(Rml::CompiledGeometryHandle handle) { delete reinterpret_cast<Geometry*>(handle); }

void RmlRenderer::RenderGeometry(Rml::CompiledGeometryHandle handle, Rml::Vector2f translation, Rml::TextureHandle texture) {
	auto* geometry = reinterpret_cast<Geometry*>(handle);
	if (geometry == nullptr) { return; }
	if (!transform_ && clipping_ && (geometry->x2 + translation.x <= (float)clip_.Left() || geometry->x1 + translation.x >= (float)clip_.Right() ||
		geometry->y2 + translation.y <= (float)clip_.Top() || geometry->y1 + translation.y >= (float)clip_.Bottom())) {
		return; // (描く範囲の外。長い一覧の、見えていない行)
	}
	const auto* image = reinterpret_cast<const RmlTexture*>(texture);
	if (const RmlFontEngine::White& white = fonts_.WhitePixel(); image == nullptr && geometry->white.image != white.image) {
		for (Vertex& v : geometry->triangles) {
			v.u = white.u;
			v.v = white.v;
		}
		geometry->white = white;
	}
	const std::shared_ptr<GpuImage>& source = image != nullptr ? image->image : geometry->white.image;
	if (!transform_) {
		DrawTriangles(source, geometry->triangles, translation.x, translation.y);
		return;
	}
	triangles_ = geometry->triangles;
	for (Vertex& v : triangles_) {
		const Rml::Vector4f p = *transform_ * Rml::Vector4f(v.x + translation.x, v.y + translation.y, 0, 1);
		const float w = p.w > 1e-6f ? p.w : 1.f;
		v.x = p.x / w;
		v.y = p.y / w;
	}
	DrawTriangles(source, triangles_);
}

Rml::TextureHandle RmlRenderer::LoadTexture(Rml::Vector2i&, const Rml::String& source) {
	Log("ui: image files are not supported: " + source);
	return 0;
}

Rml::TextureHandle RmlRenderer::GenerateTexture(Rml::Span<const Rml::byte> pixels, Rml::Vector2i size) {
	auto image = CreateImage(size.x, size.y, true, false, std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(pixels.data()), pixels.size()));
	if (!image) { return 0; }
	image->premultiplied = true;
	return reinterpret_cast<Rml::TextureHandle>(new RmlTexture{ std::move(image) });
}

void RmlRenderer::ReleaseTexture(Rml::TextureHandle texture) { delete reinterpret_cast<RmlTexture*>(texture); }

void RmlRenderer::EnableScissorRegion(bool enable) {
	clipping_ = enable;
	ApplyClip();
}

void RmlRenderer::SetScissorRegion(Rml::Rectanglei region) {
	clip_ = region;
	ApplyClip();
}

void RmlRenderer::ApplyClip() const {
	if (clipping_ && clip_.Valid()) { gfx::SetClip(clip_.Left(), clip_.Top(), clip_.Right(), clip_.Bottom()); }
	else { gfx::ResetClip(); }
}

void RmlRenderer::SetTransform(const Rml::Matrix4f* transform) {
	if (transform != nullptr) { transform_ = *transform; }
	else { transform_.reset(); }
}

} // namespace tmg::sdl
