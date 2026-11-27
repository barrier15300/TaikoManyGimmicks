#pragma once
#include "Platform.h"
#include <span>

namespace tmg {

class SkinMetrics;

// 音符・小節線の見た目 (スキンの要素が gfx.notes に渡したもの。大きさは SkinMetrics)
class NoteLook {
public:
	// 音符の画像のコマ: 0 判定枠・1〜4 面/縁/大面/大縁・5〜7 連打の頭/胴体/尻尾・8〜10 大連打・11・12 風船の本体/風船・13・14 くす玉の本体/後ろ
	std::span<const Texture> frames;
	Color barline = Rgb(255, 255, 255);
	Color branchBarline = Rgb(255, 255, 0); // 分岐の始まりの小節線

	const Texture* Frame(int index) const { return index >= 0 && index < (int)frames.size() ? &frames[(size_t)index] : nullptr; }
};

// 描画するノーツ 1 個分の情報 (TJA/TMG 共通の形に変換したもの)
struct NoteSprite {
	int index = -1;                 // ノーツの番号 (ChartData の配列)
	char type = '0';
	bool barline = false;
	bool branchStart = false;       // 分岐開始の小節線 (色が変わる)

	double x = 0, y = 0;            // 判定枠からの位置 (分岐アニメの補正込み)
	// 小節線の位置。風船は叩いている間判定枠に留まるが、重なった小節線はそのまま流れていく
	double barlineX = 0, barlineY = 0;
	double rollStartX = 0, rollStartY = 0; // 連打の始点・終点 (分岐アニメの補正なし)
	double rollEndX = 0, rollEndY = 0;

	double theta = 0;               // 向き (ラジアン。画面座標なので +x から時計回りが正)
	double barlineTheta = 0;        // 小節線の向き (ふつうは theta と同じ。TJAPlayer の再現では虚部で回す)
	double size = 1;                // 拡大率
	double barlineWidth = 0;        // 小節線の太さ
	double barlineHalfLength = 0;   // 小節線の長さの半分

	// TMG の #COLOR / #ALPHA
	bool tinted = false;
	int addR = 0, addG = 0, addB = 0;
	int alpha = 255;

	// デバッグ表示用
	bool dummy = false;             // 枠線を灰色にする
	double centerMarkerInset = 0;   // 中心線の短縮量 (TJA は 2px、TMG は 0)

	// 音符か (音符でないもの: 小節線だけ ('0'。.tmg の空の小節は ',')・連打の終わり ('8'。始点のほうで数える))
	bool IsNote() const { return type != '0' && type != ',' && type != '8'; }
};

// ノーツ・小節線の描画 (旧 PlayingDraw 内の TJA/TMG ノーツ描画部分を共通化)
class NoteRenderer {
public:
	// 連打の頭と尻尾の中心がこれ (px) より近ければ、頭だけ描く (ほぼ単音符に見える連打)
	static inline constexpr double RollHeadOnlyDistance = 1;
	explicit NoteRenderer(const SkinMetrics& skin) : skin_(skin) {}

	void Draw(const NoteSprite& sprite, const NoteLook& look, double originX, double originY, bool debugOutline) const;
	// 画素の範囲 [x1, x2) × [y1, y2)
	struct PixelRect {
		int x1 = 0, y1 = 0, x2 = 0, y2 = 0;
	};
	// 小節線が画面をほぼ覆うとき、まるごと不透明に覆われる画素の範囲 (それより奥に描くものは、そこでは見えない)。
	// 不透明: #ALPHA が 255 (または #COLOR・#ALPHA を使っていない)。縦か横の小節線だけ。覆われずに残る端は各辺 CoverEdge 画素まで
	static inline constexpr int CoverEdge = 2;
	std::optional<PixelRect> BarlineCoveredRect(const NoteSprite& sprite, double originX, double originY, int screenW, int screenH) const;

	// sprite を Draw したときに塗られうる範囲 (画面座標の凸四角形。最大 4 個)。個数を返す。
	// Draw と同じ計算で求める (アンチエイリアスのにじみ分だけ広げる)。カリングの確認 (CullCheck) が「画面に映るか」を調べるのに使う
	using Quad = std::array<std::complex<double>, 4>;
	int Footprint(const NoteSprite& sprite, double originX, double originY, std::array<Quad, 4>& out) const;

private:
	// ノーツ画像の 4 隅 (中心からの相対位置。画面座標なので y が負の側が上)
	struct Corners { std::complex<double> n1, n2, n3, n4; };
	Corners NoteCorners(double size, double theta) const;
	std::complex<double> NoteHalfSize(double size) const;

	void DrawBarline(const NoteSprite& s, const NoteLook& look, double ox, double oy, bool debug) const;
	void DrawNormalNote(const NoteSprite& s, const NoteLook& look, double ox, double oy, bool debug) const;
	void DrawRoll(const NoteSprite& s, const NoteLook& look, double ox, double oy, bool debug) const;
	void DrawBalloon(const NoteSprite& s, const NoteLook& look, double ox, double oy, bool debug) const;

	void DrawQuad(double cx, double cy, const Corners& c, const Texture* texture) const;
	static void Line(double x1, double y1, double x2, double y2, unsigned int color);
	static void ApplyTint(const NoteSprite& s);
	static void ResetBlend();
	static unsigned int OutlineColor(const NoteSprite& s);

	const SkinMetrics& skin_;
};

} // namespace tmg
