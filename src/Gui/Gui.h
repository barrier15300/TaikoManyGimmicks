#pragma once
// 譜面エディターの画面の部品 (ボタン・入力欄・表・タブ・メニュー・ドッキングなど)
//
// 毎フレーム、画面を上から順に「ここにボタン」「ここに文字」と書く形で使う (書いたものだけが出る)。
//   ui.Begin("名前###Id"); if (ui.Button("保存")) { … } ui.SameLine(); ui.Text("…"); ui.End();
// 置き場所・当たり判定・押したかどうかは、この層が決める。見た目 (色・枠・角丸・変わり方) と文字・文字入力欄 (IME) は RmlUi の要素に任せ、
// 形は src/Ui/editor.rcss に書く (部品ごとのクラス名と、:hover・:active・:checked・:disabled・:focus)。
//
// 名前: "見える文###ID" (### の後ろが ID。見える文を訳しても変わらない)・"##ID" (文を出さない)。ID は、開いている PushID・ウィンドウの中で重ならないこと。
#include "Gui/GuiDraw.h"
#include "Gui/GuiTypes.h"

#include <functional>
#include <initializer_list>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace tmg::gui {

class State;

// ドッキングできるパネル 1 つ (Gui::DockSpace)
class DockPanel {
public:
	std::string id;       // 変わらない名前 (Begin の ### の後ろ)
	std::string title;    // タブの文
	bool* open = nullptr; // 出しているか (タブの × で false になる)
};

class Gui {
public:
	Gui();
	~Gui();
	Gui(const Gui&) = delete;
	Gui& operator=(const Gui&) = delete;

	// ---- フレーム ----
	// エディターのウィンドウの 1 フレームを始める。描かないとき (開いていない・前から画面の更新 1 回分たっていないなど) は false で、EndFrame は呼ばない
	bool BeginFrame();
	void EndFrame();
	// エディターのウィンドウを閉じるときに呼ぶ (要素を捨てる。並べ方・開いた木などは残る)
	void Close();
	// 文字のフォント (spec: 空なら既定。名前か、ファイルのパス) と大きさ (px)。BeginFrame の外で呼ぶ。
	// 見つからない・開けなければ既定のフォントにして false。result: 使うことにしたファイル (既定なら空)
	bool SetFont(const std::string& spec, float size, std::string& result);
	double Time() const;  // 秒
	int Frame() const;    // 何フレーム目か

	// ---- 入力 ----
	const gui::Io& Io() const;
	bool IsKeyPressed(Key key, bool repeat = true) const; // repeat: 押し続けたときの繰り返しも
	bool IsKeyDown(Key key) const;
	// 修飾キーまで同じ組を押したか。文字入力欄に入力している間は、欄が使うもの (文字・コピーなど) は false
	bool Shortcut(KeyChord chord, bool repeat = false) const;
	// このフレームの残りの間、key を押していないことにする (先に使ったので、後のものに渡さない)
	void EatKey(Key key);
	// テキスト (TextEditor) が文字を受けている (このフレームの残りの間、Io().wantText を true に)
	void CaptureText();
	static const char* KeyName(Key key);
	bool IsMouseDown(int button) const;
	bool IsMouseClicked(int button) const;       // 押した
	bool IsMouseReleased(int button) const;      // 放した
	bool IsMouseDoubleClicked(int button) const;
	// 押したまま threshold (px) より動かしているか
	bool IsMouseDragging(int button, float threshold = 3) const;
	// 押してから放すまで (放したフレームまで)、ほとんど動かしていないか (クリックとドラッグを分ける)
	bool IsMouseStill(int button) const;
	bool IsMouseSecond(int button) const; // ダブルクリックの 2 回目の押しか (放したときも)
	bool IsMouseIn(const Rect& rect, bool clip = true) const;
	Vec2 MousePressed(int button) const;         // 最後に押した位置
	void SetCursor(Cursor cursor);
	std::string ClipboardText() const;
	void SetClipboardText(const std::string& text);
	// IME の変換の窓を出す所 (入力している文字の左上と、行の高さ)
	void SetImeArea(Vec2 at, float height);

