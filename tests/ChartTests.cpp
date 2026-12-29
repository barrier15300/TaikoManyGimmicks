#include "ChartReader.h"
#include "Suites.h"
#include "Chart/ChartCommand.h"
#include "Chart/ChartParseCommon.h"

namespace tmg::tests {
namespace {

using Format = ChartReader::Format;
using Event = ChartReader::Event;

// 小節の頭 (秒)。BPM 120 の 4 拍子は 1 小節 2 秒
constexpr double Bar(double measure) { return measure * 2; }

void Timing(TestRun& run) {
	run.Begin("時刻");
	const std::pair<Format, const char*> charts[] = {
		{ Format::Tja, "1010,\n#MEASURE 3/4\n111,\n#BPMCHANGE 240\n#DELAY 0.5\n1,\n" },
		{ Format::Tmg, "1010,\n#MEASURE(3/4)\n111,\n#BPMCHANGE(240)\n#DELAY(0.5)\n1,\n" },
	};
	for (const auto& [format, body] : charts) {
		const std::vector<ChartReader::Note> notes = ChartReader::Notes(ChartReader(format).Read(run, body));
		if (!run.Equal(notes.size(), 6u, "音符の数")) { continue; }
		const double want[] = { 0, 1, 2, 2.5, 3, 4 };
		for (size_t i = 0; i < 6; ++i) { run.Near(notes[i].time, want[i], std::format("{} 番目の音符", i)); }
	}
	ChartReader shifted(Format::Tja);
	std::string text = shifted.Whole("1,\n");
	text.replace(text.find("OFFSET:0"), 8, "OFFSET:-1.5");
	const std::vector<ChartReader::Note> notes = ChartReader::Notes(shifted.ReadWhole(run, text));
	if (run.Equal(notes.size(), 1u, "音符の数")) { run.Near(notes[0].time, 1.5, "OFFSET"); }
}

void Scroll(TestRun& run) {
	run.Begin("スクロール");
	const std::vector<ChartReader::Note> notes = ChartReader::Notes(ChartReader(Format::Tja).Read(run, "#SCROLL 2+1i\n1,\n#SCROLL -0.5\n1,\n"));
	if (run.Equal(notes.size(), 2u, "音符の数")) {
		run.Near(notes[0].x, 2, "実部");
		run.Near(notes[0].y, -1, "虚部 (譜面は上が正、画面は下が正)");
		run.Near(notes[1].x, -0.5, "負のスクロール");
	}
}

// 段に入るたびに、状態は分岐の始まりのものに戻る
void LaneState(TestRun& run) {
	run.Begin("段の状態");
	const std::pair<Format, const char*> charts[] = {
		{ Format::Tja, "#BRANCHSTART p, 50, 80\n#N\n#SCROLL 2\n#BPMCHANGE 240\n1,\n1,\n#E\n1,\n#M\n1,\n#BRANCHEND\n" },
		{ Format::Tmg, "#BRANCHSTART(p, 50, 80)\n#N()\n#SCROLL(2)\n#BPMCHANGE(240)\n1,\n1,\n#E()\n1,\n#M()\n1,\n#BRANCHEND()\n" },
	};
	for (const auto& [format, body] : charts) {
		const std::vector<ChartReader::Note> notes = ChartReader::Notes(ChartReader(format).Read(run, body));
		if (!run.Equal(notes.size(), 4u, "音符の数")) { continue; }
		run.Check(notes[0].lane == BranchType::Normal && notes[2].lane == BranchType::Expert && notes[3].lane == BranchType::Master, "書いた段");
		run.Near(notes[1].time - notes[0].time, 1, "段の中の #BPMCHANGE");
		for (const size_t i : { 2, 3 }) {
			run.Near(notes[i].time, notes[0].time, "どの段も同じ時刻から始まる");
			run.Near(notes[i].x, 1, "ほかの段の #SCROLL は効かない");
		}
	}
}

// 段の中の #BARLINEOFF は、ほかの段に効かない。.tja では、分岐の後に、最後に書いた #BARLINEOFF・#BARLINEON が続く (.tmg は最後の段の続き)
void LaneBarlines(TestRun& run) {
	run.Begin("段の小節線");
	const auto lanes = [](const std::vector<Event>& bars) {
		std::string text;
		for (const Event& bar : bars) { text += bar.lane == BranchType::Normal ? 'N' : bar.lane == BranchType::Expert ? 'E' : bar.lane == BranchType::Master ? 'M' : '-'; }
		return text;
	};
	const ChartData tja = ChartReader(Format::Tja).Read(run, "1,\n#BRANCHSTART p, 50, 80\n#N\n1,\n#E\n#BARLINEOFF\n1,\n#M\n1,\n#BRANCHEND\n1,\n");
	run.Equal(lanes(ChartReader::Barlines(tja)), "-NM", ".tja (分岐の後は、最後に書いた #BARLINEOFF のまま)");
	const ChartData tmg = ChartReader(Format::Tmg).Read(run, "1,\n#BRANCHSTART(p, 50, 80)\n#N()\n1,\n#E()\n#BARLINEOFF()\n1,\n#M()\n1,\n#BRANCHEND()\n1,\n");
	run.Equal(lanes(ChartReader::Barlines(tmg)), "-NM-", ".tmg (分岐の後は、最後の段の続き)");
}

// 段の最後の音符の後ろに書いた命令は、その段だけのもの
void LaneEvents(TestRun& run) {
	run.Begin("段の終わりの命令");
	const std::pair<Format, const char*> charts[] = {
		{ Format::Tja, "#BRANCHSTART p, 50, 80\n#N\n1,\n#E\n1,\n#GOGOSTART\n#M\n1,\n#BRANCHEND\n1,\n" },
		{ Format::Tmg, "#BRANCHSTART(p, 50, 80)\n#N()\n1,\n#E()\n1,\n#GOGOSTART()\n#M()\n1,\n#BRANCHEND()\n1,\n" },
	};
	for (const auto& [format, body] : charts) {
		const std::vector<Event> gogo = ChartReader::GoGo(ChartReader(format).Read(run, body));
		if (run.Equal(gogo.size(), 1u, "ゴーゴーの数")) {
			run.Check(gogo[0].lane == BranchType::Expert, "書いた段のもの");
			run.Near(gogo[0].time, Bar(1), "その段の終わりの時刻");
		}
	}
}

void Lyrics(TestRun& run) {
	run.Begin("歌詞");
	const std::vector<Event> tja = ChartReader::Lyrics(ChartReader(Format::Tja).Read(run, "#LYRIC あ, い\n1,\n#LYRIC\n1,\n"));
	run.Check(tja == std::vector<Event>{ { 0, "歌詞 あ, い" }, { Bar(1), "歌詞 " } }, ".tja (コンマも歌詞。空なら消す)");
	const std::vector<Event> tmg = ChartReader::Lyrics(ChartReader(Format::Tmg).Read(run, "#LYRIC(あ, い)\n1,\n#RESETCOMMAND()\n1,\n"));
	run.Check(tmg == std::vector<Event>{ { 0, "歌詞 あ, い" }, { Bar(1), "歌詞 " } }, ".tmg (#RESETCOMMAND は歌詞も消す)");
}

// #CURVE で作った曲線と、それを使う #GRADATION
void Curves(TestRun& run) {
	run.Begin("変化の曲線");
	using Point = BezierCurve::Point;
	const auto make = [](std::vector<Point> points) { return BezierCurve("c", points); };
	const BezierCurve line = make({ { 1.0 / 3, 1.0 / 3 }, { 2.0 / 3, 2.0 / 3 } });
	for (const double x : { 0.0, 0.1, 0.5, 0.75, 1.0 }) { run.Near(line.Rate(x), x, "まっすぐな曲線"); }
	run.Near(make({ { 0.25, 0.1 }, { 0.25, 1 } }).Rate(0.5), 0.80240338774, "CSS の ease の真ん中", 1e-9);
	run.Near(make({ { 1, 0 }, { 0, 1 } }).Rate(0.5), 0.5, "真ん中で縦になる曲線");
	// 2 区間: (0.5, 1) を通って、行き過ぎてから戻る
	const BezierCurve two = make({ { 0.2, 0 }, { 0.3, 1 }, { 0.5, 1 }, { 0.7, 1 }, { 0.8, 1.5 } });
	run.Near(two.Rate(0.5), 1, "通る点");
	run.Check(two.Rate(0.8) > 1 && two.Rate(0.8) < two.Range().second, "行き過ぎ");
	run.Check(BezierCurve::Check(std::vector<Point>{ { 0.4, 0 } }) == BezierCurve::Problem::Count, "点の数");
	run.Check(BezierCurve::Check(std::vector<Point>{ { 0.4, 0 }, { 1.2, 1 } }) == BezierCurve::Problem::Order, "曲げる点が外");
	run.Check(BezierCurve::Check(std::vector<Point>{ { 0.4, 0 }, { 0.6, 1 }, { 0.5, 1 }, { 0.6, 1 }, { 0.8, 1 } }) == BezierCurve::Problem::Order, "通る点が戻る");

	const ChartReader tmg(Format::Tmg);
	const std::string define = "#CURVE(Define, rit, 0.4, 0, 0.6, 1)\n";
	const ChartData chart = tmg.Read(run, define + "#GRADATION(Set, Out~In, rit~Sine, 0, 1)\n#SCROLL(1~2~3)\n#GRADATION(Start)\n1,\n#GRADATION(End)\n1,\n");
	if (run.Equal(chart.Gradations.size(), 2u, "#GRADATION の数") && run.Equal(chart.Curves.size(), 1u, "曲線の数")) {
		const GradationData& gradation = chart.Gradations[0];
		run.Check(gradation.EaseOf(0).custom == chart.Curves[0] && gradation.EaseOf(0).mode == EaseMode::Out && !gradation.EaseOf(1).custom && gradation.EaseOf(1).curve == EaseCurve::Sine, "区間ごとの曲線");
		run.Near(gradation.EaseOf(0).Rate(0.25), 1 - chart.Curves[0]->Rate(0.75), "Out は、時間と値を裏返したもの");
	}
	run.Equal(tmg.ErrorLine(define + define + "1,\n"), 0, "同じ形なら、もう一度書いてもよい");
	run.Equal(tmg.ErrorLine(define + "#CURVE(Define, rit, 0.4, 0, 0.6, 0.9)\n1,\n"), 8, "同じ名前で違う形");
	run.Equal(tmg.ErrorLine(define + "#CURVE(Undef, rit)\n#CURVE(Define, rit, 0.4, 0, 0.6, 0.9)\n1,\n"), 0, "消してから作り直す");
	run.Equal(tmg.ErrorLine("#CURVE(Define, sine, 0.4, 0, 0.6, 1)\n1,\n"), 7, "初めからある名前");
	run.Equal(tmg.ErrorLine("#CURVE(Define, a, 0.4, 0, 0.6)\n1,\n"), 7, "数が合わない");
	run.Equal(tmg.ErrorLine("#CURVE(Undef, a)\n1,\n"), 7, "作っていない曲線");
	const std::string typo = "#GRADATION(Set, In, rti, 0, 1)\n#SCROLL(1~2)\n#GRADATION(Start)\n1,\n";
	ChartNotices notices;
	run.Equal(tmg.ErrorLine(typo, &notices), 0, "#GRADATION の知らない曲線は、読める");
	run.Check(notices.Items().size() == 1 && notices.Items().begin()->second.line == 7, "#GRADATION の知らない曲線は、エディターが知らせる");
	run.Equal(tmg.Read(run, typo).LoadWarningCount, 0u, "#GRADATION の知らない曲線は、遊ぶときには知らせない");
}

// BPM が少しずつ変わる区間
void Tempo(TestRun& run) {
	run.Begin("BPM の変化");
	const ChartReader tmg(Format::Tmg);
	// 4 小節で 120 → 60: 位置 p の BPM は 120 - 15p なので、p までの時間は 16 log(120 / (120 - 15p))
	const auto time = [](double p) { return 16 * std::log(120 / (120 - 15 * p)); };
	const std::string ritardando = "1,\n#TEMPOSTART(In, Linear, 120~60)\n11,\n0010,\n1,\n,\n#TEMPOEND()\n1,\n1,\n";
	const ChartData chart = tmg.Read(run, ritardando);
	const std::vector<ChartReader::Note> notes = ChartReader::Notes(chart);
	const double places[] = { 0, 0.5, 1.5, 2, 4 };
	if (run.Equal(notes.size(), 7u, "音符の数")) {
		for (size_t i = 0; i < 5; ++i) { run.Near(notes[i + 1].time, Bar(1) + time(places[i]), std::format("位置 {} の時刻", places[i])); }
		run.Near(notes[6].time - notes[5].time, 4, "区間の後は、最後の BPM");
	}
	std::vector<double> tempos;
	for (const TMGNoteData& note : chart.TMGNoteDatas) {
		if (note.Type == '1') { tempos.push_back(note.BPM); }
	}
	if (run.Equal(tempos.size(), 7u, "音符の数")) {
		for (size_t i = 0; i < 5; ++i) { run.Near(tempos[i + 1], 120 - 15 * places[i], std::format("位置 {} の BPM", places[i])); }
	}
	if (run.Equal(chart.TempoRegions.size(), 1u, "区間の数")) {
		const TempoRegion& region = chart.TempoRegions[0];
		run.Near(region.Curve->Length(), 4, "区間の長さ");
		run.Near(region.Travels.back(), 4, "区間の道のり");
		for (const double p : { 0.3, 1.0, 2.7, 3.99 }) {
			run.Near(region.At(time(p)).travel, p, "時刻から位置");
			run.Near(region.At(time(p)).bpm, 120 - 15 * p, "時刻から BPM");
		}
		run.Check(chart.TempoRegionOf(region.First) == &region && chart.TempoRegionOf(region.Last()) == nullptr && chart.TempoRegionOf(0) == nullptr, "音符の区間");
	}
	const std::vector<Event> bars = ChartReader::Barlines(chart);
	if (run.Equal(bars.size(), 7u, "小節線の数")) { run.Near(bars[2].time, Bar(1) + time(1), "区間の中の小節線"); }

	// 小節の途中で始めて終わる・途中の #DELAY・#MEASURE・#RESETCOMMAND
	const ChartData middle = tmg.Read(run, "10\n#TEMPOSTART(In, Linear, 120~240)\n10,\n#MEASURE(2/4)\n10\n#DELAY(0.5)\n10\n#TEMPOEND()\n#DELAY(0.25)\n10,\n");
	const std::vector<ChartReader::Note> inside = ChartReader::Notes(middle);
	// 長さは 0.5 + 0.5 × 2/3。位置 p の BPM は 120 + 144p なので、p までの時間は (240 / 144) log(1 + 1.2p)
	const auto quicker = [](double p) { return 240.0 / 144 * std::log(1 + 1.2 * p); };
	if (run.Equal(inside.size(), 5u, "音符の数")) {
		run.Near(inside[2].time, 1 + quicker(0.5), "区間の 2 つ目の小節");
		run.Near(inside[3].time, 1 + quicker(0.5 + 1.0 / 6) + 0.5, "#DELAY の後");
		run.Near(inside[4].time, 1 + quicker(0.5 + 1.0 / 3) + 0.75, "区間の終わりの後の #DELAY");
	}
	if (run.Equal(middle.TempoRegions.size(), 1u, "区間の数") && run.Equal(middle.TempoRegions[0].Pauses.size(), 2u, "止まる所")) {
		const TempoRegion& region = middle.TempoRegions[0];
		const double stopped = 0.5 + 1.0 / 6, bpm = 120 + 144 * stopped;
		run.Near(region.At(quicker(stopped) + 0.2).travel, stopped + 0.2 * bpm / 240, "止まっている間も、そこの BPM で流れる");
		run.Near(region.Travels.back(), 0.5 + 1.0 / 3 + 0.5 * bpm / 240 + 0.25 * 240 / 240, "止まっている間も入れた道のり");
	}
	// くり返し・BPM を使う式・キーの時刻
	const ChartData loop = tmg.Read(run, "#LOOP(3)\n#TEMPOSTART(In~Out, Quad, 120~240~120, 0~0.25~1)\n1,\n1,\n#TEMPOEND()\n#LOOPEND()\n1,\n");
	if (run.Equal(loop.TempoRegions.size(), 3u, "くり返した区間の数")) {
		run.Check(loop.TempoRegions[0].Curve == loop.TempoRegions[2].Curve, "同じ区間は、同じ曲線を指す");
		run.Near(loop.TempoRegions[0].Curve->BpmAt(0.5), 240, "キーの時刻の BPM");
		const std::vector<ChartReader::Note> looped = ChartReader::Notes(loop);
		if (run.Equal(looped.size(), 7u, "音符の数")) { run.Near(looped[6].time - looped[4].time, looped[2].time - looped[0].time, "どの回も同じ長さ"); }
	}
	const ChartData live = tmg.Read(run, "#TEMPOSTART(In, Linear, 120~60)\n1,\n#SCROLL(NowValue.BPM / 90)\n1,\n#TEMPOEND()\n1,\n");
	if (const std::vector<ChartReader::Note> scrolled = ChartReader::Notes(live); run.Equal(scrolled.size(), 3u, "音符の数")) { run.Near(scrolled[1].x, 1, "NowValue.BPM は、その場所の BPM"); }
	// 分岐の段の中
	const ChartData lanes = tmg.Read(run, "#BRANCHSTART(p, 50, 80)\n#N()\n#TEMPOSTART(In, Linear, 120~60)\n1,\n1,\n#TEMPOEND()\n#E()\n1,\n1,\n#M()\n1,\n1,\n#BRANCHEND()\n1,\n");
	if (const std::vector<ChartReader::Note> branch = ChartReader::Notes(lanes); run.Equal(branch.size(), 7u, "音符の数")) {
		run.Near(branch[1].time, 8 * std::log(120.0 / 90), "段の中の区間");
		run.Near(branch[3].time - branch[2].time, Bar(1), "ほかの段には効かない");
	}

	const std::pair<const char*, int> wrong[] = {
		{ "#TEMPOSTART(In, Linear, 120~60)\n1,\n", 7 },
		{ "1,\n#TEMPOEND()\n1,\n", 8 },
		{ "#TEMPOSTART(In, Linear, 120~60)\n#TEMPOEND()\n1,\n", 8 },
		{ "#TEMPOSTART(In, Linear, 120~60)\n1,\n#BPMCHANGE(100)\n1,\n#TEMPOEND()\n", 9 },
		{ "#TEMPOSTART(In, Linear, 120~60)\n1,\n#TEMPOSTART(In, Linear, 60~120)\n1,\n#TEMPOEND()\n", 9 },
		{ "#TEMPOSTART(In, Linear, 120~60)\n1,\n#BRANCHSTART(p, 50, 80)\n#N()\n1,\n#BRANCHEND()\n#TEMPOEND()\n", 9 },
		{ "#TEMPOSTART(In, Linear, 120)\n1,\n#TEMPOEND()\n", 7 },
		{ "#TEMPOSTART(In, Linear, 120~0)\n1,\n#TEMPOEND()\n", 7 },
		{ "#TEMPOSTART(In, Back, 10~200)\n1,\n#TEMPOEND()\n", 7 }, // (行き過ぎて、BPM が負になる)
		{ "#TEMPOSTART(In, Liner, 120~60)\n1,\n#TEMPOEND()\n", 7 },
		{ "#TEMPOSTART(In, Linear, 120~60~90, 0~1)\n1,\n#TEMPOEND()\n", 7 },
		{ "#TEMPOSTART(In, Linear, 120~60)\n1,\n#IF(NowValue.BPM < 100)\n1,\n1,\n1,\n1,\n1,\n1,\n#IFEND()\n1,\n#TEMPOEND()\n", 7 }, // (長さが決まらない)
	};
	for (const auto& [body, line] : wrong) { run.Equal(tmg.ErrorLine(body), line, body); }
	run.Equal(tmg.ErrorLine(ritardando), 0, "正しい区間");
}

// 判定枠の動く区間
void Jpos(TestRun& run) {
	run.Begin("判定枠の動き");
	const ChartReader tmg(Format::Tmg);
	const ChartData chart = tmg.Read(run, "#JPOSSTART(InOut, Sine, 0~200~Default, 50)\n1,\n1,\n#JPOSEND()\n1,\n#JPOSSTART(In, Linear, 0, -30~20~0)\n#JPOSEND()\n1,\n");
	if (run.Equal(chart.JposRegions.size(), 2u, "区間の数")) {
		const JposRegion& move = chart.JposRegions[0];
		run.Near(chart.TMGNoteDatas[(size_t)move.Last].AbsTime - chart.TMGNoteDatas[(size_t)move.First].AbsTime, Bar(2), "区間の時間");
		run.Near(move.OffsetOf(move.X, 40, 0.5), 200, "真ん中のキー");
		run.Near(move.OffsetOf(move.X, 40, 1), -40, "Default は、元の位置へ戻る");
		run.Near(move.OffsetOf(move.Y, 0, 0.5), 25, "1 つだけなら 0 から (y は別の区切り方)");
		const JposRegion& jump = chart.JposRegions[1];
		run.Equal(jump.First, jump.Last, "間に小節が無ければ、その時刻に跳ぶ");
		run.Check(jump.X.empty() && jump.Y.size() == 3, "0 だけなら動かさない");
	}
	const std::pair<const char*, int> wrong[] = {
		{ "#JPOSSTART(In, Linear, 100)\n1,\n", 7 },
		{ "1,\n#JPOSEND()\n1,\n", 8 },
		{ "#JPOSSTART(In, Linear, 100)\n1,\n#JPOSSTART(In, Linear, 100)\n1,\n#JPOSEND()\n", 9 },
		{ "#JPOSSTART(In, Linear)\n1,\n#JPOSEND()\n", 7 },
		{ "#JPOSSTART(In, Linear, 0~10~20, 0~10, 0~0.5~1)\n1,\n#JPOSEND()\n", 7 },
		{ "#JPOSSTART(In, Linear, 100)\n1,\n#JPOSSCROLL(1, 50)\n1,\n#JPOSEND()\n", 7 }, // (#JPOSSCROLL が重なる)
		{ "#JPOSSCROLL(3, 50)\n1,\n#JPOSSTART(In, Linear, 100)\n1,\n#JPOSEND()\n", 9 },
		{ "#JPOSSTART(In, Linear, 100)\n1,\n#DELAY(-4)\n#JPOSEND()\n1,\n", 7 },
		{ "#BRANCHSTART(p, 50, 80)\n#N()\n#JPOSSTART(In, Linear, 100)\n1,\n#E()\n1,\n#JPOSEND()\n#M()\n1,\n#BRANCHEND()\n", 13 },
	};
	for (const auto& [body, line] : wrong) { run.Equal(tmg.ErrorLine(body), line, body); }
	const char* const right[] = {
		"#JPOSSCROLL(2, 50)\n1,\n#JPOSSTART(In, Linear, 100)\n1,\n#JPOSEND()\n#JPOSSTART(In, Linear, Default)\n1,\n#JPOSEND()\n", // (続けて動かす)
		"#JPOSSTART(In, Linear, 100)\n#BRANCHSTART(p, 50, 80)\n#N()\n1,\n#E()\n1,\n#M()\n1,\n#BRANCHEND()\n1,\n#JPOSEND()\n", // (分岐を丸ごと含む)
		"#BRANCHSTART(p, 50, 80)\n#N()\n#JPOSSTART(In, Linear, 100)\n1,\n#JPOSEND()\n#E()\n#JPOSSTART(In, Linear, 100)\n1,\n#JPOSEND()\n#M()\n1,\n#BRANCHEND()\n",
	};
	for (const char* body : right) { run.Equal(tmg.ErrorLine(body), 0, body); }
	ChartNotices notices;
	run.Equal(tmg.ErrorLine("#JPOSSCROLL(3, 50)\n1,\n#JPOSSCROLL(1, 50)\n1,\n", &notices), 0, "#JPOSSCROLL どうしの重なりは、エラーにはしない");
	if (run.Equal(notices.Items().size(), 1u, "知らせる")) { run.Equal(notices.Items().begin()->second.line, 9, "その行"); }
}

// 小節の途中の改行・命令 (1 文字の長さは、小節の終わりまで読んで決まる)
void Measures(TestRun& run) {
	run.Begin("何行にも分けた小節");
	const ChartReader tmg(Format::Tmg);
	const std::vector<ChartReader::Note> notes = ChartReader::Notes(tmg.Read(run,
		"10\n#VARIABLE(Define, v in int, 3)\n#SCROLL(v)\n1\n// メモ\n#BPMCHANGE(240)\n1,\n\n#SCROLL(1)\n1\n1\n")); // (最後の小節には ',' が無い)
	if (run.Equal(notes.size(), 5u, "音符の数")) {
		const double times[] = { 0, 1, 1.5, 1.75, 2.25 }, scrolls[] = { 1, 3, 3, 1, 1 };
		for (size_t i = 0; i < 5; ++i) {
			run.Near(notes[i].time, times[i], std::format("{} 番目の時刻", i));
			run.Near(notes[i].x, scrolls[i], std::format("{} 番目のスクロール", i));
		}
	}
	const std::pair<const char*, int> wrong[] = {
		{ "1\n#SCROLL(1 / 0)\n1,\n", 8 },
		{ "1\n#IF(1)\n1,\n#IFEND()\n", 7 }, // (小節の始まりの行)
		{ "1\n#BRANCHSTART(p, 50, 80)\n1,\n", 7 },
		{ "1\n#INCLUDE({x}.tmgi)\n1\n#INCLUDE(nosuch.tmgi)\n1,\n", 8 }, // (読めない名前の行を知らせて、次の #INCLUDE のファイルを取り込まない)
		{ "1\n#SCROLL(1 / 0)\n#INCLUDE(nosuch.tmgi)\n1,\n", 8 }, // (先に書いた方を知らせる)
		{ "1\n#SCROLL(2)\n#INCLUDE(nosuch.tmgi)\n1,\n", 9 },
	};
	for (const auto& [body, line] : wrong) { run.Equal(tmg.ErrorLine(body), line, body); }
}

// 分岐の前の #JPOSSCROLL は、どの段の頭にも付く (段の頭に、#NOTESPAWN の続きの空の音符を置くときも)
void JposBeforeBranch(TestRun& run) {
	run.Begin("分岐の前の #JPOSSCROLL");
	const ChartData chart = ChartReader(Format::Tmg).Read(run,
		"#NOTESPAWN(Vanish, 0.5)\n1\n#JPOSSCROLL(1, 50)\n,\n#BRANCHSTART(p, 50, 80)\n#N()\n#NOTESPAWN(Init)\n1,\n#E()\n1,\n#M()\n1,\n#BRANCHEND()\n1,\n");
	if (!run.Equal(chart.JposScrolls.size(), 3u, "段の数だけ付く")) { return; }
	const BranchType lanes[] = { BranchType::Normal, BranchType::Expert, BranchType::Master };
	for (size_t i = 0; i < 3; ++i) {
		const JposScrollSource& scroll = chart.JposScrolls[i];
		run.Equal(scroll.Line, 8, "書いた行"); // (0 から)
		if (!run.Check(scroll.Note >= 0 && (size_t)scroll.Note < chart.TMGNoteDatas.size(), "音符に付いている")) { continue; }
		const TMGNoteData& note = chart.TMGNoteDatas[(size_t)scroll.Note];
		run.Check(note.IsBranch == lanes[i] && note.JPOSFlag == 2, "段の頭の音符");
		run.Near(note.JPOSMotionPx_x, 50, "動く量");
	}
}

void Errors(TestRun& run) {
	run.Begin("書き方の確かめ");
	const ChartReader tmg(Format::Tmg), tja(Format::Tja);
	run.Equal(tmg.ErrorLine("1,\n#SCROLL(2)\n1,\n"), 0, "正しい譜面");
	run.Equal(tmg.ErrorLine("1,\n#SCROLL(1 / 0)\n1,\n"), 8, "読めない式の行"); // (#START が 6 行目)
	run.Equal(tja.ErrorLine("1,\n1,\n#MEASURE x\n1,\n"), 9, "読めない拍子の行");
	ChartNotices notices;
	run.Equal(tja.ErrorLine("1,\n#SCROL 2\n1,\n", &notices), 0, "知らない命令は、エラーにはしない");
	if (run.Equal(notices.Items().size(), 1u, "知らない命令を知らせる")) { run.Equal(notices.Items().begin()->second.line, 8, "その行"); }
}

// 命令の表 (ChartCommand) の「どの読み込みが受け付けるか」が、読み込みの登録と合っているか
void Commands(TestRun& run) {
	run.Begin("命令の表");
	const auto known = [](Format format, std::string_view line) {
		ChartNotices notices;
		(void)ChartReader(format).ErrorLine(std::format("1,\n{}\n1,\n", line), &notices); // (引数が無くて読めないことは、ここでは見ない)
		return std::ranges::none_of(notices.Items(), [](const auto& item) { return std::string_view(item.second.message) == ChartParseCommon::UnknownCommandText; });
	};
	run.Check(!known(Format::Tmg, "#NOSUCH()") && !known(Format::Tja, "#NOSUCH"), "知らない命令");
	for (const ChartCommand& command : ChartCommand::All()) {
		if (command.block == ChartCommand::Block::Chart) { continue; } // (#START・#END は、コースの範囲を決めるところで読む)
		const std::string name(command.name);
		run.Equal(known(Format::Tmg, name + "()"), command.ReadBy(ChartCommand::Tmg), name + " (.tmg)");
		run.Equal(known(Format::Tja, name), command.ReadBy(ChartCommand::Tja) || command.ReadBy(ChartCommand::OldTja), name + " (.tja)");
	}
}

} // namespace

void ChartTests::Run(TestRun& run) {
	Timing(run);
	Scroll(run);
	LaneState(run);
	LaneBarlines(run);
	LaneEvents(run);
	Lyrics(run);
	Curves(run);
	Tempo(run);
	Jpos(run);
	Measures(run);
	JposBeforeBranch(run);
	Errors(run);
	Commands(run);
}

} // namespace tmg::tests
