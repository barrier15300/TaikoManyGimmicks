#pragma once
#include "Sdl/UiView.h"

#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace tmg {

// 設定画面の見た目。形と色は文書 (src/Ui/config.rml・config.rcss) にあり、ここはその文書に出すもの (Model) を渡し、
// 押された部品・一覧の送り・プルダウンの場所・文字の入力欄を受け持つ。何をするか (設定を変える・保存する) は ConfigScene が決める。
// 動くもの (一覧の送り・選んでいる印・ページの切り替え・プルダウン) は、すべてイージングする: 場所が変わるものはここで (Spring・Entrance)、色とつまみは config.rcss の transition で
class ConfigView {
public:
	// ---- 文書に出すもの (文書での名前は ConfigView.cpp の Bind) ----
	// 左のページの名前
	class Tab {
	public:
		std::string title;
		bool divided = false; // 前のページとの間に区切りを入れる
		bool operator==(const Tab&) const = default;
	};
	// 一覧の 1 行 (設定・ショートカット)
	class Row {
	public:
		std::string kind; // 値の部品: "toggle" 真偽値 / "choice" 選択肢 / "number" 数 / "text" 文字列 / "key" キー
		std::string label;
		std::string name;  // 小さく出す、設定の名前
		std::string value;
		std::string unit;
		std::vector<std::string> presets; // 数: すぐ設定できる値のボタン
		std::vector<int> edit;  // 1 つ入れると、値の代わりに文字の入力欄を出す
		bool on = false;        // 真偽値がオン
		bool modified = false;  // 既定値と違う (既定値に戻すボタンを出す)
		bool blocked = false;   // 今は変えられない
		bool faint = false;     // 値を薄く出す (空・割り当て無し)
		bool conflict = false;  // キーがほかの割り当てと重なっている
		bool listed = false;    // 文字列: 候補のプルダウンがある
		bool opened = false;    // プルダウンを開いている
		bool waiting = false;   // 割り当てるキーを待っている
		bool operator==(const Row&) const = default;
	};
	// キーのページ: 打面と、割り当てたキーの枠
	class Cell {
	public:
		std::string text;
		bool adder = false; // 「足す」の枠
		bool waiting = false;
		bool conflict = false;
		bool operator==(const Cell&) const = default;
	};
	class Pad {
	public:
		std::string label;
		bool don = false; // ドン (赤い印。カッは青)
		std::vector<Cell> cells;
		bool operator==(const Pad&) const = default;
	};
	// プルダウンの 1 行
	class Item {
	public:
		std::string mark; // 左の印のアイコン (src/Ui/common.rcss の .icon の名前。空なら無し)
		std::string label;
		std::string note;     // 右に薄く出す補足
		bool enabled = true;  // 選べる
		bool chosen = false;  // 今の値
		bool caption = false; // 見出し (選べない)
		bool operator==(const Item&) const = default;
	};
	// 説明の欄: 「型: 整数」などの組と、操作の案内
	class Fact {
	public:
		std::string name, value;
		bool operator==(const Fact&) const = default;
	};
	class Hint {
	public:
		std::string keys, text;
		bool operator==(const Hint&) const = default;
	};
	class Model {
	public:
		bool latin = false; // 空白で区切る言葉 (説明を空白で折り返す)
		// 左
		std::string heading;
		std::vector<Tab> tabs;
		int page = 0;
		std::string paging; // Tab キーの案内
		// 上
		std::string title;
		std::string status; // 結果 (変えた・保存できなかったなど)
		bool statusShown = false; // status を出す (false にすると薄くなって消える)
		bool statusError = false;
		// 一覧 (rows か pads のどちらか)
		std::string guide; // 一覧の上の説明
		std::vector<Row> rows;
		std::vector<Pad> pads;
		std::string note;  // 一覧の下の説明
		int cursor = 0;    // 選んでいる行
		int slot = 0;      // 選んでいるキーの枠
		std::string resetText; // 既定値に戻すボタンの文字
		// 選んでいる項目の説明
		std::string detailTitle, detailName, description, warning;
		std::vector<Fact> facts;
		std::vector<Hint> hints;
		// プルダウン (cursor の行の値の下か上に出す)
		bool listOpen = false;
		std::vector<Item> items;
		int itemCursor = 0;
	};

	// 文書を開く。開けなければ nullptr (ログに理由)
	static std::unique_ptr<ConfigView> Open();
	~ConfigView();

	// 1 dp を何画素にするか
	void SetScale(double scale);
	// 出すものを渡す (前と違うところだけ文書に反映する)
	void Show(Model model);
	void Draw();

	// マウスの位置と左ボタン (毎ティック。色の変化・つまみ・入力欄の中の選択に使う)
	void SetPointer(int x, int y, bool pressed);
	// 点 (画面の座標) にある部品。name は文書の part (無ければ空)、index・sub はその行・行の中の番号 (無ければ -1)
	class Part {
	public:
		std::string name;
		int index = -1, sub = -1;
	};
	Part PartAt(int x, int y) const;

	// ---- 送り (dp) ----
	double ListOffset() const;                 // 一覧の送る先
	void SetListOffset(double offset);         // すぐにその位置にする (次に描くとき)
	void Wheel(int notches);                   // ホイール (プルダウンを開いていればそちら、無ければ一覧を送る)
	void KeepRowVisible();                     // 選んでいる行が見える所まで一覧を送る (次に描くとき)
	void KeepItemVisible(bool smooth);         // 選んでいる行が見える所までプルダウンを送る (次に描くとき)
	std::pair<int, int> VisibleItems() const;  // プルダウンの、全体が見えている最初と最後の行

	// ---- 文字の入力欄 (Row::edit) ----
	void BeginText(std::string text, bool selectAll); // 次に描くとき、入力欄に text を入れて入力を始める
	std::string Text() const;
	bool InText(int x, int y) const; // 点が入力欄の中か
	ui::UiView::TextEnd TakeTextEnd();
	void EndText();                  // 入力をやめる (欄は、次に Show で Row::edit を空にすると無くなる)

private:
	class Impl;
	explicit ConfigView(std::unique_ptr<Impl> impl);
	std::unique_ptr<Impl> impl_;
};

} // namespace tmg
