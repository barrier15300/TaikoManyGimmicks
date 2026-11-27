#pragma once
#include "Platform.h"

namespace tmg {

// 1 キー分の押下状態 (ユーザー提供の Input.h をそのまま取り込んだもの)
//   毎ティック Update(押されているか) を呼ぶと、次の 4 状態を遷移する
//   Release → Down (押した瞬間) → Press (押しっぱなし) → Up (離した瞬間) → Release
struct InputFlag {

	enum class State : uint8_t {
		Down = 0b0001,
		Press = 0b0010,
		Up = 0b0100,
		Release = 0b1000,
		field = 0b1111,
	};
	static constexpr uint8_t _bitand(State lhs, State rhs) {
		return (uint8_t)lhs & (uint8_t)rhs;
	}
	static constexpr uint8_t _bitor(State lhs, State rhs) {
		return (uint8_t)lhs | (uint8_t)rhs;
	}
	static constexpr uint8_t _bitxor(State lhs, State rhs) {
		return (uint8_t)lhs ^ (uint8_t)rhs;
	}
	static bool _bitcomp(State lhs, State rhs) {
		return _bitand(lhs, rhs) == (uint8_t)rhs;
	}

	bool Down() const {
		return _bitcomp(state, State::Down);
	}
	bool Press() const {
		return _bitcomp(state, State::Press) || Down();
	}
	bool Up() const {
		return _bitcomp(state, State::Up);
	}
	bool Release() const {
		return _bitcomp(state, State::Release) || Up();
	}

	// flag: key pressing flag. true is pressing, false is away pressing.
	void Update(bool flag) {
		constexpr uint8_t fieldmask = (uint8_t)State::field;
		constexpr uint8_t pressmask = _bitor(State::Down, State::Press);
		constexpr uint8_t updatedmask = _bitor(State::Down, State::Release);

		uint8_t i_aon = (uint8_t)flag - 1;
		uint8_t s_aon = (-((int8_t)state & pressmask)) >> 7;

		state = static_cast<State>(
			((i_aon ^ pressmask) & (s_aon ^ updatedmask)) & fieldmask
		);
	}

	State state = State::Release;
};

} // namespace tmg
