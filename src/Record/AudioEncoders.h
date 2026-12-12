#pragma once
#include "Platform.h"
#include "Util/Localization.h"

namespace tmg {

// 録画の音声のエンコーダの候補と、この環境で使えるかの確かめ (設定画面の RecordAudioEncoder のプルダウン)
//
// 候補 (Candidates) は ffmpeg の -c:a の名前と、その「おすすめの引数」(RecommendedArgs) の表。
// 使えるかは、ffmpeg で無音を 0.1 秒だけエンコードしてみて決める。1 つの候補につき 2 回:
//   捨てる (-f null)                        … ffmpeg に入っているか (libfdk_aac などは入っていない ffmpeg が多い)
//   録画の拡張子 (RecordExtension) のファイル … その入れ物に入れられるか (mp4 に PCM は入らないなど)
// どれも同時に起動して、裏のスレッドで待つ (0.2 秒ほど)。拡張子を変えたら調べ直す。
//
// スレッド: Probe・Snapshot はゲームのスレッドから呼ぶ。調べるのは裏のスレッド (このオブジェクトが持ち、破棄で待つ)
class AudioEncoders {
public:
	class Candidate {
	public:
		std::string_view name;            // ffmpeg の -c:a
		std::string_view label;           // 設定画面に出す説明
		std::string_view recommendedArgs; // おすすめの引数 (空なら渡さない)
	};
	static inline constexpr std::array<Candidate, 8> Candidates = { {
		{ "aac", TrKey("AAC (ffmpeg に入っているもの)"), "-b:a 192k" },
		{ "libfdk_aac", TrKey("AAC (Fraunhofer。音が良い)"), "-b:a 192k" },
		{ "libopus", "Opus", "-b:a 160k" },
		{ "libmp3lame", "MP3", "-b:a 192k" },
		{ "libvorbis", "Vorbis", "-q:a 6" },
		{ "flac", TrKey("FLAC (劣化しない)"), "" },
		{ "alac", TrKey("ALAC (劣化しない)"), "" },
		{ "pcm_s16le", TrKey("PCM 16 bit (劣化しない。大きい)"), "" },
	} };
	// 設定が空のときに使うもの (録画は -c:a aac にする)
	static inline constexpr std::string_view DefaultName = "aac";
	static const Candidate* Find(std::string_view name);
	// 設定の値 value で使うエンコーダの名前 (空白を除き、空なら DefaultName)
	static std::string NameOf(std::string_view value);
	// encoder のおすすめの引数 (候補に無ければ空)
	static std::string_view RecommendedArgs(std::string_view encoder);

	// 1 つの候補の結果
	enum class State {
		Usable,      // 使える
		NoContainer, // ffmpeg には入っているが、録画の拡張子の入れ物に入れられない
		Missing,     // ffmpeg に入っていない (か、確かめられなかった)
	};
	// 調べた結果
	class Result {
	public:
		bool done = false;         // 調べ終わった
		bool ffmpegFound = false;  // ffmpeg を起動できた
		std::string extension;     // 調べた拡張子
		std::vector<State> states; // Candidates と同じ順 (調べ終わるまでは空)
	};

	AudioEncoders() = default;
	~AudioEncoders();
	AudioEncoders(const AudioEncoders&) = delete;
	AudioEncoders& operator=(const AudioEncoders&) = delete;

	// ffmpegPath (config の FfmpegPath) と録画の拡張子 (config の RecordExtension) で調べ始める (同じもので調べ始めていれば何もしない)
	void Probe(const std::string& ffmpegPath, const std::string& extension);
	// 今の結果 (調べている途中なら done = false)
	Result Snapshot() const;
	// 使えるものの名前 (Candidates の順。調べている途中なら空)
	static std::vector<std::string> UsableNames(const Result& result);

private:
	void Join();

	std::string probedPath_;      // 調べ始めた ffmpeg と拡張子 (ゲームのスレッドだけが見る)
	std::string probedExtension_;
	bool started_ = false;
	std::thread worker_;
	mutable std::mutex mutex_;
	Result result_;               // mutex_ で守る
};

} // namespace tmg
