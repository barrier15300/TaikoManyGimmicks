#pragma once
#include "Platform.h"
#include "Chart/KeyMotion.h"
#include "Editor/CurveCommand.h"

namespace tmg {

class Localization;
namespace gui { class Gui; class Vec2; class Rect; }

// 譜面エディター: 変化の曲線 (.tmg の #CURVE) を、点を動かして描く窓。
// 描いた曲線を譜面の文に書くのは、呼ぶ側 (ChartEditor)。
//   白い四角: 曲線が通る点 (ドラッグで動かす・右クリックで消す。曲線の上のダブルクリックで足す)
//   丸: 曲げる点 (ドラッグで動かす。通る点の両側がまっすぐなら、反対側も一緒に回す (Alt で片方だけ)・右クリックで曲がりを戻す)
class CurveWindow {
public:
	enum class Action { None, Write, Copy };

	bool open = false;

	// 描いている曲線を curve にして窓を出す (無ければ、今のものの続き)
	void Open(const CurveCommand* curve);
	// 窓を描く。written: 文に書いてある曲線。target: 書く先の名前 (書けなければ空で、reason に理由)
	Action Draw(gui::Gui& ui, const Localization& lang, const std::vector<CurveCommand>& written, const std::string& target, const std::string& reason);

	const std::string& Name() const { return name_; }
	std::span<const BezierCurve::Point> Between() const { return std::span(points_).subspan(1, points_.size() - 2); }
	// 試験用: 名前・間の点を決める
	void Set(const std::string& name, std::vector<BezierCurve::Point> between);

private:
	using Point = BezierCurve::Point;

	void DrawCanvas(gui::Gui& ui, const Localization& lang, gui::Vec2 size);
	void DrawFields(gui::Gui& ui, const Localization& lang, const std::vector<CurveCommand>& written);
	void DrawBall(gui::Gui& ui, float width) const;
	// 点 index を (x, y) へ (通る点なら、両側の曲げる点も一緒に)。pair: 反対側の曲げる点も回す
	void MovePoint(size_t index, Point to, bool pair);
	void AddAnchor(double x);      // 進み x の所に通る点を足す (形は変わらない)
	void RemoveAnchor(size_t index);
	void StraightenHandle(size_t index);
	bool Smooth(size_t anchor) const; // 通る点の両側の曲げる点が、まっすぐ並んでいるか
	void Remember();               // 「1 つ戻す」のために、今の形を覚える
	void Changed();                // 点を変えた: 曲線を作り直す
	static bool IsAnchor(size_t index) { return index % 3 == 0; }

	std::string name_ = "curve1";
	std::vector<Point> points_{ { 0, 0 }, { 0.4, 0 }, { 0.6, 1 }, { 1, 1 } }; // 始めと終わりも入れた点 (BezierCurve::Points)
	std::shared_ptr<const BezierCurve> curve_;
	std::vector<std::vector<Point>> undo_;
	int dragging_ = -1;    // 動かしている点
	bool pairDrag_ = false; // 反対側の曲げる点も一緒に回す
	double low_ = 0, high_ = 1; // 図に出す値の範囲 (動かしている間は変えない)
	bool snap_ = true;     // 刻みにそろえる
	int mode_ = 0;         // 確かめる進み方 (EaseMode)
};

} // namespace tmg
