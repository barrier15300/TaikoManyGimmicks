// 叩いたとき、音符の奥に出るもの (奥の爆発と、足した点。Elements/hit_back.lua の C++ (WebAssembly) 版。ビルドすると Elements/hit_back.wasm)
#include "hits.h"
#include "layout.h"
#include "tmg_skin.h"

namespace {

constexpr double kFrame = 0.02; // 爆発の 1 コマの秒
constexpr double kRise = 42.5;  // 足した点を、スコアからどれだけ上に出すか

struct Hit {
	int row;   // 爆発の段 (爆発しないものは -1)
	int score; // 足した点
};

Hits<Hit, 0.3> hits;
tmg::Image explosion, number;

// 足した点: 右から滑り込む → 止まる → スコアへ下りながら消える
void score(int value, double t, int color) {
	double x = 0, y = kRise, alpha = 255;
	if (t < 0.1) {
		x = 60 * (1 - tmg::ease(t / 0.1, tmg::Out, tmg::Back));
		alpha = 255 * tmg::ease(t / 0.1, tmg::Out, tmg::Quad);
	}
	else if (t >= 0.2) {
		y = kRise * (1 - tmg::ease((t - 0.2) / 0.1, tmg::In, tmg::Back));
		alpha = 255 * (1 - tmg::ease((t - 0.2) / 0.1, tmg::In, tmg::Quad));
	}
	if (color == 1) { tmg::add_color(0, 100 - 255, -255); }      // (白い数字を、赤 255・緑 100・青 0 に)
	else if (color == 2) { tmg::add_color(-255, 195 - 255, 0); } // (白い数字を、赤 0・緑 100・青 255 に)

	tmg::NumberParams params;
	params.step = number.width() * 0.8;
	params.alpha = alpha_of(alpha);
	number.number(value, layout::kScoreX + x, layout::kScoreY - y, params);
	tmg::add_color(0, 0, 0);
}

} // namespace

TMG_EXPORT_LOAD() {
	explosion = tmg::load_image("Image/Playing/explosion_down.png", 10, 4);
	number = tmg::load_image("Image/Playing/number_score.png", 10);
}

TMG_EXPORT_START() { hits.clear(); }

TMG_EXPORT_HIT(judge, type, score, time) {
	if (judge != tmg::Bad) { hits.add({ explosion_row(judge, type), score }); }
}

TMG_EXPORT_DRAW() {
	static const tmg::Value judgeX("judge_x"), judgeY("judge_y");
	const tmg::Setting setting("color");
	const int color = setting.is("1p") ? 1 : setting.is("2p") ? 2 : 0;
	hits.each([&](const Hit& hit, double t) {
		const int frame = (int)std::floor(t / kFrame);
		if (hit.row >= 0 && frame < 10) { explosion.draw(judgeX.number(), judgeY.number(), frame + 10 * hit.row); }
		score(hit.score, t, color);
	});
}
