// 譜面エディター: 時間軸のパネル (波形・スペクトログラム・立ち上がり・タイムライン)。
// タイムラインは見るだけ (小節線・音符・命令)。音符を置くのは音符のエディター (ChartEditorNotes.cpp)
#include "EditorUi/ChartEditor.h"
#include "Editor/ProfileScope.h"
#include "App/GameContext.h"
#include "EditorUi/ChartEditorUi.h"
#include "Sdl/EditorWindow.h"

#if TMG_EDITOR
#include "EditorUi/ChartEditorDraw.h"
#include "Chart/TempoCurve.h"
#include "Editor/EditorKeys.h"
#include "Util/WorkerThread.h"

namespace tmg {

namespace {

// 色
constexpr ColorA kWaveColor = Rgba(90, 150, 210);
constexpr ColorA kRmsColor = Rgba(170, 220, 255, 110);
constexpr ColorA kOnsetColor = Rgba(255, 150, 40, 200);
constexpr ColorA kGogoColor = Rgba(255, 120, 0, 40);

constexpr int MarkerRowCount = 5; // 命令の文字を並べる段の数

// 命令の文字を段に並べる (前の文字と重なるなら次の段。どの段にも入らなければ印だけ)
class MarkerRows {
public:
	// firstRowY: 1 段目の高さ・rowHeight: 段の間
	MarkerRows(const gui::Gui& ui, const TimeAxisView& view, float firstRowY, float rowHeight) : ui_(ui), view_(view) {
		for (int row = 0; row < MarkerRowCount; ++row) { rowY_[row] = firstRowY + row * rowHeight; }
	}

