#pragma once
#include "Platform.h"
#include "Core/Clock.h"

namespace tmg {

// 押し続けたときのくり返し (メニューのカーソルなど)。
// 押した瞬間に 1 回、押し続けると delay 秒 (DAS) たってから interval 秒 (ARR) ごとに 1 回ずつ動かす。
// いくつかのキー・向きを 1 つで受け持ち、最後に押したもの (id) だけをくり返す
class KeyRepeat {
public:
	// id: 調べるキー・向き (0 は使わない)。triggered: このフレームで押した。held: 押している。
	// 動かすときは true
	bool Update(int id, bool triggered, bool held, double delaySeconds, double intervalSeconds) {
		const long long now = Clock::NowNs();
		if (triggered) {
			id_ = id;
			sinceNs_ = lastNs_ = now;
			return true;
		}
		if (id_ != id) { return false; }
		if (!held) {
			id_ = 0;
			return false;
		}
		if (now - sinceNs_ < (long long)(delaySeconds * 1e9) || now - lastNs_ < (long long)(intervalSeconds * 1e9)) { return false; }
		lastNs_ = now;
		return true;
	}
	// くり返しをやめる (次に押すまで動かさない)
	void Reset() { id_ = 0; }

private:
	int id_ = 0;            // くり返しているキー・向き (0 なら無し)
	long long sinceNs_ = 0; // 押し始めた時刻
	long long lastNs_ = 0;  // 最後に動かした時刻
};

} // namespace tmg
