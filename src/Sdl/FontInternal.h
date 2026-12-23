#pragma once
// SDL3 のラッパーの内部: 文字の画像 (Font.cpp が作る。UI の文書 (RmlUi) の文字 (RmlFont.cpp) でも使う)
#include "Sdl/GpuInternal.h"

#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace tmg::sdl {

// 1 文字の画像 (ページの中の位置と、ペンの位置からのずれ)
class GlyphImage {
public:
	int page = -1;                  // GlyphPages の番号 (画像が無ければ -1)
	int x = 0, y = 0, w = 0, h = 0; // ページの中の位置
	int left = 0, top = 0;          // ペンの位置からの左・上 (上は正)
};

class Glyph {
public:
	GlyphImage fill;
	GlyphImage edge;
	float advance = 0;
};

// 文字の画像を詰めるページ (正方形の画像。白で、透明度が文字の濃さ) の並び
class GlyphPages {
public:
	explicit GlyphPages(int size) : size_(size) {}

	int Size() const { return size_; }
	std::size_t Count() const { return pages_.size(); }
	const std::shared_ptr<GpuImage>& Image(int page) const { return pages_[(std::size_t)page].image; }
	// 幅 w × 高さ h の濃さ (0〜255。1 画素 1 バイト) を詰める (入らなければページを足す)。詰められなければ page が -1 のもの
	GlyphImage Add(int w, int h, std::span<const std::uint8_t> coverage);

private:
	class Page {
	public:
		std::shared_ptr<GpuImage> image;
		int shelfX = 0, shelfY = 0, shelfH = 0; // 今詰めている段の、次の左・上・高さ
	};
	int size_;
	std::vector<Page> pages_;
};

struct FontData;

// UI の文書の文字のフォント。大きさは 1 em (CSS の font-size と同じ意味。Font::Create の大きさは 1 行の高さ) で、
// 文字が無いときに使うフォントも、ベースラインをそろえる。
// paths: 本体と、文字が無いときの代わり ("パス|番号"。番号は .ttc の何番目か)。bold: 輪郭を太らせる。
// pages: 文字を詰めるページ (大きさの違うフォントと分け合う)。どれも開けなければ nullptr
std::shared_ptr<FontData> CreateEmFont(const std::vector<std::string>& paths, int size, bool bold, std::shared_ptr<GlyphPages> pages);

// 文字の画像 (初めて使う文字なら作る)
const Glyph& GetGlyph(FontData& font, char32_t cp);

// フォントの寸法 (px)
class FontShape {
public:
	float xHeight = 0;            // 小文字の x の高さ
	float underlinePosition = 0;  // 下線の位置 (ベースラインから下)
	float underlineThickness = 1; // 下線の太さ
};
FontShape MeasureFont(const FontData& font);

} // namespace tmg::sdl
