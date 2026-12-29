#pragma once
#if TMG_EDITOR
#include <span>
#include <string_view>

namespace tmg {

// 譜面の命令の短い説明 (譜面エディターのテキストで、命令にマウスを乗せたとき・入力の候補に出す)。
// 書き方・説明は TrKey の鍵 (出すときに lang.Tr で訳す)。中身は TMG_FORMAT.md の「命令一覧」と同じ。
// 引数を取るか・どの読み込みで使えるかなどの事実は ChartCommand
class CommandHelp {
public:
	const char* name;  // "#SCROLL"
	const char* tmg;   // .tmg での書き方
	const char* tja;   // TJA での書き方 (nullptr: TJA には無い命令。.tmg の命令を TJA に書いたものは、.tmg に変換して読む)
	const char* text;  // 説明

	// すべての命令 (名前の順ではなく、TMG_FORMAT.md の並び)
	static std::span<const CommandHelp> All();
	// 名前 ("#SCROLL") の命令 (無ければ nullptr)
	static const CommandHelp* Find(std::string_view name);
};

} // namespace tmg
#endif
