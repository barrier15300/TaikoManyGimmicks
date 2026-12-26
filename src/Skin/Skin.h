#pragma once
#include "Platform.h"
#include "Record/SeLog.h"
#include "Skin/SkinTypes.h"
#include "Skin/SkinSetting.h"

namespace tmg {

class Localization;

// スキンのうち、ゲームの処理が使うもの (画面の大きさ・演奏の寸法・効果音) と、画面に描く要素の並び (elems)
//
// 画像・フォント・並べ方・動きは、すべてスキンの要素 (Lua。Script/SkinElements) が持つ。ここには無い。
// 設定ファイルは Skins/<スキン>/skinconfig.json (UTF-8。// と /* */ のコメントを書ける。書き方は SKIN_SCRIPT.md)。
// (譜面に同梱したスキン (譜面の SKIN:) は、Skins の外のフォルダのパスで読む。FolderPathOf)
//   { "Info":  { "name": "Default", "rx": 1280, "ry": 720, "emulate": { "rx": 1280, "ry": 720 } }, // (emulate: エミュレート解像度。SkinMetrics::EmulateX)
//     "Sound": { "DON": { "filepath": "Sound/don.wav", "buffernum": 2 }, … },
//     "Title": { "elems": [ "Elements/title.lua" ] },            // 画面 (Title・SongSelect・Loading・Playing・Result)
//     "Playing": {
//       "elems": [ "Elements/lane.lua", "Elements/notes.lua", … ], // 描くものを奥から順に
//       "Lane": { "x": 802.5, "y": 255, "width": 955, "height": 130, "judge": 75 },
//       "Note": { "width": 128, "height": 128 }, "Barline": { "width": 2, "height": 130, "branchwidth": 4 } },
//     "Settings": { "color": { "label": "色", "choices": { "1p": "1P", "2p": "2P" }, "default": "1p" } } } // 遊ぶ人が変える設定 (SkinSetting)
//
// 読み込みは 2 段階:
//   LoadConfig() : skinconfig.json を読む。sys::Initialize の前に呼ぶ (画面の大きさが要る)
//   LoadSounds() : 効果音を読む。sys::Initialize の後に呼ぶ
// 読めない値・知らない名前があっても落とさず、LoadSounds の最後にまとめて知らせる。
// skinconfig.json そのものが読めない (書き間違えた) ときは、前に読んだスキンのまま (初めてなら何も無い)。
class Skin : public SkinMetrics {
public:
	// lang: 読めなかった値の知らせなどの文の訳 (読むだけ)
	explicit Skin(const Localization& lang) : lang_(lang) {}

	void LoadConfig(const std::string& skinFolderName);
	// seVolume255: 効果音の音量 (0..255。GameConfig::SeVolume255)
	// quiet: ダイアログで知らせない (コマンドラインから録画するとき。標準エラー出力に書く)
	void LoadSounds(int seVolume255, bool quiet = false);
	// skinconfig.json を 1 度でも読めたか
	bool IsLoaded() const { return loaded_; }
	// 設定ファイル (skinconfig.json) のパス
	std::string ConfigPath() const { return ConfigPathOf(folderName_); }
	// スキンのフォルダの中のファイルのパス
	std::string ResourcePath(const std::string& relative) const { return FolderPathOf(folderName_) + "/" + relative; }
	// 読んでいるスキンのフォルダ名 (Skins の中。譜面に同梱したスキンなら、そのフォルダのパス)
	const std::string& FolderName() const { return folderName_; }
	// 選べるスキン (Skins フォルダの中の、skinconfig.json のあるフォルダの名前。名前の順)
	static std::vector<std::string> List();
	// スキンのフォルダ: Skins の中のフォルダ名なら "Skins/名前"、パス (/ か \ を含む。譜面に同梱したスキン) ならそのまま
	static std::string FolderPathOf(const std::string& folderName) {
		return folderName.find_first_of("/\\") != std::string::npos ? folderName : "Skins/" + folderName;
	}
	static std::string ConfigPathOf(const std::string& folderName) { return FolderPathOf(folderName) + "/skinconfig.json"; }

	const SoundData& Sound(SoundID id) const { return sounds_[(size_t)id]; }

	// 画面の "elems" (書いていなければ nullopt)
	const std::optional<std::vector<std::string>>& Elems(SkinScreen screen) const { return elems_[(size_t)screen]; }
	// 画面の名前 (skinconfig.json の区分の名前)
	static const char* ScreenName(SkinScreen screen);

	// スキンの設定 (skinconfig.json の "Settings"。書いた順。値は GameConfig::SkinSettings)
	const std::vector<SkinSetting>& Settings() const { return settings_; }
	// 名前でスキンの設定を探す (無ければ nullptr)
	const SkinSetting* FindSetting(std::string_view name) const;
	// skinconfig.json を読めた回数 (設定画面が、スキンの設定の行を作り直すかを決める)
	int Generation() const { return generation_; }

	// 効果音
	void PlaySe(SoundID id) const;
	// 実時間 atSec (秒。Clock::NowSec と同じ時計) に鳴るように予約する (音量 volume255 は、この 1 回のもの)。予約の番号を返す
	// (0: 予約できない。録画の書き出し中・音の出力が無いとき)。まだ鳴っていなければ CancelSe で取りやめる
	std::uint64_t ReserveSe(SoundID id, double atSec, int volume255) const;
	void CancelSe(SoundID id, std::uint64_t reservation) const;
	void ApplySePlaySpeed(double playSpeed) const; // 再生速度に合わせて周波数を変える
	void SetSeVolume(int volume255);               // 0..255
	// 効果音を鳴らさずに log に記録する (録画の書き出し中。nullptr で元に戻す)
	void SetSeLog(SeLog* log) { seLog_ = log; }
	// 録画の書き出し中なら、その記録 (スキンの要素が鳴らす音も記録する: SkinSound)
	SeLog* SeLogOf() const { return seLog_; }

private:
	// skinconfig.json に書いてある効果音
	class SoundSpec {
	public:
		std::string file;
		int bufferNum = 0;
	};

	SoundData LoadSoundData(const SoundSpec& spec, int seVolume255) const;
	void ShowWarnings(bool quiet);

	std::string folderName_ = "Default";
	bool loaded_ = false;
	std::array<SoundSpec, (size_t)SoundID::SoundCount> soundSpecs_{};
	std::array<SoundData, (size_t)SoundID::SoundCount> sounds_{};
	std::array<std::optional<std::vector<std::string>>, (size_t)SkinScreen::Count> elems_;
	std::vector<SkinSetting> settings_;
	int generation_ = 0;
	SeLog* seLog_ = nullptr; // 録画の書き出し中だけ設定される

	const Localization& lang_;
	std::vector<std::string> warnings_; // 読めなかったものの知らせ (LoadConfig から LoadSounds まで)
};

} // namespace tmg
