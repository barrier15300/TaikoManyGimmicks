#pragma once
// 譜面エディターの画面の部品の内部 (src/Gui の .cpp だけが読む)
#include "Gui/Gui.h"
#include "Sdl/EditorWindow.h"
#include "Sdl/GpuInternal.h"
#include "Sdl/Internal.h"
#include "Sdl/RmlInternal.h"

#include <array>
#include <cmath>
#include <deque>
#include <map>
#include <unordered_map>

namespace tmg::gui {

// ---------------------------------------------------------------------------
// 要素 (GuiElement.cpp)
// ---------------------------------------------------------------------------
// RmlUi の「文書に並べない子」として足し、位置と大きさはこちらで決める (RmlUi は並べ直さない)

// 部品の見た目 1 つ (箱と文字)。色・枠・角丸・変わり方は editor.rcss のクラス
class PartElement final : public Rml::Element {
public:
	enum Look : unsigned { Hover = 1, Active = 2, Focus = 4, Checked = 8, Disabled = 16 };

	explicit PartElement(const Rml::String& tag) : Rml::Element(tag) {}

	void SetLook(std::string_view look);  // クラス名 (空白で区切る)
	void SetLooks(unsigned looks);        // Look を合わせたもの (:hover・:active・:focus・:checked・:disabled)
	void SetPlace(const Rect& rect);      // 親の要素の左上からの位置
	void SetFill(std::optional<ColorA> color); // 背景の色 (無ければ RCSS のもの)
	void SetOrder(int order);             // 重なりの順 (大きいほど手前)
	void Reset(Vec2 base);                // 文字を消す。base: この要素の左上 (ウィンドウの画素。下の位置の元)
	// 文字 (1 行)。at: 左上 (ウィンドウの画素)
	void SetText(std::string_view text, Vec2 at);
	void SetTextClip(const Rect& clip);   // 文字を出す範囲 (ウィンドウの画素)
	void SetTextColor(ColorA color) { textColor_ = color; }

protected:
	void OnRender() override;
	void OnPropertyChange(const Rml::PropertyIdSet& changed) override;

private:
	void ApplyBox();
	void PlaceGlyphs(Rml::FontFaceHandle font, const std::array<float, 4>& color);

	std::string look_;
	unsigned looks_ = 0;
	Rect place_;
	int order_ = 0;
	Vec2 base_;
	std::string text_;
	Vec2 textAt_; // (base_ から)
	std::optional<Rect> textClip_;
	std::optional<ColorA> textColor_, fill_;

	// 文字の形 (左上を原点に。文・フォント・色が同じ間は、作り直さない)
	class Glyphs {
	public:
		Shapes shapes;
		std::string text;
		Rml::FontFaceHandle font = 0;
		int version = -1;
		std::array<float, 4> color{};
	};
	Glyphs glyphs_;
};

// 図 (DrawList で描いたもの)
class CanvasElement final : public Rml::Element {
public:
	explicit CanvasElement(const Rml::String& tag) : Rml::Element(tag) {}
	Shapes shapes;
	Vec2 origin; // 描いたときの、入れ物の左上 (描いた後に入れ物を動かしたら、その分をずらす)

protected:
	void OnRender() override;
};

// 要素を並べて置く入れ物。毎フレーム、Start の後に書いたものだけが残る (同じ鍵なら、同じ要素を使い続ける)
class Layer {
public:
	enum class Kind { Part, Canvas, Input, Area }; // 部品・図・文字入力欄 (1 行・何行も)

	void Start(Rml::Element* parent, Vec2 origin, int frame);
	PartElement& Part(Id key, std::string_view look, const Rect& rect); // rect: ウィンドウの画素
	CanvasElement& Canvas(Id key);
	Rml::Element& Field(Id key, bool multiline, const Rect& rect);
	bool Created() const { return created_; } // 直前のもので、要素を新しく作ったか
	void Finish(); // このフレームで書かなかったものを捨てる
	void Forget(); // (親の要素が捨てられたとき) 覚えているものを忘れる

private:
	class Entry {
	public:
		Rml::Element* element = nullptr;
		Kind kind = Kind::Part;
		int frame = -1;
	};
	// 鍵 key の要素を、今の順番の所に置く (無ければ作る)
	Rml::Element* Place(Id key, Kind kind, const Rml::XMLAttributes& attributes);
	void Remove(std::size_t index);

