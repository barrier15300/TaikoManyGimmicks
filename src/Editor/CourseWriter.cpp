#include "Editor/CourseWriter.h"

#if TMG_EDITOR

#include "Chart/ChartCommand.h"
#include "Chart/ChartInfo.h"
#include "Chart/ChartSyntax.h"
#include "Editor/ChartSourceMap.h"
#include "Util/Text.h"

#include <numeric>

namespace tmg {

namespace {

using Block = ChartCommand::Block;
using Part = ChartCommand::Part;

constexpr std::string_view kFollowsSong[] = {
	"#BPMCHANGE", "#TEMPOSTART", "#TEMPOEND", "#MEASURE", "#DELAY", "#BMSCROLL", "#HBSCROLL", "#GOGOSTART", "#GOGOEND", "#LYRIC", "#FORCEEND", "#RESETCOMMAND",
	"#CURVE", "#VARIABLE", "#FUNCTION", "#INCLUDE", "#IF", "#ELSEIF", "#ELSE", "#IFEND", "#LOOP", "#LOOPEND",
};
static_assert(std::ranges::all_of(kFollowsSong, [](std::string_view name) { return ChartCommand::Find(name) != nullptr; }));

bool Blank(const std::string& line) { return Text::TrimView(line).empty(); }

// 譜面の本体の行から、小節と曲に合わせる命令だけを残す。
// 譜面分岐・重ねる範囲は、後ろの時刻を決める 1 つだけにする: 分岐なら小節のある最後の段、重ねる範囲なら小節のある最初の範囲
class TimingReader {
public:
	TimingReader(const std::vector<std::string>& lines, ChartFormat format) : lines_(lines), tmg_(format == ChartFormat::Tmg) {}

	// 行 [from, to)
	std::vector<std::string> Read(int from, int to) {
		Walk(from, to);
		if (!measure_.empty()) { CloseMeasure(false); } // (コースの最後の小節に ',' が無い)
		while (!out_.empty() && Blank(out_.back())) { out_.pop_back(); }
		return std::move(out_);
	}

private:
	// 小節の中の、続けて書いてある音符の文字の数か、間の命令の行
	class Piece {
	public:
		int slots = 0;
		std::string command;
	};
	// 囲みから選んだ段 (範囲) の行 [from, to) と、囲みの次の行
	class Chosen {
	public:
		int from = 0, to = 0, next = 0;
	};

	int LastLine(int line) const { return tmg_ ? ChartSourceMap::CommandEndLine(lines_, line) : line; }

	void Walk(int from, int to) {
		for (int i = from; i < to; ++i) {
			const std::string& line = lines_[(size_t)i];
			const std::string_view name = ChartSyntax::LineCommand(line);
			if (name.empty()) {
				ReadNotes(line);
				continue;
			}
			const ChartCommand* command = ChartCommand::Find(name);
			const bool block = command != nullptr && (command->block == Block::Branch || command->block == Block::Layer);
			if (block && command->part == Part::Start) {
				if (const std::optional<Chosen> chosen = Choose(i, to, command->block)) {
					Walk(chosen->from, chosen->to);
					i = chosen->next - 1;
					continue;
				}
			}
			if (name == "#GRADATION") { ReadGradation(i, to); }
			// (段を 1 つだけ取り出せない囲みは、囲みの命令も残す)
			const int last = (std::min)(LastLine(i), to - 1);
			if (block || CourseWriter::FollowsSong(name) || (name == "#GRADATION" && gradation_)) {
				for (; i <= last; ++i) { AddCommand(lines_[(size_t)i]); }
			}
			i = last;
		}
	}

	// #GRADATION の行: BPM・変数を動かすもの (後ろの時刻が変わる) だけを残す
	void ReadGradation(int line, int to) {
		const auto part = [this](int i) {
			const std::vector<std::string> args = ChartSyntax::Arguments(Text::RemoveComment(lines_[(size_t)i]));
			return args.empty() ? std::string() : Text::Trim(args[0]);
		};
		if (part(line) != "Set") { return; }
		gradation_ = false;
		for (int i = line + 1; i < to; ++i) {
			const std::string_view name = ChartSyntax::LineCommand(lines_[(size_t)i]);
			if (name == "#GRADATION" && part(i) != "Set") { break; }
			gradation_ = gradation_ || name == "#BPMCHANGE" || name == "#VARIABLE";
		}
	}

