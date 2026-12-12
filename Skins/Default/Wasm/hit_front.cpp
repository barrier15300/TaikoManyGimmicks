// 叩いたとき、音符の手前に出るもの (手前の爆発と、判定文字。Elements/hit_front.lua の C++ (WebAssembly) 版。ビルドすると Elements/hit_front.wasm)
#include "hits.h"
#include "tmg_skin.h"

namespace {

constexpr double kFrame = 0.00833333333333333; // 爆発の 1 コマの秒
constexpr int kFrames = 30;

struct Hit {
	int row;  // 爆発の段 (爆発しないものは -1)
	int word; // 判定文字のコマ (0 良・1 可・2 不可)
};

Hits<Hit, 0.3> hits;
tmg::Image explosion, words;

} // namespace

TMG_EXPORT_LOAD() {
	explosion = tmg::load_image("Image/Playing/explosion_up.png", kFrames, 4);
	words = tmg::load_image("Image/Playing/judgestring.png", 1, 3);
}

TMG_EXPORT_START() { hits.clear(); }

TMG_EXPORT_HIT(judge, type, score, time) {
	if (judge == tmg::Good || judge == tmg::Ok || judge == tmg::Bad) { hits.add({ explosion_row(judge, type), judge }); }
}

TMG_EXPORT_DRAW() {
	static const tmg::Value judgeX("judge_x"), judgeY("judge_y");
	const double x = judgeX.number(), y = judgeY.number();
	hits.each([&](const Hit& hit, double t) {
		const int frame = (int)std::floor(t / kFrame);
		if (hit.row >= 0 && frame < kFrames) { explosion.draw(x, y, frame + kFrames * hit.row); }

		// 判定文字: 少し上から下りてくる → 止まる → 消える
		if (t <= 0.28) {
			const double up = t < 0.08 ? (1 - t / 0.08) * 17.5 : 0;
			tmg::DrawParams params;
			params.frame = hit.word;
			params.alpha = alpha_of(t <= 0.18 ? 255 : 255 * (1 - (t - 0.18) / 0.1));
			words.draw(x, y - 38 - up, params);
		}
	});
}
