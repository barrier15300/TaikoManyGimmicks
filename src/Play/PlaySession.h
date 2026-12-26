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
// 譜面分岐の段の中に書いた #SECTION は、その段を通ったときだけ区切りになる。
// 時刻を過ぎただけではリセットしない (区切りの最初のノーツを早めに叩いた分が消えたり、直前のノーツの見逃しが
// 新しい区間に数えられたりしないように)。ただし分岐を決めるときは、判定時刻までの区切りをすべて済ませる (BranchDirector)
//
// 太鼓さん大次郎の再現 (EnvironmentMode = Taikodaijiro) では、区切りの時刻を過ぎた瞬間にリセットする (DaijiroBranches が Pass を呼ぶ)。
// 出来事は、いつもその瞬間の区間に数える
class BranchSections {
public:
	// 譜面から区切りの時刻を集める (演奏画面に入るとき)
	void Build(const ChartData& chart);
	// 時刻 time の出来事を分岐用の成績に数える前に呼ぶ。新しい区間に入るならリセットする。
	// 数えてよければ true (前の区間の出来事なら false)
	bool Enter(ChartData& chart, double time);

	// 太鼓さん大次郎の再現用: 区切りの数・時刻・time より前の区切りの数・区切りを 1 つ過ぎる
	size_t Count() const { return starts_.size(); }
	double StartAt(size_t index) const { return starts_[index].time; }
	size_t CountBefore(double time) const { return (size_t)(std::ranges::lower_bound(starts_, time, {}, &Start::time) - starts_.begin()); }
	void Pass(ChartData& chart) { ResetBranchScore(chart); }

private:
	class Start {
	public:
		double time = 0;
		size_t note = 0; // #SECTION が付いたノーツ
	};
	static void ResetBranchScore(ChartData& chart);
	// 区切り from から to の手前までに、今の段で通ったものがあるか
	bool Divides(const ChartData& chart, size_t from, size_t to) const;

	std::vector<Start> starts_;  // 区切り (時刻の昇順)
	size_t current_ = 0;         // 今の区間 (= 区間の出来事の時刻以下にある区切りの数)
	bool passed_ = false;        // 過ぎた瞬間にリセットする (太鼓さん大次郎の再現)
};

// 叩いている (最後に叩いた) 連打・風船 (スキンの要素が「連打!!」の数・風船の残りを出すのに使う。game.roll_count など)
class RollTally {
public:
	int note = -1;     // ノーツの番号 (ChartData の配列。まだ叩いていなければ -1)
	char type = '0';   // ノーツの種類 ('5' 連打・'6' 大連打・'7' 風船・'9' くす玉)
	int count = 0;     // そのノーツを叩いた数
	int remaining = 0; // 風船・くす玉: 残りの打数 (割れたら 0)
};

// 1 回の演奏だけの物。演奏を始めるたびに丸ごと作り直す (PlaySession::NewRun)。1 つずつ戻さないので、足した物を戻し忘れることが無い
class PlayRun {
public:
	SongSync songSync;          // 曲を鳴らし始める・曲の再生位置と演奏の時計のずれの補正・曲の終わり
	BranchSections sections;    // #SECTION による分岐用の成績の区切り
	long maxCombo = 0;          // 最大コンボ
	RollTally roll;             // 叩いている連打・風船
	// 一時停止 (演奏中の Esc)。選ぶ項目は 0: 続ける・1: やり直す・2: 選曲画面へ
	class PauseMenu {
	public:
		bool open = false;
		int cursor = 0;
		static inline constexpr int ItemCount = 3;
	};
	PauseMenu pause;
};

// 演奏に使う状態一式
class PlaySession : public PlayRun {
public:
	ChartData chart;            // 旧 CD
	AnimationTimers anim;       // 旧 AnimationTime
	HitLog hits;                // 叩いた記録
	NoteIndex index;            // ノーツの索引 (演奏画面に入るときに作る)
	PlayPerf perf;              // 処理時間 (デバッグ表示用)
	std::vector<std::int8_t> seNotes; // 音符の名前 (ノーツの番号ごと。SeNote の番号、無ければ -1。演奏画面に入るときに作る。SeNotes)

