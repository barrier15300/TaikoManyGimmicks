#pragma once
#include "Platform.h"
#include "Skin/SkinTypes.h"

namespace tmg {

// 録画の書き出し中に鳴らした効果音 (Skin::PlaySe が鳴らす代わりにここへ記録する。後で動画の音声に混ぜる)
// スキンの要素が鳴らす音 (SkinSound) も記録する。その音が鳴っているかどうかも、ここで決める (本当には鳴らさないので)
class SeLog {
public:
	class Event {
	public:
		double time = 0; // 譜面上の時刻 (秒)
		SoundID id = SoundID::GAME_SOUND_DON;
		int volume255 = 255; // 鳴らしたときの音量 (.tmg の #CHANGESEVOL で演奏中に変わる)
		// スキンの要素が鳴らした音 (SkinSources() の番号。-1 なら id の効果音)
		int skinSound = -1;
		double speed = 1;  // (スキンの音) 速さの倍率
		bool loop = false; // (スキンの音) 繰り返す
		bool stop = false; // (スキンの音) 鳴らすのではなく、鳴っている声を全部止める
	};
	// スキンの要素が鳴らした音 1 つ (ファイルと、同時に鳴らせる数ごと。演奏中の Sound と同じ分け方: ScriptResources::Sound)
	class SkinSource {
	public:
		std::string path;
		int voices = 1;
		std::vector<double> ends; // 鳴っている声の終わり (譜面上の時刻。鳴らした順。繰り返すものは無限大)
	};

	// 今の時刻 (書き出しのゲーム処理 1 回ごとに設定する)
	void SetNow(double time) { now_ = time; }
	// 動画の 1 秒が譜面上の何秒か (再生速度。スキンの音が鳴り終わる時刻を決めるのに使う)
	void SetTimeScale(double scale) { timeScale_ = scale > 0 ? scale : 1; }
	void Add(SoundID id, int volume255) { events_.push_back(Event{ now_, id, volume255 }); }
	// スキンの要素が音を鳴らした (seconds: 音の長さ (秒)。鳴っている声が voices 個あれば、いちばん前に鳴らした声が止まる)
	void PlaySkinSound(const std::string& path, int voices, double seconds, int volume255, double speed, bool loop) {
		const int index = SkinSourceOf(path, voices);
		SkinSource& source = skinSources_[(size_t)index];
		std::erase_if(source.ends, [&](double end) { return end <= now_; }); // 鳴り終わった声は空いている (数えない)
		if ((int)source.ends.size() >= source.voices) { source.ends.erase(source.ends.begin()); }
		source.ends.push_back(loop ? std::numeric_limits<double>::infinity() : now_ + seconds / speed * timeScale_);
		Event event{ now_, SoundID::GAME_SOUND_DON, volume255 };
		event.skinSound = index;
		event.speed = speed;
		event.loop = loop;
		events_.push_back(event);
	}
	void StopSkinSound(const std::string& path, int voices) {
		const int index = FindSkinSource(path, voices);
		if (index < 0 || skinSources_[(size_t)index].ends.empty()) { return; }
		skinSources_[(size_t)index].ends.clear();
		Event event{ now_ };
		event.skinSound = index;
		event.stop = true;
		events_.push_back(event);
	}
	bool SkinSoundPlaying(const std::string& path, int voices) const {
		const int index = FindSkinSource(path, voices);
		return index >= 0 && std::ranges::any_of(skinSources_[(size_t)index].ends, [&](double end) { return end > now_; });
	}
	const std::vector<Event>& Events() const { return events_; }
	const std::vector<SkinSource>& SkinSources() const { return skinSources_; }

private:
	// skinSources_ の番号 (無ければ -1)
	int FindSkinSource(const std::string& path, int voices) const {
		const auto found = std::ranges::find_if(skinSources_, [&](const SkinSource& source) { return source.voices == voices && source.path == path; });
		return found != skinSources_.end() ? (int)(found - skinSources_.begin()) : -1;
	}
	int SkinSourceOf(const std::string& path, int voices) {
		if (const int index = FindSkinSource(path, voices); index >= 0) { return index; }
		skinSources_.push_back(SkinSource{ path, voices, {} });
		return (int)skinSources_.size() - 1;
	}

	double now_ = 0;
	double timeScale_ = 1;
	std::vector<Event> events_;
	std::vector<SkinSource> skinSources_;
};

} // namespace tmg
