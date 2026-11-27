#include "Render/TextureSheet.h"

namespace tmg {

TextureSheet TextureSheet::Load(const std::string& path, int dx, int dy) {
	TextureSheet sheet;
	const Texture source = Texture::Load(path);
	if (!source) { return sheet; }
	sheet.width = source.Width();
	sheet.height = source.Height();
	const int count = dx * dy;
	const int cellWidth = dx > 0 ? sheet.width / dx : 0;
	const int cellHeight = dy > 0 ? sheet.height / dy : 0;
	if (count <= 0 || cellWidth <= 0 || cellHeight <= 0) { return sheet; }

	// 2 コマ以上: 余白を付けて並べ直した画像を作り、各コマをその一部にする
	if (count > 1) {
		const int pitchX = cellWidth + Gutter * 2;
		const int pitchY = cellHeight + Gutter * 2;
		RenderTarget atlas = RenderTarget::Make(pitchX * dx, pitchY * dy, true);
		if (atlas) {
			DrawAtlas(source, dx, dy, cellWidth, cellHeight, atlas);
			sheet.frames.reserve((size_t)count);
			for (int i = 0; i < count; ++i) {
				sheet.frames.push_back(atlas.Sub((i % dx) * pitchX + Gutter, (i / dx) * pitchY + Gutter, cellWidth, cellHeight));
			}
			sheet.atlas = atlas;
			return sheet;
		}
	}
	// 1 コマ (または並べ直せなかったとき): 読んだ画像を切り分ける
	sheet.frames.reserve((size_t)count);
	for (int i = 0; i < count; ++i) {
		sheet.frames.push_back(source.Sub((i % dx) * cellWidth, (i / dx) * cellHeight, cellWidth, cellHeight));
	}
	return sheet;
}

void TextureSheet::DrawAtlas(const Texture& source, int dx, int dy, int cellWidth, int cellHeight, RenderTarget& atlas) {
	const gfx::StateScope keep;
	atlas.BeginDraw();
	gfx::SetFilter(gfx::Filter::Nearest);     // 画素をそのまま写す (補間しない。引き伸ばすと同じ画素が並ぶ)
	gfx::SetBlend(gfx::Blend::Copy);          // 透明度も含めて元の値で上書きする
	gfx::SetAlphaTest(gfx::AlphaTest::Always); // 透明な画素も書く (色も元のまま写す)
	gfx::SetBright(255, 255, 255);
	gfx::SetAddColor(0, 0, 0);
	atlas.Fill(0, 0, 0, 0);

	const int g = Gutter;
	const int w = cellWidth;
	const int h = cellHeight;
	// 元の画像の (srcX, srcY)-(+srcW, +srcH) を、並べ直した画像の (left, top)-(right, bottom) に描く
	auto copy = [&](int left, int top, int right, int bottom, int srcX, int srcY, int srcW, int srcH) {
		source.DrawRectExtend((float)left, (float)top, (float)right, (float)bottom, srcX, srcY, srcW, srcH);
	};
	for (int i = 0; i < dx * dy; ++i) {
		const int sx = (i % dx) * w;              // 元の画像でのコマの左上
		const int sy = (i / dx) * h;
		const int x = (i % dx) * (w + g * 2) + g; // 並べ直した画像でのコマの左上
		const int y = (i / dx) * (h + g * 2) + g;
		copy(x, y, x + w, y + h, sx, sy, w, h);                                 // コマ
		copy(x - g, y, x, y + h, sx, sy, 1, h);                                 // 左の余白 = 左端の列を伸ばす
		copy(x + w, y, x + w + g, y + h, sx + w - 1, sy, 1, h);                 // 右の余白 = 右端の列
		copy(x, y - g, x + w, y, sx, sy, w, 1);                                 // 上の余白 = 上端の行
		copy(x, y + h, x + w, y + h + g, sx, sy + h - 1, w, 1);                 // 下の余白 = 下端の行
		copy(x - g, y - g, x, y, sx, sy, 1, 1);                                 // 四隅 = 角の画素
		copy(x + w, y - g, x + w + g, y, sx + w - 1, sy, 1, 1);
		copy(x - g, y + h, x, y + h + g, sx, sy + h - 1, 1, 1);
		copy(x + w, y + h, x + w + g, y + h + g, sx + w - 1, sy + h - 1, 1, 1);
	}
	atlas.EndDraw();
}

} // namespace tmg
