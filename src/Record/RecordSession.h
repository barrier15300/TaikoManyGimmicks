#pragma once
#include "Platform.h"
#include "Core/Clock.h"
#include "Platform.h"
#include "Record/AudioMix.h"
#include "Record/Ffmpeg.h"
#include "Record/SeLog.h"
#include "Record/VideoEncoders.h"
#include <condition_variable>
#include <deque>

namespace tmg {

class ChartData;
class GameConfig;
class Skin;

// 演奏画面の録画 (書き出し) 1 回分 (書き出すたびに作り、終わったら捨てる。PlayingScene::Export)
//
// 実時間を待たずに、1 フレームずつ「時刻を決める → その時刻までゲーム処理を進める → 描く → ffmpeg に送る」を繰り返す
// (ゲーム処理を進めるのは PlayingScene。ここは時刻・描画先・エンコーダ・音声を受け持つ)。
//   - 時刻: フレーム f の譜面上の時刻 (秒) = f / fps × 再生速度 (演奏の始まり = 0)
//   - 曲: 鳴らさない。演奏画面と同じ条件 (BlankTime を過ぎた最初のゲーム処理) で鳴り始めたことにして、音声に混ぜる
//   - 効果音: 鳴らさずに SeLog に記録し (Skin::SetSeLog)、音声に混ぜる
//   - 曲が終わって演奏が終わったら、フェードアウト (FadeController と同じ長さ) の分だけ書いてから仕上げる
//
// 映像と音声は別々のスレッドで同時に作り、最後にまとめる:
//   - 描画 (メインスレッド): 描いて画面を読み取り、フレームの置き場 (数枚) に写して映像のスレッドへ渡す
//   - 映像のスレッド: 受け取ったフレームを ffmpeg に送る (一時ファイル .video.mkv)
//   - 音声のスレッド: 描き終えた時刻までに鳴った曲・効果音を受け取り、その時刻の手前まで混ぜて WAV (一時ファイル .audio.wav) に書く
//   - 仕上げのスレッド: 映像 (ffmpeg の終わり) と音声 (残りと WAV の長さ) の両方を待ち、ffmpeg でまとめて出力にする → 一時ファイルを消す
// 途中で捨てる (デストラクター) と取り消しになる。どの段階でもすぐ戻る: ffmpeg を止め、音声の書き出しを途中でやめさせ、スレッドの終わりを
// 待ってから、作りかけの出力と一時ファイルを消す (仕上がった後なら残す)。どれかのスレッドが失敗したときも、ほかを止めてから一時ファイルを消す。
class RecordSession {
public:
	enum class Phase { Idle, Rendering, Finishing, Done, Failed };

	// lang: 知らせ・進み具合の文の訳 (読むだけ。書き出しのスレッドからも使う)
	explicit RecordSession(const Localization& lang) : lang_(lang), encoder_(lang) {}
	~RecordSession() { Cancel(); }
	RecordSession(const RecordSession&) = delete;
	RecordSession& operator=(const RecordSession&) = delete;

	// 書き出しを始める (1 回だけ呼ぶ。出力先を決め、曲と効果音を読み、ffmpeg と映像・音声のスレッドを起動する)。始められなければ false (Message に理由)
	// source: 何を書き出すか (進み具合に出す、訳す前の文。いつまでもある文字列)
	// video: 使う映像のエンコーダと引数 (VideoEncoders::Resolve で Auto を決めたもの)
	bool Begin(const GameConfig& config, const VideoEncoders::Choice& video, const Skin& skin, const ChartData& chart, const char* source);

	Phase GetPhase() const { return phase_; }
	std::string Message() const;
	// 結果の後ろに付ける文を足す (書き出しの途中で足しても、終わったときの Message に入る)
	void AppendMessage(const std::string& text);
	// 結果 (Message) を保存先の record.log に 1 行足す (録画の履歴)
	void WriteHistory() const;

	// ---- 書き出し中 (Rendering) ----
	double NextFrameTime() const { return (double)frame_ / fps_ * speed_; } // 次に描くフレームの譜面上の時刻 (秒)
	double Tick() const { return tick_; }   // ゲーム処理の間隔 (譜面上の秒)
	SeLog& Se() { return se_; }
	// 曲が鳴っているはずか (演奏画面の「曲の再生開始」「曲の終了」と同じ条件)
	bool UpdateSong(double blankTime, double now);
	// 録画に曲が入るか (曲の長さが分かったか。音の出力を開けなくても、曲のファイルを読めれば入る)
	bool HasSong() const { return songLength_ > 0; }
	// 演奏が終わった (曲が終わった)。この後フェードアウトの分だけ書く
	void MarkEnded();
	// 曲を now (譜面上の時刻) で止める (.tmg の #FORCEEND。この後は鳴らない)
	void StopSong(double now);
	bool Ended() const { return endFrame_.has_value(); }
	// 描いて映像のスレッドに渡す (draw: 今の描画先に演奏画面を描く)。最後のフレームなら仕上げを始める
	void RenderFrame(const std::function<void()>& draw);

