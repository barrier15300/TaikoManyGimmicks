#pragma once
#include "Platform.h"
#include "EditorUi/ChartEditor.h"
#include "Util/Encoding.h"
#include "Util/NumberParse.h"

namespace tmg {

class Localization;

// 譜面エディターの画面の小物 (ChartEditor の .cpp で共有する)
class EditorUi {
public:
	EditorUi() = delete;

	// ボタンなどの名前: 見える文 (訳すので言葉で変わる) と、変わらない ID (### の後ろ)
	static std::string Label(const std::string& text, const char* id) { return text + "###" + id; }
	static std::string PanelTitle(const Localization& lang, ChartEditor::Panel panel); // 見える名前
	// パネルのウィンドウの名前 (見える名前 + "###" + 変わらない ID)
	static std::string PanelWindowName(const Localization& lang, ChartEditor::Panel panel);
	static const char* EncodingName(TextEncoding encoding);
	static std::string FileNameOf(const std::string& path);
	// コースの名前 (COURSE: に書く名前)
	static const char* CourseName(int course);
	// 数を短く書く (1.5、120 など。小数 3 桁まで)
	static std::string Short(double value) { return NumberParse::ToTrimmed(value, 3); }
	// 刻々と変わる時刻 (秒) を書く: 小数 3 桁に固定する (桁の数が変わって、文の幅がちらつかないように)
	static std::string Seconds(double value);
	// 行の文の、列 (gui::TextPos::column。タブは次のタブの位置まで・UTF-8 の 1 文字は 1 列) にあたるバイトの位置と、その逆
	static size_t IndexOfColumn(std::string_view line, int column, int tabSize);
	static int ColumnOfIndex(std::string_view line, size_t index, int tabSize);
};

} // namespace tmg
