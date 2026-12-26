#include "EditorUi/CurveWindow.h"

#if TMG_EDITOR

#include "Chart/TmgChartParser.h"
#include "EditorUi/ChartEditorDraw.h"
#include "EditorUi/ChartEditorUi.h"
#include "Gui/Gui.h"
#include "Util/Localization.h"

namespace tmg {

namespace {

constexpr double kSnap = 0.05;       // 刻み
constexpr double kFine = 0.001;      // 刻みにそろえないときの細かさ
constexpr double kMinValue = -2, kMaxValue = 3; // 動かせる値の範囲 (数の欄には、外の値も書ける)
constexpr double kMargin = 0.3;      // 図の上下に空ける、値の幅
constexpr float kReach = 10;         // つまめる距離 (px)
constexpr size_t kMaxUndo = 100;
constexpr double kBallSeconds = 1.5, kBallRest = 0.5; // 動きの見本 (端から端までと、止まっている秒数)

constexpr ColorA kCurveColor = Rgba(120, 220, 220);
constexpr ColorA kModeColor = Rgba(255, 210, 90, 170);
constexpr ColorA kHandleColor = Rgba(255, 150, 190);
constexpr ColorA kAnchorColor = Rgba(245, 245, 245);

// 初めからある曲線に近い形 (In の向き)。直線・Quad・Cubic は同じ形
class Preset {
public:
	const char* name;
	BezierCurve::Point first, second; // 曲げる点
};
constexpr Preset kPresets[] = {
	{ "Linear", { 1.0 / 3, 1.0 / 3 }, { 2.0 / 3, 2.0 / 3 } },
	{ "Sine", { 1.0 / 3, 0 }, { 2.0 / 3, 0.4764 } },
	{ "Quad", { 1.0 / 3, 0 }, { 2.0 / 3, 1.0 / 3 } },
	{ "Cubic", { 1.0 / 3, 0 }, { 2.0 / 3, 0 } },
	{ "Quart", { 0.5, 0 }, { 0.75, 0 } },
	{ "Quint", { 0.64, 0 }, { 0.78, 0 } },
	{ "Expo", { 0.7, 0 }, { 0.84, 0 } },
	{ "Circ", { 0.5523, 0 }, { 1, 0.4477 } },
	{ "Back", { 0.36, 0 }, { 0.66, -0.56 } },
};

BezierCurve::Point Mix(const BezierCurve::Point& a, const BezierCurve::Point& b, double t) { return { a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t }; }

double Rounded(double value, double step) { return std::round(value / step) * step; }

} // namespace

void CurveWindow::Open(const CurveCommand* curve) {
	open = true;
	if (curve == nullptr || !curve->readable) { return; }
	Set(curve->name, curve->between);
}

void CurveWindow::Set(const std::string& name, std::vector<Point> between) {
	name_ = name;
	undo_.clear();
	points_.assign(1, { 0, 0 });
	points_.insert(points_.end(), between.begin(), between.end());
	points_.push_back({ 1, 1 });
	Changed();
}

void CurveWindow::Remember() {
	if (!undo_.empty() && undo_.back() == points_) { return; }
	undo_.push_back(points_);
	if (undo_.size() > kMaxUndo) { undo_.erase(undo_.begin()); }
}

void CurveWindow::Changed() {
	curve_ = BezierCurve::Check(Between()) == BezierCurve::Problem::None ? std::make_shared<const BezierCurve>(name_, Between()) : nullptr;
	if (dragging_ >= 0) { return; }
	low_ = 0;
	high_ = 1;
	for (const Point& point : points_) {
		low_ = (std::min)(low_, point.y);
		high_ = (std::max)(high_, point.y);
	}
}

bool CurveWindow::Smooth(size_t anchor) const {
	if (anchor == 0 || anchor + 1 >= points_.size()) { return false; }
	const Point& at = points_[anchor];
	const double ax = at.x - points_[anchor - 1].x, ay = at.y - points_[anchor - 1].y;
	const double bx = points_[anchor + 1].x - at.x, by = points_[anchor + 1].y - at.y;
	const double lengths = std::hypot(ax, ay) * std::hypot(bx, by);
	return lengths > 1e-9 && std::abs(ax * by - ay * bx) < lengths * 0.02 && ax * bx + ay * by > 0;
}

void CurveWindow::MovePoint(size_t index, Point to, bool pair) {
	if (index == 0 || index + 1 >= points_.size()) { return; } // (始めと終わりは動かない)
	if (IsAnchor(index)) {
		to.x = std::clamp(to.x, points_[index - 3].x, points_[index + 3].x);
		const double dx = to.x - points_[index].x, dy = to.y - points_[index].y;
		points_[index] = to;
		for (const size_t handle : { index - 1, index + 1 }) {
			points_[handle].x += dx;
			points_[handle].y += dy;
		}
		// (曲げる点は、両側の通る点の間に)
		for (const size_t from : { index - 3, index }) {
			for (const size_t handle : { from + 1, from + 2 }) { points_[handle].x = std::clamp(points_[handle].x, points_[from].x, points_[from + 3].x); }
		}
		Changed();
		return;
	}
	const size_t from = index / 3 * 3;
	to.x = std::clamp(to.x, points_[from].x, points_[from + 3].x);
	points_[index] = to;
	// 通る点の反対側の曲げる点を、長さを変えずに、まっすぐになる向きへ
	const bool after = index % 3 == 1; // (通る点の後ろの曲げる点)
	const size_t anchor = after ? from : from + 3;
	if (pair && anchor > 0 && anchor + 1 < points_.size()) {
		const size_t other = after ? anchor - 1 : anchor + 1;
		const Point& at = points_[anchor];
		const double dx = at.x - to.x, dy = at.y - to.y;
		const double length = std::hypot(dx, dy), own = std::hypot(points_[other].x - at.x, points_[other].y - at.y);
		if (length > 1e-9) {
			double scale = own / length;
			// (隣の通る点を越えるなら、そこまで縮める)
			const double room = std::abs(points_[after ? anchor - 3 : anchor + 3].x - at.x);
			if (std::abs(dx) * scale > room) { scale = room / std::abs(dx); }
			points_[other] = { at.x + dx * scale, at.y + dy * scale };
		}
	}
	Changed();
}

void CurveWindow::AddAnchor(double x) {
	if (!curve_ || !(x > 0) || !(x < 1)) { return; }
	size_t k = 0;
	while (k + 3 < points_.size() - 1 && x >= points_[k + 3].x) { k += 3; }
	// x になる t を探して、そこで 2 つに分ける (ド・カステリョの方法。形は変わらない)
	double low = 0, high = 1;
	const auto split = [&](double t) {
		const Point a = Mix(points_[k], points_[k + 1], t), b = Mix(points_[k + 1], points_[k + 2], t), c = Mix(points_[k + 2], points_[k + 3], t);
		const Point d = Mix(a, b, t), e = Mix(b, c, t);
		return std::array{ a, d, Mix(d, e, t), e, c };
	};
	for (int i = 0; i < 60; ++i) {
		const double t = (low + high) / 2;
		(split(t)[2].x < x ? low : high) = t;
	}
	Remember();
	const auto parts = split((low + high) / 2);
	points_.erase(points_.begin() + (std::ptrdiff_t)k + 1, points_.begin() + (std::ptrdiff_t)k + 3);
	points_.insert(points_.begin() + (std::ptrdiff_t)k + 1, parts.begin(), parts.end());
	Changed();
}

void CurveWindow::RemoveAnchor(size_t index) {
	if (!IsAnchor(index) || index == 0 || index + 1 >= points_.size()) { return; }
	Remember();
	points_.erase(points_.begin() + (std::ptrdiff_t)index - 1, points_.begin() + (std::ptrdiff_t)index + 2);
	Changed();
}

void CurveWindow::StraightenHandle(size_t index) {
	if (IsAnchor(index)) { return; }
	Remember();
	const size_t from = index / 3 * 3;
	points_[index] = Mix(points_[from], points_[from + 3], (double)(index - from) / 3);
	Changed();
}

void CurveWindow::DrawCanvas(gui::Gui& ui, const Localization& lang, Vec2 size) {
	const Vec2 p0 = ui.CursorPos(), p1 = p0 + size;
	ui.InvisibleButton("##curveCanvas", size, gui::ButtonLeft | gui::ButtonRight);
	const bool hovered = ui.IsItemHovered(), active = ui.IsItemActive(), activated = ui.IsItemActivated();
	constexpr float kSide = 16;
	const double low = low_ - kMargin, high = high_ + kMargin;
	const auto place = [&](const Point& point) {
		return Vec2(p0.x + kSide + (float)(point.x * (size.x - kSide * 2)), p1.y - (float)((point.y - low) / (high - low) * size.y));
	};
	const auto pointAt = [&](Vec2 at) { return Point{ (at.x - p0.x - kSide) / (size.x - kSide * 2), low + (p1.y - at.y) / size.y * (high - low) }; };
	gui::DrawList& draw = ui.Draw();
	draw.PushClip(p0, p1);
	draw.Fill(p0, p1, EditorDraw::Background);
	for (int i = 0; i <= 10; ++i) { // マス目 (0.1 ごと)
		const double at = i / 10.0;
		draw.Line(place({ at, 0 }), place({ at, 1 }), Rgba(255, 255, 255, i % 5 == 0 ? 40 : 16));
		draw.Line(place({ 0, at }), place({ 1, at }), Rgba(255, 255, 255, i % 5 == 0 ? 40 : 16));
	}
	draw.Frame(place({ 0, 1 }), place({ 1, 0 }), Rgba(255, 255, 255, 110));

	// 曲線 (選んだ進み方にしたものも)
	std::vector<Vec2> line;
	if (curve_ && mode_ != (int)EaseMode::In) {
		const GradationEase ease{ (EaseMode)mode_, EaseCurve::Linear, curve_ };
		for (int i = 0; i <= 300; ++i) { line.push_back(place({ i / 300.0, ease.Rate(i / 300.0) })); }
		draw.Polyline(line, kModeColor, 1.5f);
		line.clear();
	}
	for (size_t k = 0; k + 3 < points_.size(); k += 3) {
		for (int i = k == 0 ? 0 : 1; i <= 48; ++i) {
			const double t = i / 48.0;
			const Point a = Mix(points_[k], points_[k + 1], t), b = Mix(points_[k + 1], points_[k + 2], t), c = Mix(points_[k + 2], points_[k + 3], t);
			line.push_back(place(Mix(Mix(a, b, t), Mix(b, c, t), t)));
		}
	}
	draw.Polyline(line, kCurveColor, 2.5f);
	for (size_t i = 0; i < points_.size(); ++i) {
		if (IsAnchor(i)) { continue; }
		draw.Line(place(points_[i]), place(points_[i % 3 == 1 ? i - 1 : i + 1]), (kHandleColor & 0x00FFFFFF) | 0x90000000);
	}

	// つまむもの (曲げる点を先に: 通る点と重なっていても、つまめるように)
	const Vec2 mouse = ui.Io().mouse;
	int under = -1;
	float nearest = kReach;
	for (const bool anchors : { false, true }) {
		for (size_t i = 1; i + 1 < points_.size(); ++i) {
			if (IsAnchor(i) != anchors) { continue; }
			const Vec2 at = place(points_[i]);
			const float distance = std::hypot(at.x - mouse.x, at.y - mouse.y);
			if (distance < nearest) {
				nearest = distance;
				under = (int)i;
			}
		}
	}
	const int shown = dragging_ >= 0 ? dragging_ : hovered ? under : -1;
	for (size_t i = 0; i < points_.size(); ++i) {
		const Vec2 at = place(points_[i]);
		const float grow = shown == (int)i ? 2.0f : 0.0f;
		if (IsAnchor(i)) {
			const float half = (i == 0 || i + 1 == points_.size() ? 3.0f : 5.0f) + grow;
			draw.Fill(at - Vec2(half, half), at + Vec2(half, half), kAnchorColor);
		}
		else { draw.Disc(at, 5 + grow, kHandleColor); }
	}
	draw.PopClip();

	// 動かす
	if (activated && ui.IsMouseClicked(gui::MouseLeft) && under >= 0) {
		Remember();
		dragging_ = under;
		const size_t at = (size_t)under;
		pairDrag_ = !IsAnchor(at) && Smooth(at % 3 == 1 ? at - 1 : at + 1);
	}
	if (dragging_ >= 0 && active && ui.IsMouseDragging(gui::MouseLeft, 2)) {
		const double step = snap_ != ui.Io().ctrl ? kSnap : kFine;
		Point to = pointAt(mouse);
		to = { Rounded(to.x, step), std::clamp(Rounded(to.y, step), kMinValue, kMaxValue) };
		if (points_[(size_t)dragging_] != to) { MovePoint((size_t)dragging_, to, pairDrag_ && !ui.Io().alt); }
	}
	if (dragging_ >= 0 && !active) {
		dragging_ = -1;
		if (!undo_.empty() && undo_.back() == points_) { undo_.pop_back(); } // (押しただけ)
		Changed();
	}
	if (shown >= 0) { ui.SetCursor(gui::Cursor::Hand); }
	if (hovered && under < 0 && ui.IsMouseDoubleClicked(gui::MouseLeft)) { AddAnchor(pointAt(mouse).x); }
	if (hovered && under >= 0 && ui.IsMouseReleased(gui::MouseRight) && ui.IsMouseStill(gui::MouseRight)) {
		if (IsAnchor((size_t)under)) { RemoveAnchor((size_t)under); }
		else { StraightenHandle((size_t)under); }
		return;
	}
	if (shown >= 0 && (size_t)shown < points_.size()) {
		const Point& point = points_[(size_t)shown];
		const std::string value = "(" + EditorUi::Short(point.x) + ", " + EditorUi::Short(point.y) + ")\n";
		ui.SetTooltip(value + (IsAnchor((size_t)shown) ? lang.Tr("通る点: ドラッグで動かす・右クリックで消す (Ctrl で刻みを切り替え)")
			: lang.Tr("曲げる点: ドラッグで動かす・右クリックでまっすぐに戻す (Ctrl で刻みを切り替え・Alt で反対側を動かさない)")));
	}
}

void CurveWindow::DrawBall(gui::Gui& ui, float width) const {
	const float height = ui.FontSize();
	const Vec2 p0 = ui.CursorPos();
	ui.Dummy(Vec2(width, height));
	gui::DrawList& draw = ui.Draw();
	constexpr float kSide = 16;
	const float y = p0.y + height / 2, x0 = p0.x + kSide, x1 = p0.x + width - kSide;
	draw.Line(Vec2(x0, y), Vec2(x1, y), Rgba(255, 255, 255, 60));
	if (!curve_) { return; }
	const double time = std::fmod(ui.Time(), kBallSeconds + kBallRest) / kBallSeconds;
	const double rate = GradationEase{ (EaseMode)mode_, EaseCurve::Linear, curve_ }.Rate((std::min)(time, 1.0));
	draw.Disc(Vec2(x0 + (float)rate * (x1 - x0), y), height * 0.35f, mode_ == (int)EaseMode::In ? kCurveColor : kModeColor);
}

void CurveWindow::DrawFields(gui::Gui& ui, const Localization& lang, const std::vector<CurveCommand>& written) {
	const std::string names[] = { lang.Tr("名前"), lang.Tr("書いてある曲線"), lang.Tr("形から始める"), lang.Tr("進み方を確かめる") };
	float column = 0; // (名前の列の幅。一番長い名前が収まるように)
	for (const std::string& name : names) { column = (std::max)(column, ui.TextWidth(name)); }
	column += ui.Style().itemSpacing.x * 2;
	const auto label = [&](const std::string& text) {
		ui.AlignText();
		ui.Text(text);
		ui.SameLine(column);
		ui.NextItemWidth(-FLT_MIN);
	};
	label(names[0]);
	ui.InputText("##curveName", &name_);
	ui.ItemTooltip(lang.Tr("英字か _ で始まる、英数字と _ の名前。譜面に同じ名前の曲線があれば、その行を書き換える"));
	label(names[1]);
	if (ui.BeginCombo("##curveWritten", lang.Tr("開く..."))) {
		for (const CurveCommand& curve : written) {
			ui.PushID(curve.line);
			ui.BeginDisabled(!curve.readable);
			if (ui.Selectable(lang.Format("{0} ({1} 行目)", curve.name, curve.line + 1), curve.name == name_)) { Set(curve.name, curve.between); }
			ui.EndDisabled();
			ui.PopID();
		}
		if (written.empty()) { ui.TextDisabled(lang.Tr("(まだありません)")); }
		ui.EndCombo();
	}
	label(names[2]);
	if (ui.BeginCombo("##curvePreset", lang.Tr("選ぶ..."))) {
		for (const Preset& preset : kPresets) {
			if (!ui.Selectable(preset.name)) { continue; }
			Remember();
			points_ = { { 0, 0 }, preset.first, preset.second, { 1, 1 } };
			Changed();
		}
		ui.EndCombo();
	}
	ui.ItemTooltip(lang.Tr("初めからある曲線に近い形にする (進み方が In のときの形)"));
	label(names[3]);
	ui.Combo("##curveMode", &mode_, Easing::ModeNames);
	ui.ItemTooltip(lang.Tr("この曲線を、命令の「進み方」にこれを書いて使ったときの動き (黄色の線と、下の玉)。曲線には書かれない"));
	ui.Checkbox(EditorUi::Label(lang.Tr("0.05 ごとにそろえる"), "curveSnap"), &snap_);
	const std::string undo = lang.Tr("1 つ戻す");
	ui.SameLineIfFits(ui.TextWidth(undo) + ui.Style().framePadding.x * 2);
	ui.BeginDisabled(undo_.empty());
	if (ui.Button(EditorUi::Label(undo, "curveUndo"))) {
		points_ = undo_.back();
		undo_.pop_back();
		Changed();
	}
	ui.EndDisabled();

	// 点の値
	if (!ui.BeginTable("##curvePoints", 3, gui::TableScroll | gui::TableLinesH, ui.Avail().y)) { return; }
	ui.TableColumn(lang.Tr("点"), gui::ColumnFixed, ui.FontSize() * 5);
	ui.TableColumn("X");
	ui.TableColumn("Y");
	ui.TableHeaders();
	for (size_t i = 1; i + 1 < points_.size(); ++i) {
		ui.PushID((int)i);
		ui.TableNextRow();
		ui.TableNextColumn();
		ui.AlignText();
		ui.TextColored(IsAnchor(i) ? kAnchorColor : kHandleColor, IsAnchor(i) ? lang.Tr("通る") : lang.Tr("曲げる"));
		Point value = points_[i];
		ui.TableNextColumn();
		ui.NextItemWidth(-FLT_MIN);
		bool changed = ui.InputDouble("##x", &value.x, 0, 0, "{:.6g}");
		ui.TableNextColumn();
		ui.NextItemWidth(-FLT_MIN);
		changed |= ui.InputDouble("##y", &value.y, 0, 0, "{:.6g}");
		ui.PopID();
		if (changed && value != points_[i] && std::isfinite(value.x) && std::isfinite(value.y)) {
			Remember();
			MovePoint(i, value, false);
		}
	}
	ui.EndTable();
}

CurveWindow::Action CurveWindow::Draw(gui::Gui& ui, const Localization& lang, const std::vector<CurveCommand>& written, const std::string& target, const std::string& reason) {
	if (!open) { return Action::None; }
	if (!curve_) { Changed(); }
	const float font = ui.FontSize();
	ui.NextWindowSize(Vec2(font * 48, font * 32), gui::When::First);
	if (!ui.Begin(lang.Tr("変化の曲線 (#CURVE)") + "###curveWindow", &open)) {
		ui.End();
		return Action::None;
	}
	Action action = Action::None;
	const Vec2 avail = ui.Avail();
	const float fields = (std::min)(font * 19, avail.x * 0.5f);
	const float footer = ui.LineStep() * 2 + ui.FrameStep();
	const Vec2 body((std::max)(avail.x - fields - ui.Style().itemSpacing.x, 60.0f), (std::max)(avail.y - footer, 80.0f));
	if (ui.BeginChild("##curveLeft", body)) {
		DrawCanvas(ui, lang, Vec2(ui.Avail().x, (std::max)(ui.Avail().y - ui.LineStep() - ui.Style().itemSpacing.y, 40.0f)));
		DrawBall(ui, ui.Avail().x);
	}
	ui.EndChild();
	ui.SameLine();
	if (ui.BeginChild("##curveRight", Vec2(ui.Avail().x, body.y))) { DrawFields(ui, lang, written); }
	ui.EndChild();

	std::string error;
	try { TmgChartParser::CheckCurveName(name_, lang); }
	catch (const FormulaError& problem) { error = problem.what(); }
	if (error.empty() && !curve_) { error = lang.Tr("曲線にできない点の並びです"); }
	const std::string command = CurveCommand::TextOf(name_, Between());
	ui.TextDisabled(ui.Fit(command, ui.Avail().x));
	ui.ItemTooltip(command);
	if (!error.empty()) { ui.TextColored(Rgba(255, 153, 102), ui.Fit(error, ui.Avail().x)); }
	else if (!reason.empty()) { ui.TextColored(Rgba(255, 217, 102), ui.Fit(reason, ui.Avail().x)); }
	else {
		const bool known = std::ranges::any_of(written, [&](const CurveCommand& curve) { return curve.name == name_; });
		ui.TextDisabled(ui.Fit(known ? lang.Format("{0} の「{1}」を書き換えます", target, name_) : lang.Format("{0} に「{1}」を足します", target, name_), ui.Avail().x));
	}
	ui.BeginDisabled(!error.empty() || !reason.empty());
	if (ui.StrongButton(EditorUi::Label(lang.Tr("譜面に書く"), "curveWrite"))) { action = Action::Write; }
	ui.EndDisabled();
	ui.SameLine();
	ui.BeginDisabled(!error.empty());
	if (ui.Button(EditorUi::Label(lang.Tr("命令をコピー"), "curveCopy"))) { action = Action::Copy; }
	ui.EndDisabled();
	ui.End();
	return action;
}

} // namespace tmg

#endif
