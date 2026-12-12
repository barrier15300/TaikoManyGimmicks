#pragma once
#include "Platform.h"
#include "Core/SkinMetrics.h"
#include "Core/SoundData.h"

namespace tmg {

// スキンの要素 (elems) を並べる画面
// (Pause: 演奏画面の一時停止。演奏画面の上に重ねて描く。スキンに無ければ本体が描く)
enum class SkinScreen { Title, SongSelect, Loading, Playing, Result, Pause, Count };

enum class SoundID {
	GAME_SOUND_DON,
	GAME_SOUND_KA,
	GAME_SOUND_BALLOON,
	SoundCount
};

} // namespace tmg
