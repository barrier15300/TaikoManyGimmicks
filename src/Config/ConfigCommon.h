#pragma once
#include "Platform.h"
#include "Util/Text.h"
#include "Util/TextFile.h"
#include <nlohmann/json.hpp>

// GameConfig・KeyConfig の読み込みに共通の小物
namespace tmg::ConfigCommon {

// 知らせの文に出す JSON の値 (1 行。UTF-8 として壊れた文字は置き換える)
inline std::string ShownJson(const nlohmann::ordered_json& value) {
	return value.dump(-1, ' ', false, nlohmann::ordered_json::error_handler_t::replace);
}

// 旧形式の ini ("名前:値" の行) を読み、行ごとに f(名前, 値) を呼ぶ (どちらも前後の空白を取る)。読めなければ false
template<class F>
bool ForEachLegacyIniLine(const std::string& path, F&& f) {
	std::vector<std::string> lines;
	if (!TextFile::Load(lines, path)) { return false; }
	for (const auto& line : lines) {
		const std::string value = Text::Trim(Text::AfterColon(line));
		const std::string name = Text::Trim(Text::BeforeColon(line));
		f(name, value);
	}
	return true;
}

} // namespace tmg::ConfigCommon
