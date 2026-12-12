#pragma once
#include "Platform.h"
#include "Record/VulkanVideoEncoder.h"
#include "Util/ChildProcess.h"

namespace tmg {

class Localization;

// 録画に使う ffmpeg の呼び出し
//   映像: 描いたフレーム (BGRX 32bit) を標準入力に流し込み、指定のエンコーダで一時ファイル (.mkv) にする
//   仕上げ (Mux): 映像の一時ファイルと音声 (WAV) をまとめて出力ファイルにする (映像はそのまま、音声は指定のエンコーダ)
// ffmpeg は引数の配列で直接起動する (シェルを通さないので、曲名などから作ったファイル名がコマンドとして解釈されない)。
// ffmpeg の出力 (起動したコマンドと、エンコードのログ) は Settings::logPath に書く。失敗したときはその最後の数行を理由として返す。
//
// スレッド: StartVideo は描画のスレッド、WriteFrame・FinishVideo・WaitVideo は映像を送るスレッド、Mux は仕上げのスレッドから呼ぶ。
// ただし TakesFramesDirectly (Vulkan Video) なら、WriteFrame は描画のスレッドから呼ぶ (読み取った画をそのまま渡す。写すのは 1 回だけ)。
// Abort はどのスレッドから呼んでもよい (動いている ffmpeg を止め、この後の Mux も始めない。終わるのは待たない)。
// 映像のエンコーダが VulkanVideoEncoder::Name ("vulkan_h264") なら、映像は ffmpeg ではなく Vulkan Video で H.264 (Annex-B) にし、
// まとめるときだけ ffmpeg を使う (-f h264 -r fps で読み、-c:v copy)。引数は "-qp 28" (量子化。既定 28) と "-g 120" (IDR の間隔) を読む。
class Ffmpeg {
public:
	class Settings {
	public:
		std::string executable;   // config の FfmpegPath (空なら PATH の ffmpeg、フォルダならその中の ffmpeg.exe)
		std::string videoEncoder; // -c:v
		std::string videoArgs;    // 映像のエンコーダに渡す引数 (空白で区切る。"…" で囲むと空白を含められる。ChildProcess::SplitArguments)
		std::string audioEncoder; // -c:a
		std::string audioArgs;
		std::filesystem::path logPath;
	};

	// lang: 失敗の理由の文の訳 (読むだけ)
	explicit Ffmpeg(const Localization& lang) : lang_(lang) {}
	Ffmpeg(const Ffmpeg&) = delete;
	Ffmpeg& operator=(const Ffmpeg&) = delete;

	// 映像のエンコードを始める。始められなければ false (error に理由)。前の Abort の印もここで消す
	// inputFormat: 送る画素の並び (ffmpeg の -pix_fmt。bgr0 なら B, G, R, 未使用、rgb0 なら R, G, B, 未使用)
	bool StartVideo(const Settings& settings, int width, int height, int fps, const std::filesystem::path& output, std::string& error, const char* inputFormat = "bgr0");
	// 1 フレーム送る (StartVideo の大きさのもの)。ffmpeg が終わっていて送れなければ false
	bool WriteFrame(const PixelView& frame);
	// フレームを描画のスレッドから直接受け取る (Vulkan Video。StartVideo の後で決まる)
	bool TakesFramesDirectly() const { return vulkan_ != nullptr; }
	// WriteFrame が失敗した理由 (Vulkan Video のとき。分からなければ空)
	std::string VideoError() const { return vulkan_ ? vulkan_->Error() : std::string(); }
	// 入力を閉じて、エンコードが終わるまで待つ
	bool FinishVideo(std::string& error);
	// 映像の ffmpeg が終わるまで待つ (Abort の後、出力ファイルを閉じさせてから消すため。Vulkan Video ならここで閉じる)
	void WaitVideo() {
		video_.Wait();
		vulkan_.reset();
	}
	// 映像の一時ファイルの拡張子 ("mkv"。Vulkan Video なら "h264")
	static const char* VideoExtension(const std::string& videoEncoder);
	// 止める (映像・まとめる処理の ffmpeg を終わらせ、これから始める Mux もすぐ失敗させる)
	void Abort();
	bool Aborted() const { return aborted_; }

	// video と audio をまとめて output にする (終わるまで待つ)。Abort されたら false
	bool Mux(const std::filesystem::path& video, const std::filesystem::path& audio, const std::filesystem::path& output, std::string& error);

	// 起動する ffmpeg (config の FfmpegPath。フォルダならその中の ffmpeg(.exe)。空か名前だけなら、ゲームのフォルダの tools の直下にあるもの、
	// 無ければ PATH から探す。ExternalTools)
	static std::string Executable(const std::string& configured);

private:
	// ffmpeg -hide_banner -loglevel warning -y
	static ChildProcess::Arguments BaseArguments(const Settings& settings);
	// ffmpeg の出力の最後の数行 (失敗の理由)
	static std::string LogTail(const std::filesystem::path& logPath);
	// 起動するコマンドを logPath に書く ("> " の後に引数を空白で並べる。空白を含むものは "…" で囲む)
	static void WriteCommand(const std::filesystem::path& logPath, const ChildProcess::Arguments& args);

	ChildProcess video_;
	std::unique_ptr<VulkanVideoEncoder> vulkan_; // Vulkan Video で映像を作るとき
	int fps_ = 60;
	ChildProcess mux_;
	std::mutex muxMutex_;            // Mux の起動と Abort が行き違わないようにする
	std::atomic<bool> aborted_ = false;
	const Localization& lang_;
	Settings settings_;
	std::vector<unsigned char> packed_; // 1 行の余り (pitch > width × 4) を詰めるときの作業領域
};

} // namespace tmg
