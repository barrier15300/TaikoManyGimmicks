#pragma once
#include "Platform.h"
#include "Util/MathEx.h"

#if TMG_EDITOR

namespace tmg {

class Localization;

// 譜面エディター: 命令文の値を、選んだ音符ごとに少しずつ変えて書くためのひな形。
// "#SCROLL(1~2, 0~-1)" (.tja なら "#SCROLL 1~2") のように、変えたい値を a~b (a~b~c… と並べてもよい) で書いたもの。
// どの命令でもよい (値の並びのあるところだけを数に置き換える)。.tmg の値は数式でもよい
class CommandLerp {
public:
	// ひな形の 1 行を読む (読めなければ、error に理由を入れて nullopt)
	static std::optional<CommandLerp> Parse(std::string_view line, bool tmg, const Localization& lang, std::string& error);
	// 割合 rate (0〜1) のときの命令文 (値が 3 つ以上なら、間を等しく分けた区間ごとに、進み方と曲線で補う)
	std::string At(double rate, EaseMode mode, EaseCurve curve) const;

private:
	// 文をそのまま書くところ (values が空) か、値の並び
	class Piece {
	public:
		std::string text;
		std::vector<double> values;
		bool plus = false; // 0 以上のとき '+' を付ける (.tja の複素数の虚部)
	};
	static bool ReadTmg(std::string_view line, const Localization& lang, std::vector<Piece>& pieces, std::string& error);
	static void ReadTja(std::string_view line, std::vector<Piece>& pieces);
	std::vector<Piece> pieces_;
};

} // namespace tmg

#endif
