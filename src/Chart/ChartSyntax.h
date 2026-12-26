#pragma once
#include "Platform.h"
#include "Util/Text.h"

namespace tmg {

class Localization;

// 譜面テキストの解析で複数箇所から使う小物
class ChartSyntax {
public:
	ChartSyntax() = delete;

	// TJA 形式の複素数スクロール "#SCROLL a+bi" / "#SCROLL a-bi" を実部・虚部の文字列に分ける。
	// 符号の解釈は呼び出し側ごとに異なる (旧実装の挙動をそのまま残すため) ので、ここでは文字列のまま返す。
	struct ComplexScroll {
		bool plus = false;  // 実部と虚部の間の演算子が '+' か
		std::string real;
		std::string imag;
	};
	// 該当しない ('+' も '-' も無い等) 場合は nullopt
	static std::optional<ComplexScroll> SplitComplexScroll(const std::string& line);

	// .tja の数の引数 (数字・'.'・'+'・'-' だけを拾って読む。読めなければ std::invalid_argument)。
	// "inf"・"-inf" ("infinity" も。大文字小文字は問わない) は無限 (OpenTaiko の #SUDDEN が読む)
	static double TjaReal(const std::string& text);
	// .tja の複素数の引数 "a+bi"・"a-bi"・"bi"・"i"・"a" (OpenTaiko の ParseComplex と同じ形。#JPOSSCROLL の距離)。
	// first: 実部、second: 虚部 (どちらも TjaReal で読む)
	static std::pair<double, double> TjaComplex(const std::string& text);

	// line が命令 name で始まるか。直後が英大文字か '_' なら別の命令 (例: "#N" と "#NOTESPAWN") とみなす
	static bool IsCommand(std::string_view line, std::string_view name);

