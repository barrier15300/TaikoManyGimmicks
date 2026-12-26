#pragma once
#include "Platform.h"
#include "Chart/ChartTypes.h"

namespace tmg {

class ChartData;
class CourseInfo;

// 太鼓さん大次郎の再現 (EnvironmentMode = Taikodaijiro) の点数。
//
// 確かめた方法: 太鼓さん大次郎の録画 13 本の得点を読み取り、最後の得点まで、どの 1 打の点もこの決まりで合う
// (「推定」と書いたところは、録画に例が無い)。
//
// 音符 (コンボは、この 1 打を入れた数):
//   良 = (基本点 + 差 × 段) × (大音符なら 2) × (ゴーゴーの中に書いた音符なら 1.2)。10 点に満たない端数は、最後に切り捨てる。
//   基本点 + 差 × 段 が 10 の倍数でなければ、倍率を掛ける前にも切り捨てる (推定)。
//   可は、その半分 (推定。10 点に満たない端数は切り捨て)。
//   基本点は SCOREINIT:、差は SCOREDIFF:。段は SCOREMODE: で決まり、書いていなければ 2
//     2 (新配点): コンボ 10 から 1、30 から 2、50 から 4、100 から 8。ほかに、100 コンボごとに 10000 点 (倍率は掛からない)
//     1 (旧配点): コンボ 10 ごとに 1 つ増えて、100 から 10
//     0: コンボ 200 から 1 (推定)
//
// 連打・風船・くす玉 (コンボは増えない。ゴーゴーの中なら 1.2 倍):
//   連打の 1 打は 100 点、大連打は 200 点 (旧配点は 300 点と 360 点。360 点は推定)。
//   風船・くす玉の 1 打は 300 点。割った 1 打は、その代わりに 5000 点 (くす玉は、割るのが遅いと 1000 点。PopsEarly)
//
// SCOREINIT: に数の無い譜面:
//   - 値が空の行がある ("SCOREINIT:"。0 と、数として読めない値も同じにしてある): 天井点を、分岐の外と #M の音符で分ける (Share)。
//     見えるだけで叩けない音符 (ダミー) も数えるので、ダミーが多いほど 1 打の点が下がる
//   - 行が無い: 基本点 = 1,000,000 ÷ (分岐の外と #M の音符の数。ダミーも)、差 = その 1/4。
//     コンボ 100 からは 3 倍になるので、本家との違いの表にある「合計約 300 万点を、共通と達人の音符で割る」に合う
//     (推定。録画は無い。合計が約 300 万点になるのは、音符が 400 個くらいより多い譜面だけなので、
//     コンボに関係なく、どの 1 打も 3,000,000 ÷ 音符の数、という読み方もできる。DaijiroTests の T8 で分かる)
//   - どちらも、分岐の外と #M に音符が 1 つも無ければ、#N (それも無ければ #E) の音符で分ける (推定)
//   - SCOREMODE:0 なら、どちらの場合も、基本点と差は 1000 (推定。音符の数では変わらない)
class DaijiroScoring {
public:
	DaijiroScoring() = default;
	// ノーツ・分岐・風船の打数がそろった譜面と、そのコースのヘッダーから決める
	DaijiroScoring(const ChartData& chart, const CourseInfo& course);

	// 音符を良 (ok なら可) で叩いた点。combo: この 1 打を入れたコンボの数
	int Hit(long combo, const TJANoteData& note, bool ok) const;
	// 連打の 1 打の点
	int RollHit(const TJANoteData& note) const;
	// 風船・くす玉の 1 打の点。popped: 割れた、early: 早く割れた
	int BalloonHit(const TJANoteData& note, bool popped, bool early) const;
	// くす玉 (風船も) を時刻 now (秒) に割ると、早いほうの点になるか
	static bool PopsEarly(const ChartData& chart, const TJANoteData& note, double now);

	// (決まった値。確かめる道具が読む)
	int Mode() const { return mode_; }
	double Init() const { return init_; }
	double Diff() const { return diff_; }

private:
	// 差を何回足すか
	int Step(long combo) const;
	// 天井点を音符で分けて、基本点と差を決める
	void Share(const ChartData& chart, const CourseInfo& course);
	// 天井点
	static double Ceiling(const CourseInfo& course);
	// 分岐の外と、段 shared の連打・風船・くす玉のうち叩けるものを、オートで叩いた点
	double RollPoints(const ChartData& chart, BranchType shared) const;

	int mode_ = 2;     // SCOREMODE:
	double init_ = 0;  // 基本点
	double diff_ = 0;  // 差
};

} // namespace tmg
