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
	// スキンの要素が鳴らした音 1 つ (ファイルごと)
	class SkinSource {
	public:
		std::string path;
		int voices = 1;
		std::vector<double> ends; // 鳴っていることにしている声の終わり (譜面上の時刻。古い順。繰り返すものは無限大)
	};

	void Clear() {
		events_.clear();
		skinSources_.clear();
		now_ = 0;
	}
	// 今の時刻 (書き出しのゲーム処理 1 回ごとに設定する)
	void SetNow(double time) { now_ = time; }
	// 動画の 1 秒が譜面上の何秒か (再生速度。スキンの音が鳴り終わる時刻を決めるのに使う)
	void SetTimeScale(double scale) { timeScale_ = scale > 0 ? scale : 1; }
	void Add(SoundID id, int volume255) { events_.push_back(Event{ now_, id, volume255 }); }
	// スキンの要素が音を鳴らした (seconds: 音の長さ (秒)。同時に鳴らせる数 voices を超えたら、いちばん古い声が止まる)
	void PlaySkinSound(const std::string& path, int voices, double seconds, int volume255, double speed, bool loop) {
		const int index = SkinSourceOf(path, voices);
		SkinSource& source = skinSources_[(size_t)index];
		if ((int)source.ends.size() >= source.voices) { source.ends.erase(source.ends.begin()); }
		source.ends.push_back(loop ? std::numeric_limits<double>::infinity() : now_ + seconds / speed * timeScale_);
		Event event{ now_, SoundID::GAME_SOUND_DON, volume255 };
		event.skinSound = index;
		event.speed = speed;
		event.loop = loop;
		events_.push_back(event);
	}
	void StopSkinSound(const std::string& path) {
		const auto found = FindSkinSource(path);
		if (found == skinSources_.end() || found->ends.empty()) { return; }
		found->ends.clear();
		Event event{ now_ };
		event.skinSound = (int)(found - skinSources_.begin());
		event.stop = true;
		events_.push_back(event);
	}
	bool SkinSoundPlaying(const std::string& path) const {
		const auto found = std::find_if(skinSources_.begin(), skinSources_.end(), [&](const SkinSource& source) { return source.path == path; });
		return found != skinSources_.end() && std::any_of(found->ends.begin(), found->ends.end(), [&](double end) { return end > now_; });
	}
	const std::vector<Event>& Events() const { return events_; }
	const std::vector<SkinSource>& SkinSources() const { return skinSources_; }

private:
	std::vector<SkinSource>::iterator FindSkinSource(const std::string& path) {
		return std::find_if(skinSources_.begin(), skinSources_.end(), [&](const SkinSource& source) { return source.path == path; });
	}
	int SkinSourceOf(const std::string& path, int voices) {
		const auto found = FindSkinSource(path);
		if (found != skinSources_.end()) { return (int)(found - skinSources_.begin()); }
		skinSources_.push_back(SkinSource{ path, (std::max)(voices, 1), {} });
		return (int)skinSources_.size() - 1;
	}

	double now_ = 0;
	double timeScale_ = 1;
	std::vector<Event> events_;
	std::vector<SkinSource> skinSources_;
};

} // namespace tmg