	// 行の先頭の命令の名前 ("#SCROLL 2" なら "#SCROLL"。'#' と、その後の英大文字・'_')。命令の行でなければ空
	static std::string_view CommandName(std::string_view line) {
		return Head(line, [](char c) { return (c >= 'A' && c <= 'Z') || c == '_'; });
	}
	// 小文字も名前に含めたもの ("#barlineon" なら "#barlineon"、"#BRANCHSTARTp,0,0" なら "#BRANCHSTARTp")
	static std::string_view CommandLetters(std::string_view line) {
		return Head(line, [](char c) { return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_'; });
	}

	// 譜面エディターが行の命令を見分けるときの名前: 前の空白を飛ばし、読み込みと同じ所で切る ("#BPMCHANGE180" なら "#BPMCHANGE")。
	// '#' の後ろが英大文字・'_' でなければ、小文字も含めたところ (書きかけの命令など)。命令の行でなければ空
	static std::string_view LineCommand(std::string_view line) {
		const size_t start = line.find_first_not_of(" \t");
		if (start == std::string_view::npos) { return {}; }
		line.remove_prefix(start);
		const std::string_view name = CommandName(line);
		return name.size() > 1 ? name : CommandLetters(line);
	}

	// TMG 形式 "#CMD(a, b(c, d), e)" の括弧内をトップレベルの ',' で分割する (旧 GetStringData)
	static std::vector<std::string> Arguments(const std::string& line);
	// 命令の括弧の中を、丸ごと 1 つの引数として読む (歌詞の文など、コンマも中身のもの)
	static std::string WholeArgument(const std::string& line);

	// "a~b~c" を数式として評価した列にする (旧 GetGradationData)
	static std::vector<double> GradationValues(const std::string& text, const Localization& lang);

	// 開き括弧の数 - 閉じ括弧の数
	static int OpenParentheses(std::string_view text) {
		int depth = 0;
		for (char c : text) {
			if (c == '(') { ++depth; }
			else if (c == ')') { --depth; }
		}
		return depth;
	}

	// .tmg の命令の括弧の中は改行してもよい: 括弧が閉じるまで、後ろの行を命令の続きとして読む。
	// first 行目の命令 (text) の続きの、最後の行の番号を返す (続きが無ければ first)。
	//   lineAt(i): i 行目の文 (コメントを除いたもの)。end: 見てよい行の終わり (その手前まで)
	// 続きと分かるときだけ続きにする (行の終わりか次の行の始めが ( , ~ や演算子・閉じ括弧)。
	// 0.6.6α の譜面には括弧を閉じ忘れた命令 ("(0,(240/145)/40") があり、次のノーツの行まで飲み込まないように。
	// 読み込み (TmgChartParser) と譜面エディター (ChartSourceMap) で同じ決まりを使う: 続きの行の数字や , は、音符ではない
	template<class LineAt>
	static int CommandEndLine(std::string_view text, int first, int end, LineAt&& lineAt) {
		auto continues = [](char c) { return std::string_view("(,~+-*/%^").find(c) != std::string_view::npos; };
		int last = first;
		int depth = OpenParentheses(text);
		std::string_view current = Text::TrimView(text); // (つなげた文の終わり)
		while (depth > 0 && last + 1 < end) {
			const std::string_view next = Text::TrimView(lineAt(last + 1));
			// (次の行の始めの「,」は空の小節の行と見分けられないので、続きの印にしない)
			const bool joined = (!current.empty() && continues(current.back())) ||
				(!next.empty() && std::string_view("~+-*/%^)").find(next.front()) != std::string_view::npos);
			if (!joined || next.empty() || next.front() == '#') { break; }
			++last;
			depth += OpenParentheses(next);
			current = next;
		}
		return last;
	}

private:
	// '#' と、その後の belongs(文字) の続くところ
	template<class Belongs>
	static std::string_view Head(std::string_view line, Belongs&& belongs) {
		if (line.empty() || line.front() != '#') { return {}; }
		size_t end = 1;
		while (end < line.size() && belongs(line[end])) { ++end; }
		return line.substr(0, end);
	}
};

// 命令名 → 処理 の表 (BaseTaikoProject の handler マップに相当)
//   行の先頭に一致する命令のうち、いちばん長い名前のものを選ぶ ("#BARLINEOFF" と "#BARLINE..." など)
template<class Parser>
class CommandTable {
public:
	using Handler = void (Parser::*)(const std::string& line);
	struct Match {
		Handler handler = nullptr;
		size_t nameLength = 0; // 引数の始まり (エラー位置の表示用)
	};

	void Add(std::string name, Handler handler) {
		entries_.push_back({ std::move(name), handler });
		std::stable_sort(entries_.begin(), entries_.end(), [](const Entry& a, const Entry& b) { return a.name.size() > b.name.size(); });
		// 表引きの準備: 名前がすべて "#" + 英大文字 なら、行の先頭の「"#" + 英大文字・'_' の並び」がそのまま命令名になる
		// (IsCommand は「名前の直後が英大文字・'_' でない」ことを求めるので、それより短い名前や長い名前には一致しない)
		byName_.clear();
		tokenLookup_ = true;
		for (size_t i = 0; i < entries_.size(); ++i) {
			const std::string& n = entries_[i].name;
			bool simple = n.size() >= 2 && n[0] == '#';
			for (size_t k = 1; k < n.size() && simple; ++k) { simple = n[k] >= 'A' && n[k] <= 'Z'; }
			tokenLookup_ = tokenLookup_ && simple;
			byName_.emplace(n, i); // (同じ名前なら先に並んだもの = 線形探索で先に一致するもの)
		}
	}

	std::optional<Match> Find(std::string_view line) const {
		if (tokenLookup_) {
			const std::string_view name = ChartSyntax::CommandName(line);
			if (name.empty()) { return std::nullopt; }
			const auto it = byName_.find(std::string(name));
			if (it == byName_.end()) { return std::nullopt; }
			const Entry& entry = entries_[it->second];
			return Match{ entry.handler, entry.name.size() };
		}
		for (const auto& entry : entries_) {
			if (ChartSyntax::IsCommand(line, entry.name)) {
				return Match{ entry.handler, entry.name.size() };
			}
		}
		return std::nullopt;
	}

private:
	struct Entry {
		std::string name;
		Handler handler = nullptr;
	};
	std::vector<Entry> entries_;
	std::unordered_map<std::string, size_t> byName_;
	bool tokenLookup_ = false;
};

} // namespace tmg
