#include "Play/PlaySession.h"

namespace tmg {

// ------------------------------------------------------------
// #SECTION の区切り
// ------------------------------------------------------------

void BranchSections::Build(const ChartData& chart) {
	starts_.clear();
	current_ = 0;
	passed_ = chart.Daijiro();
	chart.ForEachNoteList([&](const auto& notes) {
		for (size_t i = 0; i < notes.size(); ++i) {
			if (notes[i].Section && std::isfinite(notes[i].AbsTime)) { starts_.push_back({ notes[i].AbsTime, i }); }
		}
	});
	std::ranges::stable_sort(starts_, {}, &Start::time);
}

// 良・可 (score: 足す点)
int PlaySession::AwardHit(HitKind kind, int score, bool countBranch) {
	const bool good = kind == HitKind::Good;
	++(good ? chart.Good : chart.Ok);
	AddCombo();
	AddScore(chart.Score, score);
	if (countBranch) {
		++(good ? chart.BranchGood : chart.BranchOk);
		AddScore(chart.BranchScore, score); // 分岐条件 (#BRANCHSTART s) 用
	}
	chart.SoulProgress += good ? chart.SoulGain() : chart.SoulGain() / 2;
	return score;
}

void PlaySession::AwardBad(bool countBranch) {
	++chart.Bad;
	chart.Combo = 0;
	if (countBranch) { ++chart.BranchBad; }
	chart.SoulProgress -= chart.SoulAddProgress * 2;
}

bool BranchSections::Divides(const ChartData& chart, size_t from, size_t to) const {
	return std::any_of(starts_.begin() + (std::ptrdiff_t)from, starts_.begin() + (std::ptrdiff_t)to, [&](const Start& start) { return chart.OnPlayableBranch((int)start.note); });
}

bool BranchSections::Enter(ChartData& chart, double time) {
	if (passed_ || std::isnan(time)) { return true; } // 時刻の分からない出来事は今の区間に数える
	// 時刻 <= time の区切りの数 = 出来事の区間 (区切りのノーツと同じ時刻の出来事は新しい区間)
	const size_t section = (size_t)(std::ranges::upper_bound(starts_, time, {}, &Start::time) - starts_.begin());
	if (section < current_) { return !Divides(chart, section, current_); }
	const bool divided = Divides(chart, current_, section);
	current_ = section;
	if (divided) { ResetBranchScore(chart); }
	return true;
}

void BranchSections::ResetBranchScore(ChartData& chart) {
	chart.BranchScore = 0;
	chart.BranchGood = 0;
	chart.BranchOk = 0;
	chart.BranchBad = 0;
	chart.BranchRoll = 0;
	chart.BranchRate = 0;
}

} // namespace tmg
