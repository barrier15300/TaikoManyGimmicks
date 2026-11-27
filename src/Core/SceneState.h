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

// ロジック処理 (Proc) の 1 秒あたり回数 (旧 SubProcessCount / SubProcessTime)
class TickCounter {
public:
	void Start() {
		windowStartNs_ = NowNs();
		count_ = 0;
	}
	// ロジック 1 ティックの終わりに呼ぶ
	void Tick() {
		if (Elapsed() >= 1) {
			windowStartNs_ = NowNs();
			count_ = 1;
		}
		else {
			++count_;
		}
	}
	// 描画用: 現在の TPS
	int TicksPerSecond() const {
		return (int)(1 / (Elapsed() / count_));
	}

private:
	static long long NowNs() { return Clock::NowNs(); }
	double Elapsed() const { return (NowNs() - windowStartNs_) / 1e9; } // (秒)

	std::atomic<long long> windowStartNs_ = 0;
	std::atomic<int> count_ = 0;
};

} // namespace tmg
