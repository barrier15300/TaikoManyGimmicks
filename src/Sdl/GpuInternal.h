#pragma once
// SDL3 のラッパーの内部: GPU の画像と、ためて描く頂点 (Graphics.cpp と Font.cpp で共有する)
#include "Sdl/Internal.h"

#include <cstdint>
#include <memory>

namespace tmg::sdl {

// GPU のデバイス (GraphicsInit で作る。無ければ nullptr)。譜面エディターのウィンドウ (EditorWindow.cpp) も同じデバイスで描く
SDL_GPUDevice* GpuDevice();

// GPU の画像 1 枚 (RGBA8)。破棄すると GPU の画像も解放する (使い終わるのを SDL が待ってから解放する)
struct GpuImage {
	SDL_GPUTexture* texture = nullptr;
	int width = 0;
	int height = 0;
	bool alpha = true;         // 透明度を持つ (false なら描くときに不透明として扱う)
	bool renderTarget = false; // 描画先にできる

	GpuImage() = default;
	GpuImage(const GpuImage&) = delete;
	GpuImage& operator=(const GpuImage&) = delete;
	~GpuImage();
};

// 画像を作る。rgba (幅 × 高さ × 4 バイト) があれば中身にする (無ければ透明な黒。描画先なら alpha に合わせた黒)
std::shared_ptr<GpuImage> CreateImage(int width, int height, bool alpha, bool renderTarget, const std::uint8_t* rgba);
// 画像の一部を書き換える (次に GPU に送るときに、その前の描画より先に書き込む。描画に使っていない部分だけを書き換えること)
void UpdateImage(const std::shared_ptr<GpuImage>& image, int x, int y, int width, int height, const std::uint8_t* rgba);

// ためて描く頂点 (座標はゲームの画面の画素、uv は 0..1、色は 0..1)
struct Vertex {
	float x, y, u, v;
	float r, g, b, a;
};
// 今の描画の設定 (ブレンド・明るさ・加える色・描く範囲など) で三角形を描く。頂点の色に明るさと濃さはまだ掛かっていないものとする
void DrawTriangles(const std::shared_ptr<GpuImage>& image, const Vertex* vertices, size_t count);

} // namespace tmg::sdl
