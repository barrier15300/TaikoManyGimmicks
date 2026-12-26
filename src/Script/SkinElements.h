#pragma once
#include "Platform.h"
#include "Render/NoteRenderer.h"
#include "Script/ScriptApi.h"
#include "Script/ScriptResources.h"
#include "Script/ScriptState.h"
#include "Script/ScriptValues.h"
#include "Script/SkinDraw.h"
#include "Script/WasmElement.h"
#include "Skin/SkinTypes.h"
#include <span>

using lua_CFunction = int (*)(lua_State* L);

namespace tmg {

class GameContext;
class SongBox;
class SongData;

// 選曲画面の箱 1 つ (スキンの要素から読む)
class ScriptBox {
public:
	const SongBox* box = nullptr;
	const SongData* song = nullptr; // 曲の箱なら、その曲
	int offset = 0;      // 選んでいる箱からいくつ離れているか
	double position = 0; // 今の位置 (選んでいる箱が 0。動いている間は小数)
};

// 画面が要素に渡すもの
class ScreenView {
public:
	// 演奏画面: このフレームに描く音符 (奥から。位置は判定枠 (originX, originY) から) と、それを全部描く関数
	std::span<const NoteSprite> notes;
	double originX = 0, originY = 0;
	std::function<void(const NoteLook&)> drawNotes;
	// 選曲画面: 画面の真ん中に来る箱から index 個目の箱 (負は前。箱が 1 つも無ければ nullopt)
	std::function<std::optional<ScriptBox>(int index)> box;
	// 読み込み画面
	const ScriptValues::Loading* loading = nullptr;
};

// 要素がクリックできるようにした範囲 (選曲画面・一時停止の画面)
class ClickArea {
public:
	enum class Kind { Box, Course, Back, Pause };
	double x1 = 0, y1 = 0, x2 = 0, y2 = 0;
	Kind kind = Kind::Back;
	int value = 0; // Box: 選んでいる箱からいくつ離れているか・Course: コースの番号・Pause: 一時停止の項目 (0 から)
	bool Contains(double x, double y) const { return x > x1 && x < x2 && y > y1 && y < y2; }
};

// 画面に描くものの並び (スキンの "elems")
//
// 画面に何をどう描くかは、すべてここに並べた Lua のファイル (….lua) か WebAssembly (….wasm) が決める (本体にスキンの絵を描く実装は無い)。
// skinconfig.json の画面ごとに、描くものを奥から順に書く (Lua と WebAssembly を混ぜてよい):
//   "Playing": { "elems": [ "Elements/background.lua", "Elements/lane.lua", "Elements/flying_notes.wasm" ] }
// 要素には、何を読むか (load) と、どう描くか (draw) を書く (Lua は ScriptApi、WebAssembly は WasmElement。描く処理の本体は SkinDraw で共通)。
// 読むのも、読んだもの (画像・フォント) を持つのも本体 (ScriptResources。同じものは要素どうしで共有する)。
//
// Lua の書き方は SKIN_SCRIPT.md (exe にも付ける)。
//   - 要素ごとに環境 (グローバル) を分ける。同じファイルを 2 回並べれば、別々の 2 つになる
//   - 描く設定 (濃さ・明るさ・描く範囲など) は、要素ごとに初めの状態にして、終わったら元に戻す
//   - 間違いがあっても落とさない。動かしているときにエラーになった関数は、その要素のその関数だけを止めて知らせる (Skin.log にも書く)
//   - 時刻は本体の時計 (game.now・game.time) だけを渡すので、録画の書き出しでも同じ絵になる
// メインスレッドだけで使う。
class SkinElements {
public:
	explicit SkinElements(GameContext& ctx);
	~SkinElements();
	SkinElements(const SkinElements&) = delete;
	SkinElements& operator=(const SkinElements&) = delete;

