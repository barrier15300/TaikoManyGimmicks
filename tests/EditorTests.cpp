#include "ChartReader.h"
#include "Suites.h"
#include "Editor/ChartLines.h"
#include "Editor/ChartSourceMap.h"
#include "Editor/CommandLerp.h"
#include "Editor/CurveCommand.h"
#include "Editor/JposScrollConverter.h"
#include "Editor/LineDiff.h"
#include "Editor/LineFlows.h"
#include "Editor/NoteEditing.h"
#include "Editor/NoteTransform.h"
#include "Editor/TempoEstimate.h"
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

// 判定枠の、元の位置からの移動量 (段 lane を流れているとき)。動きは 1 つずつ前から足し、Default は、それまでの分を取り消していく
std::pair<double, double> JudgeOffset(const ChartData& chart, BranchType lane, double time) {
	class Event {
	public:
		int note = 0;
		const JposRegion* region = nullptr;
	};
	std::vector<Event> events;
	for (const JposScrollSource& scroll : chart.JposScrolls) {
		if (scroll.Note >= 0) { events.push_back({ scroll.Note }); }
	}
	for (const JposRegion& region : chart.JposRegions) { events.push_back({ region.First, &region }); }
	const std::vector<TMGNoteData>& notes = chart.TMGNoteDatas;
	std::ranges::stable_sort(events, {}, [&](const Event& event) { return std::pair(notes[(size_t)event.note].AbsTime, event.note); });
	const auto at = [&](auto&& self, size_t count, double when) -> std::pair<double, double> { // 始めの count 個を足したもの
		std::pair<double, double> sum;
		for (size_t k = 0; k < count; ++k) {
			const TMGNoteData& note = notes[(size_t)events[k].note];
			if (note.AbsTime > when || (note.IsBranch != BranchType::Null && note.IsBranch != lane)) { continue; }
			if (const JposRegion* region = events[k].region) {
				const double length = notes[(size_t)region->Last].AbsTime - note.AbsTime;
				const double rate = length > 0 ? (when - note.AbsTime) / length : 1;
				const auto from = self(self, k, note.AbsTime);
				sum.first += region->OffsetOf(region->X, from.first, rate);
				sum.second += region->OffsetOf(region->Y, from.second, rate);
				continue;
			}
			const double rate = note.JPOSMotionSec > 0 ? (std::min)((when - note.AbsTime) / note.JPOSMotionSec, 1.0) : 1;
			if (note.JPOSDefaultPosFlag) { sum = { sum.first * (1 - rate), sum.second * (1 - rate) }; }
			else {
				sum.first += note.JPOSMotionPx_x * rate;
				sum.second += note.JPOSMotionPx_y * rate;
			}
		}
		return sum;
	};
	return at(at, events.size(), time);
}

