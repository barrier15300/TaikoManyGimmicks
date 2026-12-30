#include "Scenes/ConfigView.h"
#include "Core/Clock.h"
#include "Ui/UiModel.h"
#include "Util/MathEx.h"
#include "Util/Spring.h"

#include <RmlUi/Core.h>
#include <RmlUi/Core/ElementScroll.h>
#include <RmlUi/Core/Elements/ElementFormControlInput.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <optional>

namespace tmg {

namespace {

// 縦に送る一覧。ホイールやキーで決めた所へ、なめらかに送る
class Scroller {
public:
	Scroller() = default;
	explicit Scroller(Rml::Element* element) : element_(element) {}

	float Top() const { return element_->GetScrollTop(); }
	float Goal() const { return (float)place_.Goal(); } // 送る先
	float Limit() const { return (std::max)(0.f, element_->GetScrollHeight() - element_->GetClientHeight()); }

	void Jump(float top) {
		place_.Jump(std::clamp(top, 0.f, Limit()));
		Put();
	}
	void Glide(float top) { place_.Follow(std::clamp(top, 0.f, Limit())); }
	// 送る先から、さらに distance だけ送る (続けて回したら、動いている途中でも足していく)
	void GlideBy(float distance) { Glide(Goal() + distance); }
	// child の全体が見える所まで送る。margin: 端から空けておく幅
	void Reveal(Rml::Element& child, float margin, bool smooth) {
		const float top = child.GetAbsoluteOffset(Rml::BoxArea::Border).y - element_->GetAbsoluteOffset(Rml::BoxArea::Padding).y + Top();
		const float height = child.GetOffsetHeight(), view = element_->GetClientHeight();
		const float goal = std::clamp(Goal(), top + height + margin - view, (std::max)(top - margin, top + height + margin - view));
		smooth ? Glide(goal) : Jump(goal);
	}
	// 全体が見えている、entries の最初と最後の子
	std::pair<int, int> Visible(const Rml::Element& entries) const {
		const float from = element_->GetAbsoluteOffset(Rml::BoxArea::Padding).y - 1, to = from + element_->GetClientHeight() + 2;
		std::pair<int, int> range(-1, -1);
		for (int i = 0; i < entries.GetNumChildren(); ++i) {
			Rml::Element* child = entries.GetChild(i);
			const float top = child->GetAbsoluteOffset(Rml::BoxArea::Border).y;
			if (!child->IsVisible() || top < from || top + child->GetOffsetHeight() > to) { continue; }
			if (range.first < 0) { range.first = i; }
			range.second = i;
		}
		return range;
	}

	// 時間を進める (並べた後、描く前に)
	void Step(double seconds) {
		if (const float top = Top(); top != put_) {
			// (RmlUi が動かした: つまみを引いているなら、そのまま付いていく。つまみの上下を押したのなら、そこへなめらかに送る)
			if (Dragging()) { place_.Jump(top); }
			else { place_.Follow(top); }
		}
		place_.Follow(std::clamp(Goal(), 0.f, Limit())); // (中身が短くなった)
		place_.Step(seconds);
		Put();
	}

private:
	static inline constexpr double kSeconds = 0.26;

	void Put() {
		element_->SetScrollTop((float)place_.Value());
		put_ = Top();
	}
	bool Dragging() const {
		const Rml::Element* bar = element_->GetElementScroll()->GetScrollbar(Rml::ElementScroll::VERTICAL);
		for (int i = 0; bar != nullptr && i < bar->GetNumChildren(true); ++i) {
			if (const Rml::Element* part = bar->GetChild(i); part->GetTagName() == "sliderbar") { return part->IsPseudoClassSet("active"); }
		}
		return false;
	}

