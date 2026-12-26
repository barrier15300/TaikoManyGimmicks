#pragma once
#include "Platform.h"
#include "Chart/ChartData.h"
#include "Play/NoteIndex.h"

namespace tmg {

// 画面外のノーツを描画の前に除く (カリング)
//
// 通常スクロール (#BMSCROLL/#HBSCROLL でない) のノーツの判定枠からの距離は
//   |位置| ≥ |ノーツの時刻 - 現在時刻| × k - ずれ
//   (k = 1 小節あたりの px × |BPM| / 240 × |スクロール|。TMG は時刻に JUDGEDELAY を足し、ずれは JUDGEDELAY の x, y)
// なので、判定枠から「見る範囲」のいちばん遠い角までの距離 D より遠い (|時刻差| × k > D + ずれ) ノーツはその範囲に入らない。
// k ごとにノーツを分けた時刻順の一覧を作っておき、毎フレーム「|時刻差| ≤ (D + ずれ) / k」の範囲だけを二分探索で取り出す。
// 取り出したノーツは旧実装と同じ判定を通すので、描かれるノーツは変わらない (除くのは確実に描かれないもの・映らないものだけ)。
//
// 見る範囲は 2 種類:
//   - 描画範囲 (PlayField::InRange): 旧実装が「描画範囲に入ったら描く」としているノーツ
//   - 画面: 旧実装が位置に関係なく描く TMG の小節線。画面の外に完全に出ていれば描いても映らないので除く
//           (小節線の長さ・太さ・ノーツ画像の大きさ・分岐アニメのずれを含めて判断する)
//
// 位置が時刻以外で決まるもの:
//   - SUDDEN で止まっている (SuddenFlag == 1) ノーツ: NoteTimeline が毎フレーム集めた一覧を必ず候補に入れる
//     (出現前 (2) は描かれない。動き出した後 (0) は通常の式なので一覧で探せる)
//   - TJA の連打・風船: 始点と終点の両方の時刻で探す (どちらかが描画範囲に入れば描かれる)。叩いている間
//     (RollFlag / BalloonFlag == 1) は位置に関係なく描かれるので、旗を毎フレーム見て候補に入れる
//   - GRADATION の範囲のノーツ: スクロールなどが「指定した値の間をイージングで」動く。イージングのはみ出し
//     (Back・Elastic など) も含めた値の範囲から、k の最小・時刻のずれの最大・ずれの最大を求めて一覧に入れる
// 次のものは必ず候補に入れる: TMG の連打・風船 (位置に関係なく描く)、始点か終点に SUDDEN が付いた TJA の連打・風船、
//   速さが 0 になりうるもの、時刻・速さが有限でないもの。
// #BMSCROLL/#HBSCROLL の譜面は今の BPM と全ノーツの累積で位置が変わるのでカリングしない。
class NoteCuller {
public:
	// 描画の寸法 (カリングの余白に使う)
	class Metrics {
	public:
		double drawRate = 0;     // PlayField::NoteDrawRate
		double noteRadius = 0;   // ノーツ画像の中心から角までの距離 (拡大率 1)
		double slideMargin = 0;  // 分岐アニメで小節線がずれる最大 (スクロール枠の高さ)
		double chartScale = 1;   // PlayField::ChartScale (譜面の px → 画面の px)
		bool keepBounds = false; // ノーツごとの見積もりを残すか (BoundOf。カリングの確認のときだけ)
		bool operator==(const Metrics&) const = default;
	};

	// 一覧に入れたノーツの見積もり (時刻 ± 幅、k の下限、ずれの上限)。確認用 (Metrics::keepBounds のときだけ残す)
	class NoteBound {
	public:
		bool listed = false;  // 一覧に入れたか (false なら必ず候補か、描かれないノーツ)
		bool screen = false;  // 画面で探す (TMG の小節線)
		double time = 0;
		double halfWidth = 0;
		double k = 0;
		double margin = 0;
	};
	const NoteBound* BoundOf(int note) const {
		return note >= 0 && note < (int)bounds_.size() && bounds_[note].listed ? &bounds_[note] : nullptr;
	}

