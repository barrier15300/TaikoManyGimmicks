#pragma once
#include "Platform.h"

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

// ---- ゲームの処理に使う寸法 (px。初めの値は、skinconfig.json に書いていないか読めないときの値) ----

// 演奏画面のレーン (スクロール枠)。音符の流れる速さ・判定枠の位置・分岐の段の高さなどを決める
class SkinLane {
public:
	double x = 802.5, y = 255;         // 真ん中
	double width = 955, height = 130;
	double judge = 75;                 // 左端から判定枠の中心まで
	double Left() const { return x - width / 2; }
	double Top() const { return y - height / 2; }
	double Right() const { return x + width / 2; }
	double Bottom() const { return y + height / 2; }
};

// 音符の画像 1 コマを描く大きさ
class SkinNote {
public:
	double width = 128, height = 128;
};

// 小節線の太さと長さ (.tmg の #BARLINESIZE の初めの値)
class SkinBarline {
public:
	double width = 2, height = 130;
	double branchWidth = 4; // 分岐の始まりの小節線の太さ
};

class SkinMetrics {
public:
	std::string Name;
	int ScreenX = 1280, ScreenY = 720;
	SkinLane Lane;
	SkinNote Note;
	SkinBarline Barline;
};

class SoundData {
public:
	Sound sound;
	int frequency = 0; // 読み込み時の周波数 (再生速度を変えるときの基準)
	std::string path;  // ファイル (録画の音声に使う)
	int volume255 = 255; // 音量 (0..255。Sound::SetVolume255 に渡した値)
	int bufferNum = 0;   // 同時に鳴らせる数 (Sound::Load の voices。0 なら既定の 3)
};

} // namespace tmg
