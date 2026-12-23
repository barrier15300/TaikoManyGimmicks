// SDL3 のラッパー: UI の文書で使う、線のアイコン (decorator: icon(<名前> <線の太さ>))
// 要素の大きさに合わせて描くので、どの倍率でもぼやけない。色は文字の色 (color)
#include "Sdl/RmlInternal.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <string_view>

namespace tmg::sdl {
namespace {

constexpr float kGrid = 24; // アイコンの形を決める枠の大きさ (kGrid × kGrid。要素の大きさに合わせて伸び縮みする)
constexpr int kCapSteps = 6; // 線の端の丸の、半円の分け方

// 線 1 本 (点を順に結ぶ。closed: 最後の点と最初の点も結ぶ)
class Stroke {
public:
	std::vector<Rml::Vector2f> points;
	bool closed = false;
};
using Strokes = std::vector<Stroke>;

// 円の弧の点 (角度は度。0 が右で、時計回り)
std::vector<Rml::Vector2f> Arc(float x, float y, float radius, float from, float to) {
	constexpr int kSteps = 20;
	std::vector<Rml::Vector2f> points;
	for (int i = 0; i <= kSteps; ++i) {
		const float angle = (from + (to - from) * (float)i / kSteps) * std::numbers::pi_v<float> / 180;
		points.emplace_back(x + std::cos(angle) * radius, y + std::sin(angle) * radius);
	}
	return points;
}

// 点の並びをつなげる
std::vector<Rml::Vector2f> Path(std::vector<Rml::Vector2f> from, const std::vector<Rml::Vector2f>& middle, const std::vector<Rml::Vector2f>& to) {
	from.insert(from.end(), middle.begin(), middle.end());
	from.insert(from.end(), to.begin(), to.end());
	return from;
}

const std::map<std::string, Strokes, std::less<>>& Icons() {
	static const std::map<std::string, Strokes, std::less<>> icons = {
		{ "chevron-down", { { { { 6, 9 }, { 12, 15 }, { 18, 9 } } } } },
		{ "chevron-up", { { { { 6, 15 }, { 12, 9 }, { 18, 15 } } } } },
		{ "chevron-left", { { { { 15, 6 }, { 9, 12 }, { 15, 18 } } } } },
		{ "chevron-right", { { { { 9, 6 }, { 15, 12 }, { 9, 18 } } } } },
		{ "minus", { { { { 6, 12 }, { 18, 12 } } } } },
		{ "plus", { { { { 6, 12 }, { 18, 12 } } }, { { { 12, 6 }, { 12, 18 } } } } },
		{ "check", { { { { 5, 12.5f }, { 10, 17.5f }, { 19.5f, 7 } } } } },
		{ "close", { { { { 7, 7 }, { 17, 17 } } }, { { { 17, 7 }, { 7, 17 } } } } },
		// 点 (大きさは線の太さで決める)
		{ "dot", { { { { 12, 11.95f }, { 12, 12.05f } } } } },
		// 元に戻す (左へ折り返す矢印)
		{ "reset", { { { { 9, 4.5f }, { 4.5f, 9 }, { 9, 13.5f } } }, { Path({ { 4.5f, 9 } }, Arc(14.5f, 14, 5, -90, 90), { { 8, 19 } }) } } },
		// 読み直す (右回りの矢印)
		{ "reload", { { Arc(12, 12, 7.5f, -20, -300) }, { { { 19.7f, 4 }, { 19.2f, 9.4f }, { 13.8f, 9 } } } } },
		// 書く (鉛筆)
		{ "edit", { { { { 4.5f, 19.5f }, { 5.5f, 15 }, { 15.5f, 5 }, { 19, 8.5f }, { 9, 18.5f } }, true } } },
		{ "warning", { { { { 12, 4 }, { 21, 19.5f }, { 3, 19.5f } }, true }, { { { 12, 10 }, { 12, 14 } } }, { { { 12, 16.8f }, { 12, 16.9f } } } } },
	};
	return icons;
}

Rml::Vector2f Normalize(Rml::Vector2f v) {
	const float length = std::sqrt(v.x * v.x + v.y * v.y);
	return length > 1e-6f ? v / length : Rml::Vector2f(0, 0);
}

// 線を、太さ 2 * half の三角形にする (端は丸、角は尖らせる)
void AddStroke(Rml::Mesh& mesh, const Stroke& stroke, float scale, Rml::Vector2f offset, float half, Rml::ColourbPremultiplied color) {
	const int count = (int)stroke.points.size();
	if (count < 2) { return; }
	auto point = [&](int i) { return stroke.points[(size_t)((i + count) % count)] * scale + offset; };
	auto normal = [&](int i) { // 点 i から次の点への線の、左手の向き
		const Rml::Vector2f direction = Normalize(point(i + 1) - point(i));
		return Rml::Vector2f(-direction.y, direction.x);
	};
	auto add = [&](Rml::Vector2f position) {
		Rml::Vertex vertex{};
		vertex.position = position;
		vertex.colour = color;
		mesh.vertices.push_back(vertex);
		return (int)mesh.vertices.size() - 1;
	};
	auto triangle = [&](int a, int b, int c) { mesh.indices.insert(mesh.indices.end(), { a, b, c }); };

	const int segments = stroke.closed ? count : count - 1;
	int previousLeft = -1, previousRight = -1, firstLeft = -1, firstRight = -1;
	for (int i = 0; i <= segments; ++i) {
		if (stroke.closed && i == segments) {
			triangle(previousLeft, previousRight, firstRight);
			triangle(previousLeft, firstRight, firstLeft);
			break;
		}
		// 角では、両側の線の外側の辺が交わる点 (とても鋭い角は、伸びすぎないように抑える)
		const bool corner = stroke.closed || (i > 0 && i < segments);
		const Rml::Vector2f n = i < segments ? normal(i) : normal(i - 1);
		const Rml::Vector2f middle = corner ? Normalize(n + normal(i - 1)) : n;
		const float reach = half / std::max(middle.DotProduct(n), 0.3f);
		const int left = add(point(i) + middle * reach), right = add(point(i) - middle * reach);
		if (i > 0) {
			triangle(previousLeft, previousRight, right);
			triangle(previousLeft, right, left);
		}
		else {
			firstLeft = left;
			firstRight = right;
		}
		previousLeft = left;
		previousRight = right;
	}
	if (stroke.closed) { return; }
	// 端の丸 (半円)
	auto cap = [&](Rml::Vector2f center, Rml::Vector2f from) {
		const int middle = add(center);
		int before = add(center + from * half);
		for (int i = 1; i <= kCapSteps; ++i) {
			const float angle = std::numbers::pi_v<float> * (float)i / kCapSteps;
			const float c = std::cos(angle), s = std::sin(angle);
			const int next = add(center + Rml::Vector2f(from.x * c - from.y * s, from.x * s + from.y * c) * half);
			triangle(middle, before, next);
			before = next;
		}
	};
	cap(point(0), normal(0));
	const Rml::Vector2f last = normal(count - 2);
	cap(point(count - 1), Rml::Vector2f(-last.x, -last.y));
}

class RmlIcon final : public Rml::Decorator {
public:
	RmlIcon(const Strokes& strokes, float width) : strokes_(strokes), width_(width) {}

