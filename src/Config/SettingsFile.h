#pragma once
#include "Platform.h"
#include "Config/GameConfig.h"
#include "Config/KeyConfig.h"

namespace tmg {

// 設定ファイル config.json (旧 config.ini と keyconfig.ini をまとめたもの。nlohmann::json で読み書きする)
//
//   {
//     "Config":    { "AutoPlayFlag": false, …, "EnvironmentMode": "Default", … },  ← GameConfig
//     "KeyConfig": { "LeftKaInput": [32, 0, …], …, "AutoPlayFlagInput": 2, … } ← KeyConfig
//     "SkinSettings": { "Default": { "color": "2p" }, … }  ← GameConfig::SkinSettings (スキンの設定。値があるときだけ書く)
//   }
//
// 読み込み (Load):
//   - config.json があれば読む。書いていない項目は既定値のまま。// と /* */ のコメントも書ける
//   - 読めないところがあっても、読める項目は読む。読めなかった項目だけ既定値にする:
//       JSON の書き間違い … 書き間違いの位置より前に書いてある項目は読む (後ろは既定値)
//       型の違う値・範囲外の値・知らない名前 … その項目だけ読まない
//   - config.json が無ければ、旧 config.ini と keyconfig.ini を読み (あれば)、今の値で config.json を作る
//     (旧ファイルは消さない)
// 書き出し (Save): 今の値 (読めた値 + 既定値) をすべて書く。書き終わってから置き換えるので、途中で失敗しても元のファイルは残る。
//   読み込んだときに読めないところがあった config.json は、初めて上書きする前に config.json.bak (あれば
//   config.json.bak-2, -3, …) へ写しを残す (ユーザーが書いたものを失わないため)。写せなければ上書きしない
// GameContext が 1 つだけ持つ (写しを残すかどうかを、読み込みから書き出しまで覚えておくため)
class SettingsFile {
public:
	static inline const std::string DefaultPath = "config.json";
	static inline const std::string LegacyConfigPath = "config.ini";
	static inline const std::string LegacyKeyConfigPath = "keyconfig.ini";

	// 読み込む。読めないところがあったときはその内容 (表示用。lang で訳す)、問題が無ければ空
	std::string Load(GameConfig& config, KeyConfig& keys, const Localization& lang, const std::string& path = DefaultPath);
	// 読み直す (ゲームの途中で: SettingActions::Reload)。Load と違い、ファイルが無いときに旧ファイルから作らない。
	// ファイルが無い・読めないところがあれば、その理由 (表示用) を返す (このときの config・keys は使わないこと。途中までしか読んでいない)。問題が無ければ空
	std::string Reload(GameConfig& config, KeyConfig& keys, const Localization& lang, const std::string& path = DefaultPath);
	// 書き出す。書けなければ false。notice があれば、元のファイルの写しを残したときにその知らせ (表示用。lang で訳す) を入れる
	// (書けなかったときは理由を入れる)
	bool Save(const GameConfig& config, const KeyConfig& keys, const Localization& lang, const std::string& path = DefaultPath, std::string* notice = nullptr);

private:
	// 読めないところがあったので、上書きする前に写しを残すファイル (Load で決め、Save で写したら空にする)
	std::string backupPending_;
	// file を読んで config・keys に入れる。読めないところは problems に足す。ファイルを開けなければ false
	static bool Read(const std::filesystem::path& file, GameConfig& config, KeyConfig& keys, const Localization& lang, std::vector<std::string>& problems);
	// 写しの名前を決めて写す。写した名前を返す (失敗なら空)
	static std::filesystem::path Backup(const std::filesystem::path& target);
};

} // namespace tmg
