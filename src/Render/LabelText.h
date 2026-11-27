#pragma once
#include "Platform.h"

namespace tmg {

// 背景付きの小さい文字 (デバッグ表示・コマンドコンソール・譜面制作モードなど。スキンとは関係ない)
class LabelText {
public:
	LabelText() = delete;

	// コンソール風の等幅のフォント (gfx::DrawConsoleString)
	static void Console(float x, float y, unsigned int textColor, unsigned int backColor, int backAlpha, const std::string& text);
	// 既定のフォント
	static void Draw(float x, float y, unsigned int textColor, unsigned int backColor, int backAlpha, const std::string& text);
};

} // namespace tmg
