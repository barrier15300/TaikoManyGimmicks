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
	prefixMaxElement.clear();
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

bool NoteIndex::Matches(const ChartData& chart) const {
	if (chart.TMGChartFlag) {
		return builtTmg_ && builtData_ == chart.TMGNoteDatas.data() && builtSize_ == chart.TMGNoteDatas.size();
	}
	return !builtTmg_ && builtData_ == chart.TJANoteDatas.data() && builtSize_ == chart.TJANoteDatas.size();
}

void NoteIndex::Build(const ChartData& chart) {
	if (chart.TMGChartFlag) {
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
	if (chart.TMGChartFlag) {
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
		// JPOSSCROLL の Default は「それまでの移動」を打ち消し、ゴーゴーは最後に過ぎたものが効くので、過ぎる順にする
		for (std::vector<int>* list : { &jposNotes_, &eventNotes_ }) {
			std::stable_sort(list->begin(), list->end(), [&](int a, int b) { return Before(notes, a, b); });
		}
	}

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
	for (auto& list : byBranch_) { list.Clear(); }
	// 時刻順の全体一覧から振り分けるので、並べ直さなくても時刻順になる
	for (const auto& entry : all_.entries) {
		const int branch = (int)notes[entry.note].IsBranch;
		if (branch >= 0 && branch < (int)byBranch_.size()) { byBranch_[branch].Add(entry.time, entry.note); }
	}
	for (auto& list : byBranch_) {
		// prefixMaxNote だけ作る (並びはそのまま)。今の BPM・HISPEED を決めるのに使うので、重ねたノーツは数えない (元の流れの値にする)
		list.prefixMaxNote.resize(list.entries.size());
		int last = -1;
		for (size_t i = 0; i < list.entries.size(); ++i) {
			if (!notes[list.entries[i].note].Overlay()) { last = (std::max)(last, list.entries[i].note); }
			list.prefixMaxNote[i] = last;
		}
	}
	if (chart.Daijiro()) {
		std::vector<bool> isElement(notes.size(), false);
		for (const DaijiroElement& element : chart.DaijiroElements) { isElement[(size_t)element.note] = true; }
		for (auto& list : byBranch_) {
			list.prefixMaxElement.resize(list.entries.size());
			int last = -1;
			for (size_t i = 0; i < list.entries.size(); ++i) {
				if (isElement[(size_t)list.entries[i].note]) { last = (std::max)(last, list.entries[i].note); }
				list.prefixMaxElement[i] = last;
			}
		}
	}
	overlayNotes_.clear();
	if constexpr (std::is_same_v<Note, TMGNoteData>) {
		if (layered_) { BuildOverlayNotes(notes, now); }
	}
	// 叩ける (表示する) 分岐: 旧実装の onBranch = IsBranch == NowBranchFlag || IsBranch == Null
	onBranch_[0] = &byBranch_[(int)BranchType::Null];
	onBranchCount_ = 1;
	if (now != BranchType::Null && (int)now < (int)byBranch_.size()) {
		onBranch_[1] = &byBranch_[(int)now];
		onBranchCount_ = 2;
	}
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

	const bool afterLastWritten = chart.Environment == GameEnvironment::TJAPlayer && !chart.TMGChartFlag;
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
