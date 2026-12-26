#pragma once
#include "Test.h"
#include "Chart/ChartData.h"
#include "Chart/ChartLint.h"
#include "Chart/ChartReadOptions.h"
#include "Util/Localization.h"

namespace tmg::tests {

// 試験の譜面を、ファイルを作らずに読む (ゲームの読み込みと同じ解析)。
// 時刻は曲の頭から (読み込みが曲の前に足す空白 (ChartData::BlankTime) は除く)
class ChartReader {
public:
	enum class Format { Tja, Tmg };

	// 音符 1 つ (.tja と .tmg を同じ形で比べる)
	class Note {
	public:
		double time = 0;
		char type = '0';
		double x = 0, y = 0; // スクロール (画面の向き)
		BranchType lane = BranchType::Null;
		bool operator==(const Note&) const = default;
	};
	// 時刻と段のある命令
	class Event {
	public:
		double time = 0;
		std::string text;
		BranchType lane = BranchType::Null;
		bool operator==(const Event&) const = default;
	};

	explicit ChartReader(Format format) : format_(format) {}

	ChartReadOptions options;

	// ヘッダー (BPM 120・4 拍子) と #START・#END を付けた譜面の文
	std::string Whole(std::string_view body) const {
		const char* arguments = format_ == Format::Tmg ? "()" : "";
		return std::format("TITLE:test\nBPM:120\nOFFSET:0\nCOURSE:Oni\nLEVEL:8\n#START{}\n{}#END{}\n", arguments, body, arguments);
	}
	// 譜面の本体 body を読む (読めなければ、試験を違ったことにする)
	ChartData Read(TestRun& run, std::string_view body, std::source_location at = std::source_location::current()) const { return ReadWhole(run, Whole(body), at); }
	ChartData ReadWhole(TestRun& run, const std::string& text, std::source_location at = std::source_location::current()) const {
		ChartData chart;
		const ChartResult<void> result = ChartLint::ParseCourse(Path(), text, options, lang_, 3, chart, 1);
		run.Check((bool)result, result ? std::string() : "譜面を読めない: " + result.Error().Describe(lang_), at);
		return chart;
	}
	// 書き方を確かめる (譜面エディターの確かめと同じ)。エラーの行 (1 から。読めれば 0)
	int ErrorLine(std::string_view body, ChartNotices* notices = nullptr) const {
		const std::optional<ChartDiagnosis> error = ChartLint::Check(Path(), Whole(body), options, lang_, nullptr, nullptr, notices);
		return error ? error->line : 0;
	}

	static std::vector<Note> Notes(const ChartData& chart) {
		std::vector<Note> notes;
		chart.ForEachNoteList([&](const auto& list) {
			for (const auto& note : list) {
				if (note.Type >= '1' && note.Type <= '9') { notes.push_back({ note.AbsTime - chart.BlankTime, note.Type, note.Scroll, note.Scrolli, note.IsBranch }); }
			}
		});
		return notes;
	}
	static std::vector<Event> Barlines(const ChartData& chart) { // 見える小節線
		return Events(chart, [](const auto& note) { return note.Barline ? std::string("小節線") : std::string(); });
	}
	static std::vector<Event> GoGo(const ChartData& chart) {
		return Events(chart, [](const auto& note) { return note.GOGOFlag == GOGOTime::Null ? std::string() : std::format("ゴーゴー {}", (int)note.GOGOFlag); });
	}
	static std::vector<Event> Lyrics(const ChartData& chart) {
		return Events(chart, [&](const auto& note) { return note.LyricChangeFlag ? "歌詞 " + chart.LyricText(note.LyricIndex) : std::string(); });
	}

private:
	template<class F>
	static std::vector<Event> Events(const ChartData& chart, F&& describe) {
		std::vector<Event> events;
		chart.ForEachNoteList([&](const auto& list) {
			for (const auto& note : list) {
				const std::string text = describe(note);
				if (!text.empty()) { events.push_back({ note.AbsTime - chart.BlankTime, text, note.IsBranch }); }
			}
		});
		return events;
	}
	std::string Path() const { return format_ == Format::Tmg ? "test.tmg" : "test.tja"; } // (このファイルは読まない。形式を決めるだけ)

	Format format_;
	Localization lang_;
};

} // namespace tmg::tests
