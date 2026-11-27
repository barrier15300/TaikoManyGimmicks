#pragma once
#include "Chart/ChartSource.h"

#include <string>

namespace tmg {

// 新しく作る譜面の中身 (譜面エディターのエクスプローラーの「新しいファイル」と、「/」コマンドの /MakeChart)
class ChartTemplate {
public:
	ChartTemplate() = delete;
	// 読めるヘッダーを全部書き (TITLE は title)、#START〜#END の中に空の小節を 1 つ置く (譜面エディターで小節を足せるように)。改行は LF
	static std::string Text(ChartFormat format, const std::string& title);
};

} // namespace tmg
