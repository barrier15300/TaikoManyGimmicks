#pragma once
#include "Platform.h"
#include "Chart/ChartData.h"
#include "Chart/ChartInfo.h"

namespace tmg {

// 譜面のヘッダ (ChartInfo) のうち、譜面のデータ (ChartData) に写すもの (.tja / .tmg 共通)
class ChartHeader {
public:
	ChartHeader() = delete;

	// タイトル・サブタイトル・魂ゲージの増え方
	static void Apply(ChartData& chart, const ChartInfo& info, const ChartSource& source);
	// 先頭 "--" で非表示、"++" で表示 (記号は取り除く)
	static std::string ReadDisplayText(std::string text, bool& dispFlag);
};

} // namespace tmg
