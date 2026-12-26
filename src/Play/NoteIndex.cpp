#include "Play/NoteIndex.h"

namespace tmg {

// ------------------------------------------------------------
// TimeList
// ------------------------------------------------------------

size_t NoteIndex::TimeList::CountBefore(double time) const {
	// 並びは「NaN でない時刻の昇順 → NaN」なので、「時刻 < time」は先頭から続く (NaN は常に偽)
	const auto it = std::partition_point(entries.begin(), entries.end(), [time](const Entry& e) { return e.time < time; });
	return (size_t)(it - entries.begin());
}

size_t NoteIndex::TimeList::CountAtOrBefore(double time) const {
	const auto it = std::partition_point(entries.begin(), entries.end(), [time](const Entry& e) { return e.time <= time; });
	return (size_t)(it - entries.begin());
}

std::pair<size_t, size_t> NoteIndex::TimeList::Range(double from, double to) const {
	return { CountBefore(from), CountAtOrBefore(to) };
}

void NoteIndex::TimeList::Clear() {
	entries.clear();
	prefixMaxNote.clear();
}

void NoteIndex::TimeList::Add(double time, int note) {
	entries.push_back(Entry{ time, note });
}

void NoteIndex::TimeList::Sort() {
	// 時刻順 (同じ時刻は配列の順)。NaN は末尾へ (比較が順序にならないので別扱い)
	std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
		const bool aNan = std::isnan(a.time);
		const bool bNan = std::isnan(b.time);
		if (aNan != bNan) { return bNan; }
		if (!aNan && a.time != b.time) { return a.time < b.time; }
		return a.note < b.note;
	});
	prefixMaxNote.resize(entries.size());
	int last = -1;
	for (size_t i = 0; i < entries.size(); ++i) {
		last = (std::max)(last, entries[i].note);
		prefixMaxNote[i] = last;
	}
}

// ------------------------------------------------------------
// 作る
// ------------------------------------------------------------

void NoteIndex::SortSteps(std::vector<Step>& steps) {
	constexpr double kSameTime = 1e-6; // (秒)
	std::vector<std::pair<double, size_t>> order; // 時刻と、書かれた順
	order.reserve(steps.size());
	for (const Step& step : steps) {
		const double time = std::isnan(step.time) ? std::numeric_limits<double>::infinity() : step.time < 0 ? -1 : step.time;
		order.push_back({ time, order.size() });
	}
	std::sort(order.begin(), order.end());
	for (size_t first = 0, end = 0; first < order.size(); first = end) {
		for (end = first + 1; end < order.size() && order[end].first - order[end - 1].first <= kSameTime; ++end) {}
		std::sort(order.begin() + first, order.begin() + end, [](const auto& a, const auto& b) { return a.second < b.second; });
	}
	std::vector<Step> sorted;
	sorted.reserve(steps.size());
	for (const auto& [time, written] : order) { sorted.push_back(steps[written]); }
	steps = std::move(sorted);
}

bool NoteIndex::Matches(const ChartData& chart) const {
	if (chart.IsTmg()) {
		return builtTmg_ && builtData_ == chart.TMGNoteDatas.data() && builtSize_ == chart.TMGNoteDatas.size();
	}
	return !builtTmg_ && builtData_ == chart.TJANoteDatas.data() && builtSize_ == chart.TJANoteDatas.size();
}

void NoteIndex::Build(const ChartData& chart) {
	if (chart.IsTmg()) {
		BuildFrom(chart.TMGNoteDatas, chart);
		builtData_ = chart.TMGNoteDatas.data();
		builtSize_ = chart.TMGNoteDatas.size();
		builtTmg_ = true;
	}
	else {
		BuildFrom(chart.TJANoteDatas, chart);
		builtData_ = chart.TJANoteDatas.data();
		builtSize_ = chart.TJANoteDatas.size();
		builtTmg_ = false;
	}
	builtBranchRevision_ = -1; // 分岐ごとの一覧は Refresh で作る
	Refresh(chart);
	++revision_;
	++buildRevision_;
}

void NoteIndex::Refresh(const ChartData& chart) {
	if (!Matches(chart)) {
		Build(chart);
		return;
	}
	if (builtBranchRevision_ == chart.BranchRevision && builtBranch_ == chart.NowBranchFlag) { return; }
	if (chart.IsTmg()) {
		BuildBranchLists(chart.TMGNoteDatas, chart);
		BuildFlow(chart.TMGNoteDatas, chart);
	}
	else {
		BuildBranchLists(chart.TJANoteDatas, chart);
		BuildFlow(chart.TJANoteDatas, chart);
	}
	builtBranchRevision_ = chart.BranchRevision;
	builtBranch_ = chart.NowBranchFlag;
	++revision_;
}

