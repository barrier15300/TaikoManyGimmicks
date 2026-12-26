// 譜面エディター: タイムラインの目盛り (ドラッグで時刻を送る) と、トランスフォームで選んだ音符の帯
//
// 目盛り: ドラッグした時刻 (小節の途中でも) のゲームの状態を作って映す (PlayingScene が ScrubTime を見る)
// 帯 (トランスフォームで選んでいるとき、タイムラインの下):
//   判定のずれ: 判定の時刻 (ひし形) から、見た目で着く時刻 (丸) まで。丸をドラッグすると #JUDGEDELAY の秒数が変わる
//   見える区間: 出る・動き出す・消える時刻。端をドラッグして決める (#SUDDEN・#NOTESPAWN。書く命令は VisibleSpan が選ぶ)。右クリックで無しにする
//   GRADATION: キーをひし形で並べる。ドラッグで時刻を動かす・キーのダブルクリックでその時刻へ送る・間のダブルクリックで足す・右クリックで消す。値の変わり方の線も出す。
//     間の右クリック: そこにキーを足す・その区間の進み方と曲線を選ぶ (区間ごとに決めていれば、区間の間に名前を出す)
#include "EditorUi/ChartEditor.h"
#include "App/GameContext.h"
#include "EditorUi/ChartEditorUi.h"

#if TMG_EDITOR
#include "EditorUi/ChartEditorDraw.h"

