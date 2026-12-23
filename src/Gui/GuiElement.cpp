// 譜面エディターの画面の部品: RmlUi の要素 (部品の見た目・図) と、それを並べて置く入れ物
#include "Gui/GuiInternal.h"

#include <RmlUi/Core/ElementUtilities.h>

#include <cmath>

namespace tmg::gui {

namespace {

Rml::Rectanglei ToRegion(const Rect& rect) {
	return Rml::Rectanglei::FromCorners({ (int)std::floor(rect.min.x + 0.5f), (int)std::floor(rect.min.y + 0.5f) },
		{ (int)std::floor(rect.max.x + 0.5f), (int)std::floor(rect.max.y + 0.5f) });
}

Rect ToRect(const Rml::Rectanglei& region) { return { (float)region.Left(), (float)region.Top(), (float)region.Right(), (float)region.Bottom() }; }

// これがある間、描く範囲を今の範囲と clip の重なりにする
class ClipScope {
public:
	explicit ClipScope(Rml::RenderManager& manager) : manager_(manager), before_(manager.GetScissorRegion()) {}
	~ClipScope() { manager_.SetScissorRegion(before_); }
	ClipScope(const ClipScope&) = delete;
	ClipScope& operator=(const ClipScope&) = delete;
	// 描く所が無ければ false
	bool Set(const Rect& clip) {
		const Rect region = before_.Valid() ? clip.Clipped(ToRect(before_)) : clip;
		if (region.Empty()) { return false; }
		manager_.SetScissorRegion(ToRegion(region));
		return true;
	}

private:
	Rml::RenderManager& manager_;
	Rml::Rectanglei before_;
};

} // namespace

void PartElement::SetLook(std::string_view look) {
	if (look_ == look) { return; }
	look_ = look;
	SetClassNames(look_);
}

void PartElement::SetLooks(unsigned looks) {
	static constexpr std::array<std::pair<Look, const char*>, 5> names{ { { Hover, "hover" }, { Active, "active" }, { Focus, "focus" }, { Checked, "checked" }, { Disabled, "disabled" } } };
	for (const auto& [look, name] : names) {
		if (((looks ^ looks_) & look) != 0) { SetPseudoClass(name, (looks & look) != 0); }
	}
	looks_ = looks;
}

void PartElement::SetPlace(const Rect& rect) {
	if (place_ == rect) { return; }
	place_ = rect;
	ApplyBox();
}

// 枠の太さ (RCSS の border) を引いた残りを中身にする
void PartElement::ApplyBox() {
	const auto& style = GetComputedValues();
	const float left = style.border_left_width(), top = style.border_top_width(), right = style.border_right_width(), bottom = style.border_bottom_width();
	Rml::Box box;
	box.SetEdge(Rml::BoxArea::Border, Rml::BoxEdge::Left, left);
	box.SetEdge(Rml::BoxArea::Border, Rml::BoxEdge::Top, top);
	box.SetEdge(Rml::BoxArea::Border, Rml::BoxEdge::Right, right);
	box.SetEdge(Rml::BoxArea::Border, Rml::BoxEdge::Bottom, bottom);
	box.SetContent({ (std::max)(place_.Width() - left - right, 0.f), (std::max)(place_.Height() - top - bottom, 0.f) });
	SetBox(box);
	SetOffset({ place_.min.x, place_.min.y }, GetParentNode());
}

void PartElement::OnPropertyChange(const Rml::PropertyIdSet& changed) {
	Rml::Element::OnPropertyChange(changed);
	if (changed.Contains(Rml::PropertyId::BorderLeftWidth) || changed.Contains(Rml::PropertyId::BorderTopWidth) ||
		changed.Contains(Rml::PropertyId::BorderRightWidth) || changed.Contains(Rml::PropertyId::BorderBottomWidth)) {
		ApplyBox();
	}
}

void PartElement::SetText(std::string_view text, Vec2 at) {
	if (text_ != text) { text_ = text; }
	textAt_ = at - base_;
}

void PartElement::SetTextClip(const Rect& clip) { textClip_ = clip.Moved({ -base_.x, -base_.y }); }

void PartElement::SetOrder(int order) {
	if (order_ == order) { return; }
	order_ = order;
	SetProperty(Rml::PropertyId::ZIndex, Rml::Property((float)order, Rml::Unit::NUMBER));
}

void PartElement::Reset(Vec2 base) {
	base_ = base;
	text_.clear();
	textClip_.reset();
	textColor_.reset();
}

void PartElement::SetFill(std::optional<ColorA> color) {
	if (fill_ == color) { return; }
	fill_ = color;
	if (color) {
		const Rml::Colourb value((Rml::byte)*color, (Rml::byte)(*color >> 8), (Rml::byte)(*color >> 16), (Rml::byte)(*color >> 24));
		SetProperty(Rml::PropertyId::BackgroundColor, Rml::Property(value, Rml::Unit::COLOUR));
	}
	else { RemoveProperty(Rml::PropertyId::BackgroundColor); }
}

void PartElement::OnRender() {
	const Rml::FontFaceHandle font = GetFontFaceHandle();
	Rml::RenderManager* manager = GetRenderManager();
	if (text_.empty() || font == 0 || manager == nullptr) { return; }
	const Rml::Vector2f origin = GetAbsoluteOffset(Rml::BoxArea::Border).Round();
	ClipScope clip(*manager);
	if (textClip_ && !clip.Set(textClip_->Moved({ origin.x, origin.y }))) { return; }
	const auto& style = GetComputedValues();
	const Rml::Colourb own = style.color();
	const ColorA color = textColor_ ? *textColor_ : Rgba(own.red, own.green, own.blue, own.alpha);
	PlaceGlyphs(font, { (float)(color & 255) / 255, (float)((color >> 8) & 255) / 255, (float)((color >> 16) & 255) / 255, (float)(color >> 24) / 255 * style.opacity() });
	const Shapes& shapes = glyphs_.shapes;
	for (std::size_t i = 0; i < shapes.batches.size(); ++i) {
		sdl::DrawTriangles(shapes.batches[i].image, shapes.TrianglesOf(i), origin.x + std::floor(textAt_.x + 0.5f), origin.y + std::floor(textAt_.y + 0.5f));
	}
}

void PartElement::PlaceGlyphs(Rml::FontFaceHandle font, const std::array<float, 4>& color) {
	sdl::RmlFontEngine& fonts = sdl::RmlFonts();
	const int version = fonts.GetVersion(font);
	if (glyphs_.font == font && glyphs_.version == version && glyphs_.color == color && glyphs_.text == text_) { return; }
	glyphs_.font = font;
	glyphs_.version = version;
	glyphs_.color = color;
	glyphs_.text = text_;
	Shapes& shapes = glyphs_.shapes;
	shapes.Clear();
	shapes.vertices.reserve(text_.size() * 6);
	const auto [r, g, b, a] = color;
	fonts.PlaceGlyphs(font, text_, 0, 0, [&](const std::shared_ptr<sdl::GpuImage>& page, float x, float y, float w, float h, float u0, float v0, float u1, float v1) {
		if (shapes.batches.empty() || shapes.batches.back().image != page) { shapes.batches.push_back({ page, {}, shapes.vertices.size() }); }
		const sdl::Vertex p1{ x, y, u0, v0, r, g, b, a }, p2{ x + w, y, u1, v0, r, g, b, a }, p3{ x + w, y + h, u1, v1, r, g, b, a }, p4{ x, y + h, u0, v1, r, g, b, a };
		shapes.vertices.insert(shapes.vertices.end(), { p1, p2, p3, p1, p3, p4 });
	});
}

void CanvasElement::OnRender() {
	Rml::RenderManager* manager = GetRenderManager();
	if (manager == nullptr) { return; }
	// (描いた後に、入れ物を動かしたかもしれない)
	const Rml::Vector2f at = GetAbsoluteOffset(Rml::BoxArea::Border).Round();
	const Vec2 moved = Vec2(at.x, at.y) - origin;
	for (std::size_t i = 0; i < shapes.batches.size(); ++i) {
		const Shapes::Batch& batch = shapes.batches[i];
		ClipScope clip(*manager);
		if (!clip.Set(batch.clip.Moved(moved))) { continue; }
		sdl::DrawTriangles(batch.image ? batch.image : sdl::RmlFonts().WhitePixel().image, shapes.TrianglesOf(i), moved.x, moved.y);
	}
}

// ---------------------------------------------------------------------------
// Layer
// ---------------------------------------------------------------------------
namespace {

const char* TagOf(Layer::Kind kind) { return kind == Layer::Kind::Part ? "part" : kind == Layer::Kind::Canvas ? "canvas" : kind == Layer::Kind::Input ? "input" : "textarea"; }

} // namespace

void Layer::Start(Rml::Element* parent, Vec2 origin, int frame) {
	if (parent_ != parent) { Forget(); }
	parent_ = parent;
	origin_ = origin;
	frame_ = frame;
	at_ = 0;
}

void Layer::Forget() {
	parent_ = nullptr;
	entries_.clear();
	order_.clear();
	at_ = 0;
}

void Layer::Remove(std::size_t index) {
	const auto found = entries_.find(order_[index]);
	parent_->RemoveChild(found->second.element);
	entries_.erase(found);
	order_.erase(order_.begin() + (std::ptrdiff_t)index);
}

Rml::Element* Layer::Place(Id key, Kind kind, const Rml::XMLAttributes& attributes) {
	created_ = false;
	auto found = entries_.find(key);
	while (found != entries_.end() && (found->second.frame == frame_ || found->second.kind != kind)) { // 同じ鍵を 2 回使ったら、別の鍵にする
		key = key * 16777619u + 0x9E3779B9u;
		found = entries_.find(key);
	}
	if (found == entries_.end()) {
		Rml::ElementPtr element = Rml::Factory::InstanceElement(parent_, TagOf(kind), TagOf(kind), attributes);
		Entry entry;
		entry.element = element.get();
		entry.kind = kind;
		if (at_ < order_.size()) { parent_->InsertBefore(std::move(element), entries_.at(order_[at_]).element); }
		else { parent_->AppendChild(std::move(element), false); }
		order_.insert(order_.begin() + (std::ptrdiff_t)at_, key);
		found = entries_.emplace(key, entry).first;
		created_ = true;
	}
	else if (order_[at_] != key) {
		const auto at = (std::size_t)(std::find(order_.begin() + (std::ptrdiff_t)at_, order_.end(), key) - order_.begin());
		// 間にあるものは、ふつうはもう書かれないもの (消えた部品・送って見えなくなった行) なので捨てる。
		// 文字入力欄がある間は、欄を壊さないように、この要素のほうを前に持ってくる
		const bool keep = std::any_of(order_.begin() + (std::ptrdiff_t)at_, order_.begin() + (std::ptrdiff_t)at, [&](Id id) {
			const Kind between = entries_.at(id).kind;
			return between == Kind::Input || between == Kind::Area;
		});
		if (keep) {
			Rml::ElementPtr element = parent_->RemoveChild(found->second.element);
			parent_->InsertBefore(std::move(element), entries_.at(order_[at_]).element);
			order_.erase(order_.begin() + (std::ptrdiff_t)at);
			order_.insert(order_.begin() + (std::ptrdiff_t)at_, key);
		}
		else {
			for (std::size_t i = at; i-- > at_;) { Remove(i); }
			found = entries_.find(key);
		}
	}
	found->second.frame = frame_;
	++at_;
	return found->second.element;
}

PartElement& Layer::Part(Id key, std::string_view look, const Rect& rect) {
	auto& element = static_cast<PartElement&>(*Place(key, Kind::Part, {}));
	element.SetLook(look);
	element.SetPlace(rect.Moved({ -origin_.x, -origin_.y }));
	element.Reset(rect.min);
	return element;
}

CanvasElement& Layer::Canvas(Id key) {
	auto& element = static_cast<CanvasElement&>(*Place(key, Kind::Canvas, {}));
	element.SetOffset({ 0, 0 }, parent_);
	element.shapes.Clear();
	element.origin = origin_;
	return element;
}

Rml::Element& Layer::Field(Id key, bool multiline, const Rect& rect) {
	Rml::XMLAttributes attributes;
	if (!multiline) { attributes["type"] = "text"; }
	Rml::Element& element = *Place(key, multiline ? Kind::Area : Kind::Input, attributes);
	element.SetOffset({ rect.min.x - origin_.x, rect.min.y - origin_.y }, parent_);
	return element;
}

void Layer::Finish() {
	if (parent_ == nullptr) { return; }
	while (order_.size() > at_) { Remove(order_.size() - 1); }
}

} // namespace tmg::gui
