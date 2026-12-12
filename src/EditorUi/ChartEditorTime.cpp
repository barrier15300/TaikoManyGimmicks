// 譜面エディター: 時間軸のパネル (波形・スペクトログラム・立ち上がり・タイムライン)。
// タイムラインは見るだけ (小節線・音符・命令)。音符を置くのは音符のエディター (ChartEditorNotes.cpp)
#include "EditorUi/ChartEditor.h"
#include "Editor/ProfileScope.h"
#include "App/GameContext.h"
#include "EditorUi/ChartEditorUi.h"
#include "Sdl/EditorWindow.h"

#if TMG_EDITOR
#include "EditorUi/ChartEditorDraw.h"
#include "Editor/EditorKeys.h"
#include <imgui.h>
#include <imgui_internal.h>

namespace tmg {

namespace {

// 色
constexpr ImU32 kWaveColor = IM_COL32(90, 150, 210, 255);
constexpr ImU32 kRmsColor = IM_COL32(170, 220, 255, 110);
constexpr ImU32 kOnsetColor = IM_COL32(255, 150, 40, 200);
constexpr ImU32 kGogoColor = IM_COL32(255, 120, 0, 40);

constexpr int MarkerRowCount = 5; // 命令の文字を並べる段の数

// 命令の文字を段に並べる (前の文字と重なるなら次の段。どの段にも入らなければ印だけ)
class MarkerRows {
public:
	// firstRowY: 1 段目の高さ・rowHeight: 段の間
	MarkerRows(const TimeAxisView& view, float firstRowY, float rowHeight) : view_(view) {
		for (int row = 0; row < MarkerRowCount; ++row) { rowY_[row] = firstRowY + row * rowHeight; }
	}

	void Put(float x, ImU32 color, const std::string& text) {
		view_.draw->AddLine(ImVec2(x, rowY_[0] - 2), ImVec2(x, view_.bottom), (color & 0x00FFFFFF) | 0x50000000);
		const float width = ImGui::CalcTextSize(text.c_str()).x;
		for (int row = 0; row < MarkerRowCount; ++row) {
			if (x < rowEnd_[row] + 4) { continue; }
			view_.draw->AddText(ImVec2(x + 2, rowY_[row]), color, text.c_str());
			rowEnd_[row] = x + 2 + width;
			return;
		}
	}

private:
	const TimeAxisView& view_;
	float rowY_[MarkerRowCount]{};
	float rowEnd_[MarkerRowCount] = { -1e9f, -1e9f, -1e9f, -1e9f, -1e9f };
};

std::string Short(double value) { return EditorUi::Short(value); }

// 1 つの譜面 (TJA か TMG) の命令 (値が変わったところ) とゴーゴーの区間を描く
template<class Note>
void DrawCommands(const ChartData& chart, const std::vector<Note>& notes, const TimeAxisView& view, float firstRowY, float rowHeight) {
	MarkerRows markers(view, firstRowY, rowHeight);
	double bpm = std::numeric_limits<double>::quiet_NaN();
	double scroll = bpm, scrolli = bpm, suddenSpawn = bpm, suddenMotion = bpm;
	std::optional<double> gogoStart;
	auto band = [&view](double from, double to, ImU32 color) {
		const float x1 = (std::max)(view.X(from), view.left), x2 = (std::min)(view.X(to), view.right);
		if (x2 > x1) { view.draw->AddRectFilled(ImVec2(x1, view.top), ImVec2(x2, view.bottom), color); }
	};
	for (size_t i = 0; i < notes.size(); ++i) {
		const Note& note = notes[i];
		const bool onBranch = note.IsBranch == BranchType::Null || note.IsBranch == view.branch;
		const float x = view.X(note.AbsTime);
		const bool visible = view.Visible(x, 40);
		// ゴーゴータイム
		// (ゴーゴー・JPOSSCROLL は、演奏の進みで倒される GOGOFlag・JPOSFlag ではなく、読み込んだときの印を見る)
		const bool gogoStartHere = (note.WrittenEvents & WrittenEvent::GogoStart) != 0;
		const bool gogoEndHere = (note.WrittenEvents & WrittenEvent::GogoEnd) != 0;
		if (gogoStartHere) { gogoStart = note.AbsTime; }
		if (gogoEndHere && gogoStart) {
			band(*gogoStart, note.AbsTime, kGogoColor);
			gogoStart.reset();
		}
		// 命令 (今の分岐のものだけ。値が変わったところ)
		if (onBranch) {
			if (note.BPM != bpm) {
				if (visible) { markers.Put(x, IM_COL32(255, 120, 120, 255), "BPM " + Short(note.BPM)); }
				bpm = note.BPM;
			}
			if (note.Scroll != scroll || note.Scrolli != scrolli) {
				if (visible && i > 0) {
					const std::string text = note.Scrolli != 0 ? Short(note.Scroll) + (note.Scrolli < 0 ? "+" : "-") + Short(std::abs(note.Scrolli)) + "i" : Short(note.Scroll);
					markers.Put(x, IM_COL32(120, 220, 120, 255), "SC " + text);
				}
				scroll = note.Scroll;
				scrolli = note.Scrolli;
			}
			// SUDDEN (SuddenFlag は演奏中に変わるので、秒数が変わったところ)
			if (note.SuddenSpawnSec != suddenSpawn || note.SuddenMotionSec != suddenMotion) {
				if (visible && i > 0) { markers.Put(x, IM_COL32(160, 200, 255, 255), "SUDDEN " + Short(note.SuddenSpawnSec) + " " + Short(note.SuddenMotionSec)); }
				suddenSpawn = note.SuddenSpawnSec;
				suddenMotion = note.SuddenMotionSec;
			}
			if (visible) {
				if (note.DelayTime != 0) { markers.Put(x, IM_COL32(220, 220, 120, 255), "DELAY " + Short(note.DelayTime)); }
				if (gogoStartHere) { markers.Put(x, IM_COL32(255, 160, 60, 255), "GOGO"); }
				if (gogoEndHere) { markers.Put(x, IM_COL32(255, 160, 60, 255), "GOGO END"); }
				if (note.Section) { markers.Put(x, IM_COL32(200, 160, 255, 255), "SECTION"); }
				if (note.LevelHold) { markers.Put(x, IM_COL32(200, 160, 255, 255), "LEVELHOLD"); }
				if ((note.WrittenEvents & WrittenEvent::Jpos) != 0) { markers.Put(x, IM_COL32(160, 200, 255, 255), "JPOS"); }
				if constexpr (std::is_same_v<Note, TMGNoteData>) {
					if (chart.GradationFlagOf(note) == GradationType::Start) { markers.Put(x, IM_COL32(120, 220, 220, 255), "GRAD"); }
					if (note.HiSpeedChangeFlag) { markers.Put(x, IM_COL32(120, 220, 220, 255), "HS " + Short(note.HiSpeed)); }
				}
			}
		}
		if (note.BranchStart && visible) { markers.Put(x, IM_COL32(255, 255, 255, 255), "BRANCH"); }
	}
	if (gogoStart) { band(*gogoStart, *gogoStart + 1e6, kGogoColor); } // 終わりの無いゴーゴータイム
}

// 濃淡の調整: 0〜1 の値の暗い方 floor を切り、残りを gamma 乗する (gamma が小さいほど明るく、大きいほど濃淡がはっきりする)
double Tone(int value, double floor, double gamma) {
	const double x = std::clamp((value / 255.0 - floor) / (std::max)(1.0 - floor, 1e-3), 0.0, 1.0);
	return std::pow(x, gamma);
}

// スペクトログラムの色 (value: 0〜255)。強いほど明るい (黒 → 紫 → 赤 → 橙 → 薄い黄)
ImU32 LevelColor(int value, double floor, double gamma) {
	constexpr int stops[][3] = { { 0, 0, 4 }, { 40, 11, 84 }, { 140, 41, 129 }, { 229, 80, 57 }, { 252, 175, 62 }, { 252, 253, 191 } };
	const double t = Tone(value, floor, gamma) * (std::size(stops) - 1);
	const auto i = (std::min)((size_t)t, std::size(stops) - 2);
	const double f = t - (double)i;
	auto mix = [&](int c) { return (int)std::lround(stops[i][c] + (stops[i + 1][c] - stops[i][c]) * f); };
	return IM_COL32(mix(0), mix(1), mix(2), 255);
}

// 立ち上がり (流束) の色 (黒 → 青 → 水色 → 白)
ImU32 FluxColor(int value, double floor, double gamma) {
	constexpr int stops[][3] = { { 0, 0, 0 }, { 16, 40, 120 }, { 30, 160, 210 }, { 230, 250, 255 } };
	const double t = Tone(value, floor, gamma) * (std::size(stops) - 1);
	const auto i = (std::min)((size_t)t, std::size(stops) - 2);
	const double f = t - (double)i;
	auto mix = [&](int c) { return (int)std::lround(stops[i][c] + (stops[i + 1][c] - stops[i][c]) * f); };
	return IM_COL32(mix(0), mix(1), mix(2), 255);
}

} // namespace

// ------------------------------------------------------------
// 時間軸
// ------------------------------------------------------------

void ChartEditor::SetFollow(bool follow) {
	if (follow == follow_) { return; }
	follow_ = follow;
	SetStatus(follow ? ctx_.lang.Tr("今の時刻を追いかけます (Ctrl+L で切り替え)") : ctx_.lang.Tr("今の時刻を追いかけるのをやめました (Ctrl+L で切り替え)"));
}

// 今の時刻を追いかける: 今の時刻をいつも決めた位置 (followAt_。既定は真ん中) に置く (再生中は時刻と一緒に滑らかに流れる)。
// 時刻が跳んだとき (小節を移った・再生を始めた・追いかけ始めた) は、その差を followOffset_ に入れて、少しずつ 0 に戻す (ぱっと飛ばない)
void ChartEditor::FollowPlayhead() {
	const double clock = ImGui::GetTime();
	const double dt = std::clamp(clock - followClock_, 0.0, 0.1);
	followClock_ = clock;
	constexpr float kMinAxisWidth = 32; // (並べ方を作っている途中の、幅の無いパネルの値は使わない)
	if (!follow_ || axisWidth_ < kMinAxisWidth) {
		followTarget_ = std::numeric_limits<double>::quiet_NaN();
		return;
	}
	const double span = axisWidth_ / pxPerSec_;
	const double now = AxisNow();
	if (!std::isfinite(now)) { return; }
	// 時刻を送っている間は動かさない (ドラッグした位置がずれないように)。コマ送りで見えないところへ行ったときだけ送る
	if (scrub_ && ctx_.session.chart.ChartCreateMode) {
		followTarget_ = std::numeric_limits<double>::quiet_NaN();
		followOffset_ = 0;
		if (!scrubDragging_ && (now < viewStart_ || now > viewStart_ + span)) { viewStart_ = now - span * followAt_; }
		return;
	}
	const double target = now - span * followAt_;
	if (!std::isfinite(followTarget_)) {
		followOffset_ = viewStart_ - target; // (追いかけ始め: 今の表示から滑らかに真ん中へ)
	}
	else {
		// 1 フレームで画面の 1/8 より大きく動いたら、跳んだとみなす (再生で流れる分は、そのまま一緒に動く)
		const double step = target - followTarget_;
		if (std::abs(step) > span / 8) { followOffset_ -= step; }
	}
	followTarget_ = target;
	followOffset_ *= std::exp(-dt * 10); // (約 0.3 秒で追いつく)
	if (std::abs(followOffset_) < span * 1e-4) { followOffset_ = 0; }
	viewStart_ = target + followOffset_;
}

bool ChartEditor::HandleTimeAxisInput(float x0, float width, double& clickTime, bool drag) {
	axisWidth_ = (std::max)(axisWidth_, width);
	if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) { axisFocused_ = true; } // (F5 は今の小節から)
	const ImGuiIO& io = ImGui::GetIO();
	const double mouseTime = viewStart_ + (io.MousePos.x - x0) / pxPerSec_;
	clickTime = mouseTime;
	// ホイール (と横のホイール): 時間軸を送る (追いかけるのはやめる)。Ctrl + ホイール: 拡大・縮小
	// (Alt + ホイールは、パネルの側で使う。ノーツエディターの段を縦に送る)
	if (ImGui::IsItemHovered() && !io.KeyAlt && (io.MouseWheel != 0 || io.MouseWheelH != 0)) {
		if (!io.KeyCtrl) {
			const float wheel = io.MouseWheel != 0 ? io.MouseWheel : -io.MouseWheelH;
			viewStart_ -= wheel * width * wheelStep_ * (io.KeyShift ? WheelShiftRate : 1) / pxPerSec_; // (Shift で多く)
			follow_ = false;
		}
		else if (io.MouseWheel != 0) {
			// Ctrl + ホイール: マウスの位置を中心に拡大・縮小 (追いかけているときは、今の時刻を決めた位置にしたまま)
			pxPerSec_ = std::clamp(pxPerSec_ * std::pow(1.25, (double)io.MouseWheel), MinPxPerSec, MaxPxPerSec);
			viewStart_ = mouseTime - (io.MousePos.x - x0) / pxPerSec_;
			if (follow_) {
				followOffset_ = 0;
				followTarget_ = std::numeric_limits<double>::quiet_NaN();
				viewStart_ = AxisNow() - width / pxPerSec_ * followAt_;
				followTarget_ = viewStart_;
			}
		}
	}
	if (drag && ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3)) {
		viewStart_ -= io.MouseDelta.x / pxPerSec_;
		follow_ = false;
	}
	// 左ボタンを、ほとんど動かさずに放した: クリック (右ボタンを放したときは数えない)
	return ImGui::IsItemDeactivated() && ImGui::IsMouseReleased(ImGuiMouseButton_Left) && io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Left] < 9;
}

