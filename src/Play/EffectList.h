#pragma once
#include "Platform.h"
#include "Play/NoteIndex.h"

namespace tmg {

// 時刻を過ぎると効く命令の一覧 (NoteTimeline が、種類ごとに 1 つ持つ)。
// どれが効いているかは覚えず、いつも渡された時刻から求める (Taken)。時刻を戻せば、その時刻の様子に戻る。
//
// 覚えるのは、譜面分岐で決まることだけ: 命令は、その段が叩ける間に時刻を過ぎると効く。効いたものは、後で叩けない段になっても、効いたまま
// (範囲の後ろにある、分岐の外の音符にも効いているため)。段が変わったら ChangeLanes を呼ぶ
class EffectList {
public:
	// どこまで過ぎたか
	class Clock {
	public:
		static constexpr double kNever = -std::numeric_limits<double>::infinity();
		double before = kNever; // この時刻より前は過ぎた
		double upTo = kNever;   // この時刻までは、ちょうどのものも過ぎた (譜面制作モードで止めた時刻)
		bool Passed(double time) const { return time < before || time <= upTo; }
	};

	// 命令を、書かれた順に加える (time を過ぎると効く。note: 付いているノーツ)
	void Clear();
	void Add(double time, int note) { effects_.push_back({ time, note }); }
	// 効く順 (LastTaken・Rank・CountPassed) が要るか。段が変わって今から効く、もう時刻を過ぎていたものどうしの順も選ぶ
	// (どちらでも、もう効いたものの後で、これから過ぎるものの前)
	enum class Order { None, LateByTime, LateAsWritten };
	// 加え終わった
	void Finish(Order order);

	size_t Size() const { return effects_.size(); }
	double TimeOf(size_t k) const { return effects_[k].time; }
	int NoteOf(size_t k) const { return effects_[k].note; }
	// 今の段が変わった (か、始めから: last を初めのままにする)。last: 前に進めたときの時刻
	void ChangeLanes(const ChartData& chart, const Clock& last);

	// k 番目 (加えた順) の命令が効いたか
	bool Taken(size_t k, const Clock& now) const { return effects_[k].open && now.Passed(effects_[k].time); }
	// 時刻を過ぎた数。段が変わらず、これも変わらなければ、どの命令の Taken も変わらない
	size_t CountPassed(const Clock& now) const {
		return (size_t)(std::partition_point(times_.begin(), times_.end(), [&](double time) { return now.Passed(time); }) - times_.begin());
	}
	// k 番目の命令が何番目に効くか (大きいほど後)
	int Rank(size_t k) const { return effects_[k].rank; }
	// 最後に効いたもの (無ければ -1)
	int LastTaken(const Clock& now) const {
		for (size_t i = order_.size(); i-- > 0;) {
			if (Taken((size_t)order_[i], now)) { return order_[i]; }
		}
		return -1;
	}

private:
	class Effect {
	public:
		double time = 0;
		int note = 0;
		int rank = 0;
		bool open = false; // 時刻を過ぎれば効くか (今の段で叩けるか、もう効いた)
	};
	Order kind_ = Order::None;
	std::vector<Effect> effects_; // 書かれた順
	std::vector<double> times_;   // 時刻の順
	std::vector<int> byTime_;     // 段を考えないときの、効く順 (NoteIndex::SortSteps)
	std::vector<int> order_;      // 効く順
};

} // namespace tmg
