#pragma once
// SDL3 のラッパー: 譜面エディターのウィンドウ (ゲームとは別の SDL のウィンドウ)
//
// ゲームの画面と同じ GPU のデバイス (Graphics.cpp) を使う。フレームごとに、ウィンドウと同じ大きさの画像に gfx の命令で描いて、
// このウィンドウ用のスワップチェーンに出す。ウィンドウのイベント (キー・マウス・閉じる操作) は sys::PumpEvents が
// ウィンドウの ID で振り分けて、ここにためる (ゲームには渡さない。使うのは src/Gui の gui::Gui)。
// 閉じるボタンではウィンドウを閉じず、TakeEditorCloseRequest で知らせる (閉じるかどうかは呼ぶ側が決める)。
// 画面の中身は、BeginEditorFrame と EndEditorFrame の間に gui::Gui が作る。
//
// TMG_EDITOR (CMake の TMG_EDITOR) が無いビルドでは開けない (OpenEditorWindow が false)。

#include <string>
#include <vector>

namespace tmg::ui {

// このビルドに譜面エディターが入っているか
bool EditorAvailable();

// ウィンドウの位置と大きさ (画面の座標。px)
struct EditorWindowPlacement {
	int x = 0, y = 0;          // 左上 (hasPosition が false なら使わない)
	int width = 0, height = 0; // 大きさ (最大化しているときは、元に戻したときの大きさ)
	bool hasPosition = false;
	bool maximized = false;
};

// 開く (もう開いていれば、activate なら前に出す)。placement の位置が、どの画面にも入っていなければ真ん中に出す。
// activate が false なら、入力を受けるウィンドウにしない (ゲームのウィンドウから入力を奪わない)。失敗したら false (error に理由。英語)
bool OpenEditorWindow(const std::string& title, const EditorWindowPlacement& placement, bool activate, std::string& error);
// 今の位置と大きさ (開いていなければ false)。最大化しているときは、位置と大きさは前に読んだ (最大化していないときの) ままにする
bool GetEditorWindowPlacement(EditorWindowPlacement& placement);
void CloseEditorWindow();
bool EditorWindowIsOpen();
// 閉じるボタン (など) が押されたか。押されていれば true を返して戻す
bool TakeEditorCloseRequest();
// エディターのウィンドウで押したキー (前に呼んでから。押し続けたときの繰り返しは除く)。ゲームのキーコード (Key::xx) と、一緒に押していた Shift・Ctrl。
// ゲームのショートカット (キー設定) を、エディターが入力を受けているときにも使うため
class EditorKeyPress {
public:
	int key = 0;
	bool shift = false;
	bool ctrl = false;
};
std::vector<EditorKeyPress> TakeEditorKeyPresses();
// エクスプローラーに落とせる範囲 (エディターのウィンドウの座標。描くフレームごとに決め直す。決めなければ範囲は無い)。
// 範囲の中に落としたファイル・フォルダは TakeEditorDrops で受け取る。範囲の外に落としたものは、ゲームのウィンドウと同じく開く
void SetEditorDropZone(float left, float top, float right, float bottom);
class EditorDrop {
public:
	std::string path; // UTF-8
	float x = 0, y = 0; // 落とした位置 (ウィンドウの座標)
};
std::vector<EditorDrop> TakeEditorDrops();
// OS からファイルを持ってきて、エディターのウィンドウの上にいる間 true (x・y にその位置)
bool EditorDragPosition(float& x, float& y);
// 1 フレーム分を描き始める (width・height: ウィンドウの大きさ。px)。この後 EndEditorFrame まで、gfx の描画はエディターのウィンドウに出る。
// 描かないとき (開いていない・最小化している・前のフレームから画面の更新 1 回分たっていない) は false で、EndEditorFrame は呼ばない
bool BeginEditorFrame(int& width, int& height);
// 描いたフレームを画面に出す (画面の裏の画像が空いていなければ待たずに捨てる。ゲームの描画を待たせない)
void EndEditorFrame();

} // namespace tmg::ui