void ChartEditor::FillAxisView(TimeAxisView& view, float left, float top, float right, float bottom) const {
	const ChartData& cd = ctx_.session.chart;
	view.draw = ImGui::GetWindowDrawList();
	view.left = left;
	view.top = top;
	view.right = right;
	view.bottom = bottom;
	view.blankTime = cd.BlankTime;
	view.viewStart = viewStart_;
	view.pxPerSec = pxPerSec_;
	view.branch = cd.NowBranchFlag;
	view.warp = axisWarp_;
}

double ChartEditor::AxisNow() const {
	return axisWarp_ != nullptr ? axisWarp_->Map(SongNow()) : SongNow();
}

void ChartEditor::TimeAxisContextMenu(double songTime) {
	const ImGuiIO& io = ImGui::GetIO();
	if (ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right) && io.MouseDragMaxDistanceSqr[ImGuiMouseButton_Right] < 9) {
		menuTime_ = songTime;
		ImGui::OpenPopup("##axisMenu");
	}
	if (!ImGui::BeginPopup("##axisMenu")) { return; }
	const Localization& lang = ctx_.lang;
	const ChartData& cd = ctx_.session.chart;
	// その時刻の小節 (一番近い小節線と、その時刻を含む小節)
	const double chartTime = menuTime_ + cd.BlankTime;
	int containing = 0;
	for (int i = 0; i < (int)cd.BarlineDatas.size(); ++i) {
		if (cd.BarlineDatas[(size_t)i].AbsTime <= chartTime + 1e-9) { containing = i; }
	}
	ImGui::TextDisabled("%s", lang.Format("{0} 秒 (小節 {1})", EditorUi::Seconds(menuTime_), containing).c_str());
	ImGui::Separator();
	if (ImGui::MenuItem(EditorUi::Label(lang.Tr("一番近い小節へ移る"), "moveBar").c_str())) { MoveToNearestBarline(menuTime_); }
	if (ImGui::MenuItem(EditorUi::Label(lang.Format("{0} 秒から再生", EditorUi::Seconds(menuTime_)), "playTime").c_str())) { PlayFromTime(menuTime_); }
	if (ImGui::MenuItem(EditorUi::Label(lang.Format("小節 {0} から再生", containing), "playBar").c_str())) { PlayFromBarline(containing); }
	if (ImGui::MenuItem(EditorUi::Label(lang.Format("テキストの小節 {0} へ", containing), "textBar").c_str())) { JumpTextToBarline(containing); }
	ImGui::Separator();
	// OFFSET: 小節 1 の頭をここに・指定した小節の頭をここに (書き換えて保存し、読み直す)
	if (ImGui::IsWindowAppearing()) {
		// (初めは、一番近い小節)
		int nearest = 1;
		for (int i = 1; i < (int)cd.BarlineDatas.size(); ++i) {
			if (std::abs(cd.BarlineDatas[(size_t)i].AbsTime - chartTime) < std::abs(cd.BarlineDatas[(size_t)nearest].AbsTime - chartTime)) { nearest = i; }
		}
		alignBarline_ = nearest;
	}
	if (ImGui::MenuItem(EditorUi::Label(lang.Tr("ここを OFFSET にする (小節 1 の頭をここに)"), "offsetHere").c_str(), nullptr, false, cd.BarlineDatas.size() > 1)) { AlignBarlineTo(1, menuTime_); }
	ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6);
	ImGui::InputInt("##alignBar", &alignBarline_);
	alignBarline_ = std::clamp(alignBarline_, 1, (std::max)(1, (int)cd.BarlineDatas.size() - 1));
	ImGui::SameLine();
	if (ImGui::Button(EditorUi::Label(lang.Format("小節 {0} の頭をここに合わせる", alignBarline_), "alignBar").c_str())) {
		AlignBarlineTo(alignBarline_, menuTime_);
		ImGui::CloseCurrentPopup();
	}
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) { ImGui::SetTooltip("%s", lang.Tr("OFFSET を書き換えて、その小節の頭がこの時刻に来るようにします (譜面全体が同じだけずれます)").c_str()); }
	ImGui::Separator();
	bool follow = follow_;
	if (ImGui::MenuItem(EditorUi::Label(lang.Tr("今の時刻を追いかける"), "followMenu").c_str(), keys_->Name(EditorKey::Follow).c_str(), &follow)) { SetFollow(follow); }
	if (ImGui::MenuItem(EditorUi::Label(lang.Tr("今の時刻へ戻る"), "toNow").c_str())) {
		followTarget_ = std::numeric_limits<double>::quiet_NaN();
		SetFollow(true);
	}
	ImGui::EndPopup();
}

