#pragma once
#include "Platform.h"

namespace tmg {

class GameConfig;
class Skin;
class PlaySession;

// オートプレイ (旧 PlayingProcess 内の AutoPlayFlag 部分)
class AutoPlayer {
public:
	AutoPlayer(PlaySession& session, const GameConfig& config, const Skin& skin)
		: session_(session), config_(config), skin_(skin) {}

	void Update();
	// 次の Update で索引の読み位置を先頭からやり直す (演奏画面に入ったとき・譜面制作モードから再生するとき・手で叩いている間)。
	// from: 途中から再生するときの、始めた時刻 (次の Update はその少し後なので、その間に始まる連打も、始まりから数えられるように)
	void Restart(std::optional<double> from = std::nullopt) {
		indexRevision_ = -1;
		rollRevision_ = -1;
		from_ = from;
	}

private:
	// 旧実装は全ノーツを配列の先頭から順に見ていた。何かが起こるのは
	//   - 時刻を過ぎた、まだ叩いていない普通の音符 (叩ける分岐のもの)
	//   - 連打・風船
	// だけなので、それらを集めて配列の順に並べ直し、旧実装と同じ処理を行う
	template<class Note> void UpdateFor();
	// 旧実装のループの中身 (1 ノーツ分)
	template<class Note> void ProcessNote(Note& note);
	template<class Note> bool TooLate(const Note& note) const;
	template<class Note> void HitNote(Note& note);
	template<class Note> void HitRoll(Note& note);
	template<class Note> bool HitBalloon(Note& note); // 割れたら true

	// 小さい音符で使う手 (左右交互)
	template<class Note> void FlashMiniTaiko(bool isDon, bool both);

	bool RollIntervalElapsed() const;

	// 太鼓さん大次郎の再現: 連打・風船を 1 つずつ、始まった時刻 (途中から叩けるようになったものは、そのとき) から RollSpeed の間隔で叩く
	// (決まりは DaijiroEnvironment の「オートの連打」)。ほかの環境のように「前に叩いてから」の間隔で叩くと、打数がゲーム処理の間隔で変わる。
	// 1 回のゲーム処理で 2 打以上になる分は、音を出さずに数だけ数える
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

	std::vector<double> rollNext_; // 太鼓さん大次郎の再現: 連打・風船 (NoteIndex::RollNotes) ごとの、次に叩く時刻 (まだ叩いていなければ NaN)
	int rollRevision_ = -1;        // rollNext_ を作ったときの、譜面の版 (NoteIndex::BuildRevision)
	double lastTime_ = 0;          // 前の HitDaijiroRolls の時刻
	std::optional<double> from_;   // Restart で渡された、再生を始めた時刻 (次の Update で 1 回だけ使う)
};

} // namespace tmg
