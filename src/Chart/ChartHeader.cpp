#include "Chart/ChartHeader.h"

namespace tmg {

std::string ChartHeader::ReadDisplayText(std::string text, bool& dispFlag) {
	if (text.find("--") == 0) { dispFlag = false; }
	else if (text.find("++") == 0) { dispFlag = true; }
	return text.find("--") == 0 || text.find("++") == 0 ? text.replace(0, 2, "") : text;
}

void ChartHeader::Apply(ChartData& chart, const ChartInfo& info, const ChartSource& source) {
	// タイトルの "--" / "++" は .tmg のみ、サブタイトルは両方
	chart.Title = source.Format() == ChartFormat::Tmg ? ReadDisplayText(info.title, chart.TitleDispFlag) : info.title;
	chart.SubTitle = ReadDisplayText(info.subtitle, chart.SubTitleDispFlag);
	chart.SoulGainRate = info.total / 100;
}

} // namespace tmg