	Rml::Element* parent_ = nullptr;
	Vec2 origin_;
	int frame_ = -1;
	bool created_ = false;
	std::unordered_map<Id, Entry> entries_;
	std::vector<Id> order_; // 要素の並び (親の子の並びと同じ)
	std::size_t at_ = 0;    // 次に置く所
};

// ---------------------------------------------------------------------------
// 覚えていること
// ---------------------------------------------------------------------------
class State;

// 並べている途中の位置 (1 つのウィンドウ・表の 1 つの枠)
class Layout {
public:
	Vec2 start;            // 行の頭 (字下げを除く)
	Vec2 cursor;           // 次の部品の左上
	Vec2 previous;         // 直前の部品の右上 (SameLine で続ける所)
	Vec2 max;              // 今までに置いた右下
	float lineHeight = 0, previousLineHeight = 0;
	float baseline = 0, previousBaseline = 0; // 行の上端から文字の上端まで
	bool sameLine = false;
	float indent = 0;
	float right = 0;       // 右端・下端 (これ以上は書かない所)
	float bottom = 0;
	float wrap = -1;       // 文字を折り返す x (0 なら右端。負なら折り返さない)
};

class Window {
public:
	enum class Kind { Normal, Docked, Child, Popup, Modal, Tooltip, Bar };
	// 大きさが決まってから、右端に合わせるもの
	class Late {
	public:
		PartElement* element = nullptr;
		Rect rect;     // 親の要素の左上から
		bool chrome = false; // 枠の中のもの (rect.max.x はウィンドウの右端からの距離)
	};

	explicit Window(State& state);

	std::string key;       // ### の後ろ (無ければ全体)
	std::string title;     // 見える名前
	Id id = 0;
	Kind kind = Kind::Normal;
	int flags = 0;
	int frame = -2;        // 最後に書いたフレーム
	int appeared = -1;     // 出たフレーム
	int order = 0;         // 重なりの順 (大きいほど手前)
	bool shown = false;    // 中身を書くか
	Window* parent = nullptr;  // 子の枠: 外の枠・ポップアップ: 開いたウィンドウ
	Window* root = nullptr;    // 子の枠なら一番外のウィンドウ (それ以外は自分)
	Window* restore = nullptr; // 閉じたときにフォーカスを戻すウィンドウ

	Rect rect;             // 全体
	Rect view;             // 中身の見える範囲
	Rect outerClip;        // 外の枠で、見える範囲
	Vec2 padding;
	bool placed = false;   // 位置を決めたことがあるか
	bool fitX = false, fitY = false; // 大きさを中身に合わせる
	Vec2 min, max;         // 大きさの範囲 (中身に合わせるとき)
	Rect beside;           // (ポップアップ) そばに出す部品
	bool below = true;     // その下に (でなければ右に)
	Vec2 contentStart, contentSize; // 中身の左上・大きさ (余白を含まない)
	Vec2 scroll, scrollMax;
	std::optional<float> wantScrollX, wantScrollY;

	PartElement* box = nullptr;     // 枠の要素
	PartElement* content = nullptr; // 中身の入れ物の要素
	Layer chrome;          // 枠の中 (見出し・送る棒・中身の入れ物)
	Layer body;            // 中身
	Layer* layer = nullptr; // 今書いているほう
	Id anchor = 0;         // 直前の、ID のある部品と、その後の ID の無い部品の数 (鍵を作る)
	int parts = 0;
	CanvasElement* canvas = nullptr; // 続けて描いている図 (部品を置いたら nullptr に戻す)
	DrawList draw;
	std::vector<Late> stretch, flushRight; // 右端まで伸ばすもの・右端に寄せるもの

