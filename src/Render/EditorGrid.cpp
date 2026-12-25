#include "Render/EditorGrid.h"
#include "Render/PlayField.h"
#include "Util/MathEx.h"
#include "Util/NumberParse.h"

namespace tmg {

std::string EditorGrid::NumberLabel(double value) {
	if (!std::isfinite(value) || value == 0) { return NumberParse::ToString(value == 0 ? 0.0 : value); }
	const int exponent = (int)std::floor(std::log10(std::abs(value)));
	if (exponent < -4 || exponent >= 6) { return NumberParse::ToString(value); } // (%g なら指数表記になる大きさ。最短の表記で書く)
	std::string text = NumberParse::ToFixed(value, 5 - exponent); // 有効数字 6 桁
	if (text.find('.') != std::string::npos) {
		while (text.back() == '0') { text.pop_back(); }
		if (text.back() == '.') { text.pop_back(); }
	}
	return text;
}

void EditorGrid::Draw(const PlayField& field) const {
	// コマンド以外から値を書き換えられてもゼロ除算・描画ループの暴走を防ぐ。
	if (cgridbeatwidth < 1 || cgridbeatheight < 1 || cgridbeatwidth > 256 || cgridbeatheight > 256 ||
		pgridbeat < 1 || pgriddivvalue < 1 || pgridbeat > 256 || pgriddivvalue > 256 ||
		!std::isfinite(cgridratewidth) || !std::isfinite(cgridrateheight) || !std::isfinite(pgridrate) || !std::isfinite(pgridsita) ||
		cgridratewidth <= 0 || cgridrateheight <= 0 || pgridrate <= 0 || std::abs(pgridsita) < 0.000001 ||
		cgridbeatwidth / cgridratewidth > 1024 || cgridbeatheight / cgridrateheight > 1024 ||
		pgridbeat / pgridrate > 1024) { return; }
	const double unit = field.NoteDrawRate(); // 1 小節分の長さ
	if (unit <= 0) { return; }
	if (gridtype == 0) { DrawRectangular(unit, field.OriginX(), field.OriginY(), field.ChartScale()); }
	if (gridtype == 1) { DrawPolar(unit, field.OriginX(), field.OriginY()); }
}

void EditorGrid::DrawRectangular(double unit, double ox, double oy, double chartScale) const {
	constexpr double kReach = 2000; // 線の長さ (画面外まで)
	const unsigned int white = Rgb(255, 255, 255);
	const unsigned int gray = Rgb(128, 128, 128);
	const double cellW = unit / cgridbeatwidth;
	const double cellH = unit / cgridbeatheight;

	// 補助線
	for (int i = (int)std::nearbyint(-cgridbeatwidth / cgridratewidth); i < cgridbeatwidth / cgridratewidth; ++i) {
		const double x = ox + (cellW * cgridratewidth * i);
		gfx::DrawLine((float)x, (float)(oy - kReach), (float)x, (float)(oy + kReach), gray, 2);
	}
	for (int i = (int)std::nearbyint(-cgridbeatheight / cgridrateheight); i < cgridbeatheight / cgridrateheight; ++i) {
		const double y = oy + (cellH * cgridrateheight * i);
		gfx::DrawLine((float)(ox - kReach), (float)y, (float)(ox + kReach), (float)y, gray, 2);
	}

	// 主線と目盛り
	for (int i = -cgridbeatwidth; i < cgridbeatwidth; ++i) {
		const double x = ox + unit * i / cgridbeatwidth;
		FixedText<32> label;
		if (gridmode == 0) { label.Format("%d", i); } else { label.Format("%s", NumberLabel(i * cellW / chartScale).c_str()); }
		gfx::DrawString((float)x, (float)oy, label.c_str(), white);
		gfx::DrawLine((float)(ox + cellW * i), (float)(oy - kReach), (float)(ox + cellW * i), (float)(oy + kReach), white, 2);
	}
	for (int i = -cgridbeatheight; i < cgridbeatheight; ++i) {
		// マス単位表示の目盛りは上 (y の小さい側) を正にする (譜面の #SCROLL の虚部と同じ向き)。px 単位表示は画面座標のまま下が正
		const double y = gridmode == 0 ? oy + unit * -i / cgridbeatheight : oy + unit * i / cgridbeatheight;
		FixedText<32> label;
		if (gridmode == 0) { label.Format("%d", i); } else { label.Format("%s", NumberLabel(i * cellH / chartScale).c_str()); }
		gfx::DrawString((float)ox, (float)y, label.c_str(), white);
		gfx::DrawLine((float)(ox - kReach), (float)(oy + cellH * i), (float)(ox + kReach), (float)(oy + cellH * i), white, 2);
	}

	// 原点を通る軸
	gfx::DrawLine((float)ox, (float)(oy - kReach), (float)ox, (float)(oy + kReach), Rgb(0, 255, 0), 2);
	gfx::DrawLine((float)(ox - kReach), (float)oy, (float)(ox + kReach), (float)oy, Rgb(255, 0, 0), 2);

	// マウス位置に最も近い格子点
	int mouseX = 0;
	int mouseY = 0;
	input::MousePosition(mouseX, mouseY);
	const double snapX = std::nearbyint((mouseX - ox) / cellW / cgridratewidth);
	const double snapY = std::nearbyint((mouseY - oy) / cellH / cgridrateheight);
	const double px = ox + cellW * cgridratewidth * snapX;
	const double py = oy + cellH * cgridrateheight * snapY;
	gfx::DrawCircle((float)px, (float)py, 5, Rgb(255, 255, 0), true);

	FixedText<64> coord;
	if (gridmode == 0) {
		coord.Format("(%s, %s)", NumberLabel(snapX * cgridratewidth).c_str(),
			NumberLabel(std::nearbyint((mouseY - oy) / -cellH / cgridrateheight) * cgridrateheight).c_str());
	}
	else { coord.Format("(%s, %s)", NumberLabel(snapX * cgridratewidth * cellW / chartScale).c_str(), NumberLabel(snapY * cgridrateheight * cellH / chartScale).c_str()); }
	gfx::DrawString((float)px, (float)(py - 20), coord.c_str(), Rgb(0, 255, 255));
}

void EditorGrid::DrawPolar(double unit, double ox, double oy) const {
	constexpr double kReach = 2000;
	const unsigned int white = Rgb(255, 255, 255);
	const double ring = unit / pgridbeat;

	// 補助円と主円
	for (int i = 0; i < pgridbeat / pgridrate; ++i) {
		gfx::DrawCircle((float)ox, (float)oy, (float)(ring * pgridrate * i), Rgb(128, 128, 128), false, 2);
	}
	for (int i = 0; i < pgridbeat; ++i) {
		gfx::DrawCircle((float)ox, (float)oy, (float)(ring * i), white, false, 2);
	}
	// 放射線。角度の目盛りは譜面の #SCROLL(半径, 分割数, 角度) と同じく +x から反時計回り (画面上で上へ回る向き) を正にする
	// (画面座標の角度は時計回りが正なので符号を反転する)
	for (int i = 0; i < pgriddivvalue; ++i) {
		const auto end = MathEx::Polar(kReach, std::numbers::pi / (pgridsita / -2) * (pgridsita / pgriddivvalue * i));
		gfx::DrawLine((float)ox, (float)oy, (float)(ox + end.real()), (float)(oy + end.imag()), white, 2);
	}

	gfx::DrawLine((float)ox, (float)(oy - kReach), (float)ox, (float)(oy + kReach), Rgb(0, 255, 0), 2);
	gfx::DrawLine((float)(ox - kReach), (float)oy, (float)(ox + kReach), (float)oy, Rgb(255, 0, 0), 2);

	// マウス位置に最も近い格子点 (角度は pgridsita 単位。表示する角度は反時計回りが正)
	int mouseX = 0;
	int mouseY = 0;
	input::MousePosition(mouseX, mouseY);
	const double mouseAngle = std::atan2(mouseY - oy, mouseX - ox) * (pgridsita / 2 / std::numbers::pi);
	const double mouseRadius = MathEx::Magnitude(std::complex<double>(mouseX - ox, mouseY - oy));
	const double step = pgridsita / pgriddivvalue;
	const double radiusUnit = ring * pgridrate;
	const auto snap = MathEx::Polar(
		std::nearbyint(mouseRadius / radiusUnit) * radiusUnit,
		std::numbers::pi / (pgridsita / 2) * (std::nearbyint(mouseAngle / step) * step));
	gfx::DrawCircle((float)(ox + snap.real()), (float)(oy + snap.imag()), 5, Rgb(255, 255, 0), true);

	FixedText<64> coord;
	coord.Format("(%s, %s)", NumberLabel(std::nearbyint(-mouseAngle / step) * step).c_str(), NumberLabel(std::nearbyint(mouseRadius / radiusUnit) * pgridrate).c_str());
	gfx::DrawString((float)(ox + snap.real()), (float)(oy - 20 + snap.imag()), coord.c_str(), Rgb(0, 255, 255));
}

} // namespace tmg
