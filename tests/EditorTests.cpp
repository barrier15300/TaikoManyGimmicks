#include "ChartReader.h"
#include "Suites.h"
#include "Editor/ChartLines.h"
#include "Editor/ChartSourceMap.h"
#include "Editor/LineDiff.h"
#include "Editor/LineFlows.h"
#include "Editor/NoteEditing.h"
#include "Editor/NoteTransform.h"
#include "Editor/TimeWarp.h"

namespace tmg::tests {
namespace {

using Format = ChartReader::Format;
using Group = NoteTransform::Group;

// 読み込んだ譜面と、文の行・小節の対応
class Loaded {
public:
	Loaded(TestRun& run, std::string_view body) {
		const ChartReader reader(Format::Tmg);
		source = ChartLines::Expand("test.tmg", reader.Whole(body));
		chart = reader.Read(run, body);
		map.Build(chart, source);
	}
	ChartData chart;
	ChartLines source;
	ChartSourceMap map;
};

std::string Joined(const std::vector<std::string>& lines) {
	std::string text;
	for (const std::string& line : lines) { text += line + "|"; }
	return text;
}

void Notes(TestRun& run) {
	run.Begin("音符の書き換え");
	const Loaded loaded(run, "1010,\n,\n");
	if (!run.Check(loaded.map.Measures().size() >= 2, "小節の数")) { return; }
	const ChartSourceMap::Measure& first = loaded.map.Measures()[0];
	const ChartSourceMap::Measure& empty = loaded.map.Measures()[1];
	run.Equal(first.slots, 4, "小節の文字の数");
	run.Near(empty.start - loaded.chart.BlankTime, 2, "次の小節の頭");
	const std::vector<std::string>& lines = loaded.source.lines;
	const auto written = [&](const ChartSourceMap::Measure& measure, int grid, int position, char type) {
		NoteEditing::Edit edit;
		if (NoteEditing::SetNote(lines, measure, grid, position, type, edit) != NoteEditing::Error::None) { return std::string("(なし)"); }
		return Joined(edit.lines);
	};
	run.Equal(written(first, 4, 1, '2'), "1210,|", "文字のある位置は、その文字だけを変える");
	run.Equal(written(first, 8, 1, '2'), "12001000,|", "間の位置は、文字を増やして並べ直す");
	run.Equal(written(first, 8, 1, '0'), "(なし)", "何も無い所は消さない");
	run.Equal(written(empty, 4, 2, '1'), "0010,|", "空の小節");
	run.Equal(NoteEditing::NoteAt(lines, first, 4, 2), '1', "その位置の音符");
}

void Flows(TestRun& run) {
	run.Begin("行の流れ");
	const LineFlows flows({ "1,", "#BRANCHSTART(p, 50, 80)", "#N()", "1,", "#E()", "2,", "#BRANCHEND()", "3," });
	run.Check(flows.Same(0, 7) && !flows.Same(3, 5), "段が違えば、違う流れ");
	run.Check(flows.Reaches(0, 5) && !flows.Reaches(3, 5), "段の前の命令は段の中へ、ほかの段の命令は続かない");
	run.Check(flows.Reaches(5, 7) && !flows.Reaches(3, 7), "分岐の後へは、最後の段から続く");
}

// 値を命令の行にして、読み戻すと、元の値になるか
void Transforms(TestRun& run) {
	run.Begin("トランスフォームの命令");
	const Localization lang;
	NoteTransform from, to;
	to.scrollX = -1.25;
	to.scrollY = 0.5;
	to.size = 2;
	to.delaySec = 0.25;
	to.hitY = -30;
	to.colorG = 128;
	to.alpha = 64;
	to.bpm = 180;
	to.beat = 0.75;
	for (const bool polar : { false, true }) {
		TransformWriter writer;
		writer.polar = polar;
		NoteTransform read = from;
		NoteTransform::GroupMask touched{};
		for (const std::string& line : writer.Commands(from, to, false)) { run.Check(writer.Read(line, lang, read, touched), line); }
		for (int i = 0; i < NoteTransform::GroupCount; ++i) {
			const Group group = (Group)i;
			run.Check(TransformWriter::Near(group, read, to), std::format("{} を読み戻す", NoteTransform::CommandOf(group)));
			run.Equal(touched[(size_t)i], !from.Same(group, to), "変えたまとまりだけを書く");
		}
	}
	PolarSeries series;
	series.radius = { 1, 1, 1 };
	series.theta = { 0, 90, 540 };
	run.Equal(series.CountTurns(), 1, "近い向きより 1 回転多く回る");
	run.Check(series.Varies(), "角度が変わる");
}

void Others(TestRun& run) {
	run.Begin("時間の伸び縮み・行の違い");
	TimeWarp warp;
	warp.Build({ { 0, 120 }, { 2, 240 }, { 3, -60 } });
	run.Near(warp.Map(3), 4, "BPM が 2 倍の所は 2 倍に進む");
	for (const double time : { -1.0, 0.5, 2.5, 7.0 }) { run.Near(warp.Unmap(warp.Map(time)), time, "元に戻る"); }

	const std::vector<LineDiff::Row> rows = LineDiff::Make({ "a", "b", "c" }, { "a", "x", "b", "c" }, 1);
	run.Equal(std::count_if(rows.begin(), rows.end(), [](const LineDiff::Row& row) { return row.kind == LineDiff::Kind::Added && row.text == "x"; }), 1, "足した行");
	run.Check(std::none_of(rows.begin(), rows.end(), [](const LineDiff::Row& row) { return row.kind == LineDiff::Kind::Removed; }), "消した行は無い");
}

} // namespace

void EditorTests::Run(TestRun& run) {
	Notes(run);
	Flows(run);
	Transforms(run);
	Others(run);
}

} // namespace tmg::tests