// #JPOSSCROLL を #JPOSSTART〜#JPOSEND に書き直す
void JposConvert(TestRun& run) {
	run.Begin("#JPOSSCROLL の書き直し");
	using Times = JposScrollConverter::Times;
	const ChartReader reader(Format::Tmg);
	const Localization lang;
	const JposScrollConverter converter(reader.options, lang);
	const size_t head = reader.Whole("").find("#END");
	const auto convert = [&](const std::string& body, Times times, size_t& left) {
		const auto result = converter.Convert("test.tmg", reader.Whole(body), times);
		if (!run.Check((bool)result, body)) { return std::string(); }
		left = result->left.size();
		return result->text.substr(head, result->text.rfind("#END") - head);
	};
	// 書き直した譜面で、判定枠が同じ所を通るか
	const auto same = [&](const std::string& before, const std::string& after) {
		const ChartData a = reader.Read(run, before), b = reader.Read(run, after);
		for (const BranchType lane : { BranchType::Normal, BranchType::Expert, BranchType::Master }) {
			for (double time = 0; time < a.TMGNoteDatas.back().AbsTime; time += 0.0371) {
				const auto [ax, ay] = JudgeOffset(a, lane, time);
				const auto [bx, by] = JudgeOffset(b, lane, time);
				if (std::abs(ax - bx) > 0.01 || std::abs(ay - by) > 0.01) {
					run.Check(false, std::format("{} 秒で ({}, {}) → ({}, {}): {}", time, ax, ay, bx, by, after));
					return;
				}
			}
		}
	};
	class Case {
	public:
		const char* before;
		const char* keep;
		const char* snap; // (nullptr なら、keep と同じ)
		size_t left = 0;
	};
	const Case cases[] = {
		{ "#JPOSSCROLL(2, 100)\n1111,\n1,\n", "#JPOSSTART(In, Linear, 100)\n1111,\n#JPOSEND()\n1,\n", nullptr },
		{ "#JPOSSCROLL(0.8, 100) // 右へ\n1111,\n1,\n", "#JPOSSTART(In, Linear, 0~100~100, 0, 0~0.8~1) // 右へ\n11\n#JPOSEND()\n11,\n1,\n", "#JPOSSTART(In, Linear, 100) // 右へ\n11\n#JPOSEND()\n11,\n1,\n" },
		{ "#JPOSSCROLL(0.1, 5*2, -20)\n1111,\n1,\n", "#JPOSSTART(In, Linear, 0~5*2~5*2, 0~-20~-20, 0~0.2~1)\n1\n#JPOSEND()\n111,\n1,\n", "#JPOSSTART(In, Linear, 5*2, -20)\n#JPOSEND()\n1111,\n1,\n" },
		// 跳ぶ・元の位置へ戻る・同じ音符に 2 つ (前のものは効いていない)
		{ "1,\n#JPOSSCROLL(0, 100, 30)\n1,\n#JPOSSCROLL(1, 5)\n#JPOSSCROLL(2, Default)\n1,\n1,\n",
			"1,\n#JPOSSTART(In, Linear, 100, 30)\n#JPOSEND()\n1,\n#JPOSSTART(In, Linear, Default, Default)\n1,\n#JPOSEND()\n1,\n", nullptr },
		// 重なり: 次が始まるところで区切り、残りの分を次に足す
		{ "#JPOSSCROLL(4, 100)\n1,\n#JPOSSCROLL(2, 0, 50)\n1,\n1,\n",
			"#JPOSSTART(In, Linear, 0~50)\n1,\n#JPOSEND()\n#JPOSSTART(In, Linear, 0~50, 0~50)\n1,\n#JPOSEND()\n1,\n", nullptr },
		{ "#JPOSSCROLL(3, 90)\n1,\n#JPOSSCROLL(2, 10)\n1,\n1,\n",
			"#JPOSSTART(In, Linear, 0~60)\n1,\n#JPOSEND()\n#JPOSSTART(In, Linear, 0~35~40, 0, 0~0.5~1)\n1,\n#JPOSEND()\n1,\n",
			"#JPOSSTART(In, Linear, 0~45)\n1,\n#JPOSEND()\n#JPOSSTART(In, Linear, 0~55)\n1,\n#JPOSEND()\n1,\n" },
		{ "#JPOSSCROLL(4, 100)\n1,\n#JPOSSCROLL(0, 0, 50)\n1,\n1,\n",
			"#JPOSSTART(In, Linear, 0~50)\n1,\n#JPOSEND()\n#JPOSSTART(In, Linear, 0, 50)\n#JPOSEND()\n#JPOSSTART(In, Linear, 0~50)\n1,\n#JPOSEND()\n1,\n", nullptr },
		// 囲みの中・囲みをまたぐもの
		{ "#LOOP(3, i)\n#JPOSSCROLL(1, i*10+10)\n1111,\n#LOOPEND()\n1,\n", "#LOOP(3, i)\n#JPOSSTART(In, Linear, i*10+10)\n11\n#JPOSEND()\n11,\n#LOOPEND()\n1,\n", nullptr },
		{ "#LOOP(3)\n#JPOSSCROLL(2, 10)\n1111,\n#LOOPEND()\n1,\n", "#LOOP(3)\n#JPOSSTART(In, Linear, 10)\n1111,\n#JPOSEND()\n#LOOPEND()\n1,\n", nullptr },
		{ "#JPOSSCROLL(4, 100)\n1,\n#LOOP(2)\n1,\n#LOOPEND()\n1,\n1,\n",
			"#JPOSSTART(In, Linear, 0~100~100, 0, 0~0.666667~1)\n1,\n#LOOP(2)\n1,\n#LOOPEND()\n#JPOSEND()\n1,\n1,\n", "#JPOSSTART(In, Linear, 100)\n1,\n#LOOP(2)\n1,\n#LOOPEND()\n#JPOSEND()\n1,\n1,\n" },
		{ "#LOOP(2)\n#JPOSSCROLL(3, 100)\n1,\n#LOOPEND()\n1,\n1,\n", "#LOOP(2)\n#JPOSSCROLL(3, 100)\n1,\n#LOOPEND()\n1,\n1,\n", "#LOOP(2)\n#JPOSSTART(In, Linear, 100)\n1,\n#JPOSEND()\n#LOOPEND()\n1,\n1,\n", 1 },
		{ "#LOOP(2, i)\n#JPOSSCROLL(1+i*0.5, 100)\n1111,\n#LOOPEND()\n1,\n", "#LOOP(2, i)\n#JPOSSCROLL(1+i*0.5, 100)\n1111,\n#LOOPEND()\n1,\n", nullptr, 1 },
		{ "#BRANCHSTART(p, 50, 80)\n#N()\n#JPOSSCROLL(2, 10)\n1,\n#E()\n#JPOSSCROLL(1, 20)\n11,\n#M()\n1,\n#BRANCHEND()\n1,\n",
			"#BRANCHSTART(p, 50, 80)\n#N()\n#JPOSSTART(In, Linear, 10)\n1,\n#JPOSEND()\n#E()\n#JPOSSTART(In, Linear, 20)\n1\n#JPOSEND()\n1,\n#M()\n1,\n#BRANCHEND()\n1,\n", nullptr },
		{ "#BRANCHSTART(p, 50, 80)\n#JPOSSCROLL(2, 10)\n#N()\n1,\n#E()\n1,\n#M()\n1,\n#BRANCHEND()\n1,\n",
			"#BRANCHSTART(p, 50, 80)\n#JPOSSTART(In, Linear, 10)\n#N()\n1,\n#E()\n1,\n#M()\n1,\n#BRANCHEND()\n#JPOSEND()\n1,\n", nullptr },
		{ "#BRANCHSTART(p, 50, 80)\n#N()\n#JPOSSCROLL(3, 10)\n1,\n#E()\n1,\n#M()\n1,\n#BRANCHEND()\n1,\n1,\n",
			"#BRANCHSTART(p, 50, 80)\n#N()\n#JPOSSCROLL(3, 10)\n1,\n#E()\n1,\n#M()\n1,\n#BRANCHEND()\n1,\n1,\n",
			"#BRANCHSTART(p, 50, 80)\n#N()\n#JPOSSTART(In, Linear, 10)\n1,\n#JPOSEND()\n#E()\n1,\n#M()\n1,\n#BRANCHEND()\n1,\n1,\n", 1 },
		// 残すものと重なるものは、それも残す
		{ "#JPOSSCROLL(4, 10)\n1,\n#JPOSSCROLL(1, Default)\n1,\n1,\n1,\n#JPOSSCROLL(2, 10)\n1,\n",
			"#JPOSSCROLL(4, 10)\n1,\n#JPOSSCROLL(1, Default)\n1,\n1,\n1,\n#JPOSSTART(In, Linear, 10)\n1,\n#JPOSEND()\n", nullptr, 2 },
		{ "#IF(0)\n#JPOSSCROLL(1, 10)\n1,\n#ELSE()\n#JPOSSCROLL(2, 10)\n1,\n#IFEND()\n1,\n",
			"#IF(0)\n#JPOSSCROLL(1, 10)\n1,\n#ELSE()\n#JPOSSTART(In, Linear, 10)\n1,\n#JPOSEND()\n#IFEND()\n1,\n", nullptr, 1 },
		{ "#LAYERSTART(Start)\n1111,\n#LAYERAND()\n#JPOSSCROLL(1, 10)\n0202,\n#LAYEREND()\n1,\n",
			"#LAYERSTART(Start)\n1111,\n#LAYERAND()\n#JPOSSTART(In, Linear, 10)\n02\n#JPOSEND()\n02,\n#LAYEREND()\n1,\n", nullptr },
		// 譜面の終わりの後まで動くもの: 終わりまでの分だけ
		{ "1,\n#JPOSSCROLL(4, 100)\n1,\n", "1,\n#JPOSSTART(In, Linear, 0~50)\n1,\n#JPOSEND()\n", "1,\n#JPOSSTART(In, Linear, 100)\n1,\n#JPOSEND()\n" },
	};
	for (const Case& item : cases) {
		size_t left = 0;
		const std::string keep = convert(item.before, Times::Keep, left);
		run.Equal(keep, item.keep, "時刻を保つ");
		run.Equal(left, item.left, item.before);
		same(item.before, keep);
		run.Equal(convert(item.before, Times::Snap, left), item.snap != nullptr ? item.snap : item.keep, "音符にそろえる");
	}
	// ほかの難易度にも掛ける
	const std::string two = reader.Whole("#JPOSSCROLL(2, 100)\n1,\n1,\n");
	const std::string easy = "COURSE:Easy\nLEVEL:1\n#START()\n1,\n#JPOSSCROLL(2, 7)\n1,\n1,\n#END()\n";
	const auto both = converter.Convert("test.tmg", two + easy, Times::Keep);
	if (run.Check((bool)both, "2 つの難易度")) {
		run.Equal(both->converted, 2, "書き直した数");
		run.Check(both->text.find("#JPOSSCROLL") == std::string::npos && both->text.find("#JPOSSTART(In, Linear, 7)\n1,\n#JPOSEND()\n1,\n#END()") != std::string::npos, both->text);
	}
}