template<class Note>
void NoteIndex::BuildFrom(const std::vector<Note>& notes, const ChartData& chart) {
	all_.Clear();
	rollNotes_.clear();
	suddenNotes_.clear();
	jposNotes_.clear();
	spawnNotes_.clear();
	gradationNotes_.clear();
	gradationSlotOf_.clear();
	eventNotes_.clear();
	lyricNotes_.Clear();
	layered_ = std::any_of(notes.begin(), notes.end(), [](const Note& note) { return note.Overlay(); });
	timeOrder_ = layered_ || chart.Daijiro();

	// 連打の終点にも SUDDEN が伝わる (始点が出現すると終点も出現状態になる)
	std::vector<bool> suddenRollEnd(notes.size(), false);
	for (const auto& note : notes) {
		if (note.SuddenFlag != 0 && IsRollType(note.Type) && note.RollEndIndex < notes.size()) {
			suddenRollEnd[note.RollEndIndex] = true;
		}
	}

	for (int i = 0, size = (int)notes.size(); i < size; ++i) {
		const Note& note = notes[i];
		all_.Add(note.AbsTime, i);
		if (IsRollOrBalloonType(note.Type)) { rollNotes_.push_back(i); }
		if (note.SuddenFlag != 0 || suddenRollEnd[i]) { suddenNotes_.push_back(i); }
		if (note.JPOSFlag != 0) { jposNotes_.push_back(i); }
		if (note.GOGOFlag != GOGOTime::Null || note.LevelHold) { eventNotes_.push_back(i); }
		if constexpr (std::is_same_v<Note, TMGNoteData>) {
			if (note.NoteSpawnCount > 0) { spawnNotes_.push_back(i); }
			if (chart.GradationFlagOf(note) == GradationType::Start) { gradationNotes_.push_back(i); }
			if (layered_ && note.LyricChangeFlag) { lyricNotes_.Add(note.AbsTime, i); }
		}
	}
	all_.Sort();
	if (layered_) {
		lyricNotes_.Sort();
		// JPOSSCROLL の Default は「それまでの移動」を打ち消すので、過ぎる順にする
		std::stable_sort(jposNotes_.begin(), jposNotes_.end(), [&](int a, int b) { return Before(notes, a, b); });
	}
	// ゴーゴーは最後に過ぎたものが効くので、過ぎる順にする (時刻は、書いた順に進むとは限らない)
	std::vector<Step> events;
	events.reserve(eventNotes_.size());
	for (const int i : eventNotes_) { events.push_back({ notes[i].AbsTime, i, 0 }); }
	SortSteps(events);
	std::transform(events.begin(), events.end(), eventNotes_.begin(), [](const Step& event) { return event.note; });

	if constexpr (std::is_same_v<Note, TMGNoteData>) {
		gradationSlotOf_.assign(notes.size(), -1);
		for (int slot = 0; slot < (int)gradationNotes_.size(); ++slot) {
			const int start = gradationNotes_[slot];
			for (int k = start, size = (int)notes.size(); k < size; ++k) {
				const GradationType flag = chart.GradationFlagOf(notes[k]);
				if (k != start && (flag == GradationType::Start || flag == GradationType::End)) { break; }
				gradationSlotOf_[k] = slot;
			}
		}
	}
}

template<class Note>
void NoteIndex::BuildBranchLists(const std::vector<Note>& notes, const ChartData& chart) {
	const BranchType now = chart.NowBranchFlag;
	// 叩ける (表示する) 分岐: 旧実装の onBranch = IsBranch == NowBranchFlag || IsBranch == Null
	plain_ = !layered_ && std::all_of(notes.begin(), notes.end(), [](const Note& note) { return note.IsBranch == BranchType::Null; });
	for (auto& list : branchLists_) { list.Clear(); }
	onBranch_ = { plain_ ? &all_ : &branchLists_[0], &branchLists_[1] };
	onBranchCount_ = now != BranchType::Null ? 2 : 1;
	// 時刻順の全体一覧から振り分けるので、並べ直さなくても時刻順になる
	if (!plain_) {
		for (const auto& entry : all_.entries) {
			const BranchType branch = notes[entry.note].IsBranch;
			if (branch == BranchType::Null) { branchLists_[0].Add(entry.time, entry.note); }
			else if (branch == now) { branchLists_[1].Add(entry.time, entry.note); }
		}
	}
	for (auto& list : branchLists_) {
		// prefixMaxNote だけ作る (並びはそのまま)。今の BPM・HISPEED を決めるのに使うので、重ねたノーツは数えない (元の流れの値にする)
		list.prefixMaxNote.resize(list.entries.size());
		int last = -1;
		for (size_t i = 0; i < list.entries.size(); ++i) {
			if (!notes[list.entries[i].note].Overlay()) { last = (std::max)(last, list.entries[i].note); }
			list.prefixMaxNote[i] = last;
		}
	}
	BuildGogoNotes(chart);
	overlayNotes_.clear();
	if constexpr (std::is_same_v<Note, TMGNoteData>) {
		if (layered_) { BuildOverlayNotes(notes, now); }
	}
}

