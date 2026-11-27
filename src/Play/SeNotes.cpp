#include "Play/SeNotes.h"
#include "Chart/ChartData.h"

namespace tmg {

namespace {

// 間隔は 16 分音符を 1 とする単位で測る (TJAPlayer3 の fBMSCROLLTime の差と同じ)。
// ちょうどの間隔かは、時刻の丸め (太鼓さん次郎の再現の 1ms 単位など) の分だけ余裕を持って比べる
constexpr double Tolerance = 0.05;
constexpr double Sixteenth = 1;
constexpr double Eighth = 2;
// これより空いていれば、16 分音符のまとまりの切れ目 (8 分 3 連符の間隔 4/3 より広い)
constexpr double Apart = 1.4;
// これより空いていれば、8 分音符のまとまりの切れ目
constexpr double EighthApart = 2.1;
// これより遅い BPM では、8 分音符の間隔の面・縁も 1 つずつ「ドン」「カッ」と読む
constexpr double SlowBpm = 120;
// 並びの外 (前・後ろに音符が無い)
constexpr double Far = std::numeric_limits<double>::infinity();

// 間隔を測る BPM (向きは見ない。読めない BPM なら 120 として)
double Tempo(double bpm) { return std::isfinite(bpm) && bpm != 0 ? std::abs(bpm) : 120; }

bool Small(char type) { return type == '1' || type == '2'; }

// 種類で決まる名前 (面・縁は並びで決めるので None)
SeNotes::Name FixedName(char type) {
	switch (type) {
	case '3': return SeNotes::BigDon;
	case '4': return SeNotes::BigKatsu;
	case '5': return SeNotes::Roll;
	case '6': return SeNotes::BigRoll;
	case '7': return SeNotes::Balloon;
	case '9': return SeNotes::Kusudama;
	default:  return SeNotes::None;
	}
}

bool Named(char type) { return Small(type) || FixedName(type) != SeNotes::None; }

// 時刻の順に並べた、1 つの分岐の音符
template<class Note>
class Sequence {
public:
	Sequence(const std::vector<Note>& notes, const std::vector<int>& order) : notes_(notes), order_(order), gaps_(order.size(), Far) {
		// 次の音符までの間隔は、手前の音符の BPM で測る (BPM が変わっても、拍の数え方は手前のまま)
		for (size_t k = 0; k + 1 < order.size(); ++k) {
			gaps_[k] = (At(k + 1).AbsTime - At(k).AbsTime) * Tempo(At(k).BPM) / 15;
		}
	}

	size_t Size() const { return order_.size(); }
	const Note& At(size_t k) const { return notes_[(size_t)order_[k]]; }
	// k 番目の種類 (並びの外は '\0')
	char Type(std::ptrdiff_t k) const { return InRange(k) ? At((size_t)k).Type : '\0'; }
	// k 番目から k+1 番目までの間隔 (並びの外にかかれば Far)
	double Gap(std::ptrdiff_t k) const { return InRange(k) ? gaps_[(size_t)k] : Far; }

	// k 番目から count 個の面が、間隔 gap で並び (gapOk)、前後が apart 以上空いているか
	template<class GapOk>
	bool IsolatedDons(std::ptrdiff_t k, int count, GapOk gapOk, double apart) const {
		if (Gap(k - 1) < apart || Gap(k + count - 1) < apart) { return false; }
		for (int i = 0; i < count; ++i) {
			if (Type(k + i) != '1' || (i + 1 < count && !gapOk(Gap(k + i)))) { return false; }
		}
		return true;
	}

private:
	bool InRange(std::ptrdiff_t k) const { return k >= 0 && (size_t)k < order_.size(); }