namespace tmg {

namespace {

using Group = NoteTransform::Group;

constexpr float kHandleReach = 8;
constexpr float kRow = 20;        // 帯の 1 行の高さ
constexpr float kGradRow = 46;    // GRADATION の行の高さ
constexpr ColorA kDelayColor = Rgba(255, 210, 60);
constexpr ColorA kSpanColor = Rgba(120, 200, 255);
constexpr ColorA kGradColor = Rgba(120, 220, 220);

ColorA Faded(ColorA color, int alpha) { return (color & 0x00FFFFFF) | ((ColorA)alpha << 24); }

void Diamond(gui::DrawList* draw, Vec2 at, float r, ColorA color, bool filled) {
	const Vec2 a(at.x, at.y - r), b(at.x + r, at.y), c(at.x, at.y + r), d(at.x - r, at.y);
	if (filled) { draw->FillQuad(a, b, c, d, color); }
	else { draw->Quad(a, b, c, d, color, 1.5f); }
}

} // namespace

double ChartEditor::SnapTransformTime(double seconds, double noteBpm) const {
	if (ui_->Io().ctrl) { return seconds; }
	const double unit = TransformTimeUnit(noteBpm);
	return unit > 0 ? std::round(seconds / unit) * unit : seconds;
}

// ------------------------------------------------------------
// 目盛り
// ------------------------------------------------------------

void ChartEditor::DrawTimeRuler(const TimeAxisView& view, float top, float bottom) {
	const ChartData& cd = ctx_.session.chart;
	ui_->SetCursorPos(Vec2(view.left, top));
	ui_->InvisibleButton("##ruler", Vec2((std::max)(view.right - view.left, 1.0f), bottom - top));
	double time = 0;
	HandleTimeAxisInput(view.left, view.right - view.left, time, false);
	const bool active = ui_->IsItemActive() && ui_->IsMouseDown(gui::MouseLeft);
	if (ui_->IsItemHovered() || active) { ui_->SetCursor(gui::Cursor::ResizeEW); }
	scrubDragging_ = active;
	if (active) { ScrubTo(time); }
	view.draw->Fill(Vec2(view.left, top), Vec2(view.right, bottom), Rgba(44, 44, 50));
	// 小節の番号 (重ならないものだけ。先に場所を取るのは、カーソルの小節・元の流れの小節・#LAYERSTART で重ねた小節の順)
	std::array<std::vector<int>, 3> labelled;
	for (int i = 0; i < (int)cd.BarlineDatas.size(); ++i) {
		const BarlineData& bar = cd.BarlineDatas[(size_t)i];
		if (view.Visible(view.X(bar.AbsTime), 0)) { labelled[i == cd.BarlineIndex && cd.ChartCreateMode ? 0 : bar.Overlay() ? 2 : 1].push_back(i); }
	}
	LabelSpots spots;
	for (size_t order = 0; order < labelled.size(); ++order) {
		for (const int i : labelled[order]) {
			const float x = view.X(cd.BarlineDatas[(size_t)i].AbsTime);
			view.draw->Line(Vec2(x, top), Vec2(x, bottom), order == 0 ? EditorDraw::CursorBarColor : EditorDraw::BarlineColor);
			const std::string number = std::to_string(i);
			if (spots.Take(x + 2, ui_->TextSize(number).x + 6)) {
				view.draw->Text(Vec2(x + 2, top + 1), order == 0 ? EditorDraw::CursorBarColor : EditorDraw::DimTextColor, number);
			}
		}
	}
	const float now = view.X(cd.NowTime);
	view.draw->FillTriangle(Vec2(now - 6, top), Vec2(now + 6, top), Vec2(now, top + 8), EditorDraw::PlayheadColor);
	if (ui_->IsItemHovered() && !active) {
		ui_->SetTooltip(ctx_.lang.Format("{0} 秒 (ドラッグで時刻を送る。, と . で 1 コマずつ)", EditorUi::Seconds(time)));
	}
}

// ------------------------------------------------------------
// 帯
// ------------------------------------------------------------

float ChartEditor::TransformBandsHeight() {
	if (PrimaryEntry() == nullptr || !ctx_.scene.Is(SceneId::Playing)) { return 0; }
	return (ctx_.session.chart.IsTmg() ? kRow : 0) + kRow + (ActiveGradation() != nullptr ? kGradRow : 0) + 4;
}

void ChartEditor::DrawTransformBands(const TimeAxisView& view, float top, float bottom) {
	TransformState& t = transform_;
	const Localization& lang = ctx_.lang;
	const bool tmg = ctx_.session.chart.IsTmg();
	TransformEntry* primary = PrimaryEntry();
	if (primary == nullptr) { return; }
	gui::DrawList* draw = view.draw;
	const float width = (std::max)(view.right - view.left, 1.0f);
	ui_->SetCursorPos(Vec2(view.left, top));
	ui_->InvisibleButton("##bands", Vec2(width, (std::max)(bottom - top, 1.0f)), gui::ButtonLeft | gui::ButtonRight);
	const bool hovered = ui_->IsItemHovered(), active = ui_->IsItemActive(), activated = ui_->IsItemActivated(), released = ui_->IsItemDeactivated();
	const bool banding = t.drag >= TransformDrag::Delay;
	double mouseSong = 0;
	const Vec2 mouse = ui_->Io().mouse;
	const double mouseTime = view.viewStart + (mouse.x - view.left) / view.pxPerSec + view.blankTime; // (譜面の時刻)

	draw->Fill(Vec2(view.left, top), Vec2(view.right, bottom), Rgba(24, 24, 28));
	draw->Line(Vec2(view.left, top), Vec2(view.right, top), Rgba(255, 255, 255, 50));
	const float judgeX = view.X(primary->liveTime);
	draw->Line(Vec2(judgeX, top), Vec2(judgeX, bottom), Faded(EditorDraw::CursorBarColor, 120));

	// つまめるもの
	class Handle {
	public:
		TransformDrag drag;
		Vec2 at;
		int key;
		bool set; // 値がある (無ければ、ドラッグすると付く)
		std::string tip;
	};
	std::vector<Handle> handles;
	auto rowLabel = [&](float y, const std::string& text) {
		const Vec2 size = ui_->TextSize(text);
		draw->Fill(Vec2(view.left, y + 1), Vec2(view.left + size.x + 8, y + size.y + 2), Rgba(24, 24, 28, 220));
		draw->Text(Vec2(view.left + 4, y + 1), EditorDraw::DimTextColor, text);
	};
	float y = top + 2;
	const std::vector<TransformEntry*> picked = PickedEntries();

	// ---- 判定のずれ ----
	if (tmg) {
		const float mid = y + kRow / 2;
		const NoteTransform* edited = EditedTransform(Group::Delay);
		for (const TransformEntry* entry : picked) {
			if (entry == primary || entry->desired.delaySec == 0) { continue; }
			draw->Line(Vec2(view.X(entry->liveTime), mid), Vec2(view.X(entry->liveTime + entry->desired.delaySec), mid), Faded(kDelayColor, 90), 2);
		}
		const float end = view.X(primary->liveTime + edited->delaySec);
		draw->Line(Vec2(judgeX, mid), Vec2(end, mid), kDelayColor, 3);
		Diamond(draw, Vec2(judgeX, mid), 5, EditorDraw::CursorBarColor, true);
		draw->Disc(Vec2(end, mid), 5.5f, kDelayColor);
		draw->Circle(Vec2(end, mid), 5.5f, Rgba(0, 0, 0, 160));
		handles.push_back({ TransformDrag::Delay, Vec2(end, mid), -1, true, lang.Format("見た目で着く時刻 (判定のずれ {0} 秒)。ドラッグで変える", NumberParse::ToTrimmed(edited->delaySec, 4)) });
		rowLabel(y, lang.Tr("判定のずれ"));
		y += kRow;
	}
	// ---- 見える区間 ----
	const VisibleSpan span = VisibleSpan::Of(primary->desired);
	const float spanTop = y + 4, spanBottom = y + kRow - 4, spanMid = y + kRow / 2;
	float appearX = 0, vanishX = 0;
	{
		auto xOf = [&](const TransformEntry& entry, const std::optional<double>& seconds, float none) { return seconds ? view.X(entry.liveTime - *seconds) : none; };
		for (const TransformEntry* entry : picked) {
			if (entry == primary) { continue; }
			const VisibleSpan other = VisibleSpan::Of(entry->desired);
			draw->Line(Vec2(xOf(*entry, other.appear, view.left), spanMid), Vec2(xOf(*entry, other.vanish, view.right), spanMid), Faded(kSpanColor, 60), 2);
		}
		appearX = xOf(*primary, span.appear, view.left + 8);
		vanishX = xOf(*primary, span.vanish, view.right - 8);
		const float moveX = span.move ? view.X(primary->liveTime - *span.move) : appearX;
		draw->Fill(Vec2((std::max)(appearX, view.left), spanTop), Vec2((std::min)(vanishX, view.right), spanBottom), Faded(kSpanColor, 110));
		if (span.move) {
			// 止まっている間: 斜線
			draw->PushClip(Vec2(appearX, spanTop), Vec2(moveX, spanBottom));
			for (float x = appearX - 10; x < moveX; x += 7) { draw->Line(Vec2(x, spanBottom), Vec2(x + 10, spanTop), Rgba(20, 40, 70, 220), 2); }
			draw->PopClip();
		}
		auto triangle = [&](float x, float direction, bool set) {
			const Vec2 a(x, spanTop - 2), b(x, spanBottom + 2), c(x + 8 * direction, spanMid);
			if (set) { draw->FillTriangle(a, b, c, kSpanColor); }
			else { draw->Triangle(a, b, c, Faded(kSpanColor, 150)); }
		};
		triangle(appearX, 1, span.appear.has_value());
		const bool settable = !ctx_.session.chart.Daijiro(); // (太鼓さん大次郎の再現では #SUDDEN を書けない)
		if (settable) {
			handles.push_back({ TransformDrag::Appear, Vec2(appearX + 3, spanMid), -1, span.appear.has_value(), span.appear ? lang.Format("出る: 判定の {0} 秒前", NumberParse::ToTrimmed(*span.appear, 4)) : lang.Tr("出る: 初めから (ドラッグで決める)") });
		}
		const float moveHandle = span.move ? moveX : (span.appear ? appearX : view.left + 8) + 16;
		Diamond(draw, Vec2(moveHandle, spanMid), 5.5f, span.move ? Rgba(255, 255, 255) : Faded(kSpanColor, 150), span.move.has_value());
		if (settable) {
			handles.push_back({ TransformDrag::Motion, Vec2(moveHandle, spanMid), -1, span.move.has_value(), span.move ? lang.Format("動き出す: 判定の {0} 秒前", NumberParse::ToTrimmed(*span.move, 4)) : lang.Tr("動き出す: 止まらない (右へドラッグで、止まる時間を決める)") });
		}
		if (tmg) {
			triangle(vanishX, -1, span.vanish.has_value());
			handles.push_back({ TransformDrag::Vanish, Vec2(vanishX - 3, spanMid), -1, span.vanish.has_value(), span.vanish ? lang.Format("消える: 判定の {0} 秒前", NumberParse::ToTrimmed(*span.vanish, 4)) : lang.Tr("消える: 消えない (ドラッグで決める)") });
		}
		rowLabel(y, lang.Tr("見える区間"));
		y += kRow;
	}
	// ---- GRADATION ----
	GradationEdit* grad = ActiveGradation();
	float gradTop = y + 2, gradBottom = y + kGradRow - 2;
	if (grad != nullptr) {
		const double start = grad->KeyTime(0), end = grad->KeyTime(grad->keys.size() - 1);
		const float x0 = view.X(start), x1 = view.X(end);
		draw->Fill(Vec2(x0, gradTop), Vec2(x1, gradBottom), Faded(kGradColor, 30));
		const int field = ShownGradField(*grad);
		if (x1 - x0 > 4) { DrawGradationCurve(*grad, field, Vec2(x0, gradTop), Vec2(x1, gradBottom - 10), start, end); }
		// (区間ごとに進み方・曲線を決めていれば、区間の間に名前を出す。入らなければ出さない)
		for (size_t k = 0; k + 1 < grad->keys.size() && !grad->setting.each.empty(); ++k) {
			const GradationEase ease = grad->setting.EaseOf(k);
			const std::string name = std::string(GradationSetting::ModeNames[(size_t)ease.mode]) + " " + ease.CurveName();
			const float left = view.X(grad->KeyTime(k)), right = view.X(grad->KeyTime(k + 1)), width = ui_->TextSize(name).x;
			if (right - left > width + 16) { draw->Text(Vec2((left + right - width) / 2, gradBottom - ui_->LineHeight() - 1), Faded(kGradColor, 200), name); }
		}
		for (size_t k = 0; k < grad->keys.size(); ++k) {
			const Vec2 at(view.X(grad->KeyTime(k)), gradBottom - 6);
			Diamond(draw, at, 6, (int)k == t.editKey ? Rgba(255, 210, 60) : kGradColor, true);
			handles.push_back({ TransformDrag::Key, at, (int)k, true, lang.Format("キー {0}: {1} 秒。ドラッグで時刻を動かす (ダブルクリックでその時刻へ送る・右クリックで消す)", (int)k + 1, EditorUi::Seconds(grad->KeyTime(k) - view.blankTime)) });
		}
		rowLabel(y, lang.Tr("GRADATION") + ": " + lang.Tr(GradFieldLabel(field)));
	}
	const float now = view.X(ctx_.session.chart.NowTime);
	draw->Line(Vec2(now, top), Vec2(now, bottom), EditorDraw::PlayheadColor, 2);

	// ---- マウス ----
	const Handle* under = nullptr;
	float nearest = kHandleReach;
	for (const Handle& handle : handles) {
		const float distance = (std::max)(std::abs(mouse.x - handle.at.x), std::abs(mouse.y - handle.at.y) * 0.8f);
		if (distance <= nearest) {
			nearest = distance;
			under = &handle;
		}
	}
	const bool usable = TransformUsable();
	const bool inSpan = mouse.y >= spanTop - 2 && mouse.y <= spanBottom + 2 && mouse.x > appearX && mouse.x < vanishX;
	const bool inGrad = grad != nullptr && mouse.y >= gradTop && mouse.y <= gradBottom && mouse.x >= view.X(grad->KeyTime(0)) && mouse.x <= view.X(grad->KeyTime(grad->keys.size() - 1));
	HandleTimeAxisInput(view.left, width, mouseSong, !banding && under == nullptr && !inSpan && !inGrad);
	if (activated && ui_->IsMouseClicked(gui::MouseLeft) && usable) {
		t.dragStart = t.draft;
		t.dragX = mouseTime;
		if (under != nullptr) {
			t.drag = under->drag;
			t.dragKey = under->key;
			if (under->key >= 0) { t.editKey = under->key; }
		}
		else if (inSpan && (span.appear || span.move || span.vanish)) { t.drag = TransformDrag::SpanAll; }
		else if (inGrad) { t.drag = TransformDrag::KeysAll; }
	}
	if (active && banding && ui_->IsMouseDragging(gui::MouseLeft, 2)) { UpdateTransformBands(mouseTime); }
	if (banding && !active) { t.drag = TransformDrag::None; }
	if (hovered && under != nullptr && !banding) {
		ui_->SetCursor(gui::Cursor::ResizeEW);
		ui_->SetTooltip(under->tip + "\n" + lang.Tr("Ctrl で刻みに合わせない"));
	}
	// ダブルクリック: キーの時刻へ送る・キーを足す
	if (hovered && under != nullptr && under->drag == TransformDrag::Key && grad != nullptr && ui_->IsMouseDoubleClicked(gui::MouseLeft)) { ScrubTo(grad->KeyTime((size_t)under->key) - view.blankTime); }
	if (hovered && inGrad && under == nullptr && ui_->IsMouseDoubleClicked(gui::MouseLeft) && usable) {
		t.drag = TransformDrag::None;
		AddGradationKey(*grad, (mouseTime - grad->KeyTime(0)) / (std::max)(grad->setting.motionSec, 1e-9));
	}
	if (hovered && inGrad && under == nullptr && !banding) { ui_->SetTooltip(lang.Tr("ダブルクリックでキーを足す・右クリックで、キーを足す・この区間の進み方と曲線")); }
	// 右クリック: 消す (GRADATION の間なら、メニュー)
	if (released && ui_->IsMouseReleased(gui::MouseRight) && under == nullptr && inGrad && usable) {
		t.bandMenuTime = mouseTime;
		ui_->OpenPopup("##gradBandMenu");
	}
	if (grad != nullptr && ui_->BeginPopup("##gradBandMenu")) {
		const double rate = (t.bandMenuTime - grad->KeyTime(0)) / (std::max)(grad->setting.motionSec, 1e-9);
		if (ui_->MenuItem(EditorUi::Label(lang.Tr("ここにキーを足す"), "addKeyHere"))) { AddGradationKey(*grad, rate); }
		// この区間 (前のキーから次のキーまで) の進み方・曲線 (区間ごとに決めていなければ、区間ごとにしてから)
		if (grad->setting.times.size() != grad->keys.size()) { grad->setting.SpreadTimes(grad->keys.size()); }
		double local = 0;
		const auto segment = (size_t)GradationData::KeySegment(grad->setting.times, std::clamp(rate, 0.0, 1.0), local);
		const size_t segments = grad->keys.size() - 1;
		const GradationEase current = grad->setting.EaseOf(segment);
		auto setEase = [&](const GradationEase& ease) {
			if (grad->setting.each.empty() && segments > 1) { grad->setting.SetEach(true, segments, segment); }
			grad->setting.SetEase(segment, ease);
			TouchTransform();
		};
		const std::string range = lang.Format("キー {0}〜{1} の", (int)segment + 1, (int)segment + 2);
		if (ui_->BeginMenu(EditorUi::Label(range + lang.Tr("進み方"), "segmentMode"))) {
			for (int m = 0; m < (int)std::size(GradationSetting::ModeNames); ++m) {
				if (ui_->MenuItem(GradationSetting::ModeNames[m], "", (int)current.mode == m)) { setEase(GradationEase{ (EaseMode)m, current.curve, current.custom }); }
			}
			ui_->EndMenu();
		}
		if (ui_->BeginMenu(EditorUi::Label(range + lang.Tr("曲線"), "segmentCurve"))) {
			for (int c = 0; c < (int)(std::size(GradationSetting::CurveNames) + ctx_.session.chart.Curves.size()); ++c) {
				const GradationEase choice = EaseAt((int)current.mode, c);
				if (ui_->MenuItem(choice.CurveName(), "", choice.CurveName() == current.CurveName())) { setEase(choice); }
			}
			ui_->EndMenu();
		}
		if (!grad->setting.each.empty() && ui_->MenuItem(EditorUi::Label(lang.Tr("区間ごとに決めるのをやめる (どの区間もこの区間のものに)"), "segmentEachOff"))) {
			grad->setting.SetEach(false, segments, segment);
			TouchTransform();
		}
		ui_->EndPopup();
	}
	if (released && ui_->IsMouseReleased(gui::MouseRight) && under != nullptr && usable) {
		switch (under->drag) {
		case TransformDrag::Key: if (grad != nullptr) { RemoveGradationKey(*grad, under->key); } break;
		case TransformDrag::Appear: SetSpan(&VisibleSpan::appear, std::nullopt); break;
		case TransformDrag::Motion: SetSpan(&VisibleSpan::move, std::nullopt); break;
		case TransformDrag::Vanish: SetSpan(&VisibleSpan::vanish, std::nullopt); break;
		case TransformDrag::Delay: ApplyTransformField(TransformField::Of(&NoteTransform::delaySec), 0, TransformCombine::Same, TransformDraft(t.draft)); break;
		default: break;
		}
	}
}

void ChartEditor::UpdateTransformBands(double mouseTime) {
	TransformState& t = transform_;
	const TransformEntry* primary = PrimaryEntry();
	if (primary == nullptr) { return; }
	// つまみ始めたときの値に戻してから、動かし直す
	t.draft.RestoreValues(t.dragStart);
	TouchTransform();
	GradationEdit* grad = ActiveGradation();
	const bool byTime = t.settings.spanByTime;
	auto drag = [&](std::optional<double> VisibleSpan::* member, double seconds) { ApplyTransformField(SpanField(member), seconds, t.settings.combine, t.dragStart, byTime); };
	switch (t.drag) {
	case TransformDrag::Delay:
		ApplyTransformField(TransformField::Of(&NoteTransform::delaySec), SnapTransformTime(mouseTime - primary->liveTime, primary->bpm), t.settings.combine, t.dragStart);
		break;
	case TransformDrag::Appear: drag(&VisibleSpan::appear, SnapTransformTime(primary->liveTime - mouseTime, primary->bpm)); break;
	case TransformDrag::Motion: drag(&VisibleSpan::move, SnapTransformTime(primary->liveTime - mouseTime, primary->bpm)); break;
	case TransformDrag::Vanish: drag(&VisibleSpan::vanish, SnapTransformTime(primary->liveTime - mouseTime, primary->bpm)); break;
	case TransformDrag::SpanAll: {
		const double shift = SnapTransformTime(t.dragX - mouseTime, primary->bpm);
		for (TransformEntry* entry : PickedEntries()) {
			VisibleSpan span = VisibleSpan::Of(entry->desired);
			for (std::optional<double> VisibleSpan::* member : { &VisibleSpan::appear, &VisibleSpan::move, &VisibleSpan::vanish }) {
				if (span.*member) { span.*member = *(span.*member) + shift; }
			}
			span.Write(entry->desired, ctx_.session.chart.IsTmg(), entry->desired.suddenSpawn > 0);
		}
		break;
	}
	case TransformDrag::KeysAll:
		if (grad != nullptr) { grad->setting.offsetSec += SnapTransformTime(t.dragX - mouseTime, grad->bpm); }
		break;
	case TransformDrag::Key: {
		if (grad == nullptr || t.dragKey < 0 || t.dragKey >= (int)grad->keys.size()) { break; }
		GradationSetting& g = grad->setting;
		if (g.times.size() != grad->keys.size()) { g.SpreadTimes(grad->keys.size()); }
		std::vector<double> times; // (譜面の時刻)
		for (size_t k = 0; k < grad->keys.size(); ++k) { times.push_back(grad->KeyTime(k)); }
		const auto k = (size_t)t.dragKey;
		// 始めの音符の判定からの秒数を刻みに合わせる。前後のキーは追い越さない
		constexpr double kGap = 0.001;
		double at = grad->firstTime - SnapTransformTime(grad->firstTime - mouseTime, grad->bpm);
		if (k > 0) { at = (std::max)(at, times[k - 1] + kGap); }
		if (k + 1 < times.size()) { at = (std::min)(at, times[k + 1] - kGap); }
		times[k] = at;
		g.offsetSec = grad->firstTime - times.front();
		g.motionSec = (std::max)(times.back() - times.front(), kGap);
		for (size_t i = 0; i < times.size(); ++i) { g.times[i] = std::clamp((times[i] - times.front()) / g.motionSec, 0.0, 1.0); }
		g.times.front() = 0;
		g.times.back() = 1;
		break;
	}
	default:
		break;
	}
}

} // namespace tmg

#endif
