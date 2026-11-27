#pragma once
#include "App/GameContext.h"

namespace tmg {

// タイトル画面 (旧 TitleProcess / TitleDraw)
class TitleScene : public Scene {
public:
	explicit TitleScene(GameContext& ctx) : ctx_(ctx) {}
	void Update() override;
	void Draw() override;

private:
	GameContext& ctx_;
};

// リザルト画面 (旧 ResultProcess / ResultDraw)
class ResultScene : public Scene {
public:
	explicit ResultScene(GameContext& ctx) : ctx_(ctx) {}
	void Update() override;
	void Draw() override;

private:
	GameContext& ctx_;
};

} // namespace tmg
