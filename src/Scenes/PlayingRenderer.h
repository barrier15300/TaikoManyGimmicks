#pragma once
#include "App/GameContext.h"
#include "Core/FixedText.h"
#include "Play/NoteTimeline.h"
#include "Render/CullCheck.h"
#include "Render/DebugTextPadder.h"
#include "Render/NoteCuller.h"
#include "Render/NoteInspector.h"
#include "Render/NoteRenderer.h"

namespace tmg {

// 演奏画面の描画 (旧 PlayingDraw)
//
// 何をどう描くかはスキンの要素 (Lua。Script/SkinElements) が決める。ここは、このフレームに描くノーツを決めて (PlanNotes)、
// 要素に渡す (要素は gfx.notes で、決めたノーツを全部描ける)。ほかに描くのは、グリッド・ノーツの中身・デバッグ表示など、スキンと関係ないものだけ。
class PlayingRenderer {
public:
	explicit PlayingRenderer(GameContext& ctx);
	void Draw();

	// ノーツの演出状態 (NoteTimeline) を今の時刻に合わせる。譜面制作モードで再生を始める直前に、停止中のまま
	// (時刻をカーソルの小節にしてから) 呼ぶ。描画を待たずに、最初のティックから LEVELHOLD・ゴーゴーなどが正しい状態で始まるように
	void SyncTimeline();

	// 譜面制作モードで止めているときに譜面を差し替える前: 演奏の進みで書き換わった状態を、読み込んだときの値に戻す
	void RestoreBeforeSwap() {
		timeline_.RestoreInitial();
		daijiroVisible_.clear(); // (重なりの組が変わるかもしれないので、作り直す)
	}

	// 演奏画面に入ったとき: それまで (選曲画面など) のクリックを、ノーツの中身の一覧の開閉に数えないようにする
	void ResetInspector() { inspector_.Reset(ctx_.mouse); }
	// ノーツの中身の一覧 (デバッグ表示) が開いていて、ホイールをそのスクロールに使っているか
	bool InspectorUsesWheel() const {
		return ctx_.config.DebugScreen && ctx_.session.chart.TMGChartFlag && inspector_.IsOpen();
	}

private:
	void UpdateBranchMotion();       // 分岐の切り替えの動き (branchMotion_) を進める
	void DrawGrid();
	// このフレームのノーツの状態を進めて、描くもの (plannedNotes_) を決める (1 フレームに 1 回)
	void PlanNotes();
	void PlanTjaNotes();
	void PlanTmgNotes();
	// 決めたノーツを全部描く (look: 見た目)
	void DrawNotes(const NoteLook& look);
	// ノーツ 1 個を描くか (旧実装の描画ループの判定)。描くなら描く形を返す。描画とカリングの確認が同じ判定を使う
	std::optional<CullCheck::Planned> PlanTjaNote(int index, double nowTime, double originX, double originY) const;
	std::optional<CullCheck::Planned> PlanTmgNote(int index, double nowTime, double originX, double originY);
	std::vector<NoteSprite> plannedNotes_; // PlanNotes: このフレームに描くノーツ (奥から。使い回す)
	bool gridDrawn_ = false;               // このフレームのグリッドを描いたか
	double planSeconds_ = 0;               // PlanNotes でノーツを選ぶのにかかった時間 (デバッグ表示)
	long long drawNotesNs_ = 0;            // このフレームに、スキンの要素から頼まれてノーツを描いた時間 (スキンの要素の時間から除く)
	// 画面をほぼ不透明に覆う小節線 (あれば): それより奥のノーツ (plannedNotes_ の firstVisible_ より前) は、覆われない画面の端の帯だけに描く
	std::optional<NoteRenderer::PixelRect> covered_;
	size_t firstVisible_ = 0;
	// 譜面エディターのトランスフォームが欲しがっていれば、このフレームに描いたノーツだけを、別の絵 (背景なし。ノーツを描く範囲の全部) に描く
	void DrawNotesLayer(double ox, double oy);
	// 譜面エディターの「近くのもの」: 決めた位置の近くにあるノーツ (出ていないものも) を調べて渡す
	void AnswerNearbyQuery(double ox, double oy);
	// デバッグ表示: このフレームのノーツの数 (全部・カリングの候補・描いたもの・画面を覆う小節線より奥で端の帯だけに描いたもの)
	struct NoteCounts {
		int total = 0;
		int candidates = 0;
		int drawn = 0;
		int behindCover = 0;
		int notes = 0; // 描いたもののうち、画面の中に出ている音符 (小節線だけのものを除く。FrameCountTimer のずれを直してよいか)
	};
	// plannedNotes_ のうち、画面の中に出ている音符の数 (小節線だけのものを除く。ox, oy: 判定枠の位置)
	int VisibleNoteCount(double ox, double oy) const;
	NoteCounts noteCounts_;

