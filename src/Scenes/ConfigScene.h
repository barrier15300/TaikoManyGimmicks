#pragma once
#include "App/GameContext.h"
#include "Core/KeyRepeat.h"

namespace tmg {

// 設定画面 (旧 ConfigProcess / ConfigDraw を作り直したもの)
//
//   左: ページ (ゲーム・判定・音・表示・スキン・録画・その他・キー・ショートカット。スキンのページには、今のスキンの設定も並べる)
//   右: 項目の一覧。型に合わせて、真偽値はトグル、選択肢は ◀ ▶、数は − + と直接入力、文字列は入力欄で変える
//       (候補のある文字列 (SettingInfo::list) は ▼ のプルダウンからも選べる)
//   下: 選んでいる項目の説明・型・範囲・今の値・既定値と、操作の案内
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
// 大きさ: 配置は「配置の px」(1280 × 720 の画面で読みやすい大きさ) で決め、描くときに倍率 (設定 ConfigGuiScale。0 なら画面の高さ / 720) を掛ける。
// マウスの位置は倍率で割って配置の px にする。フォントは倍率を掛けた大きさで作る (文字をぼかさないため)
class ConfigScene : public Scene {
public:
	explicit ConfigScene(GameContext& ctx);
	void OnEnter() override;
	void OnExit() override;
	void Update() override;
	void Draw() override;
	bool CapturesAllKeys() const override { return editing_ || capture_.has_value() || dropdown_.has_value(); }

private:
	enum class PageKind { Settings, Keys, Shortcuts };
	struct Page {
		const char* title = "";
		PageKind kind = PageKind::Settings;
		std::vector<const SettingInfo*> items; // Settings のページの項目 (表の順)
		int cursor = 0;                         // 選んでいる行 (キーのページは打面)
		int scroll = 0;                         // 一覧の先頭に出している行
		double shown = 0;                       // 今出している先頭の位置 (行。scroll へなめらかに寄せる)
	};
	// キー割り当て待ちの対象
	struct Capture {
		bool shortcut = false;
		DrumPad pad = DrumPad::LeftKa;
		int slot = 0;
		ShortcutId id = ShortcutId::AutoPlayFlag;
	};
	struct Rect {
		int x = 0, y = 0, w = 0, h = 0;
		bool Contains(int px, int py) const { return px >= x && px < x + w && py >= y && py < y + h; }
		int Right() const { return x + w; }
		int Bottom() const { return y + h; }
	};
	// 設定の行の中の部品 (マウスの当たり判定と描画で共通)
	struct RowParts {
		Rect row;
		Rect value;   // 値の部分全体
		Rect minus;   // 数: −
		Rect box;     // 数: 値の欄 (クリックで直接入力) / 文字列: 入力欄 / 選択: 名前 / キー: キーの欄
		Rect open;    // 候補のある文字列: ▼ (プルダウンを開く)
		Rect plus;    // 数: +
		Rect left;    // 選択: ◀
		Rect right;   // 選択: ▶
		Rect toggle;  // 真偽値
		Rect reset;   // 既定値に戻す (既定値と違うときだけ)
		std::array<Rect, 4> presets{}; // 数: すぐ設定できる値のボタン (SettingInfo::presets)
		int presetCount = 0;
		int leftEdge = 0; // 値の部分 (すぐ設定できる値のボタンも含む) の左端
	};

	// プルダウンの 1 行
	struct ListItem {
		std::string value;    // 選んだときに設定する値
		std::string label;    // 出す文字
		bool enabled = true;  // 選べるか (「調べています…」などは選べない)
		bool typeIn = false;  // 「直接入力…」(入力欄で書く)
	};
	// 開いているプルダウン
	struct Dropdown {
		const SettingInfo* info = nullptr;
		Rect anchor;     // 開いた行の値の部分 (この下か上に出す)
		int cursor = 0;  // 選んでいる行
		int scroll = 0;  // 先頭に出している行
	};
	int hoverX_ = -1, hoverY_ = -1; // プルダウンでマウスが最後にあった位置
	static inline constexpr int DropdownItemHeight = 30;
	static inline constexpr int DropdownMaxRows = 9;

