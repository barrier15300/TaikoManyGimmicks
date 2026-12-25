#pragma once

namespace tmg {

// 再現する演奏環境 (設定の EnvironmentMode)。どれか 1 つだけを選ぶ (同時に 2 つは選べない)
//   None         : 再現しない (TaikoManyGimmicks の標準の動き。ほかの環境の特別な動きは含まない)
//   Taikojiro    : 太鼓さん次郎 (.tja の判定時刻・小節線・BM/HBSCROLL の停止など。TjaChartParser)
//   Taikodaijiro : 太鼓さん大次郎2 (譜面の読み方・分岐の決め方・見えるかと叩けるか・重なり・描く範囲・点数。DaijiroEnvironment)
//   TJAPlayer    : TJAPlayer3 (複素数スクロールの虚部の向き・小節線の回転・通過後の HB/BMSCROLL・JPOSSCROLL・SUDDEN)
//   OpenTaiko    : OpenTaiko (SUDDEN の 0 の意味と小節線・連打への効き方、JPOSSCROLL が重なると前の移動を止める)
// どれも .tja を読んで演奏するときだけ効く (.tmg には効かない)。
// 環境ごとの動きを足すときは、読み込みでは ChartReadOptions::Reproduces(GameEnvironment::…)、演奏中は ChartData::Environment で分ける
enum class GameEnvironment {
	None,
	Taikojiro,
	Taikodaijiro,
	TJAPlayer,
	OpenTaiko,
};

} // namespace tmg
