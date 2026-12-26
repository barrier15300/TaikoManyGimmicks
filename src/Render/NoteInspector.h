#pragma once
#include "Platform.h"
#include "Core/MouseInput.h"
#include "Play/NoteTimeline.h"

namespace tmg {

class Skin;

// デバッグ表示中、クリックしたノーツ (TMG) の中身を一覧表示する
// (旧 PlayingDraw 内の static 変数 _nearstnote / MouseClick / MouseX ... を持つ部分)
class NoteInspector {
public:
	// 演奏画面に入ったとき: それまでのクリック・ホイールを見たことにする (開いているかどうかは前の演奏のまま)
	// (開閉はこの画面でのクリックだけで決める。選曲画面のクリックで最初のフレームに勝手に開かないように)
	void Reset(const MouseInput& mouse);
	// 毎フレーム 1 回: 前のフレーム以降のクリック (離した瞬間) とホイールを拾う
	void PollMouse(const MouseInput& mouse);

	// クリックした瞬間なら、より近いノーツを選択し直す
	void ConsiderNote(int index, double screenX, double screenY, double selectedScreenX, double selectedScreenY);

	bool IsOpen() const { return open_; }
	bool IsSelecting() const { return open_ && clickedThisFrame_; }
	int SelectedIndex(int noteCount) const { return selected_ < noteCount ? selected_ : 0; }

	// ノーツ index の中身 (譜面に書いてある値に、今の様子を重ねたもの) を書く
	void Draw(int index, const ChartData& chart, NoteTimeline& timeline, const Skin& skin);

private:
	int selected_ = 0;
	bool open_ = false;          // クリックごとに開閉
	bool clickedThisFrame_ = false;
	int mouseX_ = 0;
	int mouseY_ = 0;
	int seenReleases_ = 0;       // MouseInput::ReleaseCount の既読分
	int seenWheel_ = 0;          // MouseInput::WheelTotal の既読分
	int wheelDelta_ = 0;
	int scroll_ = 0;             // ホイールでの表示開始行
	int lineCount_ = 0;
};

} // namespace tmg
