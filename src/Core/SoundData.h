#pragma once
#include "Platform.h"

namespace tmg {

// 読み込んだ音 1 つと、その読み方 (スキンの効果音・譜面の曲)
class SoundData {
public:
	Sound sound;
	int frequency = 0; // 読み込み時の周波数 (再生速度を変えるときの基準)
	std::string path;  // ファイル (録画の音声に使う)
	int volume255 = 255; // 音量 (0..255。Sound::SetVolume255 に渡した値)
	int bufferNum = 0;   // 同時に鳴らせる数 (skinconfig.json の buffernum。省いた・0 なら 1、1〜32 に収めたもの。演奏中の Sound と録画で同じ数)
};

} // namespace tmg
