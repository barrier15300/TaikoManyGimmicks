#include "Render/LabelText.h"

namespace tmg {

namespace {

void DrawBack(float x, float y, int width, unsigned int color, int alpha) {
	gfx::SetBlend(gfx::Blend::Alpha, alpha);
	gfx::DrawBox((int)x, (int)y, (int)(x + width), (int)(y + 16), color);
	gfx::SetBlend(gfx::Blend::Normal);
}

} // namespace

void LabelText::Console(float x, float y, unsigned int textColor, unsigned int backColor, int backAlpha, const std::string& text) {
	DrawBack(x, y, gfx::ConsoleStringWidth(text), backColor, backAlpha);
	gfx::DrawConsoleString(x, y, text, textColor);
}

void LabelText::Draw(float x, float y, unsigned int textColor, unsigned int backColor, int backAlpha, const std::string& text) {
	DrawBack(x, y, gfx::StringWidth(text), backColor, backAlpha);
	gfx::DrawString(x, y, text, textColor);
}

} // namespace tmg