// #CURVE の行を読む・書く
void CurveLines(TestRun& run) {
	run.Begin("#CURVE の書き換え");
	const Localization lang;
	const std::vector<std::string> lines = { "COURSE:Oni", "#START()", "#CURVE(Define, a, 0.25, 0, 0.75, 1)", "\t#CURVE(Define, b, // 2 行", "0.5, 0, 0.5, 1) // 後ろ", "1,", "#END()", "#START()", "1,", "#END()" };
	const std::vector<CurveCommand> curves = CurveCommand::ReadAll(lines, lang);
	if (run.Equal(curves.size(), 2u, "曲線の数")) {
		run.Check(curves[1].name == "b" && curves[1].line == 3 && curves[1].endLine == 4 && curves[1].readable && curves[1].between.size() == 2, "行をまたぐもの");
	}
	const BezierCurve::Point points[] = { { 0.1, 0.2 }, { 0.3, 0.4 } };
	int written = -1;
	run.Equal(Joined(CurveCommand::Written(lines, 5, "b", points, lang, written)),
		"COURSE:Oni|#START()|#CURVE(Define, a, 0.25, 0, 0.75, 1)|\t#CURVE(Define, b, 0.1, 0.2, 0.3, 0.4) // 後ろ|1,|#END()|#START()|1,|#END()|", "同じ名前の行を書き換える");
	run.Equal(written, 3, "書いた行");
	CurveCommand::Written(lines, 5, "c", points, lang, written);
	run.Equal(written, 5, "続けて書いてある #CURVE の後ろに足す");
	run.Equal(CurveCommand::Written(lines, 8, "b", points, lang, written)[8], "#CURVE(Define, b, 0.1, 0.2, 0.3, 0.4)", "ほかの難易度の同じ名前は、書き換えない");
	// 作った曲線を使う #GRADATION
	const Loaded loaded(run, "#CURVE(Define, mine, 0.1, 0.2, 0.3, 0.4)\n#GRADATION(Set, Out, mine, 0, 1)\n#SCROLL(1~2)\n#GRADATION(Start)\n1,\n#GRADATION(End)\n1,\n");
	run.Check(!loaded.chart.Gradations.empty() && loaded.chart.Gradations.front().Ease.CurveName() == "mine", "#GRADATION の曲線");
}