void ChartEditor::MoveToNearestBarline(double songTime) {
	ChartData& cd = ctx_.session.chart;
	if (cd.BarlineDatas.empty()) { return; }
	if (!ctx_.scene.Is(SceneId::Playing) || !cd.ChartCreateMode) {
		SetStatus(ctx_.lang.Tr("小節へ移れるのは、譜面制作モードで止めているときだけです"), true);
		return;
	}
	const double chartTime = songTime + cd.BlankTime;
	int nearest = 0;
	for (int i = 1; i < (int)cd.BarlineDatas.size(); ++i) {
		if (std::abs(cd.BarlineDatas[i].AbsTime - chartTime) < std::abs(cd.BarlineDatas[nearest].AbsTime - chartTime)) { nearest = i; }
	}
	ClearScrub();
	cd.BarlineIndex = nearest; // (/barlinecount と同じ。演奏画面が小節の時刻へ移す)
	SetStatus(ctx_.lang.Format("{0} 小節目へ移りました", nearest));
}

void ChartEditor::DrawBarlinesAndPlayhead(float x0, float y0, float x1, float y1) {
	ImDrawList* draw = ImGui::GetWindowDrawList();
	const ChartData& cd = ctx_.session.chart;
	for (const BarlineData& bar : cd.BarlineDatas) {
		const float x = x0 + (float)((bar.AbsTime - cd.BlankTime - viewStart_) * pxPerSec_);
		if (x >= x0 && x <= x1) { draw->AddLine(ImVec2(x, y0), ImVec2(x, y1), IM_COL32(255, 255, 255, 30)); }
	}
	const float now = x0 + (float)((SongNow() - viewStart_) * pxPerSec_);
	draw->AddLine(ImVec2(now, y0), ImVec2(now, y1), EditorDraw::PlayheadColor, 2);
}

// ------------------------------------------------------------
// 波形
// ------------------------------------------------------------

void ChartEditor::DrawWaveformPanel() {
	if (!ImGui::Begin(EditorUi::PanelWindowName(ctx_.lang, Panel::Waveform).c_str(), &panelOpen_[(size_t)Panel::Waveform], EditorDraw::TimePanelFlags)) {
		ImGui::End();
		return;
	}
	const ImVec2 size = ImGui::GetContentRegionAvail();
	const float width = (std::max)(size.x, 1.0f), height = (std::max)(size.y, 1.0f);
	const ImVec2 p0 = ImGui::GetCursorScreenPos();
	const ImVec2 p1(p0.x + width, p0.y + height);
	ImGui::InvisibleButton("##wave", ImVec2(width, height));
	double click = 0;
	if (HandleTimeAxisInput(p0.x, width, click)) { MoveToNearestBarline(click); }
	if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) { PlayFromTime(click); } // (ダブルクリック: ここから再生)
	TimeAxisContextMenu(click);
	if (ImGui::IsItemHovered()) { ImGui::SetTooltip("%s", ctx_.lang.Format("{0} 秒 (クリックで一番近い小節へ・ダブルクリックでここから再生・右クリックで OFFSET など)", EditorUi::Seconds(click)).c_str()); }
	ImDrawList* draw = ImGui::GetWindowDrawList();
	draw->AddRectFilled(p0, p1, EditorDraw::Background);
	draw->PushClipRect(p0, p1, true);
	const float mid = (p0.y + p1.y) / 2, half = height / 2 - 2;
	const double secPerPx = 1 / pxPerSec_;

	switch (wave_.GetState()) {
	case Waveform::State::Ready: {
		draw->AddLine(ImVec2(p0.x, mid), ImVec2(p1.x, mid), IM_COL32(255, 255, 255, 30));
		// 1 画素の区間を、画面の左端ではなく曲の時刻 0 から数えた格子に固定する (送っても、同じ時刻の区間は同じ最小・最大になり、ちらつかない)。
		// 画素の途中から始まる分は、ずらして描く (端は少し薄くなり、なめらかに動く)
		const double firstColumn = std::floor(viewStart_ * pxPerSec_);
		const auto shift = (float)(firstColumn - viewStart_ * pxPerSec_);
		for (int x = 0; x <= (int)width; ++x) {
			const double t0 = (firstColumn + x) * secPerPx;
			float low = 0, high = 0;
			if (!wave_.MinMax(t0, t0 + secPerPx, low, high)) { continue; }
			const float px = p0.x + (float)x + shift;
			draw->AddRectFilled(ImVec2(px, mid - high * half), ImVec2(px + 1, mid - low * half + 1), kWaveColor);
			// RMS の包絡線 (真ん中から上下に。前後の値の間を直線で補う)
			const float rms = wave_.Rms(t0 + secPerPx / 2);
			draw->AddRectFilled(ImVec2(px, mid - rms * half), ImVec2(px + 1, mid + rms * half + 1), kRmsColor);
		}
		// 立ち上がり (上の 1/4 に短い線)
		const std::vector<double>& onsets = wave_.Onsets();
		for (auto it = std::lower_bound(onsets.begin(), onsets.end(), viewStart_); it != onsets.end(); ++it) {
			const float x = p0.x + (float)((*it - viewStart_) * pxPerSec_);
			if (x > p1.x) { break; }
			draw->AddLine(ImVec2(x, p0.y), ImVec2(x, p0.y + height * 0.25f), kOnsetColor, 1.5f);
		}
		break;
	}
	case Waveform::State::Loading:
		draw->AddText(ImVec2(p0.x + 8, mid - 8), EditorDraw::TextColor, ctx_.lang.Tr("曲を読み込み中...").c_str());
		break;
	case Waveform::State::Failed:
		draw->AddText(ImVec2(p0.x + 8, mid - 8), EditorDraw::DimTextColor, ctx_.lang.Tr("曲を読めませんでした").c_str());
		break;
	case Waveform::State::Empty:
	default:
		draw->AddText(ImVec2(p0.x + 8, mid - 8), EditorDraw::DimTextColor, ctx_.lang.Tr("曲がありません").c_str());
		break;
	}
	DrawBarlinesAndPlayhead(p0.x, p0.y, p1.x, p1.y);
	draw->PopClipRect();
	ImGui::End();
}

// ------------------------------------------------------------
// スペクトログラム・立ち上がり
// ------------------------------------------------------------

void ChartEditor::ReleaseSpectrumTiles() {
	if (tiles_.generation == ui::EditorWindowGeneration()) {
		for (std::uint64_t id : tiles_.level) { ui::DestroyEditorTexture(id); }
		for (std::uint64_t id : tiles_.flux) { ui::DestroyEditorTexture(id); }
	}
	tiles_ = SpectrumTiles{};
}

void ChartEditor::EnsureSpectrumTiles(int first, int last, bool onset) {
	const std::shared_ptr<const Spectrogram> spectrum = wave_.Spectrum();
	if (!spectrum || spectrum->Empty()) { return; }
	tilesFloor_ = toneFloor_;
	tilesGamma_ = toneGamma_;
	const int generation = ui::EditorWindowGeneration();
	const int count = (spectrum->columns + TileColumns - 1) / TileColumns;
	if (tiles_.source != spectrum || tiles_.generation != generation) {
		ReleaseSpectrumTiles();
		tiles_.source = spectrum;
		tiles_.generation = generation;
		tiles_.level.assign((size_t)count, 0);
		tiles_.flux.assign((size_t)count, 0);
	}
	// 1 フレームに作るのは 2 枚まで (画像を作る間、画面が止まらないように)
	int budget = 2;
	std::vector<std::uint64_t>& ids = onset ? tiles_.flux : tiles_.level;
	const std::vector<std::uint8_t>& values = onset ? spectrum->flux : spectrum->level;
	std::vector<std::uint32_t> pixels;
	for (int t = (std::max)(0, first); t <= (std::min)(last, count - 1) && budget > 0; ++t) {
		if (ids[(size_t)t] != 0) { continue; }
		const int column0 = t * TileColumns;
		const int columns = (std::min)(TileColumns, spectrum->columns - column0);
		pixels.assign((size_t)columns * Spectrogram::Rows, 0);
		for (int c = 0; c < columns; ++c) {
			const std::uint8_t* cell = &values[(size_t)(column0 + c) * Spectrogram::Rows];
			for (int r = 0; r < Spectrogram::Rows; ++r) {
				// (画像の上が高い音)
				pixels[(size_t)(Spectrogram::Rows - 1 - r) * columns + c] = onset ? FluxColor(cell[r], toneFloor_, toneGamma_) : LevelColor(cell[r], toneFloor_, toneGamma_);
			}
		}
		ids[(size_t)t] = ui::CreateEditorTexture(columns, Spectrogram::Rows, pixels);
		--budget;
	}
}

