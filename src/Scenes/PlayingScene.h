#pragma once
#include "App/GameContext.h"
#include "Core/StepMotion.h"
#include "Play/AutoPlayer.h"
#include "Play/BranchDirector.h"
#include "Play/NoteJudge.h"
#include "Play/NoteProgress.h"
#include "Record/RecordSession.h"
#include "Scenes/PlayingRenderer.h"
#include <limits>

namespace tmg {

// 演奏画面 (旧 PlayingProcess / PlayingDraw)
//
// 譜面制作モード (config.ChartCreateMode) では:
//   - 停止中 (chart.ChartCreateMode == true): PageUp/PageDown/Home/End/マウスホイールで小節送り、Space で再生
//       小節送りは選曲画面と同じく、押した分だけ積み上げて 1 小節ずつ演出する (積むほど速い)
//       ノーツの状態はカーソルの小節を境に決まる (前は通過済み、以降は未判定)
//   - 再生中: 曲が終わるか Q で停止 (譜面を読み直して停止中に戻る)
//   - 譜面エディター (別のウィンドウ) の F5: 停止中ならテキストのカーソルの小節から再生、再生中なら Q と同じく停止 (ChartEditor::TakePlayRequest・TakeStopRequest)
//
// 演奏中 (譜面制作モードでないとき) の Esc は一時停止: 続ける・やり直す (読み直して初めから)・選曲画面へ を選ぶ。
//   止めている間は時計も曲も止まり、続けると止めた時刻から (曲は SongSync が時計の位置から鳴らし直す)
//
// 演奏データと録画 (RecordState・Replay・RecordSession 参照):
//   - 普通の演奏では、叩いた打面と時刻・オート演奏の切り替えを記録し、曲が終わったら結果と一緒に保存する
//   - 書き出し: 実時間を待たずに 1 フレームずつ「その時刻までゲーム処理を進める → 描く → ffmpeg へ送る」を繰り返す。
//     ゲーム処理は演奏中と同じ処理 (AdvanceLogic と、オート演奏か演奏データの入力の判定) を実時間 0.5ms ごとと、
//     演奏データの出来事の時刻ちょうどに行う
class PlayingScene : public Scene {
public:
	static inline constexpr int EditFastStep = 4; // 譜面制作モードで Shift を押しながら送るときの小節数
	explicit PlayingScene(GameContext& ctx);
	void OnEnter() override;
	void OnExit() override;
	void Update() override;
	void Draw() override;
	// 録画を書き出している (この画面が演奏せず、書き出しだけをしている) か
	bool IsExporting() const { return exporting_; }
	// スキンを読み直した: 譜面が決めた効果音の音量 (#CHANGESEVOL) を、次の処理で掛け直す
	void OnSkinReloaded() { appliedSeVolume_.reset(); }

private:
	void UpdateEditMode();   // 譜面制作モードで停止中
	void UpdatePlayMode();   // 演奏中
	void HandleEditKeys();
	void StartFromCursor();  // 譜面制作モード: カーソルの小節 (BarlineIndex) から再生を始める
	void StartFrom(double time); // 譜面制作モード: 譜面の時刻 time から再生を始める (小節の途中からでも)
	// 譜面制作モードの停止中: 譜面の中身を next と入れ替える (譜面エディターが、動かしている値をゲームに映すのに使う)
	void SwapChart(ChartData& next);
	// ノーツの進行・分岐・成績 (演奏中と書き出しで共通)
	// 前のゲーム処理から今 (ChartData::NowTime) までを進める (叩くのは、この後に呼ぶ側が行う)。
	// 太鼓さん大次郎の再現では、途中の分岐などで区切って進める (autoPlay: 区切りまでの間は、オート演奏もここで進める)
	void AdvanceLogic(bool autoPlay);
	void AdvanceStep();

	// ---- 録画 ----
	void BeginRecording();             // 演奏画面に入ったとき: 予約・書き出し待ちに応じて始める
	void UpdateExport();               // 書き出し: 1 フレーム分のゲーム処理を進め、描いて送る
	void RunExportTick(double now);  // 書き出しのゲーム処理 1 回分
	// 書き出し: マウスの位置を、演奏データの time までのいちばん新しいもの (まだ無ければ最初のもの) にする
	void ApplyReplayMouse(double time);
	// 書き出し: 演奏データの time までに押した・離したキーとマウスのボタンを、そのとおりにする (スキン用)
	void ApplyReplayKeys(double time);
	void CancelExport();             // 書き出しを Esc で取り消して選曲画面へ
	void ReloadForEdit();            // 曲を止め、譜面制作モード (停止中) で譜面を読み直す
	void LeaveToSongSelect();        // 曲を捨てて選曲画面へ
	// ---- 一時停止 (演奏中の Esc。続ける・やり直す・選曲画面へ) ----
	void Pause();
	void UpdatePause();
	void DrawPause();
	void Restart();                  // 同じ譜面・同じコースを、読み直して初めから
	Replay::Result ResultOf(const ChartData& chart) const;
	// .tmg の #CHANGESEVOL: 効果音の音量を、time (秒) までに過ぎたものにする (変わったときだけ。設定 ChartHeaderSound を切っていれば、譜面の音量は使わない)
	void ApplyChartSeVolume(double time);
	std::optional<double> appliedSeVolume_; // 今の効果音の音量 (百分率。ApplyChartSeVolume が決めたもの)
	bool forceEnded_ = false;               // .tmg の #FORCEEND で演奏を終えた (この後は判定を進めない)
	// 演奏を始めた譜面の時刻 (譜面制作モードで小節から再生したとき)。#FORCEEND はこの時刻から後のものだけを見る
	double playFrom_ = -std::numeric_limits<double>::infinity();

	GameContext& ctx_;
	NoteJudge judge_;
	NoteProgress progress_;
	BranchDirector branches_;
	AutoPlayer autoPlayer_;
	PlayingRenderer renderer_;
	StepMotion barMotion_; // 譜面制作モードの小節送りの演出 (選曲画面と同じ動き)
	double silentEndTime_ = 0; // 音源なしの場合の譜面終了時刻

	RecordSession recorder_{ ctx_.lang };
	bool exporting_ = false;      // 書き出し中 (この画面は演奏せず、書き出しだけをする)
	bool exportFromReplay_ = false; // 演奏データから書き出す (false なら /Record auto のオート演奏)
	bool exportAuto_ = false;     // 今オート演奏で進めているか (演奏データのオートの切り替えで変わる)
	Replay exportReplay_;         // 書き出す演奏データ
	size_t replayIndex_ = 0;      // 次に起こす演奏データの出来事
	size_t mouseIndex_ = 0;       // 今のマウスの位置 (演奏データの mouse の番号)
	size_t keyIndex_ = 0;         // 次に押す・離すもの (演奏データの keys の番号)
	double exportLast_ = 0;       // 書き出しで最後にゲーム処理をした譜面上の時刻 (秒)
	Replay::Result exportResult_; // 書き出しで曲が終わった時点の成績
	Stopwatch resultHold_;        // 書き出しが終わってから結果画面へ進むまでの表示

	double pausedTime_ = 0;       // 一時停止した譜面の時刻 (一時停止の状態は ctx_.session.pause)
	bool testPauseDone_ = false;  // (動作確認用: TMG_TEST_PAUSE で一時停止した)
	// 一時停止の項目 (0: 続ける・1: やり直す・2: 選曲画面へ) に決めて、一時停止を閉じる
	void ChoosePause(int item);
	Font pauseFont_;
};

} // namespace tmg
