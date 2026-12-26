// 譜面エディター: トランスフォームの画面 (2 次元のエディター)
//
// ゲームが描いた結果をそのまま映し (エディターは音符を描き直さない)、その上に、選んだ音符の道具の取っ手だけを重ねる。
// 映すのは、ノーツだけの絵 (NotesLayer) か、ゲームの画面 (画面の外は、ノーツだけの絵)。どちらもノーツを描く範囲 (DrawRange) の中だけ。
// 道具 (キーで切り替える):
//   選ぶ (Q): クリック・ドラッグで囲んで選ぶ
//   動かす (W): 判定の位置 (#JUDGEDELAY の Pos)。音符か、矢印 (横・縦)・真ん中の四角をつまむ
//   向き (E): スクロール (#SCROLL)。「位置で決める」なら、音符・矢印をつまんで、今の時刻にいる位置を決める (座標の刻みに合う)。
//     「向きと速さで決める」なら、スクロールの刻みに合わせて決める (矢印の先は、判定の何秒か前にいる位置)。Shift で向きを固定・Alt で速さを固定
//   回す (R): 角度 (#ANGLE)。輪をつまむ。起点のまわりに、判定の位置・スクロールの向きも回せる
//   大きさ (T): 大きさ (#SIZE)。四角の角をつまむ。小節線は、端で長さ・横で太さ (#BARLINESIZE)
//   色 (Y): 色と不透明度 (#COLOR・#ALPHA)
// いくつか選んでいるときは、同じ値にする (1)・今の値に足す (2)・始めから終わりへ少しずつ (3) を切り替える
#include "EditorUi/ChartEditor.h"
#include "App/GameContext.h"
#include "EditorUi/ChartEditorUi.h"
#include "Editor/NoteLocator.h"
#include "Sdl/EditorWindow.h"

#if TMG_EDITOR
#include "EditorUi/ChartEditorDraw.h"
#include "Editor/EditorKeys.h"
#include "Util/Text.h"
#include <unordered_map>

namespace tmg {

namespace {

using Group = NoteTransform::Group;

constexpr float kHandle = 6;          // つまめる点の大きさ (px)
constexpr float kHandleReach = 10;    // つまめる距離 (px)
constexpr float kArrow = 58;          // 矢印の長さ (px)
constexpr float kPickSlack = 6;       // 音符をクリックで選べる、はみ出しの距離 (px)
constexpr float kSameSpot = 4;        // 前のクリックと同じところとみなす距離 (px)
constexpr float kDragStart = 4;       // 押してから、ドラッグとみなすまでの距離 (px)
constexpr int kMaxSpokes = 72;        // 極座標の目安の線の数

constexpr ColorA kPrimary = Rgba(60, 230, 230);
constexpr ColorA kSecondary = Rgba(120, 200, 255, 220);
constexpr ColorA kAxisX = Rgba(255, 90, 90);
constexpr ColorA kAxisY = Rgba(110, 220, 110);
constexpr ColorA kHandleColor = Rgba(255, 210, 60);
constexpr ColorA kPivotColor = Rgba(255, 140, 220);
constexpr ColorA kGroupColor = Rgba(120, 230, 255); // 選んだ音符の真ん中 (まとめて動かす)
constexpr ColorA kJposColor = Rgba(200, 140, 255);

double Snapped(double value, double step, double origin = 0) { return step > 0 ? origin + std::round((value - origin) / step) * step : value; }
float Distance(Vec2 a, Vec2 b) { return std::hypot(a.x - b.x, a.y - b.y); }
float DistanceToSegment(Vec2 p, Vec2 a, Vec2 b) {
	const float dx = b.x - a.x, dy = b.y - a.y, length = dx * dx + dy * dy;
	const float u = length > 0 ? std::clamp(((p.x - a.x) * dx + (p.y - a.y) * dy) / length, 0.0f, 1.0f) : 0.0f;
	return Distance(p, Vec2(a.x + dx * u, a.y + dy * u));
}
ColorA Faded(ColorA color, int alpha) { return (color & 0x00FFFFFF) | ((ColorA)alpha << 24); }

// 道具
class ToolInfo {
public:
	const char* label; // 訳す文
	const char* tip;
};
constexpr ToolInfo kTools[] = {
	{ TrKey("選ぶ"), TrKey("クリックで選ぶ (Ctrl で足す・外す、Shift でそこまで)。ドラッグで囲んで選ぶ") },
	{ TrKey("動かす"), TrKey("判定の位置 (#JUDGEDELAY の Pos) を動かす。音符・矢印・真ん中の四角をつまむ") },
	{ TrKey("向き"), TrKey("スクロール (#SCROLL) を変える。音符をつまむと、今の時刻にそこへ来るスクロールになる (Shift で向きを固定・Alt で速さを固定)") },
	{ TrKey("回す"), TrKey("角度 (#ANGLE) を変える。輪をつまむ") },
	{ TrKey("大きさ"), TrKey("大きさ (#SIZE) を変える。四角の角をつまむ。小節線は、端で長さ・横で太さ (#BARLINESIZE)") },
	{ TrKey("色"), TrKey("色と不透明度 (#COLOR・#ALPHA) を変える") },
};
static_assert(std::size(kTools) == (size_t)TransformTool::Count);

constexpr ToolInfo kCombines[] = {
	{ TrKey("同じ値"), TrKey("選んだ音符を、すべて同じ値にする") },
	{ TrKey("足す"), TrKey("それぞれの今の値から、同じだけ変える (並べた形を崩さずにまとめて動かす)") },
	{ TrKey("少しずつ"), TrKey("始めから終わりへ、少しずつ変える (Lerp)。一番前か一番後ろの音符を動かすと、間の音符がその間の値になる") },
};
static_assert(std::size(kCombines) == (size_t)TransformCombine::Count);

constexpr const char* kPivots[] = {
	TrKey("最後に選んだ音符"), TrKey("選んだものの真ん中"), TrKey("判定枠"), TrKey("それぞれ"), TrKey("好きな位置"),
};
static_assert(std::size(kPivots) == (size_t)TransformPivot::Count);

// 音符の種類の名前 (訳す文)
const char* TypeName(char type) {
	switch (type) {
	case '1': return TrKey("ドン");
	case '2': return TrKey("カッ");
	case '3': case 'A': return TrKey("大ドン");
	case '4': case 'B': return TrKey("大カッ");
	case '5': return TrKey("連打");
	case '6': return TrKey("大連打");
	case '7': case '9': return TrKey("風船");
	case '8': return TrKey("連打・風船の終わり");
	default: return TrKey("小節線");
	}
}

// (この画面は譜面の px (エミュレート解像度の px) で描くので、ゲームの画面の px を PlayField::ChartScale で割る)
std::pair<double, double> InChartPx(const PlayField& field, std::pair<double, double> screen) { return { screen.first / field.ChartScale(), screen.second / field.ChartScale() }; }
// 今の時刻の、判定枠から見た位置。motion: その音符の様子 (ゲームに出ていない音符なら、既定のまま)
// 音符の値を v にしたとき (GRADATION で変わる値も、この値にする)
std::pair<double, double> OffsetsWith(const PlayField& field, const ChartData& cd, TMGNoteData note, const NoteMotion& motion, const NoteTransform& v) {
	note.ScrollPolarFlag = false;
	note.Scroll = v.scrollX;
	note.Scrolli = v.scrollY;
	note.JudgeDelayX = v.hitX;
	note.JudgeDelayY = v.hitY;
	note.JudgeDelaySec = v.delaySec;
	return InChartPx(field, field.NoteOffsets(note, note, motion, cd, cd.NowTime));
}
std::pair<double, double> OffsetsWith(const PlayField& field, const ChartData& cd, TJANoteData note, const NoteMotion& motion, const NoteTransform& v) {
	note.JiroLaneScroll = -1; // (段で変わる #SCROLL ではなく、v の値で流す)
	note.Scroll = v.scrollX;
	note.Scrolli = v.scrollY;
	return InChartPx(field, field.NoteOffsets(note, motion, cd, cd.NowTime));
}
// ゲームに出ている音符 cd の live 番目の、今の値のまま
std::pair<double, double> LiveOffsets(const PlayField& field, const ChartData& cd, NoteTimeline& timeline, int live) {
	const NoteMotion motion = timeline.MotionOf(live);
	return InChartPx(field, cd.IsTmg() ? field.NoteOffsets(cd.TMGNoteDatas[(size_t)live], timeline.ParamsOf(live), motion, cd, cd.NowTime)
		: field.NoteOffsets(cd.TJANoteDatas[(size_t)live], motion, cd, cd.NowTime));
}

// スクロール 1 のときの速さ (px / 秒)
double SpeedOf(const PlayField& field, const ChartData& cd, const TMGNoteData& note) {
	return (cd.ScrollType == SCROLLType::Normal ? note.BPM : cd.NowBPM * cd.NowHiSpeed) / 240 * field.NoteDrawRate() / field.ChartScale();
}
double SpeedOf(const PlayField& field, const ChartData& cd, const TJANoteData& note) {
	return (cd.ScrollType == SCROLLType::Normal ? note.BPM : cd.NowBPM) / 240 * field.NoteDrawRate() / field.ChartScale();
}

} // namespace

// 画面 (パネルを描く間だけ使う)。座標は譜面の px (スキンのエミュレート解像度の px。譜面の #JPOSSCROLL・#JUDGEDELAY の位置・#BARLINESIZE と同じ)。
// 「ゲームの座標」はこの座標のこと。ゲームの画面の px (ノーツの絵の位置など) は unit で割って使う (FromScreen)
class ChartEditor::TransformCanvas {
public:
	double unit = 1;                 // 譜面の px 1 つが、ゲームの画面の何 px か (PlayField::ChartScale)
	Vec2 p0, p1;
	double scale = 1;
	double centerX = 0, centerY = 0; // パネルの真ん中に出す、ゲームの画面の座標
	gui::DrawList* draw = nullptr;
	Vec2 mouse;
	double originX = 0, originY = 0; // 判定枠 (ゲームの座標)
	double screenW = 0, screenH = 0;
	double left = 0, top = 0, right = 0, bottom = 0; // ノーツを描く範囲 (ゲームの座標)
	double noteRadius = 35;          // 小さい音符の半径 (px)
	double gridX = 0, gridY = 0;     // 座標の刻みの原点 (判定枠から)
	bool tmg = false, scrollUsed = false;
	// 最後に選んだ音符 (値は、動かしている値。GRADATION なら動かすキーの値)
	bool hasPrimary = false;
	double x = 0, y = 0;             // 今の位置 (ゲームの座標)
	double hitX = 0, hitY = 0;       // 判定のときの位置 (ゲームの座標)
	double travel = 0;               // スクロールを 1 変えると、今の位置が動く距離 (px)
	double speed = 0;                // スクロール 1 の速さ (px / 秒)
	double theta = 0;                // 音符の向き (画面の上で時計回りが正。ラジアン)
	bool drawn = false;              // ゲームが今描いている
	char type = '0';
	NoteTransform value;

