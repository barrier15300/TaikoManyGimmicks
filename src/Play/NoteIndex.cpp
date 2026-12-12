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
	if (chart.TMGChartFlag) { BuildBranchLists(chart.TMGNoteDatas, chart.NowBranchFlag); }
	else { BuildBranchLists(chart.TJANoteDatas, chart.NowBranchFlag); }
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
		}
	}
	all_.Sort();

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
void NoteIndex::BuildBranchLists(const std::vector<Note>& notes, BranchType now) {
	for (auto& list : byBranch_) { list.Clear(); }
	// 時刻順の全体一覧から振り分けるので、並べ直さなくても時刻順になる
	for (const auto& entry : all_.entries) {
		const int branch = (int)notes[entry.note].IsBranch;
		if (branch >= 0 && branch < (int)byBranch_.size()) { byBranch_[branch].Add(entry.time, entry.note); }
	}
	for (auto& list : byBranch_) {
		// prefixMaxNote だけ作る (並びはそのまま)
		list.prefixMaxNote.resize(list.entries.size());
		int last = -1;
		for (size_t i = 0; i < list.entries.size(); ++i) {
			last = (std::max)(last, list.entries[i].note);
			list.prefixMaxNote[i] = last;
		}
	}
	// 叩ける (表示する) 分岐: 旧実装の onBranch = IsBranch == NowBranchFlag || IsBranch == Null
	onBranch_[0] = &byBranch_[(int)BranchType::Null];
	onBranchCount_ = 1;
	if (now != BranchType::Null && (int)now < (int)byBranch_.size()) {
		onBranch_[1] = &byBranch_[(int)now];
		onBranchCount_ = 2;
	}
}

} // namespace tmg