	// ---- ウィンドウ ----
	// open: あれば閉じるボタンを付ける。false なら、中身を書かなくてよい (End はいつも呼ぶ)
	bool Begin(std::string_view name, bool* open = nullptr, int flags = 0);
	void End();
	// 中に入れる、送れる枠。size: 0 なら残り全部・負なら残りからそれだけ引いた大きさ
	bool BeginChild(std::string_view name, Vec2 size = {}, int childFlags = 0, int flags = 0);
	void EndChild();
	void NextWindowPos(Vec2 pos, When when = When::Always);
	void NextWindowSize(Vec2 size, When when = When::Always); // (0 の向きは中身に合わせる)
	void NextWindowLimits(Vec2 min, Vec2 max);
	void NextWindowFocus();
	void FocusWindow(std::string_view name); // (### の後ろで探す)
	void RaiseWindow();                      // 今のウィンドウを一番手前に
	bool IsWindowFocused() const;            // 今のウィンドウ (中の枠も含む) がキーを受けるか
	bool IsWindowHovered() const;
	bool IsWindowActive() const;             // 今のウィンドウの部品 (送る棒も) を押しているか
	bool IsWindowAppearing() const;
	Vec2 WindowPos() const;
	Vec2 WindowSize() const;
	Rect WindowView() const;                 // 中身の見える範囲
	float ScrollX() const;
	float ScrollY() const;
	Vec2 ScrollMax() const;
	void SetScrollX(float x);
	void SetScrollY(float y);
	void ScrollHere(float ratio = 0.5f);     // 直前の部品が、見える範囲の ratio (0: 上端・1: 下端) に来るように送る
	Rect Work() const;                       // メニューバーと状態の帯を除いた所

	// ---- ドッキング ----
	// 残りの所全部に、パネルを並べる (分割・タブ。タブを持って移せる)。パネルの中身は、同じ ID の Begin・End で書く
	void DockSpace(std::span<const DockPanel> panels);
	class DockSide {
	public:
		std::string beside;   // このパネルのいる枠を分ける (空なら全体)
		enum class To { Tab, Left, Right, Up, Down } to = To::Tab;
		float ratio = 0.5f;   // 新しい枠の割合
	};
	// 並べ方が無い (初めて・戻した) か
	bool DockIsEmpty() const;
	void DockClear();
	void DockPlace(std::string_view panel, const DockSide& side);
	// 前に選んでいたタブを前に出す
	void DockSelect(std::string_view panel);
	bool IsDocked(std::string_view panel) const;

	// ---- 並べ方 ----
	void SameLine(float x = 0, float spacing = -1);
	void SameLineIfFits(float width, float spacing = 8); // 次に置く width の幅の部品が、同じ行に入れば続けて、入らなければ次の行へ (行の最初なら、そのまま)
	void NewLine();
	void Separator();
	void SeparatorText(std::string_view text);
	void Dummy(Vec2 size);
	void Indent(float width = 0);
	void Unindent(float width = 0);
	void AlignText();                        // 次の文字を、ボタンなどの文字と同じ高さに
	void NextItemWidth(float width);         // 負なら右端からの距離 (-FLT_MIN で右端まで)
	Vec2 CursorPos() const;                  // 次の部品の左上
	void SetCursorPos(Vec2 pos);
	float CursorX() const;                   // 次の部品の、ウィンドウの左端からの位置
	void SetCursorX(float x);
	Vec2 Avail() const;                      // 残りの大きさ
	void PushWrap(float x = 0);              // 文字を右端 (x が 0) か x で折り返す
	void PopWrap();
	float FontSize() const;
	float LineHeight() const { return FontSize(); }
	float LineStep() const;                  // 文字の行の間隔 (LineHeight + 部品の間)
	float FrameHeight() const;               // ボタン・欄の高さ
	float FrameStep() const;
	const Metrics& Style() const;
	Vec2 TextSize(std::string_view text, bool label = false) const; // label: "##" の後ろを除く
	float TextWidth(std::string_view text) const; // 1 行の文字の幅 (端数もそのまま)
	std::string Fit(std::string_view text, float width) const; // 幅に入らなければ、入る所までで切って「…」を付ける
	int FontVersion() const;                 // 文字の幅が変わる (フォントか大きさを変える) たびに変わる番号
	// 同じ高さの行が count 並ぶ一覧・表: 見えている行だけを書く (EndRows まで)。height: 0 なら、文字 1 行の高さ
	RowRange BeginRows(int count, float height = 0);
	void EndRows();
	void PushFontSize(float size);           // テキスト (TextEditor) の文字の大きさ
	void PopFontSize();

