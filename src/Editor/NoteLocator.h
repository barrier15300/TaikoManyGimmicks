#pragma once
#include "Platform.h"
#include "Editor/ChartSourceMap.h"

namespace tmg {

// 譜面エディター: 読み込んだ譜面の音符と、譜面の文の文字の対応 (トランスフォームで、選んだ音符の前に命令を書くのに使う)
//
// 小節の中の '0' でない文字と、その小節の音符 (小節線の FirstNote から次の小節線の FirstNote の前まで。'0' でないもの) を、順に対応させる
// (数が合わなければ対応させない。読んだ順なので、小節の途中の #DELAY・#BPMCHANGE や、時間の重なった小節があっても対応できる)。
// 小節線 (音符の無い小節の頭) は、その小節の 1 文字目 (空の小節なら ',') に対応させる。
// 音符は「小節 (小節線の番号) と、その小節の何文字目か」で覚える (命令の行を足しても、譜面を読み直しても変わらない)。
// 前後の音符・小節 (NextObject など) は、同じ流れの中で探す (#LAYERSTART で重ねた範囲には、命令の効き目がほかの範囲から続かない)
class NoteLocator {
public:
	NoteLocator(const ChartSourceMap& map, const std::vector<std::string>& lines, const std::vector<BarlineData>& barlines, BranchType branch)
		: map_(map), lines_(lines), barlines_(barlines), branch_(branch) {}

	// 画面に出す・選べるものか (音符か小節線)
	static bool IsObject(char type, bool barline) { return barline || IsNote(type); }
	static bool IsNote(char type) { return type >= '1' && type <= '9'; }
	template<class Note>
	bool OnBranch(const Note& note) const { return note.IsBranch == BranchType::Null || note.IsBranch == branch_; }

