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

void NoteInspector::Draw(const TMGNoteData& note, const Skin& skin) {
	constexpr int kVisibleLines = 16;
	constexpr int kLineHeight = 16;
	constexpr int kPanelHeight = 256;

	scroll_ -= wheelDelta_;
	if (scroll_ < 0) { scroll_ = 0; }
	if (scroll_ > lineCount_ - kVisibleLines) { scroll_ = lineCount_ - kVisibleLines; }

	if (!labelWidth_) {
		const char* sample = "AbsTime        : 10000.0000";
		labelWidth_ = gfx::ConsoleStringWidth(sample);
	}
	// 画面からはみ出さないように寄せる
	if (mouseX_ > skin.ScreenX - *labelWidth_) { mouseX_ = skin.ScreenX - *labelWidth_; }
	if (mouseY_ > skin.ScreenY - kPanelHeight) { mouseY_ = skin.ScreenY - kPanelHeight; }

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
		LabelText::Console((float)mouseX_, (float)(mouseY_ + row * kLineHeight), Rgb(255, 255, 255), Rgb(16, 16, 32), 192, text.c_str());
	};

	print("AbsTime        : ", note.AbsTime);
	print("RelaTime       : ", note.RelaTime);
	print("BMTime         : ", note.BMTime);
	print("BMDistance     : ", note.BMDistance);
	print("DelayTime      : ", note.DelayTime);

	print("Scroll         : ", note.Scroll);
	print("Scrolli        : ", note.Scrolli);

	print("ScrollRadius   : ", note.ScrollRadius);
	print("ScrollDivValue : ", note.ScrollDivValue);
	print("ScrollTheta    : ", note.ScrollTheta);

	print("HiSpeed        : ", note.HiSpeed);

	print("BPM            : ", note.BPM);
	print("BMFlag         : ", (int)note.BMFlag);
	print("Beat           : ", note.Beat);

	print("DrawBranch     : ", (int)note.DrawBranch);
	print("IsBranch       : ", (int)note.IsBranch);
	print("BranchStart    : ", (int)note.BranchStart);
	print("Section        : ", (int)note.Section);
	print("LevelHold      : ", (int)note.LevelHold);

	print("SuddenFlag     : ", note.SuddenFlag);
	print("SuddenSpawnSec  : ", note.SuddenSpawnSec);
	print("SuddenMotionSec : ", note.SuddenMotionSec);

	print("JPOSFlag       : ", note.JPOSFlag);
	print("JPOSMotionSec   : ", note.JPOSMotionSec);
	print("JPOSMotionPx_x : ", note.JPOSMotionPx_x);
	print("JPOSMotionPx_y : ", note.JPOSMotionPx_y);
	print("JPOSAddPx_x    : ", note.JPOSAddPx_x);
	print("JPOSAddPx_y    : ", note.JPOSAddPx_y);

	print("JudgeDelaySec   : ", note.JudgeDelaySec);
	print("JudgeDelayX    : ", note.JudgeDelayX);
	print("JudgeDelayY    : ", note.JudgeDelayY);

	print("ColorR         : ", note.ColorR);
	print("ColorG         : ", note.ColorG);
	print("ColorB         : ", note.ColorB);
	print("Alpha          : ", note.Alpha);

	print("Size           : ", note.Size);

	print("Angle          : ", note.Angle);

	print("Barline        : ", (int)note.Barline);
	print("BarlineSizeW   : ", note.BarlineSizeW);
	print("BarlineSizeH   : ", note.BarlineSizeH);

	print("GOGOFlag       : ", (int)note.GOGOFlag);

	print("DummyFlag      : ", (int)note.DummyFlag);
	print("HitFlag        : ", (int)note.HitFlag);
	print("DisplayFlag    : ", (int)note.DisplayFlag);
	print("Type           : ", note.Type);

	lineCount_ = line;
}

} // namespace tmg
