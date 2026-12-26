#pragma once
#include "Platform.h"
#include "Core/KeyboardInput.h"
#include "Core/MouseInput.h"
#include <bitset>

namespace tmg {

// 描くフレームごとにまとめた、キーボードとマウスのボタンの状態 (スキンの key_down・mouse_pressed など)
//
// KeyboardInput・MouseInput の「押した瞬間」はティックごとのもので、1 フレームの間に何ティックも進むことがある (FastInput・録画の書き出し)。
// ここでは、前のフレームより後に押された・離されたものを集めておき、フレームの初めに、そのフレームのものにする。
//   - 押したことにするのは、ゲームに伝わったものだけ (コマンドの文字の入力・画面の下の知らせのクリックなど、ほかが使ったものと、
//     BlockNewPresses の間に押したものは入らない)。
//     離したことになるのは、押したことにしたものだけ (前の画面で押したまま入った画面では、押している・離した、だけになる)
//   - 録画の書き出し中は、実際のキー・ボタンを見ずに、演奏データのものにする (BeginReplay・Set)
class FrameInput {
public:
	// 番号: キーはキーコード (Key::xx)、マウスのボタンはその後ろ
	static inline constexpr int MouseLeft = Key::Count, MouseRight = Key::Count + 1, MouseMiddle = Key::Count + 2;
	static inline constexpr int Count = Key::Count + 3;
	using States = std::bitset<Count>;

	// ティックごとに 1 回 (コマンドの入力などが、そのティックの入力を使った後に)
	void Collect(const KeyboardInput& keys, const MouseInput& mouse) {
		if (replaying_) { return; }
		for (int key = 1; key < Key::Count; ++key) { Follow(key, keys.Triggered(key), keys.IsDown(key)); }
		constexpr std::array<int, Count - Key::Count> buttons = { Mouse::Left, Mouse::Right, Mouse::Middle };
		for (int i = 0; i < (int)buttons.size(); ++i) { Follow(Key::Count + i, mouse.Triggered(buttons[(size_t)i]), mouse.IsDown(buttons[(size_t)i])); }
	}
	// 1 つを、押した・離したことにする (今と同じなら何もしない)
	void Set(int index, bool down) {
		if (index <= 0 || index >= Count || held_[(size_t)index] == down) { return; }
		held_[(size_t)index] = down;
		(down ? nextPressed_ : nextReleased_)[(size_t)index] = true;
	}
	// 録画の書き出し: 始める (何も押していないところから)・終える
	void BeginReplay() {
		Clear();
		replaying_ = true;
	}
	void EndReplay() {
		if (replaying_) { Clear(); }
		replaying_ = false;
	}
	// 今押しているもの (演奏データの記録)
	const States& Held() const { return held_; }

	// フレームを描く前に 1 回。entered: 画面に入ったばかり (前の画面で押した・離したものは数えない)
	void BeginFrame(bool entered) {
		pressed_ = entered ? States() : nextPressed_;
		released_ = entered ? States() : nextReleased_;
		nextPressed_.reset();
		nextReleased_.reset();
	}
	// 押しているか・このフレームで押したか・離したか (前のフレームより後に押してすぐ離したら、押したと離したの両方になる)
	enum class Query { Down, Pressed, Released };
	bool Is(int index, Query query) const {
		if (index <= 0 || index >= Count) { return false; }
		switch (query) {
		case Query::Pressed:  return pressed_[(size_t)index];
		case Query::Released: return released_[(size_t)index];
		default:              return held_[(size_t)index];
		}
	}

private:
	void Follow(int index, bool triggered, bool down) {
		if (triggered) {
			Set(index, false); // (押したままに見えていても、間で離して押し直している)
			Set(index, true);
		}
		else if (!down) { Set(index, false); }
	}
	void Clear() {
		for (States* states : { &held_, &nextPressed_, &nextReleased_, &pressed_, &released_ }) { states->reset(); }
	}

	States held_;                        // 押しているもの
	States nextPressed_, nextReleased_;  // 前のフレームより後に押された・離されたもの
	States pressed_, released_;          // このフレームのもの
	bool replaying_ = false;
};

} // namespace tmg
