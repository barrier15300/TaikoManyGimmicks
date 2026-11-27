#pragma once
#include "App/GameContext.h"
#include "Chart/ChartLoader.h"
#include "Core/Clock.h"

namespace tmg {

// 譜面読み込み画面 (旧 ChartLoadProcess / ChartLoadDraw)
class ChartLoadScene : public Scene {
public:
	explicit ChartLoadScene(GameContext& ctx) : ctx_(ctx), loader_(ctx) {}

	// 選曲画面の描画中に毎フレーム呼ぶ: 次に表示する Tips/おみくじを選び直す
	void RollTip() { tip_ = sys::Random(105); }

	void OnEnter() override {
		drawnSinceEnter_ = false;
		started_ = false;
	}
	// 先に読み込み画面を 1 回描いてから読み始める (旧 WaitVSync(2) の代わり)
	// 譜面の解析は読み込み用のスレッドで、曲は別のスレッドで読む (Sound::LoadAsync) ので、その間も読み込み画面は動き続ける
	void Update() override {
		if (!started_) {
			if (!drawnSinceEnter_) { return; }
			started_ = true; // 読み込みは 1 回だけ (読み込み後のフェードアウト中も Update は呼ばれる)
			loader_.Start();
			if (!loader_.IsBusy()) { BlockInputs(); } // すぐ終わった (曲リストが空など)
			return;
		}
		// WAVEURL: の音源を取得している間は Esc で中止できる
		if (loader_.IsFetching() && ctx_.input.Triggered(Key::Escape)) {
			loader_.CancelFetch();
			BlockInputs();
			return;
		}
		// 譜面の解析中も Esc で止められる (止まったら選曲画面へ戻る)
		if (loader_.IsParsing() && ctx_.input.Triggered(Key::Escape)) { loader_.CancelParse(); }
		// 読めなかった譜面を直すのを待っている間は、Esc で選曲画面へ
		if (loader_.IsWaitingFix() && ctx_.input.Triggered(Key::Escape)) {
			loader_.GiveUpFix();
			BlockInputs();
			return;
		}
		if (loader_.IsBusy() && loader_.Update()) { BlockInputs(); }
	}
	void Draw() override;

private:
	// 読み込み中 (エラーのダイアログを含む) に押したキーが次の画面で反応しないように
	void BlockInputs() {
		ctx_.input.BlockNewPresses();
		ctx_.mouse.BlockNewPresses();
	}

	std::string TipText() const;

	GameContext& ctx_;
	ChartLoader loader_;

	int tip_ = 0;             // 0..99: Tips、100..105: おみくじ (旧 WinMain の rand)
	bool drawnSinceEnter_ = false;
	bool started_ = false;   // 読み込みを始めたか
};

} // namespace tmg
