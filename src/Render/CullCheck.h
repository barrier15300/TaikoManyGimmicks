#pragma once
#include "Platform.h"
#include "Core/FixedText.h"
#include "Render/NoteRenderer.h"

namespace tmg {

// カリング (NoteCuller) の自己確認 (DebugCullCheck)
//
// 毎フレーム、候補に入らなかったノーツにも描画と同じ判定をかけ、「描かれる」のに候補から漏れたノーツを数える。
//   - ふつうのノーツ: 描かれるのに候補から漏れていれば漏れ (画面の外でも、カリングの見積もりが間違っている)
//   - 画面に映るかで除かれるノーツ (TMG の小節線とその上のノーツ。位置に関係なく描かれる):
//     画面に映る (Footprint が画面に掛かる) のに漏れていれば漏れ
// 漏れたノーツは CullCheck.log に書く。全ノーツを毎フレーム調べるので重い (確認するときだけ有効にする)。
class CullCheck {
public:
	// 描画と同じ判定の結果 (描くと決まったノーツ)
	class Planned {
	public:
		NoteSprite sprite;
		double x = 0, y = 0;       // 判定枠からの位置 (分岐アニメの補正込み。ノーツの中身の一覧が使う)
		bool screenCulled = false; // NoteCuller が「画面に映るか」で除くノーツ (TMG の小節線)
	};

	explicit CullCheck(const NoteRenderer& renderer) : renderer_(renderer) {}

	// 1 フレーム分の確認
	//   chartRevision: 譜面を読み直したら変わる値 (変わったら数え直す)
	//   candidates:    NoteCuller が返した候補
	//   plan(i):       描画と同じ判定 (std::optional<Planned>。描かないなら nullopt)
	//   describe(i, planned, text): ログに書くノーツの中身
	template<class Plan, class Describe>
	void Run(int chartRevision, const std::vector<int>& candidates, int noteCount, double nowTime,
		double originX, double originY, double screenW, double screenH, Plan plan, Describe describe) {
		if (chartRevision != revision_) { Reset(chartRevision); }
		marks_.assign((size_t)noteCount, 0);
		for (int i : candidates) {
			if (i >= 0 && i < noteCount) { marks_[(size_t)i] = 1; }
		}
		++frames_;
		lastFrameMisses_ = 0;
		for (int i = 0; i < noteCount; ++i) {
			if (marks_[(size_t)i] != 0) { continue; }
			const std::optional<Planned> planned = plan(i);
			if (!planned) { continue; }
			const bool visible = Visible(planned->sprite, originX, originY, screenW, screenH);
			if (planned->screenCulled && !visible) { continue; } // 映らないので除いてよい
			++misses_;
			if (visible) { ++visibleMisses_; }
			++lastFrameMisses_;
			lastMiss_ = i;
			if (logged_ < kMaxLogLines) {
				FixedText<512> text;
				describe(i, *planned, text);
				WriteMiss(nowTime, i, *planned, visible, text.c_str());
			}
		}
		if (lastFrameMisses_ > 0) { ++missFrames_; }
		if (frames_ % kProgressFrames == 0) { WriteProgress(nowTime); }
		Flush();
	}

	// デバッグ表示の 1 行
	template<size_t N>
	void Status(FixedText<N>& text) const {
		text.Format("CullCheck: frames %lld, miss %lld (visible %lld) in %lld frames, this frame %d, last #%d%s",
			frames_, misses_, visibleMisses_, missFrames_, lastFrameMisses_, lastMiss_, misses_ > 0 ? "  -> CullCheck.log" : "");
	}
	bool HasMisses() const { return misses_ > 0; }

private:
	void Reset(int chartRevision);
	// sprite を描いたときに画面 [0, w] × [0, h] に掛かるか
	bool Visible(const NoteSprite& sprite, double ox, double oy, double w, double h) const;
	static bool Overlaps(const NoteRenderer::Quad& quad, double w, double h);
	void WriteMiss(double nowTime, int note, const Planned& planned, bool visible, const char* description);
	void WriteProgress(double nowTime);
	void Flush();

	static inline constexpr int kMaxLogLines = 2000; // 1 譜面あたりにログへ書く漏れの数
	static inline constexpr int kProgressFrames = 600; // 途中経過をログに書く間隔 (フレーム)
	static inline const std::string LogPath = "CullCheck.log"; // 作業フォルダに書く

	const NoteRenderer& renderer_;
	std::vector<unsigned char> marks_; // 候補に入ったノーツ (毎フレーム使い回す)
	int revision_ = -1;
	long long frames_ = 0;
	long long misses_ = 0;
	long long visibleMisses_ = 0;
	long long missFrames_ = 0;
	int lastFrameMisses_ = 0;
	int lastMiss_ = -1;
	int logged_ = 0;
	std::string pending_; // フレームの終わりにまとめてログへ書く
};

} // namespace tmg
