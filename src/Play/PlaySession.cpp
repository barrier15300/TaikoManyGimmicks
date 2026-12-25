#include "Play/PlaySession.h"

namespace tmg {

// ------------------------------------------------------------
// #SECTION の区切り
// ------------------------------------------------------------

void BranchSections::Build(const ChartData& chart) {
	starts_.clear();
	current_ = 0;
	passed_ = chart.Daijiro();
	// 旧実装と同じく、分岐に関係なく #SECTION の付いたすべてのノーツが区切りになる
	chart.ForEachNoteList([&](const auto& notes) { Collect(notes); });
	std::sort(starts_.begin(), starts_.end());
}

// 良・可 (score: 足す点)
int PlaySession::AwardHit(HitKind kind, int score, bool countBranch) {
	const bool good = kind == HitKind::Good;
	++(good ? chart.Good : chart.Ok);
	AddCombo();
	++chart.HitNote;
	AddScore(chart.Score, score);
	if (countBranch) {
		++(good ? chart.BranchGood : chart.BranchOk);
		++chart.BranchHitNote;
		AddScore(chart.BranchScore, score); // 分岐条件 (#BRANCHSTART s) 用
	}
	chart.SoulProgress += good ? chart.SoulGain() : chart.SoulGain() / 2;
	return score;
}

void PlaySession::AwardBad(bool countBranch) {
	++chart.Bad;
	chart.Combo = 0;
	++chart.HitNote;
	if (countBranch) { ++chart.BranchBad; ++chart.BranchHitNote; }
	chart.SoulProgress -= chart.SoulAddProgress * 2;
}

template<class Note>
void BranchSections::Collect(const std::vector<Note>& notes) {
	for (const auto& note : notes) {
		if (note.Section && std::isfinite(note.AbsTime)) { starts_.push_back(note.AbsTime); }
	}
}

bool BranchSections::Enter(ChartData& chart, double time) {
	if (passed_ || std::isnan(time)) { return true; } // 時刻の分からない出来事は今の区間に数える
	// 時刻 <= time の区切りの数 = 出来事の区間 (区切りのノーツと同じ時刻の出来事は新しい区間)
	const size_t section = (size_t)(std::upper_bound(starts_.begin(), starts_.end(), time) - starts_.begin());
	if (section < current_) { return false; }
	if (section > current_) {
		current_ = section;
		ResetBranchScore(chart);
	}
	return true;
}

void BranchSections::ResetBranchScore(ChartData& chart) {
	chart.BranchHitNote = 0;
	chart.BranchScore = 0;
	chart.BranchGood = 0;
	chart.BranchOk = 0;
	chart.BranchBad = 0;
	chart.BranchRoll = 0;
	chart.BranchRate = 0;
}

} // namespace tmg
