#pragma once
#include "Platform.h"
#include "Chart/ChartTypes.h"

namespace tmg {

class Skin;
class GameConfig;
class ChartData;

// 画面座標系: 描画範囲と、演奏画面の判定枠原点・ノーツ位置の計算
// (旧グローバル DrawRangeL/R/U/D, NoteDrawRate, Note_ox/Note_oy と GetTJANotePos / GetTMGNotePos)
//
// 画面座標はトップダウン (DxLib と同じ): 左上が (0, 0)、右下が (1, 1) (px では (ScreenX, ScreenY))。
// x は右へ、y は下へ増える。「上へ動く」は y が減ること。角度 (atan2・MathEx::Polar) も画面座標のまま使うので、
// 正の向きは画面上で時計回り。譜面の #SCROLL の虚部・極座標の角度は上・反時計回りが正なので、読み込み時や位置の計算で符号を反転する
class PlayField {
public:
	// スキン読み込み後に 1 回呼ぶ
	void Initialize(const Skin& skin, const GameConfig& config);

	// (x, y) が描画範囲内か (画面中心から ±DrawRangeWidth / DrawRangeHeight。エミュレート解像度の px なので、ChartScale 倍する)
	bool InRange(double x, double y) const {
		return rangeL_ < x && rangeR_ > x && rangeU_ < y && rangeD_ > y;
	}
	bool InVerticalRange(double y) const { return rangeU_ < y && rangeD_ > y; }
	// (x1, y1) から (x2, y2) への線分が描画範囲を通るか (連打の胴体。端が両方とも範囲の外でも、間が通れば true)
	bool SegmentInRange(double x1, double y1, double x2, double y2) const {
		// 線分を範囲の 4 辺で順に切り詰め、残りがあれば通る (Liang–Barsky)
		double t0 = 0, t1 = 1;
		const double dx = x2 - x1, dy = y2 - y1;
		auto clip = [&](double p, double q) {
			if (p == 0) { return q > 0; }  // 辺と平行: 内側なら残る
			const double r = q / p;
			if (p < 0) { if (r > t1) { return false; } if (r > t0) { t0 = r; } }
			else { if (r < t0) { return false; } if (r < t1) { t1 = r; } }
			return true;
		};
		if (!std::isfinite(dx) || !std::isfinite(dy)) { return false; }
		return clip(-dx, x1 - rangeL_) && clip(dx, rangeR_ - x1) && clip(-dy, y1 - rangeU_) && clip(dy, rangeD_ - y1) && t0 <= t1;
	}
	// (x, y) から描画範囲のいちばん遠い角までの距離 (範囲内のどの点もこれより近い)
	double MaxDistanceFrom(double x, double y) const {
		const double dx = (std::max)(std::abs(x - rangeL_), std::abs(x - rangeR_));
		const double dy = (std::max)(std::abs(y - rangeU_), std::abs(y - rangeD_));
		return std::hypot(dx, dy);
	}
	// 4/4 の 1 小節 (スクロール 1) の長さ (px。レーンの長さ)
	double NoteDrawRate() const { return noteDrawRate_; }
	// 譜面の px (エミュレート解像度の px) → 画面の px の倍率 (Skin::ChartScale)
	double ChartScale() const { return chartScale_; }
	// 太鼓さん大次郎の再現: ノーツが消える所までの、判定枠からの道のり (小節。NoteTravel と同じ測り方。画面の幅 1 つ分。DaijiroEnvironment の「消える位置」)
	double DaijiroVanishTravel() const { return daijiroVanishTravel_; }

	// 判定枠の画面座標 (演奏画面の描画開始時に毎フレーム更新。描画スレッドのみが使う)
	void UpdateOrigin(const Skin& skin, const ChartData& chart);
	double OriginX() const { return originX_; }
	double OriginY() const { return originY_; }

	// 判定枠から見たノーツの x, y 座標。
	std::pair<double, double> NoteOffsets(const TJANoteData& note, const ChartData& chart, double nowTime, double nowBpm) const;
	std::pair<double, double> NoteOffsets(const TMGNoteData& note, const ChartData& chart, double nowTime, double nowBpm, double nowHiSpeed) const;
	// TJA のノーツの、判定枠までの残りの距離 (小節。スクロール 1 の 4/4 の 1 小節が 1。進む向きに沿って測り、過ぎると負。
	// SUDDEN の停止は見ない。太鼓さん大次郎の消える位置に使う)
	static double NoteTravel(const TJANoteData& data, const ChartData& chart, double nowtime, double nowbpm);

private:
	// 判定枠までの残り (小節。スクロールを掛ける前。SUDDEN の停止と次郎の補正は含まない)
	static double NotePosition(const TJANoteData& data, const ChartData& chart, double nowtime, double nowbpm);

	double rangeL_ = 0;
	double rangeR_ = 0;
	double rangeU_ = 0; // 描画範囲の上端 (y の小さい側)
	double rangeD_ = 0; // 描画範囲の下端 (y の大きい側)
	double noteDrawRate_ = 0; // 4/4 の 1 小節 (スクロール 1) の長さ (px。レーンの長さ)
	double chartScale_ = 1;   // 譜面の px → 画面の px
	double daijiroVanishTravel_ = 0;

	double originX_ = 0;
	double originY_ = 0;
};

} // namespace tmg