void ChartEditor::DrawSpectrumToolbar(bool onset) {
	const Localization& lang = ctx_.lang;
	const std::shared_ptr<const Spectrogram> spectrum = wave_.Spectrum();
	const int rate = spectrum && spectrum->secPerColumn > 0 ? (int)std::lround(spectrum->settings.hop / spectrum->secPerColumn) : 0;
	// ずらす幅 (時間方向の細かさ)。つまみを放したら (値が決まったら) 作り直す
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted(lang.Tr("時間の細かさ").c_str());
	ImGui::SameLine();
	// (つまみには ms だけを出す。数の欄はサンプル)
	const std::string ms = rate > 0 ? NumberParse::ToTrimmed(spectrumInput_.hop * 1000.0 / rate, 2) + " ms" : std::to_string(spectrumInput_.hop);
	const bool hopDone = EditorDraw::SliderWithInput("hop", spectrumInput_.hop, Spectrogram::Settings::MinHop, Spectrogram::Settings::MaxHop, ms.c_str(), 200, 56, ImGuiSliderFlags_Logarithmic).done;
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) { ImGui::SetTooltip("%s", lang.Tr("列を何サンプルずつずらすか (右の欄。小さいほど時間方向に細かい)。つまみを放すか、欄で Enter で作り直す").c_str()); }
	// 窓の大きさ (小さいほど時間の分解能が高く、低い音の周波数の分解能が低い)
	ImGui::SameLine(0, 16);
	ImGui::TextUnformatted(lang.Tr("窓").c_str());
	ImGui::SameLine();
	ImGui::SetNextItemWidth(90);
	bool fftDone = false;
	if (ImGui::BeginCombo("##fft", std::to_string(spectrumInput_.fftSize).c_str())) {
		for (int size : Spectrogram::Settings::FftSizes) {
			if (ImGui::Selectable(std::to_string(size).c_str(), size == spectrumInput_.fftSize)) {
				spectrumInput_.fftSize = size;
				fftDone = true;
			}
		}
		ImGui::EndCombo();
	}
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) { ImGui::SetTooltip("%s", lang.Tr("フーリエ変換の窓の大きさ (サンプル)。小さいほど音の頭がくっきりし、大きいほど低い音の高さが細かく分かれる").c_str()); }
	ImGui::SameLine();
	if (ImGui::SmallButton(EditorUi::Label(lang.Tr("既定に戻す"), "spectrumDefault").c_str())) {
		spectrumInput_ = Spectrogram::Settings{};
		fftDone = true;
	}
	// くっきりさせる (時間方向の逆畳み込み。作り直す)
	EditorDraw::SameLineIfFits(ImGui::CalcTextSize(lang.Tr("くっきり").c_str()).x + 150, 16);
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted(lang.Tr("くっきり").c_str());
	ImGui::SameLine();
	if (EditorDraw::SliderWithInput("sharpen", spectrumInput_.sharpen, 0, Spectrogram::Settings::MaxSharpen, spectrumInput_.sharpen == 0 ? lang.Tr("しない").c_str() : "%d", 80, 40).done) { fftDone = true; }
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
		ImGui::SetTooltip("%s", lang.Tr("窓の長さで時間方向にぼやけた分を、逆畳み込み (Richardson-Lucy 法。数は繰り返す回数) で戻して、音の立ち上がりをくっきり見せる。大きいほど強く、作るのに時間がかかる").c_str());
	}
	// 濃淡 (作り直さずに、画像だけ作り直す)
	EditorDraw::SameLineIfFits(ImGui::CalcTextSize(lang.Tr("暗いところを切る").c_str()).x + ImGui::CalcTextSize(lang.Tr("濃淡").c_str()).x + 300, 16);
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted(lang.Tr("暗いところを切る").c_str());
	ImGui::SameLine();
	float floor = (float)toneFloor_;
	const EditorDraw::SliderResult floorResult = EditorDraw::SliderWithInput("toneFloor", floor, 0.0f, 0.9f, "%.2f", 90, 48);
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) { ImGui::SetTooltip("%s", lang.Tr("これより弱いところを黒にする (0〜0.9。80dB の範囲のうち、下から何割か)").c_str()); }
	ImGui::SameLine(0, 12);
	ImGui::TextUnformatted(lang.Tr("濃淡").c_str());
	ImGui::SameLine();
	float gamma = (float)toneGamma_;
	const EditorDraw::SliderResult gammaResult = EditorDraw::SliderWithInput("toneGamma", gamma, 0.3f, 3.0f, "%.2f", 90, 48, ImGuiSliderFlags_Logarithmic);
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) { ImGui::SetTooltip("%s", lang.Tr("1 より小さいと弱い音も明るく、大きいと強い音だけが明るくなる (濃淡がはっきりする)").c_str()); }
	if (floorResult.changed || gammaResult.changed) {
		toneFloor_ = floor;
		toneGamma_ = gamma;
	}
	if ((floorResult.done || gammaResult.done) && (tilesFloor_ != toneFloor_ || tilesGamma_ != toneGamma_)) {
		ReleaseSpectrumTiles(); // (画像は、見えるところから作り直す)
		ImGui::MarkIniSettingsDirty();
	}
	// 立ち上がりを聴こえ方に合わせる (作り直す)
	ImGui::SameLine(0, 16);
	if (ImGui::Checkbox(EditorUi::Label(lang.Tr("聴こえ方に合わせる"), "perceptual").c_str(), &spectrumInput_.perceptual)) { fftDone = true; }
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
		ImGui::SetTooltip("%s", lang.Tr("立ち上がりを、人が音の頭として聞き分けられるものに寄せる: 耳の感度 (A 特性) で重み付けし、20ms 前と比べ (ゆっくり大きくなる音を頭と見ない)、大きい音に隠れる音は数えない").c_str());
	}
	// GPU で計算する (使えなければ CPU で)
	ImGui::SameLine(0, 16);
	if (ImGui::Checkbox(EditorUi::Label(lang.Tr("GPU で計算する"), "spectrumGpu").c_str(), &spectrumInput_.gpu)) { fftDone = true; }
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
		std::string tip = lang.Tr("FFT を GPU (計算シェーダー) で行う。使えないときは CPU で行う (結果は同じ)");
		if (const std::shared_ptr<const Spectrogram> built = wave_.Spectrum(); built != nullptr && !built->Empty()) {
			tip += "\n" + lang.Format("今のもの: {0} で {1} 秒", built->computedOnGpu ? "GPU" : "CPU", NumberParse::ToTrimmed(built->fftSeconds, 3));
		}
		ImGui::SetTooltip("%s", tip.c_str());
	}
	if ((hopDone || fftDone) && !(spectrumInput_ == spectrum_)) {
		spectrum_ = spectrumInput_.Clamped();
		spectrumInput_ = spectrum_;
		wave_.Load(wave_.Path(), spectrum_);
		ImGui::MarkIniSettingsDirty();
	}
	if (wave_.Rebuilding()) {
		ImGui::SameLine(0, 16);
		ImGui::TextDisabled("%s", lang.Tr("作り直しています...").c_str());
	}
	if (!onset) { return; }
	// 立ち上がりの目印の見つけ方 (作り直さずに、すぐ見つけ直す)
	bool peaksChanged = false;
	auto label = [&](const char* text, float width) {
		EditorDraw::SameLineIfFits(ImGui::CalcTextSize(lang.Tr(text).c_str()).x + width, 16);
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(lang.Tr(text).c_str());
		ImGui::SameLine();
	};
	ImGui::NewLine();
	ImGui::SameLine(0, 0);
	label(TrKey("目印の感度"), 160);
	float ratio = (float)peakSettings_.ratio;
	if (EditorDraw::SliderWithInput("peakRatio", ratio, 1.0f, 3.0f, "x%.2f", 100, 52).changed) { peakSettings_.ratio = ratio; peaksChanged = true; }
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) { ImGui::SetTooltip("%s", lang.Tr("立ち上がりの強さが、前後 0.25 秒の平均の何倍を超えたら目印にするか (小さいほど多く見つける)").c_str()); }
	label(TrKey("下限"), 160);
	float peakFloor = (float)peakSettings_.floor;
	if (EditorDraw::SliderWithInput("peakFloor", peakFloor, 0.0f, 0.5f, "%.3f", 100, 52, 0, "%.3f").changed) { peakSettings_.floor = peakFloor; peaksChanged = true; }
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) { ImGui::SetTooltip("%s", lang.Tr("それに足す下限 (強さの最大を 1 として。大きいほど小さい音を目印にしない)").c_str()); }
	label(TrKey("まとめる間隔"), 160);
	float gap = (float)peakSettings_.minGapMs;
	if (EditorDraw::SliderWithInput("peakGap", gap, 5.0f, 300.0f, "%.0f ms", 100, 52, 0, "%.0f").changed) { peakSettings_.minGapMs = gap; peaksChanged = true; }
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) { ImGui::SetTooltip("%s", lang.Tr("これより近い目印は、大きい方だけにする (ms)").c_str()); }
	EditorDraw::SameLineIfFits(ImGui::CalcTextSize(lang.Tr("既定に戻す").c_str()).x + 16, 16);
	if (ImGui::SmallButton(EditorUi::Label(lang.Tr("既定に戻す"), "peakDefault").c_str())) {
		peakSettings_ = Spectrogram::PeakSettings{};
		peaksChanged = true;
	}
	if (peaksChanged) { ImGui::MarkIniSettingsDirty(); }
}

