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
	ctx_.grid.Draw(ctx_.field);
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

	const bool hasNote = item.Type >= '1' && item.Type <= '9';
	const bool showNote = hasNote && !suddenHidden;
	const bool showBarline = item.Barline;
	double barlineX = itemX;
	double barlineY = itemY;
	if (barlineIgnoresSudden) {
		// 小節線は SUDDEN で止まらずに流れる位置
		TJANoteData moving = item;
		moving.SuddenFlag = 0;
		std::tie(barlineX, barlineY) = offsetsOf(moving);
	}
	if (item.Type == '9' && item.DummyFlag && (item.JiroTimedPosition || item.JiroFollowNote >= 0)) {
		// 次郎のくす玉は始点と終点が判定枠を挟む間だけ枠に留まり、通過後は終点の位置を流れる。
		// 大カッに重ねた始点も、終点に切り替わると譜面で指定した間隔だけ大カッの後ろを流れる。
		const double endX = endOffset().first;
		x = endX > 0 ? (std::max)(0.0, x) : endX;
	}
	// (ノーツを描かず小節線だけ描くときは、小節線の位置で見る)
	bool inRange = showNote || !showBarline ? field.InRange(ox + x, oy + y) : field.InRange(ox + barlineX, oy + barlineY);
	bool shown = cd.OnPlayableBranch(item);
	const bool judgeableBalloon = IsBalloonType(item.Type) && !item.DummyFlag;

	// 連打は始点か終点が見えていれば描く
	if (!inRange && showNote && IsRollType(item.Type)) { inRange = item.RollFlag || field.InRange(ox + endOffset().first, oy + endOffset().second); }
	// 風船は叩いている間は判定枠に留まり、終わったら終点から流れる
	if (judgeableBalloon) {
		if (item.BalloonFlag == 1) { inRange = true; }
		else if (end.AbsTime < nowTime) {
			x = endOffset().first;
			y = endOffset().second;
			inRange = field.InRange(ox + x, oy + y);
		}
	}

	// 段の切り替えのアニメーション
	double slideY = 0;
	if (auto slide = BranchSlideOffset(item.IsBranch)) {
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
	// 小節線は風船の状態に関係なく、そのノーツ本来の位置を流れる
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
		sprite.rollStartX = itemX;
		sprite.rollStartY = itemY + slideY;
		sprite.rollEndX = endOffset().first;
		sprite.rollEndY = endOffset().second + slideY;
	}
	if (judgeableBalloon) {
		if (item.BalloonFlag == 1) { sprite.x = 0; sprite.y = 0; }
		if (item.BalloonFlag == 2) { sprite.x = endOffset().first; sprite.y = endOffset().second + slideY; }
	}
	return planned;
}

// ------------------------------------------------------------
// 太鼓さん大次郎の再現 (DaijiroEnvironment)
// ------------------------------------------------------------

