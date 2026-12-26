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
// ノーツは「0 でないノーツ文字の数 + 小節の数 (空の小節も 1 つ置く) + 命令の行の続きの数 (命令を持たせるために 0 を置くことがある)」。
// 0 の文字まで数えると、分割の細かい譜面 (ほとんどが 0) で、使わない置き場を何 GB も取ってしまう
class NoteEstimate {
public:
	size_t noteChars = 0;
	size_t bars = 0;
	size_t commands = 0; // (続けて書いた命令は、合わせて 1 つ)
	// 行 (コメントを除いたもの) 1 つを数える
	void Count(std::string_view line) {
		const bool command = line.find('#') != std::string_view::npos;
		if (command && !inCommands_) { ++commands; }
		if (command || !line.empty()) { inCommands_ = command; }
		if (command) { return; }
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

private:
	bool inCommands_ = false;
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

// 始まって、まだ終わっていない連打・風船・くす玉。文字を読むたびに Read を呼ぶと、始点の RollEndIndex に終点を入れる。
//   - 終点は、始点の後の最初の 1〜9 (ふつうは 8)
//   - 段ごとに分けて持つ: 段の中で始めたものは、同じ段か分岐の外の文字で終わる (ほかの段の文字では終わらない)。
//     分岐の外で始めたものは、どの段でも終わる (初めに終わった段の終点にする)
//   - くす玉の 9 をもう一度書くと、点の変わり目 (本当の終わりは次の 8)。8 が無ければ、そこで終わる
class OpenRolls {
public:
	class Result {
	public:
		bool end = false;    // 終点
		bool turned = false; // くす玉の 2 つ目の 9 (点の変わり目)
	};
	// notes の最後の音符 (今置いたもの) を見る
	template<class Note>
	Result Read(std::vector<Note>& notes) {
		Result result;
		Note& note = notes.back();
		const char type = note.Type;
		if (!(type > '0' && type <= '9')) { return result; }
		const int index = (int)notes.size() - 1;
		std::array<bool, kLanes> waiting{}; // (終点を書き込む前に調べる: 分岐の外の音符では、どの段も同じ始点を見ている)
		for (size_t lane = 0; lane < kLanes; ++lane) { waiting[lane] = Waiting(notes, rolls_[lane]); }
		for (size_t lane = 0; lane < kLanes; ++lane) {
			if (note.IsBranch != BranchType::Null && lane != LaneOf(note.IsBranch)) { continue; }
			Roll& roll = rolls_[lane];
			if (waiting[lane]) {
				Note& start = notes[(size_t)roll.start];
				if (type == '9' && start.Type == '9' && !roll.turned) {
					start.RollEndIndex = (unsigned int)index;
					roll.turned = true;
					result.turned = true;
					note.Type = '8'; // (新しいくす玉にはしない)
					continue;
				}
				if (!roll.turned || type == '8') {
					start.RollEndIndex = (unsigned int)index;
					roll = Roll();
					result.end = true;
					continue;
				}
				roll = Roll(); // (2 つ目の 9 で終わっていた)
			}
			if (IsRollOrBalloonType(type)) {
				roll.start = index;
			}
		}
		return result;
	}
	void Clear() { rolls_.fill(Roll()); }
	// first 番目の音符から後ろで始めて、まだ終わっていないものがあるか
	template<class Note>
	bool WaitingSince(const std::vector<Note>& notes, int first) const {
		return std::any_of(rolls_.begin(), rolls_.end(), [&](const Roll& roll) { return roll.start >= first && !roll.turned && Waiting(notes, roll); });
	}
	// それらを、notes の最後の音符で終わりにする
	template<class Note>
	void CloseSince(std::vector<Note>& notes, int first) {
		for (Roll& roll : rolls_) {
			if (roll.start < first) { continue; }
			if (notes[(size_t)roll.start].RollEndIndex == 0) { notes[(size_t)roll.start].RollEndIndex = (unsigned int)notes.size() - 1; }
			roll = Roll();
		}
	}

private:
	static constexpr size_t kLanes = 3; // 普通・玄人・達人
	static size_t LaneOf(BranchType branch) { return branch == BranchType::Expert ? 1 : branch == BranchType::Master ? 2 : 0; }
	class Roll {
	public:
		int start = -1;      // 始点 (無ければ -1)
		bool turned = false; // くす玉の 2 つ目の 9 を過ぎた
	};
	// (分岐の外で始めて、ほかの段でもう終わったものは、待っていない)
	template<class Note>
	static bool Waiting(const std::vector<Note>& notes, const Roll& roll) {
		return roll.start >= 0 && (notes[(size_t)roll.start].RollEndIndex == 0 || roll.turned);
	}
	std::array<Roll, kLanes> rolls_;
};

// BALLOON: の打数を風船・くす玉に順に割り当てる (missing: BALLOON: に書いてある数より後ろのものの打数)
template<class Note>
void AssignBalloonCounts(std::vector<Note>& notes, const std::vector<int>& balloons, int missing = 0) {
	size_t b = 0;
	for (Note& note : notes) {
		if (!IsBalloonType(note.Type)) { continue; }
		note.BalloonCount = b < balloons.size() ? balloons[b] : missing;
		++b;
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

// 初めの BPM と HiSpeed: 最初の音符を過ぎるまで (時刻 0 ちょうどのコマなど) は、その音符のもの (0 だと、#BMSCROLL・#HBSCROLL の音符の位置が決まらない)
template<class Note>
void SetFirstTempo(ChartData& chart, const std::vector<Note>& notes) {
	if (notes.empty()) { return; }
	chart.NowBPM = notes.front().BPM;
	if constexpr (requires { notes.front().HiSpeed; }) { chart.NowHiSpeed = notes.front().HiSpeed; }
}

// 良 1 回の点
inline int ScorePerNote(int noteCount) { return noteCount > 0 ? (int)std::round(100000. / noteCount) : 0; }

// 解析の終わり: 点数 (良 1 回の点)・魂ゲージの最大・最初の分岐 (#BRANCHSTART があれば普通譜面から)
inline void ApplyScoring(ChartData& chart, int noteCount, bool branchFound) {
	chart.AddScore = ScorePerNote(noteCount);
	chart.SoulMaxProgress = noteCount * 100;
	chart.NowBranchFlag = branchFound ? BranchType::Normal : BranchType::Null;
}

} // namespace tmg::ChartParseCommon
