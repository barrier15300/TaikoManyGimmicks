#include "Editor/JposScrollConverter.h"

#if TMG_EDITOR

#include "Chart/ChartInfo.h"
#include "Chart/ChartLint.h"
#include "Chart/ChartSource.h"
#include "Chart/ChartSyntax.h"
#include "Editor/ChartLines.h"
#include "Editor/ChartSourceMap.h"
#include "Editor/NoteTransform.h"
#include "Util/Localization.h"
#include "Util/Text.h"
#include <algorithm>
#include <set>

namespace tmg {

namespace {

constexpr std::string_view kScroll = "#JPOSSCROLL";
constexpr double kSame = 1e-6; // 同じ時刻とみなす差 (秒)

// 書き直さない理由 (訳すのは JposScrollConverter)
constexpr const char* kNoPlace = TrKey("動きの終わりに、#JPOSEND を書ける所がありません (#LOOP・譜面分岐・重ねる範囲をまたぎます)");
constexpr const char* kOverlap = TrKey("ほかの判定枠の動きと重なっていて、1 つずつの区間に分けられません");
constexpr const char* kLoopDiffers = TrKey("#LOOP の回ごとに、動きが違います");
constexpr const char* kUnread = TrKey("読み込みで読まない所 (選ばれない #IF の枝など) にあります");
constexpr const char* kIncluded = TrKey("取り込んだファイルの中の #JPOSSCROLL は、そのままです");
constexpr const char* kTimeDiffers = TrKey("書き直すと、動きの時刻が変わります");

// 行ごとの、入っている囲み (コース・重ねる範囲・分岐の段・#LOOP・#IF の枝・取り込んだファイル)。
// #JPOSSTART と #JPOSEND は、同じ囲みの中に書く
class BlockPlaces {
public:
	explicit BlockPlaces(const ChartLines& source) {
		const int count = (int)source.lines.size();
		continued_.assign((size_t)count, false);
		enum class Kind { Course, Layer, Branch, Loop, If };
		class Open {
		public:
			Kind kind = Kind::Course;
			Place place;
		};
		std::vector<Open> now;
		int blocks = 0;
		const auto inside = [&](Kind kind) { return !now.empty() && now.back().kind == kind; };
		const auto open = [&](Kind kind, int section) { now.push_back({ kind, { ++blocks, section } }); };
		const auto close = [&](Kind kind) {
			if (inside(kind)) { now.pop_back(); }
		};
		const auto next = [&](Kind kind) {
			if (inside(kind)) { ++now.back().place.section; }
		};
		const auto put = [&](int file) {
			std::vector<Place>& places = places_.emplace_back();
			for (const Open& item : now) {
				if (item.place.section != kBefore) { places.push_back(item.place); } // (#BRANCHSTART と最初の段の間は、分岐の外と同じ)
			}
			if (file != 0) { places.push_back({ -file, 0 }); }
		};
		for (int i = 0; i < count; ++i) {
			put(source.files[(size_t)i]);
			const std::string_view name = ChartSyntax::LineCommand(source.lines[(size_t)i]);
			for (int last = ChartSourceMap::CommandEndLine(source.lines, i); i < last; ++i) { // (行をまたぐ命令)
				continued_[(size_t)i + 1] = true;
				put(source.files[(size_t)i + 1]);
			}
			if (name == "#START") {
				now.clear();
				open(Kind::Course, 0);
			}
			else if (name == "#END") { now.clear(); }
			else if (name == "#LAYERSTART") { open(Kind::Layer, 0); }
			else if (name == "#LAYERAND") { next(Kind::Layer); }
			else if (name == "#LAYEREND") { close(Kind::Layer); }
			else if (name == "#BRANCHSTART") {
				close(Kind::Branch); // (#BRANCHEND の無い分岐は、次の #BRANCHSTART で閉じる)
				open(Kind::Branch, kBefore);
			}
			else if (name == "#N" || name == "#E" || name == "#M") { next(Kind::Branch); }
			else if (name == "#BRANCHEND") { close(Kind::Branch); }
			else if (name == "#LOOP") { open(Kind::Loop, 0); }
			else if (name == "#LOOPEND") { close(Kind::Loop); }
			else if (name == "#IF") { open(Kind::If, 0); }
			else if (name == "#ELSEIF" || name == "#ELSE") { next(Kind::If); }
			else if (name == "#IFEND") { close(Kind::If); }
		}
		put(0);
	}
	// 行 a の前と行 b の前に足した行が、同じ囲みに入るか
	bool Same(int a, int b) const { return places_[(size_t)a] == places_[(size_t)b]; }
	// 行 line の入っている囲みが終わる行 (囲みを閉じるか、次の段・範囲へ移る命令。無ければ -1)
	int CloseOf(int line) const {
		const std::vector<Place>& inner = places_[(size_t)line];
		for (size_t i = (size_t)line; i + 1 < places_.size(); ++i) {
			if (places_[i] != inner) { continue; }
			const std::vector<Place>& next = places_[i + 1];
			if (next.size() < inner.size() || !std::equal(inner.begin(), inner.end(), next.begin())) { return (int)i; }
		}
		return -1;
	}
	// 命令の続きの行か (前の行から括弧が続いている。前に行を足せない)
	bool Continued(int line) const { return continued_[(size_t)line]; }

private:
	class Place {
	public:
		int block = 0;   // 囲みの番号 (取り込んだファイルなら、-ファイルの番号)
		int section = 0; // 何番目の段・範囲・枝か
		bool operator==(const Place&) const = default;
	};
	static constexpr int kBefore = -1; // #BRANCHSTART と最初の段の間
	std::vector<std::vector<Place>> places_; // 行ごと (その行の前に足した行の入る囲み)。最後に、文の終わりの分
	std::vector<bool> continued_;
};

// ファイルの文の書き換え (行はファイルの行)
class FileEdits {
public:
	class Replace {
	public:
		int endLine = 0;                // この行まで (命令が行をまたぐとき)
		std::vector<std::string> lines; // 代わりの行
	};
	class Insert {
	public:
		size_t column = 0;  // 行の途中なら、そこで行を分けて、間に入れる (0 なら、行の前)
		std::string indent; // 字下げ
		bool operator<(const Insert& other) const { return column < other.column; }
	};
	std::map<int, Replace> replaces;
	std::map<int, std::multiset<Insert>> ends; // #JPOSEND() を入れる所