	// 1 回の演奏だけの物を、新しくする (演奏画面に入る・途中から再生する・譜面を差し替えるたび)
	void NewRun() {
		static_cast<PlayRun&>(*this) = PlayRun();
		sections.Build(chart);
	}

	// コンボを 1 つ増やす (良・可)。最大コンボも更新する
	void AddCombo() {
		++chart.Combo;
		if (chart.Combo > maxCombo) { maxCombo = chart.Combo; }
	}

	// ---- 成績を数える (手で叩いた NoteJudge・オート AutoPlayer・見逃し NoteProgress に共通。演出・音は呼ぶ側) ----
	// countBranch: 分岐用の成績 (Branch*) にも数えるか (sections.Enter の結果)。
	// どの #SECTION の区間に数えるかで分岐が変わるので、sections.Enter は呼ぶ側が今までと同じ所・同じ順で呼ぶ
	template<class Note>
	int AwardGood(const Note& note, bool countBranch) { return AwardHit(HitKind::Good, ScoreOf(note, HitKind::Good), countBranch); } // 良。足した点を返す
	template<class Note>
	int AwardOk(const Note& note, bool countBranch) { return AwardHit(HitKind::Ok, ScoreOf(note, HitKind::Ok), countBranch); }       // 可。足した点を返す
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
	// 連打の 1 打 (連打数と、叩いた時刻 time の区間の分岐用の連打数に数える)。足した点を返す
	template<class Note>
	int AwardRoll(const Note& note, double time) {
		CountRoll(time);
		const int score = ScoreOf(note, HitKind::Roll);
		AddScore(chart.Score, score);
		return score;
	}
	// 風船・くす玉を 1 打叩いた結果
	class BalloonHit {
	public:
		bool popped = false; // 割れた
		int score = 0;       // 足した点
	};
	// 風船 (ノーツの番号 index) を時刻 time に 1 打叩く: 残りの打数を減らして連打数に数える (割れた 1 打は、ちょうど 0 になったときだけ数える)
	template<class Note>
	BalloonHit AwardBalloon(int index, double time) {
		BalloonHit hit;
		const int left = --chart.NoteStates[(size_t)index].balloonLeft;
		if (left >= 0) {
			if (chart.Daijiro()) { ++chart.Roll; } // (太鼓さん大次郎の r の分岐は、風船の打数を数えない)
			else { CountRoll(time); }
		}
		hit.popped = left <= 0;
		if constexpr (std::is_same_v<Note, TJANoteData>) {
			const TJANoteData& note = chart.TJANoteDatas[(size_t)index];
			if (chart.Daijiro()) { hit.score = chart.DaijiroScore.BalloonHit(note, hit.popped, DaijiroScoring::PopsEarly(chart, note, time)); }
		}
		AddScore(chart.Score, hit.score);
		return hit;
	}

private:
	// 点を足す (とても大きい点の譜面でも、あふれて負にならないように、上限で止める)
	static void AddScore(long& total, int score) {
		total = (long)(std::min)((long long)total + score, (long long)(std::numeric_limits<long>::max)());
	}
	void CountRoll(double time) {
		++chart.Roll;
		if (sections.Enter(chart, time)) { ++chart.BranchRoll; }
	}
	int AwardHit(HitKind kind, int score, bool countBranch);
	// これから数える 1 打の点。譜面ごとに決まった点 (可は半分。連打には付かない)。
	// 太鼓さん大次郎の再現では、コンボ・大音符・ゴーゴーで変わり、連打にも付く (DaijiroScoring)
	template<class Note>
	int ScoreOf(const Note& note, HitKind kind) const {
		if constexpr (std::is_same_v<Note, TJANoteData>) {
			if (chart.Daijiro()) { return kind == HitKind::Roll ? chart.DaijiroScore.RollHit(note) : chart.DaijiroScore.Hit(chart.Combo + 1, note, kind == HitKind::Ok); }
		}
		const int good = chart.AddScore * 10;
		return kind == HitKind::Good ? good : kind == HitKind::Ok ? good / 2 : 0;
	}
};

} // namespace tmg
