#include "Scenes/PlayingScene.h"
#include "App/ChartLoader.h"
#include "App/ChartSetup.h"
#include "Core/Clock.h"
#include "Core/Dialog.h"
#include "Render/LabelText.h"
#include "Util/Encoding.h"
#include "Util/NumberParse.h"

namespace tmg {

PlayingScene::PlayingScene(GameContext& ctx)
	: ctx_(ctx),
	renderer_(ctx) {
	if (const char* at = std::getenv("TMG_TEST_PAUSE")) { testPauseAt_ = NumberParse::Leading<double>(at); }
}

PlayingScene::Play::Play(GameContext& ctx, std::optional<double> startedAt)
	: PlayLogic(ctx.session, ctx.config, ctx.skin, startedAt),
	silentEndTime(ctx.session.chart.SilentEndTime()) {
	if (startedAt) { from = steppedTo = *startedAt; }
}

void PlayingScene::NewPlay(std::optional<double> from) {
	ctx_.session.NewRun();
	play_.emplace(ctx_, from);
}

void PlayingScene::OnEnter() {
	barMotion_.Reset();
	enteredForEdit_ = ctx_.session.chart.ChartCreateMode;
	NewPlay(); // (ノーツの索引と描くノーツを選ぶ表は、読み込み画面の終わりに作ってある。ChartLoader::Finish)
	// 演奏開始時刻 (譜面読み込み後のフェードアウトが終わり、実際にこの画面へ来た時点)
	ctx_.session.chart.NowClock.Start(ctx_.session.chart.PlaySpeed);
	renderer_.ResetInspector(); // ノーツの中身の一覧の開閉は、この画面でのクリックで決める
	ctx_.editor.OnChartLoaded();
	BeginRecording();
}

void PlayingScene::OnExit() {
	EndExport();
	ctx_.mouse.EndReplayPosition(); // (書き出しで演奏データの位置にしていたマウスを、実際の位置に戻す)
	ctx_.frameInput.EndReplay();
	// (#CHANGESEVOL で変えた効果音の音量は、曲の音量 (SEVOL:) に戻す)
	ChartSetup::ApplySeVolume(ctx_.config, ctx_.skin, ctx_.session.chart.HeaderSeVolume);
	play_.reset();
	// 曲の終わり以外で出た (Esc など) ときは、記録した演奏データを捨てる (最後まで演奏したものだけを残す)
	if (ctx_.record.IsCapturing()) { ctx_.record.CancelCapture(); }
}

void PlayingScene::Draw() {
	if (export_) {
		export_->recorder.DrawPreview(ctx_.skin.ScreenX, ctx_.skin.ScreenY, ctx_.config.RecordPreview);
		return;
	}
	renderer_.Draw();
	if (ctx_.session.pause.open) { DrawPause(); }
}

void PlayingScene::Update() {
	if (export_) {
		UpdateExport();
		return;
	}
	ChartData& cd = ctx_.session.chart;

	if (ctx_.session.pause.open) {
		UpdatePause();
		return;
	}
	// Esc: 演奏中なら一時停止。譜面制作モードで開いた譜面なら選曲画面へ
	if (ctx_.input.Triggered(Key::Escape)) {
		if (!ForEdit()) {
			if (!ctx_.scene.IsTransitioning()) { Pause(); } // (曲が終わって結果画面へ移る途中なら、止めない)
			return;
		}
		cd.ChartCreateMode = false;
		LeaveToSongSelect();
		return;
	}
	// 譜面制作モード: 停止して譜面を読み直す (既定 Q。譜面エディターで保存したときも)。
	// 普通に始めた演奏でも、F2 で譜面制作モードを入れてから Q を押せば、ここで止めて譜面を調べられる
	const bool editorSaved = ctx_.editor.TakeReloadRequest();
	// (譜面エディターの F5: 再生中なら、同じように止める)
	const bool editorStop = ctx_.editor.TakeStopRequest() && !cd.ChartCreateMode;
	// (譜面エディターで難易度を選び直した: そのコースで読み直す)
	if (int course = 0; ctx_.editor.TakeCourseRequest(course)) { ctx_.selection.course = cd.SourceCourse = course; }
	if (ctx_.config.ChartCreateMode && (editorSaved || editorStop || ctx_.keys.ShortcutTriggered(ShortcutId::ReloadChart, ctx_.input))) {
		ReloadForEdit();
		return;
	}

	if (cd.ChartCreateMode) {
		UpdateEditMode();
	}
	else {
		UpdatePlayMode();
	}
}

// ------------------------------------------------------------
// 譜面制作モード (停止中)
// ------------------------------------------------------------

void PlayingScene::UpdateEditMode() {
	ChartData& cd = ctx_.session.chart;
	const auto& bars = cd.BarlineDatas;
	if (bars.empty()) { return; }
	const int last = (int)bars.size() - 1;
	cd.ClampBarlineIndex(); // / コマンドなどで外から変えられることがある

	// 譜面エディター (トランスフォーム) の、動かしている値の譜面に差し替える (戻す)
	if (ChartData* next = ctx_.editor.TakeChartSwap()) {
		SwapChart(*next);
		ctx_.editor.FinishChartSwap();
	}

	HandleEditKeys();
	if (!cd.ChartCreateMode) { return; } // Space で再生を始めた

	// 譜面エディターで時刻を送っている: 小節の途中でも、その時刻のゲームの状態を作って映す
	if (const std::optional<double> scrub = ctx_.editor.ScrubTime()) {
		barMotion_.Reset();
		cd.BarlineIndex = cd.BarlineAt(*scrub + 1e-9);
		cd.NowTime = *scrub;
		ctx_.session.anim[Anim::NowTime] = cd.NowTime;
		play_->ShowStopped(cd.NowTime);
		return;
	}

	// 小節送りは選曲画面と同じく、カーソル (BarlineIndex) はすぐ動かし、表示だけ 1 小節ずつ追いかける。
	// 隣り合う小節線の間は時刻を直線で補間する
	barMotion_.Update();
	double position = cd.BarlineIndex + barMotion_.Offset();
	if (!std::isfinite(position)) { position = cd.BarlineIndex; }
	position = std::clamp(position, 0.0, (double)last);
	const int lower = std::clamp((int)std::floor(position), 0, last);
	const int upper = (std::min)(lower + 1, last);
	cd.NowTime = bars[lower].AbsTime;
	if (position > lower) { cd.NowTime += (bars[upper].AbsTime - bars[lower].AbsTime) * (position - lower); } // (次の小節線が無限大でも、小節の頭なら時刻は決まる)
	ctx_.session.anim[Anim::NowTime] = cd.NowTime;

	// ノーツの状態はカーソルの小節を境に決める (表示が追いかけている途中でも、カーソルの位置で決まる)
	play_->ShowStopped(cd.CurrentBarlineTime());
}

void PlayingScene::HandleEditKeys() {
	ChartData& cd = ctx_.session.chart;
	const int last = (int)cd.BarlineDatas.size() - 1;
	if (last < 0) { return; }
	auto moveTo = [&](int index) {
		index = std::clamp(index, 0, last);
		ctx_.editor.ClearScrub(); // (小節を送ったら、送っていた時刻はやめる)
		const int delta = index - cd.BarlineIndex;
		if (delta == 0) { return; }
		cd.BarlineIndex = index;
		barMotion_.Push(delta);
	};

	// 小節送り (既定 PgUp / PgDn・End・Home)。Shift を押しながらだと速く (EditFastStep 小節ずつ) 送る
	const KeyConfig& keys = ctx_.keys;
	bool shift = false;
	if (keys.ShortcutTriggeredAnyShift(ShortcutId::EditNextBar, ctx_.input, shift)) { moveTo(cd.BarlineIndex + (shift ? EditFastStep : 1)); }
	if (keys.ShortcutTriggeredAnyShift(ShortcutId::EditPrevBar, ctx_.input, shift)) { moveTo(cd.BarlineIndex - (shift ? EditFastStep : 1)); }
	if (keys.ShortcutTriggered(ShortcutId::EditLastBar, ctx_.input)) { moveTo(last); }
	if (keys.ShortcutTriggered(ShortcutId::EditFirstBar, ctx_.input)) { moveTo(0); }
	// 譜面エディターのウィンドウで押した小節送りのキー (タイムラインで小節へ移った後なども、エディターから送れる)
	if (int editorTarget = 0; ctx_.editor.TakeBarMoveRequest(editorTarget)) { moveTo(editorTarget); }
	// ホイール: 選曲画面と同じく奥へ回すと前へ (ノーツの中身の一覧を開いているときはそちらのスクロール)。Shift で速く
	if (const int wheel = ctx_.mouse.Wheel(); wheel != 0 && !renderer_.InspectorUsesWheel()) {
		const bool fast = ctx_.input.ShiftDown();
		moveTo(cd.BarlineIndex - wheel * (fast ? EditFastStep : 1));
	}

	// この小節から再生 (既定 Space)。譜面エディターの F5 は、テキストのカーソルの小節から
	int editorBar = 0;
	const bool editorPlay = ctx_.editor.TakePlayRequest(editorBar);
	if (editorPlay) { cd.BarlineIndex = std::clamp(editorBar, 0, last); }
	if (editorPlay || keys.ShortcutTriggered(ShortcutId::EditPlay, ctx_.input)) {
		StartFromCursor();
		return;
	}
	// 譜面エディターの「ここから再生」: 小節の途中の時刻から (止めたときに戻る小節は、その時刻を含む小節)
	if (double editorTime = 0; ctx_.editor.TakePlayTimeRequest(editorTime)) {
		cd.BarlineIndex = cd.BarlineAt(editorTime + 1e-9);
		StartFrom(editorTime);
	}
}

void PlayingScene::SwapChart(ChartData& next) {
	ChartData& cd = ctx_.session.chart;
	cd.SwapParsed(next);
	cd.ClampBarlineIndex();
	ChartLoader::PrepareNotes(ctx_);
	NewPlay();
}

void PlayingScene::StartFromCursor() { StartFrom(ctx_.session.chart.CurrentBarlineTime()); }

void PlayingScene::StartFrom(double time) {
	ChartData& cd = ctx_.session.chart;
	barMotion_.Reset();
	const double cursorTime = time;
	cd.NowTime = cursorTime;
	ctx_.session.anim[Anim::NowTime] = cursorTime;
	// 停止中は表示している時刻 (小節送りの途中ならカーソルとずれる) で状態を作っているので、カーソルの時刻で作り直してから始める:
	//   - ノーツ: カーソルより前は通過済み、以降は未判定。BMSCROLL/HBSCROLL の見え方もカーソルの時刻
	//   - 演出状態 (ゴーゴー・LEVELHOLD・SUDDEN・JPOSSCROLL・NOTESPAWN・GRADATION・BPM・歌詞など): カーソルの時刻まで進めた状態
	//   - 分岐: 判定時刻がカーソルより前の分岐は、停止中に見ていた分岐に決まったことにする
	//     (太鼓さん大次郎の再現では、どんな成績でも同じ段になる #BRANCHSTART なら、その段へ切り替える)
	play_->ShowStopped(cursorTime);
	renderer_.SyncTimeline();
	NewPlay(cursorTime); // (カーソルより前の #FORCEEND では止めない)
	play_->SkipBranchesBefore(cursorTime);
	cd.ChartCreateMode = false;
	cd.NowClock.Start(cd.PlaySpeed, cursorTime); // この小節から
	// 曲は演奏の時計が曲の頭を過ぎたところで、時計の位置から鳴らす (SongSync)
	cd.Song.sound.Stop();
	ctx_.elements.PlayingRestarted();
}

// ------------------------------------------------------------
// 演奏中
// ------------------------------------------------------------

void PlayingScene::UpdatePlayMode() {
	ChartData& cd = ctx_.session.chart;
	const GameConfig& config = ctx_.config;

	// 現在時刻 (譜面制作モードでは再生開始した小節からの経過)
	cd.NowTime = cd.NowClock.Now(); // 判定などは実時間 (FBS の ChartNowTime())
	ctx_.session.anim[Anim::NowTime] = cd.NowTime;
	if (testPauseAt_ && cd.NowTime >= *testPauseAt_) {
		testPauseAt_.reset();
		Pause();
		return;
	}
	// 演奏データ: オート演奏の切り替え (ショートカットキーなどで演奏中にも変わる) と、マウスの位置・押しているキー (スキンが使う) を記録する
	ctx_.record.CaptureAutoPlay(cd.NowTime, config.AutoPlayFlag);
	ctx_.record.CaptureMouse(cd.NowTime, ctx_.mouse.X(), ctx_.mouse.Y());
	ctx_.record.CaptureKeys(cd.NowTime, ctx_.frameInput.Held());

	// 曲の再生: 時計が曲の頭を過ぎていれば (遅れていても) 時計の位置から鳴らし始め、
	// 曲の再生位置が演奏の時計から大きくずれたら、曲の位置を時計に合わせる (SongSync)
	ctx_.session.songSync.Update(cd, cd.PlaySpeed, config.SongSyncThreshold / 1000); // config は ms

	// 曲の終了: 曲を鳴らし始めて終わりまで鳴った (曲を鳴らせないなら譜面の時刻)。
	// .tmg の #FORCEEND を過ぎたときも (曲がまだ鳴っていても止める。その後の音符は判定しない)
	const std::optional<double> forceEndTime = play_->forceEnded ? std::nullopt : cd.ForceEndTime(cd.NowTime, play_->from);
	if (forceEndTime) { // その時刻までは進める (前のゲーム処理からそこまでの音符も、叩いた・見逃したことにする)
		const double now = std::exchange(cd.NowTime, *forceEndTime);
		StepPlay();
		cd.NowTime = now;
	}
	const bool forceEnd = play_->forceEnded || forceEndTime.has_value();
	if (forceEnd || ctx_.session.songSync.Finished(cd, play_->silentEndTime)) {
		if (config.ChartCreateMode && ForEdit()) {
			ReloadForEdit();
			return;
		}
		cd.Song.sound.Reset();
		if (!play_->forceEnded) {
			// 演奏データに結果を付けて保存する (書き出しで比べるため、曲が終わった時点の成績)
			ctx_.record.FinishCapture(ResultOf(cd), ctx_.lang);
			ctx_.scene.FadeTo(SceneId::Result);
		}
		if (forceEnd) {
			play_->forceEnded = true;
			return;
		}
	}
	StepPlay();
}

void PlayingScene::StepPlay() {
	ChartData& cd = ctx_.session.chart;
	const GameConfig& config = ctx_.config;
	PlayPerf& perf = ctx_.session.perf;
	const bool wasAuto = std::exchange(play_->steppedByAuto, config.AutoPlayFlag);
	const double now = cd.NowTime;
	if (!config.AutoPlayFlag && (cd.IsTja() || cd.IsTmg())) {
		// 打面は、押した時刻まで進めてから叩く (ゲーム処理は、画面の更新や描く処理を待って、押した後に回ってくるため)。
		// 押した順に、同時に押したものも全部判定する
		ctx_.keys.ForEachPress(ctx_.input, [&](DrumPad pad, std::int64_t pressedNs) {
			double time = now;
			if (config.JudgeByPressTime && !wasAuto) { // (オートを切ったティックでは、切った時刻より前に叩いたことにしない)
				const double pressed = cd.NowClock.At(pressedNs);
				if (pressed > now) { return; } // (#FORCEEND の後に押した)
				time = (std::max)(pressed, (std::min)(play_->steppedTo, now));
			}
			AdvanceTo(time);
			PerfMeter::Scope measure(perf.judge);
			play_->Hit(pad);
			ctx_.record.CaptureHit(time, pad); // 演奏データに記録する
		});
	}
	AdvanceTo(now);

	if (config.AutoPlayFlag) {
		PerfMeter::Scope measure(perf.judge);
		play_->AutoHit();
		const double ahead = cd.NowTime + AutoSounds::kAhead * cd.PlaySpeed;
		play_->PlanAutoSounds(cd.ForceEndTime(ahead, play_->from).value_or(ahead)); // (#FORCEEND から後は叩かない)
	}
}

void PlayingScene::AdvanceTo(double time) {
	ctx_.session.chart.NowTime = time;
	ctx_.session.anim[Anim::NowTime] = time;
	ApplyChartSeVolume(time);
	play_->Advance(ctx_.config.AutoPlayFlag);
	play_->steppedTo = time;
}

// ------------------------------------------------------------
// 録画
// ------------------------------------------------------------

void PlayingScene::BeginRecording() {
	ChartData& cd = ctx_.session.chart;
	RecordState& record = ctx_.record;
	// 譜面制作モードでは記録も録画もしない (/Record auto の予約は次の普通の演奏まで残す)
	if (cd.ChartCreateMode) { return; }

	// 演奏データの書き出し (/Record で読み直した) か、その場の書き出し (/Record auto・/Record ignore) か
	const char* source = ""; // 何を書き出すか (進み具合に出す)
	auto next = std::make_unique<Export>(ctx_.lang);
	std::optional<Replay> replay;
	if (record.ExportPending()) {
		replay = record.TakeExport(cd.SourcePath, cd.ParseSeed);
		if (!replay) {
			// (普通の演奏として続けない: 書き出しのために変えた設定のままになる。設定は選曲画面へ入るときに戻る)
			record.lastResult = ctx_.lang.Tr("読み込んだ譜面が演奏データと違うので、書き出しを取り消しました");
			Dialog::Show(record.lastResult, ctx_.lang.Tr("録画"), Dialog::Icon::Error);
			ctx_.input.BlockNewPresses();
			LeaveToSongSelect();
			return;
		}
	}
	if (replay) {
		next->replay = std::move(*replay);
		next->fromReplay = true;
		next->autoPlaying = next->replay.autoAtStart;
		source = TrKey("演奏データから");
	}
	else if (const RecordState::Reservation reserved = record.TakeReservation(); reserved != RecordState::Reservation::None) {
		// (演奏データは空: ignore はオート演奏も切るので、何も叩かれない)
		next->autoPlaying = reserved == RecordState::Reservation::Auto;
		source = next->autoPlaying ? TrKey("オート演奏") : TrKey("何も叩かない");
	}
	else {
		// 普通の演奏: 叩いた入力を記録する (曲が終わったら Replays/last.tmgreplay に保存する)
		Replay header;
		header.title = cd.Title;
		header.chartPath = cd.SourcePath;
		header.fromDrag = cd.SourceFromDrag;
		header.course = cd.SourceCourse;
		header.seed = cd.ParseSeed;
		header.date = Replay::Now("%Y-%m-%d %H:%M:%S");
		header.autoAtStart = ctx_.config.AutoPlayFlag;
		header.settings = Replay::SettingsOf(ctx_.config, cd.Environment);
		record.BeginCapture(std::move(header), ctx_.frameInput.Held());
		return;
	}

	// 動画には SongOffset を入れない (遊ぶ人の環境での、曲と譜面の聞こえ方・見え方のずれを合わせる設定なので)。
	// 譜面の時刻 (音符と、演奏データの叩いた時刻) は動かさず、曲の頭を同じだけずらす: 判定は演奏したときのまま、
	// SongOffset を 0 にして読み込んだのと同じ合い方になる
	cd.BlankTime += ctx_.config.SongOffsetSec();
	RecordSession& recorder = next->recorder;
	if (!recorder.Begin(ctx_.config, ctx_.encoders.Resolve(ctx_.config), ctx_.skin, cd, source)) {
		record.lastResult = recorder.Message();
		Dialog::Show(record.lastResult, ctx_.lang.Tr("録画"), Dialog::Icon::Error);
		ctx_.input.BlockNewPresses();
		LeaveToSongSelect();
		return;
	}
	if (next->fromReplay && !next->replay.chartHash.empty() && next->replay.chartHash != Replay::HashOf(cd.SourcePath)) {
		recorder.AppendMessage(ctx_.lang.Tr("  (注意: 譜面ファイルが演奏したときから変わっています)"));
	}
	export_ = std::move(next);
	ctx_.frameInput.BeginReplay(); // (書き出しの間に押したキーは、スキンに見せない)
	ApplyReplayKeys(0);
	ctx_.frameInput.BeginFrame(true); // (時刻 0 のものは、押したまま演奏に入ったもの。「押した」ことにはしない)
	export_->last = -recorder.Tick(); // 最初のゲーム処理は時刻 0
	cd.Song.sound.Stop();                // 曲は鳴らさない (音声は後で混ぜる)
	cd.NowClock.SetManual(0);            // 時計は書き出しが 1 フレームずつ進める
	ctx_.skin.SetSeLog(&recorder.Se()); // 効果音は鳴らさずに記録する
	record.lastResult = ctx_.lang.Tr("録画を書き出しています");
}

void PlayingScene::UpdateExport() {
	ChartData& cd = ctx_.session.chart;
	RecordSession& recorder = export_->recorder;
	switch (recorder.GetPhase()) {
	case RecordSession::Phase::Rendering: {
		if (ctx_.input.Triggered(Key::Escape)) {
			CancelExport();
			return;
		}
		// 次のフレームの時刻までゲーム処理を進める。演奏データの出来事 (叩いた・オートの切り替え) はその時刻ちょうどに起こす
		const double frameTime = recorder.NextFrameTime();
		const auto& events = export_->replay.events;
		double& last = export_->last;
		while (last < frameTime) {
			double next = last + recorder.Tick();
			if (export_->nextEvent < events.size() && events[export_->nextEvent].time > last) {
				next = (std::min)(next, events[export_->nextEvent].time);
			}
			next = (std::min)(next, frameTime);
			RunExportTick(next);
			last = next;
		}
		cd.NowClock.SetManual(frameTime);
		recorder.RenderFrame([this] { renderer_.Draw(); });
		return;
	}
	case RecordSession::Phase::Finishing:
		// 仕上げ (別スレッド) を待つ。Esc で取り消す (すぐ戻り、作りかけの動画と一時ファイルは消える)
		if (ctx_.input.Triggered(Key::Escape)) { CancelExport(); }
		return;
	case RecordSession::Phase::Done:
		// 保存先を少し見せてから結果画面へ
		if (!export_->hold.IsRunning()) {
			export_->hold.Start();
			// 演奏データから書き出したなら、曲が終わった時点の成績が演奏と同じか確かめる
			if (export_->fromReplay) {
				const Replay::Result& played = export_->replay.result;
				if (played == export_->result) {
					recorder.AppendMessage(ctx_.lang.Format("  (演奏と同じ成績: {0})", played.Describe(ctx_.lang)));
				}
				else {
					recorder.AppendMessage(ctx_.lang.Format("  (注意: 演奏と成績が違います。演奏 {0} / 録画 {1})", played.Describe(ctx_.lang), export_->result.Describe(ctx_.lang)));
				}
			}
			ctx_.record.lastResult = recorder.Message();
			ctx_.record.resultNote = recorder.Message();
			recorder.WriteHistory();
			ctx_.skin.SetSeLog(nullptr);
			cd.Song.sound.Reset();
		}
		if (export_->hold.Elapsed() > 2.5 || ctx_.input.Triggered(Key::Return) || ctx_.input.Triggered(Key::NumpadEnter) || ctx_.input.Triggered(Key::Escape)) {
			ctx_.scene.FadeTo(SceneId::Result);
		}
		return;
	case RecordSession::Phase::Failed:
		if (ctx_.record.lastResult != recorder.Message()) {
			ctx_.record.lastResult = recorder.Message();
			recorder.WriteHistory();
		}
		ctx_.skin.SetSeLog(nullptr);
		if (ctx_.input.Triggered(Key::Return) || ctx_.input.Triggered(Key::NumpadEnter) || ctx_.input.Triggered(Key::Escape)) {
			EndExport();
			LeaveToSongSelect();
		}
		return;
	default:
		return;
	}
}

void PlayingScene::EndExport() {
	ctx_.skin.SetSeLog(nullptr); // (効果音の記録は、書き出しと一緒に消える)
	export_.reset();
}

void PlayingScene::CancelExport() {
	EndExport();
	ctx_.record.lastResult = ctx_.lang.Tr("録画を中止しました");
	LeaveToSongSelect();
}

bool PlayingScene::ForEdit() const {
	return enteredForEdit_ || ctx_.session.chart.ChartCreateMode || (ctx_.config.ChartCreateMode && ctx_.editor.IsOpen());
}

void PlayingScene::ReloadForEdit() {
	ChartData& cd = ctx_.session.chart;
	cd.Song.sound.Stop();
	cd.ChartCreateMode = true;
	ctx_.scene.ChangeTo(SceneId::ChartLoad);
}

void PlayingScene::LeaveToSongSelect() {
	ctx_.session.chart.Song.sound.Reset();
	ctx_.scene.ChangeTo(SceneId::SongSelect);
}

// ------------------------------------------------------------
// 一時停止
// ------------------------------------------------------------

void PlayingScene::Pause() {
	ChartData& cd = ctx_.session.chart;
	// (譜面の時計を、止めた時刻のままにする: 描くノーツ・スキンの演奏の時計が止まる。続けるときに Start で動かし直す)
	cd.NowClock.SetManual(cd.NowClock.Now(ctx_.config.FrameCountTimer, ctx_.config.FastDrawRate));
	cd.Song.sound.Stop();
	play_->CancelAutoSounds();
	ctx_.session.pause.open = true;
	ctx_.session.pause.cursor = 0;
}

void PlayingScene::UpdatePause() {
	KeyboardInput& input = ctx_.input;
	const KeyConfig& keys = ctx_.keys;
	using PauseMenu = PlaySession::PauseMenu;
	int& cursor = ctx_.session.pause.cursor;
	if (input.Triggered(Key::Up) || keys.FirstTriggered(input, { DrumPad::LeftKa })) {
		cursor = (cursor + PauseMenu::ItemCount - 1) % PauseMenu::ItemCount;
		ctx_.skin.PlaySe(SoundID::GAME_SOUND_KA);
	}
	if (input.Triggered(Key::Down) || keys.FirstTriggered(input, { DrumPad::RightKa })) {
		cursor = (cursor + 1) % PauseMenu::ItemCount;
		ctx_.skin.PlaySe(SoundID::GAME_SOUND_KA);
	}
	if (input.Triggered(Key::Escape)) { // (もう一度 Esc: 続ける)
		ChoosePause(0);
		return;
	}
	if (input.Triggered(Key::Return) || input.Triggered(Key::NumpadEnter) || input.Triggered(Key::Space) ||
		keys.FirstTriggered(input, { DrumPad::LeftDon, DrumPad::RightDon })) {
		ctx_.skin.PlaySe(SoundID::GAME_SOUND_DON);
		ChoosePause(cursor);
		return;
	}
	// マウス: スキンが clickable(…, "pause", 番号) にした項目を押すと、選ぶ (選んでいる項目なら決める)
	for (const auto& click : ctx_.mouse.Presses()) {
		if (!(click.button & Mouse::Left)) { continue; }
		const std::optional<ClickArea> area = ctx_.elements.ClickAreaAt(SkinScreen::Pause, click.x, click.y);
		if (!area || area->kind != ClickArea::Kind::Pause) { continue; }
		if (area->value == cursor) {
			ctx_.skin.PlaySe(SoundID::GAME_SOUND_DON);
			ChoosePause(cursor);
			return;
		}
		cursor = area->value;
		ctx_.skin.PlaySe(SoundID::GAME_SOUND_KA);
	}
}

void PlayingScene::ChoosePause(int chosen) {
	KeyboardInput& input = ctx_.input;
	ctx_.session.pause.open = false;
	ChartData& cd = ctx_.session.chart;
	// (決めたキーを、演奏の打面や次の画面の操作として数えない。続けるときは、その後に押したキーはすぐに数える)
	if (chosen == 0) { input.LatchAllDown(); }
	else { input.BlockNewPresses(); }
	switch (chosen) {
	case 0:
		// 続ける: 止めた時刻から。曲は SongSync が時計の位置から鳴らし直す
		cd.NowClock.Start(cd.PlaySpeed, cd.NowClock.Now()); // (止めている間の時計は、止めた時刻を返す)
		cd.Song.sound.Stop();
		ctx_.session.songSync = SongSync();
		break;
	case 1: Restart(); break;
	default: LeaveToSongSelect(); break;
	}
}

void PlayingScene::Restart() {
	const ChartData& cd = ctx_.session.chart;
	// 読み込み画面で、同じ譜面・同じコースを読み直す (落とした譜面は、そのパスで)
	ctx_.selection.course = cd.SourceCourse;
	ctx_.dragFilePath = cd.SourceFromDrag ? cd.SourcePath : std::string();
	ctx_.session.chart.Song.sound.Stop();
	ctx_.scene.ChangeTo(SceneId::ChartLoad);
}

void PlayingScene::DrawPause() {
	// スキンに一時停止の画面 (skinconfig.json の "Pause") があれば、それで描く (演奏画面の上に)
	if (ctx_.skin.Elems(SkinScreen::Pause)) {
		ctx_.elements.Draw(SkinScreen::Pause);
		return;
	}
	const int w = ctx_.skin.ScreenX, h = ctx_.skin.ScreenY;
	const double unit = h / 720.0;
	const int size = (std::max)(16, (int)std::lround(30 * unit));
	if (!pauseFont_) { pauseFont_ = Font::Create("", size, 6, 0); }
	const gfx::StateScope scope;
	gfx::SetBlend(gfx::Blend::Alpha, 170);
	gfx::DrawBox(0, 0, w, h, Rgb(0, 0, 0));
	gfx::SetBlend(gfx::Blend::Normal);
	const Localization& lang = ctx_.lang;
	const std::string items[3] = { lang.Tr("続ける"), lang.Tr("やり直す"), lang.Tr("選曲画面へ") };
	const int rowHeight = (int)std::lround(56 * unit), boxWidth = (int)std::lround(360 * unit);
	const int top = h / 2 - rowHeight * 2;
	const std::string title = lang.Tr("一時停止");
	pauseFont_.Draw((float)((w - pauseFont_.Width(title)) / 2), (float)(top - rowHeight / 2), title, Rgb(255, 255, 255));
	for (int i = 0; i < 3; ++i) {
		const int y = top + rowHeight * (i + 1);
		const bool selected = i == ctx_.session.pause.cursor;
		gfx::DrawBox((w - boxWidth) / 2, y, (w + boxWidth) / 2, y + rowHeight - (int)std::lround(8 * unit), selected ? Rgb(61, 110, 201) : Rgb(52, 54, 60));
		pauseFont_.Draw((float)((w - pauseFont_.Width(items[i])) / 2), (float)(y + (rowHeight - (int)std::lround(8 * unit) - size) / 2), items[i], Rgb(240, 240, 244));
	}
	const std::string hint = lang.Tr("↑↓・カッ: 選ぶ    Enter・Space・ドン: 決める    Esc: 続ける");
	LabelText::Draw((float)((w - gfx::StringWidth(hint)) / 2), (float)(top + rowHeight * 4 + rowHeight / 2), Rgb(220, 220, 226), Rgb(0, 0, 0), 0, hint);
}

// 書き出しのゲーム処理 1 回分 (UpdatePlayMode と同じ順序。曲は鳴らさず、鳴っているはずかどうかだけを見る)
void PlayingScene::RunExportTick(double now) {
	ChartData& cd = ctx_.session.chart;
	cd.NowTime = now;
	ctx_.session.anim[Anim::NowTime] = now;
	RecordSession& recorder = export_->recorder;
	recorder.Se().SetNow(now);
	ApplyReplayMouse(now);
	ApplyReplayKeys(now);

	const bool songPlaying = recorder.UpdateSong(cd.BlankTime, now);
	// 曲の終了: 録画に曲が入るなら鳴り終わったとき、入らないなら譜面の時刻 (演奏中と同じ。RecordSession は曲の長さが分かるときだけ曲を鳴らす)
	// (書き出しは時計を 1 ティックずつ進めるので、曲の頭を過ぎた最初のティックで必ず鳴り始める)
	// .tmg の #FORCEEND を過ぎたときも (演奏中と同じく、曲を止めて、その後は判定を進めない)
	const std::optional<double> forceEndTime = play_->forceEnded ? std::nullopt : cd.ForceEndTime(now, play_->from);
	if (forceEndTime) { // (演奏中と同じく、その時刻までは進める)
		cd.NowTime = *forceEndTime;
		StepExport();
		cd.NowTime = now;
	}
	const bool forceEnd = play_->forceEnded || forceEndTime.has_value();
	const bool songEnded = forceEnd || (recorder.HasSong() ? cd.BlankTime < now && !songPlaying : now >= play_->silentEndTime);
	if (songEnded && !recorder.Ended()) {
		// 曲の終了 (この後フェードアウトの分だけ書く)。演奏したときと比べるため、この時点の成績を覚えておく
		export_->result = ResultOf(cd);
		if (forceEnd) { recorder.StopSong(now); }
		recorder.MarkEnded();
	}
	if (forceEnd) {
		play_->forceEnded = true;
		return;
	}
	StepExport();
	cd.ClampSoul(); // SceneDirector がゲーム処理 1 回ごとにしていること
}

void PlayingScene::StepExport() {
	const double now = ctx_.session.chart.NowTime;
	ApplyChartSeVolume(now);
	bool& autoPlaying = export_->autoPlaying;
	play_->Advance(autoPlaying);
	// 演奏データの出来事: 演奏中と同じく、オート演奏の切り替えはそのティックの判定から効き、叩いた打面はオートでない間だけある
	const auto& events = export_->replay.events;
	while (export_->nextEvent < events.size() && events[export_->nextEvent].time <= now) {
		const Replay::Event& event = events[export_->nextEvent++];
		switch (event.kind) {
		case Replay::Event::Kind::AutoOn: autoPlaying = true; break;
		case Replay::Event::Kind::AutoOff:
			if (autoPlaying) { play_->AutoHit(); } // (切った時刻までは、オートが叩く: RecordState::CaptureAutoPlay)
			autoPlaying = false;
			break;
		case Replay::Event::Kind::Hit: play_->Hit(event.pad); break;
		}
	}
	if (autoPlaying) { play_->AutoHit(); }
}

void PlayingScene::ApplyReplayMouse(double time) {
	const auto& moves = export_->replay.mouse;
	size_t& current = export_->mouse;
	if (moves.empty()) { return; } // (マウスを記録する前の演奏データ・/Record auto: 実際のマウスのまま)
	while (current + 1 < moves.size() && moves[current + 1].time <= time) { ++current; }
	ctx_.mouse.SetReplayPosition(moves[current].x, moves[current].y);
}

void PlayingScene::ApplyReplayKeys(double time) {
	const auto& keys = export_->replay.keys;
	size_t& next = export_->nextKey;
	for (; next < keys.size() && keys[next].time <= time; ++next) { ctx_.frameInput.Set(keys[next].index, keys[next].down); }
}

void PlayingScene::ApplyChartSeVolume(double time) {
	const ChartData& cd = ctx_.session.chart;
	const double percent = ctx_.config.ChartHeaderSound ? cd.SeVolumeAt(time) : cd.HeaderSeVolume;
	if (play_->seVolume == percent) { return; }
	play_->seVolume = percent;
	ChartSetup::ApplySeVolume(ctx_.config, ctx_.skin, percent);
}

Replay::Result PlayingScene::ResultOf(const ChartData& chart) const {
	Replay::Result result;
	result.score = chart.Score;
	result.good = chart.Good;
	result.ok = chart.Ok;
	result.bad = chart.Bad;
	result.roll = chart.Roll;
	result.combo = chart.Combo; // (最後のコンボ数。以前の演奏データと比べられるように)
	result.maxCombo = ctx_.session.maxCombo;
	return result;
}

} // namespace tmg