	// 書き換えた文。moved: 元の行の、新しい行の番号 (消した行なら、その後の行)
	std::vector<std::string> Apply(const std::vector<std::string>& lines, std::vector<int>& moved) const {
		std::vector<std::string> out;
		out.reserve(lines.size() + ends.size() * 2);
		moved.assign(lines.size(), 0);
		for (int i = 0; i < (int)lines.size(); ++i) {
			const std::string& line = lines[(size_t)i];
			size_t cut = 0; // (ここより前は、もう書いた)
			const auto part = [&](size_t end) { // [cut, end) を 1 行にしたもの (字下げは元の行と同じ)
				const std::string text = line.substr(cut, end - cut);
				return (cut == 0 ? std::string() : line.substr(0, line.find_first_not_of(" \t"))) + (end < line.size() ? text.substr(0, text.find_last_not_of(" \t") + 1) : text);
			};
			if (const auto insert = ends.find(i); insert != ends.end()) {
				for (const Insert& end : insert->second) {
					if (end.column > cut) {
						out.push_back(part(end.column));
						cut = end.column;
					}
					out.push_back(end.indent + "#JPOSEND()");
				}
			}
			moved[(size_t)i] = (int)out.size();
			const auto replace = replaces.find(i);
			if (replace == replaces.end()) {
				out.push_back(part(line.size()));
				continue;
			}
			out.insert(out.end(), replace->second.lines.begin(), replace->second.lines.end());
			for (; i < replace->second.endLine; ++i) { moved[(size_t)i + 1] = moved[(size_t)i]; }
		}
		return out;
	}
	void Add(const FileEdits& other) {
		replaces.insert(other.replaces.begin(), other.replaces.end());
		for (const auto& [line, inserts] : other.ends) { ends[line].insert(inserts.begin(), inserts.end()); }
	}
};

// 難易度 1 つの書き直し
class CourseJob {
public:
	using Times = JposScrollConverter::Times;

