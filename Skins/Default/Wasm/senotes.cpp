// 音符の名前 (Elements/senotes.lua の C++ (WebAssembly) 版。ビルドすると Elements/senotes.wasm)
// レーンの下の帯に、音符の真下に「ドン」「ド」「コ」「カッ」…。名前は本体が決める。レーンの高さの中にある音符だけに出す
#include "tmg_skin.h"

namespace {

constexpr int kNames = 12; // コマの数 (0 ドン・1 ド・2 コ・3 カッ・4 カ・5 ドン(大)・6 カッ(大)・7 連打・8 連打(大)・9 連打の線・10 ふうせん・11 くす玉)
constexpr int kLine = 9;

tmg::Image strip, name;

} // namespace

TMG_EXPORT_LOAD() {
	strip = tmg::load_image("Image/Playing/senote_bg.png");
	name = tmg::load_image("Image/Playing/senote.png", kNames);
}

TMG_EXPORT_DRAW() {
	static const tmg::Value laneX("lane_x"), laneY("lane_y"), laneWidth("lane_width"), laneHeight("lane_height");
	const double lx = laneX.number(), ly = laneY.number(), lw = laneWidth.number(), lh = laneHeight.number();
	const double left = lx - lw / 2, right = lx + lw / 2, top = ly - lh / 2, bottom = ly + lh / 2;
	const double height = strip.height(), width = name.width();
	const double y = bottom + height / 2;
	strip.draw(lx, y);
	tmg::clip(std::floor(left), std::floor(bottom), std::ceil(right), std::ceil(bottom + height));
	// (レーンの中の音符だけを本体に選ばせる。名前の幅の分だけ左右に広く)
	const double margin = width / 2;
	for (const tmg::Note& note : tmg::notes(left - margin, top, right + margin, bottom)) {
		if (note.name < 0) { continue; }
		// 連打は、名前の後ろから終わりまで線を引く
		if (!std::isnan(note.end_x)) {
			const double from = note.x + (note.name == 8 ? 48 : 28);
			if (note.end_x > from) {
				tmg::DrawParams line;
				line.frame = kLine;
				line.anchor_x = 0;
				line.scale_x = (note.end_x - from) / width;
				name.draw(from, y, line);
			}
		}
		name.draw(note.x, y, note.name);
	}
	tmg::clip_reset();
}
