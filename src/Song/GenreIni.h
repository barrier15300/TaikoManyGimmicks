#pragma once
#include "Platform.h"
#include "Chart/GameEnvironment.h"

namespace tmg {

// フォルダの genre.ini (ジャンルの箱の名前・説明・色と、中の譜面の再現環境)
//   GenreName=名前
//   GenreCaption=説明
//   GenreColor=#RRGGBB       (箱の色)
//   EnvironmentMode=環境     (中の .tja の再現環境。設定の EnvironmentMode と同じ名前。省くと、上のフォルダの genre.ini、それも無ければ設定のもの)
// どれも省ける。知らない項目・使えない値は読まない (= の前後の空白は取る。// の後ろはコメント)
class GenreIni {
public:
	static inline constexpr const char* FileName = "genre.ini";

	std::string name;
	std::string caption;
	std::optional<std::uint32_t> color;         // 0xRRGGBB
	std::optional<GameEnvironment> environment; // 中の譜面の再現環境
	std::string badEnvironment;                 // EnvironmentMode に書いてあった、使えない値 (無ければ空)

	// folder の genre.ini を読む。ファイルが無ければ nullopt (読めなければ、どの項目も無いものになる)
	static std::optional<GenreIni> Read(const std::filesystem::path& folder);

	// 譜面 chart が入っているジャンルのフォルダ: chart のフォルダから上へ、genre.ini のあるフォルダを探す。
	// 無ければ、たどり終えたフォルダ (roots (譜面のフォルダ) の中の譜面なら、その譜面のフォルダ)
	static std::filesystem::path FolderOf(const std::filesystem::path& chart, const std::vector<std::filesystem::path>& roots);
	// 譜面 chart の再現環境: chart のフォルダから上へ、EnvironmentMode の書いてある genre.ini を探す。どこにも無ければ nullopt
	static std::optional<GameEnvironment> EnvironmentOf(const std::filesystem::path& chart, const std::vector<std::filesystem::path>& roots);

private:
	// chart のフォルダと、その上のフォルダ (近い順。roots のどれかに着いたらそこまで。どれの中でもなければ、ドライブの一番上まで)
	static std::vector<std::filesystem::path> FoldersAbove(const std::filesystem::path& chart, const std::vector<std::filesystem::path>& roots);
};

} // namespace tmg
