#pragma once
#include "Platform.h"
#include "Core/InputFlag.h"
#include "Core/Clock.h"

namespace tmg {

// キーボード状態 (旧 KeyBuf / KeyInt と KeyProcess / KeyLongProcess)
//
// Poll() で全キーの InputFlag を 1 ティック分進める。
//   Triggered(key): そのティックに押されたか (旧 KeyProcess)
//   IsDown(key)   : 押されているか (旧 KeyLongProcess)
//   Presses()     : そのティックに押されたキーと、押した時刻 (押した順。太鼓の打面の判定に使う)
//
// 旧実装は「問い合わせたキーだけラッチを更新する」方式だったが、
// 処理と描画が 1 スレッドになった (疑似マルチスレッド) のに合わせて、毎ティック全キーを更新する方式にした。
// そのため「押した瞬間」は同じティック内なら何度問い合わせても true になる。
class KeyboardInput {
public:
	// 毎ティックの先頭で 1 回呼ぶ
	void Poll() {
		std::array<char, Key::Count> raw{};
		presses_.clear();
		input::KeyboardState(raw, &presses_);
		const bool blocking = Clock::NowNs() < blockUntilNs_;
		muted_ = false;
		for (int key = 0; key < 256; ++key) {
			const bool held = keys_[key].Press();
			keys_[key].Update(raw[key] != 0);
			// (前のティックで押していたキーを、このティックまでの間に離して、もう一度押した: 新しく押したことにする)
			if (held && raw[key] == input::KeyTapped) { keys_[key].state = InputFlag::State::Down; }
			// 受け付け停止中に押されたキーは、離すまで「押しっぱなし」扱い
			if (blocking && keys_[key].Down()) { keys_[key].state = InputFlag::State::Press; }
		}
		if (blocking) { presses_.clear(); }
	}

	bool IsDown(int key) const {
		return !muted_ && IsValid(key) && keys_[key].Press();
	}

	bool Triggered(int key) const {
		return !muted_ && IsValid(key) && keys_[key].Down();
	}

	const std::vector<input::KeyPress>& Presses() const {
		static const std::vector<input::KeyPress> none;
		return muted_ ? none : presses_;
	}

	// 左右どちらかの Shift・Ctrl を押しているか
	bool ShiftDown() const { return IsDown(Key::LShift) || IsDown(Key::RShift); }
	bool CtrlDown() const { return IsDown(Key::LControl) || IsDown(Key::RControl); }

	// このティックの間、ゲーム側からはどのキーも押されていないように見せる (次の Poll で戻る)
	// (文字入力中も判定などのロジックは動かしたいが、打っている文字でゲームが反応しないように)
	void MuteThisTick() { muted_ = true; }

	// 今押されている全キーを「押しっぱなし」扱いにする
	// (文字入力やフェードの直後に、その間押していたキーが「押した瞬間」として反応しないように)
	void LatchAllDown() {
		for (auto& key : keys_) {
			if (key.Press()) { key.state = InputFlag::State::Press; }
		}
		presses_.clear();
	}

	// 確定キーなどが次の画面に漏れないようにする:
	// 今押されているキーを押しっぱなし扱いにし、さらに duration 秒の間は新しく押されたキーも反応させない。
	// (文字入力の確定はイベントで、キーの状態 (input::KeyboardState) より先に届くことがあるため、
	//  LatchAllDown だけだと次のティックで Enter が「押した瞬間」になってしまう)
	void BlockNewPresses(double duration = 0.15) {
		LatchAllDown();
		blockUntilNs_ = Clock::NowNs() + (long long)(duration * 1e9);
	}

private:
	static bool IsValid(int key) { return key >= 0 && key < 256; }

	std::array<InputFlag, 256> keys_{};
	std::vector<input::KeyPress> presses_;
	long long blockUntilNs_ = 0;
	bool muted_ = false;
};

} // namespace tmg