	CourseJob(const ChartData& chart, const ChartLines& source, Times times) : chart_(chart), source_(source), times_(times), places_(source) {
		map_.Build(chart, source);
		Collect();
	}
	bool Empty() const { return motions_.empty() && dead_.empty(); }

	// 書き換えを決める (書き直せないと分かったものを除いて、除くものが増えなくなるまで)
	void Plan() {
		while (!TryPlan()) {}
	}
	// 書き換え (Plan の後)
	FileEdits Edits() const {
		FileEdits edits;
		const auto fileLine = [&](int line) { return source_.fileLines[(size_t)line]; };
		for (const auto& [line, edit] : edits_) {
			const std::string& text = source_.lines[(size_t)line];
			const std::string indent = text.substr(0, text.find('#'));
			const int last = LastLine(line);
			const std::string& lastText = source_.lines[(size_t)last];
			const std::string comment = lastText.substr(Text::RemoveCommentView(lastText).size());
			FileEdits::Replace replace;
			replace.endLine = fileLine(last);
			for (const std::string& command : edit.commands) { replace.lines.push_back(indent + command); }
			if (!comment.empty()) {
				if (replace.lines.empty()) { replace.lines.push_back(indent + comment); }
				else { replace.lines.front() += " " + comment; }
			}
			edits.replaces[fileLine(line)] = std::move(replace);
			if (edit.end) { edits.ends[fileLine(edit.end->line)].insert({ edit.end->column, indent }); }
		}
		return edits;
	}
	// 書き換えた文を読んだもの (after) で、区間の時刻が決めたとおりか確かめる。違うものは除く (除いたら true: もう一度 Plan から)
	bool Reject(const ChartData& after) {
		std::vector<std::pair<double, double>> regions; // (始め, 終わり)
		for (const JposRegion& region : after.JposRegions) {
			regions.emplace_back(after.TMGNoteDatas[(size_t)region.First].AbsTime, after.TMGNoteDatas[(size_t)region.Last].AbsTime);
		}
		std::ranges::sort(regions);
		bool rejected = false;
		for (Motion& motion : motions_) {
			if (motion.reason != nullptr || motion.regionEnd < motion.start) { continue; }
			constexpr double tolerance = 1e-5;
			auto at = std::ranges::lower_bound(regions, std::pair(motion.start - tolerance, -std::numeric_limits<double>::infinity()));
			while (at != regions.end() && at->first <= motion.start + tolerance && std::abs(at->second - motion.regionEnd) > tolerance) { ++at; }
			if (at == regions.end() || at->first > motion.start + tolerance) {
				motion.reason = kTimeDiffers;
				rejected = true;
			}
		}
		return rejected;
	}
	// 書き換えた文が読めなかった: エラーの行 (書き換えた文の、0 から) にいちばん近い書き換えを除く (除くものが無ければ false)
	bool RejectAt(int line, const std::vector<int>& moved) {
		int nearest = -1;
		for (const auto& [at, edit] : edits_) {
			const auto distance = [&](int candidate) { return std::abs(moved[(size_t)source_.fileLines[(size_t)candidate]] - line); };
			if (!edit.commands.empty() && (nearest < 0 || distance(at) < distance(nearest))) { nearest = at; }
		}
		if (nearest < 0) { return false; }
		for (Motion& motion : motions_) {
			if (motion.line == nearest) { motion.reason = kOverlap; }
		}
		return true;
	}

