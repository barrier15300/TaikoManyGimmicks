#pragma once
// SDL3 のラッパーの内部: GPU の画像と、ためて描く頂点 (Graphics.cpp と Font.cpp で共有する)
#include "Sdl/Internal.h"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <span>

namespace tmg::sdl {

// GPU のデバイス (GraphicsInit で作る。無ければ nullptr)。譜面エディターのウィンドウ (EditorWindow.cpp) も同じデバイスで描く
SDL_GPUDevice* GpuDevice();

// GPU の画像 1 枚 (RGBA8。wide なら 1 色 16 ビット)。破棄すると GPU の画像も解放する (使い終わるのを SDL が待ってから解放する)
struct GpuImage {
	SDL_GPUTexture* texture = nullptr;
	// 3D の場面の画像 (gfx::Begin3D) だけ: 描くときのマルチサンプルの画像 (texture に解決する。マルチサンプルを使えなければ無い) と奥行き
	SDL_GPUTexture* msaa = nullptr;
	SDL_GPUTexture* depth = nullptr;
	int width = 0;
	int height = 0;
	bool alpha = true;          // 透明度を持つ (false なら描くときに不透明として扱う)
	bool renderTarget = false;  // 描画先にできる
	bool premultiplied = false; // 色に透明度が掛かっている (レイヤー・エフェクト・キャンバスの画像)
	bool wide = false;          // 1 色 16 ビット (キャンバス: gfx::Canvas)

	GpuImage() = default;
	GpuImage(const GpuImage&) = delete;
	GpuImage& operator=(const GpuImage&) = delete;
	~GpuImage();
};

// GPU の描き方 (パイプライン) 1 つ (スキンのカスタムシェーダー)。破棄すると解放する (使い終わるのを SDL が待ってから解放する)
struct GpuPipeline {
	SDL_GPUGraphicsPipeline* pipeline = nullptr;

	GpuPipeline() = default;
	GpuPipeline(const GpuPipeline&) = delete;
	GpuPipeline& operator=(const GpuPipeline&) = delete;
	~GpuPipeline();
};

// メッシュの頂点シェーダー 1 つ (組み込みのものと、スキンのカスタムシェーダー) と、それで作った描き方 (ブレンド・面・奥行きの扱いごと)。
// 破棄すると解放する
struct GpuVertexShader {
	SDL_GPUShader* shader = nullptr;
	std::map<int, SDL_GPUGraphicsPipeline*> pipelines;

	GpuVertexShader() = default;
	GpuVertexShader(const GpuVertexShader&) = delete;
	GpuVertexShader& operator=(const GpuVertexShader&) = delete;
	~GpuVertexShader();
};

// 画像を作る。rgba (幅 × 高さ × 4 バイト) が空でなければ中身にする (空なら透明な黒。描画先なら alpha に合わせた黒)。
// rgba が足りなければ作らない (nullptr)
std::shared_ptr<GpuImage> CreateImage(int width, int height, bool alpha, bool renderTarget, std::span<const std::uint8_t> rgba);
// 画像の一部を書き換える (次に GPU に送るときに、その前の描画より先に書き込む。描画に使っていない部分だけを書き換えること)。
// rgba (幅 × 高さ × 4 バイト) が足りなければ何もしない
void UpdateImage(const std::shared_ptr<GpuImage>& image, int x, int y, int width, int height, std::span<const std::uint8_t> rgba);

// ためて描く頂点 (座標はゲームの画面の画素、uv は 0..1、色は 0..1)
struct Vertex {
	float x, y, u, v;
	float r, g, b, a;
};
// 今の描画の設定 (ブレンド・明るさ・加える色・描く範囲など) で三角形を、(dx, dy) だけずらして描く。
// 頂点の色に明るさと濃さはまだ掛かっていないものとする
void DrawTriangles(const std::shared_ptr<GpuImage>& image, std::span<const Vertex> vertices, float dx = 0, float dy = 0);

// ゲームの画面の外 (譜面エディターのウィンドウ) に描くためのもの:
// 三角形の縁がなめらかになる (マルチサンプルの) 描画先を作る。マルチサンプルを使えなければ、ふつうの描画先。作れなければ nullptr
std::shared_ptr<GpuImage> CreateSmoothTarget(int width, int height);
// image を不透明な色 (各 0〜1) で塗って、描画先にする / 元の描画先に戻す (描く範囲は全体になる)
void BeginTarget(const std::shared_ptr<GpuImage>& image, float r, float g, float b);
void EndTarget();
// 今の描画先は、三角形の縁がなめらかになるものか
bool TargetIsSmooth();
// ためた描画を GPU に送り、image をウィンドウ window に出す (画面の裏の画像が空いていなければ、待たずに、出すのをやめる)
void PresentTo(SDL_Window* window, GpuImage& image);

// 転送用の記憶域 (SDL_GPUTransferBuffer) を CPU から読み書きする窓。作ると開き (SDL_MapGPUTransferBuffer)、壊すか Close で閉じる。
// 読み書きできるのは、作ったときに渡した大きさ (size。記憶域の大きさ以下) の中だけ
class MappedTransfer {
public:
	// cycle: GPU がまだ前の中身を使っていれば、別の記憶域に書く (SDL_MapGPUTransferBuffer の cycle)。開けなければ IsOpen が false
	MappedTransfer(SDL_GPUDevice* device, SDL_GPUTransferBuffer* buffer, std::uint32_t size, bool cycle) : device_(device), buffer_(buffer) {
		void* data = device != nullptr && buffer != nullptr ? SDL_MapGPUTransferBuffer(device, buffer, cycle) : nullptr;
		if (data != nullptr) { bytes_ = std::span(static_cast<std::uint8_t*>(data), size); }
	}
	~MappedTransfer() { Close(); }
	MappedTransfer(const MappedTransfer&) = delete;
	MappedTransfer& operator=(const MappedTransfer&) = delete;

	bool IsOpen() const { return bytes_.data() != nullptr; }
	// 中身 (開けていなければ空)
	std::span<std::uint8_t> Bytes() const { return bytes_; }
	// data を offset から書く。はみ出すなら書かずに false
	bool Write(std::size_t offset, std::span<const std::byte> data) {
		if (offset > bytes_.size() || data.size() > bytes_.size() - offset) { return false; }
		if (!data.empty()) { std::memcpy(bytes_.data() + offset, data.data(), data.size()); }
		return true;
	}
	// offset から out の大きさだけ読む。はみ出すなら読まずに false
	bool Read(std::size_t offset, std::span<std::byte> out) const {
		if (offset > bytes_.size() || out.size() > bytes_.size() - offset) { return false; }
		if (!out.empty()) { std::memcpy(out.data(), bytes_.data() + offset, out.size()); }
		return true;
	}
	// 閉じる (GPU に送る前に閉じること)
	void Close() {
		if (IsOpen()) { SDL_UnmapGPUTransferBuffer(device_, buffer_); }
		bytes_ = {};
	}

private:
	SDL_GPUDevice* device_;
	SDL_GPUTransferBuffer* buffer_;
	std::span<std::uint8_t> bytes_;
};

} // namespace tmg::sdl