void ChartEditor::DrawSpectrogramPanel(bool onset) {
	const Panel panel = onset ? Panel::Onset : Panel::Spectrogram;
	if (!ImGui::Begin(EditorUi::PanelWindowName(ctx_.lang, panel).c_str(), &panelOpen_[(size_t)panel], EditorDraw::TimePanelFlags)) {
		ImGui::End();
		return;
	}
	DrawSpectrumToolbar(onset);
	const ImVec2 size = ImGui::GetContentRegionAvail();
	const float width = (std::max)(size.x, 1.0f), height = (std::max)(size.y, 1.0f);
	const ImVec2 p0 = ImGui::GetCursorScreenPos();
	const ImVec2 p1(p0.x + width, p0.y + height);
	ImGui::InvisibleButton(onset ? "##onset" : "##spectrum", ImVec2(width, height));
	double click = 0;
	if (HandleTimeAxisInput(p0.x, width, click)) { MoveToNearestBarline(click); }
	TimeAxisContextMenu(click);
	const bool hovered = ImGui::IsItemHovered();
	ImDrawList* draw = ImGui::GetWindowDrawList();
	draw->AddRectFilled(p0, p1, EditorDraw::Background);
	draw->PushClipRect(p0, p1, true);

	const std::shared_ptr<const Spectrogram> spectrum = wave_.Spectrum();
	if (wave_.GetState() != Waveform::State::Ready || !spectrum || spectrum->Empty()) {
		const char* text = wave_.GetState() == Waveform::State::Loading ? TrKey("曲を読み込み中...") : TrKey("スペクトログラムがありません");
		draw->AddText(ImVec2(p0.x + 8, p0.y + 8), EditorDraw::DimTextColor, ctx_.lang.Tr(text).c_str());
	}
	else {
		const Spectrogram& s = *spectrum;
		// 見える列と、そのタイル
		const double c0 = (viewStart_ - s.firstColumnSec) / s.secPerColumn;
		const double c1 = (viewStart_ + width / pxPerSec_ - s.firstColumnSec) / s.secPerColumn;
		const int t0 = (int)std::floor(c0 / TileColumns), t1 = (int)std::floor(c1 / TileColumns);
		EnsureSpectrumTiles(t0, t1, onset);
		const std::vector<std::uint64_t>& ids = onset ? tiles_.flux : tiles_.level;
		for (int t = (std::max)(0, t0); t <= (std::min)(t1, (int)ids.size() - 1); ++t) {
			if (ids[(size_t)t] == 0) { continue; }
			const int column0 = t * TileColumns;
			const int columns = (std::min)(TileColumns, s.columns - column0);
			const double from = s.ColumnSec(column0) - s.secPerColumn / 2, to = from + columns * s.secPerColumn;
			const float x0 = p0.x + (float)((from - viewStart_) * pxPerSec_), x1 = p0.x + (float)((to - viewStart_) * pxPerSec_);
			draw->AddImage((ImTextureID)ids[(size_t)t], ImVec2(x0, p0.y), ImVec2(x1, p1.y));
		}
		// 周波数の目盛り
		for (double hz : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 }) {
			if (hz >= s.topHz) { continue; }
			const float y = p1.y - (float)(s.RowOf(hz) / Spectrogram::Rows) * height;
			draw->AddLine(ImVec2(p0.x, y), ImVec2(p0.x + 6, y), IM_COL32(255, 255, 255, 140));
			const std::string label = hz >= 1000 ? Short(hz / 1000) + "k" : Short(hz);
			draw->AddText(ImVec2(p0.x + 8, y - ImGui::GetTextLineHeight() / 2), IM_COL32(255, 255, 255, 150), label.c_str());
		}
		if (onset) {
			// 立ち上がりの強さ (線) と目印 (上の短い線)
			std::vector<ImVec2> points;
			points.reserve((size_t)width + 1);
			for (int x = 0; x <= (int)width; ++x) {
				const double ta = viewStart_ + x / pxPerSec_, tb = ta + 1 / pxPerSec_;
				const auto ca = (std::ptrdiff_t)std::floor((ta - s.firstColumnSec) / s.secPerColumn + 0.5);
				const auto cb = (std::max)(ca, (std::ptrdiff_t)std::floor((tb - s.firstColumnSec) / s.secPerColumn + 0.5));
				float value = 0;
				for (std::ptrdiff_t c = (std::max)((std::ptrdiff_t)0, ca); c <= cb && c < (std::ptrdiff_t)s.strength.size(); ++c) { value = (std::max)(value, s.strength[(size_t)c]); }
				points.emplace_back(p0.x + (float)x, p1.y - 2 - value * (height - 4) * 0.9f);
			}
			draw->AddPolyline(points.data(), (int)points.size(), IM_COL32(255, 255, 255, 200), 0, 1.2f);
			// (目印は、見つけ方を変えたら見つけ直す)
			if (peaksFor_ != spectrum || !(peaksSettings_ == peakSettings_)) {
				peaks_ = s.FindPeaks(peakSettings_);
				peaksFor_ = spectrum;
				peaksSettings_ = peakSettings_;
			}
			for (auto it = std::lower_bound(peaks_.begin(), peaks_.end(), viewStart_); it != peaks_.end(); ++it) {
				const float x = p0.x + (float)((*it - viewStart_) * pxPerSec_);
				if (x > p1.x) { break; }
				draw->AddLine(ImVec2(x, p0.y), ImVec2(x, p0.y + height * 0.2f), kOnsetColor, 1.5f);
			}
		}
		if (hovered) {
			const double hz = s.RowHz((p1.y - ImGui::GetIO().MousePos.y) / height * Spectrogram::Rows);
			ImGui::SetTooltip("%s", ctx_.lang.Format("{0} 秒・{1} Hz (クリックで一番近い小節へ)", EditorUi::Seconds(click), (int)std::lround(hz)).c_str());
		}
	}
	DrawBarlinesAndPlayhead(p0.x, p0.y, p1.x, p1.y);
	draw->PopClipRect();
	ImGui::End();
}

// ------------------------------------------------------------
// タイムライン
// ------------------------------------------------------------

void ChartEditor::DrawFollowControls() {
	const Localization& lang = ctx_.lang;
	bool follow = follow_;
	if (ImGui::Checkbox(EditorUi::Label(lang.Tr("今の時刻を追いかける"), "followCheck").c_str(), &follow)) { SetFollow(follow); }
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) { ImGui::SetTooltip("%s", lang.Tr("Ctrl+L で切り替え。ホイール・ドラッグで送るとやめる").c_str()); }
	EditorDraw::SameLineIfFits(ImGui::CalcTextSize(lang.Tr("追いかける位置").c_str()).x + 180, 12);
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted(lang.Tr("追いかける位置").c_str());
	ImGui::SameLine();
	float at = (float)(followAt_ * 100);
	if (EditorDraw::SliderWithInput("followAt", at, 0, 100, "%.0f %%", 120, 48, 0, "%.0f").changed) {
		followAt_ = at / 100.0;
		ImGui::MarkIniSettingsDirty();
	}
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) { ImGui::SetTooltip("%s", lang.Tr("追いかけるとき、今の時刻の線をパネルのどこに置くか (左端 0%・真ん中 50%・右端 100%)").c_str()); }
}

