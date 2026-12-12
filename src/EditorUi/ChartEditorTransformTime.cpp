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
#include <imgui.h>

namespace tmg {

namespace {

using Group = NoteTransform::Group;

constexpr float kHandleReach = 8;
constexpr float kRow = 20;        // 帯の 1 行の高さ
constexpr float kGradRow = 46;    // GRADATION の行の高さ
constexpr ImU32 kDelayColor = IM_COL32(255, 210, 60, 255);
constexpr ImU32 kSpanColor = IM_COL32(120, 200, 255, 255);
constexpr ImU32 kGradColor = IM_COL32(120, 220, 220, 255);

ImU32 Faded(ImU32 color, int alpha) { return (color & 0x00FFFFFF) | ((ImU32)alpha << 24); }

void Diamond(ImDrawList* draw, ImVec2 at, float r, ImU32 color, bool filled) {
	const ImVec2 a(at.x, at.y - r), b(at.x + r, at.y), c(at.x, at.y + r), d(at.x - r, at.y);
	if (filled) { draw->AddQuadFilled(a, b, c, d, color); }
	else { draw->AddQuad(a, b, c, d, color, 1.5f); }
}

} // namespace

double ChartEditor::SnapTransformTime(double seconds, double noteBpm) const {
	if (ImGui::GetIO().KeyCtrl) { return seconds; }
	const double unit = TransformTimeUnit(noteBpm);
	return unit > 0 ? std::round(seconds / unit) * unit : seconds;
}

// ------------------------------------------------------------
// 目盛り
// ------------------------------------------------------------

void ChartEditor::DrawTimeRuler(const TimeAxisView& view, float top, float bottom) {
	const ChartData& cd = ctx_.session.chart;
	ImGui::SetCursorScreenPos(ImVec2(view.left, top));
	ImGui::InvisibleButton("##ruler", ImVec2((std::max)(view.right - view.left, 1.0f), bottom - top));
	double time = 0;
	HandleTimeAxisInput(view.left, view.right - view.left, time, false);
	const bool active = ImGui::IsItemActive() && ImGui::IsMouseDown(ImGuiMouseButton_Left);
	if (ImGui::IsItemHovered() || active) { ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW); }
	scrubDragging_ = active;
	if (active) { ScrubTo(time); }
	view.draw->AddRectFilled(ImVec2(view.left, top), ImVec2(view.right, bottom), IM_COL32(44, 44, 50, 255));
	// 小節の番号 (重ならないものだけ)
	float lastLabel = -1e9f;
	for (int i = 0; i < (int)cd.BarlineDatas.size(); ++i) {
		const BarlineData& bar = cd.BarlineDatas[(size_t)i];
		const float x = view.X(bar.AbsTime);
		if (!view.Visible(x, 0)) { continue; }
		const bool cursor = i == cd.BarlineIndex && cd.ChartCreateMode;
		view.draw->AddLine(ImVec2(x, top), ImVec2(x, bottom), cursor ? EditorDraw::CursorBarColor : EditorDraw::BarlineColor);
		const std::string number = std::to_string(i);
		if (x - lastLabel > ImGui::CalcTextSize(number.c_str()).x + 6 || cursor) {
			view.draw->AddText(ImVec2(x + 2, top + 1), cursor ? EditorDraw::CursorBarColor : EditorDraw::DimTextColor, number.c_str());
			lastLabel = x;
		}
	}
	const float now = view.X(cd.NowTime);
	view.draw->AddTriangleFilled(ImVec2(now - 6, top), ImVec2(now + 6, top), ImVec2(now, top + 8), EditorDraw::PlayheadColor);
	if (ImGui::IsItemHovered() && !active) {
		ImGui::SetTooltip("%s", ctx_.lang.Format("{0} 秒 (ドラッグで時刻を送る。, と . で 1 コマずつ)", EditorUi::Seconds(time)).c_str());
	}
}

// ------------------------------------------------------------
// 帯
// ------------------------------------------------------------

