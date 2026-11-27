#include "Skin/SkinConfigReader.h"
#include "Config/ConfigCommon.h"
#include "Util/Encoding.h"
#include "Util/FileIo.h"
#include "Util/Localization.h"
#include "Util/NumberParse.h"

namespace tmg {

std::optional<SkinConfigReader::Json> SkinConfigReader::Parse() const {
	const std::optional<std::string> text = FileIo::ReadFileBytes(Encoding::ToPath(path_));
	if (!text) {
		warnings_.push_back(lang_.Format("{0} がありません (または開けません)", path_));
		return std::nullopt;
	}
	try {
		// (先頭の UTF-8 の BOM は nlohmann::json が読み飛ばす)
		Json root = Json::parse(*text, nullptr, true, true);
		if (root.is_object()) { return root; }
		warnings_.push_back(lang_.Format("{0} の全体を {{ … }} で書いてください", path_));
	}
	catch (const Json::parse_error& error) {
		const size_t at = (std::min)(error.byte, text->size());
		const auto line = 1 + std::count(text->begin(), text->begin() + (std::ptrdiff_t)at, '\n');
		warnings_.push_back(lang_.Format("{0} の {1} 行目あたりで、JSON の書き方が違います (文字コードは UTF-8 で書いてください)", path_, line));
	}
	catch (const Json::exception&) {
		// (書き方は合っているが読めない値: double に入らない大きさの数 "1e999" など。受けないと、起動のたびに落ちる)
		warnings_.push_back(lang_.Format("{0} に、読めない値があります (大きすぎる数など)", path_));
	}
	return std::nullopt;
}

void SkinConfigReader::ReadFields(const Fields& fields, const Json& object, const std::string& where) const {
	for (const auto& [name, value] : object.items()) {
		const auto field = std::find_if(fields.begin(), fields.end(), [&](const Field& f) { return f.name == name; });
		if (field != fields.end()) {
			field->read(value, Join(where, name));
			continue;
		}
		std::string known;
		for (const Field& f : fields) { known += (known.empty() ? "" : "・") + f.name; }
		warnings_.push_back(lang_.Format("{0} の {1}: 知らない名前です (使えるのは {2})", path_, Join(where, name), known));
	}
}

SkinConfigReader::Read SkinConfigReader::Object(Fields fields) const {
	return [this, fields = std::move(fields)](const Json& value, const std::string& where) {
		if (value.is_object()) { ReadFields(fields, value, where); }
		else { warnings_.push_back(lang_.Format("{0} の {1}: {{ … }} で書いてください", path_, where)); }
	};
}

SkinConfigReader::Read SkinConfigReader::ObjectOr(std::string single, Fields fields) const {
	return [this, single = std::move(single), fields = std::move(fields)](const Json& value, const std::string& where) {
		if (value.is_object()) {
			ReadFields(fields, value, where);
			return;
		}
		for (const Field& field : fields) {
			if (field.name == single) { field.read(value, where); }
		}
	};
}

SkinConfigReader::Read SkinConfigReader::Text(std::string& dst) const {
	return [this, &dst](const Json& value, const std::string& where) {
		if (value.is_string()) { dst = value.get<std::string>(); }
		else { warnings_.push_back(lang_.Format("{0} の {1}: 文字列で書いてください", path_, where)); }
	};
}

SkinConfigReader::Read SkinConfigReader::Integer(int& dst, int minimum, int maximum) const {
	return [this, &dst, minimum, maximum](const Json& value, const std::string& where) {
		const std::optional<double> number = AsNumber(value);
		if (number && *number >= minimum && *number <= maximum) { dst = (int)*number; }
		else { Reject(value, where, dst); }
	};
}

SkinConfigReader::Read SkinConfigReader::Number(double& dst, double minimum) const {
	return [this, &dst, minimum](const Json& value, const std::string& where) {
		const std::optional<double> number = AsNumber(value);
		if (number && *number >= minimum) { dst = *number; }
		else { Reject(value, where, dst); }
	};
}

SkinConfigReader::Read SkinConfigReader::Names(std::optional<std::vector<std::string>>& dst) const {
	return [this, &dst](const Json& value, const std::string& where) {
		if (!value.is_array() || !std::all_of(value.begin(), value.end(), [](const Json& item) { return item.is_string(); })) {
			warnings_.push_back(lang_.Format("{0} の {1}: 要素の名前を [ \"background.lua\", \"notes.lua\" ] のように並べてください。読みません", path_, where));
			return;
		}
		dst = value.get<std::vector<std::string>>();
	};
}

void SkinConfigReader::Warn(const std::string& where, const std::string& message) const {
	warnings_.push_back(lang_.Format("{0} の {1}: {2}", path_, where, message));
}

std::optional<double> SkinConfigReader::AsNumber(const Json& value) {
	if (!value.is_number()) { return std::nullopt; }
	const double number = value.get<double>();
	return std::isfinite(number) ? std::optional(number) : std::nullopt;
}

void SkinConfigReader::Reject(const Json& value, const std::string& where, double fallback) const {
	warnings_.push_back(lang_.Format("{0} の {1}: 「{2}」は使えません。既定の {3} を使います", path_, where, ConfigCommon::ShownJson(value), NumberParse::ToString(fallback)));
}

} // namespace tmg
