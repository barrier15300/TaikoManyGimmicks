#pragma once
#include "Platform.h"

namespace tmg {

// 画面全体の黒フェード (旧 FeedInBack と FeedPal)
//
// 「開始時刻・方向・長さ」だけを持ち、描画側が Alpha() で現在の濃さを計算する。
// 待ち合わせ (旧実装の FeedInBack のブロッキング) はしない。
// フェード中もロジックは止めない。フェードアウトが終わったかどうかを SceneDirector が IsActive() で見て画面を切り替える。
class FadeController {
public:
	static inline constexpr double DefaultDuration = 0.35; // (秒)

	// 黒へ (旧 FeedInBack(true))
	void StartFadeOut(double duration = DefaultDuration) { Start(Direction::ToBlack, duration); }
	// 黒から (旧 FeedInBack(false))
	void StartFadeIn(double duration = DefaultDuration) { Start(Direction::FromBlack, duration); }

	// フェード中か
	bool IsActive() const;

	// 現在の黒の濃さ (0..255)。フェードしていないときは 0
	// 黒へのフェードが終わった後は、次のフェードか Clear() まで真っ黒のまま
	// (画面を切り替える前の 1 フレームで、元の画面が素の明るさで見えてしまわないように)
	double Alpha() const;

	// 黒を外す (フェードインせずに次の画面を見せるとき)
	void Clear() { active_ = false; }

private:
	enum class Direction { ToBlack, FromBlack };

	void Start(Direction direction, double duration);
	double Elapsed() const; // (秒)

	bool active_ = false;
	Direction direction_ = Direction::ToBlack;
	long long startNs_ = 0;
	double duration_ = DefaultDuration; // (秒)
};

} // namespace tmg
