#pragma once
#include "Platform.h"
#include "Chart/ChartData.h"
#include "Chart/ChartResult.h"
#include "Chart/ChartReadOptions.h"

namespace tmg {

class Localization;

// 譜面の書き方を確かめる (譜面エディターが、書いている途中の文を裏のスレッドで読んでみる)。
// ゲームの読み込みと同じ解析 (ChartInfoReader・TjaChartParser・TmgChartParser) を、保存していない文で行う
class ChartLint {
public:
	ChartLint() = delete;
	// 文に書いてあるコース (難易度) 1 つ
	class Course {
	public:
		int course = 0;     // 0:Easy 1:Normal 2:Hard 3:Oni 4:Edit
		int level = 0;      // ★の数
		int startLine = -1; // #START の行 (path のファイルの 0 からの行。#INCLUDE 先なら -1)
		int endLine = -1;   // #END の行 (無ければ最後の行)
	};
	// path のファイルの中身を text として読む (#INCLUDE は path のフォルダから)。全部のコースを読み、最初のエラーを返す (読めれば nullopt)。
	// .tja で .tmg への書き換えが要るもの (ゲームが読むときに確かめて書き換える) は、ヘッダーまでしか確かめない。
	// どのスレッドから呼んでもよい (options・lang は読むだけ)。
	// courses: ヘッダーを読めたら、書いてあるコース (書いてある順) を入れる
	// notices: 読めたが、書き間違いかもしれない所 (知らない命令) を入れる
	// texts: #INCLUDE で取り込むファイルのうち、ファイルの代わりに読む文 (ChartSource::PathKey ごと。保存していない文)
	static std::optional<ChartDiagnosis> Check(const std::string& path, std::string text, const ChartReadOptions& options, const Localization& lang, std::optional<std::vector<Course>>* courses = nullptr, const std::map<std::string, std::string>* texts = nullptr, ChartNotices* notices = nullptr);
	// path のファイルの中身を text として、コース course (無ければ最後に書かれたコース) を chart に読む (ゲームの読み込みと同じ解析。
	// 曲の前の空白は足さない)。.tja で .tmg への書き換えが要るものは読まない (エラー)。seed: 乱数の種。どのスレッドから呼んでもよい
	static ChartResult<void> ParseCourse(const std::string& path, std::string text, const ChartReadOptions& options, const Localization& lang, int course, ChartData& chart, unsigned int seed = 0, const std::map<std::string, std::string>* texts = nullptr);
};

} // namespace tmg
