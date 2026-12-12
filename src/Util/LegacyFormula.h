#pragma once
#include "PlatformBase.h"

namespace tmg {

// TMG ver0.6.6α (元の C++ 版、src/System/Library/ExLib.cpp の StringFormula) の数式の読み方をそのまま写したもの。
// 譜面を読むときに今の Formula と比べて、0.6.6α と結果が違う・0.6.6α では読めた書き方を知らせるためだけに使う
// (TmgChartParser::Evaluate)。
//
// 0.6.6α の読み方の主な癖:
//   - 演算子の優先順位が % → / → * → + → − の順 (同じ記号の中では左から)。例: 1-2+3 は 1-(2+3) = -4、2*3%4 は 2*(3%4) = 6
//   - % は整数に切り捨ててからの剰余
//   - ^ は無い。1e-5 の '-' は引き算になる ("1e" は 1 と読む)
//   - 括弧の前の文字は、Math.sin などの関数名でなければ捨てられる (-(1+2) は 3、2(3) は 3)
//   - 括弧の直後の + − は引き算・足し算にならず、次の数に付く ((1)-2 は 1)
//   - 数は std::stod で読むので、"1.5abc" は 1.5
// 0.6.6α で落ちたり (0 での %)、値が数でなくなる (0 での割り算) 式は nullopt にする。
class LegacyFormula {
public:
	LegacyFormula() = delete;
	static std::optional<double> Evaluate(const std::string& formula);
};

} // namespace tmg
