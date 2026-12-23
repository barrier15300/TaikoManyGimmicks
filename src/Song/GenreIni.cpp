#include "Song/GenreIni.h"
#include "Config/GameConfig.h"
#include "Util/Encoding.h"
#include "Util/NumberParse.h"
#include "Util/Text.h"
#include "Util/TextFileReader.h"

namespace tmg {

std::optional<GenreIni> GenreIni::Read(const std::filesystem::path& folder) {
	const std::filesystem::path path = folder / FileName;
	std::error_code error;
	if (!std::filesystem::is_regular_file(path, error)) { return std::nullopt; }
	GenreIni ini;
	TextFileReader reader;
	if (!reader.Read(Encoding::FromPath(path))) { return ini; }
	for (const std::string_view raw : reader.LineViews()) {
		const std::string_view line = Text::RemoveCommentView(raw);
		const size_t equal = line.find('=');
		if (equal == std::string_view::npos) { continue; }
		const std::string_view key = Text::TrimView(line.substr(0, equal));
		const std::string value(Text::TrimView(line.substr(equal + 1)));
		if (key == "GenreName") { ini.name = value; }
		else if (key == "GenreCaption") { ini.caption = value; }
		else if (key == "GenreColor") {
			if (int color = 0; NumberParse::TryInt(value.starts_with('#') ? value.substr(1) : value, color, 16)) { ini.color = (std::uint32_t)color & 0xFFFFFF; }
		}
		else if (key == "EnvironmentMode") {
			ini.environment = GameConfig::ParseEnvironment(value);
			ini.badEnvironment = ini.environment ? std::string() : value;
		}
	}
	return ini;
}

std::vector<std::filesystem::path> GenreIni::FoldersAbove(const std::filesystem::path& chart, const std::vector<std::filesystem::path>& roots) {
	constexpr size_t kMaxDepth = 32;
	std::vector<std::filesystem::path> folders;
	std::error_code error;
	for (std::filesystem::path at = chart.parent_path(); !at.empty() && folders.size() < kMaxDepth; at = at.parent_path()) {
		folders.push_back(at);
		const bool root = std::any_of(roots.begin(), roots.end(), [&](const std::filesystem::path& r) { return std::filesystem::equivalent(r, at, error); });
		if (root || at == at.parent_path()) { break; }
	}
	return folders;
}

std::filesystem::path GenreIni::FolderOf(const std::filesystem::path& chart, const std::vector<std::filesystem::path>& roots) {
	const std::vector<std::filesystem::path> folders = FoldersAbove(chart, roots);
	std::error_code error;
	const auto found = std::find_if(folders.begin(), folders.end(), [&](const std::filesystem::path& folder) { return std::filesystem::is_regular_file(folder / FileName, error); });
	if (found != folders.end()) { return *found; }
	return folders.empty() ? std::filesystem::path() : folders.back();
}

std::optional<GameEnvironment> GenreIni::EnvironmentOf(const std::filesystem::path& chart, const std::vector<std::filesystem::path>& roots) {
	for (const std::filesystem::path& folder : FoldersAbove(chart, roots)) {
		if (const auto ini = Read(folder); ini && ini->environment) { return ini->environment; }
	}
	return std::nullopt;
}

} // namespace tmg