	// ゲームの画面の px の点を、パネルに
	Vec2 FromScreen(double sx, double sy) const { return ToPanel(sx / unit, sy / unit); }
	Vec2 ToPanel(double gx, double gy) const {
		return Vec2((float)((p0.x + p1.x) / 2 + (gx - centerX) * scale), (float)((p0.y + p1.y) / 2 + (gy - centerY) * scale));
	}
	std::pair<double, double> ToGame(Vec2 p) const {
		return { centerX + (p.x - (p0.x + p1.x) / 2) / scale, centerY + (p.y - (p0.y + p1.y) / 2) / scale };
	}
	// 音符の半径 (px。パネルの)
	float RadiusOf(char noteType, double size) const {
		ColorA color = 0;
		float look = 5;
		EditorDraw::NoteLook(noteType, color, look);
		return (std::max)((float)(noteRadius * (look / 5.0) * std::abs(size) * scale), 5.0f);
	}
};

// ------------------------------------------------------------
// ツールバー
// ------------------------------------------------------------

void ChartEditor::DrawTransformToolbar() {
	TransformState& t = transform_;
	TransformSettings& s = t.settings;
	const Localization& lang = ctx_.lang;
	auto put = [this](const std::string& label, float spacing = 8) { ui_->SameLineIfFits(EditorDraw::ButtonWidth(*ui_, label), spacing); };
	// 道具
	for (int i = 0; i < (int)TransformTool::Count; ++i) {
		const std::string key = keys_->Name((EditorKey)((int)EditorKey::ToolSelect + i));
		const std::string label = lang.Tr(kTools[i].label) + (key.empty() ? "" : " (" + key + ")") + "###tool" + std::to_string(i);
		if (i > 0) { put(label, 2); }
		if (ui_->ToggleButton(label, (int)s.tool == i)) {
			s.tool = (TransformTool)i;
			ui_->MarkDirty();
		}
		ui_->ItemTooltip(lang.Tr(kTools[i].tip) + (key.empty() ? "" : "\n" + lang.Format("{0} キーで切り替え (画面を選んでいるとき)", key)));
	}
	// まとめ方
	for (int i = 0; i < (int)TransformCombine::Count; ++i) {
		const std::string key = keys_->Name((EditorKey)((int)EditorKey::CombineSame + i));
		const std::string label = lang.Tr(kCombines[i].label) + (key.empty() ? "" : " (" + key + ")") + "###combine" + std::to_string(i);
		put(label, i == 0 ? 16.0f : 2.0f);
		if (ui_->ToggleButton(label, (int)s.combine == i)) {
			s.combine = (TransformCombine)i;
			ui_->MarkDirty();
		}
		ui_->ItemTooltip(lang.Tr("いくつか選んでいるときの、値の変え方") + "\n" + lang.Tr(kCombines[i].tip));
	}
	// 起点
	const float pivotWidth = ui_->TextSize(lang.Tr(kPivots[1])).x + ui_->FrameHeight() + 16;
	const std::string pivotName = lang.Tr("起点");
	ui_->SameLineIfFits(ui_->TextSize(pivotName).x + pivotWidth + 8, 16);
	ui_->AlignText();
	ui_->Text(pivotName);
	ui_->SameLine(0, 4);
	ui_->NextItemWidth(pivotWidth);
	if (ui_->BeginCombo("##pivot", lang.Tr(kPivots[(size_t)s.pivot]))) {
		for (int i = 0; i < (int)TransformPivot::Count; ++i) {
			if (ui_->Selectable(lang.Tr(kPivots[i]) + "###pivot" + std::to_string(i), (int)s.pivot == i)) {
				s.pivot = (TransformPivot)i;
				ui_->MarkDirty();
			}
		}
		ui_->EndCombo();
	}
	ui_->ItemTooltip(lang.Tr("回す・大きさを変えるときの中心 (判定の位置を、ここのまわりに動かす)。「好きな位置」は、画面の ⊕ をドラッグするか、右クリックの「ここを起点にする」で決める"));
	// 映すもの
	const std::string notesOnly = EditorUi::Label(lang.Tr("ノーツだけ"), "viewNotes"), fullScreen = EditorUi::Label(lang.Tr("ゲームの画面"), "viewScreen");
	ui_->SameLineIfFits(EditorDraw::ButtonWidth(*ui_, notesOnly) + EditorDraw::ButtonWidth(*ui_, fullScreen), 16);
	if (ui_->ToggleButton(notesOnly, !s.gameScreen)) {
		s.gameScreen = false;
		ui_->MarkDirty();
	}
	ui_->ItemTooltip(lang.Tr("ゲームが描いたノーツだけを映す (B キーで切り替え)"));
	ui_->SameLine(0, 2);
	if (ui_->ToggleButton(fullScreen, s.gameScreen)) {
		s.gameScreen = true;
		ui_->MarkDirty();
	}
	ui_->ItemTooltip(lang.Tr("ゲームの画面 (背景・スキンなど) をそのまま映す (B キーで切り替え)。画面の外は、ノーツだけを映す"));
	const std::string fit = EditorUi::Label(lang.Tr("全体を出す"), "fitTransform"), snap = EditorUi::Label(lang.Tr("スナップ..."), "snapPopup");
	put(fit);
	if (ui_->Button(fit)) { t.zoom = 0; }
	put(snap, 2);
	if (ui_->Button(snap)) { ui_->OpenPopup("##snap"); }
	ui_->ItemTooltip(lang.Tr("座標・スクロール・角度・大きさ・秒数の刻み。ドラッグ中に Ctrl を押すと、刻みに合わせない"));
	DrawTransformSnapPopup();
}

void ChartEditor::DrawTransformSnapPopup() {
	if (!ui_->BeginPopup("##snap")) { return; }
	DrawTransformSettings();
	ui_->EndPopup();
}

void ChartEditor::DrawTransformOptions() {
	TransformState& t = transform_;
	TransformSettings& s = t.settings;
	const Localization& lang = ctx_.lang;
	const bool tmg = ctx_.session.chart.IsTmg();
	// 時刻: コマ送り・判定の時刻へ
	const bool scrub = CanScrub();
	ui_->BeginDisabled(!scrub);
	auto step = [&](const char* label, const char* id, int frames, const std::string& tip) {
		if (ui_->RepeatButton(EditorUi::Label(label, id))) { StepFrames(frames); }
		ui_->ItemTooltip(tip);
		ui_->SameLine(0, 2);
	};
	step("<<", "back10", -10, lang.Tr("10 コマ戻す (Shift + ,)"));
	step("<", "back1", -1, lang.Tr("1 コマ戻す (, キー)"));
	ui_->AlignText();
	ui_->Text(lang.Format("{0} 秒", EditorUi::Seconds(SongNow())));
	ui_->ItemTooltip(lang.Tr("今の時刻 (曲の時刻)。タイムラインの上の目盛りをドラッグしても送れる"));
	ui_->SameLine(0, 4);
	step(">", "next1", 1, lang.Tr("1 コマ進める (. キー)"));
	step(">>", "next10", 10, lang.Tr("10 コマ進める (Shift + .)"));
	ui_->EndDisabled();
	const TransformEntry* primary = PrimaryEntry();
	ui_->BeginDisabled(!scrub || primary == nullptr);
	if (ui_->Button(EditorUi::Label(lang.Tr("判定の時刻へ (F)"), "toHit")) && primary != nullptr) { ScrubTo(primary->liveTime - ctx_.session.chart.BlankTime); }
	ui_->EndDisabled();
	ui_->ItemTooltip(lang.Tr("最後に選んだ音符の判定の時刻へ送る"));

	// 道具ごとの設定
	auto number = [&](const std::string& label, const char* id, double& value, const char* format, double low, double high) {
		const float width = ui_->FontSize() * 5;
		ui_->SameLineIfFits(ui_->TextSize(label).x + width + 8, 12);
		ui_->AlignText();
		ui_->Text(label);
		ui_->SameLine(0, 4);
		ui_->NextItemWidth(width);
		if (ui_->InputDouble(id, &value, 0, 0, format)) {
			value = std::clamp(value, low, high);
			ui_->MarkDirty();
		}
	};
	auto check = [&](const std::string& label, const char* id, bool& value, const std::string& tip) {
		ui_->SameLineIfFits(EditorDraw::CheckWidth(*ui_, label), 12);
		if (ui_->Checkbox(EditorUi::Label(label, id), &value)) { ui_->MarkDirty(); }
		ui_->ItemTooltip(tip);
	};
	switch (s.tool) {
	case TransformTool::Move:
		number(lang.Tr("刻み (px)"), "##optPos", s.positionSnap, "{:.1f}", 0, 1000);
		break;
	case TransformTool::Scroll: {
		const std::string byPosition = EditorUi::Label(lang.Tr("位置で決める"), "optByPos"), byDirection = EditorUi::Label(lang.Tr("向きと速さで決める"), "optByDir");
		ui_->SameLineIfFits(EditorDraw::ButtonWidth(*ui_, byPosition) + EditorDraw::ButtonWidth(*ui_, byDirection), 12);
		if (ui_->ToggleButton(byPosition, s.scrollByPosition)) {
			s.scrollByPosition = true;
			ui_->MarkDirty();
		}
		ui_->ItemTooltip(lang.Tr("今の時刻にいる位置を決める (座標の刻みに合う)。その位置に来るスクロールになる"));
		ui_->SameLine(0, 2);
		if (ui_->ToggleButton(byDirection, !s.scrollByPosition)) {
			s.scrollByPosition = false;
			ui_->MarkDirty();
		}
		ui_->ItemTooltip(lang.Tr("向きと速さを決める (スクロールの刻みに合う)。矢印の先 (判定の何秒か前にいる位置) もつまめる"));
		if (tmg) {
			const std::string complexLabel = EditorUi::Label(lang.Tr("複素数"), "optComplex"), polarLabel = EditorUi::Label(lang.Tr("極座標"), "optPolar");
			ui_->SameLineIfFits(EditorDraw::ButtonWidth(*ui_, complexLabel) + EditorDraw::ButtonWidth(*ui_, polarLabel), 12);
			if (ui_->ToggleButton(complexLabel, !s.polar)) { s.polar = false; }
			ui_->ItemTooltip(lang.Tr("#SCROLL(実部, 虚部) の形で書く (刻みも実部・虚部)"));
			ui_->SameLine(0, 2);
			if (ui_->ToggleButton(polarLabel, s.polar)) { s.polar = true; }
			ui_->ItemTooltip(lang.Tr("#SCROLL(半径, 分割数, 角度) の形で書く (刻みも半径・角度)"));
			if (s.polar) { number(lang.Tr("分割数"), "##optDiv", s.polarDiv, "{:.6g}", 1, 100000); }
		}
		if (s.scrollByPosition) { number(lang.Tr("刻み (px)"), "##optScrollPos", s.positionSnap, "{:.1f}", 0, 1000); }
		else {
			number(lang.Tr("刻み"), "##optScroll", s.polar && tmg ? s.radiusSnap : s.scrollSnap, "{:.3g}", 0, 100);
			number(lang.Tr("矢印の先 (秒前)"), "##optLead", s.leadSec, "{:.3g}", 0.001, 60);
		}
		break;
	}
	case TransformTool::Rotate:
		number(lang.Tr("刻み (度)"), "##optAngle", s.angleSnap, "{:.3g}", 0, 360);
		check(lang.Tr("判定の位置も"), "optRotPos", s.rotatePosition, lang.Tr("起点のまわりに、判定の位置も回す (起点が「それぞれ」なら回さない)"));
		check(lang.Tr("スクロールの向きも"), "optRotScroll", s.rotateScroll, lang.Tr("スクロールの向きも、同じだけ回す"));
		break;
	case TransformTool::Scale:
		number(lang.Tr("刻み"), "##optSize", s.sizeSnap, "{:.3g}", 0, 10);
		check(lang.Tr("判定の位置も"), "optScalePos", s.scalePosition, lang.Tr("起点からの判定の位置も、同じ割合で変える (起点が「それぞれ」なら変えない)"));
		break;
	default:
		break;
	}
	if (s.combine == TransformCombine::Lerp && t.picks.size() > 1) {
		check(lang.Tr("時刻で割り振る"), "optLerpTime", s.lerpByTime, lang.Tr("音符の時刻に合わせて、始めから終わりまでの値を割り振る (入れなければ、順番で等しく)"));
		ui_->SameLineIfFits(ui_->FontSize() * 12, 8);
		ui_->NextItemWidth(ui_->FontSize() * 5);
		ui_->Combo("##optLerpMode", &s.lerpMode, GradationSetting::ModeNames);
		ui_->SameLine(0, 2);
		ui_->NextItemWidth(ui_->FontSize() * 6);
		ui_->Combo("##optLerpCurve", &s.lerpCurve, GradationSetting::CurveNames);
	}
	// 書く
	const bool changed = t.HasChanges();
	check(lang.Tr("後ろの音符にも"), "optCarry", s.carryAll, lang.Tr("入れると、変えた値を後ろの音符にも続ける。入れなければ、選んだ音符の後ろで、元の値に戻す命令も書く (プロパティの右クリックで、値ごとに逆にできる)"));
	std::string reason;
	const bool canEdit = CanEditChart(reason);
	const std::string apply = EditorUi::Label(lang.Tr("適用") + KeyHint(EditorKey::Save, "{0}"), "applyTransform"), reset = EditorUi::Label(lang.Tr("全部元に戻す"), "resetTransform");
	ui_->SameLineIfFits(EditorDraw::ButtonWidth(*ui_, apply) + EditorDraw::ButtonWidth(*ui_, reset), 12);
	ui_->BeginDisabled(!changed || !canEdit);
	if (ui_->StrongButton(apply)) {
		if (s.confirmDiff) { t.confirmOpen = true; }
		else { ApplyTransform(); }
	}
	ui_->EndDisabled();
	ui_->ItemTooltip(canEdit ? lang.Tr("変えた値を命令にして、譜面に書いて保存する (Enter でも)") : reason);
	ui_->SameLine(0, 2);
	ui_->BeginDisabled(!changed);
	if (ui_->Button(reset)) { ResetTransform(); }
	ui_->EndDisabled();
}

// ------------------------------------------------------------
// パネル
// ------------------------------------------------------------

void ChartEditor::DrawTransformPanel() {
	if (!ui_->Begin(EditorUi::PanelWindowName(ctx_.lang, Panel::Transform), &panelOpen_[(size_t)Panel::Transform], gui::WindowNoScrollbar | gui::WindowNoWheel)) {
		ui_->End();
		return;
	}
	TransformState& t = transform_;
	const TransformSettings& s = t.settings;
	const Localization& lang = ctx_.lang;
	const ChartData& cd = ctx_.session.chart;
	const Skin& skin = ctx_.skin;
	if (ui_->IsWindowFocused()) { t.focusedNow = true; }
	if (!ctx_.scene.Is(SceneId::Playing) || cd.BarlineDatas.empty()) {
		ui_->TextDisabled(lang.Tr("譜面を読み込んでいません"));
		ui_->End();
		return;
	}
	DrawTransformToolbar();
	DrawTransformOptions();

	TransformCanvas c;
	const Vec2 avail = ui_->Avail();
	const float width = (std::max)(avail.x, 1.0f), height = (std::max)(avail.y, 1.0f);
	c.p0 = ui_->CursorPos();
	c.p1 = Vec2(c.p0.x + width, c.p0.y + height);
	c.unit = ctx_.field.ChartScale();
	c.screenW = skin.ScreenX / c.unit;
	c.screenH = skin.ScreenY / c.unit;
	c.originX = ctx_.field.OriginX() / c.unit;
	c.originY = ctx_.field.OriginY() / c.unit;
	c.left = c.screenW / 2 - ctx_.config.DrawRangeWidth;
	c.right = c.screenW / 2 + ctx_.config.DrawRangeWidth;
	c.top = c.screenH / 2 - ctx_.config.DrawRangeHeight;
	c.bottom = c.screenH / 2 + ctx_.config.DrawRangeHeight;
	c.noteRadius = skin.Lane.height * 0.27 / c.unit;
	c.tmg = cd.IsTmg();
	c.scrollUsed = cd.ScrollType != SCROLLType::BMScroll;
	const double fit = (std::min)(width / c.screenW, height / c.screenH) * 0.94;
	if (t.zoom <= 0) {
		t.centerX = c.screenW / 2;
		t.centerY = c.screenH / 2;
	}
	c.scale = t.zoom > 0 ? t.zoom : fit;
	c.centerX = t.centerX;
	c.centerY = t.centerY;
	ui_->InvisibleButton("##transform", Vec2(width, height), gui::ButtonLeft | gui::ButtonRight | gui::ButtonMiddle);
	const bool hovered = ui_->IsItemHovered(), active = ui_->IsItemActive(), activated = ui_->IsItemActivated(), released = ui_->IsItemDeactivated();
	c.mouse = ui_->Io().mouse;
	c.draw = &ui_->Draw();
	c.draw->Fill(c.p0, c.p1, Rgba(12, 12, 14));
	c.draw->PushClip(c.p0, c.p1);

	// ---- ゲームが描いた結果を映す (ノーツを描く範囲の中だけ) ----
	notesLayer_.wanted = true;
	const Texture screen = s.gameScreen ? Texture::Screen() : Texture();
	const bool gameScreen = screen.IsValid();
	c.draw->Fill(c.ToPanel(c.left, c.top), c.ToPanel(c.right, c.bottom), Rgba(22, 22, 24));
	if (gameScreen) { c.draw->Picture(screen, c.ToPanel(0, 0), c.ToPanel(c.screenW, c.screenH)); }
	else {
		// (ノーツだけのとき: 画面とレーンの範囲を薄く)
		c.draw->Fill(c.ToPanel(0, 0), c.ToPanel(c.screenW, c.screenH), EditorDraw::Background);
		c.draw->Fill(c.FromScreen(skin.Lane.Left(), skin.Lane.Top()), c.FromScreen(skin.Lane.Right(), skin.Lane.Bottom()), Rgba(48, 48, 52));
	}
	if (notesLayer_.drawn && notesLayer_.target) {
		const double x0 = notesLayer_.x0 / c.unit, y0 = notesLayer_.y0 / c.unit;
		const Vec2 from = c.ToPanel(x0, y0), to = c.ToPanel(x0 + notesLayer_.target.Width() / c.unit, y0 + notesLayer_.target.Height() / c.unit);
		// (ゲームの座標の四角 [left, right] × [top, bottom] の分だけを描く)
		auto part = [&](double left, double top, double right, double bottom) {
			c.draw->PushClip(c.ToPanel(left, top), c.ToPanel(right, bottom));
			c.draw->Picture(notesLayer_.target, from, to);
			c.draw->PopClip();
		};
		if (gameScreen) {
			// (ゲームの画面には、画面の中のノーツがもう描いてあるので、画面の外の分だけ)
			part(c.left, c.top, c.right, 0);
			part(c.left, c.screenH, c.right, c.bottom);
			part(c.left, 0, 0, c.screenH);
			part(c.screenW, 0, c.right, c.screenH);
		}
		else { part(c.left, c.top, c.right, c.bottom); }
	}

	// ---- 最後に選んだ音符の様子 ----
	if (const TransformEntry* primary = PrimaryEntry(); primary != nullptr && EditedTransform() != nullptr) {
		c.value = *EditedTransform();
		c.type = primary->type;
		const int live = primary->live >= 0 ? primary->live : primary->note;
		const ChartData& chart = primary->live >= 0 ? cd : TransformBase();
		chart.ForEachNoteList([&](const auto& notes) {
			if (live < 0 || live >= (int)notes.size()) { return; }
			// (GRADATION の区間の中の音符は、キーで変わる値は今の時刻の値)
			if (ActiveGradation() == nullptr) {
				NoteTransform now;
				if constexpr (std::is_same_v<std::decay_t<decltype(notes.front())>, TMGNoteData>) {
					const TMGNoteParams params = primary->live >= 0 ? ctx_.timeline.ParamsOf(live) : TMGNoteParams(notes[(size_t)live]);
					now = NoteTransform::Of(notes, (size_t)live, chart, &params);
				}
				else { now = NoteTransform::Of(notes, (size_t)live, chart); }
				for (int g = 0; g < NoteTransform::GroupCount; ++g) {
					if (primary->locked[(size_t)g]) { c.value.Copy((Group)g, now); }
				}
			}
			const auto [px, py] = OffsetsWith(ctx_.field, cd, notes[(size_t)live], primary->live >= 0 ? ctx_.timeline.MotionOf(live) : NoteMotion(), c.value);
			c.travel = TransformTravel(*primary, c.value);
			c.hitX = c.originX + (c.tmg ? c.value.hitX : 0);
			c.hitY = c.originY + (c.tmg ? c.value.hitY : 0);
			c.x = c.originX + px;
			c.y = c.originY + py;
			c.speed = SpeedOf(ctx_.field, cd, notes[(size_t)live]);
			c.theta = std::atan2(c.value.scrollY, c.value.scrollX) + c.value.angle * std::numbers::pi / 180;
			if (cd.Environment == GameEnvironment::TJAPlayer) { c.theta = 0; }
			c.hasPrimary = std::isfinite(c.x) && std::isfinite(c.y);
		});
		for (const NoteSprite& sprite : notesLayer_.sprites) { c.drawn = c.drawn || sprite.index == primary->live; }
	}
	// 座標の刻みの原点 (判定枠から)
	switch (s.grid) {
	case 1: c.gridX = -c.originX; c.gridY = -c.originY; break;
	case 2: c.gridX = c.screenW / 2 - c.originX; c.gridY = c.screenH / 2 - c.originY; break;
	case 3: std::tie(c.gridX, c.gridY) = TransformPivotPoint(); break;
	default: break;
	}

	// ---- 目安 ----
	if (s.positionSnap > 0 && (s.tool == TransformTool::Move || (s.tool == TransformTool::Scroll && s.scrollByPosition) || t.drag == TransformDrag::Pivot)) {
		double spacing = s.positionSnap;
		while (spacing * c.scale < 12) { spacing *= 2; }
		const auto [gl, gt] = c.ToGame(c.p0);
		const auto [gr, gb] = c.ToGame(c.p1);
		const double gx = c.originX + c.gridX, gy = c.originY + c.gridY;
		for (double x = gx + std::ceil((gl - gx) / spacing) * spacing; x <= gr; x += spacing) { c.draw->Line(c.ToPanel(x, gt), c.ToPanel(x, gb), Rgba(255, 255, 255, 12)); }
		for (double y = gy + std::ceil((gt - gy) / spacing) * spacing; y <= gb; y += spacing) { c.draw->Line(c.ToPanel(gl, y), c.ToPanel(gr, y), Rgba(255, 255, 255, 12)); }
	}
	c.draw->Frame(c.ToPanel(c.left, c.top), c.ToPanel(c.right, c.bottom), Rgba(255, 255, 255, 40));
	c.draw->Frame(c.ToPanel(0, 0), c.ToPanel(c.screenW, c.screenH), Rgba(255, 255, 255, 90));
	if (!gameScreen) { c.draw->Circle(c.ToPanel(c.originX, c.originY), (float)(c.noteRadius * c.scale), Rgba(255, 255, 255, 120), 1.5f); }

	// ---- 選んでいるものの輪・道具の取っ手 ----
	DrawTransformHandles(c);
	if (t.drag == TransformDrag::Box) { c.draw->Frame(Vec2(t.pressX, t.pressY), c.mouse, kSecondary); }

	// ---- 知らせ ----
	float lineY = c.p0.y + 6;
	auto line = [&](ColorA color, const std::string& text) {
		c.draw->Text(Vec2(c.p0.x + 8, lineY + 1), Rgba(0, 0, 0, 220), text);
		c.draw->Text(Vec2(c.p0.x + 7, lineY), color, text);
		lineY += ui_->LineHeight() + 2;
	};
	if (t.HasChanges()) {
		const TransformPreview& preview = t.preview;
		if (!cd.ChartCreateMode) { line(EditorDraw::DimTextColor, preview.active ? lang.Tr("● 変えた値のまま再生しています (まだ書いていません)") : lang.Tr("○ 変えた値は、まだ書いていません")); }
		else if (!TransformUsable()) {
			std::string reason;
			CanEditChart(reason);
			line(Rgba(255, 180, 100), reason);
		}
		else if (!s.livePreview) { line(EditorDraw::DimTextColor, lang.Tr("変えた値は、適用するまでゲームに映しません (プリファレンスの設定)")); }
		else if (preview.failedVersion == t.version) { line(Rgba(255, 120, 120), lang.Format("変えた値を読めません: {0}", preview.error)); }
		else if (preview.active && preview.version == t.version) { line(Rgba(120, 230, 150), lang.Tr("● 変えた値をゲームに映しています (まだ書いていません)")); }
		else { line(EditorDraw::DimTextColor, lang.Tr("○ 変えた値をゲームに映しています...")); }
		for (size_t i = 0; i < t.mismatches.size() && i < 4; ++i) { line(Rgba(255, 180, 100), lang.Format("※ 決めた値になりません: {0}", t.mismatches[i])); }
	}
	if (c.hasPrimary && ToolLocked(s.tool)) { line(Rgba(140, 170, 220), lang.Tr("この値は GRADATION で変わります (区間の始めの音符を選ぶと、キーの値を変えられます)")); }
	if (c.hasPrimary && s.tool == TransformTool::Scroll && s.scrollByPosition && c.scrollUsed && std::abs(c.travel) < MinScrollTravel) {
		line(Rgba(255, 210, 120), lang.Tr("判定の時刻に近いので、位置ではスクロールを決められません (時刻を送るか、「向きと速さで決める」に)"));
	}
	if (c.hasPrimary && !c.drawn) { line(Rgba(255, 210, 120), lang.Tr("選んだ音符は、この時刻には出ていません (見える区間の外か、描く範囲の外)")); }
	if (t.picks.empty()) { line(EditorDraw::DimTextColor, lang.Tr("音符か小節線をクリックして選ぶ・ドラッグで囲んで選ぶ。右クリックで近くの音符の一覧")); }
	c.draw->PopClip();

	HandleTransformMouse(c, hovered, active, activated, released);
	if (t.focused && !ui_->Io().wantText && !ui_->IsAnyPopupOpen()) { HandleTransformKeys(c); }

	// 動作確認用: 画面の上のマウス
	if (testCanvasAt_ < testCanvas_.size() && TransformUsable() && testCanvasDelay_-- <= 0) {
		const TestCanvasStep& step = testCanvas_[testCanvasAt_++];
		const Vec2 at = c.ToPanel(step.x, step.y);
		ui_->Test({ .mouse = at, .button = step.button, .mods = (step.ctrl ? gui::Ctrl : 0) | (step.shift ? gui::Shift : 0) | (step.alt ? gui::Alt : 0) });
		if (testCanvasAt_ == testCanvas_.size()) { testCanvasDump_ = 60; }
	}
	if (testCanvasDump_ > 0 && --testCanvasDump_ == 0) {
		DumpTransformTest();
		// (TMG_EDITOR_TEST_APPLY: その後に適用する。読み直さずに済んだかを標準エラーに出す)
		if (std::getenv("TMG_EDITOR_TEST_APPLY") != nullptr && ApplyTransform()) { std::fprintf(stderr, "TMG_EDITOR_TEST_APPLY: adopted=%d\n", reloadRequested_ ? 0 : 1); }
	}
	ui_->End();
}

double ChartEditor::TransformTravel(const TransformEntry& entry, const NoteTransform& value) const {
	const ChartData& cd = ctx_.session.chart;
	const int live = entry.live >= 0 ? entry.live : entry.note;
	const ChartData& chart = entry.live >= 0 ? cd : TransformBase();
	double travel = 0;
	chart.ForEachNoteList([&](const auto& notes) {
		if (live < 0 || live >= (int)notes.size()) { return; }
		// (スクロール 1 と 0 のときの差)
		const NoteMotion motion = entry.live >= 0 ? ctx_.timeline.MotionOf(live) : NoteMotion();
		NoteTransform unit = value;
		unit.scrollX = 1;
		unit.scrollY = 0;
		const double one = OffsetsWith(ctx_.field, cd, notes[(size_t)live], motion, unit).first;
		unit.scrollX = 0;
		travel = one - OffsetsWith(ctx_.field, cd, notes[(size_t)live], motion, unit).first;
	});
	return std::isfinite(travel) ? travel : 0;
}

// ------------------------------------------------------------
// 取っ手
// ------------------------------------------------------------

void ChartEditor::DrawTransformHandles(TransformCanvas& c) {
	TransformState& t = transform_;
	const TransformSettings& s = t.settings;
	const Localization& lang = ctx_.lang;
	gui::DrawList* draw = c.draw;

	// 選んでいるもの: ゲームが描いた位置に輪 (小節線は線)
	std::unordered_map<int, bool> picked; // live → 最後に選んだものか
	for (TransformEntry* entry : PickedEntries()) {
		if (entry->live >= 0) { picked.emplace(entry->live, entry == PrimaryEntry()); }
	}
	for (const NoteSprite& sprite : notesLayer_.sprites) {
		const bool hover = sprite.index == t.hoverLive;
		const auto it = picked.find(sprite.index);
		if (it == picked.end() && !hover) { continue; }
		const ColorA color = hover ? Rgba(255, 255, 255) : it->second ? kPrimary : kSecondary;
		const float thickness = it != picked.end() && it->second ? 2.5f : 2.0f;
		const Vec2 at = c.FromScreen(notesLayer_.originX + sprite.x, notesLayer_.originY + sprite.y);
		if (sprite.IsNote()) {
			if (EditorDraw::IsRollStart(sprite.type) && (sprite.type == '5' || sprite.type == '6')) {
				draw->Line(c.FromScreen(notesLayer_.originX + sprite.rollStartX, notesLayer_.originY + sprite.rollStartY), c.FromScreen(notesLayer_.originX + sprite.rollEndX, notesLayer_.originY + sprite.rollEndY), Faded(color, 160), 1.5f);
			}
			draw->Circle(at, c.RadiusOf(sprite.type, sprite.size) + 3, color, thickness);
		}
		else if (sprite.barline) {
			const Vec2 bar = c.FromScreen(notesLayer_.originX + sprite.barlineX, notesLayer_.originY + sprite.barlineY);
			const double half = sprite.barlineHalfLength / c.unit * c.scale;
			const Vec2 d((float)(-std::sin(sprite.barlineTheta) * half), (float)(std::cos(sprite.barlineTheta) * half));
			draw->Line(Vec2(bar.x - d.x, bar.y - d.y), Vec2(bar.x + d.x, bar.y + d.y), color, thickness);
			draw->Circle(bar, 6, color, thickness);
		}
	}
	t.hoverLive = -1; // (一覧のパネルが描くときに決め直す)
	if (!c.hasPrimary) { return; }

	const Vec2 at = c.ToPanel(c.x, c.y), hit = c.ToPanel(c.hitX, c.hitY);
	const float radius = c.RadiusOf(c.type, c.value.size);
	auto lit = [&](std::initializer_list<TransformDrag> drags, ColorA color) { return std::find(drags.begin(), drags.end(), t.drag) != drags.end() ? Rgba(255, 255, 255) : color; };
	auto label = [&](Vec2 where, ColorA color, const std::string& text) {
		draw->Text(Vec2(where.x + 1, where.y + 1), Rgba(0, 0, 0, 220), text);
		draw->Text(where, color, text);
	};
	// 出ていない音符: 動かしている値での位置に、薄い輪
	if (!c.drawn) { draw->Circle(at, radius + 3, Faded(kPrimary, 110), 1.5f); }
	// 判定の位置と、そこまでの道
	if (Distance(at, hit) > 3) { draw->Line(hit, at, Rgba(255, 255, 255, 60), 1); }
	draw->Frame(Vec2(hit.x - 4, hit.y - 4), Vec2(hit.x + 4, hit.y + 4), Rgba(255, 255, 255, 150));
	// 動かしているキーのほかのキー (GRADATION): 判定の位置を、番号を付けて結ぶ
	if (const GradationEdit* grad = ActiveGradation(); grad != nullptr && grad->keys.size() > 1) {
		Vec2 previous{};
		for (size_t k = 0; k < grad->keys.size(); ++k) {
			const NoteTransform& key = grad->keys[k];
			const Vec2 p = c.ToPanel(c.originX + key.hitX, c.originY + key.hitY);
			if (k > 0 && Distance(previous, p) > 1) { draw->Line(previous, p, Faded(kSecondary, 90)); }
			if ((int)k == t.editKey || Distance(p, hit) > 2) { label(Vec2(p.x - 14, p.y - 16 - (float)k * 2), (int)k == t.editKey ? kHandleColor : Faded(kSecondary, 200), std::to_string(k + 1)); }
			previous = p;
		}
	}
	// 起点
	if (s.pivot != TransformPivot::Each && (s.tool == TransformTool::Rotate || s.tool == TransformTool::Scale || s.pivot == TransformPivot::Custom)) {
		const auto [px, py] = TransformPivotPoint();
		const Vec2 p = c.ToPanel(c.originX + px, c.originY + py);
		const ColorA color = lit({ TransformDrag::Pivot }, kPivotColor);
		draw->Circle(p, 7, color, 1.5f);
		draw->Line(Vec2(p.x - 11, p.y), Vec2(p.x + 11, p.y), color);
		draw->Line(Vec2(p.x, p.y - 11), Vec2(p.x, p.y + 11), color);
	}

	// 選んだ音符の真ん中 (2 つ以上選んでいるとき): つまんで、まとめて動かす
	double centerX = 0, centerY = 0;
	if (s.tool == TransformTool::Move && c.tmg && PickedCenter(c, centerX, centerY)) {
		const Vec2 p = c.ToPanel(centerX, centerY);
		const ColorA color = lit({ TransformDrag::MoveGroup }, kGroupColor);
		draw->Disc(p, kHandle + 2, Faded(color, 90));
		draw->Circle(p, kHandle + 2, color, 2);
		for (const Vec2 d : { Vec2(1, 0), Vec2(-1, 0), Vec2(0, 1), Vec2(0, -1) }) {
			const Vec2 tip(p.x + d.x * 17, p.y + d.y * 17), base(p.x + d.x * 11, p.y + d.y * 11);
			draw->FillTriangle(tip, Vec2(base.x - d.y * 4, base.y - d.x * 4), Vec2(base.x + d.y * 4, base.y + d.x * 4), color);
		}
		if (Distance(c.mouse, p) <= kHandleReach && t.drag == TransformDrag::None) {
			ui_->SetTooltip(lang.Tr("選んだ音符の真ん中。つまむと、まとめて動かす (Shift で横か縦だけ・Ctrl で刻みに合わせない)"));
		}
	}

	// 横・縦の矢印と、真ん中の四角 (動かす・位置で決める)
	auto arrows = [&](TransformDrag horizontal, TransformDrag vertical, TransformDrag free) {
		const ColorA x = lit({ horizontal }, kAxisX), y = lit({ vertical }, kAxisY), center = lit({ free }, kHandleColor);
		draw->Line(at, Vec2(at.x + kArrow, at.y), x, 3);
		draw->FillTriangle(Vec2(at.x + kArrow + 10, at.y), Vec2(at.x + kArrow - 2, at.y - 6), Vec2(at.x + kArrow - 2, at.y + 6), x);
		draw->Line(at, Vec2(at.x, at.y - kArrow), y, 3);
		draw->FillTriangle(Vec2(at.x, at.y - kArrow - 10), Vec2(at.x - 6, at.y - kArrow + 2), Vec2(at.x + 6, at.y - kArrow + 2), y);
		draw->Fill(Vec2(at.x - kHandle, at.y - kHandle), Vec2(at.x + kHandle, at.y + kHandle), center);
		draw->Frame(Vec2(at.x - kHandle, at.y - kHandle), Vec2(at.x + kHandle, at.y + kHandle), Rgba(0, 0, 0, 160));
	};
	switch (s.tool) {
	case TransformTool::Move: {
		if (!c.tmg) { break; }
		arrows(TransformDrag::MoveX, TransformDrag::MoveY, TransformDrag::MoveFree);
		label(Vec2(hit.x + 7, hit.y + 12), Rgba(220, 220, 220, 220), lang.Format("判定の位置 ({0}, {1})", EditorUi::Short(c.value.hitX), EditorUi::Short(c.value.hitY)));
		break;
	}
	case TransformTool::Scroll: {
		if (!c.scrollUsed) { break; }
		const double lead = s.leadSec * c.speed;
		const Vec2 tip = c.ToPanel(c.hitX + lead * c.value.scrollX, c.hitY + lead * c.value.scrollY);
		const double speed = std::hypot(c.value.scrollX, c.value.scrollY);
		const std::string shape = s.polar && c.tmg ? lang.Format("半径 {0}・角度 {1} / {2}", EditorUi::Short(speed), EditorUi::Short(TransformFormat(0).PolarTheta(c.value)), EditorUi::Short(s.polarDiv))
			: EditorUi::Short(c.value.scrollX) + (c.value.scrollY > 0 ? " - " : " + ") + EditorUi::Short(std::abs(c.value.scrollY)) + "i";
		if (s.scrollByPosition) {
			// 位置で決める: 判定の位置から今の位置への道と、今の位置の矢印
			draw->Line(hit, at, Faded(kHandleColor, 150), 2);
			if (std::abs(c.travel) < MinScrollTravel) { break; }
			arrows(TransformDrag::ScrollX, TransformDrag::ScrollY, TransformDrag::ScrollBody);
			label(Vec2(at.x + 12, at.y + 10), kHandleColor, lang.Format("この時刻の位置 ({0}, {1})", EditorUi::Short(c.x - c.originX), EditorUi::Short(c.y - c.originY)));
			label(Vec2(at.x + 12, at.y + 12 + ui_->LineHeight()), Faded(kHandleColor, 200), shape);
			break;
		}
		if (s.polar && c.tmg) {
			// 極座標の目安: 判定の位置から、分割数の向きの線と、矢印の先を通る円
			const double div = s.polarDiv > 0 ? s.polarDiv : 360;
			const int every = (int)std::ceil(div / kMaxSpokes);
			const double ring = Distance(hit, tip);
			const float reach = (float)(std::max)(ring * 1.2, 60.0);
			for (int i = 0; i * every < div; ++i) {
				const double angle = 2 * std::numbers::pi / div * (i * every);
				draw->Line(hit, Vec2(hit.x + reach * (float)std::cos(angle), hit.y - reach * (float)std::sin(angle)), Faded(kHandleColor, 28));
			}
			draw->Circle(hit, (float)ring, Faded(kHandleColor, 60));
		}
		draw->Line(hit, tip, Faded(kHandleColor, 200), 2);
		// 進む向き: 矢印の先から判定の位置へ、点が流れる
		for (int i = 0; i < 3; ++i) {
			const double phase = std::fmod(ui_->Time() * 0.6 + i / 3.0, 1.0);
			const Vec2 p(tip.x + (hit.x - tip.x) * (float)phase, tip.y + (hit.y - tip.y) * (float)phase);
			draw->Disc(p, 2.5f, Faded(kHandleColor, (int)(220 * std::sin(phase * std::numbers::pi))));
		}
		draw->Disc(tip, kHandle + 1, lit({ TransformDrag::ScrollTip }, kHandleColor));
		draw->Circle(tip, kHandle + 1, Rgba(0, 0, 0, 160));
		label(Vec2(tip.x + 10, tip.y - 28), kHandleColor, lang.Format("{0} 秒前", EditorUi::Short(s.leadSec)) + "  " + shape);
		if (std::abs(c.travel) >= MinScrollTravel) { draw->Circle(at, radius + 7, lit({ TransformDrag::ScrollBody }, Faded(kHandleColor, 180)), 1.5f); }
		break;
	}
	case TransformTool::Rotate: {
		const float ring = (std::max)(radius + 16, 44.0f);
		const ColorA color = lit({ TransformDrag::RotateRing }, kHandleColor);
		draw->Circle(at, ring, color, 3);
		const Vec2 knob(at.x + ring * (float)std::cos(c.theta), at.y + ring * (float)std::sin(c.theta));
		draw->Line(at, knob, Faded(color, 140));
		draw->Disc(knob, kHandle, color);
		label(Vec2(at.x + ring + 6, at.y - ring), color, lang.Format("{0} 度", EditorUi::Short(c.value.angle)));
		break;
	}
	case TransformTool::Scale: {
		const ColorA color = lit({ TransformDrag::ScaleCorner }, kHandleColor);
		const float half = (std::max)(radius + 4, 22.0f);
		draw->Frame(Vec2(at.x - half, at.y - half), Vec2(at.x + half, at.y + half), Faded(color, 160));
		for (const Vec2 corner : { Vec2(-half, -half), Vec2(half, -half), Vec2(-half, half), Vec2(half, half) }) {
			draw->Fill(Vec2(at.x + corner.x - kHandle + 1, at.y + corner.y - kHandle + 1), Vec2(at.x + corner.x + kHandle - 1, at.y + corner.y + kHandle - 1), color);
		}
		std::string text = "x" + EditorUi::Short(c.value.size);
		const TransformEntry* primary = PrimaryEntry();
		if (c.tmg && primary != nullptr && primary->barline) {
			// 小節線: 端 (長さ) と横 (太さ)
			const double nx = std::cos(c.theta), ny = std::sin(c.theta);
			const double length = c.value.barlineH / 2 * c.value.size * c.scale, thick = c.value.barlineW / 2 * c.value.size * c.scale;
			const ColorA bar = lit({ TransformDrag::BarLength, TransformDrag::BarWidth }, kAxisY);
			for (int sign : { -1, 1 }) {
				const Vec2 end((float)(at.x - ny * length * sign), (float)(at.y + nx * length * sign));
				const Vec2 side((float)(at.x + nx * (thick + 10) * sign), (float)(at.y + ny * (thick + 10) * sign));
				draw->Disc(end, kHandle, bar);
				draw->Fill(Vec2(side.x - 4, side.y - 4), Vec2(side.x + 4, side.y + 4), bar);
			}
			text += "  " + lang.Format("太さ {0}・長さ {1}", EditorUi::Short(c.value.barlineW), EditorUi::Short(c.value.barlineH));
		}
		label(Vec2(at.x + half + 6, at.y - half), color, text);
		break;
	}
	case TransformTool::Color: {
		// 色と不透明度の窓 (音符の右上)
		if (!c.tmg) { break; }
		const float wide = ui_->FontSize() * 15;
		const float px = std::clamp(at.x + radius + 24, c.p0.x + 4, (std::max)(c.p0.x + 4, c.p1.x - wide - 12));
		const float py = std::clamp(at.y - wide - 40, c.p0.y + 4, (std::max)(c.p0.y + 4, c.p1.y - wide - 90));
		ui_->NextWindowPos(Vec2(px, py));
		const int flags = gui::WindowNoDecoration | gui::WindowAutoSize | gui::WindowNoSave | gui::WindowNoFocusOnAppear | gui::WindowNoMove;
		if (ui_->Begin("##colorTool", nullptr, flags)) {
			if (ui_->IsWindowFocused()) { t.focusedNow = true; }
			float color[4] = { (float)(c.value.colorR / 255), (float)(c.value.colorG / 255), (float)(c.value.colorB / 255), (float)(c.value.alpha / 255) };
			ui_->NextItemWidth(wide);
			if (ui_->ColorPicker("##color", color) && !ToolLocked(s.tool)) {
				constexpr double NoteTransform::* fields[] = { &NoteTransform::colorR, &NoteTransform::colorG, &NoteTransform::colorB, &NoteTransform::alpha };
				const double before[] = { c.value.colorR, c.value.colorG, c.value.colorB, c.value.alpha };
				const TransformDraft start = t.draft;
				for (int i = 0; i < 4; ++i) {
					const double value = std::clamp(std::round(color[i] * 255.0), 0.0, i == 3 ? 255.0 : 511.0);
					if (value != before[i]) { ApplyTransformField(TransformField::Of(fields[i]), value, s.combine, start); }
				}
			}
			ui_->PushWrap(wide);
			ui_->TextDisabled(lang.Tr("255 で元の色。小さいとその色を引き、大きいとその色を足す (511 まで)"));
			ui_->PopWrap();
		}
		ui_->End();
		break;
	}
	default:
		break;
	}
	// 判定枠を動かす先 (#JPOSSCROLL。今の判定枠から)
	if (c.value.jpos && ActiveGradation() == nullptr) {
		const Vec2 from = c.ToPanel(c.originX, c.originY);
		const Vec2 to = c.value.jposDefault ? from : c.ToPanel(c.originX + c.value.jposX, c.originY + c.value.jposY);
		if (!c.value.jposDefault) {
			draw->Line(from, to, Faded(kJposColor, 160), 2);
			draw->Circle(to, (float)(c.noteRadius * c.scale), Faded(kJposColor, 140), 1.5f);
			draw->Quad(Vec2(to.x, to.y - 7), Vec2(to.x + 7, to.y), Vec2(to.x, to.y + 7), Vec2(to.x - 7, to.y), lit({ TransformDrag::Jpos }, kJposColor), 2);
		}
		label(Vec2(to.x + 9, to.y + 4), kJposColor, c.value.jposDefault ? lang.Tr("判定枠を元の位置へ") : lang.Format("判定枠を動かす ({0} 秒)", EditorUi::Short(c.value.jposSec)));
	}
}

// ------------------------------------------------------------
// マウス
// ------------------------------------------------------------

// 取っ手をつまみ始める (つまめたら true)
void ChartEditor::MovePickedBy(double dx, double dy, const TransformDraft& start) {
	const NoteTransform* edited = EditedTransform();
	if (edited == nullptr) { return; }
	const NoteTransform from = *edited; // (最後に選んだ音符の、動かす前の値。足すので、ほかの音符も同じだけ動く)
	if (dx != 0) { ApplyTransformField(TransformField::Of(&NoteTransform::hitX), from.hitX + dx, TransformCombine::Add, start); }
	if (dy != 0) { ApplyTransformField(TransformField::Of(&NoteTransform::hitY), from.hitY + dy, TransformCombine::Add, start); }
	TouchTransform();
}

bool ChartEditor::PickedCenter(const TransformCanvas& c, double& x, double& y) {
	const TransformState& t = transform_;
	if (t.picks.size() < 2 || ActiveGradation() != nullptr) { return false; }
	const ChartData& cd = ctx_.session.chart;
	double sumX = 0, sumY = 0;
	int count = 0;
	cd.ForEachNoteList([&](const auto& notes) {
		for (const TransformKey& key : t.picks) {
			const auto it = t.draft.entries.find(key);
			if (it == t.draft.entries.end() || it->second.live < 0 || it->second.live >= (int)notes.size()) { continue; }
			const auto [px, py] = LiveOffsets(ctx_.field, cd, ctx_.timeline, it->second.live);
			if (!std::isfinite(px) || !std::isfinite(py)) { continue; }
			sumX += px;
			sumY += py;
			++count;
		}
	});
	if (count < 2) { return false; }
	x = c.originX + sumX / count;
	y = c.originY + sumY / count;
	return true;
}

bool ChartEditor::BeginTransformDrag(TransformCanvas& c) {
	TransformState& t = transform_;
	const TransformSettings& s = t.settings;
	if (!c.hasPrimary || !TransformUsable()) { return false; }
	const bool locked = ToolLocked(s.tool);
	const Vec2 m = c.mouse, at = c.ToPanel(c.x, c.y);
	const float radius = c.RadiusOf(c.type, c.value.size);
	const auto [gx, gy] = c.ToGame(m);
	auto begin = [&](TransformDrag drag, double value = 0) {
		t.drag = drag;
		t.dragStart = t.draft;
		t.dragX = gx;
		t.dragY = gy;
		t.dragValue = value;
		return true;
	};
	// 起点
	if (s.pivot == TransformPivot::Custom) {
		const Vec2 p = c.ToPanel(c.originX + s.pivotX, c.originY + s.pivotY);
		if (Distance(m, p) <= kHandleReach) { return begin(TransformDrag::Pivot); }
	}
	if (c.value.jpos && !c.value.jposDefault && ActiveGradation() == nullptr) {
		if (Distance(m, c.ToPanel(c.originX + c.value.jposX, c.originY + c.value.jposY)) <= kHandleReach) { return begin(TransformDrag::Jpos); }
	}
	if (locked) { return false; }
	// 選んだ音符の真ん中 (まとめて動かす)
	if (double centerX = 0, centerY = 0; s.tool == TransformTool::Move && c.tmg && PickedCenter(c, centerX, centerY) && Distance(m, c.ToPanel(centerX, centerY)) <= kHandleReach) {
		return begin(TransformDrag::MoveGroup);
	}
	// 横・縦の矢印・真ん中の四角・音符そのもの
	auto arrows = [&](TransformDrag horizontal, TransformDrag vertical, TransformDrag free) {
		if (Distance(m, at) <= kHandleReach) { return begin(free); }
		if (DistanceToSegment(m, at, Vec2(at.x + kArrow + 10, at.y)) <= kHandleReach - 2) { return begin(horizontal); }
		if (DistanceToSegment(m, at, Vec2(at.x, at.y - kArrow - 10)) <= kHandleReach - 2) { return begin(vertical); }
		return Distance(m, at) <= radius + kPickSlack && begin(free);
	};
	switch (s.tool) {
	case TransformTool::Move:
		return c.tmg && arrows(TransformDrag::MoveX, TransformDrag::MoveY, TransformDrag::MoveFree);
	case TransformTool::Scroll: {
		if (!c.scrollUsed) { return false; }
		if (s.scrollByPosition) { return std::abs(c.travel) >= MinScrollTravel && arrows(TransformDrag::ScrollX, TransformDrag::ScrollY, TransformDrag::ScrollBody); }
		const double lead = s.leadSec * c.speed;
		if (Distance(m, c.ToPanel(c.hitX + lead * c.value.scrollX, c.hitY + lead * c.value.scrollY)) <= kHandleReach) { return begin(TransformDrag::ScrollTip); }
		if (Distance(m, at) <= radius + 10 && std::abs(c.travel) >= MinScrollTravel) { return begin(TransformDrag::ScrollBody); }
		return false;
	}
	case TransformTool::Rotate: {
		const float ring = (std::max)(radius + 16, 44.0f);
		const float distance = Distance(m, at);
		if (c.tmg && std::abs(distance - ring) <= kHandleReach) { return begin(TransformDrag::RotateRing, std::atan2(m.y - at.y, m.x - at.x)); }
		return false;
	}
	case TransformTool::Scale: {
		if (!c.tmg) { return false; }
		const TransformEntry* primary = PrimaryEntry();
		if (primary != nullptr && primary->barline) {
			const double nx = std::cos(c.theta), ny = std::sin(c.theta);
			const double length = c.value.barlineH / 2 * c.value.size * c.scale, thick = c.value.barlineW / 2 * c.value.size * c.scale;
			for (int sign : { -1, 1 }) {
				if (Distance(m, Vec2((float)(at.x - ny * length * sign), (float)(at.y + nx * length * sign))) <= kHandleReach) { return begin(TransformDrag::BarLength); }
				if (Distance(m, Vec2((float)(at.x + nx * (thick + 10) * sign), (float)(at.y + ny * (thick + 10) * sign))) <= kHandleReach) { return begin(TransformDrag::BarWidth, thick / c.scale); }
			}
		}
		const float half = (std::max)(radius + 4, 22.0f);
		for (const Vec2 corner : { Vec2(-half, -half), Vec2(half, -half), Vec2(-half, half), Vec2(half, half) }) {
			if (Distance(m, Vec2(at.x + corner.x, at.y + corner.y)) <= kHandleReach) { return begin(TransformDrag::ScaleCorner, std::hypot(gx - c.x, gy - c.y)); }
		}
		return false;
	}
	default:
		return false;
	}
}

void ChartEditor::UpdateTransformDrag(TransformCanvas& c) {
	TransformState& t = transform_;
	const TransformSettings& s = t.settings;
	const gui::Io& io = ui_->Io();
	const bool free = io.ctrl; // (刻みに合わせない)
	const auto [gx, gy] = c.ToGame(c.mouse);
	if (t.drag == TransformDrag::Pivot) {
		t.settings.pivotX = Snapped(gx - c.originX, free ? 0 : s.positionSnap, s.grid == 3 ? 0 : c.gridX);
		t.settings.pivotY = Snapped(gy - c.originY, free ? 0 : s.positionSnap, s.grid == 3 ? 0 : c.gridY);
		ui_->MarkDirty();
		return;
	}
	// つまみ始めたときの値に戻してから、動かし直す (動かしている途中の値に足さない)
	t.draft.RestoreValues(t.dragStart);
	const NoteTransform* edited = EditedTransform();
	if (edited == nullptr) { return; }
	const NoteTransform start = *edited; // (最後に選んだ音符か、動かすキーの、つまみ始めたときの値)
	auto apply = [&](const TransformField& field, double value) { ApplyTransformField(field, value, s.combine, t.dragStart); };
	// 判定の位置を、起点のまわりに変える (f: 起点からの位置 → 新しい位置)
	auto movePositions = [&](auto&& f) {
		if (s.pivot == TransformPivot::Each || !c.tmg) { return; }
		const auto [px, py] = TransformPivotPoint();
		auto move = [&](NoteTransform& v) {
			const auto [nx, ny] = f(v.hitX - px, v.hitY - py);
			v.hitX = px + nx;
			v.hitY = py + ny;
		};
		if (ActiveGradation() != nullptr) { move(*EditedTransform()); }
		else {
			for (TransformEntry* entry : PickedEntries()) { move(entry->desired); }
		}
	};
	switch (t.drag) {
	case TransformDrag::MoveGroup: {
		// まとめて動かす: どの音符も同じだけ (値の変え方に関わらず、足す)。刻みは動かした量に
		double dx = gx - t.dragX, dy = gy - t.dragY;
		if (io.shift) { (std::abs(dx) >= std::abs(dy) ? dy : dx) = 0; }
		const double step = free ? 0 : s.positionSnap;
		MovePickedBy(Snapped(dx, step, 0), Snapped(dy, step, 0), t.dragStart);
		break;
	}
	case TransformDrag::MoveX: case TransformDrag::MoveY: case TransformDrag::MoveFree: {
		double dx = t.drag == TransformDrag::MoveY ? 0 : gx - t.dragX, dy = t.drag == TransformDrag::MoveX ? 0 : gy - t.dragY;
		if (t.drag == TransformDrag::MoveFree && io.shift) { (std::abs(dx) >= std::abs(dy) ? dy : dx) = 0; } // (Shift: 横か縦だけ)
		const double step = free ? 0 : s.positionSnap;
		const double ox = s.grid == 3 ? start.hitX : c.gridX, oy = s.grid == 3 ? start.hitY : c.gridY; // (起点が原点のときは、動かす前の位置から数える)
		if (dx != 0) { apply(TransformField::Of(&NoteTransform::hitX), Snapped(start.hitX + dx, step, ox)); }
		if (dy != 0) { apply(TransformField::Of(&NoteTransform::hitY), Snapped(start.hitY + dy, step, oy)); }
		TouchTransform();
		break;
	}
	case TransformDrag::ScrollX: case TransformDrag::ScrollY: case TransformDrag::ScrollBody: case TransformDrag::ScrollTip: {
		const double travel = t.drag == TransformDrag::ScrollTip ? s.leadSec * c.speed : c.travel;
		if (std::abs(travel) < MinScrollTravel) { break; }
		// つまんだところのずれを保って、その位置に来るスクロール
		double sx = start.scrollX + (gx - t.dragX) / travel, sy = start.scrollY + (gy - t.dragY) / travel;
		if (t.drag == TransformDrag::ScrollX) { sy = start.scrollY; }
		if (t.drag == TransformDrag::ScrollY) { sx = start.scrollX; }
		if (s.scrollByPosition && t.drag != TransformDrag::ScrollTip && !io.shift && !io.alt) {
			// この時刻の位置で決める (座標の刻みに合わせる)。いくつか選んでいるときも、それぞれの位置で
			const double step = free ? 0 : s.positionSnap;
			const double ox = s.grid == 3 ? start.hitX + travel * start.scrollX : c.gridX, oy = s.grid == 3 ? start.hitY + travel * start.scrollY : c.gridY;
			if (t.drag != TransformDrag::ScrollY) { apply(PositionField(false), Snapped(start.hitX + travel * sx, step, ox)); }
			if (t.drag != TransformDrag::ScrollX) { apply(PositionField(true), Snapped(start.hitY + travel * sy, step, oy)); }
			break;
		}
		const double radius = std::hypot(start.scrollX, start.scrollY);
		const double unit = s.polar && c.tmg ? 360 / (s.polarDiv > 0 ? s.polarDiv : 360) : s.angleSnap;
		if (io.shift) {
			// 向きを固定 (速さだけ)
			const double ux = radius > 0 ? start.scrollX / radius : 1, uy = radius > 0 ? start.scrollY / radius : 0;
			apply(TransformField::ScrollRadius(), Snapped(sx * ux + sy * uy, free ? 0 : s.polar && c.tmg ? s.radiusSnap : s.scrollSnap));
		}
		else if (io.alt) {
			// 速さを固定 (向きだけ)
			apply(TransformField::ScrollDirection(360), Snapped(std::atan2(-sy, sx) * 180 / std::numbers::pi, free ? 0 : unit));
		}
		else if (s.polar && c.tmg) {
			const double direction = Snapped(std::atan2(-sy, sx) * 180 / std::numbers::pi, free ? 0 : unit);
			const double length = Snapped(std::hypot(sx, sy), free ? 0 : s.radiusSnap);
			apply(TransformField::ScrollRadius(), length);
			apply(TransformField::ScrollDirection(360), direction);
		}
		else {
			const double step = free ? 0 : s.scrollSnap;
			apply(TransformField::Of(&NoteTransform::scrollX), Snapped(sx, step));
			apply(TransformField::Of(&NoteTransform::scrollY), Snapped(sy, step));
		}
		break;
	}
	case TransformDrag::RotateRing: {
		const Vec2 at = c.ToPanel(t.dragStartX, t.dragStartY);
		const double turned = std::remainder(std::atan2(c.mouse.y - at.y, c.mouse.x - at.x) - t.dragValue, 2 * std::numbers::pi) * 180 / std::numbers::pi;
		const double angle = Snapped(start.angle + turned, free ? 0 : s.angleSnap);
		const double delta = (angle - start.angle) * std::numbers::pi / 180;
		apply(TransformField::Of(&NoteTransform::angle), angle);
		if (s.rotatePosition) {
			movePositions([&](double x, double y) { return std::pair{ x * std::cos(delta) - y * std::sin(delta), x * std::sin(delta) + y * std::cos(delta) }; });
		}
		if (s.rotateScroll) {
			auto turn = [&](NoteTransform& v) {
				const double x = v.scrollX, y = v.scrollY;
				v.scrollX = x * std::cos(delta) - y * std::sin(delta);
				v.scrollY = x * std::sin(delta) + y * std::cos(delta);
			};
			if (ActiveGradation() != nullptr) { turn(*EditedTransform()); }
			else {
				for (TransformEntry* entry : PickedEntries()) { turn(entry->desired); }
			}
		}
		break;
	}
	case TransformDrag::ScaleCorner: {
		if (t.dragValue <= 0) { break; }
		const double ratio = std::hypot(gx - t.dragStartX, gy - t.dragStartY) / t.dragValue;
		const double size = (std::max)(Snapped(start.size * ratio, free ? 0 : s.sizeSnap), 0.0);
		apply(TransformField::Of(&NoteTransform::size), size);
		if (s.scalePosition && start.size != 0) { movePositions([&](double x, double y) { return std::pair{ x * size / start.size, y * size / start.size }; }); }
		break;
	}
	case TransformDrag::BarLength: case TransformDrag::BarWidth: {
		const double nx = std::cos(c.theta), ny = std::sin(c.theta), size = start.size != 0 ? std::abs(start.size) : 1;
		const double along = std::abs(-(gx - t.dragStartX) * ny + (gy - t.dragStartY) * nx), across = std::abs((gx - t.dragStartX) * nx + (gy - t.dragStartY) * ny);
		if (t.drag == TransformDrag::BarLength) { apply(TransformField::Of(&NoteTransform::barlineH), (std::max)(Snapped(along * 2 / size, free ? 0 : s.positionSnap), 0.0)); }
		else { apply(TransformField::Of(&NoteTransform::barlineW), (std::max)(Snapped((across - 10 / c.scale) * 2 / size, free ? 0 : 1), 0.0)); }
		break;
	}
	case TransformDrag::Jpos:
		apply(TransformField::Of(&NoteTransform::jposX), Snapped(gx - c.originX, free ? 0 : s.positionSnap));
		apply(TransformField::Of(&NoteTransform::jposY), Snapped(gy - c.originY, free ? 0 : s.positionSnap));
		break;
	default:
		break;
	}
}

void ChartEditor::HandleTransformMouse(TransformCanvas& c, bool hovered, bool active, bool activated, bool released) {
	TransformState& t = transform_;
	const gui::Io& io = ui_->Io();
	const Localization& lang = ctx_.lang;
	const bool usable = TransformUsable();
	// マウスの下の音符・小節線 (手前から。ゲームが描いたもの)
	auto under = [&](Vec2 m) {
		std::vector<int> found;
		for (auto it = notesLayer_.sprites.rbegin(); it != notesLayer_.sprites.rend(); ++it) {
			const NoteSprite& sprite = *it;
			const Vec2 at = c.FromScreen(notesLayer_.originX + sprite.x, notesLayer_.originY + sprite.y);
			bool hit = sprite.IsNote() && Distance(m, at) <= c.RadiusOf(sprite.type, sprite.size) + kPickSlack;
			if (!hit && (sprite.type == '5' || sprite.type == '6')) {
				hit = DistanceToSegment(m, c.FromScreen(notesLayer_.originX + sprite.rollStartX, notesLayer_.originY + sprite.rollStartY),
					c.FromScreen(notesLayer_.originX + sprite.rollEndX, notesLayer_.originY + sprite.rollEndY)) <= c.RadiusOf(sprite.type, sprite.size);
			}
			if (!hit && sprite.barline) {
				const Vec2 bar = c.FromScreen(notesLayer_.originX + sprite.barlineX, notesLayer_.originY + sprite.barlineY);
				const double half = sprite.barlineHalfLength / c.unit * c.scale;
				const Vec2 d((float)(-std::sin(sprite.barlineTheta) * half), (float)(std::cos(sprite.barlineTheta) * half));
				const float reach = (std::max)((float)(std::abs(sprite.barlineWidth) / c.unit / 2 * c.scale), 2.0f) + 4;
				hit = DistanceToSegment(m, Vec2(bar.x - d.x, bar.y - d.y), Vec2(bar.x + d.x, bar.y + d.y)) <= reach;
			}
			// (太鼓さん大次郎の再現では、同じノーツの小節線と音符が別々に描かれることがある)
			if (hit && std::find(found.begin(), found.end(), sprite.index) == found.end()) { found.push_back(sprite.index); }
		}
		return found;
	};
	auto refuse = [&] {
		std::string reason;
		CanEditChart(reason);
		SetStatus(reason.empty() ? lang.Tr("譜面を読み直しています") : reason, true);
	};

	if (activated && ui_->IsMouseClicked(gui::MouseLeft)) {
		t.drag = TransformDrag::None;
		t.pressX = c.mouse.x;
		t.pressY = c.mouse.y;
		t.pressed = true;
		const std::vector<int> here = under(c.mouse);
		t.pressNote = here.empty() ? -1 : here.front();
		// 取っ手 (Ctrl・Shift を押していれば、選ぶ)
		if (!io.ctrl && !io.shift && BeginTransformDrag(c)) { t.pressed = false; }
		if (t.drag != TransformDrag::None) {
			t.dragStartX = c.x;
			t.dragStartY = c.y;
		}
	}
	if (active && (ui_->IsMouseDragging(gui::MouseRight, kDragStart) || ui_->IsMouseDragging(gui::MouseMiddle, kDragStart))) {
		// 右・中ボタンのドラッグ: 送る
		if (t.zoom <= 0) { t.zoom = c.scale; }
		t.centerX -= io.mouseDelta.x / c.scale;
		t.centerY -= io.mouseDelta.y / c.scale;
	}
	if (active && t.pressed && ui_->IsMouseDown(gui::MouseLeft) && std::hypot(c.mouse.x - t.pressX, c.mouse.y - t.pressY) > kDragStart) {
		// 押したまま動かした: 音符の上なら (動かす・向きの道具)、選んでからつまむ。ほかは囲んで選ぶ
		t.pressed = false;
		const bool body = t.settings.tool == TransformTool::Move || t.settings.tool == TransformTool::Scroll;
		bool grabbed = false;
		if (body && t.pressNote >= 0 && usable && !io.ctrl && !io.shift && !(IsPickedLive(t.pressNote) && ToolLocked(t.settings.tool))) {
			if (!IsPickedLive(t.pressNote)) { PickTransformNote(t.pressNote, false); }
			else if (TransformEntry* primary = PrimaryEntry(); primary != nullptr && primary->live != t.pressNote) {
				// (選んでいるものをつまんだ: それを動かす音符にする)
				for (const auto& [key, entry] : t.draft.entries) {
					if (entry.live == t.pressNote && std::erase(t.picks, key) > 0) {
						t.picks.push_back(key);
						break;
					}
				}
			}
			t.grabPending = true; // (選び直した音符の位置は、次のフレームで分かる)
			grabbed = true;
		}
		if (!grabbed) { t.drag = TransformDrag::Box; }
	}
	else if (active && t.grabPending && c.hasPrimary) {
		t.grabPending = false;
		const bool move = t.settings.tool == TransformTool::Move;
		if (ToolLocked(t.settings.tool)) {}
		else if (move ? c.tmg : c.scrollUsed && std::abs(c.travel) >= MinScrollTravel) {
			t.drag = move ? TransformDrag::MoveFree : TransformDrag::ScrollBody;
			t.dragStart = t.draft;
			std::tie(t.dragX, t.dragY) = c.ToGame(Vec2(t.pressX, t.pressY));
			t.dragStartX = c.x;
			t.dragStartY = c.y;
		}
	}
	if (active && t.drag != TransformDrag::None && t.drag < TransformDrag::Delay && t.drag != TransformDrag::Box && ui_->IsMouseDragging(gui::MouseLeft, kDragStart)) { UpdateTransformDrag(c); }

	if (released && ui_->IsMouseReleased(gui::MouseLeft)) {
		t.grabPending = false;
		// 音符をつまんだが、動かさずに放した: クリック (重なっているものを順に選ぶ)
		const bool still = ui_->IsMouseStill(gui::MouseLeft);
		if (still && (t.drag == TransformDrag::MoveFree || t.drag == TransformDrag::ScrollBody)) { t.pressed = true; }
		if (t.drag == TransformDrag::Box) {
			// 囲んだ中の音符・小節線を選ぶ (Ctrl を押していれば足す)
			const Vec2 a((std::min)(t.pressX, c.mouse.x), (std::min)(t.pressY, c.mouse.y)), b((std::max)(t.pressX, c.mouse.x), (std::max)(t.pressY, c.mouse.y));
			std::vector<int> inside;
			for (const NoteSprite& sprite : notesLayer_.sprites) {
				const bool note = sprite.IsNote();
				const Vec2 at = c.FromScreen(notesLayer_.originX + (note ? sprite.x : sprite.barlineX), notesLayer_.originY + (note ? sprite.y : sprite.barlineY));
				if ((note || sprite.barline) && at.x >= a.x && at.x <= b.x && at.y >= a.y && at.y <= b.y) { inside.push_back(sprite.index); }
			}
			if (!usable) { refuse(); }
			else { PickTransformNotes(inside, io.ctrl); }
		}
		else if (t.pressed) {
			// クリック: マウスの下の、一番手前のものを選ぶ。重なっていれば、同じところをクリックするたびに次のもの
			const std::vector<int> here = under(c.mouse);
			int chosen = here.empty() ? -1 : here.front();
			const TransformEntry* primary = PrimaryEntry();
			const bool sameSpot = std::hypot(c.mouse.x - t.lastClickX, c.mouse.y - t.lastClickY) <= kSameSpot;
			if (sameSpot && here.size() > 1 && !io.ctrl && !io.shift && primary != nullptr) {
				const auto it = std::find(here.begin(), here.end(), primary->live);
				if (it != here.end()) { chosen = *(it + 1 == here.end() ? here.begin() : it + 1); }
			}
			t.lastClickX = c.mouse.x;
			t.lastClickY = c.mouse.y;
			if (chosen < 0) {
				if (!io.ctrl && !io.shift) { ClearTransformPicks(); }
			}
			else if (!usable) { refuse(); }
			else if (io.shift) { PickTransformRange(chosen); }
			else { PickTransformNote(chosen, io.ctrl); }
		}
		t.pressed = false;
		t.drag = TransformDrag::None;
	}
	// 右クリック (ほとんど動かさずに放した): そこの近くのノーツの一覧
	if (released && ui_->IsMouseReleased(gui::MouseRight) && ui_->IsMouseStill(gui::MouseRight)) {
		const auto [gx, gy] = c.ToGame(c.mouse);
		AskNearby(gx, gy);
		ui_->OpenPopup("##nearbyPopup");
	}
	// 近くのものを探した位置
	if (nearbyQuery_.answered) {
		const Vec2 at = c.ToPanel(nearbyQuery_.x, nearbyQuery_.y);
		c.draw->PushClip(c.p0, c.p1);
		c.draw->Circle(at, (float)(nearbyQuery_.radius * c.scale), Rgba(255, 255, 255, 60));
		c.draw->Line(Vec2(at.x - 5, at.y), Vec2(at.x + 5, at.y), Rgba(255, 255, 255, 120));
		c.draw->Line(Vec2(at.x, at.y - 5), Vec2(at.x, at.y + 5), Rgba(255, 255, 255, 120));
		c.draw->PopClip();
	}
	ui_->NextWindowLimits(Vec2(ui_->FontSize() * 22, 0), Vec2(ui_->FontSize() * 40, ui_->FontSize() * 26));
	if (ui_->BeginPopup("##nearbyPopup")) {
		if (ui_->MenuItem(EditorUi::Label(lang.Tr("ここを起点にする"), "pivotHere"))) {
			t.settings.pivot = TransformPivot::Custom;
			t.settings.pivotX = nearbyQuery_.x - c.originX;
			t.settings.pivotY = nearbyQuery_.y - c.originY;
			ui_->MarkDirty();
		}
		ui_->Separator();
		const int rows = (int)std::clamp(nearbyQuery_.items.size() + 2, (size_t)4, (size_t)14);
		DrawNearbyList(ui_->LineStep() * (float)rows);
		ui_->EndPopup();
	}
	// ホイール: 縦に送る (Shift で横)。Ctrl + ホイール: マウスの位置を中心に拡大・縮小
	if (hovered && !io.ctrl && (io.wheel != 0 || io.wheelX != 0)) {
		if (t.zoom <= 0) { t.zoom = c.scale; }
		const double step = 60 / c.scale;
		if (io.shift || io.wheelX != 0) { t.centerX -= (io.wheelX != 0 ? -io.wheelX : io.wheel) * step; }
		else { t.centerY -= io.wheel * step; }
	}
	if (hovered && io.ctrl && io.wheel != 0) {
		const auto [gx, gy] = c.ToGame(c.mouse);
		const double zoom = std::clamp(c.scale * std::pow(1.2, (double)io.wheel), 0.05, 20.0);
		t.zoom = zoom;
		t.centerX = gx - (c.mouse.x - (c.p0.x + c.p1.x) / 2) / zoom;
		t.centerY = gy - (c.mouse.y - (c.p0.y + c.p1.y) / 2) / zoom;
	}
	if (hovered && t.drag == TransformDrag::None && !active) {
		const auto [gx, gy] = c.ToGame(c.mouse);
		std::string text = lang.Format("判定枠から ({0}, {1}) px", EditorUi::Short(std::round(gx - c.originX)), EditorUi::Short(std::round(gy - c.originY)));
		const std::vector<int> here = under(c.mouse);
		for (size_t i = 0; i < here.size() && i < 8; ++i) { text += "\n" + DescribeLive(here[i]); }
		if (here.size() > 8) { text += "\n..."; }
		if (here.size() > 1) { text += "\n" + lang.Tr("(同じところをクリックするたびに次を選ぶ)"); }
		ui_->ItemTooltip(text);
	}
}

// ------------------------------------------------------------
// キー
// ------------------------------------------------------------

// 道具の値が、GRADATION で変わるもの (区間の中の音符を選んでいる) か
bool ChartEditor::ToolLocked(TransformTool tool) {
	switch (tool) {
	case TransformTool::Move: return GroupLocked(Group::Hit);
	case TransformTool::Scroll: return GroupLocked(Group::Scroll);
	case TransformTool::Rotate: return GroupLocked(Group::Angle);
	case TransformTool::Scale: return GroupLocked(Group::Size);
	case TransformTool::Color: return GroupLocked(Group::Color) || GroupLocked(Group::Alpha);
	default: return false;
	}
}

bool ChartEditor::HandleTransformShortcuts() {
	TransformState& t = transform_;
	// (変えた値の戻すものが無ければ、受けない: 譜面の文を戻す)
	if (!t.undo.empty() && keys_->Shortcut(*ui_, EditorKey::Undo)) {
		UndoTransform(false);
		return true;
	}
	if (!t.redo.empty() && keys_->Shortcut(*ui_, EditorKey::Redo)) {
		UndoTransform(true);
		return true;
	}
	return false;
}

void ChartEditor::HandleTransformKeys(const TransformCanvas& c) {
	TransformState& t = transform_;
	TransformSettings& s = t.settings;
	const gui::Io& io = ui_->Io();
	const EditorKeymap& keys = *keys_;
	for (int i = 0; i < (int)TransformTool::Count; ++i) {
		if (keys.Pressed(*ui_, (EditorKey)((int)EditorKey::ToolSelect + i))) {
			s.tool = (TransformTool)i;
			ui_->MarkDirty();
		}
	}
	for (int i = 0; i < (int)TransformCombine::Count; ++i) {
		if (keys.Pressed(*ui_, (EditorKey)((int)EditorKey::CombineSame + i))) {
			s.combine = (TransformCombine)i;
			ui_->MarkDirty();
		}
	}
	if (keys.Pressed(*ui_, EditorKey::GameScreen)) {
		s.gameScreen = !s.gameScreen;
		ui_->MarkDirty();
	}
	// コマ送り・判定の時刻へ
	if (keys.Pressed(*ui_, EditorKey::StepBack, true)) { StepFrames(-1); }
	if (keys.Pressed(*ui_, EditorKey::StepForward, true)) { StepFrames(1); }
	if (keys.Pressed(*ui_, EditorKey::StepBackMore, true)) { StepFrames(-10); }
	if (keys.Pressed(*ui_, EditorKey::StepForwardMore, true)) { StepFrames(10); }
	const TransformEntry* primary = PrimaryEntry();
	if (keys.Pressed(*ui_, EditorKey::FocusNote) && primary != nullptr) { ScrubTo(primary->liveTime - ctx_.session.chart.BlankTime); }
	if (keys.Pressed(*ui_, EditorKey::TransformCancel)) {
		if (t.drag != TransformDrag::None && t.drag < TransformDrag::Delay && t.drag != TransformDrag::Box) {
			// つまんでいる途中: 元の値に戻してやめる
			t.draft.RestoreValues(t.dragStart);
			TouchTransform();
			t.drag = TransformDrag::None;
			t.pressed = false;
		}
		else { ClearTransformPicks(); }
	}
	if (keys.Pressed(*ui_, EditorKey::TransformApply) && t.HasChanges()) {
		if (s.confirmDiff) { t.confirmOpen = true; }
		else { ApplyTransform(); }
	}
	if (keys.Pressed(*ui_, EditorKey::SelectAll) && TransformUsable()) {
		// 見えている音符・小節線を全部選ぶ
		std::vector<int> all;
		for (const NoteSprite& sprite : notesLayer_.sprites) {
			if (SpriteInRange(sprite)) { all.push_back(sprite.index); }
		}
		PickTransformNotes(all, false);
	}
	// 矢印: 道具の値を刻みずつ
	double dx = 0, dy = 0;
	bool fine = false; // (Shift を足して押した: 細かく)
	if (keys.Pressed(*ui_, EditorKey::NudgeLeft, true, &fine)) { dx -= 1; }
	if (keys.Pressed(*ui_, EditorKey::NudgeRight, true, &fine)) { dx += 1; }
	if (keys.Pressed(*ui_, EditorKey::NudgeUp, true, &fine)) { dy -= 1; }
	if (keys.Pressed(*ui_, EditorKey::NudgeDown, true, &fine)) { dy += 1; }
	const NoteTransform* edited = EditedTransform();
	if ((dx == 0 && dy == 0) || edited == nullptr || !TransformUsable() || ToolLocked(s.tool)) { return; }
	const NoteTransform start = *edited;
	const TransformDraft before = t.draft;
	auto nudge = [&](const TransformField& field, double value) { ApplyTransformField(field, value, s.combine, before); };
	const double step = [&] {
		const double value = s.tool == TransformTool::Scroll && !s.scrollByPosition ? s.scrollSnap : s.tool == TransformTool::Rotate ? s.angleSnap : s.tool == TransformTool::Scale ? s.sizeSnap : s.positionSnap;
		return (value > 0 ? value : 1) * (fine ? 0.1 : 1);
	}();
	switch (s.tool) {
	case TransformTool::Scroll:
		if (!c.scrollUsed) { break; }
		if (s.scrollByPosition) {
			if (std::abs(c.travel) < MinScrollTravel) { break; }
			if (dx != 0) { nudge(PositionField(false), start.hitX + c.travel * start.scrollX + dx * step); }
			if (dy != 0) { nudge(PositionField(true), start.hitY + c.travel * start.scrollY + dy * step); }
			break;
		}
		if (dx != 0) { nudge(TransformField::Of(&NoteTransform::scrollX), start.scrollX + dx * step); }
		if (dy != 0) { nudge(TransformField::Of(&NoteTransform::scrollY), start.scrollY + dy * step); }
		break;
	case TransformTool::Rotate:
		if (c.tmg) { nudge(TransformField::Of(&NoteTransform::angle), start.angle + (dx != 0 ? dx : dy) * step); }
		break;
	case TransformTool::Scale:
		if (c.tmg) { nudge(TransformField::Of(&NoteTransform::size), (std::max)(start.size + (dx != 0 ? dx : -dy) * step, 0.0)); }
		break;
	case TransformTool::Move:
		if (!c.tmg) { break; }
		if (dx != 0) { nudge(TransformField::Of(&NoteTransform::hitX), start.hitX + dx * step); }
		if (dy != 0) { nudge(TransformField::Of(&NoteTransform::hitY), start.hitY + dy * step); }
		break;
	default:
		break;
	}
}

// 適用の前に、書く行を確かめる窓 (プリファレンスで入れているとき)
void ChartEditor::DrawTransformConfirm() {
	TransformState& t = transform_;
	const Localization& lang = ctx_.lang;
	const std::string title = EditorUi::Label(lang.Tr("書く行を確かめる"), "confirmDiff");
	if (t.confirmOpen) {
		ui_->OpenPopup("###confirmDiff");
		t.confirmOpen = false;
	}
	ui_->NextWindowSize(Vec2(ui_->FontSize() * 44, ui_->FontSize() * 28), gui::When::Appearing);
	if (!ui_->BeginModal(title, nullptr, 0)) { return; }
	if (ui_->BeginChild("##diff", Vec2(0, -ui_->FrameStep()))) { DrawDiffRows(TransformResult()); }
	ui_->EndChild();
	if (ui_->Button(EditorUi::Label(lang.Tr("書く"), "writeDiff")) || ui_->IsKeyPressed(gui::Key::Enter)) {
		ui_->ClosePopup();
		ApplyTransform();
	}
	ui_->SameLine();
	if (ui_->Button(EditorUi::Label(lang.Tr("やめる"), "cancelDiff")) || ui_->IsKeyPressed(gui::Key::Escape)) { ui_->ClosePopup(); }
	ui_->EndPopup();
}

// 描いたノーツが、ノーツを描く範囲 (DrawRange) にかかっているか (小節線・連打は、範囲の外でも描く一覧に入っている)
bool ChartEditor::SpriteInRange(const NoteSprite& sprite) const {
	const double ox = notesLayer_.originX, oy = notesLayer_.originY;
	const PlayField& field = ctx_.field;
	if (sprite.type == '5' || sprite.type == '6') { return field.SegmentInRange(ox + sprite.rollStartX, oy + sprite.rollStartY, ox + sprite.rollEndX, oy + sprite.rollEndY); }
	if (sprite.IsNote() && field.InRange(ox + sprite.x, oy + sprite.y)) { return true; }
	if (!sprite.barline) { return false; }
	const double dx = -std::sin(sprite.barlineTheta) * sprite.barlineHalfLength, dy = std::cos(sprite.barlineTheta) * sprite.barlineHalfLength;
	return field.SegmentInRange(ox + sprite.barlineX - dx, oy + sprite.barlineY - dy, ox + sprite.barlineX + dx, oy + sprite.barlineY + dy);
}

std::string ChartEditor::TransformTypeName(char type) const { return ctx_.lang.Tr(TypeName(type)); }

std::string ChartEditor::DescribeLive(int live) const {
	const Localization& lang = ctx_.lang;
	const NoteLocator locator = LiveLocator();
	std::string text;
	ctx_.session.chart.ForEachNoteList([&](const auto& notes) {
		if (live < 0 || live >= (int)notes.size()) { return; }
		const auto& note = notes[(size_t)live];
		int barline = 0, slot = 0;
		text = lang.Tr(TypeName(note.Type));
		if (locator.SlotOf(notes, (size_t)live, barline, slot)) { text = lang.Format("小節 {0} の {1} 文字目 ({2})", barline, slot + 1, text); }
	});
	return text;
}

} // namespace tmg

#endif
