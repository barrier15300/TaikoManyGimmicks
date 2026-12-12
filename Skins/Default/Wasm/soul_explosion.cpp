// 叩いた音符が魂に着いたときにはじける (Elements/soul_explosion.lua の C++ (WebAssembly) 版。ビルドすると Elements/soul_explosion.wasm)
// (flying_notes の後に並べる)
// 飛んでいるものは flying_notes と同じ入れ物 (同じ上限 (スキンの設定 hit_note_limit) で、いっぱいなら一番古いものを上書き) で持ち、
// 上書きされずに飛び終えた (魂に着いた) ものだけをはじけさせる
#include "hits.h"
#include "layout.h"
#include "tmg_skin.h"

namespace {

constexpr double kFrame = 0.02; // 1 コマの秒

struct Burst {
	int row; // 0 が小さい音符、1 が大きい音符 (大音符・大連打・割れた風船)
};

void arrive(double start, const Burst& burst);
Hits<Burst, kFrame * 10> bursts;               // はじけているもの (着いた時刻から)
Hits<Burst, layout::kFlight, arrive> flights; // 飛んでいるもの (飛び終えたら arrive で、着いた時刻から bursts へ)
void arrive(double start, const Burst& burst) { bursts.add(burst, 0, start + layout::kFlight); }
tmg::Image explosion;

} // namespace

TMG_EXPORT_LOAD() { explosion = tmg::load_image("Image/Playing/explosion_soul.png", 10, 2); }

TMG_EXPORT_START() {
	flights.clear();
	bursts.clear();
}

TMG_EXPORT_HIT(judge, type, score, time) {
	if (judge == tmg::Bad) { return; }
	static const tmg::Setting limit("hit_note_limit"); // (設定が無いスキンなら、上限は持てるだけ)
	const bool big = type == '3' || type == '4' || type == '6';
	flights.add({ big ? 1 : 0 }, (int)limit.number(kMaxHits));
}

TMG_EXPORT_DRAW() {
	flights.expire(); // (着いたものを、はじけるものへ)
	const int columns = explosion.frames() / 2;
	bursts.each([&](const Burst& burst, double t) {
		const int frame = (int)std::floor(t / kFrame);
		if (frame < columns) { explosion.draw(layout::kSoulX, layout::kSoulY, burst.row * columns + frame); }
	});
}
