#include "Render/DaijiroSprites.h"
#include <numeric>
#include <tuple>

namespace tmg {

void DaijiroSprites::Prepare(const ChartData& chart, int revision, double vanishTravel) {
	if (revision == revision_ && vanishTravel == vanishTravel_) { return; }
	revision_ = revision;
	vanishTravel_ = vanishTravel;
	Build(chart);
}

const std::vector<DaijiroSprites::Item>& DaijiroSprites::Update(const ChartData& chart, int revision, double vanishTravel, double now) {
	// 描く時刻は、時計のずれを直すときに少し戻ることがある (そのときは、そのまま続ける)
	constexpr double kSmallStepBack = 0.1; // (秒)
	Prepare(chart, revision, vanishTravel);
	if (!(now >= time_ - (chart.ChartCreateMode ? 0 : kSmallStepBack))) { Rewind(); } // (時刻が数でなくなったときと、数に戻ったときも)
	const double previous = std::exchange(time_, now);

	for (; entered_ < entering_.size() && groups_[(size_t)entering_[entered_]].first < now; ++entered_) {
		if (groups_[(size_t)entering_[entered_]].last > now) { active_.push_back(entering_[entered_]); }
	}
	std::erase_if(active_, [&](int group) { return !Advance(chart, group, previous, now); });

	items_.clear();
	for (const int group : active_) {
		// (見えるかは、組の中で同じ。隠れた段のものも、段の切り替えのアニメーションの間は、段と一緒に抜けていく)
		const int any = chart.DaijiroElements[(size_t)chart.DaijiroGroups[(size_t)group]].note;
		if (!chart.Shows(any) && !chart.MovesWithLane(chart.TJANoteDatas[(size_t)any])) { continue; }
		if (const auto item = Pick(chart, group, now)) { items_.push_back(*item); }
	}
	std::sort(items_.begin(), items_.end(), [&](const Item& a, const Item& b) { return depth_[(size_t)a.picture] > depth_[(size_t)b.picture]; });
	return items_;
}

int DaijiroSprites::FlowOf(const ChartData& chart, const Item& item, double now) {
	const DaijiroElement& place = chart.DaijiroElements[(size_t)item.place];
	const TJANoteData& note = chart.TJANoteDatas[(size_t)place.note];
	const NoteState& state = chart.NoteStates[(size_t)place.note];
	if (place.barline || !IsBalloonType(note.Type) || state.gone) { return place.note; }
	if (state.balloon == BalloonPhase::Open) { return -1; }
	// 割れずに終わったら、終わりの時刻に判定枠を通ったもののように流れていく。
	// 譜面制作モードで止めているときと、途中から再生して始まりを過ぎていたもの (NoteState::hit) は BalloonPhase::Over にならないので、終わりの時刻を過ぎたかを見る
	const TJANoteData* end = chart.RollEndOf(place.note);
	const bool skipped = (chart.ChartCreateMode || state.hit) && note.AbsTime < now && chart.OnPlayableBranch(place.note); // (終わりが始まりより前のこともある)
	return end != nullptr && (state.balloon == BalloonPhase::Over || (skipped && end->AbsTime < now)) ? (int)note.RollEndIndex : place.note;
}

void DaijiroSprites::Build(const ChartData& chart) {
	const auto& notes = chart.TJANoteDatas;
	const auto& elements = chart.DaijiroElements;
	lives_.assign(elements.size(), Life());
	for (size_t i = 0; i < elements.size(); ++i) {
		const DaijiroElement& element = elements[i];
		const TJANoteData& note = notes[(size_t)element.note];
		const TJANoteData* end = !element.barline && IsRollOrBalloonType(note.Type) ? chart.RollEndOf(element.note) : nullptr;
		const TJANoteData& tail = end != nullptr ? *end : note;
		lives_[i].enter = note.AbsTime - Reach(note);
		if (lives_[i].enter < 0) { lives_[i].enter = -std::numeric_limits<double>::infinity(); } // (再生が始まる時刻 0 には、もういっしょに出ている)
		lives_[i].leave = tail.AbsTime + Reach(tail);
	}
	if (chart.DaijiroNoScroll) { HoldBackEntries(chart); }

	groups_.assign(chart.DaijiroGroups.empty() ? 0 : chart.DaijiroGroups.size() - 1, Group());
	for (size_t g = 0; g < groups_.size(); ++g) {
		for (int i = chart.DaijiroGroups[g]; i < chart.DaijiroGroups[g + 1]; ++i) {
			const Life& life = lives_[(size_t)i];
			if (life.enter < groups_[g].first) { groups_[g].first = life.enter; } // (NaN は数えない)
			if (life.leave > groups_[g].last) { groups_[g].last = life.leave; }
		}
	}
	entering_.resize(groups_.size());
	std::iota(entering_.begin(), entering_.end(), 0);
	std::stable_sort(entering_.begin(), entering_.end(), [&](int a, int b) { return groups_[(size_t)a].first < groups_[(size_t)b].first; });

	// 手前からの順: 先に書いた範囲から。範囲の中では、音符、小節線の順で、どちらも番号の順 (要素は、範囲と番号の順に並んでいる)
	std::vector<int> order(elements.size());
	std::iota(order.begin(), order.end(), 0);
	const auto layerOf = [&](int i) { return std::pair(notes[(size_t)elements[(size_t)i].note].DaijiroRange, elements[(size_t)i].barline); };
	std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return layerOf(a) < layerOf(b); });
	depth_.resize(elements.size());
	for (size_t k = 0; k < order.size(); ++k) { depth_[(size_t)order[k]] = (int)k; }
	Rewind();
}

