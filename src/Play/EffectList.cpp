#include "Play/EffectList.h"

namespace tmg {

void EffectList::Clear() {
	effects_.clear();
	times_.clear();
	byTime_.clear();
	order_.clear();
}

void EffectList::Finish(Order order) {
	kind_ = order;
	if (kind_ == Order::None) { return; }
	std::vector<NoteIndex::Step> sorted;
	sorted.reserve(effects_.size());
	for (const Effect& effect : effects_) { sorted.push_back({ effect.time, effect.note, (int)sorted.size() }); }
	NoteIndex::SortSteps(sorted);
	for (const NoteIndex::Step& step : sorted) { byTime_.push_back(step.index); }
	order_ = byTime_;
	for (const Effect& effect : effects_) { if (!std::isnan(effect.time)) { times_.push_back(effect.time); } }
	std::ranges::sort(times_);
}

void EffectList::ChangeLanes(const ChartData& chart, const Clock& last) {
	std::vector<bool> taken(effects_.size());
	for (size_t k = 0; k < effects_.size(); ++k) {
		taken[k] = Taken(k, last);
		effects_[k].open = taken[k] || chart.OnPlayableBranch(effects_[k].note);
	}
	if (kind_ == Order::None) { return; }
	// 効く順: もう効いたもの → 今から流れる段の、もう時刻を過ぎていたもの (まとめて効く) → これから過ぎるもの
	std::vector<int> late, rest;
	std::erase_if(order_, [&](int k) { return !taken[(size_t)k]; });
	for (const int k : byTime_) {
		if (!taken[(size_t)k]) { (Taken((size_t)k, last) ? late : rest).push_back(k); }
	}
	if (kind_ == Order::LateAsWritten) { std::ranges::sort(late); }
	order_.insert(order_.end(), late.begin(), late.end());
	order_.insert(order_.end(), rest.begin(), rest.end());
	for (size_t i = 0; i < order_.size(); ++i) { effects_[(size_t)order_[i]].rank = (int)i; }
}

} // namespace tmg
