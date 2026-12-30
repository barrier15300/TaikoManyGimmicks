#include "Editor/CommandRemover.h"

#if TMG_EDITOR

#include "Chart/ChartCommand.h"
#include "Chart/ChartSyntax.h"
#include "Editor/ChartLines.h"
#include "Editor/ChartSourceMap.h"
#include "Util/Text.h"

#include <deque>
#include <numeric>

namespace tmg {

namespace {

using Block = ChartCommand::Block;
using Part = ChartCommand::Part;

// 消せる命令の種類
class Group {
public:
	std::string_view first, second; // (second: 組になる命令。無ければ空)
	bool look = false;

	constexpr bool Has(std::string_view name) const { return name == first || (!second.empty() && name == second); }
};
constexpr bool Look = true, Timing = false;
constexpr Group kGroups[] = {
	{ "#SCROLL", "", Look },
	{ "#HISPEED", "", Look },
	{ "#JUDGEDELAY", "", Look },
	{ "#ANGLE", "", Look },
	{ "#SIZE", "", Look },
	{ "#COLOR", "", Look },
	{ "#ALPHA", "", Look },
	{ "#BARLINESIZE", "", Look },
	{ "#BARLINEOFF", "#BARLINEON", Look },
	{ "#NOTESPAWN", "", Look },
	{ "#SUDDEN", "", Look },
	{ "#JPOSSCROLL", "", Look },
	{ "#JPOSSTART", "#JPOSEND", Look },
	{ "#BPMCHANGE", "", Timing },
	{ "#TEMPOSTART", "#TEMPOEND", Timing },
	{ "#MEASURE", "", Timing },
	{ "#DELAY", "", Timing },
	{ "#BMSCROLL", "#HBSCROLL", Timing },
	{ "#GOGOSTART", "#GOGOEND", Timing },
	{ "#LYRIC", "", Timing },
	{ "#DUMMYSTART", "#DUMMYEND", Timing },
	{ "#CHANGESEVOL", "", Timing },
	{ "#SECTION", "", Timing },
	{ "#LEVELHOLD", "", Timing },
	{ "#FORCEEND", "", Timing },
	{ "#RESETCOMMAND", "", Timing },
};
// 名前を作る命令と、中の命令が無くなれば消す命令
constexpr std::string_view kNames[] = { "#VARIABLE", "#FUNCTION", "#CURVE" };
constexpr std::string_view kGradation = "#GRADATION";

constexpr const Group* GroupOf(std::string_view name) {
	for (const Group& group : kGroups) {
		if (group.Has(name)) { return &group; }
	}
	return nullptr;
}
constexpr bool MakesName(std::string_view name) { return std::ranges::find(kNames, name) != std::end(kNames); }
// 譜面の形を決めるので、消さない命令
constexpr bool Shapes(const ChartCommand& command) {
	return command.name == "#INCLUDE" || (command.block != Block::None && command.block != Block::Tempo && command.block != Block::Jpos);
}
static_assert(std::ranges::all_of(ChartCommand::All(), [](const ChartCommand& command) {
	return (GroupOf(command.name) != nullptr) + MakesName(command.name) + (command.name == kGradation) + Shapes(command) == 1;
}), "命令を足したら、kGroups (消せる命令) にも足してください");

bool IsDigit(char c) { return c >= '0' && c <= '9'; }
bool IsWordStart(char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_'; }

// 文の中の名前 (英字で始まる語)
template<class Use>
void ForEachWord(std::string_view text, Use&& use) {
	for (size_t i = 0; i < text.size();) {
		if (!IsWordStart(text[i])) {
			// (数の後ろの英字 (1e5) は名前ではない)
			if (IsDigit(text[i])) { while (i < text.size() && (IsDigit(text[i]) || IsWordStart(text[i]) || text[i] == '.')) { ++i; } }
			else { ++i; }
			continue;
		}
		size_t end = i;
		while (end < text.size() && (IsWordStart(text[end]) || IsDigit(text[end]))) { ++end; }
		use(text.substr(i, end - i));
		i = end;
	}
}

// 命令の行 (括弧の中で改行していれば、続きの行も)
class Command {
public:
	int first = 0, last = 0;
	std::string_view name;
	std::string text; // コメントを除いて、続きの行をつないだもの
	bool inside = false;  // 範囲の中か
	bool removed = false;
};

// 音符に効き続ける値を決める命令の、値の名前 (同じ名前の命令は、後のものが前のものを置き換える)。続く値の無い命令なら空
constexpr std::string_view StateKey(std::string_view name) {
	constexpr std::string_view kStates[] = { "#SCROLL", "#HISPEED", "#JUDGEDELAY", "#ANGLE", "#SIZE", "#COLOR", "#ALPHA", "#BARLINESIZE", "#BARLINEOFF", "#NOTESPAWN", "#SUDDEN",
		"#BPMCHANGE", "#MEASURE", "#GOGOSTART", "#LYRIC", "#DUMMYSTART", "#CHANGESEVOL" };
	const Group* group = GroupOf(name);
	return group != nullptr && std::ranges::find(kStates, group->first) != std::end(kStates) ? group->first : std::string_view();
}
// #RESETCOMMAND で元に戻らない値か
constexpr bool SurvivesReset(std::string_view key) { return key == "#GOGOSTART" || key == "#CHANGESEVOL"; }

// 命令の引数 (比べるため: 空白と、外側の括弧を除く)
std::string Argument(const std::string& line) {
	std::string text = line.substr(ChartSyntax::LineCommand(line).size());
	std::erase_if(text, [](char c) { return c == ' ' || c == '\t'; });
	if (text.size() >= 2 && text.front() == '(' && text.back() == ')') { text = text.substr(1, text.size() - 2); }
	return text;
}

// 何も書かないときと同じ値か
bool IsDefault(std::string_view key, const std::vector<std::string>& value) {
	if (value.empty()) { return true; }
	if (value.size() > 1) { return false; }
	const std::string_view name = ChartSyntax::LineCommand(value[0]);
	if (key == "#BARLINEOFF" || key == "#GOGOSTART" || key == "#DUMMYSTART") { return name != key; }
	const std::string argument = Argument(value[0]);
	if (key == "#SCROLL" || key == "#HISPEED" || key == "#SIZE") { return argument == "1"; }
	if (key == "#JUDGEDELAY" || key == "#NOTESPAWN") { return argument == "Init"; }
	if (key == "#ANGLE") { return argument == "0"; }
	if (key == "#ALPHA") { return argument == "255"; }
	if (key == "#COLOR") { return argument == "255,255,255"; }
	if (key == "#MEASURE") { return argument == "4/4" || argument == "1"; }
	if (key == "#LYRIC") { return argument.empty(); }
	return false;
}

// 命令を前から順に読んで、音符に効いている値を追う
class StateWalk {
public:
	class State {
	public:
		std::map<std::string_view, std::vector<std::string>> values;
		std::set<std::string_view> unsure; // #IF の中で決まった値 (どの枝を通るかは、文だけでは分からない)

		std::vector<std::string> Of(std::string_view key) const {
			const auto found = values.find(key);
			return found != values.end() ? found->second : std::vector<std::string>();
		}
	};
	State state;
	bool inSet = false;       // #GRADATION(Set) と (Start) の間か
	bool inGradation = false; // #GRADATION(Set) と (End) の間か
	std::vector<std::string> loopNames;      // 今いる #LOOP の、回数の名前 (無ければ空の文)
	std::set<std::string, std::less<>> allLoopNames;

	void Read(const Command& command) {
		const std::string_view name = command.name;
		const ChartCommand* info = ChartCommand::Find(name);
		if (info != nullptr && info->block != Block::None && ReadBlock(command, *info)) { return; }
		if (name == kGradation) {
			ReadGradation(command);
			return;
		}
		if (name == "#RESETCOMMAND") {
			std::erase_if(state.values, [&](const auto& value) { return !SurvivesReset(value.first) && !(value.first == "#BPMCHANGE" && !tempo_.empty()); });
			std::erase_if(state.unsure, [](std::string_view key) { return !SurvivesReset(key); });
			gradation_.clear();
			inSet = inGradation = false;
			return;
		}
		const std::string_view key = StateKey(name);
		if (key.empty()) { return; }
		if (inSet) {
			gradation_[key] = PickValues(command.text, false);
			Apply(key, PickValues(command.text, true));
			return;
		}
		Apply(key, command.text);
	}

private:
	class Layer {
	public:
		State start;
		std::optional<State> firstEnd;
	};
	class If {
	public:
		State start;
		std::set<std::string_view> touched; // どれかの枝が決めた値
	};

	void Apply(std::string_view key, const std::string& line) {
		std::vector<std::string>& value = state.values[key];
		if (key != "#NOTESPAWN") {
			value = { line };
			state.unsure.erase(key);
			return;
		}
		// Spawn と Vanish は両方が効く。Init はどちらもやめる
		const auto mode = [](const std::string& text) {
			const std::vector<std::string> args = ChartSyntax::Arguments(text);
			return args.empty() ? std::string() : Text::Trim(args[0]);
		};
		const std::string now = mode(line);
		if (now == "Init" || now == "0") {
			value.clear();
			state.unsure.erase(key);
		}
		else { std::erase_if(value, [&](const std::string& old) { return mode(old) == now; }); }
		value.push_back(line);
	}

	bool ReadBlock(const Command& command, const ChartCommand& info) {
		switch (info.block) {
		case Block::Chart:
			state = State();
			inSet = inGradation = false;
			branch_.reset();
			layers_.clear();
			ifs_.clear();
			gradation_.clear();
			tempo_.clear();
			break;
		case Block::Branch: // どの段も、分岐の始まりの値から。分岐の後は、最後に書いた段の続き
			if (info.part == Part::Start) { branch_ = state; }
			if (info.part == Part::Next && branch_) { state = *branch_; }
			if (info.part == Part::End) { branch_.reset(); }
			break;
		case Block::Layer: // 2 つ目からの範囲は、始まりの値から。後は、1 つ目の範囲の続き
			if (info.part == Part::Start) { layers_.push_back({ state, std::nullopt }); }
			if (layers_.empty()) { break; }
			if (info.part == Part::Next) {
				if (!layers_.back().firstEnd) { layers_.back().firstEnd = state; }
				state = layers_.back().start;
			}
			if (info.part == Part::End) {
				if (layers_.back().firstEnd) { state = std::move(*layers_.back().firstEnd); }
				layers_.pop_back();
			}
			break;
		case Block::Tempo: // 後の BPM は、並びの最後の値
			if (info.part == Part::Start) {
				const std::vector<std::string> args = ChartSyntax::Arguments(command.text);
				tempo_ = args.size() >= 3 ? Pick(args[2], false) : std::string();
			}
			if (!tempo_.empty()) { Apply("#BPMCHANGE", "#BPMCHANGE(" + tempo_ + ")"); }
			if (info.part == Part::End) { tempo_.clear(); }
			break;
		case Block::If:
			if (info.part == Part::Start) { ifs_.push_back({ state, {} }); }
			if (info.part == Part::Start || ifs_.empty()) { break; }
			for (const auto& [key, value] : state.values) {
				if (ifs_.back().start.Of(key) != value) { ifs_.back().touched.insert(key); }
			}
			if (info.part == Part::Next) { state = ifs_.back().start; }
			else {
				state.unsure.merge(ifs_.back().touched);
				ifs_.pop_back();
			}
			break;
		case Block::Loop:
			if (info.part == Part::Start) {
				const std::vector<std::string> args = ChartSyntax::Arguments(command.text);
				loopNames.push_back(args.size() >= 2 ? Text::Trim(args[1]) : std::string());
				allLoopNames.insert(loopNames.back());
			}
			else if (!loopNames.empty()) { loopNames.pop_back(); }
			break;
		default: break;
		}
		return true;
	}

	// 終わったら、最後の値になる
	void ReadGradation(const Command& command) {
		const std::vector<std::string> args = ChartSyntax::Arguments(command.text);
		const std::string part = args.empty() ? std::string() : Text::Trim(args[0]);
		if (part == "Set") {
			inSet = inGradation = true;
			gradation_.clear();
		}
		if (part == "Start") { inSet = false; }
		if (part == "End") {
			for (const auto& [key, line] : gradation_) { Apply(key, line); }
			gradation_.clear();
			inGradation = false;
		}
	}

	// 値の並び "a~b~c" の、初めか最後の値
	static std::string Pick(const std::string& text, bool head) {
		int depth = 0;
		size_t start = 0;
		for (size_t i = 0; i < text.size(); ++i) {
			if (text[i] == '(') { ++depth; }
			if (text[i] == ')') { --depth; }
			if (text[i] != '~' || depth != 0) { continue; }
			if (head) { return Text::Trim(text.substr(0, i)); }
			start = i + 1;
		}
		return Text::Trim(text.substr(start));
	}
	// 命令の引数の、値の並びを 1 つの値にしたもの
	static std::string PickValues(const std::string& line, bool head) {
		std::string text(ChartSyntax::LineCommand(line));
		const std::vector<std::string> args = ChartSyntax::Arguments(line);
		for (size_t i = 0; i < args.size(); ++i) { text += (i == 0 ? "(" : ", ") + Pick(args[i], head); }
		return text + (args.empty() ? "()" : ")");
	}

	std::optional<State> branch_;
	std::vector<Layer> layers_;
	std::vector<If> ifs_;
	std::map<std::string_view, std::string> gradation_; // 今の #GRADATION の、終わりの値
	std::string tempo_;                                 // 今の #TEMPOSTART の、終わりの BPM (囲みの外なら空)
};

// 範囲を整える
class Cleaner {
public:
	// expanded: lines の #INCLUDE を展開したもの (取り込むファイルの命令も値を変えるので、後ろに書く値を調べるときに読む。無ければ nullptr)
	Cleaner(const std::vector<std::string>& lines, ChartFormat format, int first, int last, const ChartLines* expanded = nullptr)
		: lines_(lines), expanded_(expanded != nullptr && expanded->Included() ? expanded : nullptr), tmg_(format == ChartFormat::Tmg) {
		first_ = std::clamp(first, 0, (int)lines.size());
		last_ = std::clamp(last, first_ - 1, (int)lines.size() - 1);
		commandAt_.assign(lines.size(), -1);
		for (int i = 0; i < (int)lines.size(); ++i) {
			const std::string_view name = ChartSyntax::LineCommand(lines[(size_t)i]);
			if (name.size() < 2) { continue; } // (命令の名前の無い '#' だけの行は、そのまま残す)
			commands_.push_back(CommandOf(lines, i));
			i = commands_.back().last;
			std::fill(commandAt_.begin() + commands_.back().first, commandAt_.begin() + i + 1, (int)commands_.size() - 1);
		}
		// 音符の行: #START〜#END の中だけ (ヘッダーの数字は音符ではない)。#START の無い文 (取り込むためのファイル) なら全部
		notes_.assign(lines.size(), false);
		bool reading = !HasStart(commands_);
		for (int i = 0; i < (int)lines.size(); ++i) {
			if (const int at = commandAt_[(size_t)i]; at >= 0) { ReadChartEdge(commands_[(size_t)at], reading); }
			else { notes_[(size_t)i] = reading && HasNotes(lines[(size_t)i]); }
		}
		// 範囲の端が命令の途中なら、その命令の終わりまでを範囲にする
		if (first_ <= last_) {
			if (const int at = commandAt_[(size_t)first_]; at >= 0) { first_ = commands_[(size_t)at].first; }
			if (const int at = commandAt_[(size_t)last_]; at >= 0) { last_ = commands_[(size_t)at].last; }
		}
		for (Command& command : commands_) { command.inside = command.first >= first_ && command.last <= last_; }
	}

	std::vector<CommandRemover::Kind> Kinds() const {
		std::vector<CommandRemover::Kind> kinds;
		for (const bool look : { true, false }) {
			for (const Group& group : kGroups) {
				if (group.look != look) { continue; }
				const int count = (int)std::ranges::count_if(commands_, [&](const Command& command) { return command.inside && group.Has(command.name); });
				if (count == 0) { continue; }
				std::string label(group.first);
				if (!group.second.empty()) { (label += "・") += group.second; }
				kinds.push_back({ std::string(group.first), std::move(label), look, count });
			}
			if (!look) { continue; }
			const int unknown = (int)std::ranges::count_if(commands_, [](const Command& command) { return command.inside && ChartCommand::Find(command.name) == nullptr; });
			if (unknown > 0) { kinds.push_back({ "", "", true, unknown }); }
		}
		return kinds;
	}

	CommandRemover::Result Clean(const CommandRemover::Options& options) {
		Choose(options);
		if (options.keepAfter) { FindLostValues(); }
		RemoveUnused(options);
		Write(options);
		return std::move(result_);
	}

private:
	// #GRADATION の 1 組 (commands_ の番号。無ければ -1)
	class Gradation {
	public:
		int set = -1, start = -1, end = -1;
	};

	// 譜面を読む順の、命令と音符の行 (取り込むファイルの中も)
	class Step {
	public:
		const Command* command = nullptr; // (nullptr: 音符の行)
		int line = 0;                     // この文での行 (取り込むファイルの中なら、その #INCLUDE の行)
		bool included = false;
	};

	Command CommandOf(const std::vector<std::string>& lines, int line) const {
		Command command;
		command.first = line;
		command.last = tmg_ ? ChartSourceMap::CommandEndLine(lines, line) : line;
		command.name = ChartSyntax::LineCommand(lines[(size_t)line]);
		for (int i = command.first; i <= command.last; ++i) { command.text += Text::TrimView(Text::RemoveCommentView(lines[(size_t)i])); }
		return command;
	}

	static bool HasStart(const std::vector<Command>& commands) {
		return std::ranges::any_of(commands, [](const Command& command) { return command.name == "#START"; });
	}
	static void ReadChartEdge(const Command& command, bool& reading) {
		if (ChartCommand::BlockOf(command.name) == Block::Chart) { reading = command.name == "#START"; }
	}

	static std::string GradationPart(const Command& command) {
		const std::vector<std::string> args = ChartSyntax::Arguments(command.text);
		return args.empty() ? std::string() : Text::Trim(args[0]);
	}

	// 選んだ種類の命令に印を付ける。範囲からはみ出す組は残す
	void Choose(const CommandRemover::Options& options) {
		const int count = (int)commands_.size();
		std::vector<bool> guarded((size_t)count, false);
		std::map<Block, int> open;
		std::vector<bool> paired((size_t)count, false);
		Gradation now;
		// (End の無い #GRADATION は、どこまで動くか分からないので残す)
		const auto finish = [&](int end) {
			if (now.set < 0) { return; }
			now.end = end;
			if (now.start >= 0 && now.end >= 0 && commands_[(size_t)now.set].inside && commands_[(size_t)now.end].inside) { gradations_.push_back(now); }
			else {
				for (int i = now.set; i <= (std::max)(now.set, now.start); ++i) { guarded[(size_t)i] = true; }
				if (now.end >= 0) { guarded[(size_t)now.end] = true; }
			}
			now = Gradation();
		};
		for (int i = 0; i < count; ++i) {
			const Command& command = commands_[(size_t)i];
			const Block block = ChartCommand::BlockOf(command.name);
			if (block == Block::Chart) {
				finish(-1);
				open.clear();
			}
			if (block == Block::Tempo || block == Block::Jpos) {
				const Part part = ChartCommand::Find(command.name)->part;
				if (part == Part::Start) { open[block] = i; }
				else if (const auto start = open.find(block); start != open.end()) {
					paired[(size_t)start->second] = paired[(size_t)i] = commands_[(size_t)start->second].inside && command.inside;
					open.erase(start);
				}
			}
			if (command.name == kGradation) {
				const std::string part = GradationPart(command);
				if (part == "Set") {
					finish(-1);
					now.set = i;
				}
				else if (part == "Start" && now.set >= 0) { now.start = i; }
				else if (part == "End") { finish(i); }
			}
		}
		finish(-1);

		for (int i = 0; i < count; ++i) {
			Command& command = commands_[(size_t)i];
			if (!command.inside) { continue; }
			const Group* group = GroupOf(command.name);
			const bool unknown = ChartCommand::Find(command.name) == nullptr;
			if (!unknown && group == nullptr) { continue; }
			if (!options.kinds.contains(unknown ? std::string() : std::string(group->first))) { continue; }
			const Block block = ChartCommand::BlockOf(command.name);
			if (guarded[(size_t)i] || (block != Block::None && !paired[(size_t)i])) {
				++result_.kept;
				continue;
			}
			command.removed = true;
		}
	}

	// どこからも使わなくなった名前の命令と、値を変える命令の残っていない #GRADATION を消す
	void RemoveUnused(const CommandRemover::Options& options) {
		// (名前を作るだけのファイルでは、使う所が分からないので消さない)
		const bool prune = options.unusedNames && HasStart(commands_);
		enum class Mark : char { Keep, Name, Gradation }; // Name・Gradation: 使われていると分かったら残す
		std::vector<Mark> marks(commands_.size(), Mark::Keep);
		for (const Gradation& gradation : gradations_) {
			for (const int i : { gradation.set, gradation.start, gradation.end }) {
				if (i >= 0) { marks[(size_t)i] = Mark::Gradation; }
			}
		}
		std::set<std::string, std::less<>> live;
		const auto use = [&](std::string_view text) { ForEachWord(text, [&](std::string_view word) { live.emplace(word); }); };
		std::vector<std::string> names(commands_.size());
		for (size_t i = 0; i < commands_.size(); ++i) {
			const Command& command = commands_[i];
			if (prune && command.inside && MakesName(command.name)) {
				const std::vector<std::string> args = ChartSyntax::Arguments(command.text);
				if (args.size() >= 2) { ForEachWord(args[1], [&](std::string_view word) { if (names[i].empty()) { names[i] = word; } }); }
				if (!names[i].empty()) { marks[i] = Mark::Name; }
			}
			if (marks[i] == Mark::Keep && !command.removed) { use(command.text); }
		}
		for (size_t i = 0; i < lines_.size(); ++i) {
			if (commandAt_[i] < 0) { use(Text::RemoveCommentView(lines_[i])); } // (ヘッダーの値の {式} など)
		}
		for (const auto& [at, values] : inserts_) {
			for (const std::string& line : values) { use(line); }
		}
		for (size_t i = 0; expanded_ != nullptr && i < expanded_->lines.size(); ++i) {
			if (expanded_->files[i] != 0) { use(Text::RemoveCommentView(expanded_->lines[i])); }
		}

		for (bool changed = true; changed;) {
			changed = false;
			const auto keep = [&](int i) {
				if (i < 0 || marks[(size_t)i] == Mark::Keep) { return; }
				marks[(size_t)i] = Mark::Keep;
				use(commands_[(size_t)i].text);
				changed = true;
			};
			for (size_t i = 0; i < commands_.size(); ++i) {
				if (marks[i] == Mark::Name && live.contains(names[i])) { keep((int)i); }
			}
			for (const Gradation& gradation : gradations_) {
				if (marks[(size_t)gradation.set] == Mark::Keep) { continue; }
				bool holds = false;
				for (int i = gradation.set + 1; i < gradation.start && !holds; ++i) { holds = !commands_[(size_t)i].removed && marks[(size_t)i] == Mark::Keep; }
				if (!holds) { continue; }
				for (const int i : { gradation.set, gradation.start, gradation.end }) { keep(i); }
			}
		}
		for (size_t i = 0; i < commands_.size(); ++i) { commands_[i].removed = commands_[i].removed || marks[i] != Mark::Keep; }
	}

	// 範囲の後ろの音符に効いていた値のうち、消すと変わるものを探して、書く所を決める (inserts_)
	//   範囲のすぐ後ろと、範囲の後ろにある、前の値へ戻る所 (分岐の次の段・重ねる次の範囲と、それぞれの終わり)
	void FindLostValues() {
		ReadSteps();
		StateWalk before, after;
		int i = 0;
		for (; i < (int)steps_.size() && steps_[(size_t)i].line <= last_; ++i) {
			const Command* command = steps_[(size_t)i].command;
			if (command == nullptr) { continue; }
			before.Read(*command);
			if (!command->removed) { after.Read(*command); }
		}
		insertBeforeSet_ = before.inSet;
		KeepValues(before, after, i, last_);
		for (; i < (int)steps_.size(); ++i) {
			const Step& step = steps_[(size_t)i];
			if (step.command == nullptr) { continue; }
			before.Read(*step.command);
			after.Read(*step.command);
			const ChartCommand* info = ChartCommand::Find(step.command->name);
			if (info == nullptr) { continue; }
			if (info->block == Block::Chart) { break; }
			if ((info->block == Block::Branch || info->block == Block::Layer) && info->part != Part::Start) { KeepValues(before, after, i + 1, step.included ? -1 : step.line); }
		}
	}

	void ReadSteps() {
		if (expanded_ == nullptr) {
			for (int i = 0; i < (int)lines_.size(); ++i) { i += AddStep(i); }
			return;
		}
		// 展開した行ごとの、この文での行
		const int count = (int)expanded_->lines.size();
		std::vector<int> own((size_t)count, 0);
		for (size_t site = 0; site < expanded_->includeIndex.size(); ++site) {
			size_t root = site;
			while (root > 0 && expanded_->includes[root].Parent > 0) { root = (size_t)expanded_->includes[root].Parent; }
			for (const int index : expanded_->includeIndex[site]) {
				if (index >= 0 && site > 0) { own[(size_t)index] = expanded_->includes[root].Line; }
			}
		}
		bool reading = !HasStart(commands_);
		for (int i = 0; i < count; ++i) {
			if (expanded_->files[(size_t)i] == 0) {
				const int line = expanded_->fileLines[(size_t)i];
				if (line >= (int)lines_.size()) { continue; }
				i += AddStep(line);
				if (const int at = commandAt_[(size_t)line]; at >= 0) { ReadChartEdge(commands_[(size_t)at], reading); }
				continue;
			}
			const std::string& text = expanded_->lines[(size_t)i];
			if (ChartSyntax::LineCommand(text).size() >= 2) {
				included_.push_back(CommandOf(expanded_->lines, i));
				steps_.push_back({ &included_.back(), own[(size_t)i], true });
				i = included_.back().last;
				ReadChartEdge(included_.back(), reading);
			}
			else if (reading && HasNotes(text)) { steps_.push_back({ nullptr, own[(size_t)i], true }); }
		}
	}
	// この文の行 line を steps_ に足す。その後ろに続く、同じ命令の行の数を返す
	int AddStep(int line) {
		const int at = commandAt_[(size_t)line];
		if (at < 0) {
			if (notes_[(size_t)line]) { steps_.push_back({ nullptr, line, false }); }
			return 0;
		}
		const Command& command = commands_[(size_t)at];
		steps_.push_back({ &command, command.last, false });
		return command.last - line;
	}

	// steps_ の next 番からの音符に効く値で、before (元の文) と after (消した文) で違うものを、行 line の後ろに書く (line が負なら書けない所)
	void KeepValues(const StateWalk& before, StateWalk& after, int next, int line) {
		const auto same = [](std::string_view key, const std::vector<std::string>& a, const std::vector<std::string>& b) {
			if (IsDefault(key, a) && IsDefault(key, b)) { return true; }
			return std::ranges::equal(a, b, [](const std::string& x, const std::string& y) { return ChartSyntax::LineCommand(x) == ChartSyntax::LineCommand(y) && Argument(x) == Argument(y); });
		};
		std::set<std::string_view> keys;
		for (const StateWalk* walk : { &before, static_cast<const StateWalk*>(&after) }) {
			for (const auto& [key, value] : walk->state.values) { keys.insert(key); }
		}
		std::erase_if(keys, [&](std::string_view key) { return !Reaches(key, next); });
		// 元は #RESETCOMMAND で消えていた値が残るなら、値を書いても戻らないので、もう一度 #RESETCOMMAND から書く
		// (動いている途中の #GRADATION は、#RESETCOMMAND で止まってしまうので書かない)
		const bool lostReset = std::ranges::any_of(keys, [&](std::string_view key) { return !SurvivesReset(key) && before.state.Of(key).empty() && !IsDefault(key, after.state.Of(key)); });
		const bool again = lostReset && line >= 0 && (!before.inGradation || before.inSet);
		std::vector<std::string> out;
		if (again) { out.push_back(tmg_ ? "#RESETCOMMAND()" : "#RESETCOMMAND"); }
		if (lostReset && !again) { ++result_.lost; }
		for (const std::string_view key : keys) {
			const std::vector<std::string> value = before.state.Of(key), now = after.state.Of(key);
			const bool wanted = again && !SurvivesReset(key) ? !IsDefault(key, value) : !same(key, value, now);
			if (!wanted) { continue; }
			after.state.values[key] = value;
			// (#IF で決まる値と、もう終わった #LOOP の回数の名前を使う値は、ここに書けない)
			const bool unknown = line < 0 || before.state.unsure.contains(key) || std::ranges::any_of(value, [&](const std::string& text) {
				bool closed = false;
				ForEachWord(text, [&](std::string_view word) {
					closed = closed || (before.allLoopNames.contains(word) && std::ranges::find(before.loopNames, word) == before.loopNames.end());
				});
				return closed;
			});
			if (unknown) { ++result_.lost; }
			else { out.insert(out.end(), value.begin(), value.end()); }
		}
		result_.restored += (int)out.size();
		if (!out.empty()) { inserts_[line] = std::move(out); }
	}

	// 値 key が、steps_ の next 番からの音符に効くか (前の値へ戻る所 (FindLostValues) まで。効くか分からない所まで来たら、効くとする)
	bool Reaches(std::string_view key, int next) const {
		for (size_t i = (size_t)next; i < steps_.size(); ++i) {
			if (steps_[i].command == nullptr) { return true; }
			const Command& command = *steps_[i].command;
			const ChartCommand* info = ChartCommand::Find(command.name);
			if (info == nullptr) { continue; }
			switch (info->block) {
			case Block::Chart: return false;
			case Block::Branch:
			case Block::Layer: return info->part == Part::Start;
			case Block::Tempo:
				if (key == "#BPMCHANGE") { return false; }
				break;
			case Block::Loop:
			case Block::If: return true;
			default: break;
			}
			if (command.name == "#RESETCOMMAND" && !SurvivesReset(key)) { return false; }
			if (key == "#NOTESPAWN" ? command.name == key && GradationPart(command) == "Init" : StateKey(command.name) == key) { return false; }
		}
		return false;
	}

	static bool HasNotes(const std::string& line) { return Text::RemoveCommentView(line).find_first_of("0123456789,") != std::string_view::npos; }
	static bool HasComma(const std::string& line) { return Text::RemoveCommentView(line).find(',') != std::string_view::npos; }
	static bool Blank(const std::string& line) { return Text::TrimView(line).empty(); }

	// 行 line の前で、小節が途中か
	bool MeasureOpenAt(int line) const {
		for (int i = line - 1; i >= 0; --i) {
			if (commandAt_[(size_t)i] >= 0) {
				if (ChartCommand::BlockOf(commands_[(size_t)commandAt_[(size_t)i]].name) == Block::Chart) { return false; }
				continue;
			}
			if (notes_[(size_t)i]) { return !HasComma(lines_[(size_t)i]); }
		}
		return false;
	}

	void Write(const CommandRemover::Options& options) {
		std::vector<std::string>& out = result_.lines;
		out.assign(lines_.begin(), lines_.begin() + first_);
		result_.first = first_;
		size_t setLine = 0; // 範囲の終わりが #GRADATION(Set)〜(Start) の間なら、その Set の行
		for (const Command& command : commands_) {
			if (command.first < first_ && command.name == kGradation && GradationPart(command) == "Set") { setLine = (size_t)command.first; }
		}

		int open = -1;           // つなげる音符の行 (小節の途中で終わり、後ろに残る命令が無い)
		bool cut = false;        // その後ろで命令を消した
		bool emptied = false;    // すぐ前で命令を消した
		int whole = -1;          // 今の小節が 1 行だけなら、その行
		bool inMeasure = MeasureOpenAt(first_);
		std::vector<std::string> between; // open の後ろの、空の行・コメントだけの行
		const auto flush = [&] {
			for (std::string& line : between) { out.push_back(std::move(line)); }
			between.clear();
		};
		for (int i = first_; i <= last_; ++i) {
			if (const int at = commandAt_[(size_t)i]; at >= 0) {
				const Command& command = commands_[(size_t)at];
				i = command.last;
				if (command.removed) {
					++result_.removed;
					cut = emptied = true;
					continue;
				}
				flush();
				if (command.name == kGradation && GradationPart(command) == "Set") { setLine = out.size(); }
				for (int k = command.first; k <= command.last; ++k) { out.push_back(lines_[(size_t)k]); }
				open = whole = -1;
				cut = emptied = false;
				continue;
			}
			const std::string& line = lines_[(size_t)i];
			if (!notes_[(size_t)i]) {
				if (open >= 0) { between.push_back(line); }
				else if (!(emptied && Blank(line) && (out.empty() || Blank(out.back())))) { // (命令の行が抜けて空の行が続くところは、1 行にする)
					out.push_back(line);
					emptied = false;
				}
				continue;
			}
			const bool comma = HasComma(line);
			if (open >= 0 && cut) {
				// 間のコメントだけの行は、つないだ行の前へ。空の行は除く
				std::erase_if(between, Blank);
				const int moved = (int)between.size();
				std::string joined = Join(out[(size_t)open], line);
				out.erase(out.begin() + open);
				flush();
				if (whole >= 0) { whole += moved; }
				open += moved;
				out.push_back(std::move(joined));
				++result_.joined;
			}
			else {
				flush();
				open = (int)out.size();
				whole = inMeasure ? -1 : open;
				out.push_back(line);
			}
			cut = emptied = false;
			inMeasure = !comma;
			if (!comma) { continue; }
			if (options.shorten && whole >= 0 && Shorten(out[(size_t)whole])) { ++result_.shortened; }
			open = whole = -1;
		}
		flush();

		// 後ろの音符のための値 (#GRADATION(Set)〜(Start) の間には書けないので、その前へ)
		if (const auto values = inserts_.find(last_); values != inserts_.end()) {
			out.insert(insertBeforeSet_ ? out.begin() + (std::ptrdiff_t)setLine : out.end(), values->second.begin(), values->second.end());
		}
		result_.last = (int)out.size() - 1;
		for (int i = last_ + 1; i < (int)lines_.size(); ++i) {
			out.push_back(lines_[(size_t)i]);
			if (const auto values = inserts_.find(i); values != inserts_.end()) { out.insert(out.end(), values->second.begin(), values->second.end()); }
		}
	}

	// 小節の途中で分かれた 2 行を 1 行に (コメントは後ろに並べる)
	static std::string Join(const std::string& a, const std::string& b) {
		const std::string_view left = Text::RemoveCommentView(a), right = Text::RemoveCommentView(b);
		std::string text(left.substr(0, left.find_last_not_of(" \t") + 1));
		text += Text::TrimView(right);
		for (const std::string_view comment : { std::string_view(a).substr(left.size()), std::string_view(b).substr(right.size()) }) {
			if (!Text::TrimView(comment).empty()) { (text += " ") += Text::TrimView(comment); }
		}
		return text;
	}

	// 1 行の小節の文字を、音符の位置が変わらない一番少ない数にする。変わらなければ false
	static bool Shorten(std::string& line) {
		const std::string_view body = Text::RemoveCommentView(line);
		const size_t comma = body.find(','), begin = body.find_first_of("0123456789,");
		std::string notes;
		for (const char c : body.substr(begin, comma - begin)) {
			if (IsDigit(c)) { notes += c; }
		}
		int unit = (int)notes.size();
		for (size_t i = 0; i < notes.size(); ++i) {
			if (notes[i] != '0') { unit = std::gcd(unit, (int)i); }
		}
		if (unit <= 1 && notes != "0") { return false; }
		std::string made;
		if (notes.find_first_not_of('0') != std::string::npos) {
			for (size_t i = 0; i < notes.size(); i += (size_t)unit) { made += notes[i]; }
		}
		line = line.substr(0, begin) + made + line.substr(comma);
		return true;
	}

	const std::vector<std::string>& lines_;
	const ChartLines* expanded_ = nullptr; // (取り込みがあるときだけ)
	bool tmg_ = false;
	int first_ = 0, last_ = -1;
	std::vector<Command> commands_;
	std::deque<Command> included_; // 取り込むファイルの中の命令
	std::vector<Step> steps_;
	std::vector<int> commandAt_; // 行ごとの、commands_ の番号 (命令の行でなければ -1)
	std::vector<bool> notes_;    // 行ごとの、音符 (か ,) のある行か
	std::vector<Gradation> gradations_; // 範囲に収まっているもの
	std::map<int, std::vector<std::string>> inserts_; // 行の後ろに書く、後ろの音符のための値
	bool insertBeforeSet_ = false; // 範囲のすぐ後ろの分は、#GRADATION(Set) の前へ
	CommandRemover::Result result_;
};

} // namespace

std::vector<CommandRemover::Kind> CommandRemover::Find(const std::vector<std::string>& lines, ChartFormat format, int first, int last) { return Cleaner(lines, format, first, last).Kinds(); }

CommandRemover::Result CommandRemover::Remove(const std::vector<std::string>& lines, ChartFormat format, int first, int last, const Options& options, const ChartLines* expanded) {
	return Cleaner(lines, format, first, last, expanded).Clean(options);
}

} // namespace tmg

#endif
