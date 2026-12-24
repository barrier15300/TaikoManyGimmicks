#include "Record/RecordSession.h"
#include "Record/Replay.h"
#include "Chart/ChartData.h"
#include "Config/GameConfig.h"
#include "Core/FadeController.h"
#include "Core/FixedText.h"
#include "Record/RecordContainers.h"
#include "Skin/Skin.h"
#include "Util/Encoding.h"

namespace tmg {

std::string RecordSession::Message() const {
	std::lock_guard<std::mutex> lock(mutex_);
	return message_;
}

void RecordSession::AppendMessage(const std::string& text) {
	std::lock_guard<std::mutex> lock(mutex_);
	message_ += text;
}

void RecordSession::WriteHistory() const {
	if (folder_.empty()) { return; }
	const std::string stamp = Replay::Now("%Y-%m-%d %H:%M:%S");
	std::string message = Message();
	std::replace(message.begin(), message.end(), '\n', ' '); // 1 回分を 1 行にする
	std::replace(message.begin(), message.end(), '\r', ' ');
	std::ofstream log(folder_ / L"record.log", std::ios::out | std::ios::app | std::ios::binary);
	log << stamp << "  " << message << "\n";
	sys::Log("record: " + message);
}

void RecordSession::Reset(const GameConfig& config, const Skin& skin) {
	Cancel();
	{
		std::lock_guard<std::mutex> lock(mutex_);
		message_.clear();
	}
	phase_ = Phase::Idle;
	canceled_ = false;
	stop_ = false;
	frame_ = 0;
	ended_ = false;
	endFrame_ = 0;
	songStarted_ = false;
	songStart_ = 0;
	se_.Clear();
	{
		std::lock_guard<std::mutex> lock(frameMutex_);
		freeFrames_.clear();
		readyFrames_.clear();
		videoClosed_ = false;
		videoFailed_ = false;
		videoError_.clear();
	}
	{
		std::lock_guard<std::mutex> lock(soundMutex_);
		pendingSounds_.clear();
		audioKnownSec_ = 0;
		audioNotifiedSec_ = 0;
		audioClosed_ = false;
		audioDurationSec_ = 0;
		audioFailed_ = false;
		audioError_.clear();
	}
	seHanded_ = 0;
	songHanded_ = false;
	songStop_.reset();
	songStopHanded_ = false;
	pendingCaptures_.clear();
	nextCapture_ = 0;

	width_ = skin.ScreenX;
	height_ = skin.ScreenY;
	calmPreview_ = RenderTarget(); // (前の録画の画と大きさを残さない)
	calmStarted_ = false;
	fps_ = std::clamp(config.RecordFps, 1, 240);
	speed_ = config.SongPlaySpeed > 0 ? config.SongPlaySpeed : 1;
	seSpeed_ = config.SePlaySpeed() > 0 ? config.SePlaySpeed() : 1;
	tick_ = 0.0005 * speed_; // ゲーム処理は実時間 0.5ms ごと (演奏中のゲーム処理より粗いが、判定の時刻のずれは 0.5ms 以内)
}

void RecordSession::LoadSong(const ChartData& chart) {
	// 長さは演奏画面と同じく読み込んだ曲 (Sound) から (曲が終わると演奏が終わる)。音声は別に読む
	// 音の出力を開けない環境 (音の装置が無い・リモートデスクトップなど) では Sound が無効になるが、
	// 録画の音声は装置と関係なく作れるので、曲のファイルを読めたらその長さを使う
	songLength_ = 0;
	if (chart.Song.sound.IsValid() && chart.Song.frequency > 0) {
		songLength_ = (double)chart.Song.sound.TotalSamples() / chart.Song.frequency;
	}
	song_ = AudioMix::Clip();
	if (!chart.SongPath.empty() && AudioMix::Load(chart.SongPath, song_) && songLength_ <= 0) {
		songLength_ = song_.Seconds();
	}
	songGain_ = AudioMix::GainOf(chart.SongVolume255);
	songSpeed_ = speed_; // 曲の周波数は再生速度の倍 (ChartSetup::FinishSong)
}

bool RecordSession::Begin(const GameConfig& config, const VideoEncoders::Choice& video, const Skin& skin, const ChartData& chart, bool replay) {
	Reset(config, skin);
	// 実際の再生速度 (曲の周波数を整数に丸めた分だけ設定の値からずれる。演奏の時計と同じ値を使う)
	if (chart.PlaySpeed > 0) {
		speed_ = chart.PlaySpeed;
		tick_ = 0.0005 * speed_;
	}
	se_.SetTimeScale(speed_); // (スキンの要素の音が鳴り終わる、譜面上の時刻を決める)
	replay_ = replay;

	// ---- 出力先: <RecordFolder>/<曲名> <日時>.<拡張子> ----
	std::error_code error;
	std::filesystem::path folder = Encoding::ToPath(config.RecordFolder.empty() ? std::string("Recordings") : config.RecordFolder);
	std::filesystem::create_directories(folder, error);
	folder = std::filesystem::absolute(folder, error);
	folder_ = folder;
	const std::string base = Replay::SafeFileName(chart.Title) + " " + Replay::Now("%Y%m%d-%H%M%S");
	const std::string extension = RecordContainers::ExtensionOf(config.RecordExtension);
	output_ = folder / Encoding::ToPath(base + "." + extension);
	videoTemp_ = folder / Encoding::ToPath(base + ".video." + Ffmpeg::VideoExtension(video.encoder));
	audioTemp_ = folder / Encoding::ToPath(base + ".audio.wav");
	ffmpegSettings_ = Ffmpeg::Settings{ config.FfmpegPath, video.encoder, video.args,
		config.RecordAudioEncoder, config.RecordAudioArgs, folder / Encoding::ToPath(base + ".ffmpeg.log") };
	std::filesystem::remove(ffmpegSettings_.logPath, error); // 録画ごとに、動画と同じ名前で残す

	LoadSong(chart);

	// ---- 効果音: 今の周波数・音量・同時に鳴らせる数 ----
	for (int i = 0; i < (int)SoundID::SoundCount; ++i) {
		const SoundData& data = skin.Sound((SoundID)i);
		SeSource& source = seSources_[i];
		source = SeSource();
		AudioMix::Load(data.path, source.clip);
		const int frequency = data.sound.Frequency();
		// 鳴らせない (音の出力を開けない) ときは Sound に周波数が無いので、Skin::ApplySePlaySpeed と同じ速さにする
		const SoundID id = (SoundID)i;
		const bool followsPlaySpeed = id == SoundID::GAME_SOUND_DON || id == SoundID::GAME_SOUND_KA || id == SoundID::GAME_SOUND_BALLOON;
		source.speed = data.frequency > 0 && frequency > 0 ? (double)frequency / data.frequency : (followsPlaySpeed ? seSpeed_ : 1);
		source.buffers = (std::max)(data.bufferNum, 1);
	}

	estimatedSeconds_ = (chart.BlankTime + songLength_) / speed_ + FadeController::DefaultDuration;

	// ---- 描画先・読み取り先・ffmpeg ----
	target_ = RenderTarget::Make(width_, height_, false);
	if (!target_.IsValid()) {
		Fail(lang_.Tr("録画用の画面を作れませんでした"));
		return false;
	}
	std::string message;
	// 画素は読み取ったまま (R, G, B, 未使用) 送る
	if (!encoder_.StartVideo(ffmpegSettings_, width_, height_, fps_, videoTemp_, message, "rgb0")) {
		Fail(message);
		return false;
	}

	// ---- 映像・音声のスレッド ----
	directFrames_ = encoder_.TakesFramesDirectly();
	if (!directFrames_) {
		std::lock_guard<std::mutex> lock(frameMutex_);
		for (size_t i = 0; i < kFrameSlots; ++i) { freeFrames_.emplace_back((size_t)width_ * height_ * 4); }
	}
	videoThread_ = std::thread([this] { VideoWork(); });
	audioThread_ = std::thread([this] { AudioWork(); });

	stats_ = std::getenv("TMG_RECORD_STATS") != nullptr;
	statsDrawNs_ = statsCaptureWaitNs_ = statsSlotWaitNs_ = statsCopyNs_ = 0;
	statsEncodeNs_ = 0;
	renderClock_.Start();
	fpsWindow_.Start();
	fpsWindowFrames_ = 0;
	currentFps_ = 0;
	renderSeconds_ = 0;
	phase_ = Phase::Rendering;
	return true;
}

bool RecordSession::UpdateSong(double blankTime, double now) {
	// 曲は BlankTime の時点から鳴る (遅れても BlankTime から数える。PlayingScene の SongSync と同じ考え方)。
	// (前は BlankTime から 128ms の間に通ったときだけ鳴らしていたので、再生速度がとても大きいと窓を飛び越えて鳴らなかった)
	if (!songStarted_ && songLength_ > 0 && blankTime < now) {
		songStarted_ = true;
		songStart_ = blankTime;
	}
	return songStarted_ && now - songStart_ < songLength_ && !(songStop_ && now >= *songStop_);
}

void RecordSession::StopSong(double now) {
	std::lock_guard<std::mutex> lock(soundMutex_);
	if (!songStop_) { songStop_ = now; }
}

void RecordSession::MarkEnded() {
	if (ended_) { return; }
	ended_ = true;
	endFrame_ = frame_;
}

void RecordSession::RenderFrame(const std::function<void()>& draw) {
	if (phase_ != Phase::Rendering) { return; }
	// 映像・音声のスレッドが失敗していれば、ほかも止めて理由を出す
	if (const std::string error = WorkerError(); !error.empty()) {
		AbortRender(error);
		return;
	}
	const long long fadeFrames = (std::max)(1ll, (long long)std::ceil(FadeController::DefaultDuration * fps_));
	const long long drawStart = stats_ ? Clock::NowNs() : 0;
	target_.BeginDraw();
	gfx::Clear();
	draw();
	if (ended_) {
		// 演奏画面を出るときと同じく黒へフェードアウトする
		const int alpha = (int)std::clamp(255. * (double)(frame_ - endFrame_ + 1) / fadeFrames, 0., 255.);
		gfx::SetBlend(gfx::Blend::Alpha, alpha);
		gfx::DrawBox(0, 0, width_, height_, Rgb(0, 0, 0));
		gfx::SetBlend(gfx::Blend::Normal);
	}
	std::string captureError;
	if (stats_) { statsDrawNs_ += Clock::NowNs() - drawStart; }
	const bool captured = CaptureFrame(captureError);
	target_.EndDraw();
	if (!captured) {
		AbortRender(captureError);
		return;
	}
	++frame_;
	HandOverSounds(false);
	// 生成 FPS: 0.5 秒ごとに、その間に送ったフレーム数から求める
	++fpsWindowFrames_;
	if (const double window = fpsWindow_.Elapsed(); window >= kFpsWindow) {
		currentFps_ = fpsWindowFrames_ / window;
		fpsWindow_.Start();
		fpsWindowFrames_ = 0;
	}
	if (ended_ && frame_ - endFrame_ >= fadeFrames) {
		if (!FlushCaptures(captureError)) {
			AbortRender(captureError);
			return;
		}
		StartFinishing();
	}
}

bool RecordSession::CaptureFrame(std::string& error) {
	if (pendingCaptures_.size() >= kCaptureDepth && !DeliverOldestCapture(error, true)) { return false; }
	const size_t slot = nextCapture_;
	nextCapture_ = (nextCapture_ + 1) % kCaptureDepth;
	if (!captures_[slot].Begin(width_, height_)) {
		error = lang_.Tr("描いた画面を読み取れませんでした");
		return false;
	}
	pendingCaptures_.push_back(slot);
	return true;
}

bool RecordSession::FlushCaptures(std::string& error) {
	while (!pendingCaptures_.empty()) {
		if (!DeliverOldestCapture(error, false)) { return false; }
	}
	return true;
}

bool RecordSession::DeliverOldestCapture(std::string& error, bool timed) {
	const size_t oldest = pendingCaptures_.front();
	pendingCaptures_.pop_front();
	const bool measure = timed && stats_;
	const long long waitStart = measure ? Clock::NowNs() : 0;
	const PixelView frame = captures_[oldest].Wait();
	if (measure) { statsCaptureWaitNs_ += Clock::NowNs() - waitStart; }
	if (frame.Empty() || frame.Width() != width_ || frame.Height() != height_) {
		error = lang_.Tr("描いた画面を読み取れませんでした");
		return false;
	}
	return DeliverFrame(frame, error);
}

bool RecordSession::DeliverFrame(const PixelView& frame, std::string& error) {
	if (QueueFrame(frame)) { return true; }
	// ffmpeg が先に終わった (エンコーダの指定が違うなど): 映像のスレッドが終了コードと出力から理由を出している
	error = WorkerError();
	if (error.empty()) { error = lang_.Tr("ffmpeg が途中で終わりました"); }
	return false;
}

double RecordSession::AverageFps() const {
	const double seconds = phase_ == Phase::Rendering ? renderClock_.Elapsed() : renderSeconds_;
	return seconds > 0 ? frame_ / seconds : 0;
}

// ------------------------------------------------------------
// 映像・音声のスレッドとの受け渡し (メインスレッド)
// ------------------------------------------------------------

bool RecordSession::QueueFrame(const PixelView& frame) {
	if (frame.Empty()) { return false; }
	if (directFrames_) {
		// エンコーダが自分の置き場に写して GPU に送る (置き場が全部使われていれば空くまで待つ)
		if (stop_) { return false; }
		const long long copyStart = stats_ ? Clock::NowNs() : 0;
		const bool written = encoder_.WriteFrame(frame);
		if (stats_) { statsCopyNs_ += Clock::NowNs() - copyStart; }
		if (!written && !stop_) { VideoFailed(encoder_.VideoError()); }
		return written;
	}
	std::vector<unsigned char> buffer;
	{
		// 置き場が全部使われていれば、映像のスレッドが 1 枚送り終えるまで待つ (ffmpeg より速く描きすぎない)
		const long long waitStart = stats_ ? Clock::NowNs() : 0;
		std::unique_lock<std::mutex> lock(frameMutex_);
		frameCv_.wait(lock, [this] { return stop_ || !freeFrames_.empty(); });
		if (stop_) { return false; }
		buffer = std::move(freeFrames_.back());
		freeFrames_.pop_back();
		if (stats_) { statsSlotWaitNs_ += Clock::NowNs() - waitStart; }
	}
	const long long copyStart = stats_ ? Clock::NowNs() : 0;
	// 1 行の余り (pitch > 幅 × 4) を詰めて写す
	buffer.resize(frame.RowBytes() * (size_t)frame.Height());
	frame.CopyPacked(buffer);
	if (stats_) { statsCopyNs_ += Clock::NowNs() - copyStart; }
	{
		std::lock_guard<std::mutex> lock(frameMutex_);
		readyFrames_.push_back(std::move(buffer));
	}
	frameCv_.notify_all();
	return true;
}

void RecordSession::HandOverSounds(bool final) {
	bool notify = false;
	{
		std::lock_guard<std::mutex> lock(soundMutex_);
		if (songStarted_ && !songHanded_) {
			songHanded_ = true;
			if (song_.Frames() > 0) { pendingSounds_.push_back(SoundStart{ songStart_ / speed_, kSongId }); }
		}
		if (songHanded_ && songStop_ && !songStopHanded_) {
			songStopHanded_ = true;
			pendingSounds_.push_back(SoundStart{ *songStop_ / speed_, kSongStopId });
		}
		// 効果音は譜面上の時刻で記録してある。動画の時刻は再生速度で割ったもの
		const auto& events = se_.Events();
		for (; seHanded_ < events.size(); ++seHanded_) {
			const SeLog::Event& event = events[seHanded_];
			SoundStart sound{ event.time / speed_, (int)event.id, event.volume255 };
			if (event.skinSound >= 0) {
				const SeLog::SkinSource& source = se_.SkinSources()[(size_t)event.skinSound];
				sound.id = kSkinSoundId;
				sound.skinSound = event.skinSound;
				sound.path = source.path;
				sound.voices = source.voices;
				sound.speed = event.speed;
				sound.loop = event.loop;
				sound.stop = event.stop;
			}
			pendingSounds_.push_back(std::move(sound));
		}
		if (final) {
			audioClosed_ = true;
			audioDurationSec_ = VideoSeconds();
			notify = true;
		}
		else {
			// 描いたフレームの時刻までの音は渡した (この後のゲーム処理で鳴る音は、それより後の時刻)。
			// 時刻の割り算の丸めで次のフレームの音がわずかに前になっても混ぜ損ねないよう、1 フレーム分手前までにしておく
			audioKnownSec_ = (std::max)(0.0, (double)(frame_ - 2) / fps_);
			// 音声のスレッドは 1 秒分たまるごとに起こす
			if (audioKnownSec_ - audioNotifiedSec_ >= 1.0) {
				audioNotifiedSec_ = audioKnownSec_;
				notify = true;
			}
		}
	}
	if (notify) { soundCv_.notify_all(); }
}

std::string RecordSession::WorkerError() const {
	{
		std::lock_guard<std::mutex> lock(frameMutex_);
		if (videoFailed_) { return videoError_; }
	}
	std::lock_guard<std::mutex> lock(soundMutex_);
	if (audioFailed_) { return audioError_; }
	return "";
}

void RecordSession::StopWorkers() {
	stop_ = true;
	encoder_.Abort(); // ffmpeg を止める (フレームを送っている・まとめているところもすぐ戻る)
	WakeVideo();
	WakeAudio();
	if (worker_.joinable()) { worker_.join(); } // (仕上げのスレッドは映像・音声のスレッドの終わりを待ってから戻る)
	JoinMediaThreads();
	// 描画のスレッドから直接フレームを渡すエンコーダ (Vulkan Video) は、ここで閉じる (出力ファイルを閉じてから消せるように。VideoWork)
	if (directFrames_) { encoder_.WaitVideo(); }
}

void RecordSession::JoinMediaThreads() {
	if (videoThread_.joinable()) { videoThread_.join(); }
	if (audioThread_.joinable()) { audioThread_.join(); }
}

void RecordSession::WakeVideo() {
	{ std::lock_guard<std::mutex> lock(frameMutex_); }
	frameCv_.notify_all();
}

void RecordSession::WakeAudio() {
	{ std::lock_guard<std::mutex> lock(soundMutex_); }
	soundCv_.notify_all();
}

void RecordSession::AbortRender(const std::string& error) {
	StopWorkers();
	RemoveTemporaries();
	Fail(error);
}

void RecordSession::StartFinishing() {
	renderSeconds_ = renderClock_.Elapsed();
	phase_ = Phase::Finishing;
	{
		std::lock_guard<std::mutex> lock(frameMutex_);
		videoClosed_ = true;
	}
	frameCv_.notify_all();
	HandOverSounds(true);
	worker_ = std::thread([this] { FinishWork(); });
}

// ------------------------------------------------------------
// スレッド (描画・音の出力は使わない)
// ------------------------------------------------------------

// 映像: 描いたフレームを順に ffmpeg へ送る。最後のフレームの後は ffmpeg が書き終えるのを待つ
void RecordSession::VideoWork() {
	if (directFrames_) {
		// フレームは描画のスレッドが直接渡す。ここでは終わりを待って、エンコードを終える
		{
			std::unique_lock<std::mutex> lock(frameMutex_);
			frameCv_.wait(lock, [this] { return stop_ || videoClosed_; });
		}
		if (!stop_) {
			std::string error;
			if (!encoder_.FinishVideo(error) && !stop_) { VideoFailed(error); }
			return;
		}
		// 取り消し・音声の失敗: エンコーダには触らずに戻る。描画のスレッドがまだ WriteFrame の途中かもしれないので、
		// 閉じるのは描画のスレッドが StopWorkers でこのスレッドを待ってから (ここで閉じると、使っている最中のエンコーダを消してしまう)
		return;
	}
	for (;;) {
		std::vector<unsigned char> frame;
		{
			std::unique_lock<std::mutex> lock(frameMutex_);
			frameCv_.wait(lock, [this] { return stop_ || !readyFrames_.empty() || videoClosed_; });
			if (stop_) { break; }
			if (readyFrames_.empty()) {
				// 全部送った: 入力を閉じて、エンコードが終わるのを待つ
				lock.unlock();
				std::string error;
				if (!encoder_.FinishVideo(error) && !stop_) { VideoFailed(error); }
				return;
			}
			frame = std::move(readyFrames_.front());
			readyFrames_.pop_front();
		}
		const long long encodeStart = stats_ ? Clock::NowNs() : 0;
		const bool written = encoder_.WriteFrame(PixelView(frame, width_, height_, width_ * 4));
		if (stats_) { statsEncodeNs_ += Clock::NowNs() - encodeStart; }
		{
			std::lock_guard<std::mutex> lock(frameMutex_);
			freeFrames_.push_back(std::move(frame));
		}
		frameCv_.notify_all();
		if (!written) {
			if (stop_) { break; }
			// ffmpeg が先に終わった (エンコーダの指定が違うなど): 終了コードと出力から理由を出す
			std::string error;
			if (encoder_.FinishVideo(error)) { error = lang_.Tr("ffmpeg が途中で終わりました"); }
			if (!stop_) { VideoFailed(error); }
			return;
		}
	}
	// 取り消し・音声の失敗: ffmpeg を止めて、終わるのを待つ (出力ファイルを閉じさせてから消すため)
	encoder_.Abort();
	encoder_.WaitVideo();
}

// 音声: 受け取った曲と効果音を、鳴らしたはずの動画の時刻に置いて、分かったところまで混ぜて WAV に書く
// (譜面上の時刻 0 = 動画の 0 秒、譜面上の時刻は再生速度の倍で進む)
void RecordSession::AudioWork() {
	AudioMix::WavWriter wav;
	std::string error;
	if (!wav.Open(audioTemp_, kAudioRate, error)) {
		AudioFailed(error);
		return;
	}
	// 効果音ごとに、鳴っている (同時に鳴らせる数の中の) 音の番号 (古い順)
	std::array<std::deque<size_t>, (int)SoundID::SoundCount> playing;
	std::vector<SoundStart> sounds;
	std::optional<size_t> songVoice; // 曲の音の番号 (止めるときに使う)
	std::map<int, SkinSource> skinSources; // スキンの要素の音 (初めて鳴らすときに読む。SeLog::SkinSources() の番号ごと)
	double handledSec = 0; // 前に受け取った audioKnownSec_
	for (;;) {
		double knownSec = 0;
		bool closed = false;
		double durationSec = 0;
		{
			std::unique_lock<std::mutex> lock(soundMutex_);
			soundCv_.wait(lock, [&] { return stop_ || audioClosed_ || audioNotifiedSec_ > handledSec; });
			if (stop_) { break; }
			sounds.swap(pendingSounds_);
			knownSec = audioKnownSec_;
			closed = audioClosed_;
			durationSec = audioDurationSec_;
		}
		handledSec = knownSec;

		std::stable_sort(sounds.begin(), sounds.end(), [](const SoundStart& a, const SoundStart& b) { return a.sec < b.sec; });
		for (const SoundStart& sound : sounds) {
			AudioMix::Voice voice;
			voice.startSec = sound.sec;
			if (sound.id == kSongId) {
				voice.clip = &song_;
				voice.speed = songSpeed_;
				voice.gain = songGain_;
				songVoice = wav.AddVoice(voice);
				continue;
			}
			if (sound.id == kSongStopId) {
				if (songVoice) { wav.SetVoiceEnd(*songVoice, sound.sec); }
				continue;
			}
			if (sound.id == kSkinSoundId) {
				auto [found, added] = skinSources.try_emplace(sound.skinSound);
				SkinSource& source = found->second;
				if (added) {
					AudioMix::Load(sound.path, source.clip);
					source.voices = (std::max)(sound.voices, 1);
				}
				if (sound.stop) {
					for (size_t index : source.playing) { wav.SetVoiceEnd(index, sound.sec); }
					source.playing.clear();
					continue;
				}
				if (source.clip.Frames() == 0) { continue; }
				voice.clip = &source.clip;
				voice.speed = sound.speed;
				voice.gain = AudioMix::GainOf(sound.volume255);
				voice.loop = sound.loop;
				// 同時に鳴らせる数を超えたら、いちばん古い声を止める (演奏中の Sound と同じ)
				if ((int)source.playing.size() >= source.voices) {
					wav.SetVoiceEnd(source.playing.front(), sound.sec);
					source.playing.pop_front();
				}
				source.playing.push_back(wav.AddVoice(voice));
				continue;
			}
			const SeSource& source = seSources_[sound.id];
			if (source.clip.Frames() == 0) { continue; }
			voice.clip = &source.clip;
			voice.speed = source.speed;
			voice.gain = AudioMix::GainOf(sound.volume255);
			// 同時に鳴らせる数を超えたら、いちばん古い音をここで止めて、その分をこの音が使う (Sound も古いものから順に使い回す)
			auto& queue = playing[sound.id];
			if ((int)queue.size() >= source.buffers) {
				wav.SetVoiceEnd(queue.front(), sound.sec);
				queue.pop_front();
			}
			queue.push_back(wav.AddVoice(voice));
		}
		sounds.clear();

		const bool written = closed
			? wav.Finish(AudioMix::WavWriter::FramesOf(durationSec, kAudioRate), stop_, error)
			: wav.MixUntil((unsigned long long)(knownSec * kAudioRate), stop_, error);
		if (!written) {
			if (stop_) { break; }
			AudioFailed(error);
			return;
		}
		if (closed) { return; }
	}
	wav.Close(); // 取り消し・映像の失敗: 書きかけのまま閉じる (消すのは後始末をする側)
}

void RecordSession::VideoFailed(const std::string& message) {
	{
		std::lock_guard<std::mutex> lock(frameMutex_);
		videoFailed_ = true;
		videoError_ = message;
	}
	stop_ = true; // 音声のスレッドも止める
	WakeVideo();
	WakeAudio();
}

void RecordSession::AudioFailed(const std::string& message) {
	{
		std::lock_guard<std::mutex> lock(soundMutex_);
		audioFailed_ = true;
		audioError_ = lang_.Tr(message); // (AudioMix の理由は訳す前の文)
	}
	stop_ = true;
	encoder_.Abort(); // 映像のスレッドが ffmpeg への書き込みや終わりを待っていても戻れるように
	WakeVideo();
}

// 仕上げ: 映像と音声の両方ができるのを待って、ffmpeg でまとめる
void RecordSession::FinishWork() {
	JoinMediaThreads();
	if (canceled_) { return; } // 後始末は Cancel がする
	if (stats_ && frame_ > 0) {
		auto perFrame = [this](long long ns) { return ns / 1e3 / frame_; };
		std::fprintf(stderr, "[record stats] %lld frames, us/frame: draw %.1f, capture wait %.1f, slot wait %.1f, copy %.1f | encoder (video thread) %.1f, total %.1f s\n",
			frame_, perFrame(statsDrawNs_), perFrame(statsCaptureWaitNs_), perFrame(statsSlotWaitNs_), perFrame(statsCopyNs_), perFrame(statsEncodeNs_.load()), renderSeconds_);
		std::fflush(stderr);
	}

	std::string error = WorkerError();
	if (error.empty() && !encoder_.Mux(videoTemp_, audioTemp_, output_, error)) {
		if (canceled_) { return; }
		std::error_code fsError;
		std::filesystem::remove(output_, fsError); // まとめかけの出力
	}
	if (canceled_) { return; }
	RemoveTemporaries();
	if (!error.empty()) {
		Fail(error);
		return;
	}
	{
		std::lock_guard<std::mutex> lock(mutex_);
		message_ = lang_.Format("録画を保存しました: {0} ({1} フレームを {2} 秒で生成、平均 {3} fps)",
			Encoding::FromPath(output_), frame_, std::format("{:.1f}", renderSeconds_), std::format("{:.1f}", AverageFps()));
	}
	phase_ = Phase::Done;
}

void RecordSession::Fail(const std::string& message) {
	{
		std::lock_guard<std::mutex> lock(mutex_);
		message_ = lang_.Format("録画できませんでした: {0}", message);
	}
	phase_ = Phase::Failed;
}

void RecordSession::RemoveTemporaries() const {
	std::error_code error;
	if (!videoTemp_.empty()) { std::filesystem::remove(videoTemp_, error); }
	if (!audioTemp_.empty()) { std::filesystem::remove(audioTemp_, error); }
}

void RecordSession::Cancel() {
	const Phase phase = phase_;
	const bool active = phase == Phase::Rendering || phase == Phase::Finishing;
	if (active) { canceled_ = true; }
	// ffmpeg を止め、音声の書き出しを途中でやめさせて、すべてのスレッドの終わりを待つ (どれもすぐ戻る)
	StopWorkers();
	if (active) {
		// (仕上げとちょうど行き違って保存し終えていても、取り消したので消す)
		RemoveTemporaries();
		std::error_code error;
		if (!output_.empty()) { std::filesystem::remove(output_, error); } // 書きかけ
		if (!ffmpegSettings_.logPath.empty()) { std::filesystem::remove(ffmpegSettings_.logPath, error); } // (やめた録画の ffmpeg のログ)
		phase_ = Phase::Idle;
	}
}

void RecordSession::DrawPreview(int screenW, int screenH, int mode) {
	// 書き出しは実時間より何倍も速いので、描いたフレームをそのまま出すと色の変化が詰まって激しく点滅する (光過敏の人には危ない)。
	// 控えめ (1): 0.5 秒に 1 回だけ、描いたフレームを 25% の濃さで前の画に重ね (変化が 2 秒ほどかけてゆっくり見える)、暗くして出す
	constexpr double kCalmInterval = 0.5; // 混ぜる間隔 (秒。1 秒に 2 回まで)
	constexpr int kCalmBlend = 64;        // 混ぜる濃さ (0..255)
	constexpr int kCalmDim = 120;         // 上に重ねる黒の濃さ (0..255。明るさの差も小さくする)
	if (target_.IsValid() && frame_ > 0) {
		if (mode >= 2) {
			target_.DrawExtend(0, 0, (float)screenW, (float)screenH);
		}
		else if (mode == 1) {
			if (!calmPreview_.IsValid()) {
				calmPreview_ = RenderTarget::Make(width_, height_, false);
				calmStarted_ = false;
			}
			if (calmPreview_.IsValid()) {
				if (!calmStarted_ || calmClock_.Elapsed() >= kCalmInterval) {
					calmPreview_.BeginDraw();
					// 最初は黒から始める (いきなり明るい画を出さない)
					if (!calmStarted_) { calmPreview_.Fill(0, 0, 0, 255); }
					gfx::SetBlend(gfx::Blend::Alpha, kCalmBlend);
					target_.DrawExtend(0, 0, (float)width_, (float)height_);
					gfx::SetBlend(gfx::Blend::Normal);
					calmPreview_.EndDraw();
					calmStarted_ = true;
					calmClock_.Start();
				}
				calmPreview_.DrawExtend(0, 0, (float)screenW, (float)screenH);
				gfx::SetBlend(gfx::Blend::Alpha, kCalmDim);
				gfx::DrawBox(0, 0, screenW, screenH, Rgb(0, 0, 0));
				gfx::SetBlend(gfx::Blend::Normal);
			}
		}
		// (0: 出さない。背景は Clear の黒のまま)
	}

	// 下の帯: 何をしているか・進み具合
	const int bandHeight = 44;
	gfx::SetBlend(gfx::Blend::Alpha, 200);
	gfx::DrawBox(0, screenH - bandHeight, screenW, screenH, Rgb(0, 0, 0));
	gfx::SetBlend(gfx::Blend::Normal);

	const unsigned int white = Rgb(255, 255, 255);
	FixedText<512> line;
	double fraction = 0;
	switch (phase_.load()) {
	case Phase::Rendering:
		// 生成 FPS (直近 / 平均) と、動画の 1 秒を何倍の速さで作れているか
		line.Format("%s", lang_.Format("● 録画を書き出し中 ({0})  {1} / {2} 秒  {3} フレーム  生成 {4} fps (平均 {5} fps, {6} 倍速)   [Esc で中止]",
			lang_.Tr(replay_ ? "演奏データから" : "オート演奏"), std::format("{:.1f}", VideoSeconds()), std::format("{:.1f}", estimatedSeconds_), frame_,
			std::format("{:.1f}", currentFps_), std::format("{:.1f}", AverageFps()), std::format("{:.2f}", AverageFps() / fps_)).c_str());
		fraction = estimatedSeconds_ > 0 ? VideoSeconds() / estimatedSeconds_ : 0;
		break;
	case Phase::Finishing:
		line.Format("%s", lang_.Tr("● 仕上げ中 (映像のエンコードと音声の合成を待って、まとめています)...   [Esc で中止]").c_str());
		fraction = 1;
		break;
	default:
		line.Format("%s", Message().c_str());
		fraction = 1;
		break;
	}
	gfx::DrawString(8, screenH - bandHeight + 6, line.c_str(), white);
	const int barWidth = screenW - 16;
	gfx::DrawBox(8, screenH - 14, 8 + barWidth, screenH - 8, Rgb(96, 96, 96));
	gfx::DrawBox(8, screenH - 14, 8 + (int)(barWidth * std::clamp(fraction, 0.0, 1.0)), screenH - 8, Rgb(255, 64, 64));
}

} // namespace tmg