	Layout layout;
	std::vector<float> wraps; // PushWrap の前の値
	Rect clip;             // 今の描く範囲 (view か、表の枠)
	bool cell = false;     // 表の枠の中 (部品を枠の幅で切る)
	std::vector<Id> ids;   // PushID の積み重ね (一番下はウィンドウ)
	std::unordered_map<Id, bool> opened; // 開いている木・見出し
	float itemWidth = 0;   // 部品の幅の既定
};

// 直前の部品
class LastItem {
public:
	Id id = 0;
	std::array<Id, 2> parts{}; // 一緒に 1 つとみなす部品 (数の欄の − と ＋)
	Rect rect;
	Window* window = nullptr;
	bool over = false;        // マウスが上にある (見えている範囲で)
	bool disabled = false;
	bool Owns(Id other) const { return other != 0 && (other == id || other == parts[0] || other == parts[1]); }
};

// 使っている (押している・入力している) 部品
class ActiveItem {
public:
	Id id = 0;
	Window* window = nullptr;
	int button = 0;       // 押しているマウスのボタン (-1: マウスではない)
	bool alive = false;   // このフレームで書かれたか
	bool edited = false;  // 使っている間に値が変わったか
	int frame = 0;        // 使い始めたフレーム
	double repeatAt = 0;  // 次に繰り返す時刻
};

// 開いているポップアップ
class PopupEntry {
public:
	Id id = 0;
	Window* window = nullptr; // (まだ書いていなければ nullptr)
	Window* restore = nullptr; // 閉じたときにフォーカスを戻すウィンドウ
	int frame = 0;            // 開いたフレーム
	int seen = 0;             // 最後に書いたフレーム
	Rect beside;              // そばに出す部品 (右クリックなら、マウスの位置)
	bool below = true;
	bool menu = false;        // メニュー (マウスを乗せて、隣のメニューに移れる)
	bool modal = false;
};

// 文字入力欄 (入力しているのは、いつも 1 つだけ)
class TextEdit {
public:
	Id id = 0;
	Window* window = nullptr;
	Rml::ObserverPtr<Rml::Element> input; // <input> か <textarea>
	std::string initial;  // 入ったときの文 (Esc で戻す)
	std::string value;    // 今の文
	std::vector<std::string> undo, redo;
	double undoTime = -10;
	Rect rect;
	Vec2 placed;          // 並べたときの大きさ
	bool multiline = false;
	bool selectAll = false;
	bool byMouse = false; // マウスで入った (押した所にカーソルを置く)
	bool ready = false;   // 要素を並べて、入力できるようになったか
	int frame = 0;
};

class TabBar {
public:
	class Tab {
	public:
		Id id = 0;
		float width = 0;
		int frame = -1;
		float x = 0; // 送る前の左端
	};
	std::vector<Tab> tabs;
	Id selected = 0, wanted = 0; // wanted: 次のフレームで選ぶもの
	float scroll = 0, scrollMax = 0;
	int frame = -1, flags = 0;
	Rect bar;
	Window* window = nullptr;
	bool reveal = false; // 選んだタブが見えるように送る
};

class TableState {
public:
	class Column {
	public:
		std::string name;
		int flags = 0;
		float weight = 1;     // 残りを分ける割合・決まった幅 (0 なら中身に合わせる)
		float content = 0, contentNext = 0; // 中身の幅 (前のフレーム・今のフレーム)
		float x1 = 0, x2 = 0; // 枠の左右
		float width = 0, share = 0; // 手で変えた幅 (文字の大きさの何倍か)・割合 (0 なら変えていない)
	};
	Id id = 0;
	int frame = -1;
	int flags = 0;
	std::vector<Column> columns;
	std::size_t declared = 0; // TableColumn で決めた数
	bool laidOut = false;
	Rect rect;                // 表の全体 (送れる表は、開いたときに決まる)
	Window* window = nullptr; // 書いているウィンドウ (送れる表なら、中の枠)
	Layout outer;             // 表の外の並べ方
	Rect outerClip;
	bool outerCell = false;
	float outerItemWidth = 0;
	int row = -1, column = -1, nextColumn = 0;
	bool rowOpen = false;
	float left = 0, right = 0, top = 0, height = 0;
	float rowTop = 0, rowBottom = 0, baseline = 0;
	PartElement* rowPart = nullptr; // 行の色・その上に重ねる色
	PartElement* rowOver = nullptr;
};

// ドッキングの枠 (GuiDock.cpp)
class DockNode {
public:
	Id id = 0;
	std::unique_ptr<DockNode> a, b;  // 分けた 2 つ (無ければ葉)
	DockNode* parent = nullptr;
	bool horizontal = true;          // 左右に分ける (でなければ上下)
	float ratio = 0.5f;              // a の割合
	std::vector<std::string> tabs;   // (葉) パネルの ID
	std::string selected;
	Rect rect;                       // このフレームの位置
	bool shown = false;              // 出しているパネルがあるか
	Rect place;                      // (浮いている枠の根) 全体の位置・重なりの順
	int order = 0;
	bool Leaf() const { return !a; }
};

// 次の部品・ウィンドウに効く指定
class NextItem {
public:
	std::optional<float> width;
	std::optional<bool> open;
	When openWhen = When::Always;
};
class NextWindow {
public:
	std::optional<Vec2> pos, size, min, max;
	When posWhen = When::Always, sizeWhen = When::Always;
	bool focus = false;
};

// 持って移しているもの
class DragState {
public:
	Id source = 0;
	std::string type, data;
	bool active = false;
	Id over = 0, overNext = 0; // 今、上にある受け取り先
};

constexpr int kPopupOrder = 1'000'000; // 重なりの順: ポップアップ・説明は、いつも手前
constexpr int kDragOrder = 1'900'000;
constexpr int kTipOrder = 2'000'000;

class State {
public:
	State();
	~State();
	State(const State&) = delete;
	State& operator=(const State&) = delete;

