#include "Skin/SkinSetting.h"
#include "Skin/SkinConfigReader.h"
#include "Config/ConfigCommon.h"
#include "Util/Localization.h"
#include "Util/NumberParse.h"
#include "Util/Text.h"

namespace tmg {

namespace {

using Json = nlohmann::ordered_json;

// 整数の項目にできる数か (int に入る整数)
bool IsWhole(double value) {
	return value == std::floor(value) && value >= (double)INT_MIN && value <= (double)INT_MAX;
}

} // namespace

// ------------------------------------------------------------
// SkinText
// ------------------------------------------------------------

bool SkinText::Read(const Json& value) {
	texts_.clear();
	if (value.is_string()) {
		texts_.emplace_back("", value.get<std::string>());
		return true;
	}
	if (!value.is_object() || value.empty()) { return false; }
	for (const auto& [code, text] : value.items()) {
		if (!text.is_string()) {
			texts_.clear();
			return false;
		}
		texts_.emplace_back(code, text.get<std::string>());
	}
	return true;
}

std::string SkinText::In(std::string_view code) const {
	for (std::string_view wanted : { code, std::string_view(), std::string_view("ja") }) {
		for (const auto& [textCode, text] : texts_) {
			if (textCode == wanted) { return text; }
		}
	}
	return texts_.empty() ? std::string() : texts_.front().second;
}

// ------------------------------------------------------------
// SkinSetting
// ------------------------------------------------------------

SettingInfo SkinSetting::InLanguage(std::string_view code) const {
	SettingInfo shown = info;
	shown.label = label.In(code);
	if (shown.label.empty()) { shown.label = info.name; }
	shown.description = description.In(code);
	shown.unit = unit.In(code);
	shown.choiceLabels.clear();
	for (const SkinText& choice : choiceLabels) { shown.choiceLabels.push_back(choice.In(code)); }
	return shown;
}

void SkinSetting::ReadAll(const SkinConfigReader& reader, const Json& value, const std::string& where, const std::string& skin, std::vector<SkinSetting>& dst) {
	const Localization& lang = reader.Lang();
	if (!value.is_object()) {
		reader.Warn(where, lang.Tr("{ \"名前\": { \"label\": …, \"default\": … }, … } で書いてください。読みません"));
		return;
	}
	for (const auto& [name, item] : value.items()) {
		const std::string at = where + "." + name;
		if (Text::TrimView(name).empty()) {
			reader.Warn(at, lang.Tr("設定の名前が空です。読みません"));
			continue;
		}
		if (!item.is_object()) {
			reader.Warn(at, lang.Tr("{ \"label\": …, \"default\": … } で書いてください。読みません"));
			continue;
		}
		SkinSetting setting;
		SettingInfo& info = setting.info;
		info.name = name;
		info.category = SettingCategory::Skin;
		info.effect = SettingEffect::Skin; // (要素の load が読むことがあるので、変えたら読み直す)

		// 中身を読む (型は default と choices で決める)
		const Json* defaultValue = nullptr;
		const Json* choices = nullptr;
		std::optional<double> min, max, step;
		std::vector<std::string> rangeKeys; // 書いてあった min・max・step (数の項目でなければ知らせる)
		for (const auto& [key, field] : item.items()) {
			const std::string fieldAt = at + "." + key;
			if (key == "label" || key == "description" || key == "unit") {
				SkinText& text = key == "label" ? setting.label : key == "description" ? setting.description : setting.unit;
				if (!text.Read(field)) { reader.Warn(fieldAt, lang.Tr("文字列か、言語ごとの文字列 ({ \"ja\": \"…\", \"en\": \"…\" }) で書いてください")); }
			}
			else if (key == "default") { defaultValue = &field; }
			else if (key == "choices") { choices = &field; }
			else if (key == "min" || key == "max" || key == "step") {
				rangeKeys.push_back(key);
				const std::optional<double> number = SkinConfigReader::AsNumber(field);
				if (!number || (key == "step" && *number <= 0)) {
					reader.Warn(fieldAt, lang.Format(key == "step" ? TrKey("「{0}」は使えません (0 より大きい数で書いてください)") : TrKey("「{0}」は使えません (数で書いてください)"), ConfigCommon::ShownJson(field)));
					continue;
				}
				(key == "min" ? min : key == "max" ? max : step) = number;
			}
			else { reader.Warn(fieldAt, lang.Format("知らない名前です (使えるのは {0})", "label・description・default・choices・min・max・step・unit")); }
		}

		std::string defaultText;
		if (choices != nullptr) {
			// 選ぶ項目: { "値": "出す名前", … } か [ "値", … ]
			info.type = SettingType::Choice;
			if (choices->is_object()) {
				for (const auto& [choice, shown] : choices->items()) {
					SkinText text;
					if (!text.Read(shown)) { reader.Warn(at + ".choices." + choice, lang.Tr("文字列か、言語ごとの文字列 ({ \"ja\": \"…\", \"en\": \"…\" }) で書いてください")); }
					info.choices.push_back(choice);
					setting.choiceLabels.push_back(std::move(text));
				}
			}
			else if (choices->is_array() && std::all_of(choices->begin(), choices->end(), [](const Json& choice) { return choice.is_string(); })) {
				for (const Json& choice : *choices) {
					info.choices.push_back(choice.get<std::string>());
					setting.choiceLabels.emplace_back();
				}
			}
			if (info.choices.empty()) {
				reader.Warn(at + ".choices", lang.Tr("選べる値を { \"値\": \"出す名前\", … } か [ \"値\", … ] で 1 つ以上書いてください。この設定は読みません"));
				continue;
			}
			defaultText = info.choices.front();
			if (defaultValue != nullptr) {
				if (const std::optional<std::string> chosen = defaultValue->is_string() ? info.Normalize(defaultValue->get<std::string>()) : std::nullopt) { defaultText = *chosen; }
				else { reader.Warn(at + ".default", lang.Format("choices のどれかを書いてください。初めの {0} を使います", defaultText)); }
			}
		}
		else if (defaultValue != nullptr && defaultValue->is_boolean()) {
			// オン・オフ
			info.type = SettingType::Bool;
			defaultText = defaultValue->get<bool>() ? "true" : "false";
		}
		else if (const std::optional<double> number = defaultValue != nullptr ? SkinConfigReader::AsNumber(*defaultValue) : std::nullopt) {
			// 数 (default・min・max・step がすべて整数なら整数の項目)
			const bool whole = IsWhole(*number) && (!min || IsWhole(*min)) && (!max || IsWhole(*max)) && (!step || IsWhole(*step));
			info.type = whole ? SettingType::Int : SettingType::Double;
			info.min = min.value_or(-std::numeric_limits<double>::infinity());
			info.max = max.value_or(std::numeric_limits<double>::infinity());
			info.step = step.value_or(1);
			if (info.min > info.max) {
				reader.Warn(at, lang.Tr("min が max より大きいので、範囲を付けません"));
				info.min = -std::numeric_limits<double>::infinity();
				info.max = std::numeric_limits<double>::infinity();
			}
			const double clamped = std::clamp(*number, info.min, info.max);
			defaultText = whole ? NumberParse::ToString((int)clamped) : NumberParse::ToString(clamped);
			if (clamped != *number) { reader.Warn(at + ".default", lang.Format("min〜max の外なので {0} にします", defaultText)); }
			rangeKeys.clear();
		}
		else {
			reader.Warn(at, lang.Tr("default に true / false か数を書くか、choices に選べる値を書いてください。この設定は読みません"));
			continue;
		}
		if (!rangeKeys.empty()) { reader.Warn(at, lang.Tr("min・max・step は、数の設定にだけ書けます (読みません)")); }
		info.field = SkinSettingField{ skin, defaultText };
		dst.push_back(std::move(setting));
	}
}

} // namespace tmg
