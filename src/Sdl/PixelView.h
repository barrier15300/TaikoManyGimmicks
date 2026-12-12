#pragma once
// 読み取った画 (1 画素 4 バイト) を、範囲ごと渡すための窓 (中身は持たない)
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>

namespace tmg {

// 1 画素 4 バイトの画のバイト列を見る窓。1 行は pitch バイトで、そのうち先頭の 幅 × 4 バイトが画 (残りは余り)。
// 作るときに大きさを確かめるので、Row・CopyPacked は範囲の外を読まない。中身の持ち主が手放すまでだけ使える
class PixelView {
public:
	PixelView() = default;
	// bytes が足りない (pitch × (高さ - 1) + 幅 × 4 バイトより少ない)・大きさがおかしいときは空のものになる
	PixelView(std::span<const std::uint8_t> bytes, int width, int height, int pitch) {
		if (width <= 0 || height <= 0 || pitch < width * 4) { return; }
		const std::size_t needed = (std::size_t)pitch * (std::size_t)(height - 1) + (std::size_t)width * 4;
		if (bytes.size() < needed) { return; }
		bytes_ = bytes.first(needed);
		width_ = width;
		height_ = height;
		pitch_ = pitch;
	}

	bool Empty() const { return bytes_.empty(); }
	int Width() const { return width_; }
	int Height() const { return height_; }
	int Pitch() const { return pitch_; }
	// 1 行の画のバイト数 (幅 × 4)
	std::size_t RowBytes() const { return (std::size_t)width_ * 4; }
	// 行の余りが無い (Bytes がそのまま 幅 × 4 × 高さ バイトの画)
	bool Packed() const { return (std::size_t)pitch_ == RowBytes(); }
	// 画の全体 (余りがあれば行の間の余りも含む)
	std::span<const std::uint8_t> Bytes() const { return bytes_; }
	// y 行目の画 (幅 × 4 バイト)
	std::span<const std::uint8_t> Row(int y) const { return bytes_.subspan((std::size_t)pitch_ * (std::size_t)y, RowBytes()); }

	// 行の余りを詰めて destination に写す。destination が 幅 × 4 × 高さ バイトより小さければ写さずに false
	bool CopyPacked(std::span<std::uint8_t> destination) const {
		const std::size_t rowBytes = RowBytes();
		if (destination.size() < rowBytes * (std::size_t)height_) { return false; }
		if (Packed()) {
			std::ranges::copy(bytes_, destination.begin());
			return true;
		}
		for (int y = 0; y < height_; ++y) { std::ranges::copy(Row(y), destination.begin() + (std::ptrdiff_t)(rowBytes * (std::size_t)y)); }
		return true;
	}

private:
	std::span<const std::uint8_t> bytes_;
	int width_ = 0;
	int height_ = 0;
	int pitch_ = 0;
};

} // namespace tmg
