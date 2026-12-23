#pragma once
// 譜面エディターの画面に図 (線・四角・丸・文字・画像) を描く
#include "Gui/GuiTypes.h"

#include <memory>
#include <span>
#include <string_view>
#include <vector>

namespace tmg {
class Texture;
}
namespace tmg::sdl {
struct GpuImage;
struct Vertex;
}

namespace tmg::gui {

// 描いた図 (三角形にしたもの)。1 つの要素 (CanvasElement) が 1 つ持つ
class Shapes {
public:
	// まとめて描く三角形 (同じ画像・同じ描く範囲のもの)
	class Batch {
	public:
		std::shared_ptr<sdl::GpuImage> image; // 無ければ白
		Rect clip;
		std::size_t first = 0; // vertices の番号
	};
	std::vector<sdl::Vertex> vertices;
	std::vector<Batch> batches;

	Shapes();
	~Shapes();
	void Clear();
	std::span<const sdl::Vertex> TrianglesOf(std::size_t batch) const;
};

// 図を描く入り口 (Gui::Draw で、今のウィンドウのものを取る)。座標はウィンドウの画素。
// 部品と図は、書いた順に重なる
class DrawList {
public:
	void Line(Vec2 a, Vec2 b, ColorA color, float thickness = 1);
	void Fill(Vec2 min, Vec2 max, ColorA color, float rounding = 0);
	// 四隅の色を変えて塗る (左上・右上・右下・左下)
	void Fill(Vec2 min, Vec2 max, ColorA topLeft, ColorA topRight, ColorA bottomRight, ColorA bottomLeft);
	void Frame(Vec2 min, Vec2 max, ColorA color, float rounding = 0, float thickness = 1);
	void Text(Vec2 at, ColorA color, std::string_view text);
	void Circle(Vec2 center, float radius, ColorA color, float thickness = 1);
	void Disc(Vec2 center, float radius, ColorA color);
	void Polyline(std::span<const Vec2> points, ColorA color, float thickness = 1, bool closed = false);
	void Triangle(Vec2 a, Vec2 b, Vec2 c, ColorA color, float thickness = 1);
	void FillTriangle(Vec2 a, Vec2 b, Vec2 c, ColorA color);
	void Quad(Vec2 a, Vec2 b, Vec2 c, Vec2 d, ColorA color, float thickness = 1);
	void FillQuad(Vec2 a, Vec2 b, Vec2 c, Vec2 d, ColorA color);
	void Picture(const tmg::Texture& texture, Vec2 min, Vec2 max, ColorA color = 0xFFFFFFFF);
	// 描く範囲を限る (inside: 今の範囲の中に収める)。PopClip で戻す
	void PushClip(Vec2 min, Vec2 max, bool inside = true);
	void PopClip();

private:
	friend class Gui;
	friend class State;
	friend class Window;
	explicit DrawList(class State& state) : state_(state) {}

	Shapes& Target();
	bool Hidden(Vec2 min, Vec2 max) const;
	void Stroke(std::span<const Vec2> points, ColorA color, float thickness, bool closed);
	void FillConvex(std::span<const Vec2> points, ColorA color);
	void Ring(Vec2 center, float from, ColorA fromColor, float to, ColorA toColor, std::span<const Vec2> circle);
	sdl::Vertex* Add(const std::shared_ptr<sdl::GpuImage>& image, std::size_t count);
	void Solid(Vec2 a, ColorA ca, Vec2 b, ColorA cb, Vec2 c, ColorA cc);
	void SolidQuad(Vec2 a, ColorA ca, Vec2 b, ColorA cb, Vec2 c, ColorA cc, Vec2 d, ColorA cd);
	void ImageQuad(const std::shared_ptr<sdl::GpuImage>& image, Vec2 min, Vec2 max, float u0, float v0, float u1, float v1, ColorA color);

	class State& state_;
	std::vector<Rect> clips_;
	std::vector<Vec2> normals_; // (描くときの作業用)
};

} // namespace tmg::gui