float ChartEditor::TransformBandsHeight() {
	if (PrimaryEntry() == nullptr || !ctx_.scene.Is(SceneId::Playing)) { return 0; }
	return (ctx_.session.chart.TMGChartFlag ? kRow : 0) + kRow + (ActiveGradation() != nullptr ? kGradRow : 0) + 4;
}

void ChartEditor::DrawTransformBands(const TimeAxisView& view, float top, float bottom) {
	TransformState& t = transform_;
	const Localization& lang = ctx_.lang;
	const bool tmg = ctx_.session.chart.TMGChartFlag;
	TransformEntry* primary = PrimaryEntry();
	if (primary == nullptr) { return; }
	ImDrawList* draw = view.draw;
	const float width = (std::max)(view.right - view.left, 1.0f);
	ImGui::SetCursorScreenPos(ImVec2(view.left, top));
	ImGui::InvisibleButton("##bands", ImVec2(width, (std::max)(bottom - top, 1.0f)), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
	const bool hovered = ImGui::IsItemHovered(), active = ImGui::IsItemActive(), activated = ImGui::IsItemActivated(), released = ImGui::IsItemDeactivated();
	const bool banding = t.drag >= TransformDrag::Delay;
	double mouseSong = 0;
	const ImVec2 mouse = ImGui::GetIO().MousePos;
	const double mouseTime = view.viewStart + (mouse.x - view.left) / view.pxPerSec + view.blankTime; // (譜面の時刻)

	draw->AddRectFilled(ImVec2(view.left, top), ImVec2(view.right, bottom), IM_COL32(24, 24, 28, 255));
	draw->AddLine(ImVec2(view.left, top), ImVec2(view.right, top), IM_COL32(255, 255, 255, 50));
	const float judgeX = view.X(primary->liveTime);
	draw->AddLine(ImVec2(judgeX, top), ImVec2(judgeX, bottom), Faded(EditorDraw::CursorBarColor, 120));

	// つまめるもの
	class Handle {
	public:
		TransformDrag drag;
		ImVec2 at;
		int key;
		bool set; // 値がある (無ければ、ドラッグすると付く)
		std::string tip;
	};
	std::vector<Handle> handles;
	auto rowLabel = [&](float y, const std::string& text) {
		const ImVec2 size = ImGui::CalcTextSize(text.c_str());
		draw->AddRectFilled(ImVec2(view.left, y + 1), ImVec2(view.left + size.x + 8, y + size.y + 2), IM_COL32(24, 24, 28, 220));
		draw->AddText(ImVec2(view.left + 4, y + 1), EditorDraw::DimTextColor, text.c_str());
	};
	float y = top + 2;
	const std::vector<TransformEntry*> picked = PickedEntries();

	// ---- 判定のずれ ----
	if (tmg) {
		const float mid = y + kRow / 2;
		const NoteTransform* edited = EditedTransform(Group::Delay);
		for (const TransformEntry* entry : picked) {
			if (entry == primary || entry->desired.delaySec == 0) { continue; }
			draw->AddLine(ImVec2(view.X(entry->liveTime), mid), ImVec2(view.X(entry->liveTime + entry->desired.delaySec), mid), Faded(kDelayColor, 90), 2);
		}
		const float end = view.X(primary->liveTime + edited->delaySec);
		draw->AddLine(ImVec2(judgeX, mid), ImVec2(end, mid), kDelayColor, 3);
		Diamond(draw, ImVec2(judgeX, mid), 5, EditorDraw::CursorBarColor, true);
		draw->AddCircleFilled(ImVec2(end, mid), 5.5f, kDelayColor);
		draw->AddCircle(ImVec2(end, mid), 5.5f, IM_COL32(0, 0, 0, 160));
		handles.push_back({ TransformDrag::Delay, ImVec2(end, mid), -1, true, lang.Format("見た目で着く時刻 (判定のずれ {0} 秒)。ドラッグで変える", NumberParse::ToTrimmed(edited->delaySec, 4)) });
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
			draw->AddLine(ImVec2(xOf(*entry, other.appear, view.left), spanMid), ImVec2(xOf(*entry, other.vanish, view.right), spanMid), Faded(kSpanColor, 60), 2);
		}
		appearX = xOf(*primary, span.appear, view.left + 8);
		vanishX = xOf(*primary, span.vanish, view.right - 8);
		const float moveX = span.move ? view.X(primary->liveTime - *span.move) : appearX;
		draw->AddRectFilled(ImVec2((std::max)(appearX, view.left), spanTop), ImVec2((std::min)(vanishX, view.right), spanBottom), Faded(kSpanColor, 110));
		if (span.move) {
			// 止まっている間: 斜線
			draw->PushClipRect(ImVec2(appearX, spanTop), ImVec2(moveX, spanBottom), true);
			for (float x = appearX - 10; x < moveX; x += 7) { draw->AddLine(ImVec2(x, spanBottom), ImVec2(x + 10, spanTop), IM_COL32(20, 40, 70, 220), 2); }
			draw->PopClipRect();
		}
		auto triangle = [&](float x, float direction, bool set) {
			const ImVec2 a(x, spanTop - 2), b(x, spanBottom + 2), c(x + 8 * direction, spanMid);
			if (set) { draw->AddTriangleFilled(a, b, c, kSpanColor); }
			else { draw->AddTriangle(a, b, c, Faded(kSpanColor, 150)); }
		};
		triangle(appearX, 1, span.appear.has_value());
		handles.push_back({ TransformDrag::Appear, ImVec2(appearX + 3, spanMid), -1, span.appear.has_value(), span.appear ? lang.Format("出る: 判定の {0} 秒前", NumberParse::ToTrimmed(*span.appear, 4)) : lang.Tr("出る: 初めから (ドラッグで決める)") });
		const float moveHandle = span.move ? moveX : (span.appear ? appearX : view.left + 8) + 16;
		Diamond(draw, ImVec2(moveHandle, spanMid), 5.5f, span.move ? IM_COL32(255, 255, 255, 255) : Faded(kSpanColor, 150), span.move.has_value());
		handles.push_back({ TransformDrag::Motion, ImVec2(moveHandle, spanMid), -1, span.move.has_value(), span.move ? lang.Format("動き出す: 判定の {0} 秒前", NumberParse::ToTrimmed(*span.move, 4)) : lang.Tr("動き出す: 止まらない (右へドラッグで、止まる時間を決める)") });
		if (tmg) {
			triangle(vanishX, -1, span.vanish.has_value());
			handles.push_back({ TransformDrag::Vanish, ImVec2(vanishX - 3, spanMid), -1, span.vanish.has_value(), span.vanish ? lang.Format("消える: 判定の {0} 秒前", NumberParse::ToTrimmed(*span.vanish, 4)) : lang.Tr("消える: 消えない (ドラッグで決める)") });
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
		draw->AddRectFilled(ImVec2(x0, gradTop), ImVec2(x1, gradBottom), Faded(kGradColor, 30));
		const int field = ShownGradField(*grad);
		if (x1 - x0 > 4) { DrawGradationCurve(*grad, field, ImVec2(x0, gradTop), ImVec2(x1, gradBottom - 10), start, end); }
		// (区間ごとに進み方・曲線を決めていれば、区間の間に名前を出す。入らなければ出さない)
		for (size_t k = 0; k + 1 < grad->keys.size() && !grad->setting.each.empty(); ++k) {
			const GradationEase ease = grad->setting.EaseOf(k);
			const std::string name = std::string(GradationSetting::ModeNames[(size_t)ease.mode]) + " " + GradationSetting::CurveNames[(size_t)ease.curve];
			const float left = view.X(grad->KeyTime(k)), right = view.X(grad->KeyTime(k + 1)), width = ImGui::CalcTextSize(name.c_str()).x;
			if (right - left > width + 16) { draw->AddText(ImVec2((left + right - width) / 2, gradBottom - ImGui::GetTextLineHeight() - 1), Faded(kGradColor, 200), name.c_str()); }
		}
		for (size_t k = 0; k < grad->keys.size(); ++k) {
			const ImVec2 at(view.X(grad->KeyTime(k)), gradBottom - 6);
			Diamond(draw, at, 6, (int)k == t.editKey ? IM_COL32(255, 210, 60, 255) : kGradColor, true);
			handles.push_back({ TransformDrag::Key, at, (int)k, true, lang.Format("キー {0}: {1} 秒。ドラッグで時刻を動かす (ダブルクリックでその時刻へ送る・右クリックで消す)", (int)k + 1, EditorUi::Seconds(grad->KeyTime(k) - view.blankTime)) });
		}
		rowLabel(y, lang.Tr("GRADATION") + ": " + lang.Tr(GradFieldLabel(field)));
	}
	const float now = view.X(ctx_.session.chart.NowTime);
	draw->AddLine(ImVec2(now, top), ImVec2(now, bottom), EditorDraw::PlayheadColor, 2);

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
	if (activated && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && usable) {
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
	if (active && banding && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 2)) { UpdateTransformBands(mouseTime); }
	if (banding && !active) { t.drag = TransformDrag::None; }
	if (hovered && under != nullptr && !banding) {
		ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW);
		ImGui::SetTooltip("%s", (under->tip + "\n" + lang.Tr("Ctrl で刻みに合わせない")).c_str());
	}
	// ダブルクリック: キーの時刻へ送る・キーを足す
	if (hovered && under != nullptr && under->drag == TransformDrag::Key && grad != nullptr && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) { ScrubTo(grad->KeyTime((size_t)under->key) - view.blankTime); }
	if (hovered && inGrad && under == nullptr && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && usable) {
		t.drag = TransformDrag::None;
		AddGradationKey(*grad, (mouseTime - grad->KeyTime(0)) / (std::max)(grad->setting.motionSec, 1e-9));
	}
	if (hovered && inGrad && under == nullptr && !banding) { ImGui::SetTooltip("%s", lang.Tr("ダブルクリックでキーを足す・右クリックで、キーを足す・この区間の進み方と曲線").c_str()); }
	// 右クリック: 消す (GRADATION の間なら、メニュー)
	if (released && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && under == nullptr && inGrad && usable) {
		t.bandMenuTime = mouseTime;
		ImGui::OpenPopup("##gradBandMenu");
	}
	if (grad != nullptr && ImGui::BeginPopup("##gradBandMenu")) {
		const double rate = (t.bandMenuTime - grad->KeyTime(0)) / (std::max)(grad->setting.motionSec, 1e-9);
		if (ImGui::MenuItem(EditorUi::Label(lang.Tr("ここにキーを足す"), "addKeyHere").c_str())) { AddGradationKey(*grad, rate); }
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
		if (ImGui::BeginMenu(EditorUi::Label(range + lang.Tr("進み方"), "segmentMode").c_str())) {
			for (int m = 0; m < (int)std::size(GradationSetting::ModeNames); ++m) {
				if (ImGui::MenuItem(GradationSetting::ModeNames[m], nullptr, (int)current.mode == m)) { setEase(GradationEase{ (EaseMode)m, current.curve }); }
			}
			ImGui::EndMenu();
		}
		if (ImGui::BeginMenu(EditorUi::Label(range + lang.Tr("曲線"), "segmentCurve").c_str())) {
			for (int c = 0; c < (int)std::size(GradationSetting::CurveNames); ++c) {
				if (ImGui::MenuItem(GradationSetting::CurveNames[c], nullptr, (int)current.curve == c)) { setEase(GradationEase{ current.mode, (EaseCurve)c }); }
			}
			ImGui::EndMenu();
		}
		if (!grad->setting.each.empty() && ImGui::MenuItem(EditorUi::Label(lang.Tr("区間ごとに決めるのをやめる (どの区間もこの区間のものに)"), "segmentEachOff").c_str())) {
			grad->setting.SetEach(false, segments, segment);
			TouchTransform();
		}
		ImGui::EndPopup();
	}
	if (released && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && under != nullptr && usable) {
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
			span.Write(entry->desired, ctx_.session.chart.TMGChartFlag, entry->desired.suddenSpawn > 0);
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