	// ---- 処理 ----
	void UpdateKeyboard();
	void UpdateMouse();
	void UpdateEditing();
	void UpdateCapture();
	void UpdateDropdown();
	void OpenDropdown(const SettingInfo& info, const Rect& anchor);
	void CloseDropdown();
	void ChooseListItem(const SettingInfo& info, const ListItem& item);
	// プルダウンの候補 (調べている途中の結果も出す)
	std::vector<ListItem> ListItems(const SettingInfo& info) const;
	Rect DropdownRect(int count) const;
	Rect DropdownItemRect(int visibleIndex, int count) const;
	bool Repeat(int key); // 押した瞬間と、押し続けたときの繰り返し

	void SwitchPage(int page);
	void MoveCursor(int delta);
	void EnsureVisible(Page& page);
	void Step(const SettingInfo& info, int direction); // ←→・−+・トグル・選択肢
	void Activate();                                   // Enter
	void ResetSelected();                              // Delete: 既定値に戻す
	void ClearSelectedKey();                           // BackSpace: 割り当てを外す
	void BeginEdit(const SettingInfo& info, const std::string& text);
	void BeginCapture(const Capture& capture);
	void BeginPadCapture(DrumPad pad, int slot);
	void BeginShortcutCapture(ShortcutId id);
	void ResetShortcut(const ShortcutInfo& info); // 既定のキーに戻して保存する
	void ChangeSetting(const SettingInfo& info, const std::string& value, bool saveNow);
	void SaveKeys(const std::string& done);
	void FlushSave(bool force);
	void SetStatus(std::string text, bool error);
	void Back();

	// ---- 大きさ (設定 ConfigGuiScale) ----
	// 倍率を大きくしても、配置の画面がこれより狭くならないようにする (項目の値の欄・キーの枠が収まる大きさ)
	static inline constexpr int MinLayoutWidth = 960;
	static inline constexpr int MinLayoutHeight = 540;
	double WantedScale() const;  // 今の設定と画面の大きさでの倍率
	void UpdateScale();          // 倍率を決め直す (変わったらフォントを作り直す)
	int LayoutWidth() const;     // 配置の px での画面の幅・高さ
	int LayoutHeight() const;
	int ToScreen(int v) const;   // 配置の px → 画面の px
	int ToLayout(int px) const;  // 画面の px → 配置の px
	int MouseX() const;          // マウスの位置 (配置の px)
	int MouseY() const;
	// 塗る・枠を描く・描く範囲を切る (配置の px で受け取って、倍率を掛ける)
	void Fill(int x, int y, int w, int h, Color color) const;
	void Frame(int x, int y, int w, int h, Color color) const;
	void SetClip(int x1, int y1, int x2, int y2) const;
	double scale_ = 1;           // 今の倍率
	double fontScale_ = 0;       // フォントを作ったときの倍率 (0 ならまだ作っていない)

	// 倍率に合わせて作るフォント。位置と幅は配置の px で受け渡す
	class ScaledFont {
	public:
		// size・edge は配置の px (倍率を掛けて作る)。thick は Font::Create と同じ
		void Create(int size, int thick, int edge, double scale);
		bool IsValid() const { return font_.IsValid(); }
		const Font& Raw() const { return font_; } // 画面の px で描くとき (文字入力欄)
		int Width(const std::string& text) const;
		void Draw(float x, float y, const std::string& text, Color color, Color edgeColor = 0) const;
	private:
		Font font_;
		double scale_ = 1;
	};

	// ---- 配置 ----
	Rect TabRect(int index) const;
	Rect ListRect() const;
	Rect DetailRect() const;
	static inline constexpr int RowPitch = 54;
	int VisibleRows() const;
	RowParts PartsOf(int visibleIndex, const SettingInfo* info, bool hasReset) const;
	RowParts ShortcutPartsOf(int visibleIndex, bool hasReset) const;
	Rect KeyCellRect(int padRow, int slot) const;
	// 打面の枠の数 (割り当てたキーの数と、上限に達していなければ「追加」の枠)
	int KeySlotCount(DrumPad pad) const;
	// 1 行に並べる枠の数 (どの打面の枠も入る数。10 より少なくはしない)
	int KeyColumns() const;