	// ---- 画面 (GuiWindow.cpp) ----
	std::unique_ptr<sdl::RmlView> view;
	Rml::Element* root = nullptr;    // 文書の中の、部品を入れる所
	Layer windowsLayer;
	SDL_Window* sdlWindow = nullptr; // view を作ったウィンドウ
	std::array<SDL_Cursor*, (std::size_t)Cursor::Count> cursors{};
	Cursor cursor = Cursor::Arrow;
	Cursor shownCursor = Cursor::Count; // OS に渡したもの (Count: 分からない)
	bool OpenView(int width, int height);
	void CloseView();
	void StartFrame();
	void ApplyCursor();

	Metrics metrics;
	float baseSize = 16;             // 部品の文字の大きさ
	std::vector<float> fontSizes;    // PushFontSize
	std::string fontPath;            // 選んだフォント (空なら既定)
	bool fontChanged = true;
	int fontGeneration = 0;          // フォントを替えた回数
	Rml::FontFaceHandle font = 0;    // 部品の文字
	Rml::FontFaceHandle textFont = 0; // テキスト (PushFontSize の間)
	Rml::FontFaceHandle CurrentFont() const { return fontSizes.empty() ? font : textFont; }
	float CurrentSize() const { return fontSizes.empty() ? baseSize : fontSizes.back(); }
	static float LineStepOf(float size) { return size + std::round(size * 0.25f); } // 何行もある文の、行から行まで
	float FrameHeight() const;
	void UpdateFont();

	// ---- 時刻と入力 (GuiInput.cpp) ----
	int frame = 0;
	double time = 0;
	std::int64_t lastNs = 0;
	bool inFrame = false;
	bool dirty = false;
	gui::Io io;
	class Button {
	public:
		bool down = false, clicked = false, released = false, doubleClicked = false;
		bool second = false; // 今の (放した後なら、最後の) 押しは、ダブルクリックの 2 回目か
		bool changed = false; // このフレームで押したか放した
		Vec2 clickedAt;
		double clickedTime = -10;
		float moved = 0; // 押してから動いた、一番遠い距離
	};
	std::array<Button, kMouseButtons> buttons;
	class KeyState {
	public:
		bool down = false, pressed = false, repeated = false, eaten = false, changed = false;
	};
	std::array<KeyState, (std::size_t)Key::Count> keys;
	std::deque<sdl::EditorEvent> events; // まだ使っていないイベント
	Rect imeArea;                    // OS に伝えた、IME の窓を出す所
	// (動作確認用)
	bool testPointer = false;
	std::array<bool, kMouseButtons> testButtons{};
	int testMods = 0;
	void ReadInput(int width, int height);
	bool HandleEvent(sdl::EditorEvent& item);
	void SetButton(int index, bool down);
	void SetKey(Key key, bool down, bool repeat);
	void QueueTest(const Gui::TestInput& input);
	bool Pressed(Key key) const { return keys[(std::size_t)key].pressed && !keys[(std::size_t)key].eaten; }

