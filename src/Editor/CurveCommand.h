#pragma once
#include "Platform.h"
#include "Util/BezierCurve.h"

namespace tmg {

class Localization;

// 譜面エディター: 譜面の文の #CURVE(Define, …) (.tmg) を読む・書く (曲線を描く画面で使う)
class CurveCommand {
public:
	std::string name;
	int line = 0;    // 行 (0 から)
	int endLine = 0; // 最後の行 (行をまたいで書いたとき)
	std::vector<BezierCurve::Point> between; // 始めと終わりの間の点 (BezierCurve)
	bool readable = false; // 点を読めたか (変数を使った式などは読めない)

	// 文 lines の #CURVE(Define, …) (書いてある順)
	static std::vector<CurveCommand> ReadAll(const std::vector<std::string>& lines, const Localization& lang);
	// 命令の文
	static std::string TextOf(const std::string& name, std::span<const BezierCurve::Point> between);
	// 文 lines に曲線を書いたもの。line 行目のある難易度 (#START〜#END。無ければ、文の全体) に同じ名前の曲線があればその行を書き換え、
	// 無ければ #START のすぐ後ろ (続けて書いてある #CURVE の後ろ) に足す。written: 書いた行
	static std::vector<std::string> Written(const std::vector<std::string>& lines, int line, const std::string& name, std::span<const BezierCurve::Point> between, const Localization& lang, int& written);
};

} // namespace tmg
