#pragma once
#include "App/GameContext.h"
#include "Core/Clock.h"
#include "Core/KeyRepeat.h"

namespace tmg {

// 選曲画面 (FreedomBarrierStyle の選曲ロジック)
//   曲リスト → (ドン) → 難易度選択 → (ドン) → 譜面読み込み
//
// - カッを連打すると移動要求が積み上がり、積むほど速くスクロールする (操作を待たせない)
// - genre.ini のあるフォルダは「ジャンルの箱」になり、ドンで開閉する
// - 同じ曲に 1 秒止まると曲を試聴再生する
// - マウス: ホイールで移動、箱をクリックでその曲へ移動 (選択中の箱ならドン)、右クリックで戻る
class SongSelectScene : public Scene {
public:
	explicit SongSelectScene(GameContext& ctx) : ctx_(ctx) {}
	void OnEnter() override;
	void OnExit() override;
	void Update() override;
	void Draw() override;

	// 選んでいる箱のジャンルのフォルダ (ジャンルの箱ならそのフォルダ、曲ならその曲を入れたジャンルのフォルダ)。
	// ジャンルの外と、まだ選んでいないときは、譜面のフォルダ (SongFolders) のもの。ほかの画面にいるときも、最後に選んでいた箱で答える
	std::filesystem::path SelectedFolder() const;

private:
	// ---- 操作 ----
	void Don();               // 決定 (ジャンルの開閉 / 難易度選択へ / 演奏開始)
	void Ka(bool forward);    // 移動 (曲 / 難易度)
	// 選んでいる譜面を譜面制作モードで読み込み、読み終えたら譜面エディターを開く (OpenEditor のショートカット)。読み込めなければ false
	bool LoadForEditor();
	void Back();              // 戻る (難易度選択 → 曲リスト → タイトル)
	void MoveBy(int delta);   // 選択中の箱を delta 個動かし、スクロール演出を積む
	void JumpTo(int index);   // 選択中の箱を index にする (演出なし。Home・End)
	// 今いるジャンル (カーソルの箱を中に持つ、開いているジャンル。カーソルが開いたジャンルの箱なら、それ) を閉じる。閉じたら true
	bool CloseCurrentGenre();
	// 前・次へ動かす入力 (-1・+1。無ければ 0)。押し続けていれば、少し待ってから一定の間隔でくり返す
	int RepeatedDirection();
	void HandleMouse();
	void HandleClick(int x, int y);

	// ---- 状態 ----
	void RefreshBoxes();      // ジャンルの開閉や曲リストの再読み込みに合わせて並びを作り直す
	void OpenRequested();     // 頼まれた曲 (SongSelection::openPath) の箱へ移って、難易度選択を開く
	// 曲 song で選ぶコース: current があればそれ。無ければ鬼、鬼も無ければある中で一番上 (1 つも無ければ -1)
	static int PreferredCourse(const SongData& song, int current);
	void RememberCursor();    // カーソルの曲 (ジャンル) を覚える (曲リストを読み直した後に同じ曲へ戻すため)
	void AdvanceMotion();     // スクロール演出を 1 段ずつ進める
	double StepProgress() const; // 今の 1 段の進み (0..1)
	void StopMotion();        // スクロール演出の残りを捨てる
	double MotionTime() const;
	// 画面の真ん中に来る箱から index 個目の箱 (箱が 1 つも無ければ nullopt)
	std::optional<ScriptBox> BoxAt(int index) const;
	const SongBox* CurrentBox() const;

	// ---- 試聴 ----
	void UpdatePreview();
	void StopPreview();

	GameContext& ctx_;

	std::vector<SongBox*> boxes_;   // 表示中の箱の並び
	int libraryGeneration_ = -1;    // boxes_ を作ったときの SongLibrary::Generation()
	int boxIndex_ = 0;              // 選択中の箱
	std::string cursorSongPath_;    // 選択中の曲のファイル (ジャンルの箱なら空)。読み直しても同じ曲を選ぶため
	std::filesystem::path cursorGenreFolder_; // 選択中のジャンルのフォルダ (曲の箱なら空)

	// スクロール演出 (FreedomBarrierStyle の BoxMotion / BoxMotionDirection)
	int motionDirection_ = 0;       // まだ演出していない移動量 (符号は向き。カッ左で +)
	Stopwatch boxMotion_;
	double motionTime_ = 0;         // 今の 1 段にかける時間 (秒)
	double motionStart_ = 0;        // 今の 1 段を途中から始めたときの、始めの進み (0..1。逆へ動かしたとき)
	// 左右のカッの同時押し: 片方のカッで動かしてから ChordWindow 秒の内にもう片方を押したら、先の移動を取り消す
	int lastMove_ = 0;              // 最後にカッ・矢印キーで動かした向き (-1・+1)
	long long lastMoveNs_ = 0;      // その時刻
	static inline constexpr double ChordWindow = 0.1;
	bool timeFixed_ = false;        // motionTime_ を決めたか (旧 TimeModify)

	// 試聴
	Stopwatch previewDelay_;
	Sound preview_;
	bool previewTried_ = false;
	// 押し続けたときのくり返し
	KeyRepeat repeat_;             // (向き -1・+1 で受け持つ)
	static inline constexpr int PageStep = 10;            // PageUp・PageDown で動かす数
	bool testConfigDone_ = false;  // (テスト: TMG_TEST_CONFIG で設定画面を開いた)
	bool testEditorDone_ = false;  // (テスト: TMG_TEST_OPEN_EDITOR で譜面エディターを開いた)
};

} // namespace tmg