void ChartEditor::DrawTempoPanel() {
	DockBesideOnFirstUse(Panel::Onset);
	if (!ImGui::Begin(EditorUi::PanelWindowName(ctx_.lang, Panel::Tempo).c_str(), &panelOpen_[(size_t)Panel::Tempo], EditorDraw::TimePanelFlags)) {
		ImGui::End();
		return;
	}
	const Localization& lang = ctx_.lang;
	// 目安の BPM (数か、譜面の BPM。あれば、その前後だけを探して細かく詰める)
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted(lang.Tr("目安の BPM").c_str());
	ImGui::SameLine();
	ImGui::SetNextItemWidth(ImGui::GetFontSize() * 6);
	ImGui::BeginDisabled(tempoGuideChart_);
	if (ImGui::InputDouble("##tempoGuide", &tempoGuide_, 0, 0, tempoGuide_ > 0 ? "%.2f" : lang.Tr("使わない").c_str())) {
		tempoGuide_ = std::clamp(tempoGuide_, 0.0, 2000.0);
		ImGui::MarkIniSettingsDirty();
	}
	ImGui::EndDisabled();
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_AllowWhenDisabled)) {
		ImGui::SetTooltip("%s", lang.Tr("おおよその BPM を入れると、その前後 (±15%) だけを探して、細かく決めます (倍・半分を取り違えない。0 なら使わない)").c_str());
	}
	ImGui::SameLine();
	if (ImGui::Checkbox(EditorUi::Label(lang.Tr("譜面の BPM を目安にする"), "tempoGuideChart").c_str(), &tempoGuideChart_)) { ImGui::MarkIniSettingsDirty(); }
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) { ImGui::SetTooltip("%s", lang.Tr("譜面の BPM (時刻ごと。#BPMCHANGE も) を目安にします。譜面の BPM が合っているかを確かめるのに").c_str()); }
	ImGui::SameLine();
	if (ImGui::Checkbox(EditorUi::Label(lang.Tr("変化をくっきり (逆畳み込み)"), "tempoSharp").c_str(), &tempoSharp_)) { ImGui::MarkIniSettingsDirty(); }
	if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
		ImGui::SetTooltip("%s", lang.Tr("BPM は前後 3 秒の窓の中で均して推し量るので、変わるところは窓の長さだけなだらかになります。逆畳み込みで均す前に戻して、変わる時刻をくっきり出します (窓の中に変化があるところだけ)").c_str());
	}
	{
		const std::string label = EditorUi::Label(lang.Tr("ノーツに合わせる"), "tempoNotes");
		EditorDraw::SameLineIfFits(ImGui::CalcTextSize(label.c_str()).x + ImGui::GetFrameHeight() + 8);
		if (ImGui::Checkbox(label.c_str(), &tempoNotes_)) { ImGui::MarkIniSettingsDirty(); }
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
			ImGui::SetTooltip("%s", lang.Tr("譜面のノーツが何拍目にあるかを手がかりに、ノーツのところの音の頭の時刻から BPM を測ります (倍・半分を取り違えず、細かく決まります。時刻は音から測るので、譜面の BPM がずれていれば、音の BPM が出ます)。ノーツに合わせて測ったところは緑で描きます。ノーツの少ない窓・音の頭と合わない窓は、音だけで推し量ります (青)").c_str());
		}
	}
	const ImVec2 size = ImGui::GetContentRegionAvail();
	const float width = (std::max)(size.x, 1.0f), height = (std::max)(size.y, 1.0f);
	const ImVec2 p0 = ImGui::GetCursorScreenPos();
	const ImVec2 p1(p0.x + width, p0.y + height);
	ImGui::InvisibleButton("##tempo", ImVec2(width, height));
	double mouseTime = 0;
	if (HandleTimeAxisInput(p0.x, width, mouseTime)) { MoveToNearestBarline(mouseTime); }
	if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) { PlayFromTime(mouseTime); }
	TimeAxisContextMenu(mouseTime);
	const bool hovered = ImGui::IsItemHovered();
	ImDrawList* draw = ImGui::GetWindowDrawList();
	draw->AddRectFilled(p0, p1, EditorDraw::Background);
	draw->PushClipRect(p0, p1, true);
	const float lineHeight = ImGui::GetTextLineHeight();

	// 見当 (スペクトログラム・目安が変わったら、裏のスレッドで作り直す。作っている間は前のものを出す)
	UpdateNotesSnapshot(); // (譜面の BPM の変わるところ: snapBpm_)
	if (tempo_.worker.joinable() && tempo_.done.load(std::memory_order_acquire)) {
		tempo_.worker.join();
		tempo_.result = std::move(tempo_.next);
		tempo_.next = TempoEstimate();
		// (動作確認用: TMG_TEMPO_POINTS=ファイル なら、点ごとの時刻・見当・逆畳み込みの値・確からしさ・ノーツに合わせたか・音だけの見当・
		//  窓の中のノーツの数・音の頭が見つかった割合・ずれ (秒)・その時刻の譜面の BPM を書く)
		if (const char* path = std::getenv("TMG_TEMPO_POINTS")) {
			if (std::FILE* file = std::fopen(path, "w")) {
				for (const TempoEstimate::Point& p : tempo_.result.points) {
					double chart = 0;
					for (const auto& [time, bpm] : snapBpm_) {
						if (time <= p.time + 1e-9) { chart = std::abs(bpm); }
					}
					std::fprintf(file, "%.3f\t%.4f\t%.4f\t%.3f\t%d\t%.4f\t%d\t%.3f\t%.4f\t%.4f\n", p.time, p.bpm, p.sharp, p.confidence, p.fromNotes ? 1 : 0, p.audioBpm, p.noteCount, p.noteHit, p.noteOffset, chart);
				}
				std::fclose(file);
			}
		}
	}
	const std::shared_ptr<const Spectrogram> spectrum = wave_.Spectrum();
	// (譜面の BPM を使うとき (目安・特徴の書き出し) は、譜面を読み直したら作り直す)
	const char* featuresPath = std::getenv("TMG_TEMPO_FEATURES");
	const int chartKey = tempoGuideChart_ || tempoNotes_ || featuresPath != nullptr ? snapGeneration_ : 0;
	const bool stale = spectrum != tempo_.source || tempoGuide_ != tempo_.guide || tempoGuideChart_ != tempo_.guideChart || tempoNotes_ != tempo_.notes || chartKey != tempo_.chartKey;
	if (stale && !tempo_.worker.joinable()) {
		tempo_.source = spectrum;
		tempo_.guide = tempoGuide_;
		tempo_.guideChart = tempoGuideChart_;
		tempo_.notes = tempoNotes_;
		tempo_.chartKey = chartKey;
		if (spectrum == nullptr || spectrum->Empty()) { tempo_.result = TempoEstimate(); }
		else {
			// (裏のスレッドには、譜面の BPM などを写して渡す)
			std::string features = featuresPath != nullptr ? featuresPath : "";
			std::string song = Encoding::FromPath(Encoding::ToPath(ctx_.session.chart.SourcePath).filename());
			tempo_.done = false;
			std::vector<TempoEstimate::NoteAnchor> notes;
			if (tempoNotes_) { notes = snapTempoNotes_; }
			tempo_.worker = std::thread([this, spectrum, value = tempoGuide_, useChart = tempoGuideChart_, bpms = snapBpm_, notes = std::move(notes), features = std::move(features), song = std::move(song)] {
				// (その時刻の譜面の BPM。最初の変わるところより前は、最初の BPM)
				auto chartBpmAt = [&bpms](double time) {
					double bpm = bpms.front().second;
					for (const auto& [at, change] : bpms) {
						if (at > time) { break; }
						bpm = change;
					}
					return std::abs(bpm);
				};
				std::function<double(double)> guide;
				if (useChart && !bpms.empty()) { guide = chartBpmAt; }
				else if (value > 0) { guide = [value](double) { return value; }; }
				// (動作確認・学習用: TMG_TEMPO_FEATURES=ファイル なら、窓ごとの候補の特徴と、その時刻の譜面の BPM をファイルに書き足す。
				//  譜面の BPM は、窓の中 (±WindowSec / 2) の最小・最大も。最後の列は学習したモデルの点 (重みを書き直した後の確かめ用)。tools/TrainTempoModel.py が読む)
				TempoEstimate::CandidateSink sink;
				std::FILE* file = nullptr;
				if (!features.empty() && !bpms.empty()) {
					file = std::fopen(features.c_str(), "ab");
					// (空のファイルなら、列の名前の行から)
					if (file != nullptr && std::fseek(file, 0, SEEK_END) == 0 && std::ftell(file) == 0) {
						std::fprintf(file, "song\ttime\tchart\tlow\thigh\tbpm\tcorrelation\tbeat_fit\tsixteenth_fit\tcontrast\trhythm\tintervals\tprior\trejected");
						for (int v = 0; v < TempoEstimate::NoteValueCount; ++v) { std::fprintf(file, "\tshare_%d", v); }
						std::fprintf(file, "\tmodel\n");
					}
					sink = [&](double time, const std::vector<TempoEstimate::Candidate>& candidates) {
						if (file == nullptr) { return; }
						const double bpm = chartBpmAt(time);
						double low = chartBpmAt(time - TempoEstimate::WindowSec / 2), high = low;
						for (const auto& [at, change] : bpms) {
							if (at > time - TempoEstimate::WindowSec / 2 && at <= time + TempoEstimate::WindowSec / 2) {
								low = (std::min)(low, std::abs(change));
								high = (std::max)(high, std::abs(change));
							}
						}
						for (const TempoEstimate::Candidate& c : candidates) {
							std::fprintf(file, "%s\t%.3f\t%.4f\t%.4f\t%.4f\t%.4f\t%.5f\t%.5f\t%.5f\t%.5f\t%.5f\t%d\t%.5f\t%d",
								song.c_str(), time, bpm, low, high, c.bpm, c.correlation, c.beatFit, c.sixteenthFit, c.contrast, c.rhythm, c.intervals, c.prior, c.rejected ? 1 : 0);
							for (const float share : c.shares) { std::fprintf(file, "\t%.5f", share); }
							std::fprintf(file, "\t%.5f\n", c.model);
						}
					};
				}
				{
					const ProfileScope scope("tempo");
					tempo_.next = TempoEstimate::Build(*spectrum, guide, notes, sink);
				}
				if (file != nullptr) { std::fclose(file); }
				tempo_.done.store(true, std::memory_order_release);
			});
		}
	}
	const TempoEstimate& estimate = tempo_.result;
	auto valueOf = [this](const TempoEstimate::Point& p) { return tempoSharp_ ? p.sharp : p.bpm; }; // (描く値)

	// 縦の範囲: 見当と譜面の BPM が入るように (確からしい見当の 5%〜95% と、譜面の BPM)
	double low = std::numeric_limits<double>::infinity(), high = -std::numeric_limits<double>::infinity();
	{
		std::vector<double> values;
		for (const TempoEstimate::Point& p : estimate.points) {
			if (p.confidence >= 0.2f) { values.push_back(valueOf(p)); }
		}
		std::sort(values.begin(), values.end());
		if (!values.empty()) {
			low = values[values.size() / 20];
			high = values[values.size() - 1 - values.size() / 20];
		}
		// (譜面の BPM は kMaxPlotBpm まで: 時刻を飛ばすための極端な BPM (10 億など) に合わせると、見当の線がつぶれて見えない)
		constexpr double kMaxPlotBpm = 2000;
		for (const auto& [time, bpm] : snapBpm_) {
			if (bpm > 0 && bpm <= kMaxPlotBpm) {
				low = (std::min)(low, bpm);
				high = (std::max)(high, bpm);
			}
		}
		if (!std::isfinite(low)) { low = 100, high = 200; }
		const double margin = (std::max)(10.0, (high - low) * 0.15);
		low = (std::max)(0.0, low - margin);
		high += margin;
	}
	const float plotTop = p0.y + lineHeight + 4, plotBottom = p1.y - 4;
	auto yOf = [&](double bpm) { return plotBottom - (float)((bpm - low) / (high - low)) * (plotBottom - plotTop); };
	// 目盛り (10・20・50・100・200・500… BPM ごと。間が 30px より狭くならない、いちばん細かいもの。
	// 範囲が広くても線の数が増えすぎないように、間隔は上限を決めずに広げる)
	double grid = 10;
	const double pixelsPerBpm = (plotBottom - plotTop) / (high - low);
	for (int step = 0; step < 60 && !(pixelsPerBpm * grid >= 30); ++step) { grid *= step % 3 == 1 ? 2.5 : 2; }
	for (double bpm = std::ceil(low / grid) * grid; bpm <= high; bpm += grid) {
		const float y = yOf(bpm);
		draw->AddLine(ImVec2(p0.x, y), ImVec2(p1.x, y), IM_COL32(255, 255, 255, 22));
		draw->AddText(ImVec2(p0.x + 4, y - lineHeight), EditorDraw::DimTextColor, std::format("{:.0f}", bpm).c_str());
	}
	DrawBarlinesAndPlayhead(p0.x, p0.y, p1.x, p1.y);

	// 譜面の BPM (段々の線)
	const ImU32 chartColor = IM_COL32(255, 120, 120, 220);
	for (size_t i = 0; i < snapBpm_.size(); ++i) {
		const double from = snapBpm_[i].first, to = i + 1 < snapBpm_.size() ? snapBpm_[i + 1].first : viewStart_ + width / pxPerSec_ + 1;
		const float x0 = p0.x + (float)((from - viewStart_) * pxPerSec_), x1 = p0.x + (float)((to - viewStart_) * pxPerSec_);
		if (x1 < p0.x || x0 > p1.x) { continue; }
		const float y = yOf(snapBpm_[i].second);
		draw->AddLine(ImVec2(x0, y), ImVec2(x1, y), chartColor, 2);
		if (i + 1 < snapBpm_.size()) { draw->AddLine(ImVec2(x1, y), ImVec2(x1, yOf(snapBpm_[i + 1].second)), chartColor, 1); }
	}
	// 見当 (確からしいほど濃く): 点 (StepSec ごと) を直線でつなぐ。時刻の飛んだところ (見当を出さなかった窓) は切る。
	// 点の間が 6px 以上あれば、点も小さな丸で出す (前後とつながらない点も)
	const TempoEstimate::Point* nearest = nullptr;
	const std::vector<TempoEstimate::Point>& points = estimate.points;
	auto screenOf = [&](size_t i) { return ImVec2(p0.x + (float)((points[i].time - viewStart_) * pxPerSec_), yOf(valueOf(points[i]))); };
	auto joined = [&](size_t i) { return i + 1 < points.size() && points[i + 1].time - points[i].time <= TempoEstimate::StepSec * 1.5; }; // (i と i + 1 をつなぐ)
	auto colorOf = [](const TempoEstimate::Point& p) {
		const ImU32 alpha = (ImU32)(60 + 195 * std::clamp(p.confidence, 0.0f, 1.0f));
		return p.fromNotes ? IM_COL32(130, 230, 140, alpha) : IM_COL32(120, 200, 255, alpha);
	};
	const bool dots = TempoEstimate::StepSec * pxPerSec_ >= 6;
	for (size_t i = 0; i < points.size(); ++i) {
		const ImVec2 from = screenOf(i);
		const bool visible = from.x >= p0.x - 2 && from.x <= p1.x + 2;
		if (joined(i)) {
			const ImVec2 to = screenOf(i + 1);
			if (to.x >= p0.x - 2 && from.x <= p1.x + 2) { draw->AddLine(from, to, colorOf(points[i]), 1.5f); }
		}
		if (visible && (dots || !(joined(i) || (i > 0 && joined(i - 1))))) { draw->AddCircleFilled(from, 2.0f, colorOf(points[i])); }
		if (hovered && from.x >= p0.x && from.x <= p1.x && (nearest == nullptr || std::abs(points[i].time - mouseTime) < std::abs(nearest->time - mouseTime))) { nearest = &points[i]; }
	}
	// 上の行: 全体の見当と、色の説明
	std::string header = estimate.Empty() ? std::string(lang.Tr(wave_.GetState() == Waveform::State::Loading ? "曲を読み込み中..." : tempo_.worker.joinable() ? "BPM を推し量っています..." : "スペクトログラムがありません"))
		: lang.Format("曲全体の見当: 約 {0} BPM", NumberParse::ToFixed(estimate.overall, 1));
	draw->AddText(ImVec2(p0.x + 4, p0.y + 2), EditorDraw::TextColor, header.c_str());
	// (色の説明は右に寄せる。全体の見当と重なるほど狭ければ出さない)
	const std::string legend = lang.Tr("━ 音から推し量った BPM (濃いほど確か。緑はノーツに合わせて測ったところ)   ─ 譜面の BPM");
	const float legendX = p1.x - ImGui::CalcTextSize(legend.c_str()).x - 6;
	if (legendX >= p0.x + 4 + ImGui::CalcTextSize(header.c_str()).x + 16) { draw->AddText(ImVec2(legendX, p0.y + 2), EditorDraw::DimTextColor, legend.c_str()); }
	draw->PopClipRect();
	if (nearest != nullptr) {
		std::string chartBpm;
		for (const auto& [time, bpm] : snapBpm_) {
			if (time <= mouseTime + 1e-9) { chartBpm = NumberParse::ToString(bpm); }
		}
		ImGui::BeginTooltip();
		ImGui::TextUnformatted(lang.Format("{0} 秒: 約 {1} BPM (確からしさ {2}%)", EditorUi::Seconds(nearest->time), NumberParse::ToFixed(valueOf(*nearest), 1), (int)std::lround(nearest->confidence * 100)).c_str());
		if (tempoSharp_ && std::abs(nearest->sharp - nearest->bpm) >= 0.05) {
			ImGui::TextDisabled("%s", lang.Format("逆畳み込みの前 (窓で均した値): 約 {0} BPM", NumberParse::ToFixed(nearest->bpm, 1)).c_str());
		}
		if (!chartBpm.empty()) { ImGui::TextDisabled("%s", lang.Format("譜面の BPM: {0}", chartBpm).c_str()); }
		const std::string hit = std::to_string((int)std::lround(nearest->noteHit * 100));
		if (nearest->fromNotes) {
			const double ms = nearest->noteOffset * 1000.0;
			ImGui::TextUnformatted(lang.Format("ノーツ {0} 個に合わせて測った値 (音の頭が見つかったもの {1}%。ノーツと音の頭のずれ {2} ms)", nearest->noteCount, hit, (ms >= 0 ? "+" : "") + NumberParse::ToFixed(ms, 0)).c_str());
			if (nearest->audioBpm > 0) { ImGui::TextDisabled("%s", lang.Format("音だけで推し量った値: 約 {0} BPM", NumberParse::ToFixed(nearest->audioBpm, 1)).c_str()); }
		}
		else {
			if (nearest->noteCount >= TempoEstimate::MinAnchorNotes) { ImGui::TextDisabled("%s", lang.Format("ノーツ {0} 個に合わなかったので、音だけで推し量った値です (音の頭が見つかったもの {1}%)", nearest->noteCount, hit).c_str()); }
			if (nearest->runnerUp > 0) { ImGui::TextDisabled("%s", lang.Format("2 番目の候補: 約 {0} BPM", NumberParse::ToFixed(nearest->runnerUp, 1)).c_str()); }
		}
		// (聞き分けた音符の長さの割合。多い順に。説明のつかなかった間隔は「そのほか」)
		std::vector<std::pair<float, int>> shares;
		float explained = 0;
		for (int v = 0; v < TempoEstimate::NoteValueCount; ++v) {
			explained += nearest->shares[(size_t)v];
			if (nearest->shares[(size_t)v] >= 0.01f) { shares.emplace_back(nearest->shares[(size_t)v], v); }
		}
		if (!shares.empty()) {
			std::sort(shares.begin(), shares.end(), std::greater<>());
			std::string text;
			for (const auto& [share, v] : shares) {
				text += (text.empty() ? "" : "・") + lang.Tr(TempoEstimate::NoteValues()[(size_t)v].name) + " " + std::to_string((int)std::lround(share * 100)) + "%";
			}
			if (explained < 0.99f) { text += "・" + lang.Format("そのほか {0}%", (int)std::lround((1 - explained) * 100)); }
			ImGui::TextUnformatted(lang.Format("聞き分けた音符の間隔: {0}", text).c_str());
		}
		if (!nearest->fromNotes) { ImGui::TextDisabled("%s", lang.Tr("(音の頭の間隔から推し量った目安です。倍・半分の値になることがあります)").c_str()); }
		ImGui::EndTooltip();
	}
	ImGui::End();
}

