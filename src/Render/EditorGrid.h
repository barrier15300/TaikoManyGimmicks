#pragma once
#include "Platform.h"
#include "Core/FixedText.h"

namespace tmg {

class Skin;

// 譜面制作モードのグリッド (旧 C# 版の cgrid* / pgrid* / gridtype / gridmode)
//   gridtype 0: 直交グリッド (複素数スクロール用)
//   gridtype 1: 極座標グリッド (#SCROLL(半径, 分割数, 角度) 用)
//   gridmode 0: 目盛りをマス単位で表示 / 1: px 単位で表示
// 値は / コマンド (CommandConsole) で変更する
class EditorGrid {
public:
	// ---- 直交グリッド ----
	int cgridbeatwidth = 16;    // スクロール枠の幅を何分割するか (横)
	int cgridbeatheight = 16;   // 同 (縦)
	double cgridratewidth = 1;  // 補助線の間隔 (マス単位、横)
	double cgridrateheight = 1; // 同 (縦)

	// ---- 極座標グリッド ----
	int pgridbeat = 16;         // 半径方向の分割数
	int pgriddivvalue = 16;     // 角度方向の分割数
	double pgridsita = 360;     // 一周を何とするか
	double pgridrate = 1;       // 補助円の間隔

	int gridtype = 0;
	int gridmode = 0;

	// (originX, originY) を原点にグリッドとマウス位置のスナップ点を描く
	void Draw(const Skin& skin, double originX, double originY) const;

	// 小節番号表示に添える現在の設定 ("{16, 16}, {1, 1}" など) を text の後ろに足す
	template<size_t N>
	void AppendSummary(FixedText<N>& text) const {
		if (gridtype == 0) {
			text.Append("{%d, %d}, {%s, %s}", cgridbeatwidth, cgridbeatheight, NumberLabel(cgridratewidth).c_str(), NumberLabel(cgridrateheight).c_str());
		}
		else { text.Append("{%d, %s / %d}", pgridbeat, NumberLabel(pgridsita).c_str(), pgriddivvalue); }
	}

	// 目盛りなどに書く数 (旧実装の %g と同じく有効数字 6 桁で、末尾の 0 は書かない。小数点は地域の設定によらず '.')
	static std::string NumberLabel(double value);

private:
	// chartScale: px 単位の目盛りを譜面の px (スキンのエミュレート解像度の px) で出すための倍率 (Skin::ChartScale)
	void DrawRectangular(double unit, double ox, double oy, double chartScale) const;
	void DrawPolar(double unit, double ox, double oy) const;
};

} // namespace tmg
