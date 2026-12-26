#include "Play/AutoSounds.h"
#include "Config/GameConfig.h"
#include "Play/PlaySession.h"
#include "Skin/Skin.h"

namespace tmg {

namespace {

bool Earlier(const AutoSounds::Hit& a, const AutoSounds::Hit& b) {
	return a.time != b.time ? a.time < b.time : a.sound < b.sound;
}

} // namespace

bool AutoSounds::TooClose(double time) const {
	const double gap = kRollGap * session_.chart.PlaySpeed;
	return std::any_of(rollTimes_.begin(), rollTimes_.end(), [&](double other) { return std::abs(other - time) < gap && !Same(other, time); });
}

void AutoSounds::Plan(std::vector<Hit>& hits) {
	const ChartData& chart = session_.chart;
	// (叩いた時刻を過ぎて残っているもの: 1 回のゲーム処理で 2 打以上になった連打など。もう鳴っている)
	std::erase_if(pending_, [&](const Pending& p) { return p.hit.time < chart.NowTime && !Same(p.hit.time, chart.NowTime); });
	std::erase_if(rollTimes_, [&](double time) { return time < chart.NowTime - 1; });
	std::sort(hits.begin(), hits.end(), Earlier);

	std::vector<Pending> next;
	next.reserve(hits.size());
	size_t old = 0;
	const auto drop = [&](const Pending& p) {
		if (p.reservation == 0 || p.hit.time <= chart.NowTime) { return; }
		skin_.CancelSe(p.hit.sound, p.reservation);
		if (p.hit.roll) { std::erase(rollTimes_, p.hit.time); }
	};
	// 前に渡した分と、時刻の順に突き合わせる: 同じ 1 打はそのまま、無くなったものは取りやめる
	std::vector<Hit> added;
	for (const Hit& hit : hits) {
		while (old < pending_.size() && pending_[old].hit.time < hit.time && !Same(pending_[old].hit.time, hit.time)) { drop(pending_[old++]); }
		size_t match = old;
		while (match < pending_.size() && Same(pending_[match].hit.time, hit.time) && pending_[match].hit.sound != hit.sound) { ++match; }
		if (match < pending_.size() && Same(pending_[match].hit.time, hit.time)) {
			next.push_back(pending_[match]);
			pending_.erase(pending_.begin() + (std::ptrdiff_t)match);
		}
		else { added.push_back(hit); }
	}
	for (; old < pending_.size(); ++old) { drop(pending_[old]); }
	for (const Hit& hit : added) {
		Pending pending{ hit };
		if (!hit.roll || !TooClose(hit.time)) {
			// (音量は、その音符の時刻のもの。.tmg の #CHANGESEVOL)
			const double percent = config_.ChartHeaderSound ? chart.SeVolumeAt(hit.time) : chart.HeaderSeVolume;
			pending.reservation = skin_.ReserveSe(hit.sound, chart.NowClock.RealTimeOf(hit.time), config_.SeVolume255(percent));
			if (pending.reservation == 0) { continue; } // (予約できない: 叩いたときに鳴らす)
			if (hit.roll) { rollTimes_.push_back(hit.time); }
		}
		next.push_back(pending);
	}
	std::sort(next.begin(), next.end(), [](const Pending& a, const Pending& b) { return Earlier(a.hit, b.hit); });
	pending_ = std::move(next);
}

bool AutoSounds::Take(double time, SoundID sound) {
	const auto found = std::find_if(pending_.begin(), pending_.end(), [&](const Pending& p) { return p.hit.sound == sound && Same(p.hit.time, time); });
	if (found == pending_.end()) { return false; }
	pending_.erase(found);
	return true;
}

void AutoSounds::Cancel() {
	for (const Pending& pending : pending_) {
		if (pending.reservation != 0) { skin_.CancelSe(pending.hit.sound, pending.reservation); }
	}
	pending_.clear();
	rollTimes_.clear();
}

} // namespace tmg
