#include "Render/NoteRenderer.h"
#include "Chart/ChartTypes.h"
#include "Skin/SkinTypes.h"
#include "Util/MathEx.h"

namespace tmg {

// ------------------------------------------------------------
// 小物
// ------------------------------------------------------------

std::complex<double> NoteRenderer::NoteHalfSize(double size) const {
	return std::complex<double>((skin_.Note.width / 2) * size, (skin_.Note.height / 2) * size);
}

NoteRenderer::Corners NoteRenderer::NoteCorners(double size, double theta) const {
	const double radius = MathEx::Magnitude(NoteHalfSize(size));
	const double w = skin_.Note.width;
	const double h = skin_.Note.height;
	return Corners{
		MathEx::Polar(radius, std::atan2(-h, -w) + theta), // 左上
		MathEx::Polar(radius, std::atan2(-h, w) + theta),  // 右上
		MathEx::Polar(radius, std::atan2(h, w) + theta),   // 右下
		MathEx::Polar(radius, std::atan2(h, -w) + theta),  // 左下
	};
}

void NoteRenderer::DrawQuad(double cx, double cy, const Corners& c, const Texture* texture) const {
	if (texture == nullptr) { return; }
	texture->DrawModify(
		(float)(cx + c.n1.real()), (float)(cy + c.n1.imag()),
		(float)(cx + c.n2.real()), (float)(cy + c.n2.imag()),
		(float)(cx + c.n3.real()), (float)(cy + c.n3.imag()),
		(float)(cx + c.n4.real()), (float)(cy + c.n4.imag()));
}

void NoteRenderer::Line(double x1, double y1, double x2, double y2, unsigned int color) {
	gfx::DrawLine((float)x1, (float)y1, (float)x2, (float)y2, color, 2);
}

void NoteRenderer::ApplyTint(const NoteSprite& s) {
	gfx::SetAddColor(s.addR, s.addG, s.addB);
	gfx::SetBlend(gfx::Blend::Alpha, s.alpha);
}

void NoteRenderer::ResetBlend() {
	gfx::SetAddColor(0, 0, 0);
	gfx::SetBlend(gfx::Blend::Normal);
}

unsigned int NoteRenderer::OutlineColor(const NoteSprite& s) {
	return s.dummy ? Rgb(128, 128, 128) : Rgb(0, 255, 0);
}

// ------------------------------------------------------------
// 塗られる範囲 (Draw と同じ形)
// ------------------------------------------------------------

int NoteRenderer::Footprint(const NoteSprite& s, double ox, double oy, std::array<Quad, 4>& out) const {
	int count = 0;
	auto quadAt = [&](std::complex<double> center, const Corners& c) {
		out[count++] = Quad{ center + c.n1, center + c.n2, center + c.n3, center + c.n4 };
	};
	constexpr double kBleed = 1; // アンチエイリアスのにじみ

	if (s.barline) {
		// DrawBarline: 上端 b1 から下端 b4 への太さ barlineWidth の線 (太さは theta の向き)
		const double halfLength = MathEx::Magnitude(std::complex<double>(0, s.barlineHalfLength)) + kBleed;
		const auto b1 = MathEx::Polar(halfLength, std::atan2(-skin_.Barline.height, 0) + s.barlineTheta);
		const auto b4 = MathEx::Polar(halfLength, std::atan2(skin_.Barline.height, 0) + s.barlineTheta);
		const auto f = MathEx::Polar(std::abs(s.barlineWidth) / 2 + kBleed, s.barlineTheta);
		const std::complex<double> center(ox + s.barlineX, oy + s.barlineY);
		out[count++] = Quad{ center + b1 - f, center + b1 + f, center + b4 + f, center + b4 - f };
	}
	if (s.type >= '1' && s.type <= '4') {
		quadAt({ ox + s.x, oy + s.y }, NoteCorners(s.size, s.theta));
	}
	if (IsRollType(s.type)) {
		// DrawRoll: 頭・尻尾と、その間の胴体
		const std::complex<double> head(ox + s.rollStartX, oy + s.rollStartY);
		const std::complex<double> tail(ox + s.rollEndX, oy + s.rollEndY);
		const double rollTheta = std::atan2(s.rollEndY - s.rollStartY, s.rollEndX - s.rollStartX);
		const auto f = MathEx::Polar(NoteHalfSize(s.size).real() - 2, rollTheta);
		const Corners c = NoteCorners(s.size, rollTheta);
		quadAt(head, c);
		quadAt(tail, c);
		out[count++] = Quad{ head + f + c.n1, tail - f + c.n2, tail - f + c.n3, head + f + c.n4 };
	}
	if (IsBalloonType(s.type)) {
		// DrawBalloon: 本体と、その後ろに付く風船部分
		const Corners c = NoteCorners(s.size, s.theta);
		const auto f = MathEx::Polar(NoteHalfSize(s.size).real() * 2, s.theta);
		const std::complex<double> center(ox + s.x, oy + s.y);
		quadAt(center, c);
		quadAt(center + f, c);
	}
	return count;
}

// ------------------------------------------------------------
// 描画
// ------------------------------------------------------------

void NoteRenderer::Draw(const NoteSprite& sprite, const NoteLook& look, double originX, double originY, bool debugOutline) const {
	if (sprite.tinted) { ApplyTint(sprite); }

	if (sprite.barline) {
		DrawBarline(sprite, look, originX, originY, debugOutline);
	}
	if (sprite.type >= '1' && sprite.type <= '4') {
		DrawNormalNote(sprite, look, originX, originY, debugOutline);
	}
	if (IsRollType(sprite.type)) {
		DrawRoll(sprite, look, originX, originY, debugOutline);
	}
	if (IsBalloonType(sprite.type)) {
		DrawBalloon(sprite, look, originX, originY, debugOutline);
	}

	if (sprite.tinted) { ResetBlend(); }
}

std::optional<NoteRenderer::PixelRect> NoteRenderer::BarlineCoveredRect(const NoteSprite& s, double ox, double oy, int screenW, int screenH) const {
	if (!s.barline || (s.tinted && s.alpha < 255)) { return std::nullopt; }
	// DrawBarline と同じ向き。軸に沿ったもの (縦か横) だけを見る
	const double along = std::atan2(-skin_.Barline.height, 0) + s.barlineTheta;
	const double c = std::abs(std::cos(along)), sn = std::abs(std::sin(along));
	constexpr double straight = 1e-9;
	if (!(c < straight || sn < straight)) { return std::nullopt; }
	const double halfLength = std::abs(s.barlineHalfLength);
	const double halfWidth = std::abs(s.barlineWidth) / 2;
	// 画面の上の広がり (長さの向きが縦なら、縦が長さ・横が太さ)
	const double halfX = c < straight ? halfWidth : halfLength;
	const double halfY = c < straight ? halfLength : halfWidth;
	const double cx = ox + s.barlineX, cy = oy + s.barlineY;
	// 画素がまるごと入る範囲 (端の、一部だけ覆われる画素は入れない)
	// (太さが 0 以下の小節線は描かれない。位置・大きさが数でない (NaN・無限大) ものも、覆っているとはみなさない:
	//  みなすと、その奥の音符がすべて消える)
	if (!(s.barlineWidth > 0) || !std::isfinite(cx) || !std::isfinite(cy) || !std::isfinite(halfX) || !std::isfinite(halfY)) { return std::nullopt; }
	// (画面の中に収めてから整数にする: 画面のずっと外にある値を、そのまま int にしない)
	PixelRect rect;
	rect.x1 = (int)std::clamp(std::ceil(cx - halfX), 0.0, (double)screenW);
	rect.y1 = (int)std::clamp(std::ceil(cy - halfY), 0.0, (double)screenH);
	rect.x2 = (int)std::clamp(std::floor(cx + halfX), 0.0, (double)screenW);
	rect.y2 = (int)std::clamp(std::floor(cy + halfY), 0.0, (double)screenH);
	// 画面をほぼ覆うときだけ (残る端は各辺 CoverEdge 画素まで)
	if (rect.x1 > CoverEdge || rect.y1 > CoverEdge || rect.x2 < screenW - CoverEdge || rect.y2 < screenH - CoverEdge) { return std::nullopt; }
	return rect;
}

void NoteRenderer::DrawBarline(const NoteSprite& s, const NoteLook& look, double ox, double oy, bool debug) const {
	const double halfLength = MathEx::Magnitude(std::complex<double>(0, s.barlineHalfLength));
	const auto b1 = MathEx::Polar(halfLength, std::atan2(-skin_.Barline.height, 0) + s.barlineTheta); // 上端
	const auto b4 = MathEx::Polar(halfLength, std::atan2(skin_.Barline.height, 0) + s.barlineTheta);  // 下端
	const double x = ox + s.barlineX;
	const double y = oy + s.barlineY;

	gfx::DrawLine(
		(float)(x + b1.real()), (float)(y + b1.imag()),
		(float)(x + b4.real()), (float)(y + b4.imag()),
		s.branchStart ? look.branchBarline : look.barline,
		(float)s.barlineWidth
	);

	if (debug) {
		ResetBlend();
		const unsigned int color = OutlineColor(s);
		const auto f = MathEx::Polar(s.barlineWidth / 2, s.barlineTheta);
		Line(x - f.real() + b1.real(), y - f.imag() + b1.imag(), x - f.real() + b4.real(), y - f.imag() + b4.imag(), Rgb(255, 0, 0));
		Line(x - f.real() + b1.real(), y - f.imag() + b1.imag(), x + f.real() + b1.real(), y + f.imag() + b1.imag(), color);
		Line(x - f.real() + b4.real(), y - f.imag() + b4.imag(), x + f.real() + b4.real(), y + f.imag() + b4.imag(), color);
		Line(x + f.real() + b4.real(), y + f.imag() + b4.imag(), x + f.real() + b1.real(), y + f.imag() + b1.imag(), color);
		Line(x - f.real(), y - f.imag(), x, y, Rgb(0, 0, 255));
		if (s.tinted) { ApplyTint(s); }
	}
}

void NoteRenderer::DrawNormalNote(const NoteSprite& s, const NoteLook& look, double ox, double oy, bool debug) const {
	const Corners c = NoteCorners(s.size, s.theta);
	const double x = ox + s.x;
	const double y = oy + s.y;
	DrawQuad(x, y, c, look.Frame(s.type - '0'));

	if (debug) {
		ResetBlend();
		const unsigned int color = OutlineColor(s);
		Line(x + c.n1.real(), y + c.n1.imag(), x + c.n4.real(), y + c.n4.imag(), Rgb(255, 0, 0));
		Line(x + c.n1.real(), y + c.n1.imag(), x + c.n2.real(), y + c.n2.imag(), color);
		Line(x + c.n2.real(), y + c.n2.imag(), x + c.n3.real(), y + c.n3.imag(), color);
		Line(x + c.n3.real(), y + c.n3.imag(), x + c.n4.real(), y + c.n4.imag(), color);
		const auto f = MathEx::Polar(NoteHalfSize(s.size).real() - s.centerMarkerInset, s.theta);
		Line(x - f.real(), y - f.imag(), x, y, Rgb(0, 0, 255));
	}
}

void NoteRenderer::DrawRoll(const NoteSprite& s, const NoteLook& look, double ox, double oy, bool debug) const {
	const bool big = s.type == '6';
	const double cx = ox + s.rollStartX;
	const double cy = oy + s.rollStartY;
	const double dx = ox + s.rollEndX;
	const double dy = oy + s.rollEndY;

	// 連打は始点→終点の向きに描く
	const double rollTheta = std::atan2(s.rollEndY - s.rollStartY, s.rollEndX - s.rollStartX);
	// 頭と尻尾がほぼ同じ位置 (長さ 0 の連打など) なら、単音符に見えるように頭だけ描く
	// (尻尾と、長さが負になって裏返った胴体が頭の後ろからはみ出さないように。頭の向きは今までと同じ)
	if (std::hypot(s.rollEndX - s.rollStartX, s.rollEndY - s.rollStartY) < RollHeadOnlyDistance) {
		DrawQuad(cx, cy, NoteCorners(s.size, rollTheta), look.Frame(big ? 8 : 5));
		return;
	}
	const auto f = MathEx::Polar(NoteHalfSize(s.size).real() - 2, rollTheta); // 胴体を頭・尻尾の中心から少し内側に
	const Corners c = NoteCorners(s.size, rollTheta);

	// 尻尾 → 胴体 → 頭 の順に描く。胴体は尻尾の中心より少し先まで伸ばしてあるので、尻尾の平らな辺の縁
	// (アンチエイリアスで残る半透明の画素) は胴体の下に隠れる。胴体の後に尻尾を描くと、その縁が胴体の上に
	// 乗って、つなぎ目に 0～1px の筋 (背景が透けたような隙間) が見えていた
	DrawQuad(dx, dy, c, look.Frame(big ? 10 : 7)); // 尻尾
	if (const Texture* body = look.Frame(big ? 9 : 6)) {
		body->DrawModify(
			(float)(cx + f.real() + c.n1.real()), (float)(cy + f.imag() + c.n1.imag()),
			(float)(dx - f.real() + c.n2.real()), (float)(dy - f.imag() + c.n2.imag()),
			(float)(dx - f.real() + c.n3.real()), (float)(dy - f.imag() + c.n3.imag()),
			(float)(cx + f.real() + c.n4.real()), (float)(cy + f.imag() + c.n4.imag()));
	}
	DrawQuad(cx, cy, c, look.Frame(big ? 8 : 5));  // 頭

	if (debug) {
		ResetBlend();
		const unsigned int color = OutlineColor(s);
		Line(cx + c.n1.real(), cy + c.n1.imag(), cx + c.n4.real(), cy + c.n4.imag(), Rgb(255, 0, 0));
		Line(cx + c.n1.real(), cy + c.n1.imag(), dx + c.n2.real(), dy + c.n2.imag(), color);
		Line(dx + c.n2.real(), dy + c.n2.imag(), dx + c.n3.real(), dy + c.n3.imag(), color);
		Line(dx + c.n3.real(), dy + c.n3.imag(), cx + c.n4.real(), cy + c.n4.imag(), color);
		Line(cx - f.real(), cy - f.imag(), cx, cy, Rgb(0, 0, 255));
	}
}

void NoteRenderer::DrawBalloon(const NoteSprite& s, const NoteLook& look, double ox, double oy, bool debug) const {
	const bool kusudama = s.type == '9';
	const Corners c = NoteCorners(s.size, s.theta);
	const auto f = MathEx::Polar(NoteHalfSize(s.size).real() * 2, s.theta); // 本体の後ろに付く風船部分
	const double x = ox + s.x;
	const double y = oy + s.y;

	DrawQuad(x, y, c, look.Frame(kusudama ? 13 : 11));
	DrawQuad(x + f.real(), y + f.imag(), c, look.Frame(kusudama ? 14 : 12));

	if (debug) {
		ResetBlend();
		const unsigned int color = OutlineColor(s);
		Line(x + c.n1.real(), y + c.n1.imag(), x + c.n4.real(), y + c.n4.imag(), Rgb(255, 0, 0));
		if (kusudama) {
			Line(x + c.n1.real(), y + c.n1.imag(), x + c.n2.real(), y + c.n2.imag(), color);
			Line(x + c.n2.real(), y + c.n2.imag(), x + c.n3.real(), y + c.n3.imag(), color);
			Line(x + c.n3.real(), y + c.n3.imag(), x + c.n4.real(), y + c.n4.imag(), color);
		}
		else {
			Line(x + c.n1.real(), y + c.n1.imag(), x + f.real() + c.n2.real(), y + f.imag() + c.n2.imag(), color);
			Line(x + f.real() + c.n2.real(), y + f.imag() + c.n2.imag(), x + f.real() + c.n3.real(), y + f.imag() + c.n3.imag(), color);
			Line(x + f.real() + c.n3.real(), y + f.imag() + c.n3.imag(), x + c.n4.real(), y + c.n4.imag(), color);
		}
		const auto center = MathEx::Polar(NoteHalfSize(s.size).real() - 2, s.theta);
		Line(x - center.real(), y - center.imag(), x, y, Rgb(0, 0, 255));
	}
}

} // namespace tmg
