#pragma once
#include "Platform.h"
#include "Chart/ChartData.h"
#include "Chart/ChartInfo.h"
#include "Chart/ChartSource.h"

// TjaChartParser・TmgChartParser に共通の手順 (ノーツの型だけが違うもの)
namespace tmg::ChartParseCommon {

// 譜面エディター用: 小節の中の文字ごとの時刻を集め、等分にならない小節だけ BarlineData::SlotSpans に残す
class SlotSpanRecorder {
public:
	// 文字 1 つ (頭の時刻と、終わりの時刻)
	void Add(double start, double end) { spans_.emplace_back(start, end); }
	// 小節 barline (今の小節) を閉じる。次の小節線を置く前と、読み終わったときに呼ぶ
	void Close(BarlineData& barline) {
		const double length = barline.Length;
		const size_t n = spans_.size();
		bool even = n == 0 || std::isnan(length);
		if (!even) {
			even = true;
			const double tolerance = 1e-7 * (1 + std::abs(length));
			for (size_t k = 0; k < n && even; ++k) {
				const double start = barline.AbsTime + length * (double)k / (double)n;
				const double end = barline.AbsTime + length * (double)(k + 1) / (double)n;
				even = std::abs(spans_[k].first - start) <= tolerance && std::abs(spans_[k].second - end) <= tolerance;
			}
		}
		if (!even) { barline.SlotSpans = spans_; }
		spans_.clear();
	}

private:
	std::vector<std::pair<double, double>> spans_; // (今の小節の文字ごとの時刻)
};

// ノーツ・小節線を置く数の目安 (ReserveNoteCapacity)。
// ノーツは「0 でないノーツ文字の数 + 小節の数 (空の小節も 1 つ置く) + 命令の行の数 (命令を持たせるために 0 を置くことがある)」。
// 0 の文字まで数えると、分割の細かい譜面 (ほとんどが 0) で、使わない置き場を何 GB も取ってしまう
class NoteEstimate {
public:
	size_t noteChars = 0;
	size_t bars = 0;
	size_t commands = 0;
	// 行 (コメントを除いたもの) 1 つを数える
	void Count(std::string_view line) {
		if (line.find('#') != std::string_view::npos) {
			++commands;
			return;
		}
		for (char c : line) {
			if (c >= '1' && c <= '9') { ++noteChars; }
			if (c == ',') { ++bars; }
		}
	}
	void Add(const NoteEstimate& other) {
		noteChars += other.noteChars;
		bars += other.bars;
		commands += other.commands;
	}
};

// ノーツ・小節線の配列を先に確保しておく (読みながら何度も確保し直すと、メモリが断片化し、写す時間もかかるため)。
// 数はコースの範囲の行の目安 (NoteEstimate) と extra (#INCLUDE で取り込むファイルの中の分など)。足りなければ、読みながら広がる
template<class Note>
void ReserveNoteCapacity(std::vector<Note>& notes, std::vector<BarlineData>& barlines, const ChartSource& source, const CourseInfo& course, const NoteEstimate& extra = {}) {
	NoteEstimate estimate = extra;
	for (int i = course.startLine + 1; i < course.endLine && i < source.LineCount(); ++i) { estimate.Count(source.Line(i)); }
	notes.reserve(notes.size() + estimate.noteChars + estimate.bars + estimate.commands + 1);
	barlines.reserve(barlines.size() + estimate.bars + 1);
}

// BALLOON: の打数を風船・くす玉に順に割り当てる
template<class Note>
void AssignBalloonCounts(std::vector<Note>& notes, const std::vector<int>& balloons) {
	for (int i = 0, b = 0; i < (int)notes.size() && b < (int)balloons.size(); ++i) {
		if (IsBalloonType(notes[i].Type)) {
			notes[i].BalloonCount = balloons[b];
			b++;
		}
	}
}

// 譜面に書いてあった命令の印を付ける (GOGOFlag・JPOSFlag は演奏の進みで倒されるので、読み込んだときの値を残す)
template<class Note>
void MarkWrittenEvents(std::vector<Note>& notes) {
	for (Note& note : notes) {
		std::uint8_t events = 0;
		if (note.GOGOFlag == GOGOTime::GOGOStart) { events |= WrittenEvent::GogoStart; }
		if (note.GOGOFlag == GOGOTime::GOGOEnd) { events |= WrittenEvent::GogoEnd; }
		if (note.JPOSFlag == 2) { events |= WrittenEvent::Jpos; }
		note.WrittenEvents = events;
	}
}

// 解析の終わり: 点数 (良 1 回の点)・魂ゲージの最大・最初の分岐 (#BRANCHSTART があれば普通譜面から)
inline void ApplyScoring(ChartData& chart, int noteCount, bool branchFound) {
	chart.AddScore = noteCount > 0 ? (int)std::round(100000. / noteCount) : 0;
	chart.SoulMaxProgress = noteCount * 100;
	chart.NowBranchFlag = branchFound ? BranchType::Normal : BranchType::Null;
}

} // namespace tmg::ChartParseCommon
