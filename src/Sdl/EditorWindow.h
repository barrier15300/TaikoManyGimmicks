#pragma once
// SDL3 のラッパー: 譜面エディターのウィンドウ (ゲームとは別の SDL のウィンドウ。Dear ImGui で描く)
//
// ゲームの画面と同じ GPU のデバイス (Graphics.cpp) を使い、このウィンドウ用のスワップチェーンに、
// フレームごとに別のコマンドバッファで描いて送る。ウィンドウのイベント (キー・マウス・閉じる操作) は
// sys::PumpEvents がウィンドウの ID で振り分けて、ここ (Dear ImGui) に渡す (ゲームには渡さない)。
// 閉じるボタンではウィンドウを閉じず、TakeEditorCloseRequest で知らせる (閉じるかどうかは呼ぶ側が決める)。
// Dear ImGui の画面の中身 (ウィジェット) は BeginEditorFrame と EndEditorFrame の間でゲーム側 (EditorUi/ChartEditor) が作る。
//
// TMG_EDITOR (CMake の TMG_EDITOR) が無いビルドでは開けない (OpenEditorWindow が false)。

#include <cstdint>
#include <span>
#include <string>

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
// (動作確認用) 次のフレームだけ、マウスの位置 (画面の座標) とボタン (0: 無し・1: 左・2: 右・3: 中)・修飾キー (1: Ctrl・2: Shift・4: Alt) を、
// 本当のマウスの代わりに Dear ImGui へ渡す (TMG_EDITOR_TEST_MOUSE・TMG_EDITOR_TEST_CANVAS)
void SetEditorTestMouse(float x, float y, int button, int modifiers = 0, float wheel = 0);

// 1 フレーム分を作り始める (Dear ImGui の NewFrame)。描かないとき (開いていない・最小化している・
// 前のフレームから画面の更新 1 回分たっていない) は false で、EndEditorFrame は呼ばない
bool BeginEditorFrame();
// 作ったフレームを描いて画面に出す (画面の裏の画像が空いていなければ待たずに捨てる。ゲームの描画を待たせない)
void EndEditorFrame();

// ウィンドウを開くたびに 1 増える数 (閉じると、作った画像 (CreateEditorTexture) はすべて捨てるので、作り直すかを見る)
int EditorWindowGeneration();

// エディターの文字のフォントと大きさ (BeginEditorFrame の前に呼ぶ。開いていなければ何もしない)。
// spec: 空なら既定のフォント (日本語の出るもの)、フォントの名前か、フォントファイルのパス (gfx::SetConsoleFont と同じ探し方)。
// 指定したフォントに無い文字 (日本語など) は既定のフォントで出す。size: 文字の大きさ (px)。
// 見つからない・開けなければ既定のフォントにして false。result: 使うことにしたファイル (既定のフォントなら空)
bool SetEditorFont(const std::string& spec, float size, std::string& result);

// エディターの画面に出す画像 (RGBA8。rgba は幅 × 高さ (足りなければ作らない)。1 画素が 0xAABBGGRR) を作って、すぐ GPU に送る。
// 返すのは Dear ImGui の ImTextureID (ImGui::Image・ImDrawList::AddImage に渡す)。作れなければ 0。
// 開いている間だけ使える (閉じるとすべて捨てる。EditorWindowGeneration が変わる)
std::uint64_t CreateEditorTexture(int width, int height, std::span<const std::uint32_t> rgba);
// 作った画像を捨てる (GPU が使い終わってから解放される)。0 や、もう捨てたものなら何もしない
void DestroyEditorTexture(std::uint64_t texture);

} // namespace tmg::ui