	int Converted() const { return (int)edits_.size(); }
	bool Included() const { return included_; }
	// 残したもの (ファイルの行 → 理由)
	std::map<int, const char*> Left() const {
		std::map<int, const char*> left;
		for (const Motion& motion : motions_) {
			if (motion.reason != nullptr && motion.line >= 0) { left.emplace(source_.fileLines[(size_t)motion.line], motion.reason); }
		}
		return left;
	}
	// 読んだ #JPOSSCROLL の行 (ファイルの行)
	std::set<int> Read() const {
		std::set<int> lines;
		for (const Motion& motion : motions_) {
			if (motion.line >= 0) { lines.insert(source_.fileLines[(size_t)motion.line]); }
		}
		for (const int line : dead_) { lines.insert(source_.fileLines[(size_t)line]); }
		return lines;
	}

private:
	// #JPOSSCROLL の動き 1 つ (#LOOP の中なら、回ごと)
	class Motion {
	public:
		int line = -1;      // 展開した行 (取り込んだファイルの中なら -1)
		const TMGNoteData* note = nullptr;
		double start = 0;
		double end = 0;     // 動き終わり (書いてある秒数で)
		double to = 0;      // 動き終わり (そろえた後。始めと同じなら、跳ぶ)
		double regionEnd = 0; // 書き直した区間の終わり (まだ決めていなければ、始めより前)
		const char* reason = nullptr; // 書き直さない理由
		bool Jump() const { return to <= start + kSame; }
	};
	// #JPOSEND() を入れられる所
	class End {
	public:
		double time = 0;
		int line = -1;     // この行の前 (-1 なら、#JPOSSTART のすぐ後ろ)
		size_t column = 0; // 行の途中なら、その位置
		bool SamePlace(const End& other) const { return line == other.line && column == other.column; }
	};
	class Edit {
	public:
		std::vector<std::string> commands; // 代わりの命令 (空なら、行を消す)
		std::optional<End> end;            // #JPOSEND() を入れる所 (commands の中で終わるなら、無し)
		bool operator==(const Edit& other) const {
			return commands == other.commands && end.has_value() == other.end.has_value() && (!end || end->SamePlace(*other.end));
		}
	};
	// 流れ 1 つ (段・重ねる範囲) の音符の文字 (演奏の順。空の小節は ',')
	class Slot {
	public:
		double time = 0;
		double end = 0;
		int line = 0;
		size_t column = 0;
		bool first = false; // 行の最初の音符か
		std::pair<int, size_t> At() const { return { line, column }; }
	};
	class Flow {
	public:
		std::vector<Slot> slots;
		std::vector<std::pair<double, size_t>> byTime;
	};

	int LastLine(int line) const { return ChartSourceMap::CommandEndLine(source_.lines, line); }
	bool HasNotes(int line) const {
		return !places_.Continued(line) && ChartSourceMap::NotePart(source_.lines[(size_t)line]).find_first_of("0123456789,") != std::string_view::npos;
	}

	void Collect() {
		std::set<int> live;
		for (const JposScrollSource& scroll : chart_.JposScrolls) {
			const int line = scroll.Include == 0 ? source_.IndexIn(0, scroll.Line) : -1;
			if (scroll.Note < 0) {
				if (line >= 0) { dead_.insert(line); }
				continue;
			}
			Motion motion;
			motion.line = line;
			motion.note = &chart_.TMGNoteDatas[(size_t)scroll.Note];
			motion.start = motion.note->AbsTime;
			motion.end = motion.start + (std::max)(motion.note->JPOSMotionSec, 0.0);
			if (line < 0) {
				motion.reason = kIncluded;
				included_ = true;
			}
			else { live.insert(line); }
			anyY_ = anyY_ || motion.note->JPOSMotionPx_y != 0;
			motions_.push_back(motion);
		}
		for (const JposRegion& region : chart_.JposRegions) { anyY_ = anyY_ || !region.Y.empty(); }
		std::ranges::stable_sort(motions_, {}, &Motion::start);
		// (#LOOP の回によって、効いたり効かなかったりする行)
		std::erase_if(dead_, [&](int line) {
			if (!live.contains(line)) { return false; }
			for (Motion& motion : motions_) {
				if (motion.line == line) { motion.reason = kLoopDiffers; }
			}
			return true;
		});
	}