// 叩ける段 (と分岐の外) の音符・小節線を時刻の順に見て、過ぎるとゴーゴーの炎が切り替わるものを集める (DaijiroEnvironment の「ゴーゴー」)
void NoteIndex::BuildGogoNotes(const ChartData& chart) {
	gogoNotes_.Clear();
	if (!chart.Daijiro()) { return; }
	const std::vector<TJANoteData>& notes = chart.TJANoteDatas;
	std::vector<bool> hittable(notes.size(), false); // 音符 (叩いた音符の Type は '0' に書き換わるので、要素の一覧で見る)
	for (const DaijiroElement& element : chart.DaijiroElements) {
		if (!element.barline) { hittable[(size_t)element.note] = notes[(size_t)element.note].Type != '8'; }
	}
	bool gogo = false;    // そこまでの炎
	int lastHit = -1;     // そこまでに過ぎた音符のうち、いちばん後ろに書いたもの
	int lastNote = -1;    // 〃 音符と 8
	int lastBarline = -1; // 〃 小節線
	std::vector<TimeList::Entry> same; // 同時に過ぎるもの (足し算の端数だけで前後していても、書いた順に見る)
	const auto pass = [&] {
		const double time = same.front().time;
		std::sort(same.begin(), same.end(), [](const TimeList::Entry& a, const TimeList::Entry& b) { return a.note < b.note; });
		int last = -1; // 効くもののうち、いちばん後ろに書いたもの
		for (const TimeList::Entry& entry : same) {
			const TJANoteData& note = notes[(size_t)entry.note];
			const bool hit = hittable[(size_t)entry.note];
			const bool end = note.Type == '8'; // (連打・風船の終わりか、始点の無いもの)
			const bool barline = note.Barline && entry.note > lastBarline && (note.DaijiroGogo || entry.note > lastHit); // (炎を消すほうだけ、音符とも比べる)
			if (hit || (end && entry.note > lastNote) || barline) { last = entry.note; }
			if (hit) { lastHit = (std::max)(lastHit, entry.note); }
			if (hit || end) { lastNote = (std::max)(lastNote, entry.note); }
			if (note.Barline) { lastBarline = (std::max)(lastBarline, entry.note); }
		}
		same.clear();
		if (last >= 0 && notes[(size_t)last].DaijiroGogo != gogo) { // (炎が変わらないものは入れない)
			gogo = !gogo;
			gogoNotes_.Add(time, last);
		}
	};
	for (const TimeList::Entry& entry : all_.entries) {
		const TJANoteData& note = notes[(size_t)entry.note];
		const bool passes = hittable[(size_t)entry.note] || note.Type == '8' || note.Barline;
		if (!passes || !chart.OnPlayableBranch(note)) { continue; }
		if (!same.empty() && !(entry.time - same.back().time < DaijiroEnvironment::SameTime)) { pass(); }
		same.push_back(entry);
	}
	if (!same.empty()) { pass(); }
	gogoNotes_.Sort(); // (もう時刻の順。prefixMaxNote をそろえるだけ)
}

