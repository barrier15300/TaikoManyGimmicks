#pragma once
#include "Platform.h"
#include "Chart/ChartSource.h"
#include "Chart/ChartSyntax.h"
#include "Util/Text.h"
#include <numeric>

namespace tmg {

// 太鼓さん次郎の譜面分岐の、時間の並び (EnvironmentMode = Taikojiro)
//
// 太鼓さん次郎は、小節の頭の時刻・BPM・#DELAY を、#BRANCHSTART の後で最初に書いた段の 1 本だけ持ち、後の段もそれを使う:
//   - 後の段の #BPMCHANGE・#DELAY は効かない。最初の段の BPM の変わり目は、後の段の同じ小節の同じ位置でも効く
//   - 最初の段の小節の途中の #DELAY は、後の段の同じ小節のノーツの時刻をずらさない (次の小節の頭からずれる。表示上の停止はどの段にも効く)
//   - 後の段の #MEASURE は、最初の段の同じ小節にも同じ拍子が書いてあるときだけ、文字を置く間隔に効く (小節の頭は最初の段のまま)
//   - 分岐の後は、最初の段の終わりから続く (後の段の方が長ければ重なる)
//   確かめた方法: 太鼓さん次郎 Ver.2.92 で、段ごとに命令・小節の数・書く順を変えた譜面 (40 個) の、画面のノーツの位置を測った
// どの段にも同じ命令が書いてあって、小節の途中の #DELAY も無い分岐 (ふつうの譜面) では、段ごとに別々に読んでも同じなので使わない (Differs)。
//
// 直していない違い: 段で拍子が違うとき、次郎は文字を置く間隔の拍子も段ごとに持ち、分岐の後まで続ける。分岐の後は最初の段の拍子で置く
class JiroBranchTimeline {
public:
	// 最初の段の小節 1 つ。位置は小節の長さに対する割合 (0 が小節の頭)
	class Bar {
	public:
		struct Change {
			double at = 0;
			double bpm = 0;
		};
		double time = 0;       // 小節の頭の時刻 (秒) と、その足し算で丸めて落ちた分 (TjaChartParser::AddTime)
		double timeLow = 0;
		double bpm = 0;
		double beat = 1;
		bool measured = false; // この小節に #MEASURE が書いてある
		std::vector<Change> changes;

		// 小節の頭から位置 at までの時間 (秒。#DELAY は入れない)
		double Elapsed(double at) const { return Travel(at, false); }
		// 位置 at の手前 (at を含む) の BPM の変わり目からの時間 (無ければ小節の頭から)
		double SinceChange(double at) const { return Travel(at, true); }

	private:
		double Travel(double at, bool sinceChange) const {
			double seconds = 0, from = 0, tempo = bpm;
			for (const Change& change : changes) {
				if (change.at > at + kSamePlace) { break; }
				seconds = sinceChange ? 0 : seconds + (change.at - from) * beat * 240 / tempo;
				from = change.at;
				tempo = change.bpm;
			}
			return seconds + (at - from) * beat * 240 / tempo;
		}
	};
	static inline constexpr double kSamePlace = 1e-9;

	bool on = false;        // 今の #BRANCHSTART で使うか
	bool following = false; // 最初の段の並びを使って、後の段を読んでいるところか
	std::vector<Bar> bars;  // 最初の段の小節
	size_t bar = 0;         // 今の段の、読んでいる小節
	int slot = 0;           // 今の小節の、次に置く文字
	size_t applied = 0;     // 今の小節の、もう効かせた BPM の変わり目の数
	bool measured = false;  // 次に置く小節に #MEASURE が書いてあった

	const Bar* Current() const { return bar < bars.size() ? &bars[bar] : nullptr; }
	void EnterLane() {
		bar = 0;
		slot = 0;
		applied = 0;
		measured = false;
	}
	void Start(bool differs) {
		on = differs;
		following = false;
		bars.clear();
		EnterLane();
	}

	// #BRANCHSTART の次の行 line からの段で、時間に効く命令 (#BPMCHANGE・#DELAY・#MEASURE) か小節の数が違うか、小節の途中に #DELAY があるか。
	// 同じ段を 2 回書いた分岐 (次郎での動きを確かめていない) は、違うことにしない
	static bool Differs(const ChartSource& source, int line, int endLine) {
		std::vector<Lane> lanes;
		size_t slots = 0;
		std::vector<std::pair<size_t, std::string>> waiting; // 今の小節の (何文字目の前か, 命令)
		for (; line < endLine; ++line) {
			const std::string_view text = source.Line(line);
			if (text.find('#') != std::string_view::npos) {
				if (ChartSyntax::IsCommand(text, "#BRANCHEND") || ChartSyntax::IsCommand(text, "#BRANCHSTART")) { break; }
				for (const std::string_view name : { std::string_view("#N"), std::string_view("#E"), std::string_view("#M") }) {
					if (!ChartSyntax::IsCommand(text, name)) { continue; }
					if (std::any_of(lanes.begin(), lanes.end(), [&](const Lane& lane) { return lane.name == name[1]; })) { return false; }
					lanes.push_back({ name[1] });
					slots = 0;
					waiting.clear();
				}
				for (const std::string_view name : { std::string_view("#BPMCHANGE"), std::string_view("#DELAY"), std::string_view("#MEASURE") }) {
					if (!lanes.empty() && ChartSyntax::IsCommand(text, name)) { waiting.emplace_back(slots, Text::Trim(std::string(text))); }
				}
				continue;
			}
			if (lanes.empty()) { continue; }
			for (const char c : text) {
				if (c >= '0' && c <= '9') { ++slots; }
				if (c != ',') { continue; }
				for (auto& [at, command] : waiting) {
					const size_t common = (std::max)(size_t(1), std::gcd(at, slots));
					lanes.back().commands.push_back({ lanes.back().bars, at / common, at == 0 ? 1 : slots / common, std::move(command) });
				}
				waiting.clear();
				++lanes.back().bars;
				slots = 0;
				break;
			}
		}
		return lanes.size() > 1 && std::any_of(lanes.begin(), lanes.end(), [&](const Lane& lane) {
			return lane.bars != lanes.front().bars || lane.commands != lanes.front().commands ||
				std::any_of(lane.commands.begin(), lane.commands.end(), [](const Command& command) { return command.at != 0 && command.text.starts_with("#DELAY"); });
		});
	}

private:
	struct Command {
		size_t bar = 0, at = 0, of = 1; // 何小節目の、at / of の位置か
		std::string text;
		bool operator==(const Command&) const = default;
	};
	struct Lane {
		char name = 0;
		size_t bars = 0;
		std::vector<Command> commands;
	};
};

} // namespace tmg
