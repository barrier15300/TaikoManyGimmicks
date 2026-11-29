#pragma once
#include "Platform.h"
#include "Chart/ChartData.h"
#include "Core/Clock.h"
#include "Core/PerfMeter.h"
#include "Core/RingBuffer.h"
#include "Play/NoteIndex.h"
#include "Play/SongSync.h"

namespace tmg {

// 演出の開始時刻を記録するタイマの種類 (旧 Animation から選曲画面用を除いたもの)
enum class Anim {
	COMBOBOUNCE,
	SCOREBOUNCE,

	SCROLLFIELD_DON,
	SCROLLFIELD_KA,
	SCROLLFIELD_ROLL,
	SCROLLFIELD_HIT,

	GOGOTime,

	MINITAIKO_DON_L,
	MINITAIKO_DON_R,
	MINITAIKO_KA_L,
	MINITAIKO_KA_R,

	Branch,

	TJACreate_Motion,

	NowTime, // 現在時刻 (= ChartData::NowTime の写し)

	Count
};

// 各演出の「最後に起きた時刻」 (旧グローバル AnimationTime[])
class AnimationTimers {
public:
	// 「まだ一度も起きていない」を表す時刻
	static inline constexpr double Never = -DBL_MAX;

	double& operator[](Anim id) { return times_[(int)id]; }
	double operator[](Anim id) const { return times_[(int)id]; }

	void ResetAll() { times_.fill(Never); }

private:
	std::array<double, (int)Anim::Count> times_{};
};

// 叩いた結果の種類
enum class HitKind { Good, Ok, Bad, Roll };

// 叩いた記録 1 つ (スキンの要素の hit に渡す。爆発・判定文字などの演出は、スキンの要素がこれから作る)
class HitRecord {
public:
	HitKind kind = HitKind::Good;
	char noteType = 0; // 叩いたノーツの種類
	int score = 0;     // 加算した点
	double time = 0;   // 叩いた時刻 (演奏の時計)
};

// 叩いた記録の置き場 (新しいほうから Capacity 個。ヒープは使わない)
class HitLog {
public:
	static inline constexpr size_t Capacity = 256; // 1 フレームの間に叩く数として足りる量

	void Add(const HitRecord& hit) {
		hits_.PushBack(hit);
		++count_;
	}
	void Clear() { hits_.Clear(); }

	const RingBuffer<HitRecord, Capacity>& Hits() const { return hits_; }
	// 今までに叩いた数 (Clear しても戻らない)
	std::uint64_t Count() const { return count_; }

private:
	RingBuffer<HitRecord, Capacity> hits_;
	std::uint64_t count_ = 0;
};

// #SECTION による分岐用の成績 (ChartData::Branch*) の区切り
//
// 区切りの時刻は #SECTION が付いたノーツの時刻。分岐用の成績は、数える出来事の時刻が属する区間の分だけを持つ:
//   - 新しい区間の出来事を初めて数える瞬間 (区切りの最初のノーツを判定した瞬間など) に成績をリセットする
//   - 前の区間の出来事 (区切りの直前のノーツを後から見逃した・叩いたなど) は、分岐用の成績に数えない
// 出来事の時刻は、普通の音符ならノーツの時刻 (早く叩いても遅く叩いても同じ区間)、連打・風船なら叩いた時刻。
// 時刻を過ぎただけではリセットしない (区切りの最初のノーツを早めに叩いた分が消えたり、直前のノーツの見逃しが
// 新しい区間に数えられたりしないように)。ただし分岐を決めるときは、判定時刻までの区切りをすべて済ませる (BranchDirector)
class BranchSections {
public:
	// 譜面から区切りの時刻を集める (演奏画面に入るとき)
	void Build(const ChartData& chart);
	// 時刻 time の出来事を分岐用の成績に数える前に呼ぶ。新しい区間に入るならリセットする。
	// 数えてよければ true (前の区間の出来事なら false)
	bool Enter(ChartData& chart, double time);

private:
	template<class Note> void Collect(const std::vector<Note>& notes);
	static void ResetBranchScore(ChartData& chart);