	Rml::Element* element_ = nullptr;
	Spring place_{ kSeconds };
	float put_ = 0; // 最後に置いた位置 (画素に丸めたもの)
};

// 選んでいるものに重ねる印 (文書の .marker)。選ぶものが変わったら、前のものの所からなめらかに動かす
class Marker {
public:
	Marker() = default;
	explicit Marker(Rml::Element* element) : element_(element) {}

	// 次は動かさずに、すぐその所に出す (一覧の中身が入れ替わった)
	void Reset() { key_ = -1; }
	// target に重ねる (無ければ消す)。key: 選んでいるものの番号 (変わったら動かす。同じなら、並べ直しで動いただけなのですぐ付いていく)
	void Place(Rml::Element* target, int key, double seconds) {
		if (element_->IsClassSet("shown") != (target != nullptr)) { element_->SetClass("shown", target != nullptr); }
		if (target == nullptr) {
			Reset();
			return;
		}
		const Rml::Vector2f at = target->GetAbsoluteOffset(Rml::BoxArea::Border) - element_->GetParentNode()->GetAbsoluteOffset(Rml::BoxArea::Padding);
		const Rml::Vector2f size = target->GetBox().GetSize(Rml::BoxArea::Border);
		const bool glide = key_ >= 0 && key != key_;
		key_ = key;
		const float goals[] = { at.x, at.y, size.x, size.y };
		for (size_t i = 0; i < edges_.size(); ++i) {
			Edge& edge = edges_[i];
			if (glide) { edge.place.Follow(goals[i]); }
			else if (edge.place.Goal() != goals[i]) { edge.place.Jump(goals[i]); }
			edge.place.Step(seconds);
			const float put = std::round((float)edge.place.Value());
			if (put == edge.put) { continue; }
			edge.put = put;
			element_->SetProperty(edge.property, Rml::Property(put, Rml::Unit::PX));
		}
	}

private:
	static inline constexpr double kSeconds = 0.2;
	class Edge {
	public:
		Rml::PropertyId property;
		Spring place{ kSeconds };
		float put = -1;
	};
	Rml::Element* element_ = nullptr;
	int key_ = -1;
	std::array<Edge, 4> edges_{ { { Rml::PropertyId::Left }, { Rml::PropertyId::Top }, { Rml::PropertyId::Width }, { Rml::PropertyId::Height } } };
};

// 出てくるときの動き: 少し離れた所に薄く出て、減速しながら元の所に収まる
class Entrance {
public:
	explicit Entrance(double seconds) : seconds_(seconds) {}
	void Start(double now) { start_ = now; }
	// 元の所からの離れ具合 (1 → 0。出終わっていれば 0)
	float Rest(double now) const { return (float)(1 - Easing::Rate(std::clamp((now - start_) / seconds_, 0.0, 1.0), EaseMode::Out, EaseCurve::Quart)); }

private:
	double seconds_;
	double start_ = -1000;
};

void SetOpacity(Rml::Element& element, float opacity) {
	if (element.GetProperty<float>("opacity") != opacity) { element.SetProperty(Rml::PropertyId::Opacity, Rml::Property(opacity, Rml::Unit::NUMBER)); }
}

} // namespace

class ConfigView::Impl {
public:
	void Bind(Rml::Context& context);
	void FindElements();
	void PlacePopup(double now);
	void PlaceMarkers(double seconds);
	void TurnPage(double now);
	void DrawEdges();
	// 選んでいる行 (設定の行か打面)
	Rml::Element* SelectedRow() const { return (model.pads.empty() ? rows : pads)->GetChild(model.cursor); }
	Rml::ElementFormControlInput* Field() const { return rmlui_dynamic_cast<Rml::ElementFormControlInput*>(rows->QuerySelector("input")); }
	float Dp(float dp) const { return dp * scale; }

	Model model; // (文書が指しているので、view より先に作り、後に壊す)
	std::unique_ptr<ui::UiView> view;
	Rml::DataModelHandle handle;
	float scale = 1;

