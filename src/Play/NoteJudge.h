#pragma once
#include "Platform.h"
#include "Config/KeyConfig.h"

namespace tmg {

class GameConfig;
class Skin;
class PlaySession;

// 太鼓を叩いたときの判定 (旧 TJANoteHit / TMGNoteHit / ChartNoteHitProc)
class NoteJudge {
public:
	NoteJudge(PlaySession& session, const GameConfig& config, const Skin& skin)
		: session_(session), config_(config), skin_(skin) {}

	// 打面を叩いた (ミニ太鼓の演出 + 判定)
	void OnDrumHit(DrumPad pad);

private:
	// 音を鳴らし、先頭から順に判定できるノーツを探す
	//
	// 旧実装は全ノーツを配列の先頭から順に TryHit し、良/可/不可が付いたところで止めていた。
	// TryHit で何かが起こるのは「判定幅の中の叩けるノーツ」と「連打・風船」だけなので、
	//   1. 判定幅の中のノーツを時刻順の索引で探し、条件を満たすもののうち配列でいちばん前のもの (= 旧実装で止まるノーツ) を求める
	//   2. それより前にある連打・風船と、そのノーツだけを配列の順に TryHit する
	// とすれば、旧実装と同じノーツに同じ順で同じ処理が行われる。
	// (重ねた譜面と太鼓さん大次郎の再現では、「前」は配列でなく時刻で決める。NoteIndex::Before)
	template<class Note> void HitNotes(bool isDon);
	// 判定幅の中で、判定するノーツ (いちばん前のもの)。無ければ -1
	template<class Note> int FindJudgedNote(bool isDon) const;
	template<class Note> bool CanJudge(const Note& item, bool isDon) const;
	// 1 ノーツを判定する。良/可/不可が付いたら true (そこで探索終了)
	template<class Note> bool TryHit(Note& note, bool isDon);

	PlaySession& session_;
	const GameConfig& config_;
	const Skin& skin_;
	std::vector<int> events_; // 1 回の判定で TryHit するノーツ (使い回す)
};

} // namespace tmg