	// ---- ID ----
	void PushID(std::string_view id);
	void PushID(int id);
	void PopID();
	Id GetID(std::string_view id) const;

	// ---- 使えない部品・文字の色 ----
	void BeginDisabled(bool disabled = true);
	void EndDisabled();
	void PushTextColor(ColorA color);
	void PopTextColor();

	// ---- 部品 ----
	void Text(std::string_view text);
	void TextDisabled(std::string_view text);
	void TextColored(ColorA color, std::string_view text);
	void TextWrapped(std::string_view text);
	bool Button(std::string_view label, Vec2 size = {});
	bool SmallButton(std::string_view label);
	bool StrongButton(std::string_view label); // 目立つ色のボタン (変えたものを書くなど)
	bool ToggleButton(std::string_view label, bool on, bool compact = false); // 選んでいるもの (on) を示すボタン
	bool RepeatButton(std::string_view label, Vec2 size = {}); // 押し続けると繰り返す
	bool InvisibleButton(std::string_view id, Vec2 size, int flags = ButtonLeft);
	bool Checkbox(std::string_view label, bool* value, bool mixed = false);
	bool RadioButton(std::string_view label, bool on);
	bool Selectable(std::string_view label, bool selected = false, int flags = 0, Vec2 size = {});
	bool CollapsingHeader(std::string_view label, bool open = false);
	void NextItemOpen(bool open, When when = When::Always);
	bool TreeNode(std::string_view label, int flags = 0);
	void TreePop();
	void Picture(const tmg::Texture& texture, Vec2 size);

	// 数の書き方 (format) は std::format の形: "{:.2f}"・"{} px" など
	bool SliderFloat(std::string_view label, float* value, float min, float max, std::string_view format = "{:.3f}", int flags = 0);
	bool SliderInt(std::string_view label, int* value, int min, int max, std::string_view format = "{}", int flags = 0);
	bool InputText(std::string_view label, std::string* text, int flags = 0, std::string_view hint = "");
	bool InputTextMultiline(std::string_view label, std::string* text, Vec2 size);
	bool InputInt(std::string_view label, int* value, int step = 1, int stepFast = 10, int flags = 0);
	bool InputFloat(std::string_view label, float* value, float step = 0, float stepFast = 0, std::string_view format = "{:.3f}", int flags = 0);
	bool InputDouble(std::string_view label, double* value, double step = 0, double stepFast = 0, std::string_view format = "{:.6f}", int flags = 0);
	void FocusHere(); // 次の部品 (文字入力欄) に入る

	bool BeginCombo(std::string_view label, std::string_view preview);
	void EndCombo();
	bool Combo(std::string_view label, int* index, std::span<const char* const> items);
	// 色 (RGBA。0〜1、RGB は 1 を超えてもよい) の欄と、押すと開く色の選び方
	bool ColorEdit(std::string_view label, float color[4]);
	bool ColorPicker(std::string_view label, float color[4]);

	// 直前の部品
	bool IsItemHovered(int flags = 0) const;
	bool IsItemActive() const;
	bool IsItemActivated() const;
	bool IsItemDeactivated() const;
	bool IsItemDeactivatedAfterEdit() const;
	bool IsItemClicked(int button = MouseLeft) const;
	bool IsItemFocused() const; // 入力している欄か (このフレームで Enter・Esc などで終えたものも)
	bool IsAnyItemHovered() const;
	bool IsAnyItemActive() const;
	Rect ItemRect() const;
	// 直前の部品 (使えないものも) にマウスを乗せて少し待つと、説明を出す
	void ItemTooltip(std::string_view text);