template<class Note>
void NoteIndex::BuildFlow(const std::vector<Note>& notes, const ChartData& chart) {
	flow_.clear();
	int block = -1;
	for (int i = 0; i < (int)notes.size(); ++i) {
		if (notes[i].Overlay()) { continue; }
		if (flow_.empty() || notes[i].BranchBlock != block) {
			block = notes[i].BranchBlock;
			flow_.emplace_back().first = i;
		}
		flow_.back().last = i;
	}
	lanes_.assign(flow_.size() > 1 ? 4 : 1, FlowLane());
	lanes_.back().current = true;

	const bool afterLastWritten = chart.Environment == GameEnvironment::TJAPlayer && !chart.IsTmg();
	int tail = -1;     // ここまでの流れの終わり
	int entrance = -1; // 今の #BRANCHSTART (か分岐の外) に入る前の、流れの終わり
	int group = -1;    // 今の #BRANCHSTART
	for (int r = 0; r < (int)flow_.size(); ++r) {
		FlowRun& run = flow_[(size_t)r];
		const Note& first = notes[(size_t)run.first];
		const int inside = chart.BranchGroupOf(first);
		if (r == 0 || inside != group) {
			entrance = tail;
			group = inside;
		}
		run.before = entrance;
		if (run.before >= 0) {
			const Note& from = notes[(size_t)flow_[(size_t)run.before].last];
			run.gap = first.AbsTime - from.AbsTime;
			// (次のまとまりの前にあるノーツの RelaTime は、分岐の始まりに戻る分だけ減らしてあるので、続いているかは時刻でも確かめる)
			run.direct = run.before == r - 1 && std::abs(from.RelaTime + from.DelayTime - run.gap) < 1e-6;
			if (run.direct) { run.gap = from.RelaTime + from.DelayTime; } // (足す順の違いで丸めが変わらないように)
		}

		const BranchType branch = inside < 0 ? BranchType::Null : chart.BranchBlocks[(size_t)first.BranchBlock].branch;
		const bool flowing = chart.BlockFlows(first.BranchBlock);
		if (flowing || afterLastWritten) { tail = r; }
		if (flowing) { lanes_.back().runs.push_back(r); }
		if (lanes_.size() > 1) {
			constexpr std::array<BranchType, 3> kLanes{ BranchType::Normal, BranchType::Expert, BranchType::Master };
			for (size_t k = 0; k < kLanes.size(); ++k) {
				if (inside < 0 || branch == kLanes[k]) { lanes_[k].runs.push_back(r); }
			}
		}
	}
}

// 重ねたノーツごとに、元の流れの同じ時刻の場所を探す。
// 元の流れの時刻は、負の #DELAY などで前後することがある。どの場所かは、重ねる範囲の書かれた所から、時刻が合うまで前か後ろへたどって決める
// (範囲の中はほぼ時刻の順なので、前の重ねたノーツの場所から続けて探せば、たどる数は少ない)
void NoteIndex::BuildOverlayNotes(const std::vector<TMGNoteData>& notes, BranchType now) {
	// 分岐ごとの元の流れ: 重ねたノーツでない、共通とその分岐のノーツ (配列の順。使う分岐のものだけ作る)
	std::array<std::vector<int>, 5> flows; // BranchType ごと
	auto flowOf = [&](BranchType branch) -> const std::vector<int>& {
		std::vector<int>& flow = flows[(size_t)branch];
		if (flow.empty()) {
			for (int i = 0; i < (int)notes.size(); ++i) {
				if (!notes[i].Overlay() && (notes[i].IsBranch == BranchType::Null || notes[i].IsBranch == branch)) { flow.push_back(i); }
			}
			if (flow.empty()) { flow.push_back(0); } // (元の流れのノーツが無いことは、先頭の番兵があるので起こらない)
		}
		return flow;
	};
	const std::vector<int>* flow = nullptr;
	std::ptrdiff_t at = -1; // 今の場所 (flow の添字。先頭より前なら -1)
	for (int i = 0; i < (int)notes.size(); ++i) {
		const TMGNoteData& item = notes[i];
		if (!item.Overlay()) { continue; }
		// 分岐の段の中で重ねたノーツは同じ段の、分岐の外で重ねたノーツは今の分岐の流れに合わせる
		const std::vector<int>& wanted = flowOf(item.IsBranch != BranchType::Null ? item.IsBranch : now);
		if (flow != &wanted || !notes[i - 1].Overlay()) { // 重ねたノーツの始まり: 書かれた所の手前から
			flow = &wanted;
			at = std::upper_bound(flow->begin(), flow->end(), i) - flow->begin() - 1;
		}
		while (at >= 0 && notes[(*flow)[at]].AbsTime > item.AbsTime) { --at; }
		while (at + 1 < (std::ptrdiff_t)flow->size() && notes[(*flow)[at + 1]].AbsTime <= item.AbsTime) { ++at; }
		const int base = (*flow)[(std::max)(at, (std::ptrdiff_t)0)];
		overlayNotes_.push_back(OverlayNote{ i, base, item.AbsTime - notes[base].AbsTime });
	}
}

} // namespace tmg
