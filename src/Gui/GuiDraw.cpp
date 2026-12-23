// 譜面エディターの画面に描く図: 線・四角・丸・文字・画像を三角形にする。
// 斜めの線と丸の縁は、外側 1 px を薄くしてなめらかにする (描画先のマルチサンプルだけでは、細い線の段が残る)
#include "Gui/GuiInternal.h"
#include "Sdl/Graphics.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numbers>

namespace tmg::gui {

Shapes::Shapes() = default;
Shapes::~Shapes() = default;
void Shapes::Clear() {
	vertices.clear();
	batches.clear();
}
std::span<const sdl::Vertex> Shapes::TrianglesOf(std::size_t batch) const {
	const std::size_t end = batch + 1 < batches.size() ? batches[batch + 1].first : vertices.size();
	return std::span(vertices).subspan(batches[batch].first, end - batches[batch].first);
}

namespace {

ColorA Faded(ColorA color) { return color & 0x00FFFFFFu; }
bool Invisible(ColorA color) { return (color >> 24) == 0; }

sdl::Vertex ToVertex(Vec2 at, float u, float v, ColorA color) {
	return { at.x, at.y, u, v, (float)(color & 255) / 255, (float)((color >> 8) & 255) / 255, (float)((color >> 16) & 255) / 255, (float)(color >> 24) / 255 };
}

// 画素の境目にそろっているか (縁をぼかさなくてよい)
bool OnPixel(float x) { return std::abs(x - std::round(x)) < 0.02f; }

constexpr int kMinSegments = 8, kMaxSegments = 256; // 円を分ける数

int SegmentsOf(float radius) {
	const float step = std::acos(1 - (std::min)(0.15f, radius) / (std::max)(radius, 0.01f));
	return std::clamp((int)std::ceil(std::numbers::pi_v<float> / (std::max)(step, 0.01f)), kMinSegments, kMaxSegments);
}

void AddArc(std::vector<Vec2>& points, Vec2 center, float radius, float from, float to, int segments) {
	for (int i = 0; i <= segments; ++i) {
		const float angle = from + (to - from) * (float)i / (float)segments;
		points.push_back({ center.x + std::cos(angle) * radius, center.y + std::sin(angle) * radius });
	}
}

// 半径 1 の円の点 (終わりは始まりと同じ点)。分ける数ごとに 1 度だけ作る (音符をたくさん描くとき、毎回計算しないように)
std::span<const Vec2> UnitCircle(float radius) {
	static const auto circles = [] {
		std::array<std::vector<Vec2>, (std::size_t)kMaxSegments + 1> all;
		for (int i = kMinSegments; i <= kMaxSegments; ++i) { AddArc(all[(std::size_t)i], {}, 1, 0, 2 * std::numbers::pi_v<float>, i); }
		return all;
	}();
	return circles[(std::size_t)SegmentsOf(radius)];
}

std::vector<Vec2> RoundedPoints(Vec2 min, Vec2 max, float rounding) {
	constexpr float quarter = std::numbers::pi_v<float> / 2;
	const float r = (std::min)(rounding, (std::min)(max.x - min.x, max.y - min.y) / 2);
	const int segments = (std::max)(SegmentsOf(r) / 4, 2);
	std::vector<Vec2> points;
	points.reserve(((std::size_t)segments + 1) * 4);
	AddArc(points, { min.x + r, min.y + r }, r, 2 * quarter, 3 * quarter, segments);
	AddArc(points, { max.x - r, min.y + r }, r, 3 * quarter, 4 * quarter, segments);
	AddArc(points, { max.x - r, max.y - r }, r, 0, quarter, segments);
	AddArc(points, { min.x + r, max.y - r }, r, quarter, 2 * quarter, segments);
	return points;
}

Vec2 NormalOf(Vec2 a, Vec2 b) {
	const Vec2 d = b - a;
	const float length = std::sqrt(d.x * d.x + d.y * d.y);
	return length > 1e-6f ? Vec2(d.y / length, -d.x / length) : Vec2();
}

// 2 本の線の間の向き (角でも太さが同じになる長さ。とがりすぎた角は、伸ばしすぎない)
Vec2 Miter(Vec2 a, Vec2 b) {
	Vec2 m = (a + b) * 0.5f;
	const float d2 = m.x * m.x + m.y * m.y;
	if (d2 > 1e-6f) { m = m * (std::min)(1 / d2, 100.f); }
	return m;
}

} // namespace

// 今のウィンドウの、続けて描いている図 (部品を置いた後なら、新しい図をその上に足す)
Shapes& DrawList::Target() { return state_.CanvasOf(*state_.window).shapes; }

// count 個の頂点を足して、書き込む所を返す
sdl::Vertex* DrawList::Add(const std::shared_ptr<sdl::GpuImage>& image, std::size_t count) {
	Shapes& target = Target();
	const Rect& clip = clips_.empty() ? state_.window->clip : clips_.back();
	const std::size_t first = target.vertices.size();
	if (target.batches.empty() || target.batches.back().image != image || !(target.batches.back().clip == clip)) { target.batches.push_back({ image, clip, first }); }
	target.vertices.resize(first + count);
	return target.vertices.data() + first;
}

void DrawList::Solid(Vec2 a, ColorA ca, Vec2 b, ColorA cb, Vec2 c, ColorA cc) {
	const auto& white = sdl::RmlFonts().WhitePixel();
	sdl::Vertex* to = Add(white.image, 3);
	to[0] = ToVertex(a, white.u, white.v, ca);
	to[1] = ToVertex(b, white.u, white.v, cb);
	to[2] = ToVertex(c, white.u, white.v, cc);
}

void DrawList::SolidQuad(Vec2 a, ColorA ca, Vec2 b, ColorA cb, Vec2 c, ColorA cc, Vec2 d, ColorA cd) {
	const auto& white = sdl::RmlFonts().WhitePixel();
	sdl::Vertex* to = Add(white.image, 6);
	to[0] = to[3] = ToVertex(a, white.u, white.v, ca);
	to[1] = ToVertex(b, white.u, white.v, cb);
	to[2] = to[4] = ToVertex(c, white.u, white.v, cc);
	to[5] = ToVertex(d, white.u, white.v, cd);
}

void DrawList::ImageQuad(const std::shared_ptr<sdl::GpuImage>& image, Vec2 min, Vec2 max, float u0, float v0, float u1, float v1, ColorA color) {
	sdl::Vertex* to = Add(image, 6);
	to[0] = to[3] = ToVertex(min, u0, v0, color);
	to[1] = ToVertex({ max.x, min.y }, u1, v0, color);
	to[2] = to[4] = ToVertex(max, u1, v1, color);
	to[5] = ToVertex({ min.x, max.y }, u0, v1, color);
}

// 見えない所だけに描くものは作らない (長い譜面の、画面の外の線)
bool DrawList::Hidden(Vec2 min, Vec2 max) const {
	const Rect& clip = clips_.empty() ? state_.window->clip : clips_.back();
	return max.x < clip.min.x || min.x > clip.max.x || max.y < clip.min.y || min.y > clip.max.y;
}

void DrawList::Fill(Vec2 min, Vec2 max, ColorA topLeft, ColorA topRight, ColorA bottomRight, ColorA bottomLeft) {
	if (Hidden(min, max)) { return; }
	SolidQuad(min, topLeft, { max.x, min.y }, topRight, max, bottomRight, { min.x, max.y }, bottomLeft);
}

void DrawList::Fill(Vec2 min, Vec2 max, ColorA color, float rounding) {
	if (Invisible(color)) { return; }
	if (rounding < 0.5f) { Fill(min, max, color, color, color, color); }
	else if (!Hidden(min, max)) { FillConvex(RoundedPoints(min, max, rounding), color); }
}

void DrawList::Line(Vec2 a, Vec2 b, ColorA color, float thickness) {
	if (Invisible(color)) { return; }
	// (画素の真ん中を通す。整数の座標の、縦・横の線がぼやけないように)
	const Vec2 half(0.5f, 0.5f);
	const std::array<Vec2, 2> points{ a + half, b + half };
	Stroke(points, color, thickness, false);
}

void DrawList::Polyline(std::span<const Vec2> points, ColorA color, float thickness, bool closed) {
	if (!Invisible(color)) { Stroke(points, color, thickness, closed); }
}

void DrawList::Stroke(std::span<const Vec2> points, ColorA color, float thickness, bool closed) {
	const std::size_t count = points.size();
	if (count < 2) { return; }
	Vec2 low = points[0], high = points[0];
	for (const Vec2& p : points) {
		low = { (std::min)(low.x, p.x), (std::min)(low.y, p.y) };
		high = { (std::max)(high.x, p.x), (std::max)(high.y, p.y) };
	}
	if (Hidden({ low.x - thickness, low.y - thickness }, { high.x + thickness, high.y + thickness })) { return; }
	const float half = (std::max)(thickness, 0.1f) / 2;
	// 縦・横の線は、画素の境目にそろっていれば四角 1 つで描ける
	if (count == 2 && low.x == high.x && OnPixel(low.x - half) && OnPixel(low.x + half)) {
		Fill({ low.x - half, low.y }, { low.x + half, high.y }, color, color, color, color);
		return;
	}
	if (count == 2 && low.y == high.y && OnPixel(low.y - half) && OnPixel(low.y + half)) {
		Fill({ low.x, low.y - half }, { high.x, low.y + half }, color, color, color, color);
		return;
	}
	const std::size_t lines = closed ? count : count - 1;
	// 線の芯の幅の半分と、薄くしていく縁の外まで (1 px の線は芯が無く、両側へ 1 px ずつ薄くなる)
	const float inner = (std::max)(half - 0.5f, 0.f), outer = inner + 1;
	const ColorA edge = Faded(color);
	normals_.resize(lines);
	for (std::size_t i = 0; i < lines; ++i) { normals_[i] = NormalOf(points[i], points[(i + 1) % count]); }
	auto side = [&](std::size_t i) {
		if (closed) { return Miter(normals_[(i + lines - 1) % lines], normals_[i % lines]); }
		return i == 0 ? normals_[0] : i == count - 1 ? normals_[lines - 1] : Miter(normals_[i - 1], normals_[i]);
	};
	Vec2 a = points[0], sa = side(0);
	for (std::size_t i = 0; i < lines; ++i) {
		const std::size_t next = (i + 1) % count;
		const Vec2 b = points[next], sb = side(next);
		auto strip = [&](float from, ColorA cf, float to, ColorA ct) {
			SolidQuad(a + sa * from, cf, b + sb * from, cf, b + sb * to, ct, a + sa * to, ct);
		};
		if (inner > 0) { strip(-inner, color, inner, color); }
		strip(inner, color, outer, edge);
		strip(-inner, color, -outer, edge);
		a = b;
		sa = sb;
	}
}

// 凸の形を塗る (縁の内側と外側へ 0.5 px ずつ、薄くしていく)
void DrawList::FillConvex(std::span<const Vec2> points, ColorA color) {
	const std::size_t count = points.size();
	if (count < 3 || Invisible(color)) { return; }
	float area = 0;
	Vec2 low = points[0], high = points[0];
	for (std::size_t i = 0; i < count; ++i) {
		const Vec2 a = points[i], b = points[(i + 1) % count];
		area += a.x * b.y - b.x * a.y;
		low = { (std::min)(low.x, a.x), (std::min)(low.y, a.y) };
		high = { (std::max)(high.x, a.x), (std::max)(high.y, a.y) };
	}
	if (Hidden(low, high)) { return; }
	const float outside = area >= 0 ? 0.5f : -0.5f; // (NormalOf は、時計回りに並んだ点の外向き)
	normals_.resize(count);
	for (std::size_t i = 0; i < count; ++i) { normals_[i] = NormalOf(points[i], points[(i + 1) % count]); }
	auto inset = [&](std::size_t i, float by) {
		i %= count;
		return points[i] + Miter(normals_[(i + count - 1) % count], normals_[i]) * (outside * by);
	};
	const Vec2 first = inset(0, -1);
	const ColorA edge = Faded(color);
	for (std::size_t i = 0; i < count; ++i) {
		const Vec2 a = inset(i, -1), b = inset(i + 1, -1), c = inset(i + 1, 1), d = inset(i, 1);
		if (i > 0 && i + 1 < count) { Solid(first, color, a, color, b, color); }
		SolidQuad(a, color, b, color, c, edge, d, edge);
	}
}

void DrawList::Frame(Vec2 min, Vec2 max, ColorA color, float rounding, float thickness) {
	if (Invisible(color) || Hidden(min, max)) { return; }
	if (rounding >= 0.5f) {
		const float half = thickness / 2;
		const auto points = RoundedPoints({ min.x + half, min.y + half }, { max.x - half, max.y - half }, rounding - half);
		Stroke(points, color, thickness, true);
		return;
	}
	const float t = (std::min)({ thickness, (max.x - min.x) / 2, (max.y - min.y) / 2 });
	auto part = [&](Vec2 a, Vec2 b) { Fill(a, b, color, color, color, color); };
	part(min, { max.x, min.y + t });
	part({ min.x, max.y - t }, max);
	part({ min.x, min.y + t }, { min.x + t, max.y - t });
	part({ max.x - t, min.y + t }, { max.x, max.y - t });
}

void DrawList::Text(Vec2 at, ColorA color, std::string_view text) {
	const Rml::FontFaceHandle font = state_.CurrentFont();
	const float size = state_.CurrentSize();
	if (Invisible(color) || font == 0) { return; }
	for (std::size_t start = 0; start <= text.size();) {
		const std::size_t end = (std::min)(text.find('\n', start), text.size());
		if (!Hidden({ at.x, at.y - size }, { FLT_MAX, at.y + size * 2 })) {
			sdl::RmlFonts().PlaceGlyphs(font, text.substr(start, end - start), at.x, at.y,
				[&](const std::shared_ptr<sdl::GpuImage>& page, float x, float y, float w, float h, float u0, float v0, float u1, float v1) {
					if (!Hidden({ x, y }, { x + w, y + h })) { ImageQuad(page, { x, y }, { x + w, y + h }, u0, v0, u1, v1, color); }
				});
		}
		start = end + 1;
		at.y += size;
	}
}

// 半径 from から to までの輪 (色は、間でなめらかに変わる)
void DrawList::Ring(Vec2 center, float from, ColorA fromColor, float to, ColorA toColor, std::span<const Vec2> circle) {
	for (std::size_t i = 0; i + 1 < circle.size(); ++i) {
		const Vec2 a = circle[i], b = circle[i + 1];
		SolidQuad(center + a * from, fromColor, center + b * from, fromColor, center + b * to, toColor, center + a * to, toColor);
	}
}

void DrawList::Circle(Vec2 center, float radius, ColorA color, float thickness) {
	const Vec2 reach(radius + thickness, radius + thickness);
	if (Invisible(color) || radius < 0.5f || Hidden(center - reach, center + reach)) { return; }
	const auto circle = UnitCircle(radius);
	const float middle = radius - 0.5f, inner = (std::max)(thickness / 2 - 0.5f, 0.f), outer = inner + 1; // (Stroke と同じ)
	if (inner > 0) { Ring(center, (std::max)(middle - inner, 0.f), color, middle + inner, color, circle); }
	Ring(center, middle + inner, color, middle + outer, Faded(color), circle);
	Ring(center, (std::max)(middle - inner, 0.f), color, (std::max)(middle - outer, 0.f), Faded(color), circle);
}

void DrawList::Disc(Vec2 center, float radius, ColorA color) {
	const Vec2 reach(radius + 1, radius + 1);
	if (Invisible(color) || radius < 0.5f || Hidden(center - reach, center + reach)) { return; }
	const auto circle = UnitCircle(radius);
	for (std::size_t i = 0; i + 1 < circle.size(); ++i) {
		Solid(center, color, center + circle[i] * (radius - 0.5f), color, center + circle[i + 1] * (radius - 0.5f), color);
	}
	Ring(center, radius - 0.5f, color, radius + 0.5f, Faded(color), circle);
}

void DrawList::Triangle(Vec2 a, Vec2 b, Vec2 c, ColorA color, float thickness) {
	const std::array<Vec2, 3> points{ a, b, c };
	Polyline(points, color, thickness, true);
}

void DrawList::FillTriangle(Vec2 a, Vec2 b, Vec2 c, ColorA color) {
	const std::array<Vec2, 3> points{ a, b, c };
	FillConvex(points, color);
}

void DrawList::Quad(Vec2 a, Vec2 b, Vec2 c, Vec2 d, ColorA color, float thickness) {
	const std::array<Vec2, 4> points{ a, b, c, d };
	Polyline(points, color, thickness, true);
}

void DrawList::FillQuad(Vec2 a, Vec2 b, Vec2 c, Vec2 d, ColorA color) {
	const std::array<Vec2, 4> points{ a, b, c, d };
	FillConvex(points, color);
}

void DrawList::Picture(const tmg::Texture& texture, Vec2 min, Vec2 max, ColorA color) {
	std::shared_ptr<sdl::GpuImage> image;
	float u0 = 0, v0 = 0, u1 = 1, v1 = 1;
	if (Invisible(color) || Hidden(min, max) || !texture.GpuView(image, u0, v0, u1, v1)) { return; }
	ImageQuad(image, min, max, u0, v0, u1, v1, color);
}

void DrawList::PushClip(Vec2 min, Vec2 max, bool inside) {
	const Rect& now = clips_.empty() ? state_.window->clip : clips_.back();
	clips_.push_back(inside ? Rect(min, max).Clipped(now) : Rect(min, max));
}

void DrawList::PopClip() {
	if (!clips_.empty()) { clips_.pop_back(); }
}

} // namespace tmg::gui