	// ---- ウィンドウ (GuiWindow.cpp) ----
	std::unordered_map<Id, std::unique_ptr<Window>> windows;
	std::vector<std::pair<Window*, LastItem>> stack; // Begin の入れ子 (と、その前の「直前の部品」。閉じたら戻す)
	Window* window = nullptr;        // 今のウィンドウ
	std::vector<Window*> drawn, drawing; // 前のフレーム・今のフレームに書いたウィンドウ (書いた順)
	Window* hovered = nullptr;       // マウスのあるウィンドウ (子の枠なら、その枠)
	Window* focused = nullptr;       // キーを受けるウィンドウ
	std::string focusRequest;        // FocusWindow で頼まれた名前
	int topOrder = 10;
	int NextOrder() { return topOrder += 2; }
	Rect work;                       // メニューバーと帯を除いた所
	std::map<std::string, Rect, std::less<>> places; // 浮いているウィンドウの位置 (残すもの)
	float titleWidth = 0;
	float grab = 0;                  // 送る棒・つまみの、持った所
	Window* wheelWindow = nullptr;
	double wheelTime = -10, wheelStart = -10;
	double stillSince = 0;           // マウスが止まった時刻

	Window& WindowOf(Id id, std::string_view name);
	void Enter(Window& w, Window::Kind kind, int flags);
	void OpenBox(Window& w, Layer& layer, std::string_view look);
	void StartContent(Window& w, Vec2 padding);
	void ScrollBars(Window& w);
	void FinishContent(Window& w);
	void Leave();
	void Fit(Window& w);
	bool ResizeByEdges(Id id, Rect& rect, Vec2 min);
	void TitleBar(Window& w, bool* open);
	void Late(Window& w, std::vector<Window::Late>& list, PartElement& element, const Rect& rect, bool chrome = false);
	Window* HoveredAt(Vec2 pos) const;
	static bool Within(const Window* inner, const Window& outer); // inner は outer か、その中の枠か
	void Focus(Window* target);
	void FocusFallback();
	void Wheel();
	CanvasElement& CanvasOf(Window& w);

	// ---- 並べ方 ----
	void Advance(Vec2 size, float baseline = -1);
	float ItemWidth();
	Vec2 ItemSize(Vec2 size, Vec2 fallback) const;
	float TextWidth(std::string_view text) const;
	Vec2 TextSize(std::string_view text) const;
	std::string Fit(std::string_view text, float width) const; // 幅に入らなければ「…」で切る
	std::vector<std::string_view> Wrap(std::string_view text, float width) const;
	class Rows {
	public:
		int count = 0;
		float height = 0, top = 0;
		int row = 0; // (表) 始まりの行の番号
	};
	std::vector<Rows> rows;

	// ---- 部品 (GuiItem.cpp) ----
	LastItem last;
	NextItem next;
	NextWindow nextWindow;
	ActiveItem active, activeBefore; // 今・フレームの初めのもの
	Id hoveredId = 0, hoveredBefore = 0;
	Id tipId = 0;                    // 説明を出すのを待っている部品
	int tipFrame = 0, tipsFrame = 0, tips = 0;
	double tipSince = 0, tipShown = -10;
	Vec2 tipAt;
	std::vector<bool> disabled;
	bool IsDisabled() const { return !disabled.empty() && disabled.back(); }
	std::vector<ColorA> textColors;  // PushTextColor

