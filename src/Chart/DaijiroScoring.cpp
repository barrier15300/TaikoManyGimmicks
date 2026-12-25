#include "Chart/DaijiroScoring.h"
#include "Chart/ChartData.h"
#include "Chart/ChartInfo.h"

namespace tmg {

namespace {

bool IsBig(char type) { return type == '3' || type == '4' || type == '6'; }

bool IsNote(const TJANoteData& note) { return note.Type >= '1' && note.Type <= '4'; }

// base 点に、大音符・ゴーゴーの倍率を掛けた点 (掛ける前と後に、10 点に満たない端数を切り捨てる)
int Points(double base, bool big, bool gogo) {
	constexpr double kMost = 1e9;      // (とても大きい SCOREINIT: でも、数があふれないように)
	constexpr double kRounding = 1e-6; // (ちょうど 10 の倍数になる数が、計算の誤差で 10 点下がらないように)
	const double tens = std::floor(std::clamp(base, 0., kMost) / 10 + kRounding);
	return (int)(std::min)(std::floor(tens * (big ? 2 : 1) * (gogo ? 12 : 10) / 10 + kRounding) * 10, kMost);
}

// 点を分ける段: 分岐の外と #M。どちらにも音符が無ければ #N、それも無ければ #E (推定)
BranchType SharedLane(const ChartData& chart) {
	std::array<bool, 4> written{}; // BranchType ごと
	for (const TJANoteData& note : chart.TJANoteDatas) {
		if (IsNote(note)) { written[(size_t)chart.LaneOf(note)] = true; }
	}
	if (written[(size_t)BranchType::Null] || written[(size_t)BranchType::Master]) { return BranchType::Master; }
	return written[(size_t)BranchType::Normal] ? BranchType::Normal : BranchType::Expert;
}

// 分岐の外と、段 shared に書いてある音符 (ダミーも)。時刻の順
std::vector<const TJANoteData*> WrittenNotes(const ChartData& chart, BranchType shared) {
	std::vector<const TJANoteData*> notes;
	for (const TJANoteData& note : chart.TJANoteDatas) {
		const BranchType lane = chart.LaneOf(note);
		if (IsNote(note) && (lane == BranchType::Null || lane == shared)) { notes.push_back(&note); }
	}
	std::stable_sort(notes.begin(), notes.end(), [](const TJANoteData* a, const TJANoteData* b) { return a->DaijiroTime < b->DaijiroTime; });
	return notes;
}

} // namespace

DaijiroScoring::DaijiroScoring(const ChartData& chart, const CourseInfo& course) {
	const ScoreHeader& header = course.score;
	mode_ = header.mode.value_or(2);
	if (header.init && *header.init > 0) {
		init_ = *header.init;
		diff_ = header.diff.value_or(0);
	}
	else if (mode_ == 0) { init_ = diff_ = 1000; } // (推定)
	else if (header.initLine) { Share(chart, course); }
	else if (const size_t count = WrittenNotes(chart, SharedLane(chart)).size(); count > 0) {
		init_ = 1000000. / (double)count;
		diff_ = init_ / 4;
	}
}

int DaijiroScoring::Step(long combo) const {
	switch (mode_) {
	case 0: return combo >= 200 ? 1 : 0;
	case 1: return (int)(std::min)(combo / 10, 10L);
	default: return combo < 10 ? 0 : combo < 30 ? 1 : combo < 50 ? 2 : combo < 100 ? 4 : 8;
	}
}

int DaijiroScoring::Hit(long combo, const TJANoteData& note, bool ok) const {
	const int good = Points(init_ + diff_ * Step(combo), IsBig(note.Type), note.DaijiroGogo);
	const int bonus = mode_ != 0 && mode_ != 1 && combo > 0 && combo % 100 == 0 ? 10000 : 0;
	return (ok ? good / 20 * 10 : good) + bonus;
}

int DaijiroScoring::RollHit(const TJANoteData& note) const {
	const bool big = IsBig(note.Type);
	const int points = mode_ == 1 ? (big ? 360 : 300) : (big ? 200 : 100);
	return Points(points, false, note.DaijiroGogo);
}

int DaijiroScoring::BalloonHit(const TJANoteData& note, bool popped, bool early) const {
	return Points(!popped ? 300 : note.Type == '9' && !early ? 1000 : 5000, false, note.DaijiroGogo);
}

// 境目は、中に書いた 2 つ目の 9 の時刻 (OpenRolls が 8 にしてある)。無ければ長さの 60 %。長さの無いものは、いつも遅い。
// (録画では、長さの 53 % で割ると 5000 点、72 % で割ると 1000 点。境目そのものと 2 つ目の 9 は、大次郎4 の説明から)
bool DaijiroScoring::PopsEarly(const ChartData& chart, const TJANoteData& note, double now) {
	const auto& notes = chart.TJANoteDatas;
	const size_t index = (size_t)(&note - notes.data());
	const size_t end = note.RollEndIndex;
	if (end <= index || end >= notes.size()) { return false; }
	const double length = notes[end].AbsTime - note.AbsTime;
	if (length < DaijiroEnvironment::FrameLength) { return false; } // (割るのは、始まりを過ぎた最初のコマ。もう終わりを過ぎている)
	double limit = note.AbsTime + length * 0.6;
	for (size_t i = index + 1; i < end; ++i) {
		if (notes[i].Type == '8' && notes[i].BranchBlock == note.BranchBlock) {
			limit = notes[i].AbsTime;
			break;
		}
	}
	return now < limit;
}

// 基本点 = (天井点 − 10000 × (音符の数 ÷ 100 の整数部) − 連打の点) ÷ 重みの和 (10 点単位に四捨五入)、差 = 基本点の 1/4 (10 点単位に切り捨て)。
// 重みは、基本点を 1、差を 1/4 としたときの、続けて全部叩いた 1 打ごとの点。
// 確かめた方法: SCOREINIT: が空の譜面の録画 5 本 (★10 が 4 本、★13 が 1 本) の基本点と差が、どれもこの式で出る
void DaijiroScoring::Share(const ChartData& chart, const CourseInfo& course) {
	const BranchType shared = SharedLane(chart);
	const std::vector<const TJANoteData*> notes = WrittenNotes(chart, shared);
	double weight = 0;
	for (size_t i = 0; i < notes.size(); ++i) {
		weight += (1 + Step((long)i + 1) / 4.) * (IsBig(notes[i]->Type) ? 2 : 1) * (notes[i]->DaijiroGogo ? 1.2 : 1);
	}
	if (weight == 0) { return; }
	const double rest = Ceiling(course) - 10000. * (double)(notes.size() / 100) - RollPoints(chart, shared);
	init_ = (std::max)(std::round(rest / weight / 10), 1.) * 10; // (音符がとても多くても、0 点にはしない)
	diff_ = std::floor(init_ / 40) * 10;
}

// アーケードの太鼓の達人と同じ表とみなす (推定)。録画で確かめたのは、おに ★10 (1,191,387〜1,203,436 点の間) と ★13 (1,336,560〜1,408,480 点の間) だけ
double DaijiroScoring::Ceiling(const CourseInfo& course) {
	const int level = course.DisplayLevel();
	switch (course.course) {
	case 0: return 280000. + 20000. * level;
	case 1: return 350000. + 50000. * level;
	case 2: return 500000. + 50000. * level;
	default: return 650000. + 50000. * level + (level >= 10 ? 50000 : 0);
	}
}

double DaijiroScoring::RollPoints(const ChartData& chart, BranchType shared) const {
	constexpr double kHitsPerSec = 15;       // オートの連打の速さ (4 コマに 1 打)
	constexpr double kFirstHit = 0.5 / 60;   // 1 打目は、始点を過ぎた最初のコマ (平均で半コマ後)
	const auto& notes = chart.TJANoteDatas;
	double points = 0;
	for (const TJANoteData& note : notes) {
		if (!IsRollOrBalloonType(note.Type) || note.RollEndIndex >= notes.size()) { continue; }
		// (段の始まりより前に置いた連打は、叩けない)
		const BranchType lane = chart.LaneOf(note);
		const int group = chart.BranchGroupOf(note);
		if (lane != BranchType::Null && !(lane == shared && note.DaijiroTime >= chart.BranchDatas[(size_t)group].DaijiroTime)) { continue; }
		const double seconds = notes[note.RollEndIndex].AbsTime - note.AbsTime;
		if (!(seconds > kFirstHit)) { continue; }
		const double hits = std::ceil((seconds - kFirstHit) * kHitsPerSec);
		if (IsRollType(note.Type)) {
			points += hits * RollHit(note);
			continue;
		}
		const double count = (std::max)(note.BalloonCount, 1);
		const bool popped = hits >= count;
		points += (popped ? count - 1 : hits) * BalloonHit(note, false, false);
		if (popped) { points += BalloonHit(note, true, PopsEarly(chart, note, note.AbsTime + kFirstHit + (count - 1) / kHitsPerSec)); }
	}
	return points;
}

} // namespace tmg
