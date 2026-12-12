// 叩いた音符が、魂へ弧を描いて飛んでいく (Elements/flying_notes.lua の C++ (WebAssembly) 版。ビルドすると Elements/flying_notes.wasm)
// (同時に飛ぶのは、スキンの設定 hit_note_limit (飛ばすノーツの数) まで: いっぱいなら一番古いものを上書きする (リングバッファ)。
// 飛ばしたくないときは、設定画面の「隠すスキンの要素」でこの要素を隠す)
#include "hits.h"
#include "layout.h"
#include "tmg_skin.h"
#include <numbers>

namespace {

constexpr double kBulge = 280; // 弧のふくらみ

struct Flight {
	int frame; // 音符の画像のコマ
};

Hits<Flight, layout::kFlight> flights;
tmg::Image note;

} // namespace

TMG_EXPORT_LOAD() {
	// (音符の画像。Elements/note.lua と同じ)
	note = tmg::load_image("Image/Playing/note.png", 15, 1, tmg::Value("note_width").number(), tmg::Value("note_height").number());
}

TMG_EXPORT_START() { flights.clear(); }

TMG_EXPORT_HIT(judge, type, score, time) {
	if (judge == tmg::Bad) { return; }
	// 音符の種類の番号が、そのままコマの番号 (大連打は頭のコマ)
	if (type < '0' || type > '9') { return; }
	static const tmg::Setting limit("hit_note_limit"); // (設定が無いスキンなら、上限は持てるだけ)
	flights.add({ type == '6' ? 8 : type - '0' }, (int)limit.number(kMaxHits));
}

TMG_EXPORT_DRAW() {
	static const tmg::Value judgeX("judge_x"), judgeY("judge_y");
	const double jx = judgeX.number(), jy = judgeY.number();
	// 判定枠から魂までの円弧 (中心は、2 点の真ん中から直角に kBulge だけ離れたところ)
	const double gx = layout::kSoulX - jx, gy = layout::kSoulY - jy;
	const double side = std::numbers::pi / 2 + std::atan2(gy, gx);
	const double cx = gx / 2 + kBulge * std::cos(side), cy = gy / 2 + kBulge * std::sin(side);
	const double radius = std::sqrt(cx * cx + cy * cy);
	const double from = std::atan2(cy, cx);
	double sweep = std::atan2(cy - gy, cx - gx) - from;
	if (sweep > std::numbers::pi) { sweep -= std::numbers::pi * 2; }
	if (sweep < -std::numbers::pi) { sweep += std::numbers::pi * 2; }

	flights.each([&](const Flight& flight, double t) {
		const double angle = from + sweep * (t / layout::kFlight);
		note.draw(jx + cx - radius * std::cos(angle), jy + cy - radius * std::sin(angle), flight.frame);
	});
}
