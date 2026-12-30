#include "App/SceneDirector.h"
#include "App/ChartSetup.h"
#include "App/SettingActions.h"
#include "App/SkinLoading.h"
#include "Chart/ChartSource.h"
#include "Core/Dialog.h"
#include "Render/LabelText.h"
#include "Util/Encoding.h"
#include "Util/Text.h"

namespace tmg {

namespace {

std::int64_t NextDrawTick(std::int64_t now, std::int64_t previous, std::int64_t vblank,
	std::int64_t period, double drawRate) {
	// VSync の推定値が少し動いた場合にも、同じ画面更新で 2 回描かない。
	const auto after = (std::max)(now, previous + period / 2);
	const auto phase = vblank + (std::int64_t)std::llround(drawRate * period);
	const auto elapsed = (after - phase) % period;
	return after + (elapsed < 0 ? -elapsed : period - elapsed);
}

// 時刻はすべて ns (sys::NowNs。std::chrono::steady_clock)
std::int64_t NextFastDrawTick(std::int64_t now, std::int64_t previous, double drawRate) {
	const int refresh = sys::RefreshRate();
	auto period = (std::max)(std::int64_t{1}, std::int64_t{1000000000} / (refresh > 0 ? refresh : 60));
	std::int64_t vblank = 0; // 垂直同期の時刻を取れない画面では、表示のリフレッシュレートだけで描く時刻を決める
	// Windows: DWM の垂直同期の時刻 (Windows 以外は取れない)
	std::int64_t measuredVBlank = 0, measuredPeriod = 0;
	if (sys::LastVBlank(measuredVBlank, measuredPeriod) && std::abs(measuredPeriod - period) <= period / 100) {
		period = measuredPeriod;
		vblank = measuredVBlank;
	}
	return NextDrawTick(now, previous, vblank, period, drawRate);
}

// 高速入力で、描く時刻を待つ間の眠り方
constexpr std::int64_t kAwakeNs = 1'000'000; // 描く時刻のこれだけ前からは、眠らずに待つ (起きるのが遅れても、描く時刻に遅れないように)
constexpr std::int64_t kNapNs = 2'000'000;   // 続けて眠る長さ (オートが叩く・見逃しを数えるなどは、キーが来なくても進める)

} // namespace

// ============================================================
// SceneDirector
// ============================================================

SceneDirector::SceneDirector(GameContext& ctx)
	: ctx_(ctx),
	console_(ctx, [this] { return songSelect_.SelectedFolder(); }),
	title_(ctx),
	songSelect_(ctx),
	chartLoad_(ctx),
	playing_(ctx),
	result_(ctx),
	config_(ctx) {
}

Scene& SceneDirector::SceneOf(SceneId id) {
	switch (id) {
	case SceneId::Title:      return title_;
	case SceneId::SongSelect: return songSelect_;
	case SceneId::ChartLoad:  return chartLoad_;
	case SceneId::Playing:    return playing_;
	case SceneId::Result:     return result_;
	case SceneId::Config:     return config_;
	default:                  return title_;
	}
}

void SceneDirector::Run() {
	gfx::SetFilter(gfx::Filter::Bilinear);
	ctx_.loopMeter.Start();
	if (const char* path = std::getenv("TMG_FRAME_LOG")) { frameLog_.reset(std::fopen(path, "w")); }

	std::int64_t nextDraw = 0;
	// ウィンドウをタイトルバーでつかんで動かしている間も、ゲームを止めない (その間は PumpEvents から戻らないので、その中で進める)
	sys::SetModalFrame([this] {
		if (ctx_.scene.Is(SceneId::End)) { return; }
		ctx_.loopMeter.BeginStep();
		Proc();
		ctx_.loopMeter.EndStep();
		DrawFrame();
	});
	class ModalFrameScope {
	public:
		~ModalFrameScope() { sys::SetModalFrame(nullptr); } // (例外で抜けたときも、この画面の処理を残さない)
	} modalFrameScope;

	for (;;) {
		ctx_.loopMeter.BeginStep();
		if (!sys::PumpEvents(true)) {
			// ウィンドウを閉じる操作: 譜面エディターに保存していない変更があれば、終わる前に確かめる。
			// (閉じる操作は先に取り消しておく: 覚えたままだと、確かめるダイアログがすぐ閉じてしまう。やめたら、そのまま続ける)
			sys::ClearQuitRequest();
			if (ctx_.editor.ConfirmQuit()) { break; }
			ctx_.input.BlockNewPresses();
			continue;
		}
		if (ctx_.scene.Is(SceneId::End)) { break; }

		Proc();
		ctx_.loopMeter.EndStep();

		// FastInput のときは、画面更新の合間もこのスレッドで入力と判定を処理する (キーなどが来るまで眠って待つ。来たらすぐに起きる)。
		const std::int64_t scheduled = nextDraw;
		// 録画のコマを作っている間も同じ (画面の更新を待たずに次々と作り、画面に見せるのは更新ごとに 1 回。眠らない)
		if (ctx_.config.UsesFastInputPacing() || playing_.IsRenderingExport()) {
			const std::int64_t now = sys::NowNs();
			if (now < nextDraw) {
				if (!playing_.IsRenderingExport()) { sys::WaitForEvents((std::min)(nextDraw - kAwakeNs, now + kNapNs)); }
				continue;
			}
			nextDraw = NextFastDrawTick(now, nextDraw, ctx_.config.FastDrawRate);
		}
		else {
			nextDraw = 0; // VSync を待つ設定なら、待機は gfx::Present に任せる。
		}
		if (ctx_.config.FrameCountTimer) {
			// (FrameCountTimer は VSync を待って測った時刻で数えるので、演奏の前から測り始めておく。最初に呼んだときに始まる)
			std::int64_t vblank = 0, period = 0;
			sys::MeasuredVBlank(vblank, period);
		}
		const std::int64_t start = frameLog_ ? sys::NowNs() : 0;
		DrawFrame();
		if (frameLog_) { LogFrame(scheduled, start); }
	}

	// 再起動を頼まれたまま終わるとき (演奏中・書き出し中に /Restart を打ってから、ウィンドウを閉じたなど) も、起動し直す
	if (ctx_.restartRequested) { PrepareRestart(); }
	ctx_.scene.ForceChangeTo(SceneId::End);
}

// ============================================================
// ゲーム処理
// ============================================================

void SceneDirector::Proc() {
	ctx_.input.Poll();
	ctx_.mouse.Poll();
	// 画面の下の知らせをクリック: その知らせを閉じる (そのクリックは画面に渡さない。押すと何かする知らせなら、それをする)
	for (const auto& click : ctx_.mouse.Presses()) {
		if (!(click.button & Mouse::Left)) { continue; }
		if (const std::optional<std::string> action = sys::DismissNoticeAt(click.x, click.y)) {
			ctx_.mouse.MuteThisTick();
			RunNoticeAction(*action);
			break;
		}
	}
	PollUpdater();
	PollRestart();
	// 設定 SongFolders を変えた: 曲の一覧を読み直す (読み込み中・演奏中は、選曲画面などに戻ってから。設定画面にいる間は、閉じてから)。
	// 画面を切り替えている途中なら、切り替えの黒い間に読み直す (UpdateTransition。フェードインの動きが消えないように)
	// (起動してすぐに開く譜面があれば、それを開いてから)
	if (ctx_.songsReloadRequested && pendingOpen_.empty() && !ctx_.scene.IsTransitioning() && SongsReloadAllowedIn(ctx_.scene.Current())) {
		ctx_.songsReloadRequested = false;
		ReloadSongs();
	}
	// 設定 SkinFolderName・スキンの設定を変えた: スキンを読み直す (譜面の読み込み中は、読み終わってから。読み込みのスレッドがスキンの寸法を読んでいる。
	// 設定画面で ←→ を押し続けて数を変えている間も、離してから 1 回だけ)
	const bool changingByKeys = ctx_.scene.Is(SceneId::Config) && (ctx_.input.IsDown(Key::Left) || ctx_.input.IsDown(Key::Right));
	if (ctx_.skinReloadRequested && !ctx_.scene.IsTransitioning() && !ctx_.scene.Is(SceneId::ChartLoad) && !changingByKeys) {
		ctx_.skinReloadRequested = false;
		ReloadSkin();
	}

	// 画面がすべてのキーを受け取りたいとき (設定画面のキー割り当て待ち・値の入力中) は、
	// 「/」コマンドもショートカットキーも反応させない (押したキーをそのまま画面に渡す)
	const bool sceneCapturesKeys = ctx_.scene.Current() != SceneId::End && SceneOf(ctx_.scene.Current()).CapturesAllKeys();
	const bool exporting = IsExporting();

	// "/" コマンド入力中もロジック (判定・ノーツの進行など) は止めない。
	// 打っている文字でゲームが反応しないように、ゲーム側からは入力が無いように見せる
	if (!sceneCapturesKeys && console_.Update(exporting)) {
		ctx_.input.MuteThisTick();
		ctx_.mouse.MuteThisTick();
	}
	ctx_.frameInput.Collect(ctx_.input, ctx_.mouse); // (コマンドの入力が使ったものは、スキンにも見せない)

	// フェード中もロジックは止めない (旧実装ではフェードの間ロジックスレッドが止まっていた)
	UpdateTransition();

	if (!sceneCapturesKeys && !exporting) { HandleShortcutKeys(); }
	if (!ctx_.scene.IsTransitioning()) {
		// 落とされたファイルと、譜面エディターのエクスプローラーの「この譜面を読み込む」は、読み込み中・書き出し中は待つ
		// (途中で開くと、後の別の読み込みがそのファイルになったり、書き出しのための設定のまま別の譜面を演奏したりする)
		const auto canOpen = [&] { return !ctx_.scene.Is(SceneId::ChartLoad) && !IsExporting(); };
		if (canOpen()) { HandleDroppedFile(); }
		std::string path;
		int course = 0;
		if (canOpen() && ctx_.editor.TakeLoadRequest(path, course)) { OpenChartFile(path, course); }
	}
	EnterCurrentScene();
	// (テスト: TMG_TEST_COMMAND があれば、選曲画面に来たら 1 回だけ実行する)
	if (!testCommandDone_ && ctx_.scene.Is(SceneId::SongSelect) && !ctx_.scene.IsTransitioning()) {
		testCommandDone_ = true;
		if (const char* command = std::getenv("TMG_TEST_COMMAND")) { console_.Run(command); }
	}

	const SceneId before = ctx_.scene.Current();
	if (before == SceneId::End) { return; }
	SceneOf(before).Update();

	if (auto request = ctx_.scene.TakeFadeRequest()) {
		ctx_.fade.StartFadeOut();
		ctx_.scene.BeginTransition(*request);
	}
	const SceneId after = ctx_.scene.Current();
	if (after != before) {
		OnSceneChanged(after);
	}
	// 切り替えた画面はすぐに OnEnter しておく (次の描画が OnEnter 前の画面にならないように)
	EnterCurrentScene();

	ctx_.session.chart.ClampSoul();
	ctx_.editor.Update(); // (起動時の --editor: 譜面を読み込み終えたら開く)
}

// 今の画面に入ったばかりなら、前の画面の OnExit と今の画面の OnEnter を呼ぶ
void SceneDirector::EnterCurrentScene() {
	const SceneId current = ctx_.scene.Current();
	if (current == enteredScene_ || current == SceneId::End) { return; }
	if (enteredScene_ != SceneId::End) { SceneOf(enteredScene_).OnExit(); }
	enteredScene_ = current;
	FitScreen();
	sys::Log("scene: " + std::string(SceneName(current)));
	// 演奏データの書き出しのために変えた設定は、書き出しが終わったら (読み込み画面・演奏画面以外へ入ったら) 元に戻す。
	// (画面は OnEnter の中でも変わる (録画を始められなかったときなど) ので、どの入り方でも通るここで戻す)
	if (current != SceneId::ChartLoad && current != SceneId::Playing && ctx_.record.RestoreSettings(ctx_.config)) {
		ctx_.skin.ApplySePlaySpeed(ctx_.config.SePlaySpeed());
	}
	// 譜面エディターを閉じた後も映していた譜面から離れた: 譜面制作モードを切る
	if (current != SceneId::ChartLoad && current != SceneId::Playing) { ctx_.EndCreateModeAfterEditor(); }
	// 譜面が決めたスキン (SKIN:) は、読み込み・演奏・結果の画面の間だけ。ほかの画面に入ったら、設定のスキンに戻す
	if (current != SceneId::ChartLoad && current != SceneId::Playing && current != SceneId::Result && !ctx_.chartSkin.empty()) {
		ctx_.chartSkin.clear();
		if (ctx_.skin.FolderName() != SkinLoading::Wanted(ctx_)) { ReloadSkin(); }
	}
	// 譜面が決めた効果音の音量 (SEVOL:・#CHANGESEVOL) も、その間だけ
	if (current != SceneId::ChartLoad && current != SceneId::Playing && current != SceneId::Result) { ctx_.skin.SetSeVolume(ctx_.config.SeVolume255()); }
	SceneOf(current).OnEnter();
}

// 自動更新の知らせ。演奏中・読み込み中・書き出し中は出さない (選曲画面などに戻ってから)
void SceneDirector::PollUpdater() {
	const SceneId scene = ctx_.scene.Current();
	if (scene == SceneId::ChartLoad || scene == SceneId::Playing || scene == SceneId::End || IsExporting()) { return; }
	Updater& updater = ctx_.updater;
	const Localization& lang = ctx_.lang;
	while (std::optional<Updater::Event> event = updater.TakeEvent()) {
		const std::string& version = event->release.version;
		const std::string problem = lang.Format(event->problem, event->detail);
		switch (event->kind) {
		case Updater::EventKind::Found:
			// (/Update restart で頼まれていれば、知らせずにダウンロードする)
			if (updater.RestartRequested() && updater.Download()) { break; }
			sys::PostNotice(lang.Format("新しい版 {0} があります (今は {1})。ここを押すと更新します (/Update でも)", version, updater.CurrentVersion()),
				"Update", sys::MessageKind::Information, std::string(UpdateAction));
			break;
		case Updater::EventKind::UpToDate:
			updater.CancelRestart();
			console_.ShowMessage(lang.Format("今の版 {0} が最新です", updater.CurrentVersion()));
			break;
		case Updater::EventKind::CheckFailed:
			updater.CancelRestart();
			console_.ShowMessage(lang.Format("新しい版を確かめられませんでした: {0}", problem));
			break;
		case Updater::EventKind::Ready:
			if (updater.RestartRequested()) { break; } // (すぐ再起動する)
			sys::PostNotice(lang.Format("{0} の準備ができました。ここを押すと、ゲームを再起動して入れ替えます (このまま終えても、終えるときに入れ替えます)", version),
				"Update", sys::MessageKind::Information, std::string(RestartAction));
			break;
		case Updater::EventKind::DownloadFailed:
			updater.CancelRestart();
			sys::PostNotice(lang.Format("新しい版をダウンロードできませんでした: {0}", problem), "Update", sys::MessageKind::Error);
			break;
		case Updater::EventKind::Installed:
			sys::PostNotice(lang.Format("{0} に更新しました", version), "Update", sys::MessageKind::Information);
			break;
		case Updater::EventKind::InstallFailed:
			sys::PostNotice(lang.Format("{0} に更新できませんでした (前の版のままです): {1}", version, problem), "Update", sys::MessageKind::Error);
			break;
		}
	}
	// 再起動して入れ替えるよう頼まれていて、準備ができた: 終える (入れ替えと起動は Application::Shutdown)
	if (updater.WantsRestart() && !ctx_.scene.IsTransitioning()) {
		if (ctx_.editor.ConfirmQuit()) { ctx_.scene.FadeTo(SceneId::End); }
		else { updater.CancelRestart(); }
	}
}

void SceneDirector::PollRestart() {
	if (!ctx_.restartRequested || ctx_.scene.IsTransitioning()) { return; }
	const SceneId scene = ctx_.scene.Current();
	if (scene == SceneId::ChartLoad || scene == SceneId::Playing || scene == SceneId::End || IsExporting()) { return; }
	ctx_.restartRequested = false;
	if (!ctx_.editor.ConfirmQuit()) { return; } // (譜面エディターの保存していない変更を捨てないなら、やめる)
	std::string notice;
	if (!SettingActions::Save(ctx_, notice)) {
		console_.ShowMessage(ctx_.lang.Format("設定を保存できなかったので、再起動しません: {0}", notice));
		return;
	}
	sys::Log("restart");
	ctx_.restartOnExit = true;
	ctx_.scene.FadeTo(SceneId::End);
}

void SceneDirector::PrepareRestart() {
	ctx_.restartRequested = false;
	ctx_.record.RestoreSettings(ctx_.config); // (書き出し中に終わるなら、演奏データの値にしていた設定を戻してから保存する)
	std::string notice;
	if (!SettingActions::Save(ctx_, notice)) { sys::Log("restart: settings not saved: " + notice); }
	sys::Log("restart");
	ctx_.restartOnExit = true;
}

void SceneDirector::RunNoticeAction(const std::string& action) {
	Updater& updater = ctx_.updater;
	const Localization& lang = ctx_.lang;
	if (action == UpdateAction) {
		const std::optional<Updater::Release> release = updater.FoundRelease();
		if (!release || updater.CurrentStage() != Updater::Stage::Found) { return; }
		const std::string text = lang.Format("{0} に更新しますか？ ({1})\nダウンロードして、ゲームを終えるときに入れ替えます。Songs・config.json・自分で入れたスキンはそのままです。\n\n{2}",
			release->version, release->SizeText(), release->Summary());
		if (Dialog::Confirm(text, "Update", lang) && updater.Download()) {
			console_.ShowMessage(lang.Format("{0} をダウンロードしています ({1})。終わったら知らせます", release->version, release->SizeText()));
		}
	}
	else if (action == SettingActions::RelaunchAction) {
		if (Dialog::Confirm(lang.Tr("ゲームを再起動しますか？ (今の設定を保存してから再起動します)"), "Restart", lang)) { ctx_.restartRequested = true; }
	}
	else if (action == RestartAction) {
		if (updater.CurrentStage() == Updater::Stage::Ready && Dialog::Confirm(lang.Tr("ゲームを再起動して、新しい版に入れ替えますか？"), "Update", lang)) {
			updater.RequestRestart();
		}
	}
}

// フェードアウト → 画面切り替え → (必要なら) フェードイン
// フェード中も各画面の Update は動き続ける。フェードアウト中は SceneState が次の画面への切り替え要求を無視する
void SceneDirector::UpdateTransition() {
	if (!ctx_.scene.IsTransitioning() || ctx_.fade.IsActive()) { return; }
	// 曲の一覧の読み直しを待っていれば、画面が黒い今のうちに (切り替えた先の画面が、新しい一覧で始まるように)
	if (ctx_.songsReloadRequested && SongsReloadAllowedIn(*ctx_.scene.TransitionTarget())) {
		ctx_.songsReloadRequested = false;
		ReloadSongs();
	}
	OnSceneChanged(ctx_.scene.FinishTransition());
	EnterCurrentScene();
}

// ショートカットキー (割り当ては config.json の "KeyConfig"。設定画面・/Shortcut で変えられる)
// 文字入力中 (「/」コマンド・設定画面の値の入力) と設定画面では反応しない。
// 録画の書き出し中は呼ばない (書き出しの途中で設定が変わらないように)
void SceneDirector::HandleShortcutKeys() {
	if (ctx_.scene.Is(SceneId::Config) || TextInput::AnyActive()) { return; }
	const KeyboardInput& input = ctx_.input;
	const KeyConfig& keys = ctx_.keys;
	GameConfig& config = ctx_.config;
	// (画面に印が無いので、切り替えたことを知らせる)
	if (keys.ShortcutTriggered(ShortcutId::AutoPlayFlag, input)) {
		config.AutoPlayFlag = !config.AutoPlayFlag;
		console_.ShowMessage(ctx_.lang.Tr(config.AutoPlayFlag ? TrKey("オート演奏: オン") : TrKey("オート演奏: オフ")));
	}
	if (keys.ShortcutTriggered(ShortcutId::DebugScreen, input)) { config.DebugScreen = !config.DebugScreen; }
	if (keys.ShortcutTriggered(ShortcutId::DebugBound, input)) { config.DebugBound = !config.DebugBound; }
	if (keys.ShortcutTriggered(ShortcutId::GridScreen, input)) { config.GridScreen = !config.GridScreen; }
	if (keys.ShortcutTriggered(ShortcutId::ChartCreateMode, input)) {
		ctx_.SetCreateMode(!config.ChartCreateMode);
		console_.ShowMessage(ctx_.lang.Tr(config.ChartCreateMode ? TrKey("譜面制作モード: オン (次に読み込む譜面から、止まった状態で開きます。成績と演奏データは残りません)") : TrKey("譜面制作モード: オフ")));
	}
	if (keys.ShortcutTriggered(ShortcutId::OpenEditor, input) && !ctx_.scene.Is(SceneId::SongSelect)) {
		// 譜面エディター (別のウィンドウ)。開けなければ理由を出す (選曲画面では、選んでいる譜面を読み込んで開く: SongSelectScene)
		if (std::string error = ctx_.editor.Open(); !error.empty()) { console_.ShowMessage(std::move(error)); }
	}
	if (keys.ShortcutTriggered(ShortcutId::ReloadSongs, input)) {
		// (演奏中・読み込み中は読み直さない: 読み直す間、曲が鳴ったまま画面が止まる。設定で頼まれた読み直しと同じ決まり)
		if (SongsReloadAllowedIn(ctx_.scene.Current())) { ReloadSongs(); }
		else { console_.ShowMessage(ctx_.lang.Tr("曲の一覧は、選曲画面で読み直せます")); }
	}
	if (keys.ShortcutTriggered(ShortcutId::ReloadSkin, input)) {
		// 譜面の読み込み中は読み直さない (読み込みのスレッドがスキンの画像の大きさ・画面の大きさを読んでいる)
		if (ctx_.scene.Is(SceneId::ChartLoad)) { console_.ShowMessage(ctx_.lang.Tr("譜面の読み込み中はスキンを読み直せません")); }
		else {
			// (変わっていない画像と音は使い回すので、大きさも更新時刻も同じまま差し替えたファイルは、続けて 2 回押すと読む)
			constexpr double kTwiceSeconds = 2;
			ReloadSkin(Clock::NowSec() - skinReloadKeyAt_ < kTwiceSeconds);
			skinReloadKeyAt_ = Clock::NowSec();
		}
	}
	if (keys.ShortcutTriggered(ShortcutId::ToggleFullscreen, input)) {
		// (設定画面で変えたときと同じ: 切り替えて、config.json に保存する)
		if (const SettingInfo* fullscreen = GameConfig::FindSetting("Fullscreen")) {
			console_.ShowMessage(SettingActions::Change(ctx_, *fullscreen, config.Fullscreen ? "false" : "true", true).message);
		}
	}
	if (keys.ShortcutTriggered(ShortcutId::ReloadConfig, input)) { console_.ShowMessage(SettingActions::Reload(ctx_)); }
	// OpenConfig (設定画面を開く) は選曲画面 (SongSelectScene) が見る
}

bool SceneDirector::IsExporting() const {
	return ctx_.record.OverridesSettings() || playing_.IsExporting();
}

// 今のスキン (譜面が決めたものがあればそれ、無ければ設定 SkinFolderName) を読み直す (SkinLoading::Load)。
// 動画を書き出している間は、書き出す動画の大きさが変わらないように、画面の大きさは前のままにする
void SceneDirector::ReloadSkin(bool rereadAll) {
	// (設定画面から: 読み込んでいる間はスキンの大きさにしておく。スキンのキャンバスの大きさが、画面の大きさで決まることがある。次に描くときに FitScreen が戻す)
	if (!IsExporting()) { sys::SetScreenSize(ctx_.skin.ScreenX, ctx_.skin.ScreenY); }
	SkinLoading::Load(ctx_, SkinLoading::Wanted(ctx_), IsExporting(), rereadAll);
	// (効果音は、設定の音量で読み込まれる: 演奏・結果の画面では、譜面が決めた音量に戻す。演奏中は、次の処理で #CHANGESEVOL も)
	if (ctx_.scene.Is(SceneId::Playing) || ctx_.scene.Is(SceneId::Result)) { ChartSetup::ApplySeVolume(ctx_.config, ctx_.skin, ctx_.session.chart.HeaderSeVolume); }
	playing_.OnSkinReloaded();
}

void SceneDirector::FitScreen() {
	int width = ctx_.skin.ScreenX, height = ctx_.skin.ScreenY;
	if (enteredScene_ != SceneId::End && SceneOf(enteredScene_).FillsWindow() && !sys::WindowPixels(width, height)) { return; } // (最小化している: 今のまま)
	if (std::pair(width, height) == refusedScreen_) { return; }
	if (!sys::SetScreenSize(width, height)) { refusedScreen_ = { width, height }; }
}

// 曲リストを読み直す。読み込み中は画面が止まるので、先にメッセージだけ表示しておく
bool SceneDirector::SongsReloadAllowedIn(SceneId scene) {
	return scene != SceneId::ChartLoad && scene != SceneId::Playing && scene != SceneId::Config && scene != SceneId::End;
}

void SceneDirector::ReloadSongs() {
	gfx::Clear();
	gfx::DrawString(0, 16, ctx_.lang.Tr("曲リスト読み込み中..."), Rgb(255, 255, 255));
	gfx::Present();
	std::this_thread::sleep_for(std::chrono::milliseconds(100));
	SongSelection& selection = ctx_.selection;
	const auto& oldSongs = ctx_.songs.Songs();
	std::string selectedPath;
	if (selection.songIndex >= 0 && selection.songIndex < (int)oldSongs.size()) {
		selectedPath = oldSongs[selection.songIndex].path;
	}
	ctx_.songs.Scan(ctx_.config.SongFolderPaths());
	const auto& newSongs = ctx_.songs.Songs();
	int newIndex = -1;
	for (int i = 0; i < (int)newSongs.size(); ++i) {
		if (newSongs[i].path == selectedPath && !selectedPath.empty()) { newIndex = i; break; }
	}
	if (newIndex < 0) { selection.choosingCourse = false; }
	selection.songIndex = newIndex < 0 ? 0 : newIndex;
	selection.course = std::clamp(selection.course, -1, SongData::kCourseCount - 1);
}

void SceneDirector::HandleDroppedFile() {
	if (!pendingOpen_.empty()) {
		const std::string path = std::move(pendingOpen_);
		pendingOpen_.clear();
		if (pendingCourse_) { OpenChartFile(path, *pendingCourse_); }
		else { OpenDropped(path); }
		return;
	}
	// 一度に複数落とされたときは最初の 1 つだけ開く
	const std::vector<std::string> files = sys::TakeDroppedFiles();
	if (files.empty()) { return; }
	OpenDropped(files.front());
}

// 難易度が 2 つ以上ある譜面なら、曲の一覧に足して (もうあればそれを使って)、選曲画面の難易度選択を開く。1 つだけなら、すぐに読み込む
void SceneDirector::OpenDropped(const std::string& path) {
	std::optional<SongData> song;
	// (譜面エディターで譜面を作っているときは、止めずに読み込む: 難易度は、エディターのメニューで選び直せる)
	const bool editing = ctx_.config.ChartCreateMode && ctx_.editor.IsOpen();
	if (!editing && ChartFormatOf(Encoding::ToPath(path)).has_value()) { song = ctx_.songs.ReadSong(path); }
	if (!song || song->CourseTotal() < 2) { // (読めない譜面は、読み込みがその訳を知らせる)
		OpenChartFile(path, CourseInfo::kDefaultCourse);
		return;
	}
	ctx_.EndCreateModeAfterEditor(); // (OpenChartFile と同じ)
	// 演奏していた譜面からは離れる (PlayingScene::LeaveToSongSelect と同じ。譜面制作モードの続きとして、前の譜面を読み直さないように)
	ctx_.session.chart.ChartCreateMode = false;
	ctx_.session.chart.Song.sound.Reset();
	ctx_.selection.openPath = ctx_.songs.AddDropped(std::move(*song));
	ctx_.scene.ChangeTo(SceneId::SongSelect);
}

// .tja / .tmg なら course のコースで読み込む (無ければ最後に書かれたコース。ChartLoader::SelectCourse)
// .tmgreplay (演奏データ) なら録画を書き出す (/Record 名前 と同じ)
void SceneDirector::OpenChartFile(const std::string& path, int course) {
	const std::filesystem::path filePath = Encoding::ToPath(path);
	if (Replay::IsReplayPath(filePath)) {
		std::string error;
		std::optional<Replay> replay = Replay::Load(Encoding::ToPath(path), error, ctx_.lang);
		if (!replay) {
			Dialog::Show(error, ctx_.lang.Tr("演奏データ"), Dialog::Icon::Error);
			ctx_.input.BlockNewPresses();
			return;
		}
		ctx_.record.RequestExport(std::move(*replay), ctx_.config);
		ctx_.scene.ChangeTo(SceneId::ChartLoad);
		return;
	}
	if (ChartFormatOf(filePath).has_value()) {
		ctx_.EndCreateModeAfterEditor(); // (エディターを閉じた後に別の譜面を開いたら、ふつうに演奏する)
		ctx_.dragFilePath = path;
		ctx_.selection.course = course;
		ctx_.scene.ChangeTo(SceneId::ChartLoad);
	}
	else {
		ctx_.dragFilePath = "";
	}
}

// 画面が切り替わった直後のフェードイン
void SceneDirector::OnSceneChanged(SceneId next) {
	switch (next) {
	case SceneId::Playing:
		// 譜面制作モードの停止中はフェードなし
		if (!ctx_.session.chart.ChartCreateMode) { ctx_.fade.StartFadeIn(); }
		else { ctx_.fade.Clear(); }
		break;
	case SceneId::ChartLoad:
	case SceneId::End:
		ctx_.fade.Clear(); // フェードアウトの黒を外して、そのまま見せる (旧実装どおりフェードインはしない)
		break;
	default:
		ctx_.fade.StartFadeIn();
		break;
	}
}

// ============================================================
// 描画
// ============================================================

void SceneDirector::DrawFrame() {
	const SceneId id = ctx_.scene.Current();
	if (id == SceneId::End) { return; }
	ctx_.loopMeter.AddFrame();
	FitScreen(); // (ウィンドウの大きさが変わった・スキンを読み直した)
	if (id == SceneId::SongSelect) {
		chartLoad_.RollTip();
	}
	SceneOf(id).Draw();
	input::SetCursorVisible(!ctx_.elements.TakeCursorHidden());
	// スキンの要素 (Lua) が動いているときのエラー
	if (auto message = ctx_.elements.TakeMessage()) { console_.ShowMessage(std::move(*message)); }

	DrawFadeOverlay();
	console_.Draw();
	sys::DrawNotices();
	if (ctx_.config.DebugScreen) { DrawDebugOverlay(); }

	gfx::Present();
	// 譜面エディターのウィンドウ (開いていれば。ゲームの画面を出した後に、別のウィンドウへ描く。
	// トランスフォームが、今出したゲームの画面を映せるように、次のフレームのために消す前に)
	ctx_.editor.Draw();
	gfx::Clear();
}

void SceneDirector::LogFrame(std::int64_t scheduled, std::int64_t start) {
	const std::int64_t end = sys::NowNs();
	std::int64_t vblank = 0, period = 0;
	sys::LastVBlank(vblank, period);
	const gfx::PresentTiming present = gfx::LastPresentTiming();
	const ChartClock& clock = ctx_.session.chart.NowClock;
	std::fprintf(frameLog_.get(), "%lld\t%lld\t%lld\t%lld\t%lld\t%d\t%lld\t%lld\t%.4f\t%lld\n", (long long)scheduled, (long long)start, (long long)end,
		(long long)vblank, (long long)period, present.shown ? 1 : 0, (long long)present.acquireNs, (long long)present.waitNs, clock.FrameDrift(), clock.FrameShift());
}

void SceneDirector::DrawFadeOverlay() {
	const double alpha = ctx_.fade.Alpha();
	if (alpha > 0) {
		gfx::SetBlend(gfx::Blend::Alpha, (int)alpha);
		gfx::DrawBox(0, 0, gfx::ScreenWidth(), gfx::ScreenHeight(), Rgb(0, 0, 0));
		gfx::SetBlend(gfx::Blend::Normal);
	}
}

// デバッグ表示 (DebugScreen のとき、どの画面でも右上に出す): FPS・ゲーム処理の回数・スキンの情報
void SceneDirector::DrawDebugOverlay() {
	// 毎フレーム描くので、文字列はスタック上の固定長バッファで組み立てる (ヒープを使わない)。
	// 数の書式はロケールに左右されない std::format (入りきらない分は切り捨てる)
	const int fps = (int)sys::Fps();
	std::array<std::array<char, 128>, 6> lines{};
	constexpr std::ptrdiff_t kMax = 127; // 終端の '\0' の分を残す (lines は 0 で初期化してある)
	std::format_to_n(lines[0].data(), kMax, "FPS:{}/{}/{}", fps, sys::RefreshRate(), fps - sys::RefreshRate());
	// (1 フレームに回せた回数・眠らずに 1 秒回し続けたときの回数・いちばん時間のかかった 1 回)
	std::format_to_n(lines[1].data(), kMax, "Proc:{}/frame max:{}/s longest:{:.3f}ms",
		std::lround(ctx_.loopMeter.StepsPerFrame()), std::lround(ctx_.loopMeter.StepsPerSecond()), ctx_.loopMeter.LongestStep() * 1000);
	std::format_to_n(lines[2].data(), kMax, "Skin:{}", ctx_.skin.Name);
	std::format_to_n(lines[3].data(), kMax, "Screen:{}x{}", gfx::ScreenWidth(), gfx::ScreenHeight());
	// 画面の出し方: VSync を待つ / 高速入力 (描く間隔をこちらで決める) / 待たない
	const char* present = sys::VSync() ? "vsync" : (sys::CallerPaces() ? "fastinput" : "free");
	const gfx::FrameCounts counts = gfx::LastFrameCounts();
	std::format_to_n(lines[4].data(), kMax, "GPU:{} {} draw:{} vtx:{}", gfx::DriverName(), present, counts.commands, counts.vertices);
	std::format_to_n(lines[5].data(), kMax, "Mem:{}MB", (int)std::lround(sys::MemoryMB()));
	int row = 0;
	for (const auto& line : lines) {
		const auto padded = debugPadder_.Pad(row, line.data()); // 数字の桁をそろえる (右寄せなので、文字の幅も変わらない)
		const int width = gfx::ConsoleStringWidth(padded.c_str());
		LabelText::Console((float)(gfx::ScreenWidth() - width), (float)(row * gfx::ConsoleLineHeight()), Rgb(255, 255, 255), Rgb(128, 128, 128), 128, padded.c_str());
		++row;
	}
}

} // namespace tmg