	// 画面に出す: 最後に描いたフレームと進み具合
	// mode: 設定 RecordPreview (0 出さない / 1 控えめ / 2 普通)
	void DrawPreview(int screenW, int screenH, int mode);

private:
	class SeSource {
	public:
		AudioMix::Clip clip;
		double speed = 1;  // 周波数の倍率 (Skin::ApplySePlaySpeed)
		int buffers = 1;   // 同時に鳴らせる数 (超えたら古いものから止まる)
	};
	// 音声のスレッドへ渡す音 1 つ (動画の時刻で)
	class SoundStart {
	public:
		double sec = 0;
		int id = kSongId;  // 効果音なら SoundID、曲なら kSongId (鳴らし始める)・kSongStopId (止める)、スキンの要素の音なら kSkinSoundId
		int volume255 = 255; // 効果音の音量 (鳴らしたときのもの)
		// スキンの要素の音 (SeLog::SkinSources() の番号・ファイル・同時に鳴らせる数・速さ・繰り返すか・止めるか)
		int skinSound = -1;
		std::string path;
		int voices = 1;
		double speed = 1;
		bool loop = false;
		bool stop = false;
	};
	// 音声のスレッドが持つ、同時に鳴らせる数の決まった声の組 (演奏中の Sound と同じ数え方)
	class VoiceGroup {
	public:
		// voice を鳴らす。鳴り終わっていない声が limit 個あれば、いちばん前に鳴らした声を、voice の鳴り始めで止める
		void Add(AudioMix::WavWriter& wav, const AudioMix::Voice& voice, int limit);
		// 鳴っている声を、sec で全部止める
		void StopAll(AudioMix::WavWriter& wav, double sec);

	private:
		class Playing {
		public:
			size_t index = 0;  // WavWriter::AddVoice の番号
			double endSec = 0; // 鳴り終わる動画の時刻
		};
		std::deque<Playing> playing_; // 鳴らした順
	};
	// 音声のスレッドが持つ、スキンの要素の音 1 つ
	class SkinSource {
	public:
		AudioMix::Clip clip;
		VoiceGroup voices;
	};
	static inline constexpr int kSongId = -1;
	static inline constexpr int kSongStopId = -2;
	static inline constexpr int kSkinSoundId = -3;
	static inline constexpr int kAudioRate = 48000;
	static inline constexpr size_t kFrameSlots = 3; // 映像のスレッドへ渡すフレームの置き場の数

	void Fail(const std::string& message);
	void Cancel();
	void LoadSong(const ChartData& chart); // Begin の準備: 曲を読み、長さを決める
	void StartFinishing();
	void RemoveTemporaries() const;
	double VideoSeconds() const { return (double)frame_ / fps_; }

	// ---- スレッド ----
	void VideoWork();   // 映像のスレッド
	void AudioWork();   // 音声のスレッド
	void FinishWork();  // 仕上げのスレッド
	// 読み取った画面を映像のスレッドに渡す (置き場が空くまで待つ)。映像のスレッドが失敗・中止していれば false
	bool QueueFrame(const PixelView& frame);
	// 描いた画面の読み取りを GPU に頼む (待たない)。頼んだままのものが置き場の数だけあれば、いちばん古いものを受け取って渡す
	bool CaptureFrame(std::string& error);
	// 頼んだままの読み取りを、古い順にすべて受け取って渡す
	bool FlushCaptures(std::string& error);
	// 頼んだままの読み取りのうち、いちばん古いものを受け取って渡す (timed: 待った時間を statsCaptureWaitNs_ に足す)
	bool DeliverOldestCapture(std::string& error, bool timed);
	// 受け取った画面を映像のスレッドへ渡す
	bool DeliverFrame(const PixelView& frame, std::string& error);
	// 描き終えた時刻までに鳴った音を音声のスレッドに渡す (final: これで最後。動画の長さも決まる)
	void HandOverSounds(bool final);
	// 映像・音声のスレッドの失敗 (ほかのスレッドも止める)
	void VideoFailed(const std::string& message);
	void AudioFailed(const std::string& message);
	// すべてのスレッドを止めて終わりを待つ (メインスレッド)
	void StopWorkers();
	// 映像・音声のスレッドの終わりを待つ
	void JoinMediaThreads();
	// 待っている映像・音声のスレッドを起こす (stop_ などを見落とさないよう、鍵を取ってから起こす)
	void WakeVideo();
	void WakeAudio();
	// 書き出しの途中で失敗したとき: すべてのスレッドを止め、一時ファイルを消して理由を出す (メインスレッド)
	void AbortRender(const std::string& error);
	// 映像か音声のスレッドの失敗の理由 (失敗していなければ空)
	std::string WorkerError() const;