void ChartEditor::DrawTimelinePanel() {
	if (!ImGui::Begin(EditorUi::PanelWindowName(ctx_.lang, Panel::Timeline).c_str(), &panelOpen_[(size_t)Panel::Timeline], EditorDraw::TimePanelFlags)) {
		ImGui::End();
		return;
	}
	DrawFollowControls();
	// 今の小節 (カーソル) からテキストへ
	{
		const ChartData& chart = ctx_.session.chart;
		const std::string label = ctx_.lang.Format("テキストの小節 {0} へ", chart.BarlineIndex);
		EditorDraw::SameLineIfFits(ImGui::CalcTextSize(label.c_str()).x + 16, 16);
		if (ImGui::SmallButton((label + "###textAtCursor").c_str())) { JumpTextToBarline(chart.BarlineIndex); }
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
			ImGui::SetTooltip("%s", ctx_.lang.Tr("今の小節 (譜面制作モードのカーソル) の行へ、テキストを移す。タイムラインをダブルクリックしても、その小節へ移ってテキストも移る。F5 は、時間軸のパネルを選んでいるときは今の小節から再生する").c_str());
		}
	}
	// テキストのカーソルの位置へ
	{
		const std::string label = ctx_.lang.Tr("テキストのカーソルへ");
		EditorDraw::SameLineIfFits(ImGui::CalcTextSize(label.c_str()).x + 16, 4);
		if (ImGui::SmallButton(EditorUi::Label(label, "seekToText").c_str())) { SeekToTextCursor(); }
		if (ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal)) {
			ImGui::SetTooltip("%s", ctx_.lang.Tr("今の時刻を、テキストのカーソルの位置 (カーソルの後ろの音符。命令の行なら、次の音符) へ動かす (Shift+F5)").c_str());
		}
	}
	const ImVec2 size = ImGui::GetContentRegionAvail();
	const float width = (std::max)(size.x, 1.0f), height = (std::max)(size.y, 1.0f);
	const ImVec2 p0 = ImGui::GetCursorScreenPos();
	const ImVec2 p1(p0.x + width, p0.y + height);
	const ChartData& cd = ctx_.session.chart;
	const float lineHeight = ImGui::GetTextLineHeight();
	// 上: 目盛り (ドラッグで時刻を送る) / 真ん中: 音符と命令 / 下: トランスフォームで選んだ音符の帯
	const float rulerBottom = p0.y + lineHeight + 4;
	const float bandsTop = (std::max)(p1.y - TransformBandsHeight(), rulerBottom + 1);
	ImGui::SetCursorScreenPos(ImVec2(p0.x, rulerBottom));
	ImGui::InvisibleButton("##timeline", ImVec2(width, (std::max)(bandsTop - rulerBottom, 1.0f)));
	const bool hovered = ImGui::IsItemHovered(), activated = ImGui::IsItemActivated(), released = ImGui::IsItemDeactivated();
	if (activated && ImGui::GetIO().KeyShift) { timelineSelecting_ = true; }
	double mouseTime = 0;
	const bool clicked = HandleTimeAxisInput(p0.x, width, mouseTime, !timelineSelecting_);
	if (activated) { timelineFrom_ = mouseTime; }
	TimeAxisContextMenu(mouseTime);
	ImDrawList* draw = ImGui::GetWindowDrawList();
	draw->AddRectFilled(p0, p1, EditorDraw::Background);
	draw->PushClipRect(p0, p1, true);

	TimeAxisView view;
	FillAxisView(view, p0.x, rulerBottom, p1.x, bandsTop);
	view.laneY = rulerBottom + 12;

	// 小節線
	for (int i = 0; i < (int)cd.BarlineDatas.size(); ++i) {
		const BarlineData& bar = cd.BarlineDatas[i];
		const float x = view.X(bar.AbsTime);
		if (!view.Visible(x, 0)) { continue; }
		const bool cursor = i == cd.BarlineIndex && cd.ChartCreateMode;
		draw->AddLine(ImVec2(x, rulerBottom), ImVec2(x, bandsTop), cursor ? EditorDraw::CursorBarColor : bar.DisplayFlag ? EditorDraw::BarlineColor : EditorDraw::HiddenBarlineColor, cursor ? 2.0f : 1.0f);
	}
	draw->AddLine(ImVec2(p0.x, view.laneY), ImVec2(p1.x, view.laneY), IM_COL32(255, 255, 255, 30));

	// 命令 (音符の下の段) と音符
	draw->PushClipRect(ImVec2(p0.x, rulerBottom), ImVec2(p1.x, bandsTop), true);
	cd.ForEachNoteList([&](const auto& notes) {
		DrawCommands(cd, notes, view, view.laneY + 14, lineHeight + 1);
		EditorDraw::Notes(notes, view);
		// トランスフォームで選んでいる音符には輪
		for (const TransformEntry* entry : PickedEntries()) {
			const float x = view.X(entry->liveTime);
			if (view.Visible(x, 0)) { draw->AddCircle(ImVec2(x, view.laneY), 10, EditorDraw::CursorBarColor, 0, 2); }
		}
	});
	draw->PopClipRect();
	if (cd.BarlineDatas.empty()) {
		draw->AddText(ImVec2(p0.x + 8, view.laneY - 8), EditorDraw::DimTextColor, ctx_.lang.Tr("譜面を読み込んでいません").c_str());
	}
	// Shift + ドラッグ: 時間の範囲
	if (timelineSelecting_) {
		const float from = view.X(timelineFrom_ + view.blankTime), to = ImGui::GetIO().MousePos.x;
		draw->AddRectFilled(ImVec2((std::min)(from, to), rulerBottom), ImVec2((std::max)(from, to), bandsTop), IM_COL32(120, 200, 255, 50));
	}

	const float now = view.X(cd.NowTime);
	draw->AddLine(ImVec2(now, rulerBottom), ImVec2(now, bandsTop), EditorDraw::PlayheadColor, 2);
	DrawTimeRuler(view, p0.y, rulerBottom);
	if (bandsTop < p1.y) { DrawTransformBands(view, bandsTop, p1.y); }
	draw->PopClipRect();

	// 見るだけ (クリックで一番近い小節へ。ダブルクリックならテキストもその小節へ)。音符を置くのは音符のエディター。
	// Shift + クリック・ドラッグ: トランスフォームで選ぶ (一番近い音符・時間の範囲)
	if (timelineSelecting_) {
		if (released) {
			SelectTimelineRange(timelineFrom_, mouseTime, clicked);
			timelineSelecting_ = false;
		}
	}
	else if (clicked) { MoveToNearestBarline(mouseTime); }
	if (hovered && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left) && !ImGui::GetIO().KeyShift) {
		MoveToNearestBarline(mouseTime);
		JumpTextToBarline(cd.BarlineIndex);
	}
	if (hovered) { ImGui::SetTooltip("%s", ctx_.lang.Format("{0} 秒 (クリックで一番近い小節へ・Shift + クリックかドラッグで、トランスフォームで選ぶ)", EditorUi::Seconds(mouseTime)).c_str()); }
	// (コマ送り: , と . で 1 コマ、Shift で 10 コマ)
	if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows) && !ImGui::GetIO().WantTextInput) {
		if (keys_->Pressed(EditorKey::StepBack, true)) { StepFrames(-1); }
		if (keys_->Pressed(EditorKey::StepForward, true)) { StepFrames(1); }
		if (keys_->Pressed(EditorKey::StepBackMore, true)) { StepFrames(-10); }
		if (keys_->Pressed(EditorKey::StepForwardMore, true)) { StepFrames(10); }
		transform_.focusedNow = true; // (Ctrl+S で適用・Ctrl+Z で値を戻す)
	}
	ImGui::End();
}

