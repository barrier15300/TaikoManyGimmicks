#include "App/SkinLoading.h"
#include "App/GameContext.h"
#include "Chart/ChartInfo.h"
#include "Chart/ChartSource.h"
#include "Core/Dialog.h"
#include "Sdl/System.h"
#include "Util/Encoding.h"

namespace tmg {

void SkinLoading::Load(GameContext& ctx, const std::string& folder, bool keepScreenSize) {
	gfx::Clear();
	gfx::DrawString(0, 16, ctx.lang.Tr("スキン読み込み中..."), Rgb(255, 255, 255));
	gfx::Present();
	Skin& skin = ctx.skin;
	const GameConfig& config = ctx.config;
	const int screenW = skin.ScreenX, screenH = skin.ScreenY;
	sys::Log("skin: " + folder);
	skin.LoadConfig(folder);
	std::string screenProblem;
	if (skin.ScreenX != screenW || skin.ScreenY != screenH) {
		if (keepScreenSize) { screenProblem = ctx.lang.Tr("動画を書き出している間は、スキンの画面の大きさ (rx・ry) を変えません (書き出しが終わってから読み直してください)"); }
		else if (!sys::SetScreenSize(skin.ScreenX, skin.ScreenY)) { screenProblem = ctx.lang.Format("スキンの画面の大きさ (rx・ry) を変えられませんでした: {0}", sys::LastError()); }
		if (!screenProblem.empty()) {
			skin.ScreenX = screenW;
			skin.ScreenY = screenH;
		}
	}
	skin.LoadSounds(config.SeVolume255());
	ctx.elements.Load();
	skin.ApplySePlaySpeed(config.SePlaySpeed());
	ctx.field.Initialize(skin, config);
	if (!screenProblem.empty()) { Dialog::Show(screenProblem, "Skin", Dialog::Icon::Warning); }
}

const std::string& SkinLoading::Wanted(const GameContext& ctx) {
	return ctx.chartSkin.empty() ? ctx.config.SkinFolderName : ctx.chartSkin;
}

std::string SkinLoading::OfChart(const GameContext& ctx, const std::string& chartPath, std::string& problem) {
	if (!ctx.config.UseChartSkin) { return {}; }
	const std::filesystem::path path = Encoding::ToPath(chartPath);
	const std::optional<ChartFormat> format = ChartFormatOf(path);
	if (!format) { return {}; }
	// (ヘッダーだけ要るので、#INCLUDE で取り込むファイルは読まない)
	const auto source = ChartSource::Load(chartPath, *format, ChartSource::Includes::Skip);
	if (!source) { return {}; }
	const auto info = ChartInfoReader().Read(*source);
	if (!info || info->skin.empty()) { return {}; }
	const std::string& name = info->skin;
	std::error_code error;
	// 1. 譜面のフォルダからのパス (譜面に同梱したスキン)。Skins の中の名前と見分けるため、絶対パスにする (Skin::FolderPathOf)
	const std::filesystem::path bundled = std::filesystem::absolute(path.parent_path() / Encoding::ToPath(name), error).lexically_normal();
	if (!error && std::filesystem::is_regular_file(bundled / "skinconfig.json", error)) {
		std::string folder = Encoding::FromPath(bundled);
		while (folder.size() > 1 && (folder.back() == '/' || folder.back() == '\\')) { folder.pop_back(); }
		return folder;
	}
	// 2. Skins の中のフォルダ名
	const bool plainName = name.find_first_of("/\\") == std::string::npos;
	if (plainName && std::filesystem::is_regular_file(Encoding::ToPath(Skin::ConfigPathOf(name)), error)) { return name; }
	problem = ctx.lang.Format("譜面が決めたスキン「{0}」が見つかりません (SKIN: には、Skins の中のフォルダ名か、譜面のフォルダからのスキンのフォルダのパスを書きます)。今のスキンで演奏します", name);
	return {};
}

} // namespace tmg