	Rml::Element *title = nullptr, *tabs = nullptr, *list = nullptr, *sheet = nullptr, *rows = nullptr, *pads = nullptr;
	Rml::Element *popup = nullptr, *items = nullptr, *entries = nullptr, *fadeTop = nullptr, *fadeBottom = nullptr;
	Scroller listScroll, itemScroll;
	Marker tabMarker, rowMarker, cellMarker, itemMarker;
	Entrance pageEntrance{ 0.32 }, popupEntrance{ 0.2 };
	int pageTurn = 0;   // ページを変えた向き (後ろのページへなら 1、前のページへなら -1。描いたら 0)
	float pageFrom = 0; // 新しいページの中身が出てくる所 (dp。右が正)
	bool popupShown = false;
	Rml::Vector3f popupPlace{ -1, -1, -1 }; // プルダウンの左・上・幅 (画素)
	double drawn = 0; // 前に描いた時刻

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
		if (next.page != model.page) { pageTurn = next.page > model.page ? 1 : -1; }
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
	title = document.GetElementById("title");
	tabs = document.GetElementById("tabs");
	list = document.GetElementById("list");
	sheet = document.GetElementById("sheet");
	rows = document.GetElementById("rows");
	pads = document.GetElementById("pads");
	popup = document.GetElementById("popup");
	items = document.GetElementById("items");
	entries = document.GetElementById("entries");
	fadeTop = document.GetElementById("fade-top");
	fadeBottom = document.GetElementById("fade-bottom");
	listScroll = Scroller(list);
	itemScroll = Scroller(items);
	tabMarker = Marker(document.GetElementById("tab-marker"));
	rowMarker = Marker(document.GetElementById("row-marker"));
	cellMarker = Marker(document.GetElementById("cell-marker"));
	itemMarker = Marker(document.GetElementById("item-marker"));
}

// プルダウンを、選んでいる行の値の下 (入らなければ上) に置く
void ConfigView::Impl::PlacePopup(double now) {
	if (model.listOpen != std::exchange(popupShown, model.listOpen)) {
		popupEntrance.Start(now);
		itemMarker.Reset();
	}
	if (!model.listOpen) { return; }
	const float rest = popupEntrance.Rest(now);
	SetOpacity(*popup, 1 - rest * rest);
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
	const bool under = below + height <= (float)screen.y - edge || above < edge;
	const float y = under ? (std::min)(below, (float)screen.y - edge - height) : above;
	// (値の方から出てくる)
	const float slide = (under ? -rest : rest) * Dp(14);
	const Rml::Vector3f place(std::round((std::max)(at.x + size.x - width, edge)), std::round((std::max)(y, edge) + slide), std::round(width));
	if (place == popupPlace) { return; }
	popupPlace = place;
	popup->SetProperty(Rml::PropertyId::Left, Rml::Property(place.x, Rml::Unit::PX));
	popup->SetProperty(Rml::PropertyId::Top, Rml::Property(place.y, Rml::Unit::PX));
	popup->SetProperty(Rml::PropertyId::Width, Rml::Property(place.z, Rml::Unit::PX));
}

// 選んでいるページ・行・キーの枠・プルダウンの行の印
void ConfigView::Impl::PlaceMarkers(double seconds) {
	tabMarker.Place(tabs->GetChild(model.page), model.page, seconds);
	rowMarker.Place(model.rows.empty() ? nullptr : rows->GetChild(model.cursor), model.cursor, seconds);
	Rml::ElementList cells;
	if (Rml::Element* pad = model.pads.empty() ? nullptr : pads->GetChild(model.cursor)) { pad->GetElementsByClassName(cells, "cell"); }
	constexpr int kPadKeys = 1000; // (打面が変わっても、キーの枠の番号と重ならないように)
	cellMarker.Place(model.slot < (int)cells.size() ? cells[(size_t)model.slot] : nullptr, model.cursor * kPadKeys + model.slot, seconds);
	if (!model.listOpen) { return; }
	const bool chosen = model.itemCursor < (int)model.items.size() && model.items[(size_t)model.itemCursor].enabled;
	itemMarker.Place(chosen ? entries->GetChild(model.itemCursor) : nullptr, model.itemCursor, seconds);
}

// ページを変えたら、新しい中身を横から出す (後ろのページへなら右から。背景の模様が動く向きと同じ)
void ConfigView::Impl::TurnPage(double now) {
	if (const int turn = std::exchange(pageTurn, 0); turn != 0) {
		pageFrom = turn * 56.f;
		pageEntrance.Start(now);
		rowMarker.Reset();
		cellMarker.Reset();
	}
	const float rest = pageEntrance.Rest(now), left = std::round(Dp(pageFrom) * rest);
	for (Rml::Element* part : { title, sheet }) {
		SetOpacity(*part, 1 - rest * rest * 0.8f); // (初めから少し見えるように: 何も無いコマがあると、瞬いて見える)
		if (part->GetProperty<float>("left") != left) { part->SetProperty(Rml::PropertyId::Left, Rml::Property(left, Rml::Unit::PX)); }
	}
}

// 一覧の、まだ続きがある端をぼかす
void ConfigView::Impl::DrawEdges() {
	const float limit = listScroll.Limit(), top = listScroll.Top();
	SetOpacity(*fadeTop, std::clamp(top / Dp(32), 0.f, 1.f));
	SetOpacity(*fadeBottom, std::clamp((limit - top) / Dp(32), 0.f, 1.f));
	if (list->IsClassSet("fits") != (limit <= 0)) { list->SetClass("fits", limit <= 0); }
}

// ------------------------------------------------------------

ConfigView::ConfigView(std::unique_ptr<Impl> impl) : impl_(std::move(impl)) {}
ConfigView::~ConfigView() = default;

std::unique_ptr<ConfigView> ConfigView::Open() {
	auto impl = std::make_unique<Impl>();
	impl->view = ui::UiView::Open("config.rml", [&](Rml::Context& context) { impl->Bind(context); });
	if (!impl->view) { return nullptr; }
	impl->view->Context().SetDefaultScrollBehavior(Rml::ScrollBehavior::Instant, 1); // (送る動きは Scroller が付ける。RmlUi のものは、ほぼ同じ速さで進んで急に止まる)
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
	const double now = Clock::NowSec(), seconds = std::clamp(now - std::exchange(d.drawn, now), 0.0, 0.1);
	Rml::ElementDocument& document = d.view->Document();
	if (d.pageTurn != 0) { document.SetClass("still", true); } // (同じ行の部品に別の設定が入るので、オン・オフのつまみなどが動いて見えないように)
	d.view->Update(); // (並べる。ここから下は、並べた後の位置を使う)
	document.SetClass("still", false);
	d.TurnPage(now);
	if (d.offset) { d.listScroll.Jump(d.Dp((float)*d.offset)); }
	if (d.keepRow) {
		if (Rml::Element* row = d.SelectedRow()) { d.listScroll.Reveal(*row, d.Dp(92), !d.offset); } // (次の行も見えるように。押し続けて送るときは、送りが少し遅れて付いてくる)
	}
	d.listScroll.Step(seconds);
	d.PlacePopup(now);
	if (d.keepItem) {
		if (Rml::Element* item = d.entries->GetChild(d.model.itemCursor)) { d.itemScroll.Reveal(*item, 0, d.keepItemSmooth); }
	}
	if (d.model.listOpen) { d.itemScroll.Step(seconds); }
	d.PlaceMarkers(seconds);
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

double ConfigView::ListOffset() const { return impl_->offset ? *impl_->offset : (double)(impl_->listScroll.Goal() / impl_->scale); }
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

std::pair<int, int> ConfigView::VisibleItems() const { return impl_->itemScroll.Visible(*impl_->entries); }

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