void DaijiroSprites::Rewind() {
	for (Life& life : lives_) { life.gone = life.leave; }
	entered_ = 0;
	active_.clear();
	time_ = -std::numeric_limits<double>::infinity();
}

double DaijiroSprites::Reach(const TJANoteData& note) const {
	const double speed = std::hypot(note.Scroll, note.Scrolli) * std::abs(note.BPM) / 240; // (小節/秒)
	return speed == 0 ? std::numeric_limits<double>::infinity() : vanishTravel_ / speed;
}

void DaijiroSprites::HoldBackEntries(const ChartData& chart) {
	const auto& elements = chart.DaijiroElements;
	const auto placeOf = [&](int i) { // (同じ時刻なら書かれた順。同じ位置なら小節線が先)
		const DaijiroElement& element = elements[(size_t)i];
		return std::tuple(chart.TJANoteDatas[(size_t)element.note].DaijiroTime, element.note, !element.barline);
	};
	std::vector<int> order(elements.size());
	std::iota(order.begin(), order.end(), 0);
	std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return placeOf(a) < placeOf(b); });
	double until = -std::numeric_limits<double>::infinity();
	for (const int i : order) {
		double& enter = lives_[(size_t)i].enter;
		if (enter > until) { until = enter; } // (NaN は数えない)
		else if (enter < until) { enter = until; }
	}
}

bool DaijiroSprites::Advance(const ChartData& chart, int group, double previous, double now) {
	bool remains = false;
	for (int i = chart.DaijiroGroups[(size_t)group]; i < chart.DaijiroGroups[(size_t)group + 1]; ++i) {
		Life& life = lives_[(size_t)i];
		if (!(life.gone > now)) { continue; }
		// 叩かれた音符と、割れた風船は、そこで消える。
		// 消えた時刻は、前のコマと今のコマの間で、音符の時刻に一番近い所 (オートで時刻どおりに叩いた音符なら、音符の時刻になるので、コマの間隔で絵が変わらない)
		const DaijiroElement& element = chart.DaijiroElements[(size_t)i];
		if (!element.barline && chart.NoteStates[(size_t)element.note].gone) { life.gone = (std::min)((std::max)(chart.TJANoteDatas[(size_t)element.note].AbsTime, previous), now); }
		else { remains = true; }
	}
	return remains;
}

std::optional<DaijiroSprites::Item> DaijiroSprites::Pick(const ChartData& chart, int group, double now) const {
	const int begin = chart.DaijiroGroups[(size_t)group];
	const int end = chart.DaijiroGroups[(size_t)group + 1];
	const auto clockOf = [&](int i) { return chart.TJANoteDatas[(size_t)chart.DaijiroElements[(size_t)i].note].DaijiroTime; };
	// 組のどれかが最後に消えた時刻 (そこで絵が作り直される)
	double renewed = -std::numeric_limits<double>::infinity();
	for (int i = begin; i < end; ++i) {
		const Life& life = lives_[(size_t)i];
		if (life.gone <= now && life.gone > life.enter) { renewed = (std::max)(renewed, life.gone); }
	}
	std::optional<Item> item;
	double since = 0; // 絵の要素が出た時刻
	for (int i = begin; i < end; ++i) {
		const Life& life = lives_[(size_t)i];
		if (!(life.enter < now && life.gone > now)) { continue; }
		const double entered = (std::max)(life.enter, renewed);
		if (!item) {
			item = Item{ i, i };
			since = entered;
			continue;
		}
		const bool together = entered == since || std::abs(entered - since) < DaijiroEnvironment::SameTime; // (== は、止まっているもの (-無限大) どうしのため)
		if (together ? clockOf(i) < clockOf(item->picture) : entered < since) {
			item->picture = i;
			since = entered;
		}
		if (clockOf(i) >= clockOf(item->place)) { item->place = i; }
	}
	return item;
}

} // namespace tmg
