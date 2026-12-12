// 叩いたときの演出の入れ物 (Elements/hits.lua の C++ 版)
// add した順に、each で古いものから (演出, 経った秒) を渡す。続く秒を過ぎたものは捨てる (終わったときの関数があれば、それに渡す)。
// 持てるのは kMaxHits 個まで。add に数の上限を付けることもでき、輪の置き場 (リングバッファ) と同じに、いっぱいなら一番古いものを捨てて入れる
// (上書き。捨てたものは終わったことにしない)。
// (置き場は決まった大きさで、メモリを確保しない: std::vector などを使うと malloc・printf までつながって .wasm が 30KB ほどになり、
//  読むときに機械語にする時間が 1 つ 15ms ほど延びる。これなら数 KB・数 ms。
//  続く秒などは型に書く (Hits<演出, 0.3> hits;): 入れ物が 0 だけで作れるので、.wasm に 0 の並び (16KB ほど) を書かずに済む)
#pragma once
#include "tmg_skin.h"

inline constexpr int kMaxHits = 1024; // 持てる数 (hits.lua の MAX と同じ)

// Life: 続く秒。Finished: 続く秒を過ぎた (終わった) ものを受け取る関数 (始めた時刻, 演出)。省くと何もしない
template<class T, double Life, void (*Finished)(double start, const T& item) = nullptr>
class Hits {
public:
	void clear() { first_ = count_ = 0; }

	// 足す (start: 始めた時刻。省くと今)。limit: 数の上限 (0 以下なら kMaxHits)。いっぱいなら一番古いものを捨てる
	void add(const T& item, int limit = 0, double start = tmg::kNone) {
		expire();
		const int max = limit > 0 && limit < kMaxHits ? limit : kMaxHits;
		while (count_ >= max) { pop(); }
		entries_[(first_ + count_) % kMaxHits] = { std::isnan(start) ? tmg::now() : start, item };
		++count_;
	}

	// 続く秒を過ぎたもの (時刻が戻ったときのものも) を捨てる。続く秒を過ぎたものは、終わったときの関数に渡す
	void expire() {
		const double now = tmg::now();
		while (count_ > 0) {
			const Entry entry = entries_[first_];
			const double t = now - entry.start;
			if (t >= 0 && t < Life) { break; }
			pop();
			if constexpr (Finished != nullptr) {
				if (t >= Life) { Finished(entry.start, entry.item); }
			}
		}
	}

	// 古いものから f(演出, 経った秒)
	template<class F>
	void each(F f) {
		expire();
		const double now = tmg::now();
		for (int i = 0; i < count_; ++i) {
			const Entry& entry = entries_[(first_ + i) % kMaxHits];
			f(entry.item, now - entry.start);
		}
	}

private:
	struct Entry {
		double start;
		T item;
	};
	void pop() {
		first_ = (first_ + 1) % kMaxHits;
		--count_;
	}

	Entry entries_[kMaxHits]{};
	int first_ = 0; // 一番古いものの位置
	int count_ = 0; // 持っている数
};

// 爆発の画像の段 (0 良・1 可・2 大きい良・3 大きい可)。爆発しないもの (不可・連打) は -1 (TMG_EXPORT_HIT の judge・type から)
inline int explosion_row(int32_t judge, int32_t type) {
	if (judge != tmg::Good && judge != tmg::Ok) { return -1; }
	const bool small = type == '1' || type == '2';
	return (small ? 0 : 2) + (judge == tmg::Ok ? 1 : 0);
}

// 描き方の透明度 (Lua の alpha と同じに、小数は切り捨てて 0〜255 に)
inline int32_t alpha_of(double value) {
	if (!(value >= 0)) { return 0; }
	return value >= 255 ? 255 : (int32_t)std::floor(value);
}
