#include "Util/TextFile.h"
#include "Util/Encoding.h"
#include "Util/Text.h"
#include "Util/TextFileReader.h"

namespace tmg {

bool TextFile::LoadRaw(std::vector<std::string>& lines, const std::string& path) {
	// 改行の区切り方・文字コードの変換は TextFileReader と同じ
	TextFileReader reader;
	if (!reader.Read(path)) { return false; }
	lines.assign(reader.LineViews().begin(), reader.LineViews().end());
	return true;
}

bool TextFile::Load(std::vector<std::string>& lines, const std::string& path) {
	if (!LoadRaw(lines, path)) { return false; }
	for (auto& line : lines) {
		line = Text::Trim(Text::RemoveComment(line));
	}
	return true;
}

bool TextFile::Save(const std::vector<std::string>& lines, const std::string& path) {
	std::ofstream fs(Encoding::ToPath(path), std::ios::out);
	if (!fs.is_open()) { return false; }
	for (const auto& line : lines) {
		fs << line << '\n';
	}
	fs.close();
	return !fs.fail();
}

} // namespace tmg
