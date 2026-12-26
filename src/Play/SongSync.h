#pragma once
#include "Platform.h"
#include "Core/Clock.h"

namespace tmg {

class ChartData;

// 演奏中の曲の再生 (鳴らし始め・ずれの補正・曲の終わり)
//
//   曲の位置 (譜面上の時刻。秒) = BlankTime + 再生位置 (サンプル) / 曲の元の周波数
//   ずれ (実時間の秒)            = (演奏の時計 - 曲の位置) / 再生速度   (正なら曲が遅れている)
//
// 判定・ノーツの進行の基準は演奏の時計 (ChartClock) のまま動かさず、曲のほうを時計に合わせる
// (時計を戻すと判定済みのノーツと食い違い、進めるとノーツを飛ばしてしまうため)。
//
// 鳴らし始め: 曲の頭 (BlankTime) の少し前 (kAhead) になったら、曲の頭の時刻ちょうどに鳴り始めるように、音の出力へ渡しておく
//   (過ぎてから鳴らすと、ゲーム処理の間隔の分だけ、曲の頭が切れるため)。
//   もう過ぎていて、まだ鳴らしていなければ、どれだけ遅れていても、時計の位置 ((NowTime - BlankTime) × 元の周波数) から鳴らし始める。
//   (旧実装は「BlankTime から 128ms 以内」に処理が回ったときだけ鳴らしていたので、最初のフレームが遅い・
//    ウィンドウのドラッグで処理が止まっていた、などで鳴らし損ねると、曲が鳴らないまま演奏が終わっていた)
//   譜面制作モードで途中の小節から再生するときも同じ (時計の位置から鳴る)。
// ずれの補正: ずれるのは、処理が長く止まったとき・音の出力が詰まったときなど。毎ティックは調べず kCheckInterval ごとに調べる。
//   鳴らし始めた直後・合わせた直後は再生位置が落ち着くまで調べない。音の装置が一瞬遅れただけで合わせないように、2 回続けてずれていたら合わせる。
// 曲の終わり (Finished): 曲を鳴らし始めた後、曲の終わりまで鳴って止まったら (「曲が鳴っていない」だけでは決めない)。
//   - 曲を鳴らせない (曲が無い・読めない・長さが分からない・鳴らそうとしても鳴らない) なら、譜面の時刻
//     (最後のノーツ・小節線の後。ChartData::SilentEndTime) で終わる
//   - 曲が「鳴っている」ままでも、時計が曲の終わりを kEndMargin (実時間) 過ぎたら終わりにする
//     (音声の出力を開けず、いつまでも再生中のままになる環境でも、演奏が終わるように)
//   - 曲が終わりの前に止まった (音声の出力が途切れたなど) ら、時計の位置から鳴らし直す
class SongSync {
public:
	// (演奏を始める・一時停止から続けるたびに、作り直す。まだ曲を鳴らしていない)
	SongSync() { sinceCheck_.Start(); }
	// 演奏中に毎ティック呼ぶ。threshold: 実時間で何秒ずれたら合わせるか (0 以下なら合わせない。ずれは測る)
	void Update(ChartData& chart, double playSpeed, double threshold);
	// 演奏が終わったか。silentEndTime: 曲を鳴らせないときに終わる譜面上の時刻
	bool Finished(const ChartData& chart, double silentEndTime) const;

	// 曲を鳴らせるか (曲が読めていて、周波数と長さが分かる)
	static bool Playable(const ChartData& chart);

	bool Measured() const { return measured_; }
	double Drift() const { return drift_; }      // 最後に測ったずれ (実時間の秒。正なら曲が遅れている)
	double LastCorrection() const { return lastCorrection_; } // 最後に合わせたときのずれ
	int Corrections() const { return corrections_; } // 合わせた回数
	double StartDelay() const { return startDelay_; } // 鳴らし始めたときの、曲の頭からの遅れ (譜面上の秒。曲の頭から鳴らしたなら 0)

private:
	// 時計の位置 (曲の頭からの譜面上の秒。負なら、曲の頭になってから) から鳴らす。曲の終わりを過ぎていれば鳴らさずに終わったことにする
	void PlayFrom(ChartData& chart, double elapsed);
	static double SongLength(const ChartData& chart); // 曲の長さ (譜面上の秒。Playable のときだけ)

	static inline constexpr double kAhead = 0.1;           // 曲の頭のこれだけ前 (実時間の秒) になったら、音の出力へ渡す
	static inline constexpr double kCheckInterval = 0.1;   // 調べる間隔 (秒)
	static inline constexpr double kSettle = 0.5;          // 鳴らし始めた・合わせた後、調べ直すまでの時間 (秒)
	static inline constexpr double kEndMargin = 2.0;       // 曲が鳴りやまなくても終わりにするまでの、曲の終わりからの時間 (実時間の秒)
	static inline constexpr double kEndTolerance = 1.0;    // 曲が止まったとき、曲の終わりのこれだけ手前 (実時間の秒) からは「終わりまで鳴った」とみなす

	Stopwatch sinceCheck_;
	bool started_ = false;   // 曲を鳴らし始めた
	bool ended_ = false;     // 曲の終わりまで鳴った (時計の位置が曲の終わりを過ぎていて鳴らさなかった・止めたときも)
	bool failed_ = false;    // 鳴らそうとしても鳴らなかった
	bool settling_ = false;
	bool measured_ = false;
	bool suspected_ = false; // 前に調べたとき、しきい値より大きくずれていた
	double playSpeed_ = 1;
	double drift_ = 0;
	double lastCorrection_ = 0;
	int corrections_ = 0;
	double startDelay_ = 0;
};

} // namespace tmg
