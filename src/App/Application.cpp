#include "App/Application.h"
#include "App/GameContext.h"
#include "App/SceneDirector.h"
#include "Chart/ChartSource.h"
#include "Config/SettingsFile.h"
#include "Core/Dialog.h"
#include "Ui/UiFiles.h"
#include "Util/ChildProcess.h"
#include "Util/Encoding.h"
// resource.h は元の版と共有していて、コメントが Shift-JIS (このプロジェクトは /utf-8 でコンパイルする)。
// 使うのは IDI_ICON1 の値だけなので、文字コードの警告 (C4828) はここだけ止める
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4828)
#endif
#include "resource.h"
#ifdef _MSC_VER
#pragma warning(pop)
#endif

namespace tmg {

namespace {

// ゲームを起動し直す (再起動が要る設定を変えて、再起動を頼まれたとき。引数は渡さない)
void Relaunch() {
	// (テストのコマンド (TMG_TEST_COMMAND) は渡さない: /Restart を試すと、起動し直したゲームがまた再起動し続けるので)
#ifdef _WIN32
	_putenv_s("TMG_TEST_COMMAND", "");
#else
	unsetenv("TMG_TEST_COMMAND");
#endif
	const std::string exe = sys::ExecutablePath();
	if (exe.empty() || !ChildProcess::StartDetached({ exe })) { sys::Log("restart: cannot start " + exe); }
}

} // namespace

Application::Application() = default;
Application::~Application() = default;

int Application::Run() {
	if (!Initialize()) {
		return -1;
	}

	director_->Run();

	Shutdown();
	return 0;
}

bool Application::Initialize() {
#ifndef _WIN32
	// Windows 以外はもともと UTF-8。小数点などの書式が環境で変わらないように C.UTF-8 にする
	setlocale(LC_ALL, "C.UTF-8");
#else
	// C ランタイムも UTF-8 で動かす (マニフェストの activeCodePage = UTF-8 と合わせて、ANSI API も UTF-8 になる)
	setlocale(LC_ALL, ".UTF-8");
#endif
	// 引数の譜面のパスは、起動したときの作業フォルダから読む (絶対パスにしておく) ので、作業フォルダを移す前に読む。
	// その後、作業フォルダを exe のフォルダにする (どこから起動しても、exe の横の Skins・Songs・config.json などを使う)
	const CommandLine args = ParseCommandLine();
	sys::MoveToExecutableFolder();
	sys::OpenLog(LogPath);
	sys::Log(WindowText);
	{
		std::string arguments;
		for (const std::string& argument : sys::CommandLine()) { arguments += (arguments.empty() ? "" : " ") + argument; }
		sys::Log("command line: " + arguments);
		if (!args.unknownCourse.empty()) { sys::Log("unknown course: " + args.unknownCourse); }
	}

	ctx_ = std::make_unique<GameContext>();
	GameConfig& config = ctx_->config;
	Skin& skin = ctx_->skin;

	// ---- SDL3 の初期化前: 画面サイズ等を決める ----
	// 設定とキー設定 (config.json。無ければ旧 config.ini・keyconfig.ini から作る)
	// (使う言語は設定に書いてあるので、まず日本語で読む。読めないところがあれば、言語を読んでから同じファイルを読み直して知らせを訳す)
	// 言語の初期値は OS の言語 (Languages フォルダにその言語のファイルがあれば。無ければ英語)。config.json に書いてあれば、そちらを使う
	{
		const std::vector<Localization::Available> available = Localization::List();
		for (const std::string& language : sys::PreferredLanguages()) {
			if (std::any_of(available.begin(), available.end(), [&](const auto& a) { return a.code == language; })) {
				config.Language = language;
				break;
			}
		}
	}
	std::string settingsError = ctx_->settings.Load(config, ctx_->keys, ctx_->lang);
	std::string languageError;
	ctx_->lang.Load(config.Language, languageError);
	if (!settingsError.empty() && ctx_->lang.Code() != Localization::DefaultCode) { settingsError = ctx_->settings.Load(config, ctx_->keys, ctx_->lang); }
	skin.LoadConfig(config.SkinFolderName);
	sys::Log("language: " + ctx_->lang.Code() + ", skin: " + config.SkinFolderName + ", environment: " + config.ValueOf("EnvironmentMode").value_or(""));

	sys::WindowSettings window;
	window.title = WindowText;
	window.screenWidth = skin.ScreenX;
	window.screenHeight = skin.ScreenY;
	window.windowWidth = config.WindowSizeWidth;
	window.windowHeight = config.WindowSizeHeight;
	window.fullscreen = config.Fullscreen;
	window.vsync = config.FlipWaitsVSync(); // FastInput のときは SceneDirector が描画時刻を決める。
	window.callerPaces = config.UsesFastInputPacing();
	window.iconResourceId = IDI_ICON1;
	window.audioDriver = config.AudioDriver;
	window.audioBufferFrames = config.AudioBufferFrames;
	window.lowLatencyAudio = config.LowLatencyAudio;
	window.renderDriver = config.RenderDriver;
	if (!sys::Initialize(window)) {
		Dialog::Show(ctx_->lang.Format("初期化失敗、ソフトを終了します\n{0}", sys::LastError()), "Error", Dialog::Icon::Error);
		return false;
	}
	input::SetPrecisePressTime(config.JudgeByPressTime);
	if (!settingsError.empty()) { Dialog::Notify(settingsError, "Config", args.Records()); }
	// 決めた描画エンジンで作れなかった (環境変数 SDL_GPU_DRIVER で決めているときは、そちらが勝つので知らせない)
	if (!config.RenderDriver.empty() && config.RenderDriver != "Auto" && gfx::DriverName() != config.RenderDriver && std::getenv("SDL_GPU_DRIVER") == nullptr) {
		Dialog::Notify(ctx_->lang.Format("描画エンジン {0} を使えなかったので、{1} で描きます", config.RenderDriver, gfx::DriverName()), "RenderDriver", args.Records());
	}
	if (!languageError.empty()) { Dialog::Notify(languageError, "Language", args.Records()); }
	if (!config.ConsoleFont.empty()) {
		std::string used;
		if (!gfx::SetConsoleFont(config.ConsoleFont, used)) {
			Dialog::Notify(ctx_->lang.Format("フォント「{0}」が見つからないので、自動で選んだフォントにしました", config.ConsoleFont), "ConsoleFont", args.Records());
		}
	}

	// ---- SDL3 の初期化後: リソース読み込み ----
	ui::SetUiFiles(UiFiles());
	// (コマンドラインから録画するときは、知らせのダイアログで止めない)
	audio::SetMasterVolume255(config.MasterVolume255());
	skin.LoadSounds(config.SeVolume255(), args.Records());
	ctx_->elements.Load(args.Records());
	// 譜面を入れる場所が分かるように、既定の譜面のフォルダ (Songs) が無ければ作っておく (配ったままの状態には無い)
	if (config.SongFolders == GameConfig().SongFolders) {
		std::error_code ignored;
		std::filesystem::create_directories(Encoding::ToPath(config.SongFolders), ignored);
	}
	if (args.Records()) { ctx_->songsReloadRequested = true; } // (録画する譜面だけを読む。曲の一覧は、録画を終えて選曲画面などへ移るときに)
	else {
		ctx_->songs.Scan(config.SongFolderPaths());
		sys::Log("songs: " + std::to_string(ctx_->songs.Songs().size()));
	}
	ctx_->field.Initialize(skin, config);

	config.NormalizeJudgeWindows();
	skin.ApplySePlaySpeed(config.SePlaySpeed());

	// 前の更新の後片付けと、新しい版を確かめる (裏のスレッドで。コマンドラインから録画するときは確かめない)
	ctx_->updater.Begin(Version, config.CheckUpdates && !args.Records());

	director_ = std::make_unique<SceneDirector>(*ctx_);
	// exe に譜面をドロップして起動したとき (引数に譜面のパス) は、その譜面を読み込む
	if (!args.chartPath.empty()) {
		if (args.Records()) { ctx_->record.Reserve(args.record); }
		if (args.editor) {
			// 譜面制作モードにして読み込み (止めた演奏画面)、読み終えたら譜面エディターを開く
			ctx_->EnterCreateModeForEditor();
			ctx_->editor.OpenWhenLoaded();
		}
		// (録画と --editor は、止めずに読み込む)
		const bool direct = args.Records() || args.editor;
		director_->OpenOnStart(args.chartPath, args.course || !direct ? args.course : std::optional(CourseInfo::kDefaultCourse));
	}
	return true;
}

Application::CommandLine Application::ParseCommandLine() {
	CommandLine result;
	const std::vector<std::string> args = sys::CommandLine(); // UTF-8 ([0] は exe)
	for (size_t i = 1; i < args.size(); ++i) {
		const std::string& arg = args[i];
		if (arg == "--record" || arg == "--record=auto") {
			result.record = RecordState::Reservation::Auto;
			continue;
		}
		if (arg == "--record=ignore") {
			result.record = RecordState::Reservation::Ignore;
			continue;
		}
		if (constexpr std::string_view option = "--course="; arg.starts_with(option)) {
			if (const int course = CourseInfo::Parse(std::string_view(arg).substr(option.size())); course != CourseInfo::kUnknownCourse) { result.course = course; }
			else { result.unknownCourse = arg; }
			continue;
		}
		if (arg == "--editor") {
			result.editor = true;
			continue;
		}
		const std::filesystem::path path = Encoding::ToPath(arg);
		if (result.chartPath.empty() && (ChartFormatOf(path).has_value() || Replay::IsReplayPath(path))) {
			std::error_code error;
			result.chartPath = Encoding::FromPath(std::filesystem::absolute(path, error));
		}
	}
	return result;
}

void Application::Shutdown() {
	// 画像・音・フォントは各クラス (Texture / Sound / Font など) が破棄時に解放するので、
	// sys::Shutdown より先に持ち主を破棄する
	sys::Log("exit");
	director_.reset();
	// ダウンロードした新しい版は、画面・音・スキンを閉じてから入れ替える (開いているファイルは入れ替えられない)
	const bool restart = ctx_->restartOnExit;
	std::optional<Updater::Pending> update = ctx_->updater.TakeInstall();
	if (update && restart) { update->restart = true; } // (再起動を頼まれた: 入れ替えた exe を起動する)
	ctx_.reset();
	sys::Shutdown();
	if (update) { Updater::Install(*update); }
	else if (restart) { Relaunch(); }
	sys::CloseLog();
}

} // namespace tmg