void ChartEditor::SelectTimelineRange(double from, double to, bool click) {
	const ChartData& cd = ctx_.session.chart;
	if (!TransformUsable()) {
		std::string reason;
		CanEditChart(reason);
		SetStatus(reason, true);
		return;
	}
	const double low = (std::min)(from, to) + cd.BlankTime, high = (std::max)(from, to) + cd.BlankTime;
	std::vector<int> lives;
	cd.ForEachNoteList([&](const auto& notes) {
		int nearest = -1;
		double distance = 12 / pxPerSec_; // (クリック: 12px の中で一番近い音符)
		for (int i = 0; i < (int)notes.size(); ++i) {
			const auto& note = notes[(size_t)i];
			if (!(note.Barline || (note.Type >= '1' && note.Type <= '9')) || !cd.OnPlayableBranch(note)) { continue; }
			if (click) {
				if (std::abs(note.AbsTime - low) < distance) {
					distance = std::abs(note.AbsTime - low);
					nearest = i;
				}
			}
			else if (note.AbsTime >= low && note.AbsTime <= high) { lives.push_back(i); }
		}
		if (nearest >= 0) { lives.push_back(nearest); }
	});
	PickTransformNotes(lives, ImGui::GetIO().KeyCtrl);
}

} // namespace tmg

#else

namespace tmg {
void ChartEditor::ReleaseSpectrumTiles() { tiles_ = SpectrumTiles{}; }
} // namespace tmg

#endif
