#pragma once
#include "Platform.h"
#include "Chart/GameEnvironment.h"
#include "Core/SkinMetrics.h"

namespace tmg {

// 譜面の読み方: 読み込み (TjaChartParser・TmgChartParser・ChartLint) が使う、設定とスキンの値。
// ゲームでは ChartSetup::ReadOptions が、設定 (GameConfig) とスキン (Skin) から作る。
// 読み込みのスレッドには写しを渡す (読んでいる間に設定やスキンが変わっても影響しない)
class ChartReadOptions {
public:
	// ---- 設定 (GameConfig の同じ名前の項目) ----
	GameEnvironment EnvironmentMode = GameEnvironment::None; // 再現する演奏環境 (.tja だけに効く)
	double ConstantSCROLL = 0;   // 0 でなければ、どの音符のスクロールもこれにする
	double ConstantBPM = 0;      // 0 でなければ、どの音符の BPM もこれにする
	double AddSCROLL = 1;        // スクロールに掛ける倍率
	double RandomRate = 0;       // ドンとカを入れ替える確率 (0〜100%)
	double SongOffsetSec = 0;    // 譜面の時刻をずらす秒 (設定の SongOffset はミリ秒)
	double SongBlankTimeSec = 0; // 曲の前に足す空白の秒 (設定の SongBlankTime はミリ秒)

	// ---- スキンの寸法 (.tmg の小節線の大きさの初めの値と、置き換え SCROLLFIELD.width・Screen.Center に使う) ----
	SkinMetrics Metrics;

	bool Reproduces(GameEnvironment environment) const { return EnvironmentMode == environment; }
};

} // namespace tmg
