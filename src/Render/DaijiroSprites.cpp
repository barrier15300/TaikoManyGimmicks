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
	time_ = now;
	UpdateWaits(chart);

	for (; entered_ < entering_.size() && groups_[(size_t)entering_[entered_]].first < now; ++entered_) {
		if (groups_[(size_t)entering_[entered_]].last > now) { active_.push_back(entering_[entered_]); }
	}
	std::erase_if(active_, [&](int group) { return !Advance(chart, group, now); });

	items_.clear();
	for (const int group : active_) {
		const DaijiroElement& any = chart.DaijiroElements[(size_t)chart.DaijiroGroups[(size_t)group]]; // (見えるかは、組の中で同じ)
		if (!Visible(chart, chart.TJANoteDatas[(size_t)any.note])) { continue; }
		if (const auto item = Pick(chart, group, now)) { items_.push_back(*item); }
	}
	std::sort(items_.begin(), items_.end(), [&](const Item& a, const Item& b) { return depth_[(size_t)a.picture] > depth_[(size_t)b.picture]; });
	return items_;
}

void DaijiroSprites::Build(const ChartData& chart) {
	const auto& notes = chart.TJANoteDatas;
	const auto& elements = chart.DaijiroElements;
	const auto& bars = chart.DaijiroBarlineNotes;
	lives_.assign(elements.size(), Life());
	for (size_t i = 0; i < elements.size(); ++i) {
		const DaijiroElement& element = elements[i];
		const TJANoteData& note = notes[(size_t)element.note];
		const bool hasEnd = !element.barline && IsRollOrBalloonType(note.Type) && (int)note.RollEndIndex > element.note && note.RollEndIndex < notes.size();
		const TJANoteData& tail = hasEnd ? notes[note.RollEndIndex] : note;
		lives_[i].enter = note.AbsTime - Reach(note);
		lives_[i].leave = tail.AbsTime + Reach(tail);
		const auto ahead = [&](int bar) { return std::pair(notes[(size_t)bar].DaijiroTime, bar) < std::pair(note.DaijiroTime, element.note); };
		lives_[i].barline = (int)(std::partition_point(bars.begin(), bars.end(), ahead) - bars.begin()) - 1;
	}
	waitsRevision_ = -1;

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

	// 手前からの順: 番号の順 (小節線は、すぐ後の番号の音符のすぐ奥)。同じなら、分岐の外のもの・先に書いたものが手前
	std::vector<int> order(elements.size());
	std::iota(order.begin(), order.end(), 0);
	const auto depthOf = [&](int i) {
		const DaijiroElement& element = elements[(size_t)i];
		const bool lane = notes[(size_t)element.note].DaijiroRange >= 0;
		return std::tuple(element.barline ? 2 * ((long long)element.number + 1) + 1 : 2 * (long long)element.number, lane, element.note);
	};
	std::sort(order.begin(), order.end(), [&](int a, int b) { return depthOf(a) < depthOf(b); });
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

void DaijiroSprites::UpdateWaits(const ChartData& chart) {
	if (waitsRevision_ == chart.DaijiroShownRevision && waitsLane_ == chart.NowBranchFlag) { return; }
	waitsRevision_ = chart.DaijiroShownRevision;
	waitsLane_ = chart.NowBranchFlag;
	const auto& bars = chart.DaijiroBarlineNotes;
	waits_.resize(bars.size());
	double until = -std::numeric_limits<double>::infinity();
	for (size_t k = 0; k < bars.size(); ++k) {
		const TJANoteData& bar = chart.TJANoteDatas[(size_t)bars[k]];
		const double enter = bar.AbsTime - Reach(bar);
		if (enter > until && chart.Shows(bar)) { until = enter; } // (NaN は数えない)
		waits_[k] = until;
	}
}

bool DaijiroSprites::Visible(const ChartData& chart, const TJANoteData& note) {
	if (note.DaijiroRange < 0 || chart.Shows(note)) { return true; }
	// 段の切り替えのアニメーションで、元の段と一緒に抜けていくもの
	return chart.NowBranchAnimation != ABranchType::Null && chart.DaijiroRanges[(size_t)note.DaijiroRange].ChangedBy == chart.DaijiroAnimationGroup;
}

bool DaijiroSprites::Advance(const ChartData& chart, int group, double now) {
	bool remains = false;
	for (int i = chart.DaijiroGroups[(size_t)group]; i < chart.DaijiroGroups[(size_t)group + 1]; ++i) {
		Life& life = lives_[(size_t)i];
		if (!(life.gone > now)) { continue; }
		// 叩かれた音符 (種類が '0' になる)・叩き終えた風船は、そこで消える
		const DaijiroElement& element = chart.DaijiroElements[(size_t)i];
		const TJANoteData& note = chart.TJANoteDatas[(size_t)element.note];
		if (!element.barline && (note.Type == '0' || note.BalloonFlag == 2)) { life.gone = now; }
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
		if (life.gone <= now && life.gone > EnterTime(life)) { renewed = (std::max)(renewed, life.gone); }
	}
	constexpr double kSameTime = 1e-6; // (秒。出た時刻の差がこれより小さければ、丸めの違いだけなので、同時に出たとみなす)
	std::optional<Item> item;
	double since = 0; // 絵の要素が出た時刻
	for (int i = begin; i < end; ++i) {
		const Life& life = lives_[(size_t)i];
		const double enter = EnterTime(life);
		if (!(enter < now && life.gone > now)) { continue; }
		const double entered = (std::max)(enter, renewed);
		if (!item) {
			item = Item{ i, i };
			since = entered;
			continue;
		}
		const bool together = entered == since || std::abs(entered - since) < kSameTime; // (== は、止まっているもの (-無限大) どうしのため)
		if (together ? clockOf(i) < clockOf(item->picture) : entered < since) {
			item->picture = i;
			since = entered;
		}
		if (clockOf(i) >= clockOf(item->place)) { item->place = i; }
	}
	return item;
}

} // namespace tmg