	// スキンの elems を読み直す (Skin::LoadConfig の後に呼ぶ)。おかしな所はまとめて知らせる (落とさない)
	// quiet: ダイアログで知らせない (コマンドラインから録画するとき。Skin.log には書く)
	// rereadAll: 前と同じスキンで、ファイルの大きさと更新時刻が変わっていない画像と音も読み直す
	void Load(bool quiet = false, bool rereadAll = false);
	// 画面を描く
	void Draw(SkinScreen screen, const ScreenView& view = {});
	// 最後に描いた画面 screen の、(x, y) にあるクリックできる範囲 (重なっていれば、後に描いたもの)
	std::optional<ClickArea> ClickAreaAt(SkinScreen screen, double x, double y) const;
	// 音符の見た目 (最後に gfx.notes で描いたもの。譜面エディターが同じ見た目で描くのに使う)
	const NoteLook& LastNoteLook() const { return noteLook_; }
	// 演奏が途中の小節から始まった (次に演奏画面を描くときに start を呼ぶ)
	void PlayingRestarted() { restarted_ = true; }

	// 動かしているときのエラー (画面に出す 1 行)。無ければ nullopt
	std::optional<std::string> TakeMessage() { return std::exchange(message_, std::nullopt); }

	// ---- ScriptApi が使うもの ----
	const GameContext& Context() const { return ctx_; }
	const ScriptValues::Source& Source() const { return source_; }
	// 描いている画面のもの (Lua を動かしている間だけ。読み込みの間は nullptr)
	const ScreenView* View() const { return view_; }
	void DrawNotes(const NoteLook& look); // gfx.notes
	void AddClickArea(const ClickArea& area) { clickAreas_.push_back(area); }
	size_t ClickAreaCount() const { return clickAreas_.size(); }
	// マウスをゲームの画面の (x, y) へ動かす (set_mouse)。動かしたら true。
	// ゲームのウィンドウが前に無い・しまってある・録画の書き出し中は、動かさずに false
	bool SetMouse(double x, double y);
	// このフレームの間、マウスのカーソルを隠す (hide_cursor)。重ねて描く画面 (Pause) が出ていれば、その画面が決める。
	// 録画の書き出し中と、譜面制作モードで止めている間 (音符をクリックして調べるなど、本体がマウスを使う) は隠さない
	void HideCursor();
	// このフレームでカーソルを隠すか (描いた後に 1 回読む。読んだら、次のフレームのために出す方へ戻す)
	bool TakeCursorHidden() { return std::exchange(cursorHidden_, false); }
	// キーの名前 (設定画面・/Shortcut と同じ) の番号 (FrameInput)。無い名前なら nullopt
	std::optional<int> KeyIndex(std::string_view name);
	ScriptResources& Resources() { return *resources_; }
	// 今、読んでいるか描いている要素の画面 (重ねて描く画面 (Pause) も)
	SkinScreen CurrentScreen() const { return currentScreen_; }
	// 録画の書き出し中か (時刻は書き出しが 1 フレームずつ進める)
	bool IsExporting() const;
	// 描いている要素が開いているレイヤー・キャンバス (SkinDraw::BeginLayer など。要素の draw の後に、残っていれば閉じる)
	std::vector<SkinLayer>& Layers() { return layers_; }
	// 今、要素の draw を呼んでいるところか (描く関数はこの間だけ使える)
	bool IsDrawing() const { return drawing_; }
	// スキンのフォルダの中のファイルのパス。フォルダの外を指す・おかしな書き方なら nullopt
	std::optional<std::string> ResolvePath(std::string_view relative) const;
	void WriteLog(std::string_view line);

private:
	// 並びの 1 つ
	class Element {
	public:
		std::string name;
		ScriptApi::Functions functions;     // Lua の要素の関数
		std::unique_ptr<WasmElement> wasm;  // WebAssembly の要素 (Lua の要素なら nullptr)
		bool hidden = false; // 設定 HiddenSkinElements で隠す (draw を呼ばない。start・hit・update は呼ぶ: 出し直したときに続きから動くように)
	};
	using Screen = std::vector<Element>;