	const Flow& FlowOf(const Motion& motion) {
		const auto [it, added] = flows_.try_emplace({ motion.note->IsBranch, motion.note->Layer });
		Flow& flow = it->second;
		if (!added) { return flow; }
		for (const ChartSourceMap::Measure* measure : map_.Sequence(motion.note->IsBranch, motion.note->Layer)) {
			const std::vector<ChartSourceMap::Slot> slots = ChartSourceMap::SlotsOf(source_.lines, *measure);
			if (slots.empty()) {
				const size_t comma = source_.lines[(size_t)measure->endLine].find(',');
				flow.slots.push_back({ measure->start, measure->end, measure->endLine, comma == std::string::npos ? 0 : comma, true });
				continue;
			}
			for (size_t k = 0; k < slots.size(); ++k) {
				const double count = (double)slots.size();
				const auto [from, to] = measure->spans.empty()
					? std::pair(measure->TimeAt((double)k / count), measure->TimeAt((double)(k + 1) / count)) : measure->spans[k];
				flow.slots.push_back({ from, to, slots[k].line, slots[k].column, k == 0 || slots[k - 1].line != slots[k].line });
			}
		}
		for (size_t i = 0; i < flow.slots.size(); ++i) { flow.byTime.emplace_back(flow.slots[i].time, i); }
		std::ranges::sort(flow.byTime);
		return flow;
	}

	// 行 line の前の、前の音符の行までの間で、motion の命令と同じ囲みに入る、いちばん前の行 (無ければ -1)
	int InsertLine(const Motion& motion, int line) const {
		int best = -1;
		for (int at = line; at > LastLine(motion.line); --at) {
			if (places_.Same(at, motion.line) && !places_.Continued(at)) { best = at; }
			if (HasNotes(at - 1)) { break; }
		}
		return best;
	}

	// motion の区間の終わりにできる所を、演奏の順に。時刻が until 以上のものが 1 つ見つかるまで
	std::vector<End> EndsOf(const Motion& motion, double until) {
		std::vector<End> ends{ End{ motion.start } };
		const Flow& flow = FlowOf(motion);
		// 命令の付いた音符
		std::optional<size_t> first;
		for (auto it = std::ranges::lower_bound(flow.byTime, std::pair(motion.start - kSame, (size_t)0)); it != flow.byTime.end() && it->first <= motion.start + kSame; ++it) {
			if (flow.slots[it->second].line > motion.line && (!first || it->second < *first)) { first = it->second; }
		}
		if (!first) { return ends; } // (囲みの終わりに書いてある: 後ろの音符は、囲みの外か、#LOOP の次の回)
		const int close = places_.CloseOf(motion.line);
		const auto reached = [&] { return ends.back().time >= until - kSame; };
		size_t k = *first + 1;
		for (std::pair<int, size_t> furthest = flow.slots[*first].At(); k < flow.slots.size() && !reached(); ++k) {
			const Slot& slot = flow.slots[k];
			if ((close >= 0 && slot.line >= close) || slot.At() <= flow.slots[*first].At()) { break; } // (囲みから出た・#LOOP の次の回)
			if (slot.At() <= furthest) { continue; } // (間にある #LOOP の、2 回目から)
			furthest = slot.At();
			if (!slot.first) {
				if (places_.Same(slot.line, motion.line)) { ends.push_back({ slot.time, slot.line, slot.column }); }
			}
			else if (const int line = InsertLine(motion, slot.line); line >= 0) { ends.push_back({ slot.time, line, 0 }); }
		}
		if (close < 0 || reached()) { return ends; }
		// 囲みを閉じる行の前 (#LOOP・#IF なら、次の音符に付く。ほかは、囲みの最後の音符の終わりに、空白の音符が置かれる)
		const std::string_view name = ChartSyntax::LineCommand(source_.lines[(size_t)close]);
		const bool waits = name == "#LOOPEND" || name == "#ELSEIF" || name == "#ELSE" || name == "#IFEND";
		if (const int line = InsertLine(motion, close); line >= 0) { ends.push_back({ waits && k < flow.slots.size() ? flow.slots[k].time : flow.slots[k - 1].end, line, 0 }); }
		return ends;
	}

	// 同じ #BRANCHSTART の別の段なら、同時には流れない (TmgChartParser::CheckJposOverlap と同じ)
	bool Together(const Motion& a, const Motion& b) const {
		const int blockA = a.note->BranchBlock, blockB = b.note->BranchBlock;
		return blockA < 0 || blockB < 0 || blockA == blockB || chart_.BranchBlocks[(size_t)blockA].group != chart_.BranchBlocks[(size_t)blockB].group;
	}
	static bool SameFlow(const Motion& a, const Motion& b) { return a.note->BranchBlock == b.note->BranchBlock && a.note->Layer == b.note->Layer; }

