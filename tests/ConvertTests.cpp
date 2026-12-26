#include "ChartReader.h"
#include "Suites.h"
#include "Chart/TjaToTmgConverter.h"
#include "Util/TextFileReader.h"

namespace tmg::tests {
namespace {

using Format = ChartReader::Format;

// .tja の本体 body を変換して、変換する前と後で、演奏に効くものが同じかを確かめる。変換した文を返す
std::string Same(TestRun& run, std::string_view body, std::source_location at = std::source_location::current()) {
	const ChartReader tja(Format::Tja), tmg(Format::Tmg);
	TextFileReader text;
	text.Assign(tja.Whole(body));
	TjaToTmgConverter converter;
	const std::optional<std::string> converted = converter.Convert(text.LineViews());
	if (!run.Check(converted.has_value(), "変換できる", at)) { return {}; }
	const ChartData before = tja.ReadWhole(run, std::string(text.Data()), at), after = tmg.ReadWhole(run, *converted, at);
	run.Equal(after.Title, before.Title, "題名", at);
	const std::vector<ChartReader::Note> a = ChartReader::Notes(before), b = ChartReader::Notes(after);
	if (run.Equal(b.size(), a.size(), "音符の数", at)) {
		for (size_t i = 0; i < a.size(); ++i) {
			run.Near(b[i].time, a[i].time, std::format("{} 番目の音符の時刻", i), 1e-6, at);
			run.Check(b[i].type == a[i].type && b[i].lane == a[i].lane, std::format("{} 番目の音符の種類と段", i), at);
			run.Near(std::hypot(b[i].x - a[i].x, b[i].y - a[i].y), 0, std::format("{} 番目の音符のスクロール", i), 1e-6, at);
		}
	}
	const auto events = [&](std::string_view what, const std::vector<ChartReader::Event>& x, const std::vector<ChartReader::Event>& y) {
		if (!run.Equal(y.size(), x.size(), std::format("{}の数", what), at)) { return; }
		for (size_t i = 0; i < x.size(); ++i) {
			run.Check(y[i].text == x[i].text && y[i].lane == x[i].lane && std::abs(y[i].time - x[i].time) < 1e-6, std::format("{} 番目の{}", i, what), at);
		}
	};
	events("小節線", ChartReader::Barlines(before), ChartReader::Barlines(after));
	events("ゴーゴー", ChartReader::GoGo(before), ChartReader::GoGo(after));
	events("歌詞", ChartReader::Lyrics(before), ChartReader::Lyrics(after));
	return *converted;
}

void Commands(TestRun& run) {
	run.Begin("命令の変換");
	Same(run, "#BPMCHANGE 93.333\n#MEASURE 7/8\n1020,\n#DELAY -0.25\n1,\n#SCROLL 1.5\n12,\n#SCROLL -1-2i\n12,\n#SCROLL 0\n1,\n");
	Same(run, "#GOGOSTART\n1,\n#GOGOEND\n#BARLINEOFF\n1,\n#BARLINEON\n500000008,\n7008,\n");
	const std::string lyric = Same(run, "#LYRIC (a, b)\n1, // メモ\n#LYRIC\n1,\n");
	run.Check(lyric.find("// メモ") != std::string::npos, "コメントは残す");
	const std::string unknown = Same(run, "#HOGE 2\n1,\n");
	run.Check(unknown.find("//") < unknown.find("HOGE"), ".tja で読まない命令はコメントにする");
}

void Branches(TestRun& run) {
	run.Begin("分岐の変換");
	Same(run, "1,\n#BRANCHSTART p, 50, 80\n#N\n#SCROLL 2\n1,\n#E\n#BARLINEOFF\n1,\n#GOGOSTART\n#M\n1,\n#GOGOEND\n#BRANCHEND\n1,\n");
	// #BRANCHEND を書かずに、次の #BRANCHSTART を書いた譜面
	const std::string open = Same(run, "#BRANCHSTART p, 50, 80\n#N\n1,\n#E\n1,\n#M\n2,\n#GOGOSTART\n#BRANCHSTART r, 1, 2\n#N\n1,\n#E\n12,\n#M\n1,\n#BRANCHEND\n1,\n");
	run.Check(open.find("#BRANCHEND()") < open.find("#GOGOSTART()"), "最後の音符のすぐ後ろで、分岐を閉じる");
}

void Rejects(TestRun& run) {
	run.Begin("変換できない譜面");
	const std::string_view lines[] = { "#START", "1,", "#MEASURE x", "1,", "#END" };
	TjaToTmgConverter converter;
	run.Check(!converter.Convert({ std::begin(lines), std::end(lines) }), "読めない引数");
	run.Equal(converter.ErrorLine(), 3, "その行");
	run.Check(TjaToTmgConverter::IsOldTmgCommand("#GRADATION start 1 0 0") && !TjaToTmgConverter::IsOldTmgCommand("#SCROLL 1"), "昔の TMG の命令の見分け");
}

} // namespace

void ConvertTests::Run(TestRun& run) {
	Commands(run);
	Branches(run);
	Rejects(run);
}

} // namespace tmg::tests