	static Id HashOf(std::string_view text, Id seed);
	static Id Mix(Id a, Id b);
	Id IdOf(std::string_view label) const { return HashOf(label, window != nullptr ? window->ids.back() : 0); } // (ウィンドウの外なら、名前だけで決める)
	static std::string_view Shown(std::string_view label); // "##" の前
	bool Item(const Rect& rect, Id id); // 直前の部品にする。見えない所なら false
	bool Over(const Rect& rect, Id id);
	// 押したか。hovered・held も返す
	static constexpr int PressOnDown = 1 << 8, PressRepeat = 1 << 9, PressOnDouble = 1 << 10; // (ButtonFlags に足すもの)
	bool Press(const Rect& rect, Id id, bool& hovered, bool& held, int flags = ButtonLeft);
	void Activate(Id id, int button);
	void Deactivate() { active.id = 0; }
	void MarkEdited(Id id);
	static unsigned Looks(bool hovered, bool held, bool on = false) {
		return (hovered ? PartElement::Hover : 0u) | (held ? PartElement::Active : 0u) | (on ? PartElement::Checked : 0u);
	}
	// 部品の見た目を置く。key: 部品の ID (0 なら番号から作る)、part: 同じ部品の中の番号
	PartElement& Part(std::string_view look, const Rect& rect, Id key = 0, int part = 0, unsigned looks = 0, std::optional<ColorA> fill = std::nullopt);
	PartElement& Label(std::string_view text, Vec2 at, Id key = 0, int part = 0, std::string_view look = "text", unsigned looks = 0);
	void PlainText(std::string_view text, std::string_view look, std::optional<ColorA> color);
	bool ButtonOf(std::string_view label, Vec2 size, std::string_view look, bool on = false, bool compact = false, int flags = ButtonLeft);
	bool CheckOf(std::string_view label, std::string_view look, bool on);
	bool ToggleOpen(Id id, bool byDefault, bool toggle);
	// つまみを動かす欄。ratio: 0〜1
	bool Slide(std::string_view label, Id id, float& ratio, const std::function<std::string()>& text);
	void FieldLabel(std::string_view label, const Rect& rect);

	// ---- 文字入力欄 (GuiField.cpp) ----
	class FieldResult {
	public:
		bool changed = false, entered = false;
	};
	TextEdit edit;
	std::vector<Id> focusables, focusablesNow; // 前のフレーム・今のフレームに書いた欄 (Tab で移る)
	Id focusField = 0;               // 次に書かれたら入る欄
	Id editEnded = 0;                // 最後に入力を終えた欄と、そのフレーム
	int editEndedFrame = -1;
	bool focusNext = false;          // 次の欄に入る (FocusHere)
	// 欄を 1 つ置く。text: 見せる文 (入力している間は、入力した文に書き換える)
	// initial: 入ったときの文 (無ければ text)
	FieldResult Field(Id id, const Rect& rect, std::string& text, bool multiline, bool selectAll, std::string_view hint, const std::string* initial = nullptr);
	void StartEdit(Id id, const Rect& rect, const std::string& text, bool multiline, bool selectAll, bool byMouse);
	void StopEdit();
	bool ReadEdit(std::string& text);
	void SetEditText(const std::string& text);
	bool PlaceEdit(); // 入力している欄の要素を並べる (並べ直したら true)
	template<class T>
	bool Number(std::string_view label, T* value, T step, T stepFast, std::string_view format, int flags);

	// ---- 色 (GuiColor.cpp) ----
	class Hsv {
	public:
		Id id = 0;           // どの部品のものか
		float h = 0, s = 0, v = 0;
		bool active = false; // 四角・帯を動かしている
	};
	Hsv colorHold;
	bool DragNumber(Gui& gui, std::string_view label, int* value, int min, int max, std::string_view format);
	bool ColorNumbers(Gui& gui, float color[4], float width);

	// ---- メニューとポップアップ (GuiPopup.cpp) ----
	std::vector<PopupEntry> popups;  // 開いている順 (後のものは、前のものの中から開いた)
	std::size_t popupDepth = 0;      // 今書いているポップアップの深さ
	bool menuBar = false;            // メニューバーを書いている途中
	Id menuHover = 0;                // マウスを乗せている、メニューの項目
	double menuSince = 0;
	void OpenPopupId(Id id, const Rect& beside, bool below, bool menu);
	bool BeginPopupId(Id id, Window::Kind kind, std::string_view name, bool* open, int flags);
	void ClosePopupsFrom(std::size_t depth);
	void CloseStalePopups();
	bool PopupOpenId(Id id) const;
	bool Blocked(const Window& target) const; // 上に開いたポップアップのせいで、使えないか
	bool InPopup(const Window& target, std::size_t depth) const; // target は、depth 番目のポップアップの中か
	Vec2 PlaceBeside(Vec2 size, const Rect& from, bool below) const;
	Vec2 PlaceTip(Vec2 size) const;
	bool MenuRow(std::string_view label, std::string_view shortcut, bool on, bool sub, bool enabled, bool& hovered);
	DragState drag;