	// #JPOSSTART の文
	class Axis {
	public:
		std::string keys; // 値の並び (空なら、動かさない)
	};
	static std::string StartText(const Axis& x, const Axis& y, const std::string& times) {
		std::string text = "#JPOSSTART(In, Linear, " + (x.keys.empty() ? "0" : x.keys);
		if (!y.keys.empty() || !times.empty()) { text += ", " + (y.keys.empty() ? "0" : y.keys); }
		if (!times.empty()) { text += ", " + times; }
		return text + ")";
	}
	// 書いてある値 (式のまま) の x・y。hold: 動き終わった後も、そのまま待つ区間がある
	std::pair<Axis, Axis> Written(const Motion& motion, bool hold) const {
		std::string text;
		for (int line = motion.line; line <= LastLine(motion.line); ++line) { text += Text::Trim(Text::RemoveComment(source_.lines[(size_t)line])); }
		const std::vector<std::string> args = ChartSyntax::Arguments(text);
		std::string x = TransformWriter::Number(motion.note->JPOSMotionPx_x), y = TransformWriter::Number(motion.note->JPOSMotionPx_y);
		if (args.size() == 2 || args.size() == 3) {
			x = Text::Trim(args[1]);
			y = args.size() == 3 ? Text::Trim(args[2]) : "0";
		}
		if (motion.note->JPOSDefaultPosFlag) {
			x = "Default";
			y = anyY_ ? "Default" : "0";
		}
		const auto axis = [&](const std::string& value) { return Axis{ value == "0" ? "" : hold ? "0~" + value + "~" + value : value }; };
		return { axis(x), axis(y) };
	}

	// 1 回分。書き直せないものが新しく見つかれば false
	bool TryPlan() {
		edits_.clear();
		for (const int line : dead_) { edits_[line]; }
		bool settled = true;
		const auto reject = [&](Motion& motion, const char* reason) {
			if (motion.reason != nullptr) { return; }
			motion.reason = reason;
			settled = false;
		};
		for (Motion& motion : motions_) {
			motion.regionEnd = motion.start - 1;
			motion.to = motion.end;
			if (motion.reason != nullptr || times_ == Times::Keep) { continue; }
			for (double best = std::numeric_limits<double>::infinity(); const End& end : EndsOf(motion, motion.end)) {
				if (std::abs(end.time - motion.end) > best + kSame) { continue; }
				best = std::abs(end.time - motion.end);
				motion.to = end.time;
			}
		}
		std::vector<size_t> open; // まだ動き終わっていないもの
		for (size_t i = 0; i < motions_.size(); ++i) {
			Motion& motion = motions_[i];
			if (motion.reason != nullptr) { continue; }
			std::erase_if(open, [&](size_t k) { return motions_[k].to <= motion.start + kSame; });
			std::vector<const Motion*> moving; // この区間で動いているもの
			for (const size_t k : open) {
				if (!Together(motions_[k], motion)) { continue; }
				if (!SameFlow(motions_[k], motion)) {
					reject(motions_[k], kOverlap);
					reject(motion, kOverlap);
				}
				moving.push_back(&motions_[k]);
			}
			if (!motion.Jump()) { open.push_back(i); }
			if (motion.reason != nullptr) { continue; }
			// 次の動きの始め
			const auto next = std::find_if(motions_.begin() + (std::ptrdiff_t)i + 1, motions_.end(), [&](const Motion& other) { return other.reason == nullptr && SameFlow(other, motion); });
			const double nextStart = next != motions_.end() ? next->start : std::numeric_limits<double>::infinity();
			const bool cut = nextStart < motion.to - kSame; // (動き終わる前に、次が始まる)
			if (motion.note->JPOSDefaultPosFlag && (!moving.empty() || cut)) { // (元の位置までの距離が、動きながら変わる)
				reject(motion, kOverlap);
				for (const size_t k : open) {
					if (SameFlow(motions_[k], motion)) { reject(motions_[k], kOverlap); }
				}
				if (cut) { reject(*next, kOverlap); }
				continue;
			}
			Edit edit;
			motion.regionEnd = motion.start;
			if (motion.Jump()) {
				const auto [x, y] = Written(motion, false);
				edit.commands = { StartText(x, y, {}), "#JPOSEND()" };
			}
			else { moving.push_back(&motion); }
			if (!moving.empty()) {
				double until = nextStart;
				double last = motion.start;
				for (const Motion* item : moving) { last = (std::max)(last, item->to); }
				until = (std::min)(until, last);
				if (const char* reason = PlanRegion(motion, moving, until, nextStart, edit); reason != nullptr) {
					reject(motion, reason);
					continue;
				}
			}
			const auto [at, added] = edits_.try_emplace(motion.line, edit);
			if (!added && !(at->second == edit)) { reject(motion, kLoopDiffers); }
		}
		SpreadRejects(settled);
		return settled;
	}