	void LoadScreen(SkinScreen screen, std::vector<std::string>& problems);
	// 設定 HiddenSkinElements が変わっていたら、要素の hidden を付け直す
	void RefreshHidden();
	// Lua の要素を読む。読めなければ false (problems に理由)
	bool LoadScript(Element& element, std::vector<std::string>& problems);
	// WebAssembly の要素を読む。読めなければ false (problems に理由)
	bool LoadWasm(Element& element, std::vector<std::string>& problems);
	// 要素の start・update・hit・draw を呼ぶ (Lua と WebAssembly のどちらでも)
	void CallStart(Element& element);
	void CallUpdate(Element& element);
	void CallHit(Element& element, const HitRecord& hit);
	void CallDraw(Element& element);
	static bool HasDraw(const Element& element);
	// 要素の関数がエラーになったことを知らせる (Skin.log と画面)
	void ReportError(const std::string& where, const std::string& error);
	// 画面の時刻を進めて、start・hit・update を呼ぶ
	void BeginFrame(SkinScreen screen);
	void FollowOverlayClosing();
	// 要素の関数を「読んだもの」と pushMore が積んだ引数 (個数を返す) で呼ぶ。エラーになったら、その関数を外して知らせる
	// via: 関数を直接呼ばずに、これに (関数, 読んだもの, pushMore の引数) を渡して呼ぶ (引数に Lua の表などを作るとき)
	template<class PushMore>
	void Call(Element& element, std::optional<int>& function, const char* what, PushMore pushMore, lua_CFunction via = nullptr);
	void Call(Element& element, std::optional<int>& function, const char* what); // (引数なし。テンプレートの定義のある SkinElements.cpp に書く)
	void CallHits(Screen& screen);

	GameContext& ctx_;
	std::string loadedFolder_;                   // 前に読んだスキン (Skin::FolderName)
	std::unique_ptr<ScriptResources> resources_; // (Lua より後に捨てる)
	std::unique_ptr<ScriptState> state_;         // Lua の要素が 1 つも無ければ nullptr
	std::unique_ptr<WasmRuntime> wasm_;          // WebAssembly を動かす仕組み (初めて .wasm を読むときに作る。要素より後に捨てる)
	std::array<Screen, (size_t)SkinScreen::Count> screens_;

	ScriptValues::Source source_;
	const ScreenView* view_ = nullptr;  // 描いている画面のもの (描いている間だけ)
	NoteLook noteLook_;
	std::vector<ClickArea> clickAreas_; // 最後に描いた画面のもの
	std::vector<SkinLayer> layers_;     // 描いている要素が開いているレイヤー・キャンバス
	SkinScreen currentScreen_ = SkinScreen::Title; // 読んでいるか描いている要素の画面
	std::optional<SkinScreen> screen_; // 前に描いた画面 (重ねて描く画面 (Pause) は除く)
	double screenStart_ = 0;           // その画面に入った時刻 (Clock::NowSec)
	double screenNow_ = 0;             // その画面を前に描いたときの時刻 (Source::now。重ねて描く画面のものは overlayNow_)
	// 重ねて描く画面 (一時停止の画面。演奏画面の上に、毎フレーム続けて描く): 出ているか・出した時刻・前のフレームの時刻
	bool overlayShown_ = false;
	bool overlayDrawn_ = false;        // 前に演奏画面などを描いてから、重ねて描いた
	double overlayStart_ = 0;
	double overlayNow_ = 0;
	bool restarted_ = false;
	std::uint64_t seenHits_ = 0;       // hit を呼び終えた数 (HitLog::Count)
	bool cursorHidden_ = false;        // このフレームで、最後に描いた画面がカーソルを隠した
	std::map<std::string, std::optional<int>, std::less<>> keyNames_; // 探したことのあるキーの名前 (KeyIndex)
	bool drawing_ = false;
	std::optional<std::string> hiddenFrom_; // hidden を付けたときの HiddenSkinElements (読み直したら nullopt)

	std::optional<std::string> message_;
	std::ofstream log_;
	size_t logSize_ = 0;
	bool logStarted_ = false;
};

} // namespace tmg
