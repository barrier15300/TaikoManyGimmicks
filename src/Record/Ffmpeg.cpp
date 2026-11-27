#include "Record/Ffmpeg.h"
#include "Util/Encoding.h"
#include "Util/FileIo.h"
#include "Util/Localization.h"
#include "Util/NumberParse.h"
#include "Util/Text.h"

namespace tmg {

std::string Ffmpeg::Executable(const std::string& configured) {
	std::filesystem::path executable = configured.empty() ? std::filesystem::path(L"ffmpeg") : Encoding::ToPath(configured);
	std::error_code error;
#ifndef _WIN32
	if (!configured.empty() && std::filesystem::is_directory(executable, error)) { executable /= L"ffmpeg"; }
#else
	if (!configured.empty() && std::filesystem::is_directory(executable, error)) { executable /= L"ffmpeg.exe"; }
#endif
	return Encoding::FromPath(executable);
}

ChildProcess::Arguments Ffmpeg::BaseArguments(const Settings& settings) {
	// エンコードのログ (入出力の形式・エンコーダの設定・最後の集計) を残す。進み具合の行 (-stats) は 1 秒ごとに増えるので出さない
	return { Executable(settings.executable), "-hide_banner", "-loglevel", "info", "-nostats", "-y" };
}

void Ffmpeg::WriteCommand(const std::filesystem::path& logPath, const ChildProcess::Arguments& args) {
	std::ofstream out(logPath, std::ios::binary | std::ios::app);
	std::string line = "> ";
	for (size_t i = 0; i < args.size(); ++i) {
		const bool quote = args[i].empty() || args[i].find_first_of(" \t\"") != std::string::npos;
		line += (i == 0 ? "" : " ") + (quote ? "\"" + args[i] + "\"" : args[i]);
	}
	out << line << '\n';
}

std::string Ffmpeg::LogTail(const std::filesystem::path& logPath) {
	const std::string bytes = FileIo::ReadFileBytes(logPath).value_or(std::string());
	const std::string text = Encoding::ToUtf8(bytes);
	std::vector<std::string> lines;
	for (const auto& line : Text::Split(text, '\n')) {
		const std::string trimmed = Text::Trim(line);
		if (!trimmed.empty()) { lines.push_back(trimmed); }
	}
	std::string tail;
	for (size_t i = lines.size() > 3 ? lines.size() - 3 : 0; i < lines.size(); ++i) {
		tail += lines[i] + "\n";
	}
	return tail;
}

const char* Ffmpeg::VideoExtension(const std::string& videoEncoder) {
	return videoEncoder == VulkanVideoEncoder::Name ? "h264" : "mkv";
}

bool Ffmpeg::StartVideo(const Settings& settings, int width, int height, int fps, const std::filesystem::path& output, std::string& error, const char* inputFormat) {
	settings_ = settings;
	aborted_ = false;
	fps_ = fps;
	vulkan_.reset();
	if (settings.videoEncoder == VulkanVideoEncoder::Name) {
		// 引数: -qp (量子化の細かさ) と -g (IDR の間隔)。ほかは使わない
		int qp = 28, gop = fps * 2, quality = 0;
		const auto args = ChildProcess::SplitArguments(settings.videoArgs);
		for (size_t i = 0; i + 1 < args.size(); ++i) {
			int value = 0;
			if (args[i] == "-qp" && NumberParse::TryInt(args[i + 1], value)) { qp = value; }
			if (args[i] == "-g" && NumberParse::TryInt(args[i + 1], value) && value > 0) { gop = value; }
			if (args[i] == "-quality" && NumberParse::TryInt(args[i + 1], value)) { quality = value; }
		}
		WriteCommand(settings.logPath, { "(Vulkan Video)", "-qp", NumberParse::ToString(qp), "-g", NumberParse::ToString(gop), "-quality", NumberParse::ToString(quality), Encoding::FromPath(output) });
		vulkan_ = std::make_unique<VulkanVideoEncoder>(lang_);
		if (!vulkan_->Start(width, height, fps, qp, gop, output, error, quality)) {
			vulkan_.reset();
			return false;
		}
		return true;
	}
	// 生の画素 (BGRX) を標準入力から読み、指定のエンコーダで output にする。
	// yuv420p などは幅・高さが偶数でないと作れないので、奇数なら 1px 足す
	ChildProcess::Arguments args = BaseArguments(settings);
	args.insert(args.end(), { "-f", "rawvideo", "-pix_fmt", inputFormat,
		"-s", NumberParse::ToString(width) + "x" + NumberParse::ToString(height),
		"-r", NumberParse::ToString(fps), "-i", "-" });
	if (width % 2 != 0 || height % 2 != 0) { args.insert(args.end(), { "-vf", "pad=ceil(iw/2)*2:ceil(ih/2)*2" }); }
	args.insert(args.end(), { "-c:v", settings.videoEncoder.empty() ? std::string("libx264") : settings.videoEncoder });
	for (auto& arg : ChildProcess::SplitArguments(settings.videoArgs)) { args.push_back(std::move(arg)); }
	args.insert(args.end(), { "-an", Encoding::FromPath(output) });

	// 1 フレーム分以上のパイプを用意して、ffmpeg の処理待ちで描画が止まりにくくする
	const unsigned long pipeBytes = (unsigned long)std::clamp((long long)width * height * 4 * 2, 1ll << 20, 1ll << 28);
	WriteCommand(settings.logPath, args);
	if (!video_.StartWithInput(args, settings.logPath, pipeBytes)) {
		error = lang_.Tr("ffmpeg を起動できませんでした (config.json の FfmpegPath を確認してください)");
		return false;
	}
	return true;
}

bool Ffmpeg::WriteFrame(const unsigned char* pixels, int pitch, int width, int height) {
	if (pixels == nullptr) { return false; }
	if (vulkan_) { return !aborted_ && vulkan_->WriteFrame(pixels, pitch); }
	const size_t rowBytes = (size_t)width * 4;
	if ((size_t)pitch == rowBytes) {
		return video_.WriteInput(pixels, rowBytes * height);
	}
	// 1 行ごとに余りがあるときは詰めてから送る
	packed_.resize(rowBytes * height);
	for (int y = 0; y < height; ++y) {
		std::memcpy(packed_.data() + rowBytes * y, pixels + (size_t)pitch * y, rowBytes);
	}
	return video_.WriteInput(packed_.data(), packed_.size());
}

bool Ffmpeg::FinishVideo(std::string& error) {
	if (vulkan_) {
		if (aborted_) {
			vulkan_.reset();
			error = lang_.Tr("中止しました");
			return false;
		}
		if (!vulkan_->Error().empty()) { error = vulkan_->Error(); }
		const bool finished = error.empty() && vulkan_->Finish(error);
		vulkan_.reset();
		return finished;
	}
	video_.CloseInput();
	const unsigned long code = video_.Wait();
	if (aborted_) {
		error = lang_.Tr("中止しました");
		return false;
	}
	if (code != 0) {
		error = lang_.Format("映像のエンコードに失敗しました (ffmpeg の終了コード {0})", (long)code) + "\n" + LogTail(settings_.logPath);
		return false;
	}
	return true;
}

void Ffmpeg::Abort() {
	std::lock_guard<std::mutex> lock(muxMutex_);
	aborted_ = true;
	video_.Terminate();
	mux_.Terminate();
}

bool Ffmpeg::Mux(const std::filesystem::path& video, const std::filesystem::path& audio, const std::filesystem::path& output, std::string& error) {
	const Settings& settings = settings_;
	ChildProcess::Arguments args = BaseArguments(settings);
	args.push_back("-nostdin");
	// Vulkan Video の映像は H.264 そのまま (時刻が無い) なので、フレームレートを付けて読む
	if (settings.videoEncoder == VulkanVideoEncoder::Name) { args.insert(args.end(), { "-f", "h264", "-r", NumberParse::ToString(fps_) }); } // (-framerate だと時刻が付かない)
	args.insert(args.end(), { "-i", Encoding::FromPath(video), "-i", Encoding::FromPath(audio),
		"-map", "0:v:0", "-map", "1:a:0", "-c:v", "copy" });
	// それでも -c:v copy では映像のパケットに時刻が付かず、-shortest で音声が 0 秒に切られる。
	// N 番目のフレームの時刻を N / fps にする (IDR と P だけで並べ替えが無いので、表示と復号の時刻は同じ)
	// あわせて、色の決まりの印を付ける (変換は BT.601 の limited range (RgbToNv12.comp)。印が無いと、HD の動画は BT.709 とみなされて色がずれる。
	// 原色と階調は、描いた画面 (sRGB) のまま BT.709 (1))
	if (settings.videoEncoder == VulkanVideoEncoder::Name) {
		args.insert(args.end(), { "-bsf:v", "setts=ts=N:time_base=1/" + NumberParse::ToString(fps_) +
			",h264_metadata=video_full_range_flag=0:colour_primaries=1:transfer_characteristics=1:matrix_coefficients=6" });
	}
	args.insert(args.end(), { "-c:a", settings.audioEncoder.empty() ? std::string("aac") : settings.audioEncoder });
	for (auto& arg : ChildProcess::SplitArguments(settings.audioArgs)) { args.push_back(std::move(arg)); }
	args.insert(args.end(), { "-shortest", Encoding::FromPath(output) });

	{
		// Abort と行き違うと止められない ffmpeg が残るので、起動は Abort と同じ鍵の中で行う
		std::lock_guard<std::mutex> lock(muxMutex_);
		if (aborted_) {
			error = lang_.Tr("中止しました");
			return false;
		}
		WriteCommand(settings.logPath, args);
		if (!mux_.StartWithInput(args, settings.logPath, 4096)) {
			error = lang_.Tr("ffmpeg を起動できませんでした (config.json の FfmpegPath を確認してください)");
			return false;
		}
	}
	mux_.CloseInput();
	const unsigned long code = mux_.Wait();
	if (aborted_) {
		error = lang_.Tr("中止しました");
		return false;
	}
	if (code != 0) {
		error = lang_.Format("映像と音声をまとめられませんでした (ffmpeg の終了コード {0})", (long)code) + "\n" + LogTail(settings.logPath);
		return false;
	}
	return true;
}

} // namespace tmg