	// ---- タブ ----
	bool BeginTabBar(std::string_view id, int flags = 0);
	void EndTabBar();
	bool BeginTab(std::string_view label, bool* open = nullptr, int flags = 0);
	void EndTab();

	// ---- メニューとポップアップ ----
	bool BeginMainMenuBar();
	void EndMainMenuBar();
	// 下の端の帯 (状態など)
	bool BeginBottomBar(std::string_view id, float height);
	void EndBottomBar();
	bool BeginMenu(std::string_view label, bool enabled = true);
	void EndMenu();
	bool MenuItem(std::string_view label, std::string_view shortcut = "", bool selected = false, bool enabled = true);
	bool MenuItem(std::string_view label, std::string_view shortcut, bool* selected, bool enabled = true);
	void OpenPopup(std::string_view id);
	bool BeginPopup(std::string_view id);
	// ほかを使えなくして、真ん中に出すウィンドウ (OpenPopup で開く)
	bool BeginModal(std::string_view title, bool* open = nullptr, int flags = WindowAutoSize);
	void EndPopup(); // (BeginPopup・BeginModal・BeginContextItem・BeginContextWindow の終わり)
	bool BeginContextItem(std::string_view id = "");   // 直前の部品を右クリックして開く
	bool BeginContextWindow(std::string_view id, bool overItems = true); // 今のウィンドウを右クリックして開く
	void ClosePopup();                       // 今のポップアップを閉じる
	bool IsPopupOpen(std::string_view id) const;
	bool IsAnyPopupOpen() const;
	void SetTooltip(std::string_view text);
	void BeginTooltip();
	void EndTooltip();

	// ---- 持って移す ----
	bool BeginDragSource();                  // 直前の部品を持っている間 true (中に書いたものを、マウスのそばに出す)
	void SetDragPayload(std::string_view type, std::string_view data);
	void EndDragSource();
	bool BeginDropTarget();                  // 直前の部品の上に、持ってきている間 true
	const std::string* AcceptDragPayload(std::string_view type); // 放したら中身 (それまでは nullptr)
	void EndDropTarget();

	// ---- 表 ----
	// height: TableScroll のときの高さ (0 なら残り全部)
	bool BeginTable(std::string_view id, int columns, int flags = 0, float height = 0);
	void EndTable();
	void TableColumn(std::string_view name, int flags = ColumnStretch, float widthOrWeight = 0);
	void TableHeaders();                     // TableColumn の名前を見出しの行にする (送っても残る)
	void TableNextRow();
	bool TableNextColumn();
	void TableRowColor(ColorA color, bool over = false); // 今の行の色 (over: その上に重ねるもう 1 つの色)

	// ---- 図 ----
	DrawList& Draw();                        // 今のウィンドウの図 (書いた順に部品と重なる)

	// ---- 覚えておくこと (editor_layout.ini) ----
	// 変えたら呼ぶ (TakeDirty が true になる)
	void MarkDirty();
	bool TakeDirty();
	std::string SaveLayout() const;          // ドッキングと、浮いているウィンドウの位置
	void LoadLayout(const std::string& text);

	// ---- 動作確認 (TMG_EDITOR_TEST_…) ----
	// 次のフレームに、本物の代わりに渡す入力
	class TestInput {
	public:
		std::optional<Vec2> mouse;
		int button = 0;      // 0: 無し・1: 左・2: 右・3: 中
		float wheel = 0;
		int mods = 0;
		std::vector<Key> keys;
		std::string text;
	};
	void Test(const TestInput& input);
	void TestClipboard(); // クリップボードを、OS のものの代わりに、この中だけのものにする
	std::string FocusedWindow() const; // キーを受けているウィンドウの名前 (無ければ空)

private:
	friend class DrawList;
	std::unique_ptr<State> state_;
};

} // namespace tmg::gui
