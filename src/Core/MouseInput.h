#pragma once
#include "Platform.h"
#include "Core/InputFlag.h"
#include "Core/Clock.h"

namespace tmg {

// マウス状態。KeyboardInput と同じく毎ティックの先頭で Poll() する
//
// ボタンはキーボードと同じく InputFlag で状態を持つ (input::MouseButtons の押下状態から 1 ティック分進める)。
// (旧実装の DxLib の入力ログ (GetMouseInputLog2) は 1 回のクリックで複数のイベントが残ることがあり、
//  同じクリックが何度も処理される原因になっていたため使わない)
class MouseInput {
public:
	struct Click {
		int button = 0; // Mouse::Left など
		int x = 0;
		int y = 0;
	};

	void Poll() {
		if (!replaying_) { input::MousePosition(x_, y_); }
		wheel_ = input::MouseWheel();
		wheelTotal_ += wheel_;
		presses_.clear();

		const int raw = input::MouseButtons(true);
		const bool blocking = Clock::NowNs() < blockUntilNs_;
		for (auto& button : buttons_) {
			button.flag.Update((raw & button.mask) != 0);
			if (button.flag.Down()) {
				if (blocking) {
					button.flag.state = InputFlag::State::Press; // 離すまで反応させない
					continue;
				}
				presses_.push_back(Click{ button.mask, x_, y_ });
			}
			if (button.flag.Up()) {
				++releaseCount_;
				lastRelease_ = Click{ button.mask, x_, y_ };
			}
		}
		if (blocking) { wheel_ = 0; }
	}

	int X() const { return x_; }
	int Y() const { return y_; }
	// 位置だけを読み直す (スキンがマウスを動かしたとき。次の Poll を待たずに、動かした位置を読めるように)
	void RefreshPosition() {
		if (!replaying_) { input::MousePosition(x_, y_); }
	}
	// 演奏データの書き出し中: 位置を演奏データのものにする (EndReplayPosition まで、Poll・RefreshPosition は実際のマウスを読まない)
	void SetReplayPosition(int x, int y) {
		replaying_ = true;
		x_ = x;
		y_ = y;
	}
	void EndReplayPosition() { replaying_ = false; }

	// このティックのホイール回転量 (奥へ回すと正)
	int Wheel() const { return wheel_; }
	// このティックにボタンが押された位置 (1 回の押下につき 1 つ)
	const std::vector<Click>& Presses() const { return presses_; }
	// KeyboardInput と同じ: button (Mouse::Left など) がこのティックに押されたか・押されているか
	bool Triggered(int button) const {
		return std::ranges::any_of(presses_, [button](const Click& click) { return click.button == button; });
	}
	bool IsDown(int button) const {
		return std::ranges::any_of(buttons_, [button](const Button& b) { return b.mask == button && b.flag.Press(); });
	}

	// 描画側など、ティックより間隔の粗い処理向け: 累計値の差分で変化を知る
	int WheelTotal() const { return wheelTotal_; }
	int ReleaseCount() const { return releaseCount_; }
	const Click& LastRelease() const { return lastRelease_; }

	// KeyboardInput::MuteThisTick と同じ: このティックのクリックとホイールを無かったことにする
	void MuteThisTick() {
		presses_.clear();
		wheel_ = 0;
	}

	// KeyboardInput::BlockNewPresses と同じ: 押されているボタンは離すまで、duration 秒の間は新しい押下も無視する
	void BlockNewPresses(double duration = 0.15) {
		for (auto& button : buttons_) {
			if (button.flag.Press()) { button.flag.state = InputFlag::State::Press; }
		}
		presses_.clear();
		blockUntilNs_ = Clock::NowNs() + (long long)(duration * 1e9);
	}

private:
	struct Button {
		int mask = 0;
		InputFlag flag;
	};

	int x_ = 0;
	int y_ = 0;
	bool replaying_ = false; // 位置を演奏データのものにしている (SetReplayPosition)
	int wheel_ = 0;
	int wheelTotal_ = 0;
	std::array<Button, 3> buttons_{ Button{ Mouse::Left }, Button{ Mouse::Right }, Button{ Mouse::Middle } };
	std::vector<Click> presses_;
	int releaseCount_ = 0;
	Click lastRelease_;
	long long blockUntilNs_ = 0;
};

} // namespace tmg