	// 音符 notes[index] の小節 (小節線の番号) と、その小節の何文字目か
	template<class Note>
	bool SlotOf(const std::vector<Note>& notes, size_t index, int& barline, int& slot) const {
		barline = BarOf((int)index);
		if (barline < 0) { return false; }
		const ChartSourceMap::Measure* m = map_.MeasureOfBarline(barline);
		if (m == nullptr) { return false; }
		const Note& note = notes[index];
		if (!IsNote(note.Type)) {
			slot = 0;
			return note.Barline && IsHead(notes, index, barline);
		}
		const std::vector<int> digits = NonZeroSlots(*m);
		const std::vector<size_t> inMeasure = NotesIn(notes, barline);
		const auto at = std::find(inMeasure.begin(), inMeasure.end(), index);
		if (digits.size() != inMeasure.size() || at == inMeasure.end()) { return false; }
		slot = digits[(size_t)(at - inMeasure.begin())];
		return true;
	}
	// その逆 (無ければ -1)
	template<class Note>
	int NoteOf(const std::vector<Note>& notes, int barline, int slot) const {
		const ChartSourceMap::Measure* m = map_.MeasureOfBarline(barline);
		if (m == nullptr) { return -1; }
		const std::vector<int> digits = NonZeroSlots(*m);
		const auto it = std::find(digits.begin(), digits.end(), slot);
		if (it == digits.end()) {
			// 音符の無い位置: 小節の頭の小節線
			if (slot != 0) { return -1; }
			const int head = barlines_[(size_t)barline].FirstNote;
			return head >= 0 && head < (int)notes.size() && notes[(size_t)head].Barline && IsHead(notes, (size_t)head, barline) ? head : -1;
		}
		const std::vector<size_t> inMeasure = NotesIn(notes, barline);
		if (digits.size() != inMeasure.size()) { return -1; }
		return (int)inMeasure[(size_t)(it - digits.begin())];
	}
	// 音符 notes[index] が、小節 barline の頭 (小節線のあるところ) か
	template<class Note>
	bool IsHead(const std::vector<Note>& notes, size_t index, int barline) const {
		if (barline < 0 || barline >= (int)barlines_.size()) { return false; }
		const BarlineData& bar = barlines_[(size_t)barline];
		return bar.FirstNote == (int)index && notes[index].AbsTime == bar.AbsTime;
	}
	// (小節, 何文字目) の文字の位置 (空の小節なら ',' の位置)
	bool Position(int barline, int slot, ChartSourceMap::Slot& out) const {
		const ChartSourceMap::Measure* m = map_.MeasureOfBarline(barline);
		if (m == nullptr || m->endLine >= (int)lines_.size()) { return false; }
		const std::vector<ChartSourceMap::Slot> slots = ChartSourceMap::SlotsOf(lines_, *m);
		if (slot >= 0 && slot < (int)slots.size()) {
			out = slots[(size_t)slot];
			return true;
		}
		if (!slots.empty() || slot != 0) { return false; }
		const std::string_view notes = ChartSourceMap::NotePart(lines_[(size_t)m->endLine]);
		const size_t comma = notes.find(',', m->endLine == m->firstLine ? m->firstColumn : 0);
		if (comma == std::string_view::npos) { return false; }
		out = { m->endLine, comma };
		return true;
	}
	// 小節 barline の次の小節 (今の分岐・同じ流れ。無ければ -1)
	template<class Note>
	int NextBarline(const std::vector<Note>& notes, int barline) const {
		if (barline < 0) { return -1; }
		for (size_t i = (size_t)barline + 1; i < barlines_.size(); ++i) {
			if (barlines_[i].Layer != barlines_[(size_t)barline].Layer) { continue; }
			const int first = barlines_[i].FirstNote;
			if (first < 0 || first >= (int)notes.size() || OnBranch(notes[(size_t)first])) { return (int)i; }
		}
		return -1;
	}
	// notes[index] より後ろの、最初の音符・小節線 (今の分岐・同じ流れ。無ければ -1)
	template<class Note>
	int NextObject(const std::vector<Note>& notes, int index) const {
		return Find(notes, index, 1, notes[(size_t)index].Layer, [](const Note& note) { return IsObject(note.Type, note.Barline); });
	}
	// notes[index] より後ろの、最初の音符 (小節線だけのものは飛ばす。今の分岐・同じ流れ。無ければ -1)
	template<class Note>
	int NextNote(const std::vector<Note>& notes, int index) const {
		return Find(notes, index, 1, notes[(size_t)index].Layer, [](const Note& note) { return IsNote(note.Type); });
	}
	// notes[index] より前の、最後の音符・小節線 (今の分岐・流れ layer。無ければ -1)
	template<class Note>
	int PreviousObject(const std::vector<Note>& notes, int index, int layer) const {
		return Find(notes, index, -1, layer, [](const Note& note) { return IsObject(note.Type, note.Barline); });
	}

private:
	// 音符 index のある小節 (小節線の番号。どの小節よりも前なら -1)
	int BarOf(int index) const {
		// (FirstNote は小節線の順に大きくなる。音符の無い小節は次の小節と同じ番号なので、番号が index 以下の最後の小節)
		const auto it = std::upper_bound(barlines_.begin(), barlines_.end(), index, [](int value, const BarlineData& bar) { return value < bar.FirstNote; });
		return (int)(it - barlines_.begin()) - 1;
	}
	// notes[index] から step (1 か -1) ずつ進んで、初めの wanted なもの (今の分岐・流れ layer。無ければ -1)
	template<class Note, class Wanted>
	int Find(const std::vector<Note>& notes, int index, int step, int layer, const Wanted& wanted) const {
		for (int i = index + step; i >= 0 && i < (int)notes.size(); i += step) {
			const Note& note = notes[(size_t)i];
			if (note.Layer == layer && wanted(note) && OnBranch(note)) { return i; }
		}
		return -1;
	}
	// 小節の '0' でない文字が、それぞれ何文字目か
	std::vector<int> NonZeroSlots(const ChartSourceMap::Measure& m) const {
		std::vector<int> digits;
		const std::vector<ChartSourceMap::Slot> slots = ChartSourceMap::SlotsOf(lines_, m);
		for (size_t i = 0; i < slots.size(); ++i) {
			if (lines_[(size_t)slots[i].line][slots[i].column] != '0') { digits.push_back((int)i); }
		}
		return digits;
	}
	// 小節 barline の音符 ('0' でないもの) の番号
	template<class Note>
	std::vector<size_t> NotesIn(const std::vector<Note>& notes, int barline) const {
		std::vector<size_t> found;
		const int first = barlines_[(size_t)barline].FirstNote;
		const int last = barline + 1 < (int)barlines_.size() ? barlines_[(size_t)barline + 1].FirstNote : (int)notes.size();
		for (int i = (std::max)(first, 0); i < last && i < (int)notes.size(); ++i) {
			if (IsNote(notes[(size_t)i].Type)) { found.push_back((size_t)i); }
		}
		return found;
	}

	const ChartSourceMap& map_;
	const std::vector<std::string>& lines_;
	const std::vector<BarlineData>& barlines_;
	BranchType branch_;
};

} // namespace tmg
