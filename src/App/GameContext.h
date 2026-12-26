#pragma once
#include "Platform.h"
#include "App/Updater.h"
#include "Config/GameConfig.h"
#include "Config/KeyConfig.h"
#include "Config/SettingsFile.h"
#include "Core/FadeController.h"
#include "Core/FrameInput.h"
#include "Core/KeyboardInput.h"
#include "Core/MouseInput.h"
#include "Core/SceneState.h"
#include "EditorUi/ChartEditor.h"
#include "Play/NoteTimeline.h"
#include "Play/PlaySession.h"
#include "Record/RecordState.h"
#include "Record/AudioEncoders.h"
#include "Record/VideoEncoders.h"
#include "Render/DaijiroSprites.h"
#include "Render/EditorGrid.h"
#include "Render/NoteCuller.h"
#include "Render/PlayField.h"
#include "Script/SkinElements.h"
#include "Skin/Skin.h"
#include "Song/SongLibrary.h"
#include "Util/Localization.h"

namespace tmg {

// ゲーム全体で共有する状態の置き場所。
// 旧実装でグローバル変数だったものは全てここ (またはシーンのメンバ) に移した。
// Application が 1 つだけ所有し、各シーンへは参照で渡す。
//
// スレッドについて:
//   ゲームの処理 (Update) も描画 (Draw) も 1 本のスレッドで交互に行う (疑似マルチスレッド。SceneDirector 参照)。
//   そのためここにある状態に排他は要らない。
class GameContext {
public:
	GameContext() = default;
	GameContext(const GameContext&) = delete;
	GameContext& operator=(const GameContext&) = delete;

	// ---- 設定・リソース ----
	GameConfig config;     // 設定 (config.json の "Config")
	KeyConfig keys;        // キー設定 (config.json の "KeyConfig")
	SettingsFile settings; // config.json の読み書き
	Localization lang;     // 画面に出す言葉の訳 (config.Language)
	Skin skin{ lang };     // スキン
	SongLibrary songs{ lang };

	// ---- 進行 ----
	SceneState scene;      // 現在の画面
	FadeController fade;   // 画面切り替えの黒フェード
	TickCounter logicTicks; // TPS (1 秒あたりの Update 回数) 表示用

	// ---- 入力 ----
	KeyboardInput input;
	MouseInput mouse;
	FrameInput frameInput;    // スキンの要素が読むキーとマウスのボタン (描くフレームごと)
	std::string dragFilePath; // ドラッグ&ドロップされた譜面 (読み込み待ち)

	// ---- 選曲・演奏 ----
	SongSelection selection;
	PlaySession session;
	NoteTimeline timeline{ session }; // 描く時刻で決まる音符の様子 (進めるのは PlayingRenderer。譜面エディターも読む)
	PlayField field;
	// 描くノーツを選ぶ表 (読み込み画面の終わりに作る。ChartLoader::PrepareNotes)
	NoteCuller culler;             // 描くノーツの候補
	DaijiroSprites daijiroSprites; // 太鼓さん大次郎の再現で描くもの (culler は使わない)
	EditorGrid grid;       // 譜面制作モードのグリッド設定
	RecordState record;    // 演奏の録画の予約・記録した入力 (/ Record)
	VideoEncoders encoders; // 録画に使える映像のエンコーダ (設定画面のプルダウンと Auto。調べるのは裏のスレッド)
	AudioEncoders audioEncoders; // 録画に使える音声のエンコーダ (設定画面のプルダウン。調べるのは裏のスレッド)
	bool songsReloadRequested = false; // 曲の一覧を読み直してほしい (設定 SongFolders を変えた。SceneDirector が読み直す)
	bool skinReloadRequested = false;  // スキンを読み直してほしい (設定 SkinFolderName・スキンの設定を変えた。SceneDirector が読み直す)
	bool restartRequested = false;     // ゲームを再起動してほしい (再起動が要る設定の知らせ・/Restart。SceneDirector が設定を保存して終える)
	bool restartOnExit = false;        // 終えたら起動し直す (SceneDirector が再起動のために終えた。Application::Shutdown が起動する)
	std::string chartSkin;             // 演奏している譜面が決めたスキン (SKIN:。SkinLoading::OfChart で探したもの)。無ければ空
	// 選曲画面で選んでいる箱のジャンルのフォルダ (ジャンルの箱ならそのフォルダ、曲ならその曲を入れたジャンルのフォルダ。
	// ジャンルの外なら譜面のフォルダ (SongFolders) のもの。/MakeChart が譜面を作るところ。選曲画面が決める)
	std::filesystem::path selectedGenreFolder;

	// ---- 譜面制作モード (config.ChartCreateMode) を、遊ぶ人が設定で入れたのか、譜面エディターを開くために入れたのか ----
	// 設定として入れる・切る (F2・設定画面・コマンド)
	void SetCreateMode(bool on) {
		config.ChartCreateMode = on;
		createModeForEditor_ = false;
		createModeEnding_ = false;
	}
	// 譜面エディターを開くために入れる (入っていなければ。config.json には書かない: SettingActions::Save)
	void EnterCreateModeForEditor() {
		createModeEnding_ = false;
		if (config.ChartCreateMode) { return; }
		config.ChartCreateMode = true;
		createModeForEditor_ = true;
	}
	bool CreateModeForEditor() const { return config.ChartCreateMode && createModeForEditor_; }
	// 譜面エディターを閉じた: 読み込んだ譜面から離れるとき (EndCreateModeAfterEditor) に切る。
	// (すぐ切ると、映している譜面が止まったまま、読み直すことも、エディターを開き直すこともできなくなる)
	void LeaveCreateModeLater() { createModeEnding_ = config.ChartCreateMode; }
	void EndCreateModeAfterEditor() {
		if (!createModeEnding_ || editor.IsOpen()) { return; }
		SetCreateMode(false);
		sys::Log("chart editing mode: off (editor closed)");
	}
	ChartEditor editor{ *this }; // 譜面エディター (別のウィンドウ。ショートカット OpenEditor・/Editor・起動時の --editor)
	Updater updater;             // 自動更新 (新しい版を確かめ、選んだらダウンロードする。入れ替えは終えるとき: Application::Shutdown)

	// ---- 描画 ----
	SkinElements elements{ *this }; // 画面に描くものの並び (スキンの elems。Lua のファイル)

private:
	bool createModeForEditor_ = false; // 譜面制作モードは、譜面エディターを開くために入れたもの
	bool createModeEnding_ = false;    // 今の譜面から離れたら、譜面制作モードを切る
};

// 画面 1 つ分
class Scene {
public:
	virtual ~Scene() = default;
	// この画面に切り替わった直後、最初の Update の前に 1 回
	virtual void OnEnter() {}
	// 別の画面に切り替わった直後に 1 回
	virtual void OnExit() {}
	virtual void Update() = 0;
	virtual void Draw() = 0;
	// キー割り当て待ち・文字入力中など、すべてのキーをこの画面で受け取りたいときは true
	// (その間は「/」コマンドもショートカットキーも反応しない)
	virtual bool CapturesAllKeys() const { return false; }
};

} // namespace tmg