	// ---- タブと表 (GuiTable.cpp) ----
	std::unordered_map<Id, TabBar> tabBars;
	std::vector<TabBar*> tabStack;
	class TabResult {
	public:
		bool pressed = false, held = false, over = false, close = false;
	};
	float TabWidth(std::string_view text, bool mark) const; // (mark: 閉じるボタンか、保存していない印の分)
	TabResult TabOf(Id id, const Rect& rect, std::string_view text, bool selected, bool focused, bool closable, bool unsaved);
	std::unordered_map<Id, TableState> tables;
	std::vector<TableState*> tableStack;
	TableState* TableHere() const; // 今のウィンドウに書いている表
	void LayoutTable(TableState& t, bool headers);
	void EnterCell(TableState& t, int column);
	void LeaveCell(TableState& t);
	void FinishRow(TableState& t);

	// ---- ドッキング (GuiDock.cpp) ----
	class Docked {
	public:
		bool docked = false, shown = false;
		Rect rect;
		int order = 0;
	};
	// 持って動かしている枠 (浮いている枠の根)
	class DockDrag {
	public:
		DockNode* node = nullptr;
		Vec2 offset;                 // 枠の左上から見た、持った所
		std::string before;          // 始める前の並べ方 (Esc で戻す)
	};
	// 外して浮かせるタブ (次のフレームの初めに外す)
	class TearOff {
	public:
		std::string panel;
		Vec2 offset, size;
	};
	// 放すと移る所
	class DropPlace {
	public:
		DockNode* node = nullptr;    // 分ける・タブを足す枠 (無ければ全体)
		bool found = false;
		Gui::DockSide::To to = Gui::DockSide::To::Tab;
		float ratio = 0;
		Rect preview;
	};
	std::unique_ptr<DockNode> dock;
	std::vector<std::unique_ptr<DockNode>> floats; // 浮いている枠
	std::vector<DockPanel> panels;
	std::vector<std::string> openPanels; // 前のフレームに出していたパネル
	int dockFrame = -1;
	Id dockIds = 0;
	DockDrag dockDrag;
	TearOff tear;
	Docked DockedPlace(std::string_view panel);
	void RaiseDock(std::string_view panel);
	void FocusPanel(const std::string& panel);
	DockNode* FindDock(std::string_view panel);
	void EachLeaf(DockNode& node, const std::function<void(DockNode&)>& use);
	const DockPanel* PanelOf(std::string_view id) const;
	bool ShownPanel(std::string_view id) const;
	bool UpdateShown(DockNode& node);
	std::unique_ptr<DockNode>* SlotOf(DockNode& node); // node を持っている所
	void LayoutDock(DockNode& node, const Rect& rect);
	void DrawDock(Gui& gui, DockNode& node);
	void DrawTabs(Gui& gui, DockNode& leaf);
	void StartDockDrag(DockNode& root, Vec2 offset);
	void MoveDock();
	DropPlace ShowGuides();
	void RemovePanel(std::string_view panel);
	void InsertNode(DockNode* target, std::unique_ptr<DockNode> node, Gui::DockSide::To to, float ratio);
	std::unique_ptr<DockNode> NewLeaf(const std::string& panel);
	void Prune();
	static void WriteDock(const DockNode& node, std::string& out);
	std::unique_ptr<DockNode> ReadDock(std::string_view text, std::size_t& at, DockNode* parent, int depth);
	std::string SaveDock() const;
	bool LoadDock(const std::string& text);
	void ImportOldDock(const std::string& text);
};

} // namespace tmg::gui
