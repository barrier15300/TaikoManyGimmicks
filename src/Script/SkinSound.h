#pragma once
#include "Platform.h"
#include "Script/ScriptResources.h"

namespace tmg {

class SkinElements;

// スキンの要素 (Lua・WebAssembly) が鳴らす音 (load の sound)。Lua (ScriptApi) と WebAssembly (WasmElement) で共通
//   - 音量は、設定の効果音の音量 (SEVolume) に掛ける (Sound の音量を設定の音量にし、鳴らす声ごとに volume を掛ける)。
//     .tmg の #CHANGESEVOL は打音だけのもので、これには効かない
//   - 再生速度 (SongPlaySpeed) には合わせない (合わせたければ、要素が speed に game.play_speed を渡す)
//   - 録画の書き出し中は鳴らさずに SeLog に記録し、動画の音声に混ぜる (鳴っているかどうかも SeLog が決める)
// メインスレッドだけで使う。
class SkinSound {
public:
	static inline constexpr int MaxVoices = 32; // 同時に鳴らせる数の上限 (skinconfig.json の効果音と同じ)

	// 読む (relative: スキンのフォルダの中のパス。voices: 同時に鳴らせる数。1〜MaxVoices に収める)。パスがおかしければ nullptr
	static const ScriptSound* Load(SkinElements& elements, std::string_view relative, int voices);
	// 最初から鳴らす (同時に鳴らせる数を超えたら、いちばん古い声を止めて鳴らす)。
	// volume: 0〜1 (設定の効果音の音量に掛ける)。speed: 速さの倍率 (周波数に掛ける。0.01〜100)。loop: 終わったら初めに戻る
	static void Play(SkinElements& elements, const ScriptSound& sound, double volume, double speed, bool loop);
	// 鳴っている声を全部止める
	static void Stop(SkinElements& elements, const ScriptSound& sound);
	// 鳴っている声があるか
	static bool Playing(SkinElements& elements, const ScriptSound& sound);
};

} // namespace tmg
