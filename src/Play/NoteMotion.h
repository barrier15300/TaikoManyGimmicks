#pragma once
#include "Platform.h"

namespace tmg {

// 音符 1 つの、描く時刻で決まる様子 (NoteTimeline::MotionOf)。位置を求めるのは PlayField::NoteOffsets
class NoteMotion {
public:
	int sudden = 0; // SUDDEN: 0 流れている・1 止まって見えている・ほかは、まだ出ていない
	bool Hidden() const { return sudden != 0 && sudden != 1; }
	bool Stopped() const { return sudden == 1; }

	// ---- BMSCROLL/HBSCROLL (NoteTimeline::RebuildBmPositions) ----
	// .tja: 判定枠からの距離 (小節。スクロールを掛ける前) と、太鼓さん次郎の再現の、区間ごとの切り捨てによるずれ (小節。スクロール込み)
	double position = 0;
	double jiroX = 0;
	double jiroY = 0;
	// .tmg: 判定枠を過ぎたか (過ぎたら自分の速さで流れる)・位置の基準にするノーツの時刻・そこからの道のり (拍 × 60 = BPM × 秒)
	bool passed = false;
	double anchorTime = 0;
	double distance = 0;
};

// JPOSSCROLL の付いた音符 1 つの、動きの進み (NoteTimeline::JposOf)
class JposState {
public:
	int flag = 0;                    // 2 まだ・1 動いている・0 終わった (TJANoteData::JPOSFlag から始まる)
	double motionX = 0, motionY = 0; // 動かす量 (.tmg の Default 指定では、始まってから決まる)
	double addX = 0, addY = 0;       // ここまでに動かした量
};

} // namespace tmg
