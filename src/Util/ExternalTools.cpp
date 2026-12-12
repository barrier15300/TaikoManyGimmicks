#include "Util/ExternalTools.h"
#include "Util/Encoding.h"
#include "Util/Text.h"

namespace tmg {

std::optional<std::filesystem::path> ExternalTools::Find(std::string_view name) {
	std::filesystem::path path = Folder / Encoding::ToPath(std::string(name));
#ifdef _WIN32
	if (Text::ToLower(Encoding::FromPath(path.extension())) != ".exe") { path += L".exe"; }
#endif
	std::error_code error;
	if (!std::filesystem::is_regular_file(path, error)) { return std::nullopt; }
	const std::filesystem::path absolute = std::filesystem::absolute(path, error);
	return error ? path : absolute;
}

std::string ExternalTools::Locate(const std::string& nameOrPath) {
	const std::filesystem::path path = Encoding::ToPath(nameOrPath);
	if (nameOrPath.empty() || path.has_parent_path() || path.has_root_name()) { return nameOrPath; }
	if (const std::optional<std::filesystem::path> found = Find(nameOrPath)) { return Encoding::FromPath(*found); }
	return nameOrPath;
}

std::filesystem::path ExternalTools::Dxc() {
#ifdef _WIN32
	return Folder / L"dxc" / L"dxc.exe";
#else
	return Folder / L"dxc" / L"bin" / L"dxc";
#endif
}

} // namespace tmg
