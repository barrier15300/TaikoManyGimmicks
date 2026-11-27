#pragma once
#include "Platform.h"
#include "Config/GameConfig.h"

namespace tmg {

class SkinConfigReader;

// 言語ごとの文 (skinconfig.json に "色" か { "ja": "色", "en": "Color" } で書く)
class SkinText {
public:
	// 読む (文字列か、言語のコードごとの文字列の { … })。読めなければ false (中身は空のまま)
	bool Read(const nlohmann::ordered_json& value);
	// 言語 code の文 (無ければ、1 つだけ書いた文・ja・初めに書いた文の順に探す。何も無ければ空)
	std::string In(std::string_view code) const;

private:
	std::vector<std::pair<std::string, std::string>> texts_; // (言語のコード, 文)。文字列 1 つだけなら、コードは空
};

// スキンの設定 1 つ (skinconfig.json の "Settings" の 1 項目)
//
// 遊ぶ人が設定画面の「スキン」のページで変え、スキンの要素 (Lua) が settings.<名前> で読む。
// 値は GameConfig::SkinSettings にスキンごとに入る (info.field が SkinSettingField)。変えるとスキンを読み直す。
//   "Settings": {
//     "color": { "label": { "ja": "色", "en": "Color" }, "choices": { "1p": "1P (赤)", "2p": "2P (青)" }, "default": "1p" },
//     "names": { "label": "音符の名前", "default": true },                               // オン・オフ
//     "flight": { "label": "飛ぶ秒", "default": 0.5, "min": 0.1, "max": 2, "step": 0.1 } // 数 (すべて整数なら整数の項目)
//   }
class SkinSetting {
public:
	SettingInfo info;                   // 名前・型・選択肢・範囲・既定値・値の入れ先 (label などの文は入れない。InLanguage で入れる)
	SkinText label, description, unit;
	std::vector<SkinText> choiceLabels; // info.choices と同じ順

	// 言語 code の文を入れた SettingInfo (設定画面に出す。label を書いていなければ名前)
	SettingInfo InLanguage(std::string_view code) const;

	// skinconfig.json の "Settings" (value) を読んで dst に足す。読めない項目は reader で知らせて読まない。
	// where: 知らせに出す場所、skin: スキンのフォルダ名 (値の入れ先)
	static void ReadAll(const SkinConfigReader& reader, const nlohmann::ordered_json& value, const std::string& where, const std::string& skin, std::vector<SkinSetting>& dst);
};

} // namespace tmg
