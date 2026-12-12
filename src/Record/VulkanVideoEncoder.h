#pragma once
#include "Platform.h"
#include "Sdl/PixelView.h"

namespace tmg {

class Localization;

// Vulkan Video で H.264 にする録画の映像のエンコーダ (RecordEncoder = "vulkan_h264")。
//
// 流れ (1 フレーム):
//   読み取った画 (R, G, B, 未使用) → 書き込める CPU 側のバッファ → コンピュートシェーダーで NV12 (Y と UV の面) のバッファ
//   → NV12 の画像にコピー → H.264 にエンコード (IDR と P だけ。参照は直前の 1 枚。QP は一定) → Annex-B のバイト列をファイルに書く。
//   出来たファイル (.h264) は、ffmpeg が音声とまとめるとき (-c:v copy) にそのまま使う (Ffmpeg::Mux)。
//
// SDL_GPU は中の Vulkan のデバイスを外に出さないので、録画用に別の Vulkan のデバイスを作る (読み取りは今までどおり)。
// vulkan-1.dll (libvulkan.so.1) は使うときに読み込む。無い・H.264 のエンコードができない GPU なら Start が失敗する
// (VideoEncoders は、そのときこのエンコーダを候補に出さない)。
// フレームは kInFlight 枚まで重ねて GPU に送り、古いものから順に、エンコードが終わったら書く。
// スレッド: Start・WriteFrame・Finish は同じスレッドから呼ぶ。WriteFrame は GPU に送るだけで戻り (作業場所が全部使われていれば空くまで待つ)、
// エンコードが終わるのを待ってファイルに書くのは中のスレッドがする。
class VulkanVideoEncoder {
public:
	// lang: 失敗の理由の文の訳 (読むだけ)
	explicit VulkanVideoEncoder(const Localization& lang);
	~VulkanVideoEncoder();
	VulkanVideoEncoder(const VulkanVideoEncoder&) = delete;
	VulkanVideoEncoder& operator=(const VulkanVideoEncoder&) = delete;

	// 録画の設定 (RecordEncoder) での名前
	static inline constexpr std::string_view Name = "vulkan_h264";

	// この環境で使えるか (使えなければ reason に理由。訳す前の日本語)。Vulkan のデバイスを作って調べる (0.1 秒ほど)
	static bool Available(std::string* reason = nullptr);

	// qp: 量子化の細かさ (小さいほどきれいで大きい。18〜30 くらい)。gopFrames: IDR の間隔 (フレーム)。
	// qualityLevel: 実装の品質の段階 (0 が既定。大きいほど遅くてよく縮む。範囲外は使える範囲に収める)
	bool Start(int width, int height, int fps, int qp, int gopFrames, const std::filesystem::path& output, std::string& error, int qualityLevel = 0);
	// 1 フレーム (Start の大きさのもの)。失敗したら false (Error に理由)
	bool WriteFrame(const PixelView& frame);
	// 残りのフレームを書き終えて、ファイルを閉じる
	bool Finish(std::string& error);
	const std::string& Error() const { return error_; }

private:
	class Impl;
	const Localization& lang_;
	std::unique_ptr<Impl> impl_;
	std::string error_;
};

} // namespace tmg
