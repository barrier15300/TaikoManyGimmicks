#include "Chart/ChartTemplate.h"

namespace tmg {

std::string ChartTemplate::Text(ChartFormat format, const std::string& title) {
	const bool tmg = format == ChartFormat::Tmg;
	// (ヘッダーは ChartInfoReader が読むものの全部。値は既定のもの)
	std::string text;
	text += "TITLE:" + title + "\n";
	text += "SUBTITLE:\n";
	if (tmg) { text += "TMGVERSION:1\n"; } // (.tmg の今の書き方: NowValue.… を式の中で読む)
	text += "BPM:120\n";
	text += "WAVE:\n";
	text += "WAVEURL:\n";
	text += "OFFSET:0\n";
	text += "DEMOSTART:0\n";
	text += "SONGVOL:100\n";
	text += "SEVOL:100\n";
	text += "TOTAL:100\n";
	text += "SKIN:\n";
	text += "\n";
	text += "COURSE:Oni\n";
	text += "LEVEL:1\n";
	text += "BALLOON:\n";
	text += "\n";
	text += tmg ? "#START()\n" : "#START\n";
	text += ",\n";
	text += tmg ? "#END()\n" : "#END\n";
	return text;
}

} // namespace tmg