	// motion の始めから、動いているもの moving が until まで動く区間を、edit に足す。書けなければ、その理由
	const char* PlanRegion(Motion& motion, const std::vector<const Motion*>& moving, double until, double nextStart, Edit& edit) {
		const End end = EndsOf(motion, until).back();
		const int close = places_.CloseOf(motion.line);
		const bool chartEnds = close >= 0 && ChartSyntax::LineCommand(source_.lines[(size_t)close]) == "#END"; // (譜面の終わりの後まで動くものは、終わりまで)
		if (end.line < 0 || end.time > nextStart + kSame || (end.time < until - kSame && !chartEnds)) { return kNoPlace; }
		motion.regionEnd = end.time;
		edit.end = end;
		const double length = end.time - motion.start;
		const auto timeText = [&](double time) { return TransformWriter::Number(std::clamp((time - motion.start) / length, 0.0, 1.0)); };
		if (moving.size() == 1 && moving.front() == &motion && motion.to <= end.time + kSame) {
			// 1 つだけの動きを、終わりまで: 書いてある値をそのまま使う
			const bool hold = motion.to < end.time - kSame;
			const auto [x, y] = Written(motion, hold);
			edit.commands.push_back(StartText(x, y, hold ? "0~" + timeText(motion.to) + "~1" : std::string()));
			return nullptr;
		}
		// 重なっている分を足して、動き方の変わる所ごとにキーを並べる
		std::vector<double> times{ motion.start, end.time };
		for (const Motion* item : moving) {
			if (item->to > motion.start + kSame && item->to < end.time - kSame) { times.push_back(item->to); }
			if (item->note->JPOSDefaultPosFlag) { return kNoPlace; } // (元の位置へ戻る途中で、譜面が終わる)
		}
		std::ranges::sort(times);
		times.erase(std::unique(times.begin(), times.end(), [](double a, double b) { return b - a <= kSame; }), times.end());
		times.back() = end.time;
		const auto axis = [&](double TMGNoteData::* distance) {
			Axis result;
			bool moves = false;
			for (const double time : times) {
				double sum = 0;
				for (const Motion* item : moving) {
					const auto rate = [&](double at) { return std::clamp((at - item->start) / (item->to - item->start), 0.0, 1.0); };
					sum += (*item->note).*distance * (rate(time) - rate(motion.start));
				}
				const std::string value = TransformWriter::Number(sum);
				moves = moves || value != "0";
				result.keys += (result.keys.empty() ? "" : "~") + value;
			}
			return moves ? result : Axis();
		};
		std::string keyTimes;
		for (const double time : times) { keyTimes += (keyTimes.empty() ? "" : "~") + timeText(time); }
		edit.commands.push_back(StartText(axis(&TMGNoteData::JPOSMotionPx_x), axis(&TMGNoteData::JPOSMotionPx_y), times.size() > 2 ? keyTimes : std::string()));
		return nullptr;
	}

	// 残すものと重なる区間は、それも残す (#JPOSSCROLL と #JPOSSTART は、重ねられない)。同じ行の、#LOOP のほかの回も
	void SpreadRejects(bool& settled) {
		std::map<int, const char*> lines;
		std::vector<const Motion*> kept;
		for (const Motion& motion : motions_) {
			if (motion.reason == nullptr) { continue; }
			kept.push_back(&motion);
			if (motion.line >= 0) { lines.emplace(motion.line, motion.reason); }
		}
		for (Motion& motion : motions_) {
			if (motion.reason != nullptr) { continue; }
			const auto same = lines.find(motion.line);
			const bool overlaps = std::ranges::any_of(kept, [&](const Motion* other) {
				return Together(*other, motion) && other->start < motion.regionEnd - kSame && other->end > motion.start + kSame;
			});
			// (動いている途中に跳ぶもの)
			const bool jumps = motion.Jump() && std::ranges::any_of(kept, [&](const Motion* other) {
				return Together(*other, motion) && other->start < motion.start - kSame && other->end > motion.start + kSame;
			});
			if (!overlaps && !jumps && same == lines.end()) { continue; }
			motion.reason = same != lines.end() ? same->second : kOverlap;
			settled = false;
		}
	}

