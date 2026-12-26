#include "Script/ScriptResources.h"
#include "Render/TextureSheet.h"
#include "Script/ShaderCompiler.h"
#include "Util/Encoding.h"

namespace tmg {

namespace {

// 前に読んだもの previous の key が、今のファイル (印 stamp) と同じなら取り出す (無ければ nullptr)
template<class T>
std::unique_ptr<T> TakeUnchanged(std::map<std::string, std::unique_ptr<T>>& previous, const std::string& key, const std::optional<FileIo::Stamp>& stamp) {
	const auto it = previous.find(key);
	return it != previous.end() && it->second != nullptr && stamp && it->second->stamp == stamp ? std::move(it->second) : nullptr;
}

} // namespace

const ScriptImage& ScriptResources::Image(const std::string& path, int dx, int dy, std::optional<double> width, std::optional<double> height, bool& loaded) {
	const std::string key = std::format("file|{}|{}|{}|{}|{}", path, dx, dy, width.value_or(-1), height.value_or(-1));
	std::unique_ptr<ScriptImage>& image = images_[key];
	const auto stamp = image == nullptr ? FileIo::StampOf(Encoding::ToPath(path)) : std::nullopt;
	if (image == nullptr && previous_ != nullptr) { image = TakeUnchanged(previous_->images_, key, stamp); }
	if (image == nullptr) {
		image = std::make_unique<ScriptImage>();
		TextureSheet sheet = TextureSheet::Load(path, dx, dy);
		if (!sheet.frames.empty() && sheet.frames.front().IsValid()) {
			image->width = width.value_or((double)sheet.width / dx);
			image->height = height.value_or((double)sheet.height / dy);
			image->frames = std::move(sheet.frames);
			image->stamp = stamp;
		}
	}
	loaded = !image->frames.empty();
	return *image;
}

const ScriptImage& ScriptResources::Canvas(const std::string& name, int width, int height) {
	std::unique_ptr<ScriptImage>& image = images_["canvas|" + name];
	if (image == nullptr) {
		image = std::make_unique<ScriptImage>();
		image->canvas = std::make_unique<ScriptCanvas>();
		image->canvas->target = gfx::Canvas::Make(width, height);
		image->frames.push_back(image->canvas->target);
		image->width = width;
		image->height = height;
	}
	return *image;
}

void ScriptResources::ClearCanvases(SkinScreen screen, bool shared) {
	const unsigned bit = 1u << (int)screen;
	for (const auto& [key, image] : images_) {
		ScriptCanvas* canvas = image->canvas.get();
		if (canvas != nullptr && (canvas->screens == bit || (shared && (canvas->screens & bit) != 0))) { canvas->Clear(); }
	}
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

const ScriptShader& ScriptResources::Shader(const std::string& path) {
	std::unique_ptr<ScriptShader>& shader = shaders_[path];
	if (shader == nullptr) {
		shader = std::make_unique<ScriptShader>();
		// (HLSL だけのもの・HLSL を書き換えたものは、ここで変換する)
		if (const std::optional<std::string> file = ShaderCompiler::Prepare(path, shader->error)) {
			shader->shader = gfx::EffectShader::Load(*file, shader->error);
		}
	}
	return *shader;
}

const ScriptVertexShader& ScriptResources::VertexShader(const std::string& path) {
	std::unique_ptr<ScriptVertexShader>& shader = vertexShaders_[path];
	if (shader == nullptr) {
		shader = std::make_unique<ScriptVertexShader>();
		if (const std::optional<std::string> file = ShaderCompiler::Prepare(path, shader->error, ShaderCompiler::Stage::Vertex)) {
			shader->shader = gfx::VertexShader::Load(*file, shader->error);
		}
	}
	return *shader;
}

const ScriptModel& ScriptResources::Model(const std::string& path) {
	std::unique_ptr<ScriptModel>& model = models_[path];
	if (model == nullptr) {
		model = std::make_unique<ScriptModel>();
		model->model = tmg::Model::Load(path, model->error);
	}
	return *model;
}

const ScriptSound& ScriptResources::Sound(const std::string& path, int voices, int volume255) {
	const std::string key = std::format("{}|{}", path, voices);
	std::unique_ptr<ScriptSound>& sound = sounds_[key];
	const auto stamp = sound == nullptr ? FileIo::StampOf(Encoding::ToPath(path)) : std::nullopt;
	if (sound == nullptr && previous_ != nullptr) {
		sound = TakeUnchanged(previous_->sounds_, key, stamp);
		if (sound != nullptr) {
			sound->sound.Stop();
			sound->sound.SetVolume255(volume255);
		}
	}
	if (sound == nullptr) {
		sound = std::make_unique<ScriptSound>();
		sound->path = path;
		sound->voices = voices;
		sound->sound = tmg::Sound::Load(path, voices);
		if (sound->sound.IsValid()) {
			sound->sound.SetVolume255(volume255);
			const int rate = sound->sound.Frequency();
			sound->seconds = rate > 0 ? (double)sound->sound.TotalSamples() / rate : 0;
			sound->loaded = true;
			sound->stamp = stamp; // (音の出力が無い間に読んだものは、引き継がない: 出力ができたら鳴らせるように)
		}
		else if (!audio::Available()) {
			// 音の出力を開けない (録画の音声には使えるので、読めるかと長さは、変換して調べる)
			audio::Pcm pcm;
			sound->loaded = audio::Decode(path, pcm);
			sound->seconds = sound->loaded && pcm.rate > 0 ? (double)pcm.frames / pcm.rate : 0;
		}
	}
	return *sound;
}

void ScriptResources::SetSoundVolume(int volume255) {
	for (auto& [key, sound] : sounds_) { sound->sound.SetVolume255(volume255); }
}

} // namespace tmg
