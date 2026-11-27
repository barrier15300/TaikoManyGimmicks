#pragma once
#include "Platform.h"
#include "Util/Localization.h"
#include <condition_variable>

namespace tmg {

class GameConfig;

// 録画の映像のエンコーダの候補と、この環境で使えるかの確かめ
//
// 候補 (Candidates) は ffmpeg の -c:v の名前と、その「おすすめの引数」(RecommendedArgs) の表。
// 使えるかは、ffmpeg で小さな画 (320×240、3 フレーム) を実際にエンコードしてみて決める
// (-encoders に載っていても、GPU やドライバが無いと開けないため)。1 つ 0.1〜0.6 秒ほどかかるので、裏のスレッドでまとめて並べて調べる。
//
// 設定の値:
//   RecordEncoder     "Auto" (か空) … 使えるもののうち Candidates の autoRank が小さいもの (GPU の H.264 → libx264)
//   RecordEncoderArgs "Auto" (か空) … 使うエンコーダのおすすめの引数
//
// スレッド: Probe・Resolve・Snapshot はゲームのスレッドから呼ぶ。調べるのは裏のスレッド (このオブジェクトが持ち、破棄で待つ)
class VideoEncoders {
public:
	static inline constexpr std::string_view AutoName = "Auto";

	class Candidate {
	public:
		std::string_view name;            // ffmpeg の -c:v
		std::string_view label;           // 設定画面に出す説明
		std::string_view recommendedArgs; // おすすめの引数 (画質は libx264 -preset veryfast -crf 18 くらい。h264_nvenc は SSIM で合わせた。ほかは未確認)
		int autoRank;                     // Auto で選ぶ順 (小さいほど先。0 なら Auto では選ばない)
	};
	// Linux の VAAPI は画を GPU へ上げるフィルタが要るので候補に入れない
	// vulkan_h264 は ffmpeg ではなく Vulkan Video (VulkanVideoEncoder)。使えるかも Vulkan で調べる
	static inline constexpr std::array<Candidate, 11> Candidates = { {
		{ "h264_nvenc", TrKey("NVIDIA の GPU (H.264)"), "-preset p4 -rc vbr -cq 26 -b:v 0 -pix_fmt yuv420p", 1 },
		{ "hevc_nvenc", TrKey("NVIDIA の GPU (H.265)"), "-preset p4 -rc vbr -cq 28 -b:v 0 -pix_fmt yuv420p", 0 },
		{ "av1_nvenc", TrKey("NVIDIA の GPU (AV1)"), "-preset p4 -rc vbr -cq 34 -b:v 0 -pix_fmt yuv420p", 0 },
		{ "h264_qsv", TrKey("Intel の GPU (H.264)"), "-preset veryfast -global_quality 20 -pix_fmt nv12", 2 },
		{ "hevc_qsv", TrKey("Intel の GPU (H.265)"), "-preset veryfast -global_quality 22 -pix_fmt nv12", 0 },
		{ "h264_amf", TrKey("AMD の GPU (H.264)"), "-quality speed -rc cqp -qp_i 18 -qp_p 20 -pix_fmt yuv420p", 3 },
		{ "hevc_amf", TrKey("AMD の GPU (H.265)"), "-quality speed -rc cqp -qp_i 20 -qp_p 22 -pix_fmt yuv420p", 0 },
		{ "libx264", "CPU (H.264)", "-preset veryfast -crf 18 -pix_fmt yuv420p", 4 },
		{ "vulkan_h264", TrKey("Vulkan Video (H.264。GPU で直接)"), "-qp 28", 0 }, // (-qp 23 は NVENC の既定より 4 割大きかった。28 で同じくらいの大きさ)
		{ "libx265", TrKey("CPU (H.265。遅い)"), "-preset veryfast -crf 20 -pix_fmt yuv420p", 0 },
		{ "libsvtav1", "CPU (AV1)", "-preset 10 -crf 30 -pix_fmt yuv420p", 0 },
	} };
	static const Candidate* Find(std::string_view name);
	// 名前 (と引数) が Auto を表すか (大文字小文字は問わない。空も Auto)
	static bool IsAuto(std::string_view value);
	// 候補に無いエンコーダで、引数が Auto のときの引数
	static inline constexpr std::string_view FallbackArgs = "-pix_fmt yuv420p";

	// 実際に使うエンコーダと引数
	class Choice {
	public:
		std::string encoder;
		std::string args;
		bool automatic = false; // Auto で選んだ
	};

	// 調べた結果
	class Result {
	public:
		bool done = false;           // 調べ終わった
		bool ffmpegFound = false;    // ffmpeg を起動できた
		std::vector<std::string> usable; // 使えるエンコーダ (Candidates の順)
	};

	VideoEncoders() = default;
	~VideoEncoders();
	VideoEncoders(const VideoEncoders&) = delete;
	VideoEncoders& operator=(const VideoEncoders&) = delete;

	// ffmpegPath (config の FfmpegPath) で調べ始める (同じ ffmpeg で調べ始めていれば何もしない)
	void Probe(const std::string& ffmpegPath);
	// 今の結果 (調べている途中なら done = false)
	Result Snapshot() const;
	// config の RecordEncoder・RecordEncoderArgs から、実際に使うものを決める。
	// Auto なら調べ終わるまで待つ (最初の 1 回だけ、1 秒ほど)
	Choice Resolve(const GameConfig& config);
	// 調べた結果から Auto で選ぶエンコーダ (調べていない・使えるものが無ければ libx264)
	static std::string_view AutoPick(const Result& result);
	// 設定画面・コマンドの候補に出す、今のエンコーダ (待たない。Auto で調べている途中なら空。Auto でなければ設定の値のまま)
	static std::string PeekEncoder(const GameConfig& config, const Result& probed);
	// encoder のおすすめの引数 (候補に無ければ FallbackArgs)
	static std::string_view RecommendedArgs(std::string_view encoder);

private:
	void Join();

	std::string probedPath_;      // 調べ始めた ffmpeg (ゲームのスレッドだけが見る)
	bool started_ = false;
	std::thread worker_;
	mutable std::mutex mutex_;
	std::condition_variable doneSignal_;
	Result result_;               // mutex_ で守る
};

} // namespace tmg