	// スキンと描画範囲から決まる寸法
	static Metrics MetricsFor(const class Skin& skin, const class PlayField& field);
	// 候補を求める準備。譜面を読み直したとき・寸法が変わったときに作り直す (毎フレーム呼んでよい)
	void Prepare(const ChartData& chart, const NoteIndex& index, const Metrics& metrics);

	// 描く候補のノーツ番号 (配列の後ろから = 奥から描く順)
	//   rangeDistance:  判定枠から描画範囲のいちばん遠い角までの距離
	//   screenDistance: 判定枠から画面のいちばん遠い角までの距離
	//   stoppedSudden:  SUDDEN で止まっているノーツ (NoteTimeline::StoppedSuddenNotes)
	const std::vector<int>& Candidates(const ChartData& chart, double nowTime, double rangeDistance, double screenDistance,
		const std::vector<int>& stoppedSudden);

private:
	template<class Note> void Build(const std::vector<Note>& notes, const ChartData& chart, const NoteIndex& index, const Metrics& metrics);

	// 値の範囲 [lo, hi]
	class Interval {
	public:
		double lo = 0;
		double hi = 0;
		static Interval Of(double value);
		double MinAbs() const; // 範囲内の |値| の最小 (0 をまたげば 0)
		double MaxAbs() const;
	};
	// イージングの値が取りうる範囲 (はみ出しを含め、余裕を持たせる)。種類ごとに 1 回だけ計算して覚えておく
	// (#INCLUDE で GRADATION が数万個になる譜面もあるので、毎回計算しない)
	std::pair<double, double> EaseRange(EaseMode mode, EaseCurve curve);
	static std::pair<double, double> ComputeEaseRange(EaseMode mode, EaseCurve curve);
	// GRADATION の値の列が、イージングの値 [rateLo, rateHi] で取りうる範囲
	static Interval GradationInterval(const std::vector<double>& values, double rateLo, double rateHi);

	// k が [2^exponent, 2^(exponent+1)) のノーツ
	class Bucket {
	public:
		double kLow = 0;          // この組の k の下限
		double marginMax = 0;     // この組のずれの最大 (px)
		double halfWidthMax = 0;  // この組の時刻のずれの最大 (ms。GRADATION で JUDGEDELAY が動く分)
		NoteIndex::TimeList list; // 時刻順 (候補にするノーツ番号を持つ。連打の終点の項目も始点の番号)
	};
	class BucketSet {
	public:
		std::vector<Bucket> buckets;
		std::unordered_map<int, size_t> byExponent;
		void Clear() { buckets.clear(); byExponent.clear(); }
		// k が有限で正のときだけ入れる (入れられなければ false)
		bool Add(double time, double halfWidth, double k, double margin, int note);
		void Sort();
		void Collect(double nowTime, double distance, std::vector<int>& out) const;
	};

	int builtIndexRevision_ = -1;
	Metrics builtMetrics_;
	bool cullable_ = false;          // false なら描かれうる全ノーツが候補
	bool tmg_ = false;
	std::vector<int> always_;        // 必ず候補に入れるノーツ
	std::vector<int> drawable_;      // 描かれうる全ノーツ (カリングしないとき)
	std::vector<int> rollScan_;      // 叩いている間は位置に関係なく描かれる TJA の連打・風船 (旗を毎フレーム見る)
	BucketSet rangeSet_;             // 描画範囲で探すもの
	BucketSet screenSet_;            // 画面で探すもの (TMG の小節線)
	std::vector<int> candidates_;    // 毎フレームの結果 (使い回す)
	std::vector<NoteBound> bounds_;  // ノーツごとの見積もり (TMG の一覧に入れたもの。Metrics::keepBounds でなければ空)
	std::array<std::optional<std::pair<double, double>>, 4 * 16> easeRanges_; // EaseRange の計算結果 (モード × カーブ)
};

} // namespace tmg
