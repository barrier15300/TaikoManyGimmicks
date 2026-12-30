#pragma once
#include "Platform.h"
#include "Chart/ChartLint.h"
#include "Chart/ChartSource.h"
#include "Editor/ChartLines.h"

namespace tmg {

// 譜面エディター: 譜面の文に書いていない難易度 (コース) を、もう書いてある難易度から作って足す (メニューの「難易度」)
class CourseWriter {
public:
	CourseWriter() = delete;

	enum class Content {
		Timing, // 音符の無い譜面: 小節と、曲に合わせる命令 (FollowsSong) だけを写す
		Copy,   // 音符も命令も、全部写す
	};
	class Added {
	public:
		int line = 0;                   // この行の前に入れる (文の行の数なら、一番後ろ)
		std::vector<std::string> lines; // 足す行
		ChartLint::Course course;       // 足した難易度 (行は、足した後の文のもの)
	};

	// 文 lines に難易度 course を足す。courses: 書いてある難易度 (書いてある順)。source: 元にする難易度 (courses の番号。-1 なら、空の小節 1 つだけにする)。
	// expanded: 文の #INCLUDE を展開したもの (空の譜面では、取り込むファイルの中の音符も除く。無ければ #INCLUDE の行を残す)。
	// 入れる所は、書いてある難易度の並び (難しい順・やさしい順) に合わせる。ヘッダーの前には入れない
	static Added Add(const std::vector<std::string>& lines, ChartFormat format, const std::vector<ChartLint::Course>& courses, int source, int course, Content content, const ChartLines* expanded = nullptr);

	// 曲に合わせる命令か (音符が違っても同じになるもの: BPM・拍子・ゴーゴー・歌詞と、読む所を選ぶ・くり返す命令・値を元に戻す命令など)
	static bool FollowsSong(std::string_view command);
};

} // namespace tmg
