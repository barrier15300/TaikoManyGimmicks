#pragma once
#include "App/GameContext.h"
#include "Core/StepMotion.h"
#include "Play/PlayLogic.h"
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
//   - 演奏の途中で譜面制作モードを入れたとき (F2) は、次に読み込む譜面から。その演奏は最後まで普通の演奏として続き、成績も残る。
//     ただし Q を押せば、その場で停止して、譜面を調べられる (譜面エディターを開いたときは、その演奏から譜面制作モードとして扱う)
//   - 譜面エディター (別のウィンドウ) の F5: 停止中ならテキストのカーソルの小節から再生、再生中なら Q と同じく停止 (ChartEditor::TakePlayRequest・TakeStopRequest)
//
// 演奏中 (譜面制作モードでないとき) の Esc は一時停止: 続ける・やり直す (読み直して初めから)・選曲画面へ を選ぶ。
//   止めている間は時計も曲も止まり、続けると止めた時刻から (曲は SongSync が時計の位置から鳴らし直す)
//
// 演奏データと録画 (RecordState・Replay・RecordSession 参照):
//   - 普通の演奏では、叩いた打面と時刻・オート演奏の切り替えを記録し、曲が終わったら結果と一緒に保存する
//   - 書き出し: 実時間を待たずに 1 フレームずつ「その時刻までゲーム処理を進める → 描く → ffmpeg へ送る」を繰り返す。
//     ゲーム処理は演奏中と同じ処理 (PlayLogic と、オート演奏か演奏データの入力の判定) を実時間 0.5ms ごとと、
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
	bool IsExporting() const { return export_ != nullptr; }
	// 書き出しのコマを作っている (仕上げを待っている間などは false) か
	bool IsRenderingExport() const { return export_ && export_->recorder.GetPhase() == RecordSession::Phase::Rendering; }
	// スキンを読み直した: 譜面が決めた効果音の音量 (#CHANGESEVOL) を、次の処理で掛け直す
	void OnSkinReloaded() {
		if (!play_) { return; }
		play_->seVolume.reset();
		play_->CancelAutoSounds(); // (前のスキンの音に渡した分は、もう鳴らない)
	}

private:
	void UpdateEditMode();   // 譜面制作モードで停止中
	void UpdatePlayMode();   // 演奏中
	void StepPlay();         // 演奏中: ChartData::NowTime までを進めて、叩く (オート演奏か、このティックに押した打面。打面は、押した時刻に叩いたことにする)
	void AdvanceTo(double time); // 演奏中: 譜面の時刻 time までを進める (叩かない)
	void HandleEditKeys();
	void StartFromCursor();  // 譜面制作モード: カーソルの小節 (BarlineIndex) から再生を始める
	void StartFrom(double time); // 譜面制作モード: 譜面の時刻 time から再生を始める (小節の途中からでも)
	// 譜面制作モードの停止中: 譜面の中身を next と入れ替える (譜面エディターが、動かしている値をゲームに映すのに使う)
	void SwapChart(ChartData& next);

	// ---- 録画 ----
	void BeginRecording();             // 演奏画面に入ったとき: 予約・書き出し待ちに応じて始める
	void UpdateExport();               // 書き出し: 1 フレーム分のゲーム処理を進め、描いて送る
	void RunExportTick(double now);  // 書き出しのゲーム処理 1 回分
	void StepExport();               // 書き出し: ChartData::NowTime までを進めて、叩く (オート演奏か、演奏データの出来事)
	// 書き出し: マウスの位置を、演奏データの time までのいちばん新しいもの (まだ無ければ最初のもの) にする
	void ApplyReplayMouse(double time);
	// 書き出し: 演奏データの time までに押した・離したキーとマウスのボタンを、そのとおりにする (スキン用)
	void ApplyReplayKeys(double time);
	void EndExport();                // 書き出しをやめる (仕上がっていなければ止めて消す。仕上がったものは残る)
	void CancelExport();             // 書き出しを Esc で取り消して選曲画面へ
	// 今の譜面を、譜面制作モードのものとして扱うか (Esc で選曲画面へ戻る・曲が終わったら停止中に戻る)
	bool ForEdit() const;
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

	// 1 回の演奏だけの物。演奏を始めるたびに丸ごと作り直す (NewPlay)。1 つずつ戻さないので、足した物を戻し忘れることが無い
	class Play : public PlayLogic {
	public:
		Play(GameContext& ctx, std::optional<double> startedAt);
		// 演奏を始めた譜面の時刻 (譜面制作モードで途中から再生したとき)。#FORCEEND はこの時刻から後のものだけを見る
		double from = -std::numeric_limits<double>::infinity();
		bool forceEnded = false;        // .tmg の #FORCEEND で演奏を終えた (この後は判定を進めない)
		std::optional<double> seVolume; // 今の効果音の音量 (百分率。ApplyChartSeVolume が決めたもの)
		double silentEndTime = 0;       // 音源なしの場合の譜面終了時刻
		double steppedTo = 0;           // 演奏中: ここまで進めた (譜面の時刻。始めは、演奏を始めた時刻)
		bool steppedByAuto = false;     // 演奏中: そのとき、オートだった
	};
	// 演奏画面に入る・途中から再生する (from: その時刻)・譜面を差し替えるとき: 1 回の演奏だけの物を、今の譜面で作り直す (PlaySession の分も)
	void NewPlay(std::optional<double> from = std::nullopt);

	GameContext& ctx_;
	std::optional<Play> play_; // (この画面にいる間だけある)
	bool enteredForEdit_ = false; // 譜面制作モードで読み込んだ譜面 (途中で F2 を押しても変わらない)
	PlayingRenderer renderer_;
	StepMotion barMotion_; // 譜面制作モードの小節送りの演出 (選曲画面と同じ動き)

	// 書き出し 1 回分 (この画面に入ったときに作り、出るときに捨てる)
	class Export {
	public:
		explicit Export(const Localization& lang) : recorder(lang) {}
		RecordSession recorder;
		Replay replay;            // 書き出す演奏データ (/Record auto・/Record ignore なら空)
		bool fromReplay = false;  // 演奏データから書き出す
		bool autoPlaying = false; // 今オート演奏で進めているか (演奏データのオートの切り替えで変わる)
		size_t nextEvent = 0;     // 次に起こす演奏データの出来事
		size_t mouse = 0;         // 今のマウスの位置 (演奏データの mouse の番号)
		size_t nextKey = 0;       // 次に押す・離すもの (演奏データの keys の番号)
		double last = 0;          // 最後にゲーム処理をした譜面上の時刻 (秒)
		Replay::Result result;    // 曲が終わった時点の成績
		Stopwatch hold;           // 仕上がってから結果画面へ進むまでの表示
	};
	std::unique_ptr<Export> export_; // 書き出し中だけある (この画面は演奏せず、書き出しだけをする)

	std::optional<double> testPauseAt_; // (動作確認用: TMG_TEST_PAUSE=秒 で、一時停止する演奏の時刻。止めたら空)
	// 一時停止の項目 (0: 続ける・1: やり直す・2: 選曲画面へ) に決めて、一時停止を閉じる
	void ChoosePause(int item);
	Font pauseFont_;
};

} // namespace tmg