	Rml::DecoratorDataHandle GenerateElementData(Rml::Element* element, Rml::BoxArea area) const override {
		const Rml::RenderBox box = element->GetRenderBox(area);
		const Rml::Vector2f size = box.GetFillSize();
		const float scale = std::min(size.x, size.y) / kGrid;
		const Rml::Vector2f offset = box.GetFillOffset() + (size - Rml::Vector2f(kGrid * scale)) / 2.f;
		const auto& computed = element->GetComputedValues();
		Rml::Mesh mesh;
		for (const Stroke& stroke : strokes_) { AddStroke(mesh, stroke, scale, offset, width_ * scale / 2, computed.color().ToPremultiplied(computed.opacity())); }
		return reinterpret_cast<Rml::DecoratorDataHandle>(new Rml::Geometry(element->GetRenderManager()->MakeGeometry(std::move(mesh))));
	}
	void ReleaseElementData(Rml::DecoratorDataHandle data) const override { delete reinterpret_cast<Rml::Geometry*>(data); }
	void RenderElement(Rml::Element* element, Rml::DecoratorDataHandle data) const override {
		reinterpret_cast<const Rml::Geometry*>(data)->Render(element->GetAbsoluteOffset(Rml::BoxArea::Border));
	}

private:
	const Strokes& strokes_;
	float width_; // 線の太さ (kGrid の枠の中で)
};

class RmlIconInstancer final : public Rml::DecoratorInstancer {
public:
	RmlIconInstancer() {
		name_ = RegisterProperty("icon-name", "").AddParser("string").GetId();
		width_ = RegisterProperty("icon-width", "2").AddParser("number").GetId();
		RegisterShorthand("decorator", "icon-name, icon-width", Rml::ShorthandType::FallThrough);
	}
	Rml::SharedPtr<Rml::Decorator> InstanceDecorator(const Rml::String&, const Rml::PropertyDictionary& properties, const Rml::DecoratorInstancerInterface&) override {
		const auto name = properties.GetProperty(name_)->Get<Rml::String>();
		const auto icon = Icons().find(name);
		if (icon == Icons().end()) {
			Log("ui: unknown icon: " + name);
			return nullptr;
		}
		return std::make_shared<RmlIcon>(icon->second, properties.GetProperty(width_)->Get<float>());
	}

private:
	Rml::PropertyId name_{}, width_{};
};

} // namespace

std::unique_ptr<Rml::DecoratorInstancer> RegisterRmlIcon() {
	auto instancer = std::make_unique<RmlIconInstancer>();
	Rml::Factory::RegisterDecoratorInstancer("icon", instancer.get());
	return instancer;
}

} // namespace tmg::sdl
