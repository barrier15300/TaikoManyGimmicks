#include "Render/NoteInspector.h"
#include "Core/FixedText.h"
#include "Render/LabelText.h"
#include "Skin/Skin.h"

namespace tmg {

void NoteInspector::Reset(const MouseInput& mouse) {
	// ここまでのクリック・ホイール (選曲画面などで数えた分) は見たことにする
	seenReleases_ = mouse.ReleaseCount();
	seenWheel_ = mouse.WheelTotal();
	clickedThisFrame_ = false;
	wheelDelta_ = 0;
	scroll_ = 0;
}

void NoteInspector::PollMouse(const MouseInput& mouse) {
	clickedThisFrame_ = mouse.ReleaseCount() != seenReleases_;
	seenReleases_ = mouse.ReleaseCount();
	if (clickedThisFrame_) {
		mouseX_ = mouse.LastRelease().x;
		mouseY_ = mouse.LastRelease().y;
		open_ = !open_;
	}
	wheelDelta_ = mouse.WheelTotal() - seenWheel_;
	seenWheel_ = mouse.WheelTotal();
}

void NoteInspector::ConsiderNote(int index, double screenX, double screenY, double selectedScreenX, double selectedScreenY) {
	if (!(open_ && clickedThisFrame_)) { return; }
	const double distance = std::sqrt(std::pow(mouseX_ - screenX, 2) + std::pow(mouseY_ - screenY, 2));
	const double selectedDistance = std::sqrt(std::pow(mouseX_ - selectedScreenX, 2) + std::pow(mouseY_ - selectedScreenY, 2));
	if (distance < 64 && distance < selectedDistance) {
		selected_ = index;
	}
}

void NoteInspector::Draw(int index, const ChartData& chart, NoteTimeline& timeline, const Skin& skin) {
	const TMGNoteData& note = chart.TMGNoteDatas[(size_t)index];
	const TMGNoteParams params = timeline.ParamsOf(index);
	const NoteMotion motion = timeline.MotionOf(index);
	const JposState jpos = timeline.JposOf(index);
	const NoteState& state = chart.NoteStates[(size_t)index];
	constexpr int kVisibleLines = 16;
	const int lineHeight = gfx::ConsoleLineHeight();

	scroll_ -= wheelDelta_;
	if (scroll_ < 0) { scroll_ = 0; }
	if (scroll_ > lineCount_ - kVisibleLines) { scroll_ = lineCount_ - kVisibleLines; }

	// 画面からはみ出さないように寄せる
	mouseX_ = (std::min)(mouseX_, skin.ScreenX - gfx::ConsoleStringWidth("AbsTime        : 10000.0000"));
	mouseY_ = (std::min)(mouseY_, skin.ScreenY - lineHeight * kVisibleLines);

	int line = 0;
	// 1 行: 「名前 : 値」 (毎フレーム描くので文字列はスタック上で組み立てる)
	auto print = [&](const char* label, auto value) {
		const int row = line - scroll_;
		++line;
		if (row < 0 || row >= kVisibleLines) { return; }
		using V = decltype(value);
		FixedText<128> text;
		if constexpr (std::is_same_v<V, char>) { text.Format("%s%c", label, value); }
		else if constexpr (std::is_integral_v<V>) { text.Format("%s%lld", label, (long long)value); }
		else { text.Format("%s%f", label, (double)value); }
		LabelText::Console((float)mouseX_, (float)(mouseY_ + row * lineHeight), Rgb(255, 255, 255), Rgb(16, 16, 32), 192, text.c_str());
	};

	print("AbsTime        : ", note.AbsTime);
	print("RelaTime       : ", note.RelaTime);
	print("BMTime         : ", motion.anchorTime);
	print("BMDistance     : ", motion.distance);
	print("DelayTime      : ", note.DelayTime);

	print("Scroll         : ", params.Scroll);
	print("Scrolli        : ", params.Scrolli);

	print("ScrollRadius   : ", params.ScrollRadius);
	print("ScrollDivValue : ", params.ScrollDivValue);
	print("ScrollTheta    : ", params.ScrollTheta);

	print("HiSpeed        : ", note.HiSpeed);

	print("BPM            : ", note.BPM);
	print("BMFlag         : ", (int)motion.passed);
	print("Beat           : ", note.Beat);

	print("IsBranch       : ", (int)state.branch);
	print("BranchStart    : ", (int)note.BranchStart);
	print("Section        : ", (int)note.Section);
	print("LevelHold      : ", (int)note.LevelHold);

	print("SuddenFlag     : ", motion.sudden);
	print("SuddenSpawnSec  : ", note.SuddenSpawnSec);
	print("SuddenMotionSec : ", note.SuddenMotionSec);

	print("JPOSFlag       : ", jpos.flag);
	print("JPOSMotionSec   : ", note.JPOSMotionSec);
	print("JPOSMotionPx_x : ", jpos.motionX);
	print("JPOSMotionPx_y : ", jpos.motionY);
	print("JPOSAddPx_x    : ", jpos.addX);
	print("JPOSAddPx_y    : ", jpos.addY);

	print("JudgeDelaySec   : ", params.JudgeDelaySec);
	print("JudgeDelayX    : ", params.JudgeDelayX);
	print("JudgeDelayY    : ", params.JudgeDelayY);

	print("ColorR         : ", params.ColorR);
	print("ColorG         : ", params.ColorG);
	print("ColorB         : ", params.ColorB);
	print("Alpha          : ", params.Alpha);

	print("Size           : ", params.Size);

	print("Angle          : ", params.Angle);

	print("Barline        : ", (int)note.Barline);
	print("BarlineSizeW   : ", params.BarlineSizeW);
	print("BarlineSizeH   : ", params.BarlineSizeH);

	print("GOGOFlag       : ", (int)note.GOGOFlag);

	print("DummyFlag      : ", (int)note.DummyFlag);
	print("HitFlag        : ", (int)state.hit);
	print("DisplayFlag    : ", (int)timeline.Displayed(index));
	print("Type           : ", state.gone ? '0' : note.Type);

	lineCount_ = line;
}

} // namespace tmg
