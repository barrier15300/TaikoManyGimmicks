#include "Scenes/PlayingRenderer.h"
#include "Core/Clock.h"
#include "Render/LabelText.h"
#include "Util/NumberParse.h"
#include "Util/Text.h"

namespace tmg {

namespace {

// デバッグ表示の数 (小数点は地域の設定によらず '.'。NumberParse)
std::string Fixed(double value, int digits) { return NumberParse::ToFixed(value, digits); }
// 符号付き (正なら '+' を付ける。printf の %+.Nf と同じ)
std::string SignedFixed(double value, int digits) {
	std::string text = NumberParse::ToFixed(value, digits);
	if (!text.empty() && text.front() != '-') { text.insert(text.begin(), '+'); }
	return text;
}
// 値を元に戻せる最短の表記 (旧実装の %g の代わり)
std::string Shortest(double value) { return NumberParse::ToString(value); }

// FrameCountTimer で VSync を待つ設定 (FastInput でない) のとき、描き始めるのは VSync から何フレーム後か
// (前のフレームの Present が VSync で戻った直後に描くので、ほぼ 0。この前後半フレームの中の VSync を数えるので、少し後ろにしておく)
constexpr double kVSyncDrawPhase = 0.25;
// 画面の中に出ている音符か見るときに、音符の位置から広げる量 (px。拡大率 1 のとき。大音符の画像の半分より大きく)
constexpr double kVisibleNoteMargin = 80;

} // namespace

PlayingRenderer::PlayingRenderer(GameContext& ctx)
	: ctx_(ctx),
	noteRenderer_(ctx.skin),
	timeline_(ctx.session),
	cullCheck_(noteRenderer_) {
}

void PlayingRenderer::Draw() {
	ChartData& cd = ctx_.session.chart;
	// FrameCountTimer: このフレームの時刻を VSync の数から決める (ノーツの位置を求める前に 1 回)。
	// 前のフレームで音符を 1 つも描かなかったなら、ずれを直してよい (直したときの 1 フレームの飛びが音符に出ない。
	// 小節線はほとんどいつも出ているので数えない。小節線は 1 フレーム分だけ飛ぶ)
	if (ctx_.config.FrameCountTimer) {
		const double expectedPhase = ctx_.config.UsesFastInputPacing() ? ctx_.config.FastDrawRate : kVSyncDrawPhase;
		cd.NowClock.BeginDrawFrame(ctx_.config.FastDrawRate, expectedPhase, noteCounts_.notes == 0);
	}
	ctx_.field.UpdateOrigin(ctx_.skin, cd);
	const double ox = ctx_.field.OriginX();
	const double oy = ctx_.field.OriginY();

	// スキンの要素からノーツの位置を読めるように、ノーツの状態を先に進める
	UpdateBranchMotion();
	PlanNotes();
	gridDrawn_ = false;
	ScreenView view;
	view.notes = plannedNotes_;
	view.originX = ox;
	view.originY = oy;
	view.drawNotes = [this](const NoteLook& look) { DrawNotes(look); };
	drawNotesNs_ = 0;
	const long long skinStartNs = Clock::NowNs();
	ctx_.elements.Draw(SkinScreen::Playing, view);
	ctx_.session.perf.skin.Add((Clock::NowNs() - skinStartNs - drawNotesNs_) / 1e9);

	// 譜面制作モードの表示・譜面エディターの絵
	if (cd.TMGChartFlag && ctx_.config.DebugScreen && inspector_.IsOpen()) {
		auto& notes = cd.TMGNoteDatas;
		timeline_.Materialize(inspector_.SelectedIndex((int)notes.size()));
		inspector_.Draw(notes[inspector_.SelectedIndex((int)notes.size())], ctx_.skin);
	}
	if (cd.ChartCreateMode && (cd.TJAChartFlag || cd.TMGChartFlag)) { DrawEditPosition(); }
	DrawNotesLayer(ox, oy);
	AnswerNearbyQuery(ox, oy);

	if (ctx_.config.DebugScreen) {
		DrawDebugInfo();
	}
	else if (ctx_.config.DebugCullCheck) {
		// デバッグ表示を出していなくても、カリングの確認の結果だけは出す
		FixedText<160> status;
		cullCheck_.Status(status);
		LabelText::Console(0, 0, cullCheck_.HasMisses() ? Rgb(255, 96, 96) : Rgb(255, 255, 255), Rgb(128, 128, 128), 128, status.c_str());
	}
}

void PlayingRenderer::DrawNotesLayer(double ox, double oy) {
	ChartEditor::NotesLayer* layer = ctx_.editor.WantedNotesLayer();
	if (layer == nullptr) { return; }
	// 範囲: ゲームがノーツを描く範囲 (画面の中心から ±DrawRange × ChartScale。大きすぎるときは真ん中を)
	constexpr int kMaxSide = 4096;
	const Skin& skin = ctx_.skin;
	const double scale = ctx_.field.ChartScale();
	const int width = std::clamp((int)std::ceil(ctx_.config.DrawRangeWidth * scale * 2), 16, kMaxSide);
	const int height = std::clamp((int)std::ceil(ctx_.config.DrawRangeHeight * scale * 2), 16, kMaxSide);
	if (!layer->target || layer->target.Width() != width || layer->target.Height() != height) {
		layer->target = RenderTarget::Make(width, height, true);
		if (!layer->target) { return; }
	}
	layer->x0 = skin.ScreenX / 2.0 - width / 2.0;
	layer->y0 = skin.ScreenY / 2.0 - height / 2.0;
	layer->target.BeginDraw();
	layer->target.Fill(0, 0, 0, 0);
	for (const NoteSprite& sprite : plannedNotes_) { noteRenderer_.Draw(sprite, ctx_.elements.LastNoteLook(), ox - layer->x0, oy - layer->y0, false); }
	layer->target.EndDraw();
	layer->drawn = true;
	layer->sprites = plannedNotes_;
	layer->originX = ox;
	layer->originY = oy;
}

void PlayingRenderer::AnswerNearbyQuery(double ox, double oy) {
	ChartEditor::NearbyQuery* query = ctx_.editor.WantedNearbyQuery();
	if (query == nullptr) { return; }
	query->items.clear();
	ChartData& cd = ctx_.session.chart;
	std::vector<int> drawn; // (描いたノーツの番号。plannedNotes_ は奥から = 番号の大きい順)
	for (const NoteSprite& sprite : plannedNotes_) { drawn.push_back(sprite.index); }
	std::sort(drawn.begin(), drawn.end());
	const double now = NoteClock();
	auto consider = [&](int index, double x, double y) {
		if (!std::isfinite(x) || !std::isfinite(y)) { return; }
		// (調べる位置と半径は、譜面エディターの画面の座標 = 譜面の px)
		const double scale = ctx_.field.ChartScale();
		const double distance = std::hypot((ox + x) / scale - query->x, (oy + y) / scale - query->y);
		if (distance > query->radius) { return; }
		query->items.push_back({ index, distance, std::binary_search(drawn.begin(), drawn.end(), index) });
	};
	// (出ていないものも含めて、位置が近いものを番号の順 = 記述順に)
	for (int i = 0; cd.TJAChartFlag && i < (int)cd.TJANoteDatas.size(); ++i) {
		const TJANoteData& note = cd.TJANoteDatas[(size_t)i];
		if (!(note.Barline || (note.Type >= '1' && note.Type <= '9')) || !cd.Shows(note)) { continue; }
		const auto [x, y] = ctx_.field.NoteOffsets(note, cd, timeline_.TjaDrawTime(now), cd.NowBPM);
		consider(i, x, y);
	}
	for (int i = 0; cd.TMGChartFlag && i < (int)cd.TMGNoteDatas.size(); ++i) {
		const TMGNoteData& note = cd.TMGNoteDatas[(size_t)i];
		if (!(note.Barline || (note.Type >= '1' && note.Type <= '9')) || !cd.OnPlayableBranch(note)) { continue; }
		timeline_.Materialize(i);
		const auto [x, y] = ctx_.field.NoteOffsets(note, cd, now, cd.NowBPM, cd.NowHiSpeed);
		consider(i, x, y);
	}
	query->wanted = false;
	query->answered = true;
}

void PlayingRenderer::SetScrollFieldClip() const {
	const SkinLane& lane = ctx_.skin.Lane;
	gfx::SetClip((int)lane.Left(), (int)lane.Top(), (int)lane.Right(), (int)lane.Bottom());
}

// カリングに使う寸法 (ノーツ位置の倍率・ノーツ画像の大きさ・分岐アニメのずれの最大)
NoteCuller::Metrics PlayingRenderer::CullMetrics() const {
	return NoteCuller::MetricsFor(ctx_.skin, ctx_.field);
}

// (x, y) から画面のいちばん遠い角までの距離
double PlayingRenderer::ScreenDistanceFrom(double x, double y) const {
	const double w = ctx_.skin.ScreenX;
	const double h = ctx_.skin.ScreenY;
	return std::hypot((std::max)(std::abs(x), std::abs(x - w)), (std::max)(std::abs(y), std::abs(y - h)));
}

const std::vector<int>& PlayingRenderer::CullCandidates(double nowTime, double ox, double oy) {
	ChartData& cd = ctx_.session.chart;
	ctx_.session.index.Refresh(cd);
	ctx_.culler.Prepare(cd, ctx_.session.index, CullMetrics());
	return ctx_.culler.Candidates(cd, nowTime, ctx_.field.MaxDistanceFrom(ox, oy), ScreenDistanceFrom(ox, oy), timeline_.StoppedSuddenNotes());
}

template<class Plan, class Describe>
void PlayingRenderer::RunCullCheck(const std::vector<int>& candidates, int noteCount, double nowTime, double ox, double oy, Plan plan, Describe describe) {
	if (!ctx_.config.DebugCullCheck) { return; }
	cullCheck_.Run(ctx_.session.index.BuildRevision(), candidates, noteCount, nowTime, ox, oy, ctx_.skin.ScreenX, ctx_.skin.ScreenY, plan, describe);
}

void PlayingRenderer::SyncTimeline() {
	const ChartData& cd = ctx_.session.chart;
	ctx_.session.index.Refresh(cd);
	if (cd.TJAChartFlag) { timeline_.UpdateTja(timeline_.TjaDrawTime(NoteClock())); }
	if (cd.TMGChartFlag) { timeline_.UpdateTmg(NoteClock()); }
}

int PlayingRenderer::VisibleNoteCount(double ox, double oy) const {
	const double w = ctx_.skin.ScreenX, h = ctx_.skin.ScreenY;
	return (int)std::count_if(plannedNotes_.begin(), plannedNotes_.end(), [&](const NoteSprite& sprite) {
		if (!sprite.IsNote()) { return false; }
		// 音符の大きさの分だけ広げて見る。連打・風船・くす玉は始点から終点まで
		const double margin = kVisibleNoteMargin * sprite.size;
		const bool roll = sprite.type == '5' || sprite.type == '6' || sprite.type == '7' || sprite.type == '9';
		const double x1 = roll ? (std::min)({ sprite.x, sprite.rollStartX, sprite.rollEndX }) : sprite.x;
		const double x2 = roll ? (std::max)({ sprite.x, sprite.rollStartX, sprite.rollEndX }) : sprite.x;
		const double y1 = roll ? (std::min)({ sprite.y, sprite.rollStartY, sprite.rollEndY }) : sprite.y;
		const double y2 = roll ? (std::max)({ sprite.y, sprite.rollStartY, sprite.rollEndY }) : sprite.y;
		return ox + x2 + margin >= 0 && ox + x1 - margin <= w && oy + y2 + margin >= 0 && oy + y1 - margin <= h;
	});
}

double PlayingRenderer::NoteClock() const {
	const ChartData& cd = ctx_.session.chart;
	const GameConfig& config = ctx_.config;
	if (cd.ChartCreateMode) { return cd.NowTime; } // 譜面制作モードの停止中はカーソルの位置
	// FBS の ChartNowTime(FrameCountTimer, FastDrawRate) と同じ: FrameCountTimer ならフレーム数から求める。
	// JudgeOffset は表示だけをずらす (正の値なら、ノーツがその分だけ早く判定枠に着くように描く。判定の時刻は変えない)
	return cd.NowClock.Now(config.FrameCountTimer, config.FastDrawRate) + config.JudgeOffsetSec();
}

// ------------------------------------------------------------
// 分岐の切り替え・グリッド
// ------------------------------------------------------------

std::optional<double> PlayingRenderer::BranchSlideOffset(BranchType branch) const {
	const auto ends = BranchTransition::Ends(ctx_.session.chart.NowBranchAnimation);
	if (!ends) { return std::nullopt; }
	const auto [from, to] = *ends;
	// 難しい段へ (普通→玄人→達人) 切り替わるときは、新しい段が上 (y が負の側) から下りてきて、元の段は下へ抜ける。
	// 易しい段へはその逆 (新しい段が下から上がってきて、元の段は上へ抜ける)。branchMotion_ は 0 → 段の高さ
	const bool toHarder = (int)to > (int)from;
	const double height = ctx_.skin.Lane.height;
	if (branch == from) { return toHarder ? branchMotion_ : -branchMotion_; }
	if (branch == to) { return toHarder ? -(height - branchMotion_) : height - branchMotion_; }
	return std::nullopt;
}

void PlayingRenderer::UpdateBranchMotion() {
	ChartData& cd = ctx_.session.chart;
	const AnimationTimers& anim = ctx_.session.anim;
	branchMotion_ = 0;
	if (cd.NowBranchAnimation == ABranchType::Null) { return; }
	const double progress = cd.BranchMotionProgress(anim[Anim::NowTime] - anim[Anim::Branch]);
	branchMotion_ = ctx_.skin.Lane.height * Easing::Rate((std::max)(0.0, progress), EaseMode::Out, EaseCurve::Sine);
	if (progress > 1) { cd.NowBranchAnimation = ABranchType::Null; } // (アニメが終わったフレームは描かない)
}

// 譜面制作モード: 判定枠を原点にしたグリッド (設定は / コマンドで変更。EditorGrid 参照)
void PlayingRenderer::DrawGrid() {
	gfx::Clear();
	ctx_.grid.Draw(ctx_.skin, ctx_.field.OriginX(), ctx_.field.OriginY());
}

// ------------------------------------------------------------
// ノーツ
// ------------------------------------------------------------

// TJA のノーツ 1 個を描くか (旧実装の描画ループの判定)。描くなら描く形を返す
// 描画ループとカリングの確認 (CullCheck) の両方がこれを使う (判定が食い違わないように)
std::optional<CullCheck::Planned> PlayingRenderer::PlanTjaNote(int index, double nowTime, double ox, double oy) const {
	const ChartData& cd = ctx_.session.chart;
	const PlayField& field = ctx_.field;
	const Skin& skin = ctx_.skin;
	const auto& notes = cd.TJANoteDatas;
	const TJANoteData& item = notes[index];
	if (!item.Barline && (item.Type == '0' || item.Type == ',' || item.Type == '8')) { return std::nullopt; }
	if (item.AbsTime > daijiroAppearLimit_) { return std::nullopt; } // (太鼓さん大次郎の途中出現)
	// 出現前の SUDDEN は描かれない (後の判定でも除かれる。位置を計算する前に除いておく)。
	// TJAPlayer3 の再現では、小節線は SUDDEN と関係なく描く (TJAPlayer3 の小節線は SUDDEN の値を持たず、隠れも止まりもしない)
	const bool suddenHidden = !(item.SuddenFlag == 0 || item.SuddenFlag == 1);
	const bool barlineIgnoresSudden = (cd.Environment == GameEnvironment::TJAPlayer || cd.Environment == GameEnvironment::OpenTaiko) && item.Barline && item.SuddenFlag != 0;
	if (suddenHidden && !barlineIgnoresSudden) { return std::nullopt; }

	// ノーツの位置 (x と y を一度に求める。同じノーツの位置は 1 フレームの中で何度求めても同じ)
	auto offsetsOf = [&](const TJANoteData& n) { return field.NoteOffsets(n, cd, nowTime, cd.NowBPM); };
	const TJANoteData& end = notes[item.RollEndIndex];
	const auto [itemX, itemY] = offsetsOf(item);
	// 終点の位置は連打・風船のときだけ使う (使うときに 1 回だけ求める)
	std::optional<std::pair<double, double>> endOffsets;
	auto endOffset = [&]() -> const std::pair<double, double>& {
		if (!endOffsets) { endOffsets = offsetsOf(end); }
		return *endOffsets;
	};

	auto [x, y] = item.JiroFollowNote >= 0 ? offsetsOf(notes[item.JiroFollowNote]) : std::pair{itemX, itemY};

	// 太鼓さん大次郎の再現: 消える位置を過ぎたものは描かない。重なっているものは重なり先の位置に描く (DaijiroEnvironment)
	const bool hasNote = item.Type >= '1' && item.Type <= '9';
	bool showNote = hasNote && !suddenHidden;
	bool showBarline = item.Barline;
	double noteShiftX = 0;
	double noteShiftY = 0;
	double barlineX = itemX;
	double barlineY = itemY;
	if (barlineIgnoresSudden) {
		// 小節線は SUDDEN で止まらずに流れる位置
		TJANoteData moving = item;
		moving.SuddenFlag = 0;
		std::tie(barlineX, barlineY) = offsetsOf(moving);
	}
	if (cd.Environment == GameEnvironment::Taikodaijiro) {
		if (showNote && DaijiroVanished(DaijiroMember{ index, false }, nowTime)) { showNote = false; }
		if (showBarline && DaijiroVanished(DaijiroMember{ index, true }, nowTime)) { showBarline = false; }
		if (showNote && item.DaijiroNoteSlot >= 0) {
			if (const auto shift = DaijiroShift(item.DaijiroNoteSlot, index, false, nowTime, itemX, itemY)) {
				noteShiftX = shift->first;
				noteShiftY = shift->second;
			}
			else { showNote = false; } // 前のものが重なって隠れている (または自分が前にいて、まだ番ではない)
		}
		if (showBarline && item.DaijiroBarlineSlot >= 0) {
			if (const auto shift = DaijiroShift(item.DaijiroBarlineSlot, index, true, nowTime, itemX, itemY)) {
				barlineX += shift->first;
				barlineY += shift->second;
			}
			else { showBarline = false; }
		}
		if (!showNote && !showBarline) { return std::nullopt; }
		x += noteShiftX;
		y += noteShiftY;
	}
	if (item.Type == '9' && item.DummyFlag && (item.JiroTimedPosition || item.JiroFollowNote >= 0)) {
		// 次郎のくす玉は始点と終点が判定枠を挟む間だけ枠に留まり、通過後は終点の位置を流れる。
		// 大カッに重ねた始点も、終点に切り替わると譜面で指定した間隔だけ大カッの後ろを流れる。
		const double endX = endOffset().first;
		x = endX > 0 ? (std::max)(0.0, x) : endX;
	}
	// (ノーツを描かず小節線だけ描くときは、小節線の位置で見る)
	bool inRange = showNote || !showBarline ? field.InRange(ox + x, oy + y) : field.InRange(ox + barlineX, oy + barlineY);
	bool shown = cd.Shows(item);
	// (太鼓さん大次郎の再現では、見えていても判定しない風船がある)
	const bool judgeableBalloon = IsBalloonType(item.Type) && !item.DummyFlag && (cd.Environment != GameEnvironment::Taikodaijiro || cd.OnPlayableBranch(item));

	// 連打は始点か終点が見えていれば描く
	// (太鼓さん大次郎の再現では、叩いている時間かどうかではなく、始点から終点までの胴体が描画範囲を通るかで決める。
	//  #SCROLL 500 のような速いダミーの連打は、始点も終点も画面の外で胴体だけが判定枠を横切る)
	if (!inRange && showNote && IsRollType(item.Type)) {
		const double endX = ox + endOffset().first + noteShiftX;
		const double endY = oy + endOffset().second + noteShiftY;
		inRange = cd.Environment == GameEnvironment::Taikodaijiro
			? field.SegmentInRange(ox + x, oy + y, endX, endY)
			: item.RollFlag || field.InRange(endX, endY);
	}
	// 風船は叩いている間は判定枠に留まり、終わったら終点から流れる
	// (太鼓さん大次郎で重なり先の位置に描いているときは、判定枠に留めず重なり先の位置のまま)
	const bool overlapShifted = noteShiftX != 0 || noteShiftY != 0;
	if (judgeableBalloon) {
		if (item.BalloonFlag == 1) { inRange = overlapShifted ? inRange : true; }
		else if (end.AbsTime < nowTime) {
			// (太鼓さん大次郎で重なっているときは、終点も重なり先の位置へずらす。連打の 58 と同じく組で重なる)
			x = endOffset().first + noteShiftX;
			y = endOffset().second + noteShiftY;
			inRange = field.InRange(ox + x, oy + y);
		}
	}

	// 段の切り替えのアニメーション。太鼓さん大次郎の再現では、この切り替えで見えるかが変わった範囲だけを動かす:
	// 見えるようになったものは切り替え先の段と一緒に入ってきて、見えなくなったものはアニメーションが終わるまで切り替え元の段と一緒に抜けていく。
	// ほかは動かさない (前から見えていて残るダミーなど)
	BranchType slideBranch = item.IsBranch;
	if (item.DaijiroRange >= 0) {
		const auto ends = BranchTransition::Ends(cd.NowBranchAnimation);
		const bool changed = ends && cd.DaijiroRanges[(size_t)item.DaijiroRange].ChangedBy == cd.DaijiroAnimationGroup;
		slideBranch = !changed ? BranchType::Null : shown ? ends->second : ends->first;
	}
	double slideY = 0;
	if (auto slide = BranchSlideOffset(slideBranch)) {
		shown = true;
		slideY = *slide;
		y += slideY;
	}

	if (!inRange || !shown) { return std::nullopt; }

	CullCheck::Planned planned;
	planned.x = x;
	planned.y = y;
	planned.screenCulled = false; // TJA は叩いている連打・風船も含めて、描かれるなら必ず候補に入る
	NoteSprite& sprite = planned.sprite;
	sprite.index = index;
	sprite.type = showNote ? item.Type : '0';
	sprite.barline = showBarline;
	sprite.branchStart = item.BranchStart;
	sprite.x = x;
	sprite.y = y;
	// 小節線は風船の状態に関係なく、そのノーツ本来の位置を流れる (重なっているときは重なり先の位置)
	sprite.barlineX = barlineX;
	sprite.barlineY = barlineY + slideY;
	if (cd.Environment == GameEnvironment::TJAPlayer) {
		// TJAPlayer3: ノーツは回らない。小節線は進む向きと関係なく、虚部で回る (0〜4 で 1 回転。正なら時計回り)
		sprite.theta = 0;
		// (設定 AddSCROLL の倍率は速さだけに効かせて、回る角度は譜面に書いてあるまま)
		const double add = ctx_.config.AddSCROLL != 0 ? ctx_.config.AddSCROLL : 1;
		sprite.barlineTheta = item.Scrolli / add * (std::numbers::pi / 2);
	}
	else {
		sprite.theta = std::atan2(item.Scrolli, item.Scroll);
		sprite.barlineTheta = sprite.theta;
	}
	sprite.size = 1;
	sprite.barlineWidth = item.BranchStart ? skin.Barline.branchWidth : skin.Barline.width;
	sprite.barlineHalfLength = skin.Barline.height / 2;
	sprite.centerMarkerInset = 2;
	if (IsRollType(item.Type)) {
		// (段の切り替えのアニメーションでは、連打も段と一緒に動かす)
		sprite.rollStartX = itemX + noteShiftX;
		sprite.rollStartY = itemY + noteShiftY + slideY;
		sprite.rollEndX = endOffset().first + noteShiftX;
		sprite.rollEndY = endOffset().second + noteShiftY + slideY;
	}
	if (judgeableBalloon) {
		if (item.BalloonFlag == 1 && !overlapShifted) { sprite.x = 0; sprite.y = 0; }
		if (item.BalloonFlag == 2) { sprite.x = endOffset().first + noteShiftX; sprite.y = endOffset().second + noteShiftY + slideY; }
	}
	return planned;
}

// ------------------------------------------------------------
// 太鼓さん大次郎の重なり (DaijiroEnvironment)
// ------------------------------------------------------------

bool PlayingRenderer::DaijiroVanished(const DaijiroMember& member, double nowTime) const {
	const ChartData& cd = ctx_.session.chart;
	const auto& notes = cd.TJANoteDatas;
	const TJANoteData& note = notes[member.note];
	if (!member.barline && !(note.Type >= '1' && note.Type <= '9')) { return true; } // 叩かれた (Type が '0' になる)
	const bool hasEnd = !member.barline && IsRollOrBalloonType(note.Type) &&
		note.RollEndIndex > (unsigned)member.note && note.RollEndIndex < notes.size();
	// 連打・風船は終点が消える位置を過ぎたら消える
	const TJANoteData& tail = hasEnd ? notes[note.RollEndIndex] : note;
	return PlayField::NoteTravel(tail, cd, nowTime, cd.NowBPM) <= -ctx_.field.DaijiroVanishTravel();
}

bool PlayingRenderer::DaijiroNear(const DaijiroMember& member, double nowTime) const {
	const ChartData& cd = ctx_.session.chart;
	return PlayField::NoteTravel(cd.TJANoteDatas[member.note], cd, nowTime, cd.NowBPM) < ctx_.field.DaijiroVanishTravel();
}

double PlayingRenderer::DaijiroAppearLimit(double nowTime) const {
	const ChartData& cd = ctx_.session.chart;
	const auto& bars = cd.DaijiroBarlineNotes;
	const auto timeOf = [&](int index) { return cd.TJANoteDatas[(size_t)index].AbsTime; };
	for (auto it = std::partition_point(bars.begin(), bars.end(), [&](int index) { return timeOf(index) <= nowTime; }); it != bars.end(); ++it) {
		if (cd.Shows(cd.TJANoteDatas[(size_t)*it]) && !DaijiroNear(DaijiroMember{ *it, true }, nowTime)) { return timeOf(*it); }
	}
	return std::numeric_limits<double>::infinity();
}

bool PlayingRenderer::DaijiroAlive(const DaijiroMember& member, double nowTime) const {
	return DaijiroNear(member, nowTime) && !DaijiroVanished(member, nowTime);
}

void PlayingRenderer::UpdateDaijiroOverlap(double nowTime) {
	const ChartData& cd = ctx_.session.chart;
	const size_t slotCount = cd.DaijiroSlots.size();
	// 前のコマの状態を引き継ぐ。組が変わった (読み直し) か、時刻が戻った (やり直し・巻き戻し) ら作り直す
	// (読み直しは、組の数が同じでも中身が変わる: 前の譜面の添字のまま使うと、範囲の外を読み書きする)
	const int revision = ctx_.session.index.BuildRevision();
	const bool restart = daijiroVisible_.size() != slotCount || nowTime < daijiroOverlapTime_ || revision != daijiroRevision_;
	if (restart) {
		daijiroRevision_ = revision;
		daijiroVisible_.assign(slotCount, -1);
		daijiroGone_.assign(slotCount, {});
		daijiroWrittenOrder_.assign(slotCount, {});
		for (size_t s = 0; s < slotCount; ++s) {
			const auto& members = cd.DaijiroSlots[s].members;
			auto& order = daijiroWrittenOrder_[s];
			order.resize(members.size());
			for (size_t k = 0; k < members.size(); ++k) { order[k] = (int)k; }
			// 書かれた順 (ノーツの添字は譜面に書かれた順。同じ組の要素は別々のまとまりにある)
			std::sort(order.begin(), order.end(), [&](int l, int r) { return members[(size_t)l].note < members[(size_t)r].note; });
		}
	}
	daijiroOverlapTime_ = nowTime;

	for (size_t s = 0; s < slotCount; ++s) {
		const auto& members = cd.DaijiroSlots[s].members;
		const auto& order = daijiroWrittenOrder_[s];
		auto& gone = daijiroGone_[s];
		int& visible = daijiroVisible_[s];
		const bool firstFrame = gone.size() != members.size();
		if (firstFrame) { gone.assign(members.size(), 0); }

		// 重なり先の音符が叩かれたら、重なって見えているものも一緒に消える (大次郎は重なり先の位置に、見えているものの絵を描く)。
		// 叩いた音符は Type が '0' になる (オートは HitFlag を立てないので、Type で見る)
		const DaijiroMember& target = members.back();
		const bool targetHit = !target.barline && cd.TJANoteDatas[target.note].Type == '0';

		// 消えたもの (消える位置を過ぎた・叩かれた) があれば、書かれた順でその次にある、出ているものが見える
		for (size_t o = 0; o < order.size(); ++o) {
			const size_t k = (size_t)order[o];
			const char nowGone = DaijiroVanished(members[k], nowTime) ? 1 : 0;
			if (nowGone && !gone[k] && !firstFrame) {
				for (size_t next = o + 1; next < order.size(); ++next) {
					if (DaijiroAlive(members[(size_t)order[next]], nowTime)) { visible = order[next]; break; }
				}
			}
			gone[k] = nowGone;
		}
		if (targetHit) { visible = -1; continue; }
		// 見えているものが無い (消えた) ときは、出ているもののうち先に出たもの (判定枠に一番近いもの。同じなら書かれた順で前のもの)。
		// 見えているものは、消えるまで (上の、ほかのものが消えたときを除いて) 見え続ける
		if (visible >= 0 && DaijiroAlive(members[(size_t)visible], nowTime)) { continue; }
		visible = -1;
		double nearest = 0;
		for (int k : order) {
			if (!DaijiroAlive(members[(size_t)k], nowTime)) { continue; }
			const double travel = PlayField::NoteTravel(cd.TJANoteDatas[members[(size_t)k].note], cd, nowTime, cd.NowBPM);
			if (visible < 0 || travel < nearest) { visible = k; nearest = travel; }
		}
	}
}

std::optional<std::pair<double, double>> PlayingRenderer::DaijiroShift(int slot, int index, bool barline, double nowTime, double ownX, double ownY) const {
	const ChartData& cd = ctx_.session.chart;
	if (slot < 0 || slot >= (int)daijiroVisible_.size() || daijiroVisible_[slot] < 0) { return std::nullopt; }
	const auto& members = cd.DaijiroSlots[slot].members;
	const DaijiroMember& visible = members[(size_t)daijiroVisible_[slot]];
	if (visible.note != index || visible.barline != barline) { return std::nullopt; }
	const DaijiroMember& target = members.back();
	if (target.note == index && target.barline == barline) { return std::pair{ 0.0, 0.0 }; }
	// 重なり先がまだ出ていない間は、自分の位置に描く
	if (!DaijiroNear(target, nowTime)) { return std::pair{ 0.0, 0.0 }; }
	const auto [targetX, targetY] = ctx_.field.NoteOffsets(cd.TJANoteDatas[target.note], cd, nowTime, cd.NowBPM);
	return std::pair{ targetX - ownX, targetY - ownY };
}

void PlayingRenderer::PlanNotes() {
	const ChartData& cd = ctx_.session.chart;
	plannedNotes_.clear();
	covered_.reset();
	firstVisible_ = 0;
	if (cd.TJAChartFlag) { PlanTjaNotes(); }
	if (cd.TMGChartFlag) { PlanTmgNotes(); }
}

void PlayingRenderer::DrawNotes(const NoteLook& look) {
	const ChartData& cd = ctx_.session.chart;
	const double ox = ctx_.field.OriginX();
	const double oy = ctx_.field.OriginY();
	if (cd.ChartCreateMode && ctx_.config.GridScreen && !std::exchange(gridDrawn_, true)) { DrawGrid(); }

	// (太鼓さん大次郎の再現でも、スクロール枠の左端で切るような特別扱いはしない。描く範囲はスキンの設定のとおり)
	if (!ctx_.config.ScrollFieldExtension) { SetScrollFieldClip(); }
	const long long startNs = Clock::NowNs();
	if (covered_ && firstVisible_ > 0) {
		// 覆われた奥のもの: 覆われる四角を除いた、上・下・左・右の帯ごとに描く
		const int w = ctx_.skin.ScreenX, h = ctx_.skin.ScreenY;
		const NoteRenderer::PixelRect strips[4] = {
			{ 0, 0, w, covered_->y1 }, { 0, covered_->y2, w, h },
			{ 0, covered_->y1, covered_->x1, covered_->y2 }, { covered_->x2, covered_->y1, w, covered_->y2 },
		};
		for (const auto& strip : strips) {
			if (strip.x2 <= strip.x1 || strip.y2 <= strip.y1) { continue; }
			gfx::SetClip(strip.x1, strip.y1, strip.x2, strip.y2);
			for (size_t k = 0; k < firstVisible_; ++k) { noteRenderer_.Draw(plannedNotes_[k], look, ox, oy, false); }
		}
		gfx::ResetClip();
	}
	for (size_t k = firstVisible_; k < plannedNotes_.size(); ++k) { noteRenderer_.Draw(plannedNotes_[k], look, ox, oy, ctx_.config.DebugBound); }
	const long long drawnNs = Clock::NowNs() - startNs;
	drawNotesNs_ += drawnNs;
	ctx_.session.perf.notes.Add(planSeconds_ + drawnNs / 1e9);

	if (!ctx_.config.ScrollFieldExtension) { gfx::ResetClip(); }
}

void PlayingRenderer::PlanTjaNotes() {
	ChartData& cd = ctx_.session.chart;
	const PlayField& field = ctx_.field;
	auto& notes = cd.TJANoteDatas;
	const double nowTime = timeline_.TjaDrawTime(NoteClock());
	const double ox = field.OriginX();
	const double oy = field.OriginY();

	PlayPerf& perf = ctx_.session.perf;
	{
		PerfMeter::Scope measure(perf.timeline);
		timeline_.UpdateTja(nowTime);
	}

	// BMSCROLL/HBSCROLL: 現在の BPM で流れたとした場合の時刻を作り直す
	if (cd.ScrollType != SCROLLType::Normal) {
		PerfMeter::Scope measure(perf.bmTime);
		timeline_.RebuildBmTime();
	}

	// 奥 (後ろのノーツ) から描く。画面外と確実に分かるノーツは除いておく (NoteCuller)
	const std::vector<int>* candidates = nullptr;
	{
		const long long startNs = Clock::NowNs();
		candidates = &CullCandidates(nowTime, ox, oy);
		daijiroAppearLimit_ = DaijiroAppearLimit(nowTime);
		if (cd.Environment == GameEnvironment::Taikodaijiro && !cd.DaijiroSlots.empty()) {
			// 太鼓さん大次郎の重なり: 重なっているものは重なり先の位置に描くので、自分の位置で除かれないように必ず候補に入れる
			UpdateDaijiroOverlap(nowTime);
			daijiroCandidates_.assign(candidates->begin(), candidates->end());
			daijiroCandidates_.insert(daijiroCandidates_.end(), cd.DaijiroMemberNotes.begin(), cd.DaijiroMemberNotes.end());
			std::sort(daijiroCandidates_.begin(), daijiroCandidates_.end(), std::greater<int>());
			daijiroCandidates_.erase(std::unique(daijiroCandidates_.begin(), daijiroCandidates_.end()), daijiroCandidates_.end());
			candidates = &daijiroCandidates_;
		}
		for (int i : *candidates) {
			if (const auto planned = PlanTjaNote(i, nowTime, ox, oy)) { plannedNotes_.push_back(planned->sprite); }
		}
		noteCounts_ = NoteCounts{ (int)notes.size(), (int)candidates->size(), (int)plannedNotes_.size(), 0, VisibleNoteCount(ox, oy) };
		planSeconds_ = (Clock::NowNs() - startNs) / 1e9;
	}

	// カリングの確認 (候補から漏れたのに描かれるノーツを数える。処理時間には含めない)
	RunCullCheck(*candidates, (int)notes.size(), nowTime, ox, oy,
		[&](int i) { return PlanTjaNote(i, nowTime, ox, oy); },
		[&](int i, const CullCheck::Planned&, FixedText<512>& text) {
			const TJANoteData& n = notes[i];
			text.Format("abs=%s bpm=%s scroll=(%s, %s) sudden=%d roll=%d balloon=%d branch=%d end=#%d origin=(%s, %s)",
				Fixed(n.AbsTime, 3).c_str(), Shortest(n.BPM).c_str(), Shortest(n.Scroll).c_str(), Shortest(n.Scrolli).c_str(),
				n.SuddenFlag, n.RollFlag ? 1 : 0, n.BalloonFlag, (int)n.IsBranch,
				(int)n.RollEndIndex, Fixed(ox, 1).c_str(), Fixed(oy, 1).c_str());
		});
}

// TMG のノーツ 1 個を描くか (旧実装の描画ループの判定)。描くなら描く形を返す
// 描画ループとカリングの確認 (CullCheck) の両方がこれを使う。GRADATION の値はここで反映する (NoteTimeline::Materialize)
std::optional<CullCheck::Planned> PlayingRenderer::PlanTmgNote(int index, double nowTime, double ox, double oy) {
	ChartData& cd = ctx_.session.chart;
	const PlayField& field = ctx_.field;
	auto& notes = cd.TMGNoteDatas;
	const TMGNoteData& item = notes[index];
	if (!item.Barline && (item.Type == '0' || item.Type == ',' || item.Type == '8')) { return std::nullopt; }
	// 非表示 (NOTESPAWN)・出現前の SUDDEN は描かれない (後の判定でも除かれる。位置を計算する前に除いておく)
	if (!item.DisplayFlag || !(item.SuddenFlag == 0 || item.SuddenFlag == 1)) { return std::nullopt; }
	timeline_.Materialize(index); // GRADATION の値を反映してから読む

	// ノーツの位置 (x と y を一度に求める。同じノーツの位置は 1 フレームの中で何度求めても同じ)
	auto offsetsOf = [&](const TMGNoteData& n) { return field.NoteOffsets(n, cd, nowTime, cd.NowBPM, cd.NowHiSpeed); };
	const TMGNoteData& end = notes[item.RollEndIndex];
	const auto [itemX, itemY] = offsetsOf(item);
	std::optional<std::pair<double, double>> endOffsets;
	auto endOffset = [&]() -> const std::pair<double, double>& {
		if (!endOffsets) {
			timeline_.Materialize((int)item.RollEndIndex);
			endOffsets = offsetsOf(end);
		}
		return *endOffsets;
	};

	double x = itemX;
	double y = itemY;
	// 小節線・連打・風船は位置に関係なく描く
	const bool inRange = field.InRange(ox + x, oy + y) || (item.Barline || IsRollOrBalloonType(item.Type));
	const bool suddenVisible = item.SuddenFlag == 0 || item.SuddenFlag == 1;
	const bool visible = inRange && suddenVisible && item.DisplayFlag;
	bool onBranch = cd.OnPlayableBranch(item);

	// 風船は叩き終わったら終点から流れる
	if (IsBalloonType(item.Type) && item.BalloonFlag != 1 && end.AbsTime < nowTime) {
		x = endOffset().first;
		y = endOffset().second;
	}

	double slideY = 0;
	if (auto slide = BranchSlideOffset(item.DrawBranch)) {
		onBranch = true;
		slideY = *slide;
		y += slideY;
	}

	if (!(visible && onBranch)) { return std::nullopt; }

	CullCheck::Planned planned;
	planned.x = x;
	planned.y = y;
	planned.screenCulled = item.Barline; // 小節線 (とその上のノーツ) は画面に映るかで除かれる (連打・風船は必ず候補)
	NoteSprite& sprite = planned.sprite;
	sprite.index = index;
	sprite.type = item.Type;
	sprite.barline = item.Barline;
	sprite.branchStart = item.BranchStart;
	sprite.x = x;
	sprite.y = y;
	// 小節線は風船の状態に関係なく、そのノーツ本来の位置を流れる
	sprite.barlineX = itemX;
	sprite.barlineY = itemY + slideY;
	sprite.theta = (item.ScrollPolarFlag ? ((2 * std::numbers::pi) / item.ScrollDivValue) * item.ScrollTheta * -1 : std::atan2(item.Scrolli, item.Scroll)) + item.Angle;
	sprite.barlineTheta = sprite.theta;
	sprite.size = item.Size;
	// (#BARLINESIZE は譜面の px)
	sprite.barlineWidth = item.BarlineSizeW * item.Size * ctx_.field.ChartScale();
	sprite.barlineHalfLength = (item.BarlineSizeH / 2) * item.Size * ctx_.field.ChartScale();
	sprite.tinted = true;
	sprite.addR = (int)(item.ColorR - 255);
	sprite.addG = (int)(item.ColorG - 255);
	sprite.addB = (int)(item.ColorB - 255);
	sprite.alpha = (int)item.Alpha;
	sprite.dummy = item.DummyFlag;
	sprite.centerMarkerInset = 0;
	if (IsRollType(item.Type)) {
		sprite.rollStartX = itemX;
		sprite.rollStartY = itemY + slideY; // (段の切り替えのアニメーションでは、連打も段と一緒に動かす)
		sprite.rollEndX = endOffset().first;
		sprite.rollEndY = endOffset().second + slideY;
	}
	if (IsBalloonType(item.Type)) {
		if (item.BalloonFlag == 1) { sprite.x = 0; sprite.y = 0; }
		if (item.BalloonFlag == 2) { sprite.x = endOffset().first; sprite.y = endOffset().second + slideY; }
	}
	return planned;
}

void PlayingRenderer::PlanTmgNotes() {
	ChartData& cd = ctx_.session.chart;
	const PlayField& field = ctx_.field;
	auto& notes = cd.TMGNoteDatas;
	const double nowTime = NoteClock();

	inspector_.PollMouse(ctx_.mouse);

	PlayPerf& perf = ctx_.session.perf;
	{
		PerfMeter::Scope measure(perf.timeline);
		timeline_.UpdateTmg(nowTime);
	}

	if (cd.ScrollType != SCROLLType::Normal) {
		// BMSCROLL/HBSCROLL: 基準のノーツ (BMFlag・先頭) からの道のりを、流れの順 (NoteIndex::Flow) に、ノーツごとの速さ (BPM × HISPEED) で足していく。
		// (今の速さで割って時刻に直さないので、HISPEED が 0 でも割らずに済む)
		PerfMeter::Scope measure(perf.bmTime);
		const std::vector<NoteIndex::FlowRun>& flow = ctx_.session.index.Flow();
		for (const NoteIndex::FlowRun& run : flow) {
			double anchor = 0;
			double distance = 0;
			double gap = run.gap; // 1 つ前のノーツからの時間
			const TMGNoteData* previous = nullptr; // 元の流れの、1 つ前のノーツ
			if (run.before >= 0) {
				previous = &notes[flow[run.before].last];
				anchor = previous->BMTime;
				distance = previous->BMDistance;
			}
			for (int i = run.first; i <= run.last; ++i) {
				TMGNoteData& item = notes[i];
				if (item.Overlay()) { continue; }
				if (item.BMFlag || previous == nullptr) {
					anchor = item.AbsTime;
					distance = 0;
				}
				else { distance += gap * (previous->BPM * previous->HiSpeed); }
				item.BMTime = anchor;
				item.BMDistance = distance;
				previous = &item;
				gap = item.RelaTime + item.DelayTime;
			}
		}
		// #LAYERSTART で重ねたノーツは、元の流れの同じ時刻の場所に置く (そこに元の流れのノーツがあれば、そのノーツと同じ位置になる)。
		// 重ねた範囲の中の BPM・HISPEED は、流れる速さには効かない (流れは元の範囲が決める)
		for (const NoteIndex::OverlayNote& overlay : ctx_.session.index.OverlayNotes()) {
			TMGNoteData& item = notes[overlay.note];
			const TMGNoteData& base = notes[overlay.base];
			const double speed = base.BPM * base.HiSpeed;
			if (item.BMFlag) { // 過ぎた: 元の流れの、その場所の速さで離れていく
				item.BMTime = nowTime;
				item.BMDistance = (item.AbsTime - nowTime) * speed;
			}
			else {
				item.BMTime = base.BMTime;
				item.BMDistance = base.BMDistance + overlay.since * speed;
			}
		}
	}

	// 注意: 判定枠の位置 (origin) はフレーム冒頭の値を使う (旧実装どおり、JPOSSCROLL の反映は 1 フレーム遅れる)
	const double ox = field.OriginX();
	const double oy = field.OriginY();

	// 奥 (後ろのノーツ) から描く。画面外と確実に分かるノーツは除いておく (NoteCuller)
	const std::vector<int>* candidates = nullptr;
	{
		const long long startNs = Clock::NowNs();
		candidates = &CullCandidates(nowTime, ox, oy);
		// 先に全部の位置を決め、画面をほぼ不透明に覆う小節線があれば、それより奥 (先に描くもの) は、覆われない画面の端の帯だけに描く。
		// (背景に使う画面いっぱいの小節線が止まったまま重なっていく譜面で、隠れた分まで塗って GPU の負担が増え続けていた。
		//  端の、一部だけ覆われる画素には奥の色が透けるので、そこは今までどおり描いて見た目を変えない)
		const bool clipFree = ctx_.config.ScrollFieldExtension; // (スクロール枠で切っているときは、描く範囲を重ねられないので使わない)
		for (int i : *candidates) {
			const auto planned = PlanTmgNote(i, nowTime, ox, oy);
			if (!planned) { continue; }
			if (inspector_.IsSelecting()) {
				const int selectedIndex = inspector_.SelectedIndex((int)notes.size());
				timeline_.Materialize(selectedIndex);
				const auto [selectedX, selectedY] = field.NoteOffsets(notes[selectedIndex], cd, nowTime, cd.NowBPM, cd.NowHiSpeed);
				inspector_.ConsiderNote(i, ox + planned->x, oy + planned->y, ox + selectedX, oy + selectedY);
			}
			if (clipFree && !ctx_.config.DebugBound) {
				if (auto rect = noteRenderer_.BarlineCoveredRect(planned->sprite, ox, oy, ctx_.skin.ScreenX, ctx_.skin.ScreenY)) {
					firstVisible_ = plannedNotes_.size();
					covered_ = rect;
				}
			}
			plannedNotes_.push_back(planned->sprite);
		}
		noteCounts_ = NoteCounts{ (int)notes.size(), (int)candidates->size(), (int)plannedNotes_.size(), (int)firstVisible_, VisibleNoteCount(ox, oy) };
		planSeconds_ = (Clock::NowNs() - startNs) / 1e9;
	}

	// カリングの確認 (候補から漏れたのに描かれるノーツを数える。処理時間には含めない)
	RunCullCheck(*candidates, (int)notes.size(), nowTime, ox, oy,
		[&](int i) { return PlanTmgNote(i, nowTime, ox, oy); },
		[&](int i, const CullCheck::Planned&, FixedText<512>& text) {
			const TMGNoteData& n = notes[i];
			text.Format("abs=%s delay=(%sms, %s, %s) bpm=%s scroll=(%s, %s) polar=%d(%s, %s, %s) size=%s sudden=%d grad=%d branch=%d/%d origin=(%s, %s)",
				Fixed(n.AbsTime, 3).c_str(), Shortest(n.JudgeDelaySec).c_str(), Shortest(n.JudgeDelayX).c_str(), Shortest(n.JudgeDelayY).c_str(),
				Shortest(n.BPM).c_str(), Shortest(n.Scroll).c_str(), Shortest(n.Scrolli).c_str(),
				n.ScrollPolarFlag ? 1 : 0, Shortest(n.ScrollRadius).c_str(), Shortest(n.ScrollDivValue).c_str(), Shortest(n.ScrollTheta).c_str(),
				Shortest(n.Size).c_str(), n.SuddenFlag,
				(int)ctx_.session.chart.GradationFlagOf(n), (int)n.IsBranch, (int)n.DrawBranch, Fixed(ox, 1).c_str(), Fixed(oy, 1).c_str());
			if (const NoteCuller::NoteBound* bound = ctx_.culler.BoundOf(i)) {
				text.Append(" bound: screen=%d time=%s±%s k=%s margin=%s", bound->screen ? 1 : 0, Fixed(bound->time, 3).c_str(),
					Fixed(bound->halfWidth, 3).c_str(), Shortest(bound->k).c_str(), Shortest(bound->margin).c_str());
			}
			else {
				text.Append(" bound: (not listed)");
			}
		});
}

// 譜面制作モード: 現在の小節番号
FixedText<128> PlayingRenderer::EditPositionText() const {
	const ChartData& cd = ctx_.session.chart;
	FixedText<128> text;
	text.Format("(%d/%d)", cd.BarlineIndex, (int)cd.BarlineDatas.size() - 1);
	if (ctx_.config.GridScreen) {
		text.Append(", ");
		ctx_.grid.AppendSummary(text);
	}
	return text;
}

void PlayingRenderer::DrawEditPosition() {
	const ChartData& cd = ctx_.session.chart;
	const double fieldHeight = ctx_.skin.Lane.height;
	LabelText::Draw(
		(float)ctx_.field.OriginX(),
		(float)(ctx_.field.OriginY() - (fieldHeight / 2)),
		Rgb(255, 255, 255), Rgb(16, 16, 32), 192,
		EditPositionText().c_str());
}

void PlayingRenderer::DrawDebugInfo() {
	const ChartData& cd = ctx_.session.chart;
	const unsigned int white = Rgb(255, 255, 255);
	const unsigned int gray = Rgb(128, 128, 128);
	// 毎フレーム描くので、文字列はスタック上の固定長バッファで組み立てる (ヒープを使わない)
	std::array<FixedText<160>, 13> lines;
	lines[0].Format("NowTime:%s*%s", Fixed(cd.NowClock.Now(ctx_.config.FrameCountTimer, ctx_.config.FastDrawRate), 8).c_str(), Fixed(cd.PlaySpeed, 6).c_str());
	lines[1].Format("NowBPM:%s", Fixed(cd.NowBPM, 8).c_str());
	lines[2].Format("NowHiSpeed:%s", Fixed(cd.NowHiSpeed, 8).c_str());
	lines[3].Format("NowActiveRollNum:(r:%d,b:%d)", cd.NowActiveRollNum, cd.NowActiveBalloonNum);
	lines[4].Format("Soul:(%ld/%ld)", cd.SoulProgress, cd.SoulMaxProgress);
	lines[5].Format("Score:(g:%ld,o:%ld,b:%ld,l:%ld,r:%s) MaxCombo:%ld", cd.Good, cd.Ok, cd.Bad, cd.Roll, Fixed(cd.Rate, 3).c_str(), ctx_.session.maxCombo);
	lines[6].Format("BranchScore:(g:%ld,o:%ld,b:%ld,l:%ld,r:%s)", cd.BranchGood, cd.BranchOk, cd.BranchBad, cd.BranchRoll, Fixed(cd.BranchRate, 3).c_str());
	// 処理時間 (平均/最大 ms)。ロジックは 1 ティック、描画は 1 フレームあたり
	const PlayPerf& perf = ctx_.session.perf;
	auto ms = [](const PerfMeter& meter) { return Fixed(meter.Average() * 1000, 3) + "/" + Fixed(meter.Peak() * 1000, 3); };
	lines[7].Format("Logic ms: progress %s branch %s judge %s", ms(perf.progress).c_str(), ms(perf.branches).c_str(), ms(perf.judge).c_str());
	lines[8].Format("Draw ms: timeline %s bmtime %s notes %s skin %s", ms(perf.timeline).c_str(), ms(perf.bmTime).c_str(), ms(perf.notes).c_str(), ms(perf.skin).c_str());
	// 曲の再生位置と演奏の時計のずれ (実時間。ms で表示。正なら曲が遅れている) と、合わせた回数
	const SongSync& sync = ctx_.session.songSync;
	if (sync.Measured()) {
		lines[9].Format("SongSync: drift %sms, corrected %d (last %sms, threshold %sms, start delay %sms)",
			SignedFixed(sync.Drift() * 1000, 1).c_str(), sync.Corrections(), SignedFixed(sync.LastCorrection() * 1000, 1).c_str(),
			Shortest(ctx_.config.SongSyncThreshold).c_str(), Fixed(sync.StartDelay() * 1000, 1).c_str());
	}
	else {
		lines[9].Format("SongSync: -");
	}
	// ノーツの数 (描いたもの / カリングの候補 / 全部。behind は画面を覆う小節線より奥で、端の帯だけに描いたもの)
	lines[10].Format("Notes: drawn %d / candidates %d / total %d, behind cover %d", noteCounts_.drawn, noteCounts_.candidates, noteCounts_.total, noteCounts_.behindCover);
	// 譜面: 形式・演奏環境・曲の前の空白 (最初のノーツが見えるように足した分を含む)・今の分岐
	auto branchName = [](BranchType branch) {
		switch (branch) {
		case BranchType::Normal: return "Normal";
		case BranchType::Expert: return "Expert";
		case BranchType::Master: return "Master";
		default: return "-";
		}
	};
	lines[11].Format("Chart: %s env %s, blank %ss, branch %s", cd.TJAChartFlag ? "TJA" : "TMG", GameConfig::EnvironmentName(cd.Environment),
		Fixed(cd.BlankTime, 3).c_str(), branchName(cd.NowBranchFlag));
	// カリングの確認 (DebugCullCheck のときだけ)
	const int count = ctx_.config.DebugCullCheck ? 13 : 12;
	if (ctx_.config.DebugCullCheck) { cullCheck_.Status(lines[12]); }
	for (int row = 0; row < count; ++row) {
		const bool alert = row == 12 && cullCheck_.HasMisses();
		LabelText::Console(0, (float)(row * 16), alert ? Rgb(255, 96, 96) : white, gray, 128, debugPadder_.Pad(row, lines[row].c_str()).c_str());
	}
}

} // namespace tmg
