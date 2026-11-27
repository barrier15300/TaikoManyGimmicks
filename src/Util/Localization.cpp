#include "Util/Localization.h"
#include "Util/Encoding.h"
#include <nlohmann/json.hpp>

namespace tmg {

bool Localization::Load(const std::string& code, std::string& error) {
	strings_.store(nullptr);
	code_ = code.empty() ? std::string(DefaultCode) : code;
	const std::filesystem::path path = Folder / Encoding::ToPath(code_ + ".json");
	std::ifstream in(path, std::ios::binary);
	if (!in) {
		if (code_ == DefaultCode) { return true; } // 日本語はファイルが無くてもよい (コードの言葉のまま)
		// (訳を読めなかったときの知らせなので、日本語と英語の両方で書く)
		error = "言語のファイルがありません (The language file was not found): " + Encoding::FromPath(path);
		return false;
	}
	try {
		const nlohmann::json json = nlohmann::json::parse(in, nullptr, true, true); // (コメントも読む)
		auto table = std::make_shared<Table>();
		if (const auto found = json.find("Strings"); found != json.end() && found->is_object()) {
			for (const auto& [key, value] : found->items()) {
				// 空の訳は「まだ訳していない」(日本語のまま出す)
				if (value.is_string() && !value.get<std::string>().empty()) { table->emplace(key, value.get<std::string>()); }
			}
		}
		strings_.store(std::move(table));
		return true;
	}
	catch (const nlohmann::json::exception& e) {
		error = "言語のファイルを読めません (The language file could not be read): " + Encoding::FromPath(path) + " (" + e.what() + ")";
		return false;
	}
}

std::string Localization::Tr(std::string_view text) const {
	const std::shared_ptr<const Table> table = strings_.load();
	if (table == nullptr || table->empty()) { return std::string(text); }
	const auto found = table->find(std::string(text));
	return found != table->end() ? found->second : std::string(text);
}

std::string Localization::Fill(const std::string& pattern, const std::string* values, size_t count) {
	std::string out;
	out.reserve(pattern.size());
	for (size_t i = 0; i < pattern.size(); ++i) {
		const char c = pattern[i];
		if ((c == '{' || c == '}') && i + 1 < pattern.size() && pattern[i + 1] == c) { // {{ → {、}} → }
			out += c;
			++i;
			continue;
		}
		if (c == '{') {
			const size_t close = pattern.find('}', i + 1);
			size_t index = 0;
			bool number = close != std::string::npos && close > i + 1;
			for (size_t k = i + 1; number && k < close; ++k) {
				if (pattern[k] < '0' || pattern[k] > '9') { number = false; break; }
				index = index * 10 + (size_t)(pattern[k] - '0');
			}
			if (number) {
				if (index < count) { out += values[index]; }
				i = close;
				continue;
			}
		}
		out += c;
	}
	return out;
}

std::vector<Localization::Available> Localization::List() {
	std::vector<Available> list{ Available{ std::string(DefaultCode), "日本語" } };
	std::error_code error;
	for (const auto& entry : std::filesystem::directory_iterator(Folder, error)) {
		const std::filesystem::path& path = entry.path();
		if (!entry.is_regular_file(error) || path.extension() != L".json") { continue; }
		const std::string code = Encoding::FromPath(path.stem());
		if (code == DefaultCode) { continue; }
		std::string name = code;
		try {
			std::ifstream in(path, std::ios::binary);
			const nlohmann::json json = nlohmann::json::parse(in, nullptr, true, true);
			if (const auto found = json.find("Name"); found != json.end() && found->is_string()) { name = found->get<std::string>(); }
		}
		catch (const nlohmann::json::exception&) {}
		list.push_back(Available{ code, name });
	}
	std::sort(list.begin() + 1, list.end(), [](const Available& a, const Available& b) { return a.code < b.code; });
	return list;
}

} // namespace tmg
