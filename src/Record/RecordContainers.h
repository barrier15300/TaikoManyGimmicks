#pragma once
#include "Platform.h"
#include "Util/Localization.h"

namespace tmg {

// 録画の入れ物 (設定 RecordExtension のプルダウン) と、入れられないと分かっている映像・音声の組み合わせ。
// 組み合わせは ffmpeg 7.1 で確かめたもののうち、ffmpeg の版で変わらないものだけを書く
// (mp4 に PCM・Vorbis が入るかなどは版で変わるので書かない。分からないものは入れられることにして、ffmpeg に任せる):
//   webm … 映像は AV1・VP9・VP8、音声は Opus・Vorbis だけ (WebM の決まり)
//   mov  … AV1・Opus・FLAC は入らない
class RecordContainers {
public:
	class Candidate {
	public:
		std::string_view extension; // 拡張子 (RecordExtension の値)
		std::string_view label;     // 設定画面に出す説明
	};
	static inline constexpr std::array<Candidate, 4> Candidates = { {
		{ "mp4", TrKey("MP4 (たいていのもので再生できる)") },
		{ "mkv", TrKey("Matroska (どの映像・音声も入る)") },
		{ "mov", TrKey("QuickTime (AV1・Opus・FLAC は入らない)") },
		{ "webm", TrKey("WebM (AV1・VP9・VP8 と Opus・Vorbis だけ)") },
	} };

	// 設定の録画の拡張子 (RecordExtension) で使う拡張子 (前後の空白と先頭の '.' を除く。空なら mp4)
	static std::string ExtensionOf(std::string_view value);
	// 映像のエンコーダ (ffmpeg の -c:v) を、拡張子 extension の入れ物に入れられないと分かっているか
	static bool RejectsVideo(std::string_view extension, std::string_view encoder);
	// 音声のエンコーダ (ffmpeg の -c:a) を、拡張子 extension の入れ物に入れられないと分かっているか
	static bool RejectsAudio(std::string_view extension, std::string_view encoder);
	// 今のエンコーダ (映像 video・音声 audio) のうち、入れられないと分かっているものの名前 (video は空なら見ない)
	static std::vector<std::string> Rejected(std::string_view extension, std::string_view video, std::string_view audio);
	// 入れられないと分かっているものの説明 (表示用。無ければ空)。
	// extension: 拡張子 (ExtensionOf の形)。video: 実際に使う映像のエンコーダ (Auto で、まだ決まっていなければ空)
	static std::string Problem(std::string_view extension, std::string_view video, std::string_view audio, const Localization& lang);
};

} // namespace tmg
