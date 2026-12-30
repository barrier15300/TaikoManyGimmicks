#pragma once
#include "App/GameContext.h"
#include "Core/KeyRepeat.h"
#include "Scenes/ConfigView.h"
#include "Util/Spring.h"

namespace tmg {

// 設定画面 (旧 ConfigProcess / ConfigDraw を作り直したもの)
//
//   左: ページ (ゲーム・判定・音・表示・スキン・録画・その他・キー・ショートカット。スキンのページには、今のスキンの設定も並べる)
//   右: 項目の一覧。型に合わせて、真偽値はトグル、選択肢は ◀ ▶、数は − + と直接入力、文字列は入力欄で変える
//       (候補のある文字列 (SettingInfo::list) は ▼ のプルダウンからも選べる)
//   下: 選んでいる項目の説明・型・範囲・今の値・既定値と、操作の案内
//
// ここは、何を出すか (BuildModel) と、操作で何をするかを受け持つ。形・色・配置は文書 (src/Ui/config.rml・config.rcss) と ConfigView にある。
//
// 項目の定義 (名前・型・範囲・説明・既定値・反映の処理) は GameConfig::Settings() の表で、「/」コマンドと同じもの。
// 値を変えたらすぐ反映し (SettingActions)、すぐ config.json に保存する (←→ を押し続けている間は、離したときに保存する)。
// 値の入力中とキー割り当て待ちの間は、すべてのキーをこの画面で受け取る (ショートカットキー・「/」コマンドは反応しない)。
//
// 操作:
//   キーボード: ↑↓ 項目を選ぶ / ←→ 値を変える (Shift で ×10、Ctrl で ×0.1) / Enter 切り替え・入力・割り当て /
//               Delete 既定値に戻す / BackSpace 割り当てを外す (キー) / Tab・Shift+Tab・PageUp・PageDown ページ / Esc 戻る
//   マウス:     クリックで選ぶ・押す / ホイールで一覧を動かす / 右クリックで戻る (入力中・割り当て待ちは取り消し)
//
// 大きさ: スキンの画面の大きさではなく、ウィンドウの画素の数で描く (FillsWindow。ウィンドウいっぱいに、拡大も縮小もせずに出る)。
//         文書の長さ (dp) は 1280 × 720 の画面で読みやすい大きさで決めてあり、倍率 (設定 ConfigGuiScale。0 ならウィンドウの高さ / 720) を掛けて描く
class ConfigScene : public Scene {
public:
	explicit ConfigScene(GameContext& ctx);
	void OnEnter() override;
	void OnExit() override;
	void Update() override;
	void Draw() override;
	bool CapturesAllKeys() const override { return editing_ || capture_.has_value() || dropdown_.has_value(); }
	bool FillsWindow() const override { return true; }

private:
	enum class PageKind { Settings, Keys, Shortcuts };
	class Page {
	public:
		const char* title = "";
		PageKind kind = PageKind::Settings;
		std::vector<const SettingInfo*> items; // Settings のページの項目 (表の順)
		int cursor = 0;                         // 選んでいる行 (キーのページは打面)
		double scroll = 0;                      // 一覧を送った量 (dp。ほかのページから戻ったときのため)
	};
	// キー割り当て待ちの対象
	class Capture {
	public:
		bool shortcut = false;
		DrumPad pad = DrumPad::LeftKa;
		int slot = 0;
		ShortcutId id = ShortcutId::AutoPlayFlag;
	};
	// プルダウンの 1 行
	class ListItem {
	public:
		std::string value;    // 選んだときに設定する値
		std::string label;    // 出す文字
		std::string note;     // 右に薄く出す補足
		std::string mark;     // 左の印 (ConfigView::Item::mark。今の値の印は、出すときに付ける)
		bool enabled = true;  // 選べるか (「調べています…」などは選べない)
		bool typeIn = false;  // 「直接入力…」(入力欄で書く)
		bool caption = false; // 見出し (enabled も false にする)
	};
	// 開いているプルダウン
	class Dropdown {
	public:
		const SettingInfo* info = nullptr;
		int cursor = 0;       // 選んでいる行
		bool byMouse = false; // 最後に動かしたのがマウス (乗っている行を選ぶ)。キーで動かしたら、マウスを動かすまで選ばない
		int mouseX = 0, mouseY = 0; // 前に見たマウスの位置
		int count = 0;        // 前に見た行の数
		bool chosen = false;  // 選ぶ行を動かしたか (動かすまでは、行が増えても (エンコーダを調べ終わったとき)、今の値の行を選んでおく)
	};

	// ---- 処理 ----
	void UpdateKeyboard();
	void UpdateMouse();
	void UpdateEditing();
	void UpdateCapture();
	void UpdateDropdown();
	void Press(const ConfigView::Part& part); // 部品を左クリックした
	void PointView();                         // マウスの位置を文書に渡す
	void OpenDropdown(const SettingInfo& info);
	int CurrentItem(const SettingInfo& info, const std::vector<ListItem>& items) const; // 今の値の行 (無ければ、最初の選べる行)
	void CloseDropdown();
	void ChooseListItem(const SettingInfo& info, const ListItem& item);
	// プルダウンの候補 (調べている途中の結果も出す)
	std::vector<ListItem> ListItems(const SettingInfo& info) const;
	bool Repeat(int key); // 押した瞬間と、押し続けたときの繰り返し

