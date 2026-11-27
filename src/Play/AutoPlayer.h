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
	// 次の Update で索引の読み位置を先頭からやり直す (演奏画面に入ったとき・譜面制作モードから再生するとき)
	void Restart() { indexRevision_ = -1; }

private:
	// 旧実装は全ノーツを配列の先頭から順に見ていた。何かが起こるのは
	//   - 時刻を過ぎた、まだ叩いていない普通の音符 (叩ける分岐のもの)
	//   - 連打・風船
	// だけなので、それらを集めて配列の順に並べ直し、旧実装と同じ処理を行う
	template<class Note> void UpdateFor();
	// 旧実装のループの中身 (1 ノーツ分)
	template<class Note> void ProcessNote(Note& note);
	template<class Note> void HitNote(Note& note);
	template<class Note> void HitRoll(Note& note);
	template<class Note> bool HitBalloon(Note& note); // 割れたら true

	// 小さい音符で使う手 (左右交互)
	template<class Note> void FlashMiniTaiko(bool isDon, bool both);

	bool RollIntervalElapsed() const;

	PlaySession& session_;
	const GameConfig& config_;
	const Skin& skin_;
	bool rightHand_ = false; // 旧 static LeftRightFlag

	// 叩ける分岐の時刻順の一覧ごとに、「ここより前は全部叩き終えた (もう叩かれない)」位置
	std::array<size_t, 2> doneCursor_{};
	int indexRevision_ = -1;
	std::vector<int> events_; // このティックに処理するノーツ (使い回す)
};

} // namespace tmg
