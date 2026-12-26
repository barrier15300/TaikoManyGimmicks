#include "ChartReader.h"
#include "Suites.h"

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

} // namespace

void ChartTests::Run(TestRun& run) {
	Timing(run);
	Scroll(run);
	LaneState(run);
	LaneBarlines(run);
	LaneEvents(run);
	Lyrics(run);
	Errors(run);
}

} // namespace tmg::tests