	// 太鼓さん大次郎の再現 (EnvironmentMode = Taikodaijiro。DaijiroEnvironment)
	// 要素 (ノーツか小節線) が消えたか: 叩かれたか、自分の位置が消える位置を過ぎたか (連打は終点で見る)
	bool DaijiroVanished(const DaijiroMember& member, double nowTime) const;
	// 要素 (の始点) が、判定枠の、消える所までと同じ距離だけ手前より近くに来たか。重なり先が来るまでは、見えているものを自分の位置に描く
	bool DaijiroNear(const DaijiroMember& member, double nowTime) const;
	// 要素が出ているか: 上の距離より近くに来ていて、まだ消えていない
	bool DaijiroAlive(const DaijiroMember& member, double nowTime) const;
	// 重なりの組ごとに、今見えている要素 (daijiroVisible_) を求める (DaijiroEnvironment の「見えるもの」)。前のコマから引き継ぐ
	void UpdateDaijiroOverlap(double nowTime);
	// 重なりの組 slot の要素 (index, barline) を描く位置のずれ (重なり先の位置 - 自分の位置)。見えていなければ nullopt
	std::optional<std::pair<double, double>> DaijiroShift(int slot, int index, bool barline, double nowTime, double ownX, double ownY) const;
	// 途中出現: #SCROLL の無い譜面で、この時刻 (秒) より後ろの要素は描かない (近くに来ていない、いちばん前の小節線の時刻。無ければ無限大)
	double DaijiroAppearLimit(double nowTime) const;
	void DrawEditPosition();
	FixedText<128> EditPositionText() const;
	void DrawDebugInfo();

	// ノーツの位置計算に使う現在時刻
	double NoteClock() const;
	NoteCuller::Metrics CullMetrics() const;
	double ScreenDistanceFrom(double x, double y) const;
	// 描く候補 (NoteCuller。分岐ごとの一覧を作り直してから選ぶ)
	const std::vector<int>& CullCandidates(double nowTime, double ox, double oy);
	// カリングの確認 (DebugCullCheck のときだけ。plan・describe は CullCheck::Run に渡す)
	template<class Plan, class Describe>
	void RunCullCheck(const std::vector<int>& candidates, int noteCount, double nowTime, double ox, double oy, Plan plan, Describe describe);

	// 分岐切り替えアニメ中、branch の段 (普通/玄人/達人) を y 方向にどれだけずらすか (正なら下へ)。表示しない段なら nullopt
	std::optional<double> BranchSlideOffset(BranchType branch) const;

	void SetScrollFieldClip() const;

	GameContext& ctx_;
	NoteRenderer noteRenderer_;
	NoteTimeline timeline_;
	NoteInspector inspector_;
	DebugTextPadder debugPadder_; // デバッグ表示の数字の桁をそろえる
	std::vector<int> daijiroVisible_;      // 重なりの組ごとの、見えている要素 (DaijiroSlot::members の添字。-1 なら無し)。前のコマから引き継ぐ
	std::vector<std::vector<char>> daijiroGone_;         // 重なりの組ごとの、要素が消えているか (前のコマ。消えた瞬間を見つける)
	std::vector<std::vector<int>> daijiroWrittenOrder_;  // 重なりの組ごとの、要素の書かれた順 (DaijiroSlot::members の添字)
	double daijiroOverlapTime_ = 0;                      // daijiroVisible_ を求めた時刻
	int daijiroRevision_ = -1;                           // daijiroVisible_ を作ったときの譜面 (NoteIndex::BuildRevision)
	std::vector<int> daijiroCandidates_;   // 描く候補に重なりの要素を足したもの
	double daijiroAppearLimit_ = std::numeric_limits<double>::infinity(); // このフレームの DaijiroAppearLimit
	CullCheck cullCheck_;     // noteRenderer_ より後に置く (コンストラクタで参照する)

	double branchMotion_ = 0; // 分岐切り替えアニメの進み (px)
};

} // namespace tmg
