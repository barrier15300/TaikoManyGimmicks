#pragma once
#include "Platform.h"

namespace tmg {

// スキンの分割画像 (横 dx × 縦 dy コマ) を読んだもの
class TextureSheet {
public:
	// 2 コマ以上なら、コマの周りに余白を付けて並べ直した画像 (atlas。RenderTarget) を作り、各コマをその一部 (Texture::Sub) にする。
	//   詰めたままだと、バイリニアで描く (拡大縮小・小数座標・連打の胴体の引き伸ばし) ときに、
	//   縁の補間で隣のコマの画素まで混ざる。余白にはコマの縁の画素を伸ばしておくので、縁は 1 枚だけの画像を描いたときと同じになる
	//   (余白は描く範囲には入らない。補間で縁の外側を読むときだけ使われる)。
	//   各コマは 1 枚の画像を共有するので、続けて描くとまとめて描ける (コマごとに別の画像にするより速い)。
	// 1 コマなら画像をそのまま読む
	static TextureSheet Load(const std::string& path, int dx, int dy);

	// コマの周りの余白 (px)。補間で読むのはコマの縁の外側 1 画素までなので 2 で足りる (2D の描画はミップマップを使わない)
	static inline constexpr int Gutter = 2;

	Texture atlas;               // 余白を付けて並べ直した画像 (2 コマ以上のとき。各コマはこの一部)
	std::vector<Texture> frames; // 各コマ (左上から横へ順に)
	int width = 0;               // 元画像の大きさ
	int height = 0;

private:
	// source の各コマを、余白を付けて atlas に描く
	static void DrawAtlas(const Texture& source, int dx, int dy, int cellWidth, int cellHeight, RenderTarget& atlas);
};

} // namespace tmg