	void SwitchPage(int page);
	int RowCount(const Page& page) const;
	void MoveCursor(int delta);
	void Step(const SettingInfo& info, int direction); // ←→・−+・トグル・選択肢
	void Activate();                                   // Enter
	void ResetSelected();                              // Delete: 既定値に戻す
	void ClearSelectedKey();                           // BackSpace: 割り当てを外す
	void BeginEdit(const SettingInfo& info);
	void BeginCapture(const Capture& capture);
	void BeginPadCapture(DrumPad pad, int slot);
	void BeginShortcutCapture(ShortcutId id);
	void ResetShortcut(const ShortcutInfo& info); // 既定のキーに戻して保存する
	void ChangeSetting(const SettingInfo& info, const std::string& value, bool saveNow);
	void SaveKeys(const std::string& done);
	void FlushSave(bool force);
	void SetStatus(std::string text, bool error);
	void Back();
	// フォルダの一覧 (SettingList::Folders): フォルダを外す・選んで足す
	void RemoveFolder(const SettingInfo& info, const std::string& folder);
	void AddFolder(const SettingInfo& info, const std::string& folder);

	// ---- 出すもの ----
	ConfigView::Model BuildModel() const;
	ConfigView::Row SettingRow(const SettingInfo& info) const;
	ConfigView::Row ShortcutRow(const ShortcutInfo& info) const;
	ConfigView::Pad PadRow(DrumPad pad) const;
	std::vector<ConfigView::Item> DropdownRows() const;
	void DescribeSetting(ConfigView::Model& model, const SettingInfo& info) const;
	void DescribePad(ConfigView::Model& model, DrumPad pad) const;
	void DescribeShortcut(ConfigView::Model& model, const ShortcutInfo& info) const;
	// 項目の、設定画面に出す名前・説明・小さく出す名前 (スキンの設定は訳した文がもう入っている。名前は Lua で読む形)
	std::string LabelOf(const SettingInfo& info) const;
	std::string DescriptionOf(const SettingInfo& info) const;
	std::string NameOf(const SettingInfo& info) const;
	// 打面の枠の数 (割り当てたキーの数と、上限に達していなければ「追加」の枠)
	int KeySlotCount(DrumPad pad) const;
	// キーの使われ方 (重なりの警告): key を割り当てている、自分以外の打面・ショートカットの名前
	std::vector<std::string> OtherUsesOfPadKey(int key, DrumPad pad, int slot) const;
	std::vector<std::string> OtherUsesOfShortcut(const ShortcutKey& key, ShortcutId id) const;

	// ---- 大きさ (設定 ConfigGuiScale) ----
	// 倍率を大きくしても、画面がこれ (dp) より狭くならないようにする (項目の値の欄・キーの枠が収まる大きさ)
	static inline constexpr int MinLayoutWidth = 960;
	static inline constexpr int MinLayoutHeight = 540;
	double Scale() const; // 今の設定とウィンドウの大きさでの倍率
	// 背景の模様 (ページ・一覧の送り・マウスに合わせて、奥のものほどゆっくり動かす視差効果)
	void DrawBackdrop();

	// スキンのページ: 表の項目 (スキン・隠す要素) の後ろに、今のスキンの設定 (Skin::Settings) を並べる。
	// スキンを読み直したか言葉を変えたら作り直す (その行のプルダウン・入力を開いている間は待つ)
	void RefreshSkinItems();
	std::vector<SettingInfo> skinItems_; // 今のスキンの設定 (今の言葉の文を入れたもの)
	int skinPage_ = -1;                  // スキンのページの番号
	size_t skinTableItems_ = 0;          // スキンのページの、表の項目の数
	int skinGeneration_ = -1;            // skinItems_ を作ったときの Skin::Generation
	std::string skinLanguage_;           // skinItems_ を作ったときの言葉

	Page& CurrentPage() { return pages_[(size_t)pageIndex_]; }
	const Page& CurrentPage() const { return pages_[(size_t)pageIndex_]; }

	GameContext& ctx_;
	std::unique_ptr<ConfigView> view_; // 見た目 (この画面にいる間だけ。文書を開けなければ nullptr)
	std::vector<Page> pages_;
	int pageIndex_ = 0;
	int keySlot_ = 0;           // キーのページで選んでいる割り当て番号 (割り当ての数ちょうどなら「追加」の枠)
	bool pointerDown_ = false;  // 左ボタンを押している (この画面が受けたクリックから、離すまで)

	bool editing_ = false;      // 値の文字入力中
	const SettingInfo* editInfo_ = nullptr;
	std::optional<Capture> capture_; // キー割り当て待ち
	std::optional<Dropdown> dropdown_; // 開いているプルダウン
	std::vector<Localization::Available> languages_; // 言語の一覧 (プルダウンを開いたときに読む)
	const SettingInfo* pickingFor_ = nullptr; // フォルダを選ぶ窓を出している項目

	bool pendingSave_ = false;  // 変えたがまだ保存していない (←→ を押し続けている間)
	static inline constexpr double StatusSeconds = 6;
	std::string status_;        // 上に出す結果
	bool statusError_ = false;
	Stopwatch statusTimer_;

	KeyRepeat repeat_;          // 押し続けている矢印キー

	// 今出している背景のずれ (一覧やページより、ゆっくり付いてくる)
	static inline constexpr double BackdropSeconds = 0.9;
	Spring backdropX_{ BackdropSeconds }, backdropY_{ BackdropSeconds };
	double backdropTime_ = -1; // 前に描いた時刻 (この画面に入ったばかりなら負)
};

} // namespace tmg
