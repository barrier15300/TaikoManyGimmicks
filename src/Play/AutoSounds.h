#pragma once
#include "Platform.h"
#include "Skin/SkinTypes.h"

namespace tmg {

class GameConfig;
class Skin;
class PlaySession;

// オートの打音を、叩く時刻ちょうどに鳴らす (演奏中だけ。録画の書き出しでは使わない)
//
// ゲーム処理の回ごとに鳴らすと、打音がその回の時刻まで遅れる (60Hz なら 0〜17 ms。音符の間隔が同じでも、打音の間隔は揃わない)。
// オートがこれから叩く時刻は分かっているので、少し先 (kAhead) までの分を、その時刻に鳴るように音の出力へ渡しておく (Skin::ReserveSe)。
//   - Plan: これから叩く分を渡す。前に渡した分のうち、叩かないことになったもの (分岐が変わった・譜面を止めたなど) は取りやめる
//   - Take: 叩いた。渡してあれば true (もう鳴っている・鳴るので、呼ぶ側は鳴らさない)
class AutoSounds {
public:
	// これから叩く 1 打
	class Hit {
	public:
		double time = 0; // 譜面上の時刻 (秒)
		SoundID sound = SoundID::GAME_SOUND_DON;
		bool roll = false; // 連打・風船の 1 打
	};

	AutoSounds(const PlaySession& session, const GameConfig& config, const Skin& skin) : session_(session), config_(config), skin_(skin) {}
	~AutoSounds() { Cancel(); }
	AutoSounds(const AutoSounds&) = delete;
	AutoSounds& operator=(const AutoSounds&) = delete;

	// 先に渡しておく長さ (実時間の秒)。ゲーム処理がこれより長く止まると、間に合わなかった分は、止まった後に鳴る
	static inline constexpr double kAhead = 0.1;

	// hits: 今より後に叩く分 (順は問わない。中で並べ替える)
	void Plan(std::vector<Hit>& hits);
	bool Take(double time, SoundID sound);
	// 渡した分を全部取りやめる (もう鳴っている音は止めない)
	void Cancel();

private:
	// 渡した 1 打
	class Pending {
	public:
		Hit hit;
		std::uint64_t reservation = 0; // 0: 鳴らさない (近すぎる連打)
	};
	// 計画した時刻と叩いた時刻が、同じものを指すか (同じ式で求めているので、足し算の端数の分だけ許す)
	static bool Same(double a, double b) { return std::abs(a - b) < 1e-5; }
	bool TooClose(double time) const;

	// 連打の音は、これより近ければ鳴らさない (実時間の秒。速い連打では、前の音が鳴り切る前に次が鳴って、うなりになる)
	static inline constexpr double kRollGap = 0.008;

	const PlaySession& session_;
	const GameConfig& config_;
	const Skin& skin_;
	std::vector<Pending> pending_;  // 時刻の順
	std::vector<double> rollTimes_; // 鳴らした・鳴らす連打の時刻 (近いものを見つけるのに使う。古いものは捨てる)
};

} // namespace tmg
