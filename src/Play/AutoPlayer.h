#pragma once
#include "Platform.h"

namespace tmg {

class GameConfig;
class Skin;
class PlaySession;

// オートプレイ (旧 PlayingProcess 内の AutoPlayFlag 部分)
class AutoPlayer {
public:
	// 演奏を始めるたびに作る。
	// from: 途中から再生するときの、始めた時刻 (最初の Update はその少し後なので、その間に始まる連打も、始まりから数えられるように)
	AutoPlayer(PlaySession& session, const GameConfig& config, const Skin& skin, std::optional<double> from = std::nullopt)
		: session_(session), config_(config), skin_(skin), from_(from) {}

	void Update();
	// 手で叩いている間: 次の Update で索引の読み位置を先頭からやり直す (途中でオートに切り替えたら、そこから叩き始める)
	void Restart() {
		indexRevision_ = -1;
		rollRevision_ = -1;
		from_.reset();
		rightHand_ = false; // (小さい音符は、いつも左手から)
	}

private:
	// 旧実装は全ノーツを配列の先頭から順に見ていた。普通の音符で何かが起こるのは、時刻を過ぎた、まだ叩いていないもの (叩ける分岐のもの)
	// だけなので、それらを集めて配列の順に並べ直し、旧実装と同じ処理を行う。連打・風船は、その後でまとめて叩く (HitRolls・HitDaijiroRolls)
	template<class Note> void UpdateFor();
	// この Update で、どの時刻より前のものを叩くか。今の時刻より SameTime だけ前まで: 分岐の判定時刻とちょうど同じ時刻のものは、足し算の端数によらず、
	// 分岐を決めた後に叩く (太鼓さん大次郎の再現では、今の時刻まで)
	double Until() const;
	// 旧実装のループの中身 (普通の音符 1 つ分)
	template<class Note> void ProcessNote(Note& note);
	template<class Note> bool TooLate(const Note& note) const;
	template<class Note> void HitNote(Note& note);
	// 連打・風船を時刻 time に 1 打叩く。show: 音と演出を出す (出さなければ数だけ数える。風船が割れる音はいつも出す)
	template<class Note> void HitRoll(Note& note, double time, bool show = true);
	template<class Note> void HitBalloon(Note& note, double time, bool show = true);
	template<class Note> void ShowRollHit(bool big); // 連打・風船の 1 打の音と演出

	// 小さい音符で使う手 (左右交互)
	template<class Note> void FlashMiniTaiko(bool isDon, bool both);

	// 連打・風船。叩く時刻は譜面の時刻だけで決め、ゲーム処理の時刻は「そこまでに叩く分」を決めるのにだけ使う
	// (ゲーム処理の時刻を起点に次の間隔を数えると、端数が積もって、打数がゲーム処理の間隔で変わる)。
	// 1 回のゲーム処理で 2 打以上になる分は、音を出さずに数だけ数える
	void BeginRolls(); // 譜面が変わった・演奏を始めた (Restart の) 後の最初の Update なら、叩く時刻を初めからにする
	// 続いている連打・風船を全部いっしょに、前の 1 打から 1 / RollSpeed 秒おきに叩く (続いているものが無い間は待ち、始まったらすぐに叩く)
	// 叩く時刻が、連打の始まり・終わり、#SECTION とちょうど同じときも、足し算の端数で結果が変わらないように、SameTime より近ければ同時とみなす:
	// 同時なら、始まりと #SECTION は過ぎた後、終わりは終わった後 (叩かない)
	template<class Note> void HitRolls();
	// 連打・風船 note を、時刻 time に叩けるか
	template<class Note> bool RollOpen(const Note& note, double time) const;

	// 太鼓さん大次郎の再現: 連打・風船を 1 つずつ、始まった時刻 (途中から叩けるようになったものは、そのとき) から RollSpeed の間隔で叩く
	// (決まりは DaijiroEnvironment の「オートの連打」)
	void HitDaijiroRolls();
	void HitDaijiroRoll(int index, double& next);

	PlaySession& session_;
	const GameConfig& config_;
	const Skin& skin_;
	bool rightHand_ = false; // 旧 static LeftRightFlag

	// 叩ける分岐の時刻順の一覧ごとに、「ここより前は全部叩き終えた (もう叩かれない)」位置
	std::array<size_t, 2> doneCursor_{};
	int indexRevision_ = -1;
	std::vector<int> events_; // このティックに処理するノーツ (使い回す)

	static inline constexpr int MaxRollHitsAtOnce = 1000; // 1 回のゲーム処理で叩く数の上限 (多すぎる分は数えない)
	static inline constexpr double SameTime = 1e-6;       // (秒)
	double nextRollHit_ = 0;       // 次に叩いてよい時刻 (前の 1 打 + 間隔)
	std::vector<double> rollNext_; // 太鼓さん大次郎の再現: 連打・風船 (NoteIndex::RollNotes) ごとの、次に叩く時刻 (まだ叩いていなければ NaN)
	int rollRevision_ = -1;        // 叩く時刻を初めからにしたときの、譜面の版 (NoteIndex::BuildRevision)
	double lastTime_ = 0;          // 前の Update の時刻 (ここより前の連打・風船は、もう叩き終えた)
	std::optional<double> from_;   // 途中から再生を始めた時刻 (次の Update で 1 回だけ使う)
};

} // namespace tmg
