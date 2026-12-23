#include "Scenes/ConfigView.h"
#include "Ui/UiModel.h"

#include <RmlUi/Core.h>
#include <RmlUi/Core/Elements/ElementFormControlInput.h>

#include <algorithm>
#include <cmath>
#include <optional>

namespace tmg {

namespace {

// 縦に送る一覧
class Scroller {
public:
	Scroller() = default;
	explicit Scroller(Rml::Element* element) : element_(element) {}

	float Top() const { return element_->GetScrollTop(); }
	float Limit() const { return (std::max)(0.f, element_->GetScrollHeight() - element_->GetClientHeight()); }

	void Jump(float top) {
		goal_ = std::clamp(top, 0.f, Limit());
		element_->ScrollTo({ 0, goal_ }, Rml::ScrollBehavior::Instant);
	}
	void Glide(float top) {
		goal_ = std::clamp(top, 0.f, Limit());
		goalTime_ = Now();
		element_->ScrollTo({ 0, goal_ }, Rml::ScrollBehavior::Smooth);
	}
	// 今の送る先から distance だけ送る (続けて回したら、動いている途中でも足していく)
	void GlideBy(float distance) {
		const bool moving = Now() - goalTime_ < kGlideSeconds;
		Glide((moving ? goal_ : Top()) + distance);
	}
	// child の全体が見える所まで送る。margin: 端から空けておく幅
	void Reveal(Rml::Element& child, float margin, bool smooth) {
		const float top = child.GetAbsoluteOffset(Rml::BoxArea::Border).y - element_->GetAbsoluteOffset(Rml::BoxArea::Padding).y + Top();
		const float height = child.GetOffsetHeight(), view = element_->GetClientHeight();
		const float goal = std::clamp(std::clamp(Top(), top + height + margin - view, (std::max)(top - margin, top + height + margin - view)), 0.f, Limit());
		if (std::abs(goal - Top()) < 1) { return; }
		smooth ? Glide(goal) : Jump(goal);
	}
	// 全体が見えている最初と最後の子
	std::pair<int, int> Visible() const {
		const float from = element_->GetAbsoluteOffset(Rml::BoxArea::Padding).y - 1, to = from + element_->GetClientHeight() + 2;
		std::pair<int, int> range(-1, -1);
		for (int i = 0; i < element_->GetNumChildren(); ++i) {
			Rml::Element* child = element_->GetChild(i);
			const float top = child->GetAbsoluteOffset(Rml::BoxArea::Border).y;
			if (!child->IsVisible() || top < from || top + child->GetOffsetHeight() > to) { continue; }
			if (range.first < 0) { range.first = i; }
			range.second = i;
		}
		return range;
	}

private:
	static double Now() { return Rml::GetSystemInterface()->GetElapsedTime(); }
	static inline constexpr double kGlideSeconds = 0.25; // なめらかに送るのに掛かる時間より少し長く

	Rml::Element* element_ = nullptr;
	float goal_ = 0;
	double goalTime_ = -1;
};

} // namespace

class ConfigView::Impl {
public:
	void Bind(Rml::Context& context);
	void FindElements();
	void PlacePopup();
	void DrawEdges();
	// 選んでいる行 (設定の行か打面)
	Rml::Element* SelectedRow() const { return (model.pads.empty() ? rows : pads)->GetChild(model.cursor); }
	Rml::ElementFormControlInput* Field() const { return rmlui_dynamic_cast<Rml::ElementFormControlInput*>(rows->QuerySelector("input")); }
	float Dp(float dp) const { return dp * scale; }

	Model model; // (文書が指しているので、view より先に作り、後に壊す)
	std::unique_ptr<ui::UiView> view;
	Rml::DataModelHandle handle;
	float scale = 1;

	Rml::Element *list = nullptr, *rows = nullptr, *pads = nullptr, *popup = nullptr, *items = nullptr, *fadeTop = nullptr, *fadeBottom = nullptr;
	Scroller listScroll, itemScroll;
	Rml::Vector3f popupPlace{ -1, -1, -1 }; // プルダウンの左・上・幅 (画素)

