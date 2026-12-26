#pragma once
#include "PlatformBase.h"

namespace tmg {

// 譜面のファイルから、本体 (#START の次の行から #END の手前まで) を抜いた文を読む (曲リスト用)
//
// 音符だけで 100 MB を超える譜面もあるので、ファイル全体を文字列や行の並びにしない。
// 1 MB ずつ読み、本体の中は "#END" の行だけを探す。文字コードは変えない (ファイルのバイト列のまま。
// 改行や "#" "/" は、Shift-JIS の 2 バイト文字の 2 バイト目には現れないので、変換する前に区切れる)。
class ChartHeaderText {
public:
	// 読めないファイルと UTF-16 のファイルは nullopt (どちらも、全体を読む ChartSource::Load に任せる)
	static std::optional<std::string> Read(const std::string& path);

private:
	// data (行の頭から) の、終わりまで読み込めている行を見る。見終えたバイト数を返す。last: data の後ろにはもう無い
	size_t Take(std::string_view data, bool last);
	void AddLine(std::string_view line);

	std::string text_;
	bool inside_ = false;   // 本体の中か
	bool skipping_ = false; // 本体の、命令ではない行の途中か (次の改行まで読み飛ばす。1 行が何 MB もある譜面もある)
};

} // namespace tmg
