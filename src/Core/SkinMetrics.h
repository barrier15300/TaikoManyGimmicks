#pragma once
#include "Platform.h"

namespace tmg {

// スキンの寸法 (skinconfig.json。Skin が継いで読む)。譜面の読み込み (ChartReadOptions) も使うので、Skin とは分けて Core に置く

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
	// エミュレート解像度: 譜面に書く px (#JPOSSCROLL・#JUDGEDELAY の位置・#BARLINESIZE・Screen.Center・SCROLLFIELD.width) と、
	// 描画範囲 (設定 DrawRange) を測る画面の大きさ。画面 (ScreenX × ScreenY) がこれと違うスキンでは、その割合 (ChartScale) で大きさを変える
	// (1280 × 720 で作られた譜面が、並べ方の同じ大きな画面のスキン (1280 × 720 のスキンを 1.5 倍にした 1920 × 1080 のものなど) でも同じに見える)
	int EmulateX = 1280, EmulateY = 720;
	SkinLane Lane;
	SkinNote Note;
	SkinBarline Barline;

	// 譜面の px (エミュレート解像度の px) → 画面の px の倍率 (縦と横の小さいほう)
	double ChartScale() const { return (std::min)((double)ScreenX / EmulateX, (double)ScreenY / EmulateY); }
};

} // namespace tmg