	// start 行目から始まる囲みの、残す段 (範囲)。段の境目が #IF・#LOOP の中にあって、1 つだけを取り出せなければ nullopt
	std::optional<Chosen> Choose(int start, int to, Block block) const {
		std::optional<Chosen> found;
		int begin = start + 1, control = 0, nested = 0;
		bool measure = false;
		const auto close = [&](int end) {
			if (measure && (!found || block == Block::Branch)) { found = Chosen{ begin, end, 0 }; }
			begin = end + 1;
			measure = false;
		};
		const auto finish = [&](int end, int next) {
			close(end);
			if (!found) { found = Chosen{ next, next, 0 }; } // (どの段にも小節が無い)
			found->next = next;
			return found;
		};
		for (int i = start + 1; i < to; ++i) {
			const std::string_view name = ChartSyntax::LineCommand(lines_[(size_t)i]);
			if (name.empty()) {
				measure = measure || Text::RemoveCommentView(lines_[(size_t)i]).find(',') != std::string_view::npos;
				continue;
			}
			i = LastLine(i);
			const ChartCommand* command = ChartCommand::Find(name);
			if (command == nullptr) { continue; }
			if (command->block == Block::If || command->block == Block::Loop) {
				if (command->part == Part::Start) { ++control; }
				if (command->part == Part::End && --control < 0) { return std::nullopt; }
				if (command->part == Part::Next && control == 0) { return std::nullopt; }
			}
			if (command->block != block) { continue; }
			if (command->part == Part::Start && block == Block::Layer) {
				++nested; // (入れ子の、重ねる範囲)
				continue;
			}
			if (nested > 0) {
				if (command->part == Part::End) { --nested; }
				continue;
			}
			if (control != 0) { return std::nullopt; }
			switch (command->part) {
			case Part::Start: return finish(i, i); // (#BRANCHEND を書かずに、次の分岐を始めた)
			case Part::End: return finish(i, i + 1);
			default: close(i); break;
			}
		}
		// (終わりの命令が無い: 分岐なら、最後まで)
		return block == Block::Branch && control == 0 ? finish(to, to) : std::nullopt;
	}

	// 音符の行 (空の行・コメントだけの行も)
	void ReadNotes(const std::string& line) {
		const std::string_view body = Text::RemoveCommentView(line);
		if (body.find_first_of("0123456789,") == std::string_view::npos) {
			// (命令の行が抜けて空の行が続くところは、1 行にする)
			if (!Blank(line) || (measure_.empty() && !out_.empty() && !Blank(out_.back()))) { out_.push_back(line); }
			return;
		}
		const size_t end = body.find(',');
		const std::string_view notes = body.substr(0, end);
		const int slots = (int)std::ranges::count_if(notes, [](char c) { return c >= '0' && c <= '9'; });
		if (slots > 0) {
			if (measure_.empty() || !measure_.back().command.empty()) { measure_.emplace_back(); }
			measure_.back().slots += slots;
		}
		if (end != std::string_view::npos) { CloseMeasure(true); }
	}

	void AddCommand(const std::string& line) {
		if (measure_.empty()) { out_.push_back(line); }
		else { measure_.push_back(Piece{ 0, line }); }
	}

	// 小節を書く。間に命令が無ければ空の小節 (",")、あれば、その位置が変わらない一番少ない数の 0
	void CloseMeasure(bool comma) {
		if (measure_.size() <= 1 && comma) { out_.push_back(","); }
		else {
			int unit = 0;
			for (const Piece& piece : measure_) { unit = std::gcd(unit, piece.slots); }
			for (const Piece& piece : measure_) { out_.push_back(piece.command.empty() ? std::string((size_t)(piece.slots / unit), '0') : piece.command); }
			if (comma) {
				if (measure_.back().command.empty()) { out_.back() += ','; }
				else { out_.push_back(","); }
			}
		}
		measure_.clear();
	}