// 描くものは DaijiroSprites が決める (音符と小節線は別々のもの。重なっていれば、絵と位置が違う)。ここでは、その位置を求める
void PlayingRenderer::PlanDaijiroNotes(double nowTime, double ox, double oy) {
	const ChartData& cd = ctx_.session.chart;
	const PlayField& field = ctx_.field;
	const Skin& skin = ctx_.skin;
	const auto& notes = cd.TJANoteDatas;
	const auto slideEnds = BranchTransition::Ends(cd.NowBranchAnimation);
	ctx_.session.index.Refresh(cd);
	for (const DaijiroSprites::Item& item : ctx_.daijiroSprites.Update(cd, ctx_.session.index.BuildRevision(), field.DaijiroVanishTravel(), nowTime)) {
		const DaijiroElement& picture = cd.DaijiroElements[(size_t)item.picture];
		const DaijiroElement& place = cd.DaijiroElements[(size_t)item.place];
		const TJANoteData& note = notes[(size_t)picture.note];
		if (!picture.barline && note.Type == '8') { continue; } // (始点の無い 8 は、数えるだけで絵が無い)
		auto offsetsOf = [&](const TJANoteData& n) { return field.NoteOffsets(n, cd, nowTime, cd.NowBPM); };

		// 叩いている風船・くす玉は判定枠に留まる
		const TJANoteData& placeNote = notes[(size_t)place.note];
		const bool held = !place.barline && IsBalloonType(placeNote.Type) && placeNote.BalloonFlag == 1;
		const auto [x, y] = held ? std::pair{ 0.0, 0.0 } : offsetsOf(placeNote);
		// 連打は、絵の要素の長さのまま、始点を位置の要素に合わせる
		double endX = x, endY = y;
		const bool roll = !picture.barline && IsRollType(note.Type);
		if (roll && (int)note.RollEndIndex > picture.note && note.RollEndIndex < notes.size()) {
			const auto [headX, headY] = offsetsOf(note);
			const auto [tailX, tailY] = offsetsOf(notes[note.RollEndIndex]);
			// (終わりの時刻が無限大になる連打 (途中に #BPMCHANGE 0) は、始点だけ描く)
			if (std::isfinite(tailX) && std::isfinite(tailY)) {
				endX += tailX - headX;
				endY += tailY - headY;
			}
		}
		if (!(roll ? field.SegmentInRange(ox + x, oy + y, ox + endX, oy + endY) : field.InRange(ox + x, oy + y))) { continue; }

		// 段の切り替えのアニメーション: 見えるかが変わった範囲だけを、段と一緒に動かす (前から見えていて残るダミーなどは動かさない)
		double slideY = 0;
		if (slideEnds && note.DaijiroRange >= 0 && cd.DaijiroRanges[(size_t)note.DaijiroRange].ChangedBy == cd.DaijiroAnimationGroup) {
			slideY = BranchSlideOffset(cd.Shows(note) ? slideEnds->second : slideEnds->first).value_or(0);
		}

		// 小節線のすぐ手前に、同じノーツの音符を描くなら、1 つにまとめる (ふつうの譜面では、いつもそうなる)
		const bool joins = !picture.barline && !plannedNotes_.empty() && plannedNotes_.back().index == picture.note && plannedNotes_.back().barline && !plannedNotes_.back().IsNote();
		NoteSprite& sprite = joins ? plannedNotes_.back() : plannedNotes_.emplace_back();
		sprite.index = picture.note;
		sprite.x = x;
		sprite.y = y + slideY;
		if (picture.barline) {
			sprite.barline = true;
			sprite.barlineX = sprite.x;
			sprite.barlineY = sprite.y;
		}
		else { sprite.type = note.Type; }
		sprite.branchStart = note.BranchStart;
		sprite.theta = std::atan2(note.Scrolli, note.Scroll);
		sprite.barlineTheta = sprite.theta;
		sprite.barlineWidth = note.BranchStart ? skin.Barline.branchWidth : skin.Barline.width;
		sprite.barlineHalfLength = skin.Barline.height / 2;
		sprite.centerMarkerInset = 2;
		if (roll) {
			sprite.rollStartX = x;
			sprite.rollStartY = y + slideY;
			sprite.rollEndX = endX;
			sprite.rollEndY = endY + slideY;
		}
	}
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

	if (cd.Daijiro()) {
		// (出ているものは時刻の順にたどって選ぶので、カリングは使わない)
		const long long startNs = Clock::NowNs();
		PlanDaijiroNotes(nowTime, ox, oy);
		noteCounts_ = NoteCounts{ (int)notes.size(), ctx_.daijiroSprites.ActiveCount(), (int)plannedNotes_.size(), 0, VisibleNoteCount(ox, oy) };
		planSeconds_ = (Clock::NowNs() - startNs) / 1e9;
		return;
	}

	// 奥 (後ろのノーツ) から描く。画面外と確実に分かるノーツは除いておく (NoteCuller)
	const std::vector<int>* candidates = nullptr;
	{
		const long long startNs = Clock::NowNs();
		candidates = &CullCandidates(nowTime, ox, oy);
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
