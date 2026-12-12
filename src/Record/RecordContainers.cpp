#include "Record/RecordContainers.h"
#include "Record/AudioEncoders.h"
#include "Util/Text.h"

namespace tmg {

namespace {

// 映像のエンコーダの名前から、映像の形 (h264・hevc・av1・vp9・vp8。分からなければ空)
std::string_view VideoCodecOf(std::string_view encoder) {
	const auto has = [encoder](std::string_view part) { return encoder.find(part) != std::string_view::npos; };
	if (has("264")) { return "h264"; } // (libx264・h264_nvenc・vulkan_h264 など)
	if (has("hevc") || has("265")) { return "hevc"; }
	if (has("av1")) { return "av1"; }
	if (has("vp9")) { return "vp9"; }
	if (has("vp8") || encoder == "libvpx") { return "vp8"; }
	return {};
}

} // namespace

std::string RecordContainers::ExtensionOf(std::string_view value) {
	std::string extension = Text::Trim(std::string(value));
	while (!extension.empty() && extension.front() == '.') { extension.erase(extension.begin()); }
	return extension.empty() ? std::string(Candidates.front().extension) : extension;
}

bool RecordContainers::RejectsVideo(std::string_view extension, std::string_view encoder) {
	const std::string container = Text::ToLower(extension);
	const std::string_view codec = VideoCodecOf(Text::ToLower(encoder));
	if (container == "webm") { return codec == "h264" || codec == "hevc"; }
	if (container == "mov") { return codec == "av1"; }
	return false;
}

bool RecordContainers::RejectsAudio(std::string_view extension, std::string_view encoder) {
	if (AudioEncoders::Find(encoder) == nullptr) { return false; } // (候補に無いエンコーダは分からない)
	const std::string container = Text::ToLower(extension);
	if (container == "webm") { return encoder != "libopus" && encoder != "libvorbis"; }
	if (container == "mov") { return encoder == "libopus" || encoder == "flac"; }
	return false;
}

std::vector<std::string> RecordContainers::Rejected(std::string_view extension, std::string_view video, std::string_view audio) {
	std::vector<std::string> names;
	if (!video.empty() && RejectsVideo(extension, video)) { names.emplace_back(video); }
	if (RejectsAudio(extension, audio)) { names.emplace_back(audio); }
	return names;
}

std::string RecordContainers::Problem(std::string_view extension, std::string_view video, std::string_view audio, const Localization& lang) {
	std::string problem;
	if (!video.empty() && RejectsVideo(extension, video)) { problem = lang.Format("映像のエンコーダ {0} は .{1} に入れられません", video, extension); }
	if (RejectsAudio(extension, audio)) {
		problem += (problem.empty() ? "" : "。") + lang.Format("音声のエンコーダ {0} は .{1} に入れられません", audio, extension);
	}
	return problem;
}

} // namespace tmg
