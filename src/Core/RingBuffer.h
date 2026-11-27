#pragma once
#include "Platform.h"

namespace tmg {

// 容量固定のリングバッファ (FIFO)
//
//   - 記憶域は std::array を 1 つ持つだけで、追加・削除でヒープを一切使わない (メモリの断片化が起きない)
//   - 満杯で PushBack すると一番古い要素を上書きする (演出のように「古いものから消えてよい」用途向け)
//   - 添字 0 が一番古く、Size()-1 が一番新しい。古い順に回せば「後から起きたものを手前に描く」になる
template<class T, size_t Capacity>
class RingBuffer {
	static_assert(Capacity > 0, "RingBuffer の容量は 1 以上");
public:
	static inline constexpr size_t kCapacity = Capacity;

	size_t Size() const { return size_; }
	bool Empty() const { return size_ == 0; }
	bool Full() const { return size_ == Capacity; }

	// 末尾 (一番新しい位置) に追加する。満杯なら一番古い要素を捨てて入れる
	void PushBack(const T& value) {
		if (Full()) { PopFront(); }
		items_[Physical(size_)] = value;
		++size_;
	}

	// 一番古い要素を捨てる (中身は既定値に戻す)
	void PopFront() {
		if (Empty()) { return; }
		items_[head_] = T();
		head_ = (head_ + 1) % Capacity;
		--size_;
	}

	T& Front() { return items_[head_]; }
	const T& Front() const { return items_[head_]; }

	// index 番目に古い要素 (0 が一番古い)
	T& operator[](size_t index) { return items_[Physical(index)]; }
	const T& operator[](size_t index) const { return items_[Physical(index)]; }

	void Clear() {
		while (!Empty()) { PopFront(); }
		head_ = 0;
	}

	// 先頭から、pred が true を返す間だけ捨てる (寿命が同じものを古い順に入れているなら、終わったものは必ず先頭に並ぶ)
	template<class Pred>
	void PopFrontWhile(Pred pred) {
		while (!Empty() && pred(Front())) { PopFront(); }
	}

private:
	size_t Physical(size_t index) const { return (head_ + index) % Capacity; }

	std::array<T, Capacity> items_{};
	size_t head_ = 0;  // 一番古い要素の位置
	size_t size_ = 0;
};

} // namespace tmg
