#include "Script/SkinSound.h"
#include "App/GameContext.h"
#include "Record/SeLog.h"
#include "Script/SkinElements.h"

namespace tmg {

namespace {

// 録画の書き出し中なら、効果音の記録 (でなければ nullptr)
SeLog* ExportLog(const SkinElements& elements) { return elements.Context().skin.SeLogOf(); }

double ClampVolume(double volume) { return std::isfinite(volume) ? std::clamp(volume, 0.0, 1.0) : 1.0; }
double ClampSpeed(double speed) { return std::isfinite(speed) && speed > 0 ? std::clamp(speed, 0.01, 100.0) : 1.0; }

} // namespace

const ScriptSound* SkinSound::Load(SkinElements& elements, std::string_view relative, int voices) {
	const std::optional<std::string> path = elements.ResolvePath(relative);
	if (!path) { return nullptr; }
	return &elements.Resources().Sound(*path, std::clamp(voices, 1, MaxVoices), elements.Context().config.SeVolume255());
}

void SkinSound::Play(SkinElements& elements, const ScriptSound& sound, double volume, double speed, bool loop) {
	volume = ClampVolume(volume);
	speed = ClampSpeed(speed);
	if (SeLog* log = ExportLog(elements)) {
		// (録画の音声の音量は、設定の効果音の音量 × volume。演奏中の Sound (設定の音量 × 声ごとの volume) と同じ曲線)
		const int volume255 = (int)std::lround(elements.Context().config.SeVolume255() * volume);
		log->PlaySkinSound(sound.path, sound.voices, sound.seconds, volume255, speed, loop);
		return;
	}
	sound.sound.PlayVoice((int)std::lround(255 * volume), speed, loop);
}

void SkinSound::Stop(SkinElements& elements, const ScriptSound& sound) {
	if (SeLog* log = ExportLog(elements)) {
		log->StopSkinSound(sound.path, sound.voices);
		return;
	}
	sound.sound.Stop();
}

bool SkinSound::Playing(SkinElements& elements, const ScriptSound& sound) {
	if (const SeLog* log = ExportLog(elements)) { return log->SkinSoundPlaying(sound.path, sound.voices); }
	return sound.sound.IsPlaying();
}

} // namespace tmg
