#pragma once
#include "Platform.h"
#include "Core/Clock.h"

namespace tmg {

// 画面 (旧 SecneType)
enum class SceneId {
	End,
	Title,
	SongSelect,
	ChartLoad,
	Playing,
	Result,
	Config,
};

// 画面の名前 (ログ用)
constexpr std::string_view SceneName(SceneId id) {
	switch (id) {
	case SceneId::End:        return "End";
	case SceneId::Title:      return "Title";
	case SceneId::SongSelect: return "SongSelect";
	case SceneId::ChartLoad:  return "ChartLoad";
	case SceneId::Playing:    return "Playing";
	case SceneId::Result:     return "Result";
	case SceneId::Config:     return "Config";
	}
	return "?";
}

// 現在の画面 (旧グローバル ProgressFlag)
class SceneState {
public:
	SceneId Current() const { return current_; }
	bool Is(SceneId id) const { return current_ == id; }

	// すぐに切り替える
	// (フェードアウト中は、その先の画面がもう決まっているので無視する)
	void ChangeTo(SceneId id) { if (!IsTransitioning()) { current_ = id; } }
	// 黒へフェードしてから切り替える (旧 FeedInBack(true); ProgressFlag = id;)
	// 実際の切り替えは SceneDirector がフェード完了後に行う。フェード中も今の画面の Update は動き続ける
	void FadeTo(SceneId id) { if (!IsTransitioning()) { fadeRequest_ = id; } }

	// フェードアウトして画面を切り替える途中か
	bool IsTransitioning() const { return transitionTarget_.has_value(); }
	// 切り替える先の画面 (切り替える途中でなければ無い)
	std::optional<SceneId> TransitionTarget() const { return transitionTarget_; }

	// ---- SceneDirector 用 ----
	std::optional<SceneId> TakeFadeRequest() {
		auto request = fadeRequest_;
		fadeRequest_.reset();
		return request;
	}
	void BeginTransition(SceneId next) { transitionTarget_ = next; }
	// フェードアウトが終わったら呼ぶ。切り替えた先の画面を返す
	SceneId FinishTransition() {
		current_ = *transitionTarget_;
		transitionTarget_.reset();
		return current_;
	}
	// 終了時など、遷移中でも必ず切り替える
	void ForceChangeTo(SceneId id) {
		transitionTarget_.reset();
		fadeRequest_.reset();
		current_ = id;
	}
private:
	SceneId current_ = SceneId::Title;
	std::optional<SceneId> fadeRequest_;
	std::optional<SceneId> transitionTarget_;
};

// メインループが、1 フレーム描く間にゲーム処理 (Proc) を何回回せたかを数える (デバッグ表示用)。
// 眠って待つ時間と描く時間は入れないので、眠らずに回し続けたら 1 秒に何回回せるかも分かる
class LoopMeter {
public:
	void Start() { windowStartNs_ = Clock::NowNs(); }

	// ループ 1 回分の始まり (イベントを読む前) と終わり (Proc の後)
	void BeginStep() { stepStartNs_ = Clock::NowNs(); }
	void EndStep() {
		if (stepStartNs_ == 0) { return; } // (イベントを読んでいる間に、その中で数え終えた: ウィンドウをつかんで動かしているとき)
		const long long took = Clock::NowNs() - stepStartNs_;
		busyNs_ += took;
		longestNs_ = (std::max)(longestNs_, took);
		stepStartNs_ = 0;
		++steps_;
	}

	// 1 フレーム描くごとに呼ぶ。表示する値は 1 秒ごとに、その 1 秒の平均に入れ替える (FPS と同じ)
	void AddFrame() {
		++frames_;
		const long long now = Clock::NowNs();
		if (now - windowStartNs_ < 1'000'000'000) { return; }
		stepsPerFrame_ = (double)steps_ / frames_;
		stepsPerSecond_ = busyNs_ > 0 ? steps_ * 1e9 / busyNs_ : 0;
		longestStep_ = longestNs_ / 1e9;
		windowStartNs_ = now;
		busyNs_ = longestNs_ = 0;
		steps_ = frames_ = 0;
	}

	// 直近の 1 秒の値
	double StepsPerFrame() const { return stepsPerFrame_; }   // 1 フレームの間に回せた回数
	double StepsPerSecond() const { return stepsPerSecond_; } // 眠らず・描かずに回し続けたときの、1 秒の回数
	double LongestStep() const { return longestStep_; }       // いちばん時間のかかった 1 回 (秒)

private:
	long long windowStartNs_ = 0;
	long long stepStartNs_ = 0; // 0 なら、ループ 1 回分の外
	long long busyNs_ = 0;      // 今の 1 秒のうち、ループを回していた時間
	long long longestNs_ = 0;   // 今の 1 秒で、いちばん時間のかかった 1 回
	int steps_ = 0;
	int frames_ = 0;
	double stepsPerFrame_ = 0;
	double stepsPerSecond_ = 0;
	double longestStep_ = 0;
};

} // namespace tmg
