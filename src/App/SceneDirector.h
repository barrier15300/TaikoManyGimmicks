#pragma once
#include "App/CommandConsole.h"
#include "Render/DebugTextPadder.h"
#include "App/GameContext.h"
#include "Scenes/ChartLoadScene.h"
#include "Scenes/ConfigScene.h"
#include "Scenes/PlayingScene.h"
#include "Scenes/SongSelectScene.h"
#include "Scenes/TitleScene.h"

#include <cstdio>
#include <memory>

namespace tmg {

// 各画面を持ち、入力・判定と描画をメインスレッドで処理する。
class SceneDirector {
public:
	explicit SceneDirector(GameContext& ctx);

	// メインループ。終了画面になるかウィンドウが閉じられたら戻る
	void Run();

	// 起動時の引数で渡された譜面 (exe のアイコンに譜面をドロップしたときなど)。
	// 画面の切り替えが落ち着いたところで、ウィンドウへのドロップと同じく開く。course: 決めてあれば、難易度を選ばずにそのコースで読み込む
	void OpenOnStart(std::string path, std::optional<int> course) {
		pendingOpen_ = std::move(path);
		pendingCourse_ = course;
	}

private:
	Scene& SceneOf(SceneId id);

	// ---- ゲーム処理 1 回分 ----
	void Proc();
	void EnterCurrentScene();    // 画面が変わっていたら OnExit / OnEnter を呼ぶ
	void UpdateTransition();     // フェードアウトが終わっていたら画面を切り替える (Update は止めない)
	void HandleShortcutKeys();   // ショートカットキー (既定は 1～4 キーの設定切り替え、F1 の曲リスト再読み込みなど)
	bool IsExporting() const;    // 録画の書き出し中 (読み込みから書き出しの終わりまで) か
	void HandleDroppedFile();    // 譜面ファイルのドラッグ&ドロップ (と OpenOnStart)
	void OpenDropped(const std::string& path);                 // 落とされたファイルを開く (難易度が 2 つ以上ある譜面は、選曲画面で選んでから)
	void OpenChartFile(const std::string& path, int course); // 譜面を course のコースで読み込む・演奏データを書き出す
	void ReloadSongs();
	// その画面にいるときに、曲の一覧を読み直してよいか (読み込み中・演奏中・設定画面では読み直さない)
	static bool SongsReloadAllowedIn(SceneId scene);
	void ReloadSkin(bool rereadAll = false);
	// ゲームの画面の大きさを、今の画面に合わせる (スキンの大きさか、ウィンドウの画素の数: Scene::FillsWindow)
	void FitScreen();
	void OnSceneChanged(SceneId next);
	// 自動更新 (Updater) の知らせを出し、頼まれていれば終えて入れ替える (演奏中・読み込み中・書き出し中は待つ)
	void PollUpdater();
	// 再起動を頼まれていれば、設定を保存して終える (起動し直すのは Application::Shutdown。演奏中・読み込み中・書き出し中は待つ)
	void PollRestart();
	void PrepareRestart(); // 終わった後に起動し直すようにする (今の設定を保存してから。保存できなくても起動し直す)
	// 画面の下の知らせを押した (action: PostNotice に渡したもの)
	void RunNoticeAction(const std::string& action);
	// 知らせの action
	static inline constexpr std::string_view UpdateAction = "update";   // 新しい版をダウンロードする
	static inline constexpr std::string_view RestartAction = "restart"; // 再起動して入れ替える

	// ---- 描画 1 回分 ----
	void DrawFrame();
	void DrawFadeOverlay();
	void DrawDebugOverlay();

	GameContext& ctx_;
	CommandConsole console_;
	bool testCommandDone_ = false; // (テスト: TMG_TEST_COMMAND を実行した)
	TitleScene title_;
	SongSelectScene songSelect_;
	ChartLoadScene chartLoad_;
	PlayingScene playing_;
	ResultScene result_;
	ConfigScene config_;

	// (動作確認: TMG_FRAME_LOG=ファイル。描いたフレームごとに、描く予定の時刻・描き始め・描き終わり (ns)・VSync の合図の時刻と間隔・Present の様子を書く)
	void LogFrame(std::int64_t scheduled, std::int64_t start);
	std::unique_ptr<std::FILE, int (*)(std::FILE*)> frameLog_{ nullptr, &std::fclose };

	SceneId enteredScene_ = SceneId::End;   // OnEnter を呼んだ画面
	std::pair<int, int> refusedScreen_;      // FitScreen で作れなかった大きさ (毎フレーム頼み直さないように)
	double skinReloadKeyAt_ = -1000;         // スキンの読み直しのキーを前に押したとき (Clock::NowSec)
	std::string pendingOpen_;                // 起動時の引数で渡された、まだ開いていない譜面
	std::optional<int> pendingCourse_;       // それを読み込むコース (決めてあれば)
	DebugTextPadder debugPadder_;            // デバッグ表示の数字の桁をそろえる
};

} // namespace tmg
