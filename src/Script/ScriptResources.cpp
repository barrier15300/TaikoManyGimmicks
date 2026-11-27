#include "Script/ScriptResources.h"
#include "Render/TextureSheet.h"

namespace tmg {

const ScriptImage& ScriptResources::Image(const std::string& path, int dx, int dy, std::optional<double> width, std::optional<double> height, bool& loaded) {
	std::unique_ptr<ScriptImage>& image = images_[std::format("file|{}|{}|{}|{}|{}", path, dx, dy, width.value_or(-1), height.value_or(-1))];
	if (image == nullptr) {
		image = std::make_unique<ScriptImage>();
		TextureSheet sheet = TextureSheet::Load(path, dx, dy);
		if (!sheet.frames.empty() && sheet.frames.front().IsValid()) {
			image->width = width.value_or((double)sheet.width / dx);
			image->height = height.value_or((double)sheet.height / dy);
			image->frames = std::move(sheet.frames);
			image->atlas = std::move(sheet.atlas);
		}
	}
	loaded = !image->frames.empty();
	return *image;
}

const ScriptFont& ScriptResources::Font(const std::string& file, const std::string& name, int size, int thick, int edge, int space, bool& loaded) {
	loaded = true;
	if (!file.empty() && !fontFiles_.contains(file)) {
		loaded = tmg::Font::AddFile(file);
		if (loaded) { fontFiles_.insert(file); }
	}
	std::unique_ptr<ScriptFont>& font = fonts_[std::format("font|{}|{}|{}|{}|{}", name, size, thick, edge, space)];
	if (font == nullptr) {
		font = std::make_unique<ScriptFont>();
		font->font = tmg::Font::Create(name, size, thick, edge);
		if (font->font.IsValid()) { font->font.SetSpace(space); }
		font->size = size;
	}
	return *font;
}

} // namespace tmg