	const std::vector<std::string>& lines_;
	bool tmg_ = false;
	bool gradation_ = false;     // 今の #GRADATION を残すか
	std::vector<std::string> out_;
	std::vector<Piece> measure_; // 書いている途中の小節
};

// ヘッダーの行の名前 ("BALLOON:5" なら "BALLOON"。ヘッダーの行でなければ空)
std::string_view HeaderKey(const std::string& line) {
	const std::string_view body = Text::RemoveCommentView(line);
	const size_t colon = body.find(':');
	return colon == std::string_view::npos || !ChartSyntax::LineCommand(line).empty() ? std::string_view() : Text::TrimView(body.substr(0, colon));
}

} // namespace

bool CourseWriter::FollowsSong(std::string_view command) { return std::ranges::find(kFollowsSong, command) != std::end(kFollowsSong); }

CourseWriter::Added CourseWriter::Add(const std::vector<std::string>& lines, ChartFormat format, const std::vector<ChartLint::Course>& courses, int source, int course, Content content, const ChartLines* expanded) {
	const int count = (int)lines.size();
	const auto isEnd = [&](int line) { return line >= 0 && line < count && ChartSyntax::LineCommand(lines[(size_t)line]) == "#END"; };
	std::vector<ChartLint::Course> written; // 文に #START のあるもの (取り込むファイルの中のものを除く)
	std::ranges::copy_if(courses, std::back_inserter(written), [&](const ChartLint::Course& item) { return item.startLine >= 0 && item.endLine < count; });

	// ---- 入れる所: 並びに合う難易度の #END の後ろ。合う所が無ければ、最後の難易度の後ろ ----
	int after = written.empty() ? -1 : written.back().endLine; // (この行の後ろに入れる)
	const bool descending = std::ranges::is_sorted(written, std::ranges::greater(), &ChartLint::Course::course);
	const bool ascending = std::ranges::is_sorted(written, std::ranges::less(), &ChartLint::Course::course);
	if (descending || ascending) {
		for (size_t k = 0; k + 1 < written.size(); ++k) {
			const bool between = descending ? written[k].course > course && written[k + 1].course < course : written[k].course < course && written[k + 1].course > course;
			if (!between) { continue; }
			// (次の難易度が COURSE:・LEVEL: を書いていなければ、前の難易度の値を引き継いでいるので、間には入れない)
			bool named = false, leveled = false;
			for (int i = written[k].endLine + 1; i < written[k + 1].startLine; ++i) {
				named = named || HeaderKey(lines[(size_t)i]) == "COURSE";
				leveled = leveled || HeaderKey(lines[(size_t)i]) == "LEVEL";
			}
			if (named && leveled) { after = written[k].endLine; }
		}
	}

	Added added;
	added.line = after < 0 ? count : after + 1;
	std::vector<std::string>& out = added.lines;
	if (after >= 0 && !isEnd(after)) { out.push_back(format == ChartFormat::Tmg ? "#END()" : "#END"); } // (前の難易度に #END が無い)
	if (after >= 0 || (count > 0 && !Blank(lines.back()))) { out.emplace_back(); }

	// ---- ヘッダーと本体 ----
	const ChartLint::Course* from = source >= 0 && source < (int)courses.size() && courses[(size_t)source].startLine >= 0 && courses[(size_t)source].endLine < count ? &courses[(size_t)source] : nullptr;
	const bool copy = content == Content::Copy && from != nullptr;
	added.course.course = course;
	added.course.level = copy ? from->level : 1;
	out.push_back(std::string("COURSE:") + CourseInfo::kNames[course]);
	out.push_back("LEVEL:" + std::to_string(added.course.level));
	bool balloon = false;
	if (from != nullptr) {
		// 元の難易度のヘッダーのうち、難易度ごとのもの (ChartInfoReader)。音符で決まる値は、音符を写すときだけ
		int head = from->startLine;
		while (head > 0 && !isEnd(head - 1)) { --head; }
		for (int i = head; i < from->startLine; ++i) {
			const std::string_view key = HeaderKey(lines[(size_t)i]), name = ChartSyntax::LineCommand(lines[(size_t)i]);
			const bool notes = key == "BALLOON" || key == "SCOREINIT" || key == "SCOREDIFF";
			if (!(copy && notes) && name != "#BMSCROLL" && name != "#HBSCROLL") { continue; }
			out.push_back(lines[(size_t)i]);
			balloon = balloon || key == "BALLOON";
		}
	}
	if (!balloon) { out.push_back("BALLOON:"); }
	out.emplace_back();
	added.course.startLine = added.line + (int)out.size();
	out.push_back(format == ChartFormat::Tmg ? "#START()" : "#START");
	const size_t body = out.size();
	if (from != nullptr) {
		const bool ended = isEnd(from->endLine);
		const int first = from->startLine + 1, last = ended ? from->endLine : from->endLine + 1;
		if (copy) { out.insert(out.end(), lines.begin() + first, lines.begin() + last); }
		else {
			const bool included = expanded != nullptr && expanded->Included();
			const std::vector<std::string>& all = included ? expanded->lines : lines;
			const int begin = included ? expanded->IndexAt(0, from->startLine) + 1 : first;
			const int end = !included ? last : ended ? expanded->IndexAt(0, from->endLine) : (int)all.size();
			std::ranges::move(TimingReader(all, format).Read(begin, end), std::back_inserter(out));
		}
	}
	if (out.size() == body) { out.push_back(","); } // (譜面エディターで小節を足せるように。ChartTemplate と同じ)
	added.course.endLine = added.line + (int)out.size();
	out.push_back(format == ChartFormat::Tmg ? "#END()" : "#END");
	// (後ろに続く行とは、空の行で分ける)
	if (added.line < count && !Blank(lines[(size_t)added.line])) { out.emplace_back(); }
	return added;
}

} // namespace tmg

#endif