	const Localization& lang_;
	std::atomic<Phase> phase_ = Phase::Idle;
	mutable std::mutex mutex_; // message_・notes_
	std::string message_;
	std::string notes_; // message_ の後ろに付ける文 (AppendMessage)
	std::atomic<bool> canceled_ = false; // 取り消した (仕上げのスレッドは何も残さずに戻る)
	std::atomic<bool> stop_ = false;     // 取り消しか失敗: 映像・音声のスレッドはすぐに戻る
	std::thread videoThread_;
	std::thread audioThread_;
	std::thread worker_;                 // 仕上げ

	// 映像のスレッドへのフレームの受け渡し
	mutable std::mutex frameMutex_;
	std::condition_variable frameCv_;
	std::vector<std::vector<unsigned char>> freeFrames_; // 空いている置き場
	std::deque<std::vector<unsigned char>> readyFrames_; // ffmpeg へ送るのを待つフレーム (描いた順)
	bool directFrames_ = false;          // フレームを描画のスレッドから直接エンコーダに渡す (Ffmpeg::TakesFramesDirectly。置き場は使わない)
	bool videoClosed_ = false;           // もうフレームは来ない
	std::optional<std::string> videoError_; // 映像のスレッドが失敗した理由

	// 音声のスレッドへの音の受け渡し
	mutable std::mutex soundMutex_;
	std::condition_variable soundCv_;
	std::vector<SoundStart> pendingSounds_;
	double audioKnownSec_ = 0;           // 動画のこの時刻 (秒) より前に鳴り始める音はすべて渡した
	double audioNotifiedSec_ = 0;        // 最後に音声のスレッドを起こしたときの audioKnownSec_
	bool audioClosed_ = false;           // もう音は来ない (audioDurationSec_ が動画の長さ)
	double audioDurationSec_ = 0;
	std::optional<std::string> audioError_; // 音声のスレッドが失敗した理由
	size_t seHanded_ = 0;                // se_ のうち渡した数
	bool songHanded_ = false;
	std::optional<double> songStop_; // 曲を止めた譜面上の時刻 (StopSong)
	bool songStopHanded_ = false;

	// 出力
	Ffmpeg::Settings ffmpegSettings_;
	Ffmpeg encoder_;
	std::filesystem::path folder_;
	std::filesystem::path output_;
	std::filesystem::path videoTemp_;
	std::filesystem::path audioTemp_;
	int width_ = 0;
	int height_ = 0;
	int fps_ = 60;
	RenderTarget target_;
	// 控えめなプレビュー (RecordPreview = 1): 描いたフレームを時々、少しずつ混ぜていく画と、最後に混ぜてからの時間 (まだなら止まっている)
	RenderTarget calmPreview_;
	Stopwatch calmClock_;
	// 描いた画面の読み取り (R, G, B, 未使用)。頼んでから kCaptureDepth フレーム後に受け取る (その間に次を描いて GPU を待たない)
	static inline constexpr size_t kCaptureDepth = 3;
	std::array<gfx::AsyncCapture, kCaptureDepth> captures_;
	std::deque<size_t> pendingCaptures_; // 頼んだ順
	size_t nextCapture_ = 0;
	const char* source_ = ""; // 何を書き出しているか (訳す前の文)

	// 時刻
	double speed_ = 1;             // 再生速度 (譜面上の時刻の進み / 実時間)
	double seSpeed_ = 1;           // 効果音の速さ (GameConfig::SePlaySpeed)
	// 開発用 (TMG_RECORD_STATS=1): 段階ごとの時間 (ns)。描画・読み取りの待ち・置き場の待ち・写す はメインスレッド、送る は映像のスレッド
	bool stats_ = false;
	long long statsDrawNs_ = 0, statsCaptureWaitNs_ = 0, statsSlotWaitNs_ = 0, statsCopyNs_ = 0;
	std::atomic<long long> statsEncodeNs_ = 0;
	double tick_ = 0.0005;
	long long frame_ = 0;          // 送ったフレーム数
	std::optional<long long> endFrame_; // 演奏が終わったときのフレーム
	double estimatedSeconds_ = 0;  // 動画の長さの見込み (進み具合の表示用)

	// 生成の速さ (1 秒あたりに描いて送ったフレーム数)
	Stopwatch renderClock_;        // 書き出しを始めてから
	Stopwatch fpsWindow_;          // 今の生成 FPS を測る区間
	long long fpsWindowFrames_ = 0;
	double currentFps_ = 0;        // 直近 (0.5 秒ごとに更新)
	double renderSeconds_ = 0;     // 映像を書き終えるまでにかかった実時間 (秒)
	static inline constexpr double kFpsWindow = 0.5; // 秒
	double AverageFps() const;

	// 音声 (Begin で読み、終わるまで変えない。音声のスレッドが読む)
	AudioMix::Clip song_;
	std::optional<double> songStart_; // 曲が鳴り始めた譜面上の時刻 (秒)
	double songLength_ = 0;        // 曲の長さ (譜面上の秒。曲なしなら 0)
	float songGain_ = 1;
	double songSpeed_ = 1;
	std::array<SeSource, (int)SoundID::SoundCount> seSources_;
	SeLog se_;
};

} // namespace tmg
