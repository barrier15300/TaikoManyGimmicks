#pragma once
#include "Platform.h"
#include "Skin/SkinTypes.h"

namespace tmg {

// 録画の書き出し中に鳴らした効果音 (Skin::PlaySe が鳴らす代わりにここへ記録する。後で動画の音声に混ぜる)
class SeLog {
public:
	class Event {
	public:
		double time = 0; // 譜面上の時刻 (秒)
		SoundID id = SoundID::GAME_SOUND_DON;
	};

	void Clear() { events_.clear(); now_ = 0; }
	// 今の時刻 (書き出しのゲーム処理 1 回ごとに設定する)
	void SetNow(double time) { now_ = time; }
	void Add(SoundID id) { events_.push_back(Event{ now_, id }); }
	const std::vector<Event>& Events() const { return events_; }

private:
	double now_ = 0;
	std::vector<Event> events_;
};

} // namespace tmg
