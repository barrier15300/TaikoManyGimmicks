#include "Editor/ChartSourceMap.h"
#include "Chart/ChartData.h"
#include "Chart/ChartSyntax.h"
#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

namespace tmg {

namespace {

bool IsDigit(char c) { return c >= '0' && c <= '9'; }

// 行の命令の名前 ('#' の後ろ。命令でなければ空)
std::string_view CommandName(std::string_view line) {
	const std::string_view name = ChartSyntax::LineCommand(line);
	return name.empty() ? name : name.substr(1);
}

} // namespace

std::string_view ChartSourceMap::NotePart(std::string_view line) {
	size_t p = 0;
	while (p < line.size() && (line[p] == ' ' || line[p] == '\t')) { ++p; }
	if (p < line.size() && line[p] == '#') { return {}; }
	const size_t comment = line.find("//");
	return comment == std::string_view::npos ? line : line.substr(0, comment);
}

int ChartSourceMap::CommandEndLine(const std::vector<std::string>& lines, int line) {
	return CommandEndLine((int)lines.size(), line, [&](int i) -> const std::string& { return lines[(size_t)i]; });
}

int ChartSourceMap::CommandEndLine(int count, int line, const std::function<const std::string&(int)>& lineAt) {
	if (line < 0 || line >= count) { return line; }
	// (.tmg の書き方 "#名前(" の命令だけ。.tja の命令 "#名前 値" は 1 行で終わる)
	const std::string_view text = Text::RemoveCommentView(lineAt(line));
	const std::string_view name = ChartSyntax::LineCommand(text);
	if (name.size() < 2) { return line; }
	const size_t after = (size_t)(name.data() - text.data()) + name.size();
	if (after >= text.size() || text[after] != '(') { return line; }
	return ChartSyntax::CommandEndLine(text, line, count, [&](int i) { return Text::RemoveCommentView(lineAt(i)); });
}

std::vector<ChartSourceMap::Slot> ChartSourceMap::SlotsOf(const std::vector<std::string>& lines, const Measure& measure) {
	std::vector<Slot> slots;
	for (int i = measure.firstLine; i <= measure.endLine && i < (int)lines.size(); ++i) {
		if (const int end = CommandEndLine(lines, i); end > i) {
			i = end; // (行をまたぐ命令: 続きの行は音符ではない)
			continue;
		}
		const std::string_view notes = NotePart(lines[(size_t)i]);
		for (size_t c = 0; c < notes.size(); ++c) {
			if (notes[c] == ',') { return slots; }
			if (IsDigit(notes[c])) { slots.push_back({ i, c }); }
		}
	}
	return slots;
}

ChartSourceMap::LayerMark ChartSourceMap::LayerMarkOf(std::string_view line) {
	const std::string_view name = CommandName(line);
	return name == "LAYERSTART" ? LayerMark::Start : name == "LAYERAND" ? LayerMark::And : name == "LAYEREND" ? LayerMark::End : LayerMark::None;
}

int ChartSourceMap::NextLayerLine(int line, int end) const {
	const auto it = std::upper_bound(layerLines_.begin(), layerLines_.end(), line, [](int value, const auto& mark) { return value < mark.first; });
	return it != layerLines_.end() && it->first < end ? it->first : -1;
}

int ChartSourceMap::BlockEndLine(int line) const {
	int result = line, depth = 0;
	for (const auto& [at, start] : blockLines_) {
		if (at <= line) { continue; }
		if (start) { ++depth; }
		else if (--depth < 0) {
			result = at; // (line のある範囲の終わり。その外側にもあるかもしれないので、続けて見る)
			depth = 0;
		}
	}
	return result;
}

void ChartSourceMap::Build(const ChartContent& chart, const ChartLines& source) {
	Clear();
	const std::vector<BarlineData>& barlines = chart.BarlineDatas;
	const std::vector<std::string>& lines = source.lines;
	// 譜面が取り込んだ所 (chart.Includes の番号) → 文の並びの、取り込んだ所 (source.includes の番号)。
	// 譜面のファイル (0) は、パスを比べずに 0 (読み込んだときと書き方が違っても外れないように)。取り込んだ所は、同じ所の同じ行から、同じパスのファイルを取り込んだもの
	std::vector<int> fileOf((std::max)(chart.SourceFiles.size(), (size_t)1), 0);
	for (size_t f = 1; f < fileOf.size(); ++f) { fileOf[f] = source.FileIndex(chart.SourceFiles[f]); }
	std::map<IncludeSite, int> sites;
	for (size_t k = 1; k < source.includes.size(); ++k) { sites.emplace(source.includes[k], (int)k); }
	std::vector<int> siteOf((std::max)(chart.Includes.size(), (size_t)1), -1);
	siteOf[0] = 0;
	for (size_t k = 1; k < siteOf.size(); ++k) { // (取り込んだ行のある所は、いつも先に並んでいる)
		const IncludeSite& site = chart.Includes[k];
		const auto found = sites.find(IncludeSite{ siteOf[(size_t)site.Parent], site.Line, fileOf[(size_t)site.File] });
		if (found != sites.end()) { siteOf[k] = found->second; }
	}
	auto lineOf = [&](const BarlineData& bar) { return source.IndexIn(siteOf[(size_t)bar.Include], bar.SourceLine); };
	for (size_t i = 0; i < lines.size(); ++i) {
		const std::string_view name = CommandName(lines[i]);
		if (const LayerMark mark = LayerMarkOf(lines[i]); mark != LayerMark::None) { layerLines_.emplace_back((int)i, mark); }
		if (name == "LAYERSTART" || name == "LOOP" || name == "IF") { blockLines_.emplace_back((int)i, true); }
		else if (name == "LAYEREND" || name == "LOOPEND" || name == "IFEND") { blockLines_.emplace_back((int)i, false); }
	}

	size_t valid = 0, used = 0;
	for (size_t b = 1; b < barlines.size(); ++b) {
		if (barlines[b].SourceLine < 0) { continue; }
		const int first = lineOf(barlines[b]);
		++used;
		if (first < 0) { continue; }
		if (first >= (int)lines.size()) { continue; }
		// 1 文字目の行に音符の文字があるか (無ければ文が読み込んだときと違う)
		if (NotePart(lines[(size_t)first]).find_first_of("0123456789,") == std::string_view::npos) { continue; }
		Measure m;
		m.barline = (int)b;
		m.firstLine = first;
		m.endLine = first;
		m.start = barlines[b].AbsTime;
		m.beat = barlines[b].Beat;
		m.spans = barlines[b].SlotSpans;
		m.branch = barlines[b].Branch;
		m.layer = barlines[b].Layer;
		bool closed = false;
		for (int i = first; i < (int)lines.size() && !closed; ++i) {
			const std::string_view name = CommandName(lines[(size_t)i]);
			if (name == "END" || name == "START") { break; }
			if (const int end = CommandEndLine(lines, i); end > i) {
				i = end; // (行をまたぐ命令: 続きの行は音符ではない)
				continue;
			}
			const std::string_view notes = NotePart(lines[(size_t)i]);
			for (const char c : notes) {
				if (c == ',') {
					closed = true;
					break;
				}
				if (IsDigit(c)) { ++m.slots; }
			}
			if (notes.find_first_of("0123456789,") != std::string_view::npos) { m.endLine = i; }
		}
		if (m.spans.size() != (size_t)m.slots) { m.spans.clear(); } // (文字の数が合わなければ、等分とみる)
		measures_.push_back(std::move(m));
		++valid;
	}
	// 半分より多く合わなければ、文が違う (使わない)
	if (valid == 0 || valid * 2 < used) {
		Clear();
		return;
	}

	byLine_.resize(measures_.size());
	for (size_t i = 0; i < measures_.size(); ++i) { byLine_[i] = (int)i; }
	std::stable_sort(byLine_.begin(), byLine_.end(), [this](int a, int b) { return measures_[(size_t)a].firstLine < measures_[(size_t)b].firstLine; });

	// 終わりの時刻: 小節の長さ (BarlineData::Length) が分かれば、頭 + 長さ (#DELAY で次の小節が前後しても、その小節の長さ。長さ 0 の小節は 0)。
	// 分からなければ、文の順で後ろにある、同じ分岐か分岐の外の小節の頭
	std::vector<bool> known(measures_.size(), false);
	for (size_t i = 0; i < measures_.size(); ++i) {
		const double length = barlines[(size_t)measures_[i].barline].Length;
		if (!std::isnan(length)) {
			measures_[i].end = measures_[i].start + length;
			known[i] = true;
		}
	}
	for (size_t k = 0; k < byLine_.size(); ++k) {
		if (known[(size_t)byLine_[k]]) { continue; }
		Measure& m = measures_[(size_t)byLine_[k]];
		std::optional<double> end;
		for (size_t n = k + 1; n < byLine_.size(); ++n) {
			const Measure& next = measures_[(size_t)byLine_[n]];
			if (m.branch != BranchType::Null && next.branch != BranchType::Null && next.branch != m.branch) { continue; }
			if (next.start >= m.start) { end = next.start; }
			break;
		}
		m.end = end ? *end : m.start;
	}
	// 分からなかったもの (最後の小節など): 前の小節と同じ長さ
	double previousLength = 2.0;
	for (size_t k = 0; k < byLine_.size(); ++k) {
		Measure& m = measures_[(size_t)byLine_[k]];
		if (m.end > m.start) { previousLength = m.end - m.start; }
		else if (!known[(size_t)byLine_[k]]) { m.end = m.start + previousLength; }
	}
}

double ChartSourceMap::Measure::TimeAt(double fraction) const {
	if (spans.empty()) { return start + (end - start) * fraction; }
	double at = fraction * (double)spans.size();
	// (文字の番号に戻す: 番号 ÷ 数 × 数 は、数によって番号よりわずかに小さくなり、前の文字の終わりの時刻 (#DELAY の前) になってしまう)
	if (const double whole = std::round(at); std::abs(at - whole) < 1e-9) { at = whole; }
	const size_t k = (size_t)std::clamp(std::floor(at), 0.0, (double)spans.size() - 1);
	const auto& [from, to] = spans[k];
	return from + (to - from) * (at - (double)k);
}

double ChartSourceMap::Measure::FractionAt(double chartTime) const {
	if (spans.empty()) { return end != start ? (chartTime - start) / (end - start) : 0.0; }
	// (文字ごとの区間のうち、いちばん近い所)
	double best = 0, bestDistance = std::numeric_limits<double>::infinity();
	for (size_t k = 0; k < spans.size(); ++k) {
		const auto& [from, to] = spans[k];
		const double u = to != from ? std::clamp((chartTime - from) / (to - from), 0.0, 1.0) : 0.0;
		const double distance = std::abs(chartTime - (from + (to - from) * u));
		if (distance < bestDistance) {
			bestDistance = distance;
			best = ((double)k + u) / (double)spans.size();
		}
	}
	return best;
}

bool ChartSourceMap::PositionOfLine(const std::vector<std::string>& lines, int line, int& barline, double& time) const {
	if (!Valid()) { return false; }
	// firstLine が line 以下の最後の小節
	auto it = std::upper_bound(byLine_.begin(), byLine_.end(), line, [this](int value, int index) { return value < measures_[(size_t)index].firstLine; });
	if (it != byLine_.begin()) {
		const Measure& m = measures_[(size_t)*(it - 1)];
		if (line <= m.endLine) {
			// 小節の中: その行より前の音符の数
			int slot = 0;
			for (const Slot& s : SlotsOf(lines, m)) {
				if (s.line >= line) { break; }
				++slot;
			}
			// 最後の文字と ',' の間に書いた命令は、次の小節の頭から効く
			// (次の小節が別の流れ (ほかの段・#LAYERSTART の範囲) なら、この小節の終わりで表す)
			if (m.slots > 0 && slot >= m.slots && it != byLine_.end()) {
				const Measure& next = measures_[(size_t)*it];
				bool same = NextLayerLine(line, next.firstLine) < 0;
				for (int i = line + 1; i < next.firstLine && same; ++i) {
					const std::string_view name = CommandName(lines[(size_t)i]);
					same = name != "N" && name != "E" && name != "M";
				}
				if (same) {
					barline = next.barline;
					time = next.start;
					return true;
				}
			}
			barline = m.barline;
			time = m.TimeAt((double)slot / (std::max)(1, m.slots));
			return true;
		}
		// 重ねる範囲の終わりに書いた命令 (次の境目が #LAYERAND・#LAYEREND): 次の小節は別の範囲なので、前の小節の終わり
		const int mark = NextLayerLine(m.endLine, it != byLine_.end() ? measures_[(size_t)*it].firstLine : (int)lines.size());
		if (mark > line && LayerMarkOf(lines[(size_t)mark]) != LayerMark::Start) {
			barline = m.barline;
			time = m.end;
			return true;
		}
	}
	if (it == byLine_.end()) { return false; }
	const Measure& next = measures_[(size_t)*it];
	barline = next.barline;
	time = next.start;
	return true;
}

bool ChartSourceMap::SlotAt(const std::vector<std::string>& lines, int line, size_t column, int& barline, int& slot) const {
	bool found = false;
	auto take = [&](const Measure& m, int index) {
		barline = m.barline;
		slot = index;
		found = true;
	};
	for (const int index : byLine_) {
		const Measure& m = measures_[(size_t)index];
		if (m.endLine < line) { continue; }
		if (m.firstLine > line && found) { break; } // (その行の最後の音符)
		std::vector<Slot> slots = SlotsOf(lines, m);
		if (slots.empty()) { slots.push_back({ m.firstLine, 0 }); } // (空の小節は、頭)
		for (size_t i = 0; i < slots.size(); ++i) {
			if (slots[i].line < line) { continue; }
			if (slots[i].line > line) {
				// その行に音符が無ければ、後ろの最初の音符
				if (!found) { take(m, (int)i); }
				return true;
			}
			take(m, (int)i);
			if (slots[i].column >= column) { return true; }
		}
	}
	if (found || byLine_.empty()) { return found; }
	// (最後の音符より後ろ)
	const Measure& last = measures_[(size_t)byLine_.back()];
	take(last, (std::max)(0, last.slots - 1));
	return true;
}

const ChartSourceMap::Measure* ChartSourceMap::MeasureAt(double chartTime, BranchType branch) const {
	for (const Measure& m : measures_) {
		if (m.branch != BranchType::Null && m.branch != branch) { continue; }
		if (chartTime >= m.Low() && chartTime < m.High()) { return &m; }
	}
	return nullptr;
}

const ChartSourceMap::Measure* ChartSourceMap::MeasureOfBarline(int barline) const {
	const auto it = std::lower_bound(measures_.begin(), measures_.end(), barline, [](const Measure& m, int value) { return m.barline < value; });
	return it != measures_.end() && it->barline == barline ? &*it : nullptr;
}

std::vector<const ChartSourceMap::Measure*> ChartSourceMap::Sequence(BranchType branch, int layer) const {
	std::vector<const Measure*> sequence;
	sequence.reserve(measures_.size());
	for (const Measure& m : measures_) {
		if (m.layer == layer && (m.branch == BranchType::Null || m.branch == branch)) { sequence.push_back(&m); }
	}
	return sequence;
}

} // namespace tmg