	const std::vector<Note>& notes_;
	const std::vector<int>& order_;
	std::vector<double> gaps_; // k 番目から次の音符までの間隔 (最後は Far)
};

// 面・縁 (k 番目) を、まとまりの最後として「ドン」「カッ」と読むか (そうでなければ「ド」「カ」)
template<class Note>
bool EndsPhrase(const Sequence<Note>& s, std::ptrdiff_t k) {
	const double previous = s.Gap(k - 1), next = s.Gap(k);
	if (next > Eighth + Tolerance) { return true; } // 後ろが 8 分音符より空いている
	if (next < Apart) { return false; }             // 後ろが詰まっている (16 分音符・8 分 3 連符まで)
	if (previous <= Apart) { return true; }         // 詰まった続きの最後で、後ろが空く (「ドドン」の「ドン」)
	if (next < Eighth - Tolerance) { return false; }
	// ここからは、後ろが 8 分音符
	return (Tempo(s.At((size_t)k).BPM) < SlowBpm && previous >= Eighth - Tolerance) // 遅い曲の 8 分音符
		|| next + s.Gap(k + 1) <= Eighth + Sixteenth + Tolerance                  // 8 分空けて 16 分 (「ドン ドドン」)
		|| !Small(s.Type(k + 1));                                                 // 大音符・連打の前
}

// 並びの名前を names に書く (only が true の番号だけ)
template<class Note>
void NameSequence(const Sequence<Note>& s, const std::vector<int>& order, const std::vector<bool>& only, std::vector<std::int8_t>& names) {
	const std::ptrdiff_t n = (std::ptrdiff_t)s.Size();
	std::vector<SeNotes::Name> seq((size_t)n);
	for (std::ptrdiff_t k = 0; k < n; ++k) {
		const char type = s.Type(k);
		seq[(size_t)k] = type == '1' ? (EndsPhrase(s, k) ? SeNotes::Don : SeNotes::Do)
			: type == '2' ? (EndsPhrase(s, k) ? SeNotes::Katsu : SeNotes::Ka)
			: FixedName(type);
	}
	// 「コ」は、前後が空いた決まった形だけ (ほかの続きは「ドドドドン」)
	const auto close = [](double gap) { return gap <= Sixteenth + Tolerance; };
	const auto eighth = [](double gap) { return std::abs(gap - Eighth) <= Tolerance; };
	for (std::ptrdiff_t k = 0; k < n; ++k) {
		if (s.IsolatedDons(k, 3, close, Apart)) {
			seq[(size_t)k + 1] = SeNotes::Ko; // ドコドン (16 分音符以内)
		} else if (s.IsolatedDons(k, 5, close, Apart)) {
			seq[(size_t)k + 1] = seq[(size_t)k + 3] = SeNotes::Ko; // ドコドコドン
		} else if (s.IsolatedDons(k, 3, eighth, EighthApart) && Tempo(s.At((size_t)k + 1).BPM) >= SlowBpm) {
			seq[(size_t)k + 1] = SeNotes::Ko; // 8 分音符のドコドン
		}
	}
	for (std::ptrdiff_t k = 0; k < n; ++k) {
		const int index = order[(size_t)k];
		if (only[(size_t)index]) { names[(size_t)index] = seq[(size_t)k]; }
	}
}

template<class Note>
std::vector<std::int8_t> BuildFor(const std::vector<Note>& notes) {
	std::vector<std::int8_t> names(notes.size(), SeNotes::None);
	// 分岐ごとの並び (共通の音符と、その分岐の音符)。共通の音符の名前は普通譜面の並びで決める (分岐が無ければ 1 回だけ)
	const bool branched = std::any_of(notes.begin(), notes.end(), [](const Note& note) { return note.IsBranch != BranchType::Null; });
	for (const BranchType branch : { BranchType::Normal, BranchType::Expert, BranchType::Master }) {
		if (!branched && branch != BranchType::Normal) { break; }
		std::vector<int> order;
		std::vector<bool> only(notes.size(), false);
		for (int i = 0; i < (int)notes.size(); ++i) {
			const Note& note = notes[(size_t)i];
			if (note.DummyFlag || !Named(note.Type) || !std::isfinite(note.AbsTime)) { continue; }
			if (note.IsBranch != BranchType::Null && note.IsBranch != branch) { continue; }
			order.push_back(i);
			only[(size_t)i] = note.IsBranch == branch || (note.IsBranch == BranchType::Null && branch == BranchType::Normal);
		}
		std::stable_sort(order.begin(), order.end(), [&](int a, int b) { return notes[(size_t)a].AbsTime < notes[(size_t)b].AbsTime; });
		NameSequence(Sequence<Note>(notes, order), order, only, names);
	}
	return names;
}

} // namespace

std::vector<std::int8_t> SeNotes::Build(const ChartData& chart) {
	std::vector<std::int8_t> names;
	chart.ForEachNoteList([&](const auto& notes) { names = BuildFor(notes); });
	return names;
}

} // namespace tmg