	// 次に並べた後ですること
	std::optional<double> offset;
	bool keepRow = false, keepItem = false, keepItemSmooth = false;
	class NewText {
	public:
		std::string text;
		bool selectAll = false;
	};
	std::optional<NewText> newText;

private:
	template <class F>
	static void EachField(F&& field) {
		using M = Model;
		field("latin", &M::latin);
		field("heading", &M::heading);
		field("tabs", &M::tabs);
		field("page", &M::page);
		field("paging", &M::paging);
		field("title", &M::title);
		field("status", &M::status);
		field("status_shown", &M::statusShown);
		field("status_error", &M::statusError);
		field("guide", &M::guide);
		field("rows", &M::rows);
		field("pads", &M::pads);
		field("note", &M::note);
		field("cursor", &M::cursor);
		field("slot", &M::slot);
		field("reset_text", &M::resetText);
		field("detail_title", &M::detailTitle);
		field("detail_name", &M::detailName);
		field("description", &M::description);
		field("warning", &M::warning);
		field("facts", &M::facts);
		field("hints", &M::hints);
		field("list_open", &M::listOpen);
		field("items", &M::items);
		field("item_cursor", &M::itemCursor);
	}

public:
	void Update(Model&& next) {
		EachField([&](const char* name, auto member) {
			if (model.*member == next.*member) { return; }
			model.*member = std::move(next.*member);
			handle.DirtyVariable(name);
		});
	}
};

void ConfigView::Impl::Bind(Rml::Context& context) {
	Rml::DataModelConstructor data = context.CreateDataModel("config");
	if (!data) { return; }
	ui::RegisterList<std::vector<int>>(data);
	ui::RegisterList<std::vector<std::string>>(data);
	if (auto tab = data.RegisterStruct<Tab>()) {
		tab.RegisterMember("title", &Tab::title);
		tab.RegisterMember("divided", &Tab::divided);
	}
	if (auto row = data.RegisterStruct<Row>()) {
		row.RegisterMember("kind", &Row::kind);
		row.RegisterMember("label", &Row::label);
		row.RegisterMember("name", &Row::name);
		row.RegisterMember("value", &Row::value);
		row.RegisterMember("unit", &Row::unit);
		row.RegisterMember("presets", &Row::presets);
		row.RegisterMember("edit", &Row::edit);
		row.RegisterMember("on", &Row::on);
		row.RegisterMember("modified", &Row::modified);
		row.RegisterMember("blocked", &Row::blocked);
		row.RegisterMember("faint", &Row::faint);
		row.RegisterMember("conflict", &Row::conflict);
		row.RegisterMember("listed", &Row::listed);
		row.RegisterMember("opened", &Row::opened);
		row.RegisterMember("waiting", &Row::waiting);
	}
	if (auto cell = data.RegisterStruct<Cell>()) {
		cell.RegisterMember("text", &Cell::text);
		cell.RegisterMember("adder", &Cell::adder);
		cell.RegisterMember("waiting", &Cell::waiting);
		cell.RegisterMember("conflict", &Cell::conflict);
	}
	ui::RegisterList<std::vector<Cell>>(data);
	if (auto pad = data.RegisterStruct<Pad>()) {
		pad.RegisterMember("label", &Pad::label);
		pad.RegisterMember("don", &Pad::don);
		pad.RegisterMember("cells", &Pad::cells);
	}
	if (auto item = data.RegisterStruct<Item>()) {
		item.RegisterMember("mark", &Item::mark);
		item.RegisterMember("label", &Item::label);
		item.RegisterMember("note", &Item::note);
		item.RegisterMember("enabled", &Item::enabled);
		item.RegisterMember("chosen", &Item::chosen);
		item.RegisterMember("caption", &Item::caption);
	}
	if (auto fact = data.RegisterStruct<Fact>()) {
		fact.RegisterMember("name", &Fact::name);
		fact.RegisterMember("value", &Fact::value);
	}
	if (auto hint = data.RegisterStruct<Hint>()) {
		hint.RegisterMember("keys", &Hint::keys);
		hint.RegisterMember("text", &Hint::text);
	}
	ui::RegisterList<std::vector<Tab>>(data);
	ui::RegisterList<std::vector<Row>>(data);
	ui::RegisterList<std::vector<Pad>>(data);
	ui::RegisterList<std::vector<Item>>(data);
	ui::RegisterList<std::vector<Fact>>(data);
	ui::RegisterList<std::vector<Hint>>(data);
	EachField([&](const char* name, auto member) { data.Bind(name, &(model.*member)); });
	handle = data.GetModelHandle();
}

void ConfigView::Impl::FindElements() {
	Rml::ElementDocument& document = view->Document();
	list = document.GetElementById("list");
	rows = document.GetElementById("rows");
	pads = document.GetElementById("pads");
	popup = document.GetElementById("popup");
	items = document.GetElementById("items");
	fadeTop = document.GetElementById("fade-top");
	fadeBottom = document.GetElementById("fade-bottom");
	listScroll = Scroller(list);
	itemScroll = Scroller(items);
}

// プルダウンを、選んでいる行の値の下 (入らなければ上) に置く
void ConfigView::Impl::PlacePopup() {
	if (!model.listOpen) { return; }
	Rml::Element* anchor = nullptr;
	Rml::ElementList values;
	if (Rml::Element* row = SelectedRow()) { row->GetElementsByClassName(values, "value"); }
	for (Rml::Element* value : values) {
		if (value->IsVisible()) { anchor = value; }
	}
	if (anchor == nullptr) { return; }
	const Rml::Vector2f at = anchor->GetAbsoluteOffset(Rml::BoxArea::Border), size = anchor->GetBox().GetSize(Rml::BoxArea::Border);
	const Rml::Vector2i screen = view->Context().GetDimensions();
	const float gap = Dp(8), edge = Dp(8), height = popup->GetBox().GetSize(Rml::BoxArea::Border).y;
	const float width = (std::max)(size.x, Dp(500));
	const float below = at.y + size.y + gap, above = at.y - gap - height;
	const float y = below + height <= (float)screen.y - edge || above < edge ? (std::min)(below, (float)screen.y - edge - height) : above;
	const Rml::Vector3f place(std::round((std::max)(at.x + size.x - width, edge)), std::round((std::max)(y, edge)), std::round(width));
	if (place == popupPlace) { return; }
	popupPlace = place;
	popup->SetProperty(Rml::PropertyId::Left, Rml::Property(place.x, Rml::Unit::PX));
	popup->SetProperty(Rml::PropertyId::Top, Rml::Property(place.y, Rml::Unit::PX));
	popup->SetProperty(Rml::PropertyId::Width, Rml::Property(place.z, Rml::Unit::PX));
}

// 一覧の、まだ続きがある端をぼかす
void ConfigView::Impl::DrawEdges() {
	const float limit = listScroll.Limit(), top = listScroll.Top();
	auto set = [](Rml::Element* fade, float amount) {
		amount = std::clamp(amount, 0.f, 1.f);
		if (fade->GetProperty<float>("opacity") != amount) { fade->SetProperty(Rml::PropertyId::Opacity, Rml::Property(amount, Rml::Unit::NUMBER)); }
	};
	set(fadeTop, top / Dp(32));
	set(fadeBottom, (limit - top) / Dp(32));
	if (list->IsClassSet("fits") != (limit <= 0)) { list->SetClass("fits", limit <= 0); }
}

// ------------------------------------------------------------

ConfigView::ConfigView(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
ConfigView::~ConfigView() = default;

std::unique_ptr<ConfigView> ConfigView::Open() {
	auto impl = std::make_unique<Impl>();
	impl->view = ui::UiView::Open("config.rml", [&](Rml::Context& context) { impl->Bind(context); });
	if (!impl->view) { return nullptr; }
	impl->view->Context().SetDefaultScrollBehavior(Rml::ScrollBehavior::Smooth, 1.6f);
	impl->FindElements();
	return std::unique_ptr<ConfigView>(new ConfigView(std::move(impl)));
}

void ConfigView::SetScale(double scale) {
	impl_->scale = (float)scale;
	impl_->view->SetScale((float)scale);
}

void ConfigView::Show(Model model) { impl_->Update(std::move(model)); }

void ConfigView::Draw() {
	Impl& d = *impl_;
	d.view->Update(); // (並べる。ここから下は、並べた後の位置を使う)
	if (d.offset) { d.listScroll.Jump(d.Dp((float)*d.offset)); }
	if (d.keepRow) {
		if (Rml::Element* row = d.SelectedRow()) { d.listScroll.Reveal(*row, d.Dp(40), !d.offset); }
	}
	d.PlacePopup();
	if (d.keepItem) {
		if (Rml::Element* item = d.items->GetChild(d.model.itemCursor)) { d.itemScroll.Reveal(*item, 0, d.keepItemSmooth); }
	}
	if (Rml::ElementFormControlInput* field = d.newText ? d.Field() : nullptr) {
		field->SetValue(d.newText->text);
		field->Focus();
		const int length = (int)Rml::StringUtilities::LengthUTF8(d.newText->text);
		field->SetSelectionRange(d.newText->selectAll ? 0 : length, length);
		d.newText.reset();
	}
	d.offset.reset();
	d.keepRow = d.keepItem = false;
	d.DrawEdges();
	d.view->Draw();
}

void ConfigView::SetPointer(int x, int y, bool pressed) {
	ui::UiView::Pointer pointer;
	pointer.x = x;
	pointer.y = y;
	pointer.left = pressed;
	impl_->view->SetPointer(pointer);
}

ConfigView::Part ConfigView::PartAt(int x, int y) const {
	Part part;
	for (Rml::Element* e = impl_->view->Context().GetElementAtPoint({ (float)x, (float)y }); e != nullptr; e = e->GetParentNode()) {
		if (part.name.empty()) { part.name = e->GetAttribute<Rml::String>("part", ""); }
		if (part.sub < 0) { part.sub = e->GetAttribute<int>("sub", -1); }
		if (part.index < 0) { part.index = e->GetAttribute<int>("index", -1); }
	}
	return part;
}

double ConfigView::ListOffset() const { return impl_->offset ? *impl_->offset : (double)(impl_->listScroll.Top() / impl_->scale); }
void ConfigView::SetListOffset(double offset) { impl_->offset = offset; }

void ConfigView::Wheel(int notches) {
	if (impl_->model.listOpen) { impl_->itemScroll.GlideBy(-(float)notches * impl_->Dp(64)); }
	else { impl_->listScroll.GlideBy(-(float)notches * impl_->Dp(78)); }
}

void ConfigView::KeepRowVisible() { impl_->keepRow = true; }

void ConfigView::KeepItemVisible(bool smooth) {
	impl_->keepItem = true;
	impl_->keepItemSmooth = smooth;
}

std::pair<int, int> ConfigView::VisibleItems() const { return impl_->itemScroll.Visible(); }

void ConfigView::BeginText(std::string text, bool selectAll) { impl_->newText = Impl::NewText{ std::move(text), selectAll }; }

std::string ConfigView::Text() const {
	if (impl_->newText) { return impl_->newText->text; }
	const Rml::ElementFormControlInput* field = impl_->Field();
	return field != nullptr ? field->GetValue() : std::string();
}

bool ConfigView::InText(int x, int y) const {
	Rml::ElementFormControlInput* field = impl_->Field();
	return field != nullptr && field->IsPointWithinElement({ (float)x, (float)y });
}

ui::UiView::TextEnd ConfigView::TakeTextEnd() { return impl_->view->TakeTextEnd(); }

void ConfigView::EndText() {
	impl_->newText.reset();
	if (Rml::ElementFormControlInput* field = impl_->Field()) { field->Blur(); }
}

} // namespace tmg