	const ChartData& chart_;
	const ChartLines& source_;
	Times times_;
	BlockPlaces places_;
	ChartSourceMap map_;
	std::map<std::pair<BranchType, int>, Flow> flows_;
	std::vector<Motion> motions_; // 始めの時刻の順
	std::set<int> dead_;          // 効いていない行 (同じ音符の前に、後でもう 1 つ書いてある。展開した行)
	std::map<int, Edit> edits_;   // (展開した行ごと)
	bool anyY_ = false;           // 縦に動くものがあるか
	bool included_ = false;       // 取り込んだファイルの中にもあるか
};

std::string Joined(const std::vector<std::string>& lines) {
	std::string text;
	for (size_t i = 0; i < lines.size(); ++i) { text += (i > 0 ? "\n" : "") + lines[i]; }
	return text;
}

} // namespace

bool JposScrollConverter::Uses(const std::vector<std::string>& lines) {
	return std::ranges::any_of(lines, [](const std::string& line) { return ChartSyntax::LineCommand(line) == kScroll; });
}

ChartResult<JposScrollConverter::Result> JposScrollConverter::Convert(const std::string& path, const std::string& text, Times times, const std::map<std::string, std::string>& texts) const {
	ChartReadOptions options = options_;
	options.RandomRate = 0; // (書いてある音符のまま読む)
	auto file = ChartSource::LoadText(path, text, ChartFormat::Tmg, &texts, ChartSource::Includes::Defer);
	if (!file) { return file.Error(); }
	auto info = ChartInfoReader().Read(*file);
	if (!info) { return info.Error(); }

	const std::vector<std::string> lines = ChartLines::SplitText(text);
	const ChartLines source = ChartLines::Expand(path, text, texts);
	Result result;
	FileEdits all;
	std::map<int, const char*> left; // (元の行ごと)
	std::set<int> read;
	std::set<int> courses;
	bool included = false;
	for (const CourseInfo& course : info->courses) {
		if (!courses.insert(course.course).second) { continue; } // (同じ難易度が 2 つあれば、読むのは後のもの)
		ChartData chart;
		if (const ChartResult<void> parsed = ChartLint::ParseCourse(path, text, options, lang_, course.course, chart, 0, &texts); !parsed) { return parsed.Error(); }
		CourseJob job(chart, source, times);
		if (job.Empty()) { continue; }
		std::vector<int> moved;
		while (true) {
			job.Plan();
			const std::string after = Joined(job.Edits().Apply(lines, moved));
			ChartData reread;
			const ChartResult<void> parsed = ChartLint::ParseCourse(path, after, options, lang_, course.course, reread, 0, &texts);
			if (!parsed) {
				if (!job.RejectAt(parsed.Error().line - 1, moved)) { return parsed.Error(); }
				continue;
			}
			if (!job.Reject(reread)) { break; }
		}
		all.Add(job.Edits());
		result.converted += job.Converted();
		included = included || job.Included();
		left.merge(job.Left());
		read.merge(job.Read());
	}
	for (int i = 0; i < (int)lines.size(); ++i) {
		if (ChartSyntax::LineCommand(lines[(size_t)i]) == kScroll && !read.contains(i)) { left.emplace(i, kUnread); }
	}
	std::vector<int> moved;
	result.text = Joined(all.Apply(lines, moved));
	for (const auto& [line, reason] : left) { result.left.push_back({ moved[(size_t)line], lang_.Tr(reason) }); }
	if (included) { result.left.push_back({ -1, lang_.Tr(kIncluded) }); }
	return result;
}

} // namespace tmg

#endif