	void Put(float x, ColorA color, const std::string& text) {
		view_.draw->Line(Vec2(x, rowY_[0] - 2), Vec2(x, view_.bottom), (color & 0x00FFFFFF) | 0x50000000);
		const float width = ui_.TextWidth(text);
		for (int row = 0; row < MarkerRowCount; ++row) {
			if (x < rowEnd_[row] + 4) { continue; }
			view_.draw->Text(Vec2(x + 2, rowY_[row]), color, text);
			rowEnd_[row] = x + 2 + width;
			return;
		}
	}

private:
	const gui::Gui& ui_;
	const TimeAxisView& view_;
	float rowY_[MarkerRowCount]{};
	float rowEnd_[MarkerRowCount] = { -1e9f, -1e9f, -1e9f, -1e9f, -1e9f };
};

std::string Short(double value) { return EditorUi::Short(value); }

// 命令の印を出すために覚えておく、1 つ前の音符の値
class CommandValues {
public:
	double bpm = std::numeric_limits<double>::quiet_NaN();
	std::array<double, 5> scroll{ bpm }; // (ScrollValues)
	double suddenSpawn = bpm, suddenMotion = bpm;
	bool scrollMoving = false; // #GRADATION でスクロールが変わっている間 (音符の値は、書いた値ではない)
};

// 音符の #SCROLL の値: 複素数なら実部・虚部、極座標なら半径・分割数・角度
std::array<double, 5> ScrollValues(const ChartData&, const TMGNoteData& note) {
	if (note.ScrollPolarFlag) { return { 0, 0, note.ScrollRadius, note.ScrollDivValue, note.ScrollTheta }; }
	return { note.Scroll, note.Scrolli, 0, 0, 0 };
}
std::array<double, 5> ScrollValues(const ChartData& chart, const TJANoteData& note) {
	const auto [real, imag] = chart.ScrollOf(note);
	return { real, imag, 0, 0, 0 };
}
// その値を印に出す文 (極座標は、命令に書く順)
std::string ScrollText(const std::array<double, 5>& scroll) {
	const auto& [real, imag, radius, div, theta] = scroll;
	if (div != 0) { return Short(radius) + ", " + Short(div) + ", " + Short(theta); }
	return imag != 0 ? Short(real) + (imag < 0 ? "+" : "-") + Short(std::abs(imag)) + "i" : Short(real);
}

// 値の並び (a~b~c)
std::string SeriesText(const std::vector<double>& values) {
	std::string text;
	for (const double value : values) { text += (text.empty() ? "" : "~") + Short(value); }
	return text;
}
// 音符 note (番号 index) の、BPM が少しずつ変わる区間 (区間の中でなければ nullptr)
const TempoRegion* TempoRegionAt(const ChartData& chart, const TMGNoteData&, int index) { return chart.TempoRegionOf(index); }
const TempoRegion* TempoRegionAt(const ChartData&, const TJANoteData&, int) { return nullptr; }

// 判定枠の動く区間 (#JPOSSTART〜#JPOSEND) の印を付ける音符 (番号と文。番号の順で、同じ音符では終わりが先)
std::vector<std::pair<int, const char*>> JposRegionMarks(const ChartData& chart) {
	std::vector<std::pair<int, const char*>> marks;
	for (const JposRegion& region : chart.JposRegions) {
		if (region.Last != region.First) { marks.emplace_back(region.Last, "JPOS END"); }
	}
	for (const JposRegion& region : chart.JposRegions) { marks.emplace_back(region.First, "JPOS"); }
	std::stable_sort(marks.begin(), marks.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
	return marks;
}

// 1 つの譜面 (TJA か TMG) の命令 (値が変わったところ) とゴーゴーの区間を描く
template<class Note>
void DrawCommands(const gui::Gui& ui, const ChartData& chart, const std::vector<Note>& notes, const TimeAxisView& view, float firstRowY, float rowHeight) {
	MarkerRows markers(ui, view, firstRowY, rowHeight);
	std::vector<std::optional<CommandValues>> flows; // 流れごと (#LAYERSTART で重ねた範囲は、その範囲の中で変わったところ)
	std::vector<std::pair<double, bool>> gogo;       // ゴーゴーの始まり (true)・終わりの時刻
	int nextBranch = 0;                              // まだ印を付けていない #BRANCHSTART (太鼓さん大次郎の再現)
	const std::vector<std::pair<int, const char*>> jposMarks = JposRegionMarks(chart);
	size_t nextJpos = 0; // まだ印を付けていない jposMarks
	auto band = [&view](double from, double to, ColorA color) {
		const float x1 = (std::max)(view.X(from), view.left), x2 = (std::min)(view.X(to), view.right);
		if (x2 > x1) { view.draw->Fill(Vec2(x1, view.top), Vec2(x2, view.bottom), color); }
	};
	for (size_t i = 0; i < notes.size(); ++i) {
		const Note& note = notes[i];
		const bool onBranch = chart.OnPlayableBranch((int)i);
		const float x = view.X(note.AbsTime);
		const bool visible = view.Visible(x, 40);
		// ゴーゴータイム
		const bool gogoStartHere = note.GOGOFlag == GOGOTime::GOGOStart;
		const bool gogoEndHere = note.GOGOFlag == GOGOTime::GOGOEnd;
		if (gogoStartHere) { gogo.emplace_back(note.AbsTime, true); }
		if (gogoEndHere) { gogo.emplace_back(note.AbsTime, false); }
		// 命令 (今の分岐のものだけ。値が変わったところ)
		for (; nextJpos < jposMarks.size() && jposMarks[nextJpos].first == (int)i; ++nextJpos) {
			if (onBranch && visible) { markers.Put(x, Rgba(160, 200, 255), jposMarks[nextJpos].second); }
		}
		if (onBranch) {
			if ((size_t)note.Layer >= flows.size()) { flows.resize((size_t)note.Layer + 1); }
			std::optional<CommandValues>& flow = flows[(size_t)note.Layer];
			// (重ねた範囲の最初は、範囲の始まりの値の、空の音符)
			if (!flow) { flow = note.Overlay() ? CommandValues{ note.BPM, ScrollValues(chart, note), note.SuddenSpawnSec, note.SuddenMotionSec } : CommandValues(); }
			auto& [bpm, scroll, suddenSpawn, suddenMotion, scrollMoving] = *flow;
			if constexpr (std::is_same_v<Note, TMGNoteData>) {
				if (const GradationData* gradation = chart.GradationOf(note); gradation != nullptr && gradation->Flag != GradationType::Set) {
					scrollMoving = gradation->Flag == GradationType::Start && std::any_of(gradation->Tracks.begin(), gradation->Tracks.end(), [](const GradationTrack& track) { return track.param <= GradationParamType::ScrollTheta; });
				}
			}
			// (BPM が少しずつ変わる区間は、始めに値の並びを出す。中の音符ごとには出さない)
			const TempoRegion* const region = TempoRegionAt(chart, note, (int)i);
			if (region != nullptr && region->First == (int)i) {
				if (visible) { markers.Put(x, Rgba(255, 120, 120), "BPM " + SeriesText(region->Curve->Values())); }
			}
			else if (note.BPM != bpm && region == nullptr && visible) { markers.Put(x, Rgba(255, 120, 120), "BPM " + Short(note.BPM)); }
			bpm = note.BPM;
			if (const std::array<double, 5> values = ScrollValues(chart, note); !scrollMoving && values != scroll) {
				if (visible && i > 0) { markers.Put(x, Rgba(120, 220, 120), "SC " + ScrollText(values)); }
				scroll = values;
			}
			// SUDDEN (秒数が変わったところ)
			if (note.SuddenSpawnSec != suddenSpawn || note.SuddenMotionSec != suddenMotion) {
				if (visible && i > 0) { markers.Put(x, Rgba(160, 200, 255), "SUDDEN " + Short(note.SuddenSpawnSec) + " " + Short(note.SuddenMotionSec)); }
				suddenSpawn = note.SuddenSpawnSec;
				suddenMotion = note.SuddenMotionSec;
			}
			if (visible) {
				if (note.DelayTime != 0) { markers.Put(x, Rgba(220, 220, 120), "DELAY " + Short(note.DelayTime)); }
				if (gogoStartHere) { markers.Put(x, Rgba(255, 160, 60), "GOGO"); }
				if (gogoEndHere) { markers.Put(x, Rgba(255, 160, 60), "GOGO END"); }
				if (note.Section) { markers.Put(x, Rgba(200, 160, 255), "SECTION"); }
				if (note.LevelHold) { markers.Put(x, Rgba(200, 160, 255), "LEVELHOLD"); }
				if (note.JPOSFlag != 0) { markers.Put(x, Rgba(160, 200, 255), "JPOS"); }
				if constexpr (std::is_same_v<Note, TMGNoteData>) {
					if (chart.GradationFlagOf(note) == GradationType::Start) { markers.Put(x, Rgba(120, 220, 220), "GRAD"); }
					if (note.HiSpeedChangeFlag) { markers.Put(x, Rgba(120, 220, 220), "HS " + Short(note.HiSpeed)); }
				}
			}
		}
		if (chart.Daijiro()) {
			// (BranchStart は黄色い小節線の印で、付かない分岐もある。分岐の始まりの時刻に付ける)
			for (; nextBranch <= chart.BranchGroupOf(note); ++nextBranch) {
				const float start = view.X(chart.BranchDatas[(size_t)nextBranch].StartTime);
				if (view.Visible(start, 40)) { markers.Put(start, Rgba(255, 255, 255), "BRANCH"); }
			}
		}
		else if (note.BranchStart && visible) { markers.Put(x, Rgba(255, 255, 255), "BRANCH"); }
	}
	// (重ねた譜面は、時刻の順に始まり・終わる)
	if (flows.size() > 1) { std::stable_sort(gogo.begin(), gogo.end(), [](const auto& a, const auto& b) { return a.first < b.first; }); }
	std::optional<double> gogoStart;
	for (const auto& [time, start] : gogo) {
		if (start) { gogoStart = time; }
		else if (gogoStart) {
			band(*gogoStart, time, kGogoColor);
			gogoStart.reset();
		}
	}
	if (gogoStart) { band(*gogoStart, *gogoStart + 1e6, kGogoColor); } // 終わりの無いゴーゴータイム
}

// 濃淡の調整: 0〜1 の値の暗い方 floor を切り、残りを gamma 乗する (gamma が小さいほど明るく、大きいほど濃淡がはっきりする)
double Tone(int value, double floor, double gamma) {
	const double x = std::clamp((value / 255.0 - floor) / (std::max)(1.0 - floor, 1e-3), 0.0, 1.0);
	return std::pow(x, gamma);
}

// スペクトログラムの色 (value: 0〜255)。強いほど明るい (黒 → 紫 → 赤 → 橙 → 薄い黄)
ColorA LevelColor(int value, double floor, double gamma) {
	constexpr int stops[][3] = { { 0, 0, 4 }, { 40, 11, 84 }, { 140, 41, 129 }, { 229, 80, 57 }, { 252, 175, 62 }, { 252, 253, 191 } };
	const double t = Tone(value, floor, gamma) * (std::size(stops) - 1);
	const auto i = (std::min)((size_t)t, std::size(stops) - 2);
	const double f = t - (double)i;
	auto mix = [&](int c) { return (int)std::lround(stops[i][c] + (stops[i + 1][c] - stops[i][c]) * f); };
	return Rgba(mix(0), mix(1), mix(2));
}

// 立ち上がり (流束) の色 (黒 → 青 → 水色 → 白)
ColorA FluxColor(int value, double floor, double gamma) {
	constexpr int stops[][3] = { { 0, 0, 0 }, { 16, 40, 120 }, { 30, 160, 210 }, { 230, 250, 255 } };
	const double t = Tone(value, floor, gamma) * (std::size(stops) - 1);
	const auto i = (std::min)((size_t)t, std::size(stops) - 2);
	const double f = t - (double)i;
	auto mix = [&](int c) { return (int)std::lround(stops[i][c] + (stops[i + 1][c] - stops[i][c]) * f); };
	return Rgba(mix(0), mix(1), mix(2));
}

} // namespace

// ------------------------------------------------------------
// 時間軸
// ------------------------------------------------------------

void ChartEditor::SetFollow(bool follow) {
	if (follow == follow_) { return; }
	follow_ = follow;
	SetStatus((follow ? ctx_.lang.Tr("今の時刻を追いかけます") : ctx_.lang.Tr("今の時刻を追いかけるのをやめました")) + KeyHint(EditorKey::Follow, TrKey("{0} で切り替え")));
}

// 今の時刻を追いかける: 今の時刻をいつも決めた位置 (followAt_。既定は真ん中) に置く (再生中は時刻と一緒に滑らかに流れる)。
// 時刻が跳んだとき (小節を移った・再生を始めた・追いかけ始めた) は、その差を followOffset_ に入れて、少しずつ 0 に戻す (ぱっと飛ばない)
void ChartEditor::FollowPlayhead() {
	const double clock = ui_->Time();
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
	if (ui_->IsWindowFocused()) { axisFocused_ = true; } // (F5 は今の小節から)
	const gui::Io& io = ui_->Io();
	const double mouseTime = viewStart_ + (io.mouse.x - x0) / pxPerSec_;
	clickTime = mouseTime;
	// ホイール (と横のホイール): 時間軸を送る (追いかけるのはやめる)。Ctrl + ホイール: 拡大・縮小
	// (Alt + ホイールは、パネルの側で使う。ノーツエディターの段を縦に送る)
	if (ui_->IsItemHovered() && !io.alt && (io.wheel != 0 || io.wheelX != 0)) {
		if (!io.ctrl) {
			const float wheel = io.wheel != 0 ? io.wheel : -io.wheelX;
			viewStart_ -= wheel * width * wheelStep_ * (io.shift ? WheelShiftRate : 1) / pxPerSec_; // (Shift で多く)
			follow_ = false;
		}
		else if (io.wheel != 0) {
			// Ctrl + ホイール: マウスの位置を中心に拡大・縮小 (追いかけているときは、今の時刻を決めた位置にしたまま)
			pxPerSec_ = std::clamp(pxPerSec_ * std::pow(1.25, (double)io.wheel), MinPxPerSec, MaxPxPerSec);
			viewStart_ = mouseTime - (io.mouse.x - x0) / pxPerSec_;
			if (follow_) {
				followOffset_ = 0;
				followTarget_ = std::numeric_limits<double>::quiet_NaN();
				viewStart_ = AxisNow() - width / pxPerSec_ * followAt_;
				followTarget_ = viewStart_;
			}
		}
	}
	if (drag && ui_->IsItemActive() && ui_->IsMouseDragging(gui::MouseLeft, 3)) {
		viewStart_ -= io.mouseDelta.x / pxPerSec_;
		follow_ = false;
	}
	// 左ボタンを、ほとんど動かさずに放した: クリック (右ボタンを放したときと、ダブルクリックの 2 回目は数えない)
	return ui_->IsItemDeactivated() && ui_->IsMouseReleased(gui::MouseLeft) && ui_->IsMouseStill(gui::MouseLeft) && !ui_->IsMouseSecond(gui::MouseLeft);
}

void ChartEditor::FillAxisView(TimeAxisView& view, float left, float top, float right, float bottom) const {
	const ChartData& cd = ctx_.session.chart;
	view.draw = &ui_->Draw();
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
	const gui::Io& io = ui_->Io();
	if (ui_->IsItemHovered() && ui_->IsMouseReleased(gui::MouseRight) && ui_->IsMouseStill(gui::MouseRight)) {
		menuTime_ = songTime;
		ui_->OpenPopup("##axisMenu");
	}
	if (!ui_->BeginPopup("##axisMenu")) { return; }
	const Localization& lang = ctx_.lang;
	const ChartData& cd = ctx_.session.chart;
	// その時刻の小節 (一番近い小節線と、その時刻を含む小節)
	const double chartTime = menuTime_ + cd.BlankTime;
	const int containing = cd.BarlineAt(chartTime + 1e-9);
	ui_->TextDisabled(lang.Format("{0} 秒 (小節 {1})", EditorUi::Seconds(menuTime_), containing));
	ui_->Separator();
	if (ui_->MenuItem(EditorUi::Label(lang.Tr("一番近い小節へ移る"), "moveBar"))) { MoveToNearestBarline(menuTime_); }
	if (ui_->MenuItem(EditorUi::Label(lang.Format("{0} 秒から再生", EditorUi::Seconds(menuTime_)), "playTime"))) { PlayFromTime(menuTime_); }
	if (ui_->MenuItem(EditorUi::Label(lang.Format("小節 {0} から再生", containing), "playBar"))) { PlayFromBarline(containing); }
	if (ui_->MenuItem(EditorUi::Label(lang.Format("テキストの小節 {0} へ", containing), "textBar"))) { JumpTextToBarline(containing); }
	ui_->Separator();
	// OFFSET: 小節 1 の頭をここに・指定した小節の頭をここに (書き換えて保存し、読み直す)
	if (ui_->IsWindowAppearing()) {
		// (初めは、一番近い小節)
		int nearest = 1;
		for (int i = 1; i < (int)cd.BarlineDatas.size(); ++i) {
			if (std::abs(cd.BarlineDatas[(size_t)i].AbsTime - chartTime) < std::abs(cd.BarlineDatas[(size_t)nearest].AbsTime - chartTime)) { nearest = i; }
		}
		alignBarline_ = nearest;
	}
	if (ui_->MenuItem(EditorUi::Label(lang.Tr("ここを OFFSET にする (小節 1 の頭をここに)"), "offsetHere"), "", false, cd.BarlineDatas.size() > 1)) { AlignBarlineTo(1, menuTime_); }
	ui_->NextItemWidth(ui_->FontSize() * 6);
	ui_->InputInt("##alignBar", &alignBarline_);
	alignBarline_ = std::clamp(alignBarline_, 1, (std::max)(1, (int)cd.BarlineDatas.size() - 1));
	ui_->SameLine();
	if (ui_->Button(EditorUi::Label(lang.Format("小節 {0} の頭をここに合わせる", alignBarline_), "alignBar"))) {
		AlignBarlineTo(alignBarline_, menuTime_);
		ui_->ClosePopup();
	}
	ui_->ItemTooltip(lang.Tr("OFFSET を書き換えて、その小節の頭がこの時刻に来るようにします (譜面全体が同じだけずれます)"));
	ui_->Separator();
	bool follow = follow_;
	if (ui_->MenuItem(EditorUi::Label(lang.Tr("今の時刻を追いかける"), "followMenu"), keys_->Name(EditorKey::Follow), &follow)) { SetFollow(follow); }
	if (ui_->MenuItem(EditorUi::Label(lang.Tr("今の時刻へ戻る"), "toNow"))) {
		followTarget_ = std::numeric_limits<double>::quiet_NaN();
		SetFollow(true);
	}
	ui_->EndPopup();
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
	gui::DrawList* draw = &ui_->Draw();
	const ChartData& cd = ctx_.session.chart;
	for (const BarlineData& bar : cd.BarlineDatas) {
		const float x = x0 + (float)((bar.AbsTime - cd.BlankTime - viewStart_) * pxPerSec_);
		if (x >= x0 && x <= x1) { draw->Line(Vec2(x, y0), Vec2(x, y1), Rgba(255, 255, 255, 30)); }
	}
	const float now = x0 + (float)((SongNow() - viewStart_) * pxPerSec_);
	draw->Line(Vec2(now, y0), Vec2(now, y1), EditorDraw::PlayheadColor, 2);
}

// ------------------------------------------------------------
// 波形
// ------------------------------------------------------------

void ChartEditor::DrawWaveformPanel() {
	if (!ui_->Begin(EditorUi::PanelWindowName(ctx_.lang, Panel::Waveform), &panelOpen_[(size_t)Panel::Waveform], EditorDraw::TimePanelFlags)) {
		ui_->End();
		return;
	}
	const Vec2 size = ui_->Avail();
	const float width = (std::max)(size.x, 1.0f), height = (std::max)(size.y, 1.0f);
	const Vec2 p0 = ui_->CursorPos();
	const Vec2 p1(p0.x + width, p0.y + height);
	ui_->InvisibleButton("##wave", Vec2(width, height));
	double click = 0;
	if (HandleTimeAxisInput(p0.x, width, click)) { MoveToNearestBarline(click); }
	if (ui_->IsItemHovered() && ui_->IsMouseDoubleClicked(gui::MouseLeft)) { PlayFromTime(click); } // (ダブルクリック: ここから再生)
	TimeAxisContextMenu(click);
	if (ui_->IsItemHovered()) { ui_->SetTooltip(ctx_.lang.Format("{0} 秒 (クリックで一番近い小節へ・ダブルクリックでここから再生・右クリックで OFFSET など)", EditorUi::Seconds(click))); }
	gui::DrawList* draw = &ui_->Draw();
	draw->Fill(p0, p1, EditorDraw::Background);
	draw->PushClip(p0, p1);
	const float mid = (p0.y + p1.y) / 2, half = height / 2 - 2;
	const double secPerPx = 1 / pxPerSec_;

	switch (wave_.GetState()) {
	case Waveform::State::Ready: {
		draw->Line(Vec2(p0.x, mid), Vec2(p1.x, mid), Rgba(255, 255, 255, 30));
		// 1 画素の区間を、画面の左端ではなく曲の時刻 0 から数えた格子に固定する (送っても、同じ時刻の区間は同じ最小・最大になり、ちらつかない)。
		// 画素の途中から始まる分は、ずらして描く (端は少し薄くなり、なめらかに動く)
		const double firstColumn = std::floor(viewStart_ * pxPerSec_);
		const auto shift = (float)(firstColumn - viewStart_ * pxPerSec_);
		for (int x = 0; x <= (int)width; ++x) {
			const double t0 = (firstColumn + x) * secPerPx;
			float low = 0, high = 0;
			if (!wave_.MinMax(t0, t0 + secPerPx, low, high)) { continue; }
			const float px = p0.x + (float)x + shift;
			draw->Fill(Vec2(px, mid - high * half), Vec2(px + 1, mid - low * half + 1), kWaveColor);
			// RMS の包絡線 (真ん中から上下に。前後の値の間を直線で補う)
			const float rms = wave_.Rms(t0 + secPerPx / 2);
			draw->Fill(Vec2(px, mid - rms * half), Vec2(px + 1, mid + rms * half + 1), kRmsColor);
		}
		// 立ち上がり (上の 1/4 に短い線)
		const std::vector<double>& onsets = wave_.Onsets();
		for (auto it = std::lower_bound(onsets.begin(), onsets.end(), viewStart_); it != onsets.end(); ++it) {
			const float x = p0.x + (float)((*it - viewStart_) * pxPerSec_);
			if (x > p1.x) { break; }
			draw->Line(Vec2(x, p0.y), Vec2(x, p0.y + height * 0.25f), kOnsetColor, 1.5f);
		}
		break;
	}
	case Waveform::State::Loading:
		draw->Text(Vec2(p0.x + 8, mid - 8), EditorDraw::TextColor, ctx_.lang.Tr("曲を読み込み中..."));
		break;
	case Waveform::State::Failed:
		draw->Text(Vec2(p0.x + 8, mid - 8), EditorDraw::DimTextColor, ctx_.lang.Tr("曲を読めませんでした"));
		break;
	case Waveform::State::Empty:
	default:
		draw->Text(Vec2(p0.x + 8, mid - 8), EditorDraw::DimTextColor, ctx_.lang.Tr("曲がありません"));
		break;
	}
	DrawBarlinesAndPlayhead(p0.x, p0.y, p1.x, p1.y);
	draw->PopClip();
	ui_->End();
}

// ------------------------------------------------------------
// スペクトログラム・立ち上がり
// ------------------------------------------------------------

void ChartEditor::EnsureSpectrumTiles(int first, int last, bool onset) {
	const std::shared_ptr<const Spectrogram> spectrum = wave_.Spectrum();
	if (!spectrum || spectrum->Empty()) { return; }
	const int count = (spectrum->columns + TileColumns - 1) / TileColumns;
	if (tiles_.source != spectrum) {
		tiles_.source = spectrum;
		tiles_.floor = toneFloor_;
		tiles_.gamma = toneGamma_;
		tiles_.level.assign((size_t)count, Texture());
		tiles_.flux.assign((size_t)count, Texture());
	}
	// 1 フレームに作るのは 2 枚まで (画像を作る間、画面が止まらないように)
	int budget = 2;
	std::vector<Texture>& images = onset ? tiles_.flux : tiles_.level;
	const std::vector<std::uint8_t>& values = onset ? spectrum->flux : spectrum->level;
	std::vector<std::uint32_t> pixels;
	for (int t = (std::max)(0, first); t <= (std::min)(last, count - 1) && budget > 0; ++t) {
		if (images[(size_t)t]) { continue; }
		const int column0 = t * TileColumns;
		const int columns = (std::min)(TileColumns, spectrum->columns - column0);
		pixels.assign((size_t)columns * Spectrogram::Rows, 0);
		for (int c = 0; c < columns; ++c) {
			const std::uint8_t* cell = &values[(size_t)(column0 + c) * Spectrogram::Rows];
			for (int r = 0; r < Spectrogram::Rows; ++r) {
				// (画像の上が高い音)
				pixels[(size_t)(Spectrogram::Rows - 1 - r) * columns + c] = onset ? FluxColor(cell[r], tiles_.floor, tiles_.gamma) : LevelColor(cell[r], tiles_.floor, tiles_.gamma);
			}
		}
		images[(size_t)t] = Texture::FromPixels(columns, Spectrogram::Rows, std::span((const std::uint8_t*)pixels.data(), pixels.size() * 4), false);
		--budget;
	}
}

void ChartEditor::DrawSpectrumToolbar(bool onset) {
	const Localization& lang = ctx_.lang;
	const std::shared_ptr<const Spectrogram> spectrum = wave_.Spectrum();
	const int rate = spectrum && spectrum->secPerColumn > 0 ? (int)std::lround(spectrum->settings.hop / spectrum->secPerColumn) : 0;
	// ずらす幅 (時間方向の細かさ)。つまみを放したら (値が決まったら) 作り直す
	// (つまみには ms だけを出す。数の欄はサンプル)
	const std::string ms = rate > 0 ? NumberParse::ToTrimmed(spectrumInput_.hop * 1000.0 / rate, 2) + " ms" : std::to_string(spectrumInput_.hop);
	const bool hopDone = EditorDraw::SliderWithInput(*ui_, EditorUi::Label(lang.Tr("時間の細かさ"), "hop"), spectrumInput_.hop, Spectrogram::Settings::MinHop, Spectrogram::Settings::MaxHop, ms, 200, 56, gui::SliderLog).done;
	ui_->ItemTooltip(lang.Tr("列を何サンプルずつずらすか (右の欄。小さいほど時間方向に細かい)。つまみを放すか、欄で Enter で作り直す"));
	// 窓の大きさ (小さいほど時間の分解能が高く、低い音の周波数の分解能が低い)
	ui_->SameLine(0, 16);
	ui_->Text(lang.Tr("窓"));
	ui_->SameLine();
	ui_->NextItemWidth(ui_->TextSize("0000").x + ui_->FrameHeight() * 2);
	bool fftDone = false;
	if (ui_->BeginCombo("##fft", std::to_string(spectrumInput_.fftSize))) {
		for (int size : Spectrogram::Settings::FftSizes) {
			if (ui_->Selectable(std::to_string(size), size == spectrumInput_.fftSize)) {
				spectrumInput_.fftSize = size;
				fftDone = true;
			}
		}
		ui_->EndCombo();
	}
	ui_->ItemTooltip(lang.Tr("フーリエ変換の窓の大きさ (サンプル)。小さいほど音の頭がくっきりし、大きいほど低い音の高さが細かく分かれる"));
	ui_->SameLine();
	if (ui_->SmallButton(EditorUi::Label(lang.Tr("既定に戻す"), "spectrumDefault"))) {
		spectrumInput_ = Spectrogram::Settings{};
		fftDone = true;
	}
	// くっきりさせる (時間方向の逆畳み込み。作り直す)
	if (EditorDraw::SliderWithInput(*ui_, EditorUi::Label(lang.Tr("くっきり"), "sharpen"), spectrumInput_.sharpen, 0, Spectrogram::Settings::MaxSharpen, spectrumInput_.sharpen == 0 ? lang.Tr("しない") : "{}", 80, 40).done) { fftDone = true; }
	ui_->ItemTooltip(lang.Tr("窓の長さで時間方向にぼやけた分を、逆畳み込み (Richardson-Lucy 法。数は繰り返す回数) で戻して、音の立ち上がりをくっきり見せる。大きいほど強く、作るのに時間がかかる"));
	// 濃淡 (作り直さずに、画像だけ作り直す)
	float floor = (float)toneFloor_;
	const EditorDraw::SliderResult floorResult = EditorDraw::SliderWithInput(*ui_, EditorUi::Label(lang.Tr("暗いところを切る"), "toneFloor"), floor, 0.0f, 0.9f, "{:.2f}", 90, 48);
	ui_->ItemTooltip(lang.Tr("これより弱いところを黒にする (0〜0.9。80dB の範囲のうち、下から何割か)"));
	float gamma = (float)toneGamma_;
	const EditorDraw::SliderResult gammaResult = EditorDraw::SliderWithInput(*ui_, EditorUi::Label(lang.Tr("濃淡"), "toneGamma"), gamma, 0.3f, 3.0f, "{:.2f}", 90, 48, gui::SliderLog);
	ui_->ItemTooltip(lang.Tr("1 より小さいと弱い音も明るく、大きいと強い音だけが明るくなる (濃淡がはっきりする)"));
	if (floorResult.changed || gammaResult.changed) {
		toneFloor_ = floor;
		toneGamma_ = gamma;
	}
	if ((floorResult.done || gammaResult.done) && (tiles_.floor != toneFloor_ || tiles_.gamma != toneGamma_)) {
		tiles_ = SpectrumTiles(); // (画像は、見えるところから作り直す)
		ui_->MarkDirty();
	}
	// 立ち上がりを聴こえ方に合わせる (作り直す)
	auto checkFits = [&](const char* label) { ui_->SameLineIfFits(EditorDraw::CheckWidth(*ui_, lang.Tr(label)), 16); };
	checkFits("聴こえ方に合わせる");
	if (ui_->Checkbox(EditorUi::Label(lang.Tr("聴こえ方に合わせる"), "perceptual"), &spectrumInput_.perceptual)) { fftDone = true; }
	ui_->ItemTooltip(lang.Tr("立ち上がりを、人が音の頭として聞き分けられるものに寄せる: 耳の感度 (A 特性) で重み付けし、20ms 前と比べ (ゆっくり大きくなる音を頭と見ない)、大きい音に隠れる音は数えない"));
	// GPU で計算する (使えなければ CPU で)
	checkFits("GPU で計算する");
	if (ui_->Checkbox(EditorUi::Label(lang.Tr("GPU で計算する"), "spectrumGpu"), &spectrumInput_.gpu)) { fftDone = true; }
	if (ui_->IsItemHovered(gui::HoverDelay)) {
		std::string tip = lang.Tr("FFT を GPU (計算シェーダー) で行う。使えないときは CPU で行う (結果は同じ)");
		if (const std::shared_ptr<const Spectrogram> built = wave_.Spectrum(); built != nullptr && !built->Empty()) {
			tip += "\n" + lang.Format("今のもの: {0} で {1} 秒", built->computedOnGpu ? "GPU" : "CPU", NumberParse::ToTrimmed(built->fftSeconds, 3));
		}
		ui_->SetTooltip(tip);
	}
	if ((hopDone || fftDone) && !(spectrumInput_ == spectrum_)) {
		spectrum_ = spectrumInput_.Clamped();
		spectrumInput_ = spectrum_;
		wave_.Load(wave_.Path(), spectrum_);
		ui_->MarkDirty();
	}
	if (wave_.Rebuilding()) {
		ui_->SameLine(0, 16);
		ui_->TextDisabled(lang.Tr("作り直しています..."));
	}
	if (!onset) { return; }
	// 立ち上がりの目印の見つけ方 (作り直さずに、すぐ見つけ直す)
	bool peaksChanged = false;
	ui_->NewLine();
	ui_->SameLine(0, 0);
	float ratio = (float)peakSettings_.ratio;
	if (EditorDraw::SliderWithInput(*ui_, EditorUi::Label(lang.Tr("目印の感度"), "peakRatio"), ratio, 1.0f, 3.0f, "x{:.2f}", 100, 52).changed) { peakSettings_.ratio = ratio; peaksChanged = true; }
	ui_->ItemTooltip(lang.Tr("立ち上がりの強さが、前後 0.25 秒の平均の何倍を超えたら目印にするか (小さいほど多く見つける)"));
	float peakFloor = (float)peakSettings_.floor;
	if (EditorDraw::SliderWithInput(*ui_, EditorUi::Label(lang.Tr("下限"), "peakFloor"), peakFloor, 0.0f, 0.5f, "{:.3f}", 100, 52, 0, "{:.3f}").changed) { peakSettings_.floor = peakFloor; peaksChanged = true; }
	ui_->ItemTooltip(lang.Tr("それに足す下限 (強さの最大を 1 として。大きいほど小さい音を目印にしない)"));
	float gap = (float)peakSettings_.minGapMs;
	if (EditorDraw::SliderWithInput(*ui_, EditorUi::Label(lang.Tr("まとめる間隔"), "peakGap"), gap, 5.0f, 300.0f, "{:.0f} ms", 100, 52, 0, "{:.0f}").changed) { peakSettings_.minGapMs = gap; peaksChanged = true; }
	ui_->ItemTooltip(lang.Tr("これより近い目印は、大きい方だけにする (ms)"));
	ui_->SameLineIfFits(ui_->TextSize(lang.Tr("既定に戻す")).x + 16, 16);
	if (ui_->SmallButton(EditorUi::Label(lang.Tr("既定に戻す"), "peakDefault"))) {
		peakSettings_ = Spectrogram::PeakSettings{};
		peaksChanged = true;
	}
	if (peaksChanged) { ui_->MarkDirty(); }
}

void ChartEditor::DrawSpectrogramPanel(bool onset) {
	const Panel panel = onset ? Panel::Onset : Panel::Spectrogram;
	if (!ui_->Begin(EditorUi::PanelWindowName(ctx_.lang, panel), &panelOpen_[(size_t)panel], EditorDraw::TimePanelFlags)) {
		ui_->End();
		return;
	}
	DrawSpectrumToolbar(onset);
	const Vec2 size = ui_->Avail();
	const float width = (std::max)(size.x, 1.0f), height = (std::max)(size.y, 1.0f);
	const Vec2 p0 = ui_->CursorPos();
	const Vec2 p1(p0.x + width, p0.y + height);
	ui_->InvisibleButton(onset ? "##onset" : "##spectrum", Vec2(width, height));
	double click = 0;
	if (HandleTimeAxisInput(p0.x, width, click)) { MoveToNearestBarline(click); }
	TimeAxisContextMenu(click);
	const bool hovered = ui_->IsItemHovered();
	gui::DrawList* draw = &ui_->Draw();
	draw->Fill(p0, p1, EditorDraw::Background);
	draw->PushClip(p0, p1);

	const std::shared_ptr<const Spectrogram> spectrum = wave_.Spectrum();
	if (wave_.GetState() != Waveform::State::Ready || !spectrum || spectrum->Empty()) {
		const char* text = wave_.GetState() == Waveform::State::Loading ? TrKey("曲を読み込み中...") : TrKey("スペクトログラムがありません");
		draw->Text(Vec2(p0.x + 8, p0.y + 8), EditorDraw::DimTextColor, ctx_.lang.Tr(text));
	}
	else {
		const Spectrogram& s = *spectrum;
		// 見える列と、そのタイル
		const double c0 = (viewStart_ - s.firstColumnSec) / s.secPerColumn;
		const double c1 = (viewStart_ + width / pxPerSec_ - s.firstColumnSec) / s.secPerColumn;
		const int t0 = (int)std::floor(c0 / TileColumns), t1 = (int)std::floor(c1 / TileColumns);
		EnsureSpectrumTiles(t0, t1, onset);
		const std::vector<Texture>& images = onset ? tiles_.flux : tiles_.level;
		for (int t = (std::max)(0, t0); t <= (std::min)(t1, (int)images.size() - 1); ++t) {
			if (!images[(size_t)t]) { continue; }
			const int column0 = t * TileColumns;
			const int columns = (std::min)(TileColumns, s.columns - column0);
			const double from = s.ColumnSec(column0) - s.secPerColumn / 2, to = from + columns * s.secPerColumn;
			const float x0 = p0.x + (float)((from - viewStart_) * pxPerSec_), x1 = p0.x + (float)((to - viewStart_) * pxPerSec_);
			draw->Picture(images[(size_t)t], Vec2(x0, p0.y), Vec2(x1, p1.y));
		}
		// 周波数の目盛り (低いパネルでは、下の文字と重なる文字を省く)
		const float half = ui_->LineHeight() / 2;
		float free = p1.y;
		for (double hz : { 50.0, 100.0, 200.0, 500.0, 1000.0, 2000.0, 5000.0, 10000.0 }) {
			if (hz >= s.topHz) { continue; }
			const float y = p1.y - (float)(s.RowOf(hz) / Spectrogram::Rows) * height;
			draw->Line(Vec2(p0.x, y), Vec2(p0.x + 6, y), Rgba(255, 255, 255, 140));
			const float middle = std::clamp(y, p0.y + half, (std::max)(p1.y - half, p0.y + half));
			if (middle + half * 0.8f > free) { continue; }
			free = middle - half * 0.8f;
			draw->Text(Vec2(p0.x + 8, middle - half), Rgba(255, 255, 255, 150), hz >= 1000 ? Short(hz / 1000) + "k" : Short(hz));
		}
		if (onset) {
			// 立ち上がりの強さ (線) と目印 (上の短い線)
			std::vector<Vec2> points;
			points.reserve((size_t)width + 1);
			for (int x = 0; x <= (int)width; ++x) {
				const double ta = viewStart_ + x / pxPerSec_, tb = ta + 1 / pxPerSec_;
				const auto ca = (std::ptrdiff_t)std::floor((ta - s.firstColumnSec) / s.secPerColumn + 0.5);
				const auto cb = (std::max)(ca, (std::ptrdiff_t)std::floor((tb - s.firstColumnSec) / s.secPerColumn + 0.5));
				float value = 0;
				for (std::ptrdiff_t c = (std::max)((std::ptrdiff_t)0, ca); c <= cb && c < (std::ptrdiff_t)s.strength.size(); ++c) { value = (std::max)(value, s.strength[(size_t)c]); }
				points.emplace_back(p0.x + (float)x, p1.y - 2 - value * (height - 4) * 0.9f);
			}
			draw->Polyline(points, Rgba(255, 255, 255, 200), 1.2f);
			// (目印は、見つけ方を変えたら見つけ直す)
			if (peaks_.of != spectrum || !(peaks_.settings == peakSettings_)) {
				peaks_.times = s.FindPeaks(peakSettings_);
				peaks_.of = spectrum;
				peaks_.settings = peakSettings_;
			}
			for (auto it = std::lower_bound(peaks_.times.begin(), peaks_.times.end(), viewStart_); it != peaks_.times.end(); ++it) {
				const float x = p0.x + (float)((*it - viewStart_) * pxPerSec_);
				if (x > p1.x) { break; }
				draw->Line(Vec2(x, p0.y), Vec2(x, p0.y + height * 0.2f), kOnsetColor, 1.5f);
			}
		}
		if (hovered) {
			const double hz = s.RowHz((p1.y - ui_->Io().mouse.y) / height * Spectrogram::Rows);
			ui_->SetTooltip(ctx_.lang.Format("{0} 秒・{1} Hz (クリックで一番近い小節へ)", EditorUi::Seconds(click), (int)std::lround(hz)));
		}
	}
	DrawBarlinesAndPlayhead(p0.x, p0.y, p1.x, p1.y);
	draw->PopClip();
	ui_->End();
}

// ------------------------------------------------------------
// タイムライン
// ------------------------------------------------------------

void ChartEditor::DrawFollowControls() {
	const Localization& lang = ctx_.lang;
	bool follow = follow_;
	if (ui_->Checkbox(EditorUi::Label(lang.Tr("今の時刻を追いかける"), "followCheck"), &follow)) { SetFollow(follow); }
	ui_->ItemTooltip(lang.Tr("ホイール・ドラッグで送るとやめる") + KeyHint(EditorKey::Follow, TrKey("{0} で切り替え")));
	float at = (float)(followAt_ * 100);
	if (EditorDraw::SliderWithInput(*ui_, EditorUi::Label(lang.Tr("追いかける位置"), "followAt"), at, 0, 100, "{:.0f} %", 120, 48, 0, "{:.0f}").changed) {
		followAt_ = at / 100.0;
		ui_->MarkDirty();
	}
	ui_->ItemTooltip(lang.Tr("追いかけるとき、今の時刻の線をパネルのどこに置くか (左端 0%・真ん中 50%・右端 100%)"));
}

std::string ChartEditor::DriftText(const TempoEstimate::Drift& drift, bool& off) const {
	constexpr double kNoticeSec = 0.010; // (曲の頭から終わりまでに、ずれがこれより動けば、BPM が違うとみなす。測る誤差は 5ms ほど)
	const Localization& lang = ctx_.lang;
	const auto ms = [](double seconds) {
		const long value = std::lround(seconds * 1000);
		return (value > 0 ? "+" : "") + std::to_string(value);
	};
	off = std::abs(drift.offsetTo - drift.offsetFrom) >= kNoticeSec;
	std::string text = lang.Format("ノーツと音のずれ: 頭 {0} ms → 終わり {1} ms", ms(drift.offsetFrom), ms(drift.offsetTo));
	if (!off) { return text + lang.Tr(" (BPM は合っています)"); }
	// (直した値を書けるのは、BPM が 1 つだけの譜面。途中で変わる譜面では、どの区間の BPM が違うのかまでは分からない)
	const bool single = !snap_.bpm.empty() && std::ranges::all_of(snap_.bpm, [&](const auto& change) { return std::abs(change.second) == std::abs(snap_.bpm.front().second); });
	if (single) { text += lang.Format(" (BPM を {0} にすると合います)", NumberParse::ToFixed(std::abs(snap_.bpm.front().second) * drift.BpmFactor(), 3)); }
	else { text += lang.Tr(drift.slope > 0 ? TrKey(" (譜面の BPM が、音より少し速い)") : TrKey(" (譜面の BPM が、音より少し遅い)")); }
	return text;
}

void ChartEditor::DrawTempoPanel() {
	if (!ui_->Begin(EditorUi::PanelWindowName(ctx_.lang, Panel::Tempo), &panelOpen_[(size_t)Panel::Tempo], EditorDraw::TimePanelFlags)) {
		ui_->End();
		return;
	}
	const Localization& lang = ctx_.lang;
	// 目安の BPM (数か、譜面の BPM。あれば、その前後だけを探して細かく詰める)
	ui_->AlignText();
	ui_->Text(lang.Tr("目安の BPM"));
	ui_->SameLine();
	ui_->NextItemWidth(ui_->FontSize() * 6);
	ui_->BeginDisabled(tempoGuideChart_);
	if (ui_->InputDouble("##tempoGuide", &tempoGuide_, 0, 0, tempoGuide_ > 0 ? "{:.2f}" : lang.Tr("使わない"))) {
		tempoGuide_ = std::clamp(tempoGuide_, 0.0, 2000.0);
		ui_->MarkDirty();
	}
	ui_->EndDisabled();
	ui_->ItemTooltip(lang.Tr("おおよその BPM を入れると、その前後 (±15%) だけを探して、細かく決めます (倍・半分を取り違えない。0 なら使わない)"));
	ui_->SameLine();
	if (ui_->Checkbox(EditorUi::Label(lang.Tr("譜面の BPM を目安にする"), "tempoGuideChart"), &tempoGuideChart_)) { ui_->MarkDirty(); }
	ui_->ItemTooltip(lang.Tr("譜面の BPM (時刻ごと。#BPMCHANGE も) を目安にします。譜面の BPM が合っているかを確かめるのに"));
	ui_->SameLine();
	if (ui_->Checkbox(EditorUi::Label(lang.Tr("変化をくっきり (逆畳み込み)"), "tempoSharp"), &tempoSharp_)) { ui_->MarkDirty(); }
	ui_->ItemTooltip(lang.Tr("BPM は前後 3 秒の窓の中で均して推し量るので、変わるところは窓の長さだけなだらかになります。逆畳み込みで均す前に戻して、変わる時刻をくっきり出します (窓の中に変化があるところだけ)"));
	{
		const std::string label = EditorUi::Label(lang.Tr("ノーツに合わせる"), "tempoNotes");
		ui_->SameLineIfFits(EditorDraw::CheckWidth(*ui_, label));
		if (ui_->Checkbox(label, &tempoNotes_)) { ui_->MarkDirty(); }
		ui_->ItemTooltip(lang.Tr("譜面のノーツが何拍目にあるかを手がかりに、ノーツのところの音の頭の時刻から BPM を測ります (倍・半分を取り違えず、細かく決まります。時刻は音から測るので、譜面の BPM がずれていれば、音の BPM が出ます)。ノーツに合わせて測ったところは緑で描きます。ノーツの少ない窓・音の頭と合わない窓は、音だけで推し量ります (青)"));
	}
	const Vec2 size = ui_->Avail();
	const float width = (std::max)(size.x, 1.0f), height = (std::max)(size.y, 1.0f);
	const Vec2 p0 = ui_->CursorPos();
	const Vec2 p1(p0.x + width, p0.y + height);
	ui_->InvisibleButton("##tempo", Vec2(width, height));
	double mouseTime = 0;
	if (HandleTimeAxisInput(p0.x, width, mouseTime)) { MoveToNearestBarline(mouseTime); }
	if (ui_->IsItemHovered() && ui_->IsMouseDoubleClicked(gui::MouseLeft)) { PlayFromTime(mouseTime); }
	TimeAxisContextMenu(mouseTime);
	const bool hovered = ui_->IsItemHovered();
	gui::DrawList* draw = &ui_->Draw();
	draw->Fill(p0, p1, EditorDraw::Background);
	draw->PushClip(p0, p1);
	const float lineHeight = ui_->LineHeight();

	// 見当 (スペクトログラム・目安が変わったら、裏のスレッドで作り直す。作っている間は前のものを出す)
	UpdateNotesSnapshot(); // (譜面の BPM の変わるところ: snap_.bpm)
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
					for (const auto& [time, bpm] : snap_.bpm) {
						if (time <= p.time + 1e-9) { chart = std::abs(bpm); }
					}
					std::fprintf(file, "%.3f\t%.4f\t%.4f\t%.3f\t%d\t%.4f\t%d\t%.3f\t%.4f\t%.4f\n", p.time, p.bpm, p.sharp, p.confidence, p.fromNotes ? 1 : 0, p.audioBpm, p.noteCount, p.noteHit, p.noteOffset, chart);
				}
				std::fclose(file);
			}
		}
	}
	const std::shared_ptr<const Spectrogram> spectrum = wave_.TempoSpectrum();
	// (譜面の BPM を使うとき (目安・特徴の書き出し) は、譜面を読み直したら作り直す)
	const char* featuresPath = std::getenv("TMG_TEMPO_FEATURES");
	const int chartKey = tempoGuideChart_ || tempoNotes_ || featuresPath != nullptr ? snap_.generation : 0;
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
			if (tempoNotes_) { notes = snap_.tempoNotes; }
			tempo_.worker = WorkerThread::Start([this, spectrum, value = tempoGuide_, useChart = tempoGuideChart_, bpms = snap_.bpm, notes = std::move(notes), features = std::move(features), song = std::move(song)] {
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
			}, [this](const std::string&) { // (メモリが足りないときなど: 見当は無し)
				tempo_.next = TempoEstimate();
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
		for (const auto& [time, bpm] : snap_.bpm) {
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
		draw->Line(Vec2(p0.x, y), Vec2(p1.x, y), Rgba(255, 255, 255, 22));
		draw->Text(Vec2(p0.x + 4, y - lineHeight < plotTop - 2 ? y + 2 : y - lineHeight), EditorDraw::DimTextColor, std::format("{:.0f}", bpm)); // (上の行に掛かるなら、線の下に)
	}
	DrawBarlinesAndPlayhead(p0.x, p0.y, p1.x, p1.y);

	// 譜面の BPM (段々の線)
	const ColorA chartColor = Rgba(255, 120, 120, 220);
	for (size_t i = 0; i < snap_.bpm.size(); ++i) {
		const double from = snap_.bpm[i].first, to = i + 1 < snap_.bpm.size() ? snap_.bpm[i + 1].first : viewStart_ + width / pxPerSec_ + 1;
		const float x0 = p0.x + (float)((from - viewStart_) * pxPerSec_), x1 = p0.x + (float)((to - viewStart_) * pxPerSec_);
		if (x1 < p0.x || x0 > p1.x) { continue; }
		const float y = yOf(snap_.bpm[i].second);
		draw->Line(Vec2(x0, y), Vec2(x1, y), chartColor, 2);
		if (i + 1 < snap_.bpm.size()) { draw->Line(Vec2(x1, y), Vec2(x1, yOf(snap_.bpm[i + 1].second)), chartColor, 1); }
	}
	// 見当 (確からしいほど濃く): 点 (StepSec ごと) を直線でつなぐ。時刻の飛んだところ (見当を出さなかった窓) は切る。
	// 点の間が 6px 以上あれば、点も小さな丸で出す (前後とつながらない点も)
	const TempoEstimate::Point* nearest = nullptr;
	const std::vector<TempoEstimate::Point>& points = estimate.points;
	auto screenOf = [&](size_t i) { return Vec2(p0.x + (float)((points[i].time - viewStart_) * pxPerSec_), yOf(valueOf(points[i]))); };
	auto joined = [&](size_t i) { return i + 1 < points.size() && points[i + 1].time - points[i].time <= TempoEstimate::StepSec * 1.5; }; // (i と i + 1 をつなぐ)
	auto colorOf = [](const TempoEstimate::Point& p) {
		const ColorA alpha = (ColorA)(60 + 195 * std::clamp(p.confidence, 0.0f, 1.0f));
		return p.fromNotes ? Rgba(130, 230, 140, alpha) : Rgba(120, 200, 255, alpha);
	};
	const bool dots = TempoEstimate::StepSec * pxPerSec_ >= 6;
	for (size_t i = 0; i < points.size(); ++i) {
		const Vec2 from = screenOf(i);
		const bool visible = from.x >= p0.x - 2 && from.x <= p1.x + 2;
		if (joined(i)) {
			const Vec2 to = screenOf(i + 1);
			if (to.x >= p0.x - 2 && from.x <= p1.x + 2) { draw->Line(from, to, colorOf(points[i]), 1.5f); }
		}
		if (visible && (dots || !(joined(i) || (i > 0 && joined(i - 1))))) { draw->Disc(from, 2.0f, colorOf(points[i])); }
		if (hovered && from.x >= p0.x && from.x <= p1.x && (nearest == nullptr || std::abs(points[i].time - mouseTime) < std::abs(nearest->time - mouseTime))) { nearest = &points[i]; }
	}
	// 上の行: 全体の見当と、色の説明
	std::string header = estimate.Empty() ? std::string(lang.Tr(wave_.GetState() == Waveform::State::Loading ? "曲を読み込み中..." : tempo_.worker.joinable() ? "BPM を推し量っています..." : "スペクトログラムがありません"))
		: lang.Format("曲全体の見当: 約 {0} BPM", NumberParse::ToFixed(estimate.overall, 1));
	draw->Text(Vec2(p0.x + 4, p0.y + 2), EditorDraw::TextColor, header);
	float headerRight = p0.x + 4 + ui_->TextSize(header).x;
	// (ノーツとのずれの線: 譜面の BPM のわずかな誤差。TempoEstimate::Drift)
	if (tempoNotes_ && estimate.drift) {
		bool off = false;
		const std::string text = DriftText(*estimate.drift, off);
		headerRight += 16;
		draw->Text(Vec2(headerRight, p0.y + 2), off ? Rgba(255, 200, 110) : EditorDraw::TextColor, text);
		headerRight += ui_->TextSize(text).x;
	}
	// (色の説明は右に寄せる。左の文と重なるほど狭ければ出さない)
	const std::string legend = lang.Tr("━ 音から推し量った BPM (濃いほど確か。緑はノーツに合わせて測ったところ)   ─ 譜面の BPM");
	const float legendX = p1.x - ui_->TextSize(legend).x - 6;
	if (legendX >= headerRight + 16) { draw->Text(Vec2(legendX, p0.y + 2), EditorDraw::DimTextColor, legend); }
	draw->PopClip();
	if (nearest != nullptr) {
		std::string chartBpm;
		for (const auto& [time, bpm] : snap_.bpm) {
			if (time <= mouseTime + 1e-9) { chartBpm = NumberParse::ToString(bpm); }
		}
		ui_->BeginTooltip();
		ui_->Text(lang.Format("{0} 秒: 約 {1} BPM (確からしさ {2}%)", EditorUi::Seconds(nearest->time), NumberParse::ToFixed(valueOf(*nearest), 1), (int)std::lround(nearest->confidence * 100)));
		if (tempoSharp_ && std::abs(nearest->sharp - nearest->bpm) >= 0.05) {
			ui_->TextDisabled(lang.Format("逆畳み込みの前 (窓で均した値): 約 {0} BPM", NumberParse::ToFixed(nearest->bpm, 1)));
		}
		if (!chartBpm.empty()) { ui_->TextDisabled(lang.Format("譜面の BPM: {0}", chartBpm)); }
		const std::string hit = std::to_string((int)std::lround(nearest->noteHit * 100));
		if (nearest->fromNotes) {
			const double ms = nearest->noteOffset * 1000.0;
			ui_->Text(lang.Format("ノーツ {0} 個に合わせて測った値 (音の頭が見つかったもの {1}%。ノーツと音の頭のずれ {2} ms)", nearest->noteCount, hit, (ms >= 0 ? "+" : "") + NumberParse::ToFixed(ms, 0)));
			if (nearest->audioBpm > 0) { ui_->TextDisabled(lang.Format("音だけで推し量った値: 約 {0} BPM", NumberParse::ToFixed(nearest->audioBpm, 1))); }
		}
		else {
			if (nearest->noteCount >= TempoEstimate::MinAnchorNotes) { ui_->TextDisabled(lang.Format("ノーツ {0} 個に合わなかったので、音だけで推し量った値です (音の頭が見つかったもの {1}%)", nearest->noteCount, hit)); }
			if (nearest->runnerUp > 0) { ui_->TextDisabled(lang.Format("2 番目の候補: 約 {0} BPM", NumberParse::ToFixed(nearest->runnerUp, 1))); }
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
			ui_->Text(lang.Format("聞き分けた音符の間隔: {0}", text));
		}
		if (!nearest->fromNotes) { ui_->TextDisabled(lang.Tr("(音の頭の間隔から推し量った目安です。倍・半分の値になることがあります)")); }
		ui_->EndTooltip();
	}
	ui_->End();
}

void ChartEditor::DrawTimelinePanel() {
	if (!ui_->Begin(EditorUi::PanelWindowName(ctx_.lang, Panel::Timeline), &panelOpen_[(size_t)Panel::Timeline], EditorDraw::TimePanelFlags)) {
		ui_->End();
		return;
	}
	DrawFollowControls();
	// 今の小節 (カーソル) からテキストへ
	{
		const ChartData& chart = ctx_.session.chart;
		const std::string label = ctx_.lang.Format("テキストの小節 {0} へ", chart.BarlineIndex);
		ui_->SameLineIfFits(ui_->TextSize(label).x + 16, 16);
		if (ui_->SmallButton(label + "###textAtCursor")) { JumpTextToBarline(chart.BarlineIndex); }
		ui_->ItemTooltip(ctx_.lang.Tr("今の小節 (譜面制作モードのカーソル) の行へ、テキストを移す。タイムラインをダブルクリックしても、その小節へ移ってテキストも移る") + KeyHint(EditorKey::Play, TrKey("時間軸のパネルを選んでいるときの {0} は、今の小節から再生する")));
	}
	// テキストのカーソルの位置へ
	{
		const std::string label = ctx_.lang.Tr("テキストのカーソルへ");
		ui_->SameLineIfFits(ui_->TextSize(label).x + 16, 4);
		if (ui_->SmallButton(EditorUi::Label(label, "seekToText"))) { SeekToTextCursor(); }
		ui_->ItemTooltip(ctx_.lang.Tr("今の時刻を、テキストのカーソルの位置 (カーソルの後ろの音符。命令の行なら、次の音符) へ動かす") + KeyHint(EditorKey::SeekToCursor, "{0}"));
	}
	const Vec2 size = ui_->Avail();
	const float width = (std::max)(size.x, 1.0f), height = (std::max)(size.y, 1.0f);
	const Vec2 p0 = ui_->CursorPos();
	const Vec2 p1(p0.x + width, p0.y + height);
	const ChartData& cd = ctx_.session.chart;
	const float lineHeight = ui_->LineHeight();
	// 上: 目盛り (ドラッグで時刻を送る) / 真ん中: 音符と命令 / 下: トランスフォームで選んだ音符の帯
	const float rulerBottom = p0.y + lineHeight + 4;
	const float bandsTop = (std::max)(p1.y - TransformBandsHeight(), rulerBottom + 1);
	ui_->SetCursorPos(Vec2(p0.x, rulerBottom));
	ui_->InvisibleButton("##timeline", Vec2(width, (std::max)(bandsTop - rulerBottom, 1.0f)));
	const bool hovered = ui_->IsItemHovered(), activated = ui_->IsItemActivated(), released = ui_->IsItemDeactivated();
	if (activated && ui_->Io().shift) { timelineSelecting_ = true; }
	double mouseTime = 0;
	const bool clicked = HandleTimeAxisInput(p0.x, width, mouseTime, !timelineSelecting_);
	if (activated) { timelineFrom_ = mouseTime; }
	TimeAxisContextMenu(mouseTime);
	gui::DrawList* draw = &ui_->Draw();
	draw->Fill(p0, p1, EditorDraw::Background);
	draw->PushClip(p0, p1);

	TimeAxisView view;
	FillAxisView(view, p0.x, rulerBottom, p1.x, bandsTop);
	view.laneY = rulerBottom + 12;

	// 小節線
	for (int i = 0; i < (int)cd.BarlineDatas.size(); ++i) {
		const BarlineData& bar = cd.BarlineDatas[i];
		const float x = view.X(bar.AbsTime);
		if (!view.Visible(x, 0)) { continue; }
		const bool cursor = i == cd.BarlineIndex && cd.ChartCreateMode;
		draw->Line(Vec2(x, rulerBottom), Vec2(x, bandsTop), cursor ? EditorDraw::CursorBarColor : bar.DisplayFlag ? EditorDraw::BarlineColor : EditorDraw::HiddenBarlineColor, cursor ? 2.0f : 1.0f);
	}
	draw->Line(Vec2(p0.x, view.laneY), Vec2(p1.x, view.laneY), Rgba(255, 255, 255, 30));

	// 命令 (音符の下の段) と音符
	draw->PushClip(Vec2(p0.x, rulerBottom), Vec2(p1.x, bandsTop));
	cd.ForEachNoteList([&](const auto& notes) {
		DrawCommands(*ui_, cd, notes, view, view.laneY + 14, lineHeight + 1);
		EditorDraw::Notes(notes, view, [&cd](size_t i) { return cd.OnPlayableBranch((int)i); });
		// トランスフォームで選んでいる音符には輪
		for (const TransformEntry* entry : PickedEntries()) {
			const float x = view.X(entry->liveTime);
			if (view.Visible(x, 0)) { draw->Circle(Vec2(x, view.laneY), 10, EditorDraw::CursorBarColor, 2); }
		}
	});
	draw->PopClip();
	if (cd.BarlineDatas.empty()) {
		draw->Text(Vec2(p0.x + 8, view.laneY - 8), EditorDraw::DimTextColor, ctx_.lang.Tr("譜面を読み込んでいません"));
	}
	// Shift + ドラッグ: 時間の範囲
	if (timelineSelecting_) {
		const float from = view.X(timelineFrom_ + view.blankTime), to = ui_->Io().mouse.x;
		draw->Fill(Vec2((std::min)(from, to), rulerBottom), Vec2((std::max)(from, to), bandsTop), Rgba(120, 200, 255, 50));
	}

	const float now = view.X(cd.NowTime);
	draw->Line(Vec2(now, rulerBottom), Vec2(now, bandsTop), EditorDraw::PlayheadColor, 2);
	DrawTimeRuler(view, p0.y, rulerBottom);
	if (bandsTop < p1.y) { DrawTransformBands(view, bandsTop, p1.y); }
	draw->PopClip();

	// 見るだけ (クリックで一番近い小節へ。ダブルクリックならテキストもその小節へ)。音符を置くのは音符のエディター。
	// Shift + クリック・ドラッグ: トランスフォームで選ぶ (一番近い音符・時間の範囲)
	if (timelineSelecting_) {
		if (released) {
			SelectTimelineRange(timelineFrom_, mouseTime, clicked);
			timelineSelecting_ = false;
		}
	}
	else if (clicked) { MoveToNearestBarline(mouseTime); }
	if (hovered && ui_->IsMouseDoubleClicked(gui::MouseLeft) && !ui_->Io().shift) {
		MoveToNearestBarline(mouseTime);
		JumpTextToBarline(cd.BarlineIndex);
	}
	if (hovered) { ui_->SetTooltip(ctx_.lang.Format("{0} 秒 (クリックで一番近い小節へ・Shift + クリックかドラッグで、トランスフォームで選ぶ)", EditorUi::Seconds(mouseTime))); }
	// (コマ送り: , と . で 1 コマ、Shift で 10 コマ)
	if (ui_->IsWindowFocused() && !ui_->Io().wantText) {
		if (keys_->Pressed(*ui_, EditorKey::StepBack, true)) { StepFrames(-1); }
		if (keys_->Pressed(*ui_, EditorKey::StepForward, true)) { StepFrames(1); }
		if (keys_->Pressed(*ui_, EditorKey::StepBackMore, true)) { StepFrames(-10); }
		if (keys_->Pressed(*ui_, EditorKey::StepForwardMore, true)) { StepFrames(10); }
		transform_.focusedNow = true; // (Ctrl+S で適用・Ctrl+Z で値を戻す)
	}
	ui_->End();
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
			if (!(note.Barline || (note.Type >= '1' && note.Type <= '9')) || !cd.OnPlayableBranch(i)) { continue; }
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
	PickTransformNotes(lives, ui_->Io().ctrl);
}

} // namespace tmg

#else

namespace tmg {
} // namespace tmg

#endif