// 音符ごとに書ける命令・書けない命令
void PerNote(TestRun& run) {
	run.Begin("音符ごとの命令");
	const Localization lang;
	const auto writable = [&](std::string_view line) {
		std::string error;
		return CommandLerp::Parse(line, true, lang, error).has_value();
	};
	for (const char* line : { "#SCROLL(1~2)", "#JUDGEDELAY(Pos, 0~10, 0)", "#BPMCHANGE(120~180)" }) { run.Check(writable(line), line); }
	for (const char* line : { "#TEMPOSTART(In, Linear, 120~60)", "#TEMPOEND()", "#JPOSSTART(In, Linear, 0~200)", "#CURVE(Define, a, 0, 0, 1, 1)", "#LAYERSTART()", "#GRADATION(Start)" }) {
		run.Check(!writable(line), line);
	}
}

// 譜面の音符と音のずれの線 (BPM 推定)
void Drift(TestRun& run) {
	run.Begin("BPM のずれの線");
	constexpr double kSlope = 0.0005, kStart = 0.01; // (1 秒ごとに 0.5 ミリ秒ずつ遅れる)
	constexpr float kSixteenth = 0.1f;
	const auto points = [&](int count, int wrongEvery) {
		std::vector<TempoEstimate::Point> made;
		for (int i = 0; i < count; ++i) {
			TempoEstimate::Point point;
			point.time = i * TempoEstimate::StepSec;
			point.fromNotes = true;
			point.noteOffset = (float)(kStart + kSlope * point.time + (i % 7 - 3) * 0.0005); // (音の頭の読み取りのゆらぎ)
			if (wrongEvery > 0 && i % wrongEvery == 0) { point.noteOffset += kSixteenth; } // (16 分音符 1 つ分、隣の音に合った点)
			made.push_back(point);
		}
		return made;
	};
	const std::vector<TempoEstimate::Point> song = points(1200, 5);
	const std::optional<TempoEstimate::Drift> drift = TempoEstimate::MeasureDrift(song, 0, 120);
	if (run.Check(drift.has_value(), "線が引ける")) {
		run.Near(drift->slope, kSlope, "傾き (隣の音に合った点に引っぱられない)", 1e-5);
		run.Near(drift->offsetFrom, kStart, "頭のずれ", 1e-3);
		run.Near(120 * drift->BpmFactor(), 120 / (1 + kSlope), "合う BPM", 1e-2);
	}
	run.Check(!TempoEstimate::MeasureDrift(points(200, 0), 0, 120).has_value(), "曲の一部にしか点が無ければ、出さない");
	run.Check(!TempoEstimate::MeasureDrift(points(1200, 2), 0, 120).has_value(), "点がばらけていれば、出さない");
}

} // namespace

void EditorTests::Run(TestRun& run) {
	Notes(run);
	Flows(run);
	Transforms(run);
	Others(run);
	JposConvert(run);
	CurveLines(run);
	PerNote(run);
	Drift(run);
}

} // namespace tmg::tests
