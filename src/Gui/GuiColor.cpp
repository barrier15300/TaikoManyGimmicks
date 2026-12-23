// 譜面エディターの画面の部品: 色の欄と、色の選び方 (四角: 鮮やかさと明るさ・縦の帯: 色相と濃さ・下: 数)。
// RGB は 1 (255) を超えてもよい (音符の色は、255 より大きいと、その色を足す)
#include "Gui/GuiInternal.h"

#include <algorithm>
#include <cmath>
#include <format>

namespace tmg::gui {

namespace {

constexpr float kGap = 6;     // 四角と帯の間
constexpr float kBar = 18;    // 帯の太さ
constexpr float kFieldGap = 2;
constexpr int kMaxColor = 511, kMaxAlpha = 255;
constexpr float kChecker = 6;

State::Hsv ToHsv(const float color[4]) {
	const float r = color[0], g = color[1], b = color[2], max = (std::max)({ r, g, b }), min = (std::min)({ r, g, b }), range = max - min;
	State::Hsv out;
	out.v = max;
	out.s = max > 0 ? range / max : 0;
	if (range > 1e-6f) {
		out.h = (max == r ? (g - b) / range : max == g ? 2 + (b - r) / range : 4 + (r - g) / range) / 6;
		if (out.h < 0) { out.h += 1; }
	}
	return out;
}

void FromHsv(const State::Hsv& hsv, float color[4]) {
	for (int i = 0; i < 3; ++i) {
		const float turn = std::fmod(hsv.h * 6 + (i == 0 ? 5.f : i == 1 ? 3.f : 1.f), 6.f);
		color[i] = hsv.v * (1 - hsv.s * std::clamp((std::min)(turn, 4 - turn), 0.f, 1.f));
	}
}

ColorA ToColor(const float color[4], float alpha) {
	auto byte = [](float v) { return (int)std::lround(std::clamp(v, 0.f, 1.f) * 255); };
	return Rgba(byte(color[0]), byte(color[1]), byte(color[2]), byte(alpha));
}

// 透けて見える所の、市松模様
void Checker(DrawList& draw, const Rect& rect) {
	draw.Fill(rect.min, rect.max, Rgba(90, 90, 90));
	int row = 0;
	for (float y = rect.min.y; y < rect.max.y; y += kChecker, ++row) {
		for (float x = rect.min.x + (row % 2 == 0 ? 0 : kChecker); x < rect.max.x; x += kChecker * 2) {
			draw.Fill({ x, y }, { (std::min)(x + kChecker, rect.max.x), (std::min)(y + kChecker, rect.max.y) }, Rgba(140, 140, 140));
		}
	}
}

} // namespace

// 左右に動かして変える数の欄 (動かさずに押すと、数を入力する)
bool State::DragNumber(Gui& gui, std::string_view label, int* value, int min, int max, std::string_view format) {
	const Id id = IdOf(label);
	const int before = *value;
	if (edit.id == id || focusField == id) {
		gui.InputInt(label, value, 0);
		*value = std::clamp(*value, min, max);
		return *value != before;
	}
	const float width = ItemWidth();
	const Vec2 at = window->layout.cursor;
	const Rect rect(at.x, at.y, at.x + width, at.y + FrameHeight());
	Advance(rect.Size(), metrics.framePadding.y);
	if (!Item(rect, id)) { return false; }
	bool over = false, held = false;
	const bool pressed = Press(rect, id, over, held);
	if (over || held) { cursor = Cursor::ResizeEW; }
	if (held) {
		if (active.frame == frame) { grab = (float)*value; }
		if (buttons[MouseLeft].moved >= 3) {
			grab = std::clamp(grab + io.mouseDelta.x * (io.shift ? 5.f : 1.f), (float)min, (float)max);
			*value = (int)std::lround(grab);
		}
	}
	else if (pressed && buttons[MouseLeft].moved < 3) { focusField = id; }
	if (*value != before) { MarkEdited(id); }
	const std::string text = std::vformat(format, std::make_format_args(*value));
	Part("field", rect, id, 0, Looks(over, held)).SetText(text, { rect.min.x + std::floor((width - TextWidth(text)) / 2), rect.min.y + metrics.framePadding.y });
	return *value != before;
}

// R・G・B・A の数を横に並べる
bool State::ColorNumbers(Gui& gui, float color[4], float width) {
	static constexpr std::array<const char*, 4> names{ "##r", "##g", "##b", "##a" }, formats{ "R {}", "G {}", "B {}", "A {}" };
	bool changed = false;
	float used = 0;
	for (std::size_t i = 0; i < 4; ++i) {
		const float to = std::floor((width + kFieldGap) * (float)(i + 1) / 4) - kFieldGap;
		int value = (int)std::lround(color[i] * 255);
		if (i > 0) { gui.SameLine(0, kFieldGap); }
		gui.NextItemWidth(to - used);
		if (DragNumber(gui, names[i], &value, 0, i == 3 ? kMaxAlpha : kMaxColor, formats[i])) {
			color[i] = (float)value / 255;
			changed = true;
		}
		used = to + kFieldGap;
	}
	return changed;
}

bool Gui::ColorEdit(std::string_view label, float color[4]) {
	State& s = *state_;
	const float width = s.ItemWidth(), box = s.FrameHeight();
	const Vec2 at = CursorPos();
	PushID(label);
	const Id id = s.window->ids.back(), popup = s.IdOf("##picker");
	bool changed = s.ColorNumbers(*this, color, width - box - kFieldGap);
	SameLine(0, kFieldGap);
	const Vec2 corner = CursorPos();
	const Rect swatch(corner, corner + Vec2(box, box));
	if (InvisibleButton("##swatch", { box, box })) { s.OpenPopupId(popup, swatch, true, false); }
	const bool over = IsItemHovered();
	const Rect inner = swatch.Grown(-1);
	const float middle = std::floor(inner.Center().x);
	DrawList& draw = Draw();
	Checker(draw, { middle, inner.min.y, inner.max.x, inner.max.y });
	draw.Fill(inner.min, { middle, inner.max.y }, ToColor(color, 1)); // (左: 濃さを除いた色・右: 透けた色)
	draw.Fill({ middle, inner.min.y }, inner.max, ToColor(color, color[3]));
	draw.Frame(swatch.min, swatch.max, over ? Rgba(200, 200, 200) : Rgba(63, 63, 70));
	if (s.BeginPopupId(popup, Window::Kind::Popup, "#picker", nullptr, WindowNoTitle | WindowAutoSize)) {
		NextItemWidth(s.baseSize * 15);
		changed = ColorPicker("##color", color) || changed;
		EndPopup();
	}
	PopID();
	s.Item({ at, { at.x + width, at.y + box } }, id);
	s.FieldLabel(label, s.last.rect);
	return changed;
}

bool Gui::ColorPicker(std::string_view label, float color[4]) {
	State& s = *state_;
	const float width = s.ItemWidth(), size = (std::max)(std::floor(width - (kBar + kGap) * 2), 32.f);
	PushID(label);
	const Id id = s.window->ids.back();
	// 灰色・黒では、色相 (と鮮やかさ) が RGB からは決まらないので、前のものを使う。動かしている間は、丸めた色からは求め直さない
	State::Hsv& hold = s.colorHold;
	const bool same = hold.id == id;
	if (!same || !hold.active) {
		State::Hsv now = ToHsv(color);
		if (same && now.v <= 0) { now.s = hold.s; }
		if (same && (now.v <= 0 || now.s <= 0)) { now.h = hold.h; }
		now.id = id;
		hold = now;
	}
	const Vec2 at = CursorPos(), mouse = s.io.mouse;
	bool changed = false, using_ = false;
	auto along = [&](float from) { return std::clamp((mouse.y - from) / (size - 1), 0.f, 1.f); };

	// 四角: 右ほど鮮やか・上ほど明るい
	InvisibleButton("##square", { size, size });
	if (IsItemActive()) {
		using_ = changed = true;
		hold.s = std::clamp((mouse.x - at.x) / (size - 1), 0.f, 1.f);
		hold.v = 1 - along(at.y);
	}
	SameLine(0, kGap);
	const Vec2 hueAt = CursorPos();
	InvisibleButton("##hue", { kBar, size });
	if (IsItemActive()) {
		using_ = changed = true;
		hold.h = (std::min)(along(hueAt.y), 0.9999f);
	}
	SameLine(0, kGap);
	const Vec2 alphaAt = CursorPos();
	if (changed) { FromHsv(hold, color); }
	InvisibleButton("##alpha", { kBar, size });
	if (IsItemActive()) {
		changed = true;
		color[3] = 1 - along(alphaAt.y);
	}
	hold.active = using_;

	DrawList& draw = Draw();
	constexpr ColorA black = Rgba(0, 0, 0), white = Rgba(255, 255, 255), clear = Rgba(0, 0, 0, 0), edge = Rgba(63, 63, 70);
	auto pure = [](float h) {
		float rgb[4]{};
		State::Hsv hsv;
		hsv.h = h;
		hsv.s = hsv.v = 1;
		FromHsv(hsv, rgb);
		return ToColor(rgb, 1);
	};
	const Vec2 to = at + Vec2(size, size);
	const ColorA hue = pure(hold.h);
	draw.Fill(at, to, white, hue, hue, white);
	draw.Fill(at, to, clear, clear, black, black);
	draw.Frame(at, to, edge);
	const Vec2 mark(at.x + hold.s * (size - 1), at.y + (1 - std::clamp(hold.v, 0.f, 1.f)) * (size - 1));
	draw.Circle(mark, 6, Rgba(0, 0, 0, 160), 3);
	draw.Circle(mark, 6, white, 1.5f);

	for (int i = 0; i < 6; ++i) {
		const float y1 = std::floor(hueAt.y + size * (float)i / 6), y2 = std::floor(hueAt.y + size * (float)(i + 1) / 6);
		const ColorA a = pure((float)i / 6), b = pure((float)(i + 1) / 6);
		draw.Fill({ hueAt.x, y1 }, { hueAt.x + kBar, y2 }, a, a, b, b);
	}
	Checker(draw, { alphaAt, alphaAt + Vec2(kBar, size) });
	const ColorA solid = ToColor(color, 1), none = solid & 0x00FFFFFFu;
	draw.Fill(alphaAt, alphaAt + Vec2(kBar, size), solid, solid, none, none);
	auto bar = [&](Vec2 from, float ratio) { // 帯の、今の所
		draw.Frame(from, from + Vec2(kBar, size), edge);
		const float y = std::round(from.y + ratio * (size - 1));
		draw.Fill({ from.x - 2, y - 2 }, { from.x + kBar + 2, y + 3 }, Rgba(0, 0, 0, 160));
		draw.Fill({ from.x - 1, y - 1 }, { from.x + kBar + 1, y + 2 }, white);
	};
	bar(hueAt, hold.h);
	bar(alphaAt, 1 - std::clamp(color[3], 0.f, 1.f));

	changed = s.ColorNumbers(*this, color, size + (kBar + kGap) * 2) || changed;
	PopID();
	return changed;
}

} // namespace tmg::gui