	// ---- 描画 ----
	void DrawHeader() const;
	void DrawTabs() const;
	void DrawSettingsPage(const Page& page) const;
	void DrawKeysPage(const Page& page) const;
	void DrawShortcutsPage(const Page& page) const;
	void DrawDetail() const;
	void DrawDropdown() const;
	void DrawScrollBar(const Page& page, int count) const;
	void DrawBackdrop() const;
	void AnimateScroll();     // 出している一覧の位置を、送った位置へ寄せる (毎ティック)
	int RowShift() const;     // 一覧の行を、送った位置からずらして出す量 (px。動いている間だけ 0 でない)
	// 描く行の範囲 (送った先頭からの番号。動いている間は、見えてくる行・出ていく行も含む)
	std::pair<int, int> DrawnRows(const Page& page) const;
	double scrollTime_ = -1;  // AnimateScroll を前に呼んだ時刻 // 背景の模様 (ページ・一覧の送り・マウスに合わせて、奥のものほどゆっくり動かす視差効果)
	// フォルダの一覧 (SettingList::Folders): フォルダを外す・選んで足す
	void RemoveFolder(const SettingInfo& info, const std::string& folder);
	void AddFolder(const SettingInfo& info, const std::string& folder);
	const SettingInfo* pickingFor_ = nullptr; // フォルダを選ぶ窓を出している項目
	// 視差効果: 今出している背景のずれ (目標へなめらかに寄せる)
	mutable double backdropX_ = 0, backdropY_ = 0;
	mutable double backdropTime_ = -1;
	void DrawRowBack(const Rect& rect, bool selected, bool hovered) const;
	void DrawButton(const Rect& rect, const std::string& text, bool hovered, bool enabled = true) const;
	void DrawSettingValue(const RowParts& parts, const SettingInfo& info, bool selected) const;
	// 幅に収まらない文字列は末尾を "…" にする
	std::string Fit(const ScaledFont& font, const std::string& text, int width) const;
	// 幅で折り返す (結果は同じ引数の間だけ覚えておく)
	const std::vector<std::string>& Wrap(const ScaledFont& font, const std::string& text, int width) const;

	// キーの使われ方 (重なりの警告): key を割り当てている、自分以外の打面・ショートカットの名前
	std::vector<std::string> OtherUsesOfPadKey(int key, DrumPad pad, int slot) const;
	std::vector<std::string> OtherUsesOfShortcut(const ShortcutKey& key, ShortcutId id) const;

	// スキンのページ: 表の項目 (スキン・隠す要素) の後ろに、今のスキンの設定 (Skin::Settings) を並べる。
	// スキンを読み直したか言葉を変えたら作り直す (その行のプルダウン・入力を開いている間は待つ)
	void RefreshSkinItems();
	// 項目の、設定画面に出す名前・説明・小さく出す名前 (スキンの設定は訳した文がもう入っている。名前は Lua で読む形)
	std::string LabelOf(const SettingInfo& info) const;
	std::string DescriptionOf(const SettingInfo& info) const;
	std::string NameOf(const SettingInfo& info) const;
	std::vector<SettingInfo> skinItems_; // 今のスキンの設定 (今の言葉の文を入れたもの)
	int skinPage_ = -1;                  // スキンのページの番号
	size_t skinTableItems_ = 0;          // スキンのページの、表の項目の数
	int skinGeneration_ = -1;            // skinItems_ を作ったときの Skin::Generation
	std::string skinLanguage_;           // skinItems_ を作ったときの言葉

	Page& CurrentPage() { return pages_[pageIndex_]; }
	const Page& CurrentPage() const { return pages_[pageIndex_]; }

	GameContext& ctx_;
	std::vector<Page> pages_;
	int pageIndex_ = 0;
	int keySlot_ = 0;           // キーのページで選んでいる割り当て番号 (割り当ての数ちょうどなら「追加」の枠)

	bool editing_ = false;      // 値の文字入力中
	const SettingInfo* editInfo_ = nullptr;
	TextInput input_;           // 文字入力欄
	std::optional<Capture> capture_; // キー割り当て待ち
	std::optional<Dropdown> dropdown_; // 開いているプルダウン

	bool pendingSave_ = false;  // 変えたがまだ保存していない (←→ を押し続けている間)
	std::string status_;        // ヘッダーに出す結果
	bool statusError_ = false;
	Stopwatch statusTimer_;

	KeyRepeat repeat_;          // 押し続けている矢印キー

	ScaledFont titleFont_;      // 見出し
	ScaledFont itemFont_;       // 項目の名前・値
	ScaledFont textFont_;       // 説明
	ScaledFont smallFont_;      // 設定の名前・案内

	// Wrap の結果 (描画のたびに測り直さない)
	mutable std::string wrapText_;
	mutable int wrapWidth_ = 0;
	mutable std::vector<std::string> wrapLines_;
};

} // namespace tmg