	std::vector<double> starts_; // 区切りの時刻 (昇順)
	size_t current_ = 0;         // 今の区間 (= 区間の出来事の時刻以下にある区切りの数)
};

// 叩いている (最後に叩いた) 連打・風船 (スキンの要素が「連打!!」の数・風船の残りを出すのに使う。game.roll_count など)
class RollTally {
public:
	int note = -1;     // ノーツの番号 (ChartData の配列。まだ叩いていなければ -1)
	char type = '0';   // ノーツの種類 ('5' 連打・'6' 大連打・'7' 風船・'9' くす玉)
	int count = 0;     // そのノーツを叩いた数
	int remaining = 0; // 風船・くす玉: 残りの打数 (割れたら 0)
};

// 1 回の演奏で使う状態一式
class PlaySession {
public:
	ChartData chart;            // 旧 CD
	AnimationTimers anim;       // 旧 AnimationTime
	HitLog hits;                // 叩いた記録
	NoteIndex index;            // ノーツの索引 (演奏画面に入るときに作る)
	PlayPerf perf;              // 処理時間 (デバッグ表示用)
	SongSync songSync;          // 曲を鳴らし始める・曲の再生位置と演奏の時計のずれの補正・曲の終わり
	BranchSections sections;    // #SECTION による分岐用の成績の区切り
	long maxCombo = 0;          // 最大コンボ (演奏画面に入るときに 0 にする)
	RollTally roll;             // 叩いている連打・風船 (演奏画面に入るときに空にする)
	std::vector<std::int8_t> seNotes; // 音符の名前 (ノーツの番号ごと。SeNote の番号、無ければ -1。演奏画面に入るときに作る。SeNotes)
	// 一時停止 (演奏中の Esc)。選ぶ項目は 0: 続ける・1: やり直す・2: 選曲画面へ
	class PauseMenu {
	public:
		bool open = false;
		int cursor = 0;
		static inline constexpr int ItemCount = 3;
	};
	PauseMenu pause;

	// コンボを 1 つ増やす (良・可)。最大コンボも更新する
	void AddCombo() {
		++chart.Combo;
		if (chart.Combo > maxCombo) { maxCombo = chart.Combo; }
	}

	// ---- 成績を数える (手で叩いた NoteJudge・オート AutoPlayer・見逃し NoteProgress に共通。演出・音は呼ぶ側) ----
	// countBranch: 分岐用の成績 (Branch*) にも数えるか (sections.Enter の結果)。
	// どの #SECTION の区間に数えるかで分岐が変わるので、sections.Enter は呼ぶ側が今までと同じ所・同じ順で呼ぶ
	int AwardGood(bool countBranch); // 良。足した点を返す
	int AwardOk(bool countBranch);   // 可。足した点を返す
	void AwardBad(bool countBranch); // 不可 (叩いた・見逃した)
	// 連打・風船のノーツ note (番号) を 1 打叩いた (roll に数える。remaining: 風船の残りの打数)
	void TallyRoll(int note, char type, int remaining = 0) {
		if (roll.note != note) {
			roll = {};
			roll.note = note;
			roll.type = type;
		}
		++roll.count;
		roll.remaining = (std::max)(0, remaining);
	}
	// 連打の 1 打 (連打数と、叩いた時刻の区間の分岐用の連打数に数える)
	void CountRoll() {
		++chart.Roll;
		if (sections.Enter(chart, chart.NowTime)) { ++chart.BranchRoll; }
	}
	// 風船を 1 打叩く: 残りの打数を減らして連打数に数える (割れた 1 打は、ちょうど 0 になったときだけ数える)。割れたら true
	template<class Note>
	bool CountBalloonHit(Note& note) {
		note.BalloonCount--;
		if (note.BalloonCount <= 0) {
			if (note.BalloonCount == 0) { CountRoll(); }
			return true;
		}
		CountRoll();
		return false;
	}
};

} // namespace tmg
