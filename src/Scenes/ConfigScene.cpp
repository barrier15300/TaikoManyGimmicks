#include "Scenes/ConfigScene.h"
#include "Util/Localization.h"
#include "App/SettingActions.h"
#include "Core/Clock.h"
#include "Record/RecordContainers.h"
#include "Sdl/System.h"
#include "Util/Encoding.h"
#include <filesystem>
#include "Util/NumberParse.h"
#include "Util/Text.h"

namespace tmg {

namespace {

// ---- 色 ----
constexpr Color kBack = Rgb(22, 24, 30);
constexpr Color kPanel = Rgb(32, 35, 44);
constexpr Color kRow = Rgb(38, 42, 53);
constexpr Color kRowHover = Rgb(46, 51, 64);
constexpr Color kRowSelected = Rgb(58, 64, 82);
constexpr Color kAccent = Rgb(245, 130, 60);
constexpr Color kKa = Rgb(70, 170, 230);
constexpr Color kText = Rgb(236, 239, 245);
constexpr Color kSub = Rgb(150, 158, 176);
constexpr Color kEdge = Rgb(16, 18, 22);
constexpr Color kGood = Rgb(90, 200, 130);
constexpr Color kBad = Rgb(240, 90, 90);
constexpr Color kOff = Rgb(84, 90, 106);
constexpr Color kField = Rgb(26, 29, 37);

// 長押しの繰り返し (秒)

// スキンの画面 (SkinScreen の順) の、設定画面に出す名前
constexpr std::array<const char*, (size_t)SkinScreen::Count> kSkinScreenLabels = {
	TrKey("タイトル画面"), TrKey("選曲画面"), TrKey("読み込み画面"), TrKey("演奏画面"), TrKey("結果画面"), TrKey("一時停止の画面") };

// 候補から選ぶだけの文字列の項目 (入力欄をクリックしても、直接入力せずに候補を出す)
bool ListOnly(const SettingInfo& info) {
	return info.list == SettingList::Skins || info.list == SettingList::SkinElements;
}

// UTF-8 の 1 文字のバイト数
size_t CharLength(unsigned char lead) {
	if (lead < 0x80) { return 1; }
	if ((lead >> 5) == 0x6) { return 2; }
	if ((lead >> 4) == 0xE) { return 3; }
	if ((lead >> 3) == 0x1E) { return 4; }
	return 1;
}

// 値の小数点以下の桁数 (最大 max 桁)
int DecimalsOf(double value, int max) {
	int digits = 0;
	double scaled = std::abs(value);
	while (digits < max && std::abs(scaled - std::round(scaled)) > 1e-9 * (std::max)(1.0, scaled)) {
		scaled *= 10;
		++digits;
	}
	return digits;
}

} // namespace

ConfigScene::ConfigScene(GameContext& ctx) : ctx_(ctx) {
	// ページ: 設定の分類ごと + キー + ショートカット
	const std::pair<const char*, SettingCategory> categories[] = {
		{ TrKey("ゲーム"), SettingCategory::Game }, { TrKey("判定"), SettingCategory::Judge }, { TrKey("音"), SettingCategory::Sound },
		{ TrKey("表示"), SettingCategory::Display }, { TrKey("スキン"), SettingCategory::Skin }, { TrKey("録画"), SettingCategory::Record },
		{ TrKey("その他"), SettingCategory::Other },
	};
	for (const auto& [title, category] : categories) {
		Page page;
		page.title = title;
		page.kind = PageKind::Settings;
		for (const SettingInfo& info : GameConfig::Settings()) {
			if (info.category == category) { page.items.push_back(&info); }
		}
		if (category == SettingCategory::Skin) {
			skinPage_ = (int)pages_.size();
			skinTableItems_ = page.items.size();
		}
		pages_.push_back(std::move(page));
	}
	Page keys;
	keys.title = TrKey("キー");
	keys.kind = PageKind::Keys;
	pages_.push_back(std::move(keys));
	Page shortcuts;
	shortcuts.title = TrKey("ショートカット");
	shortcuts.kind = PageKind::Shortcuts;
	pages_.push_back(std::move(shortcuts));
}

void ConfigScene::OnEnter() {
	UpdateScale(); // (フォントは sys::Initialize の後に作る: 最初に入ったとき)
	editing_ = false;
	capture_.reset();
	dropdown_.reset();
	RefreshSkinItems();
	if (const char* test = std::getenv("TMG_TEST_CONFIG")) {
		// (テスト: "ページ[,行[,1]]"。行を選び、3 つ目が 1 ならその行のプルダウンを開く)
		const std::vector<std::string> parts = Text::Split(test, ',');
		auto part = [&parts](size_t i) { return i < parts.size() ? NumberParse::Leading<int>(parts[i]) : 0; };
		const int page = part(0), row = part(1), open = part(2);
		SwitchPage(std::clamp(page, 0, (int)pages_.size() - 1));
		Page& current = CurrentPage();
		if (current.kind == PageKind::Settings && !current.items.empty()) {
			current.cursor = std::clamp(row, 0, (int)current.items.size() - 1);
			EnsureVisible(current);
			if (open == 1) {
				const SettingInfo& info = *current.items[(size_t)current.cursor];
				OpenDropdown(info, PartsOf(current.cursor - current.scroll, &info, false).value);
			}
		}
	}
	status_.clear();
	statusTimer_.Stop();
	repeat_.Reset();
}

void ConfigScene::OnExit() {
	if (editing_) {
		input_.Reset();
		editing_ = false;
	}
	capture_.reset();
	dropdown_.reset();
	FlushSave(true);
}

// ------------------------------------------------------------
// 処理
// ------------------------------------------------------------

void ConfigScene::AnimateScroll() {
	const double now = Clock::NowSec();
	const double dt = scrollTime_ < 0 ? 0 : std::clamp(now - scrollTime_, 0.0, 0.1);
	scrollTime_ = now;
	for (Page& page : pages_) {
		// (指数で寄せる: 1 行送ると、およそ 0.15 秒で着く)
		page.shown += (page.scroll - page.shown) * (1 - std::exp(-dt * 18));
		if (std::abs(page.scroll - page.shown) < 0.002) { page.shown = page.scroll; }
	}
}

int ConfigScene::RowShift() const {
	const Page& page = CurrentPage();
	return (int)std::lround((page.scroll - page.shown) * RowPitch);
}

std::pair<int, int> ConfigScene::DrawnRows(const Page& page) const {
	const double from = page.shown - page.scroll;
	return { (int)std::floor(from), (int)std::ceil(from + VisibleRows()) };
}

void ConfigScene::RefreshSkinItems() {
	if (ctx_.skin.Generation() == skinGeneration_ && ctx_.lang.Code() == skinLanguage_) { return; }
	// (開いているプルダウン・入力がスキンの設定の行なら、閉じるまで待つ。その行を指しているので)
	if ((dropdown_ && dropdown_->info->IsSkinSetting()) || (editing_ && editInfo_->IsSkinSetting())) { return; }
	skinGeneration_ = ctx_.skin.Generation();
	skinLanguage_ = ctx_.lang.Code();
	skinItems_.clear();
	for (const SkinSetting& setting : ctx_.skin.Settings()) { skinItems_.push_back(setting.InLanguage(skinLanguage_)); }
	Page& page = pages_[(size_t)skinPage_];
	page.items.resize(skinTableItems_);
	for (const SettingInfo& info : skinItems_) { page.items.push_back(&info); }
	page.cursor = std::clamp(page.cursor, 0, (std::max)(0, (int)page.items.size() - 1));
	page.scroll = std::clamp(page.scroll, 0, (std::max)(0, (int)page.items.size() - VisibleRows()));
}

std::string ConfigScene::LabelOf(const SettingInfo& info) const { return info.IsSkinSetting() ? info.label : ctx_.lang.Tr(info.label); }

std::string ConfigScene::DescriptionOf(const SettingInfo& info) const {
	if (!info.IsSkinSetting()) { return ctx_.lang.Tr(info.description); }
	return info.description.empty() ? ctx_.lang.Format("スキン {0} の設定 (スキンの skinconfig.json の Settings に書いてあるもの)", ctx_.skin.FolderName()) : info.description;
}

std::string ConfigScene::NameOf(const SettingInfo& info) const { return info.IsSkinSetting() ? "settings." + info.name : info.name; }

void ConfigScene::Update() {
	UpdateScale();
	AnimateScroll();
	RefreshSkinItems();
	if (std::string picked; sys::TakePickedFolder(picked) && pickingFor_ != nullptr) {
		AddFolder(*pickingFor_, picked);
		pickingFor_ = nullptr;
	}
	if (editing_) {
		UpdateEditing();
		return;
	}
	if (capture_) {
		UpdateCapture();
		return;
	}
	if (dropdown_) {
		UpdateDropdown();
		FlushSave(false);
		return;
	}
	UpdateMouse();
	if (!editing_ && !capture_ && ctx_.scene.Is(SceneId::Config)) { UpdateKeyboard(); }
	FlushSave(false);
}

bool ConfigScene::Repeat(int key) {
	const KeyboardInput& input = ctx_.input;
	return repeat_.Update(key, input.Triggered(key), input.IsDown(key), ctx_.config.KeyRepeatDelaySeconds(), ctx_.config.KeyRepeatIntervalSeconds());
}

void ConfigScene::UpdateKeyboard() {
	const KeyboardInput& input = ctx_.input;
	if (input.Triggered(Key::Escape)) {
		Back();
		return;
	}
	// ページの切り替え
	if (input.Triggered(Key::Tab)) { SwitchPage(pageIndex_ + (input.ShiftDown() ? -1 : 1)); return; }
	if (input.Triggered(Key::PgUp)) { SwitchPage(pageIndex_ - 1); return; }
	if (input.Triggered(Key::PgDn)) { SwitchPage(pageIndex_ + 1); return; }

	Page& page = CurrentPage();
	if (Repeat(Key::Up)) { MoveCursor(-1); }
	if (Repeat(Key::Down)) { MoveCursor(1); }
	const bool left = Repeat(Key::Left);
	const bool right = Repeat(Key::Right);
	if (left || right) {
		if (page.kind == PageKind::Settings && !page.items.empty()) {
			const SettingInfo& info = *page.items[page.cursor];
			// 文字列は ←→ では変えない (Enter で入力)
			if (info.type != SettingType::String) { Step(info, right ? 1 : -1); }
		}
		else if (page.kind == PageKind::Keys) {
			keySlot_ = std::clamp(keySlot_ + (right ? 1 : -1), 0, KeySlotCount(KeyConfig::Pads[page.cursor]) - 1);
		}
	}
	if (input.Triggered(Key::Return) || input.Triggered(Key::NumpadEnter)) { Activate(); }
	else if (input.Triggered(Key::Delete)) { ResetSelected(); }
	else if (input.Triggered(Key::Back)) { ClearSelectedKey(); }
}

void ConfigScene::UpdateMouse() {
	MouseInput& mouse = ctx_.mouse;
	Page& page = CurrentPage();

	// ホイール: 一覧を動かす (選んでいる行は変えない)
	if (mouse.Wheel() != 0 && page.kind != PageKind::Keys) {
		const int count = page.kind == PageKind::Settings ? (int)page.items.size() : KeyConfig::kShortcutCount;
		const int maxScroll = (std::max)(0, count - VisibleRows());
		page.scroll = std::clamp(page.scroll - mouse.Wheel(), 0, maxScroll);
	}

	for (const MouseInput::Click& click : mouse.Presses()) {
		if ((click.button & Mouse::Right) != 0) {
			// キーのページで割り当ての枠の上なら、その割り当てを外す (後ろを詰める)
			if (page.kind == PageKind::Keys) {
				for (int r = 0; r < (int)KeyConfig::Pads.size(); ++r) {
					const DrumPad pad = KeyConfig::Pads[r];
					for (int s = 0; s < (int)ctx_.keys.Keys(pad).size(); ++s) {
						if (!KeyCellRect(r, s).Contains(ToLayout(click.x), ToLayout(click.y))) { continue; }
						page.cursor = r;
						keySlot_ = s;
						ClearSelectedKey();
						return;
					}
				}
			}
			Back();
			return;
		}
		if ((click.button & Mouse::Left) == 0) { continue; }
		const int x = ToLayout(click.x), y = ToLayout(click.y);
		for (int i = 0; i < (int)pages_.size(); ++i) {
			if (TabRect(i).Contains(x, y)) {
				SwitchPage(i);
				return;
			}
		}
		if (page.kind == PageKind::Settings) {
			for (int v = 0; v < VisibleRows(); ++v) {
				const int index = page.scroll + v;
				if (index >= (int)page.items.size()) { break; }
				const SettingInfo& info = *page.items[index];
				const bool hasReset = ctx_.config.ValueOf(info) != info.DefaultValue();
				const RowParts parts = PartsOf(v, &info, hasReset);
				if (!parts.row.Contains(x, y)) { continue; }
				page.cursor = index;
				if (hasReset && parts.reset.Contains(x, y)) { ChangeSetting(info, info.DefaultValue(), true); return; }
				for (int p = 0; p < parts.presetCount; ++p) {
					if (parts.presets[p].Contains(x, y)) {
						ChangeSetting(info, NumberParse::ToString(info.presets[p]), true);
						return;
					}
				}
				if (info.list != SettingList::None && (parts.open.Contains(x, y) || (ListOnly(info) && parts.box.Contains(x, y)))) { OpenDropdown(info, parts.value); }
				else if (info.type == SettingType::Bool && (parts.toggle.Contains(x, y) || parts.value.Contains(x, y))) { Step(info, 1); FlushSave(true); }
				else if (info.type == SettingType::Choice && parts.left.Contains(x, y)) { Step(info, -1); FlushSave(true); }
				else if (info.type == SettingType::Choice && parts.right.Contains(x, y)) { Step(info, 1); FlushSave(true); }
				else if (info.type == SettingType::Choice && parts.box.Contains(x, y)) { OpenDropdown(info, parts.value); } // 選択肢の一覧から選ぶ
				else if ((info.type == SettingType::Int || info.type == SettingType::Double) && parts.minus.Contains(x, y)) { Step(info, -1); FlushSave(true); }
				else if ((info.type == SettingType::Int || info.type == SettingType::Double) && parts.plus.Contains(x, y)) { Step(info, 1); FlushSave(true); }
				else if (info.type != SettingType::Bool && info.type != SettingType::Choice && parts.box.Contains(x, y)) {
					BeginEdit(info, ctx_.config.ValueOf(info));
				}
				return;
			}
		}
		else if (page.kind == PageKind::Keys) {
			for (int r = 0; r < (int)KeyConfig::Pads.size(); ++r) {
				for (int s = 0; s < KeySlotCount(KeyConfig::Pads[r]); ++s) {
					if (!KeyCellRect(r, s).Contains(x, y)) { continue; }
					page.cursor = r;
					keySlot_ = s;
					BeginPadCapture(KeyConfig::Pads[r], s);
					return;
				}
			}
		}
		else {
			for (int v = 0; v < VisibleRows(); ++v) {
				const int index = page.scroll + v;
				if (index >= KeyConfig::kShortcutCount) { break; }
				const ShortcutInfo& info = KeyConfig::Shortcuts()[index];
				const bool hasReset = ctx_.keys.Shortcut(info.id) != info.defaultKey;
				const RowParts parts = ShortcutPartsOf(v, hasReset);
				if (!parts.row.Contains(x, y)) { continue; }
				page.cursor = index;
				if (hasReset && parts.reset.Contains(x, y)) {
					ResetShortcut(info);
				}
				else if (parts.box.Contains(x, y)) {
					BeginShortcutCapture(info.id);
				}
				return;
			}
		}
	}
}

void ConfigScene::UpdateEditing() {
	TextInput::Status state = input_.State();
	// マウス: 右クリックで取り消し、入力欄の外を左クリックで決定
	for (const MouseInput::Click& click : ctx_.mouse.Presses()) {
		if ((click.button & Mouse::Right) != 0) { state = TextInput::Status::Canceled; }
		else if ((click.button & Mouse::Left) != 0 && state == TextInput::Status::Editing) {
			const Page& page = CurrentPage();
			const int v = page.cursor - page.scroll;
			const RowParts parts = PartsOf(v, editInfo_, false);
			if (!parts.box.Contains(ToLayout(click.x), ToLayout(click.y))) { state = TextInput::Status::Accepted; }
		}
	}
	if (state == TextInput::Status::Editing) { return; } // 入力中

	std::string text = input_.Text();
	std::erase(text, '\t');
	input_.Reset();
	editing_ = false;
	// 確定に使った Enter / Esc / クリックで画面が反応しないように
	ctx_.input.BlockNewPresses();
	ctx_.mouse.BlockNewPresses();
	if (state != TextInput::Status::Accepted) {
		SetStatus(ctx_.lang.Tr("入力を取り消しました"), false);
		return;
	}
	const SettingInfo& info = *editInfo_;
	SettingActions::Result result = SettingActions::Change(ctx_, info, text, false);
	if (!result.ok) {
		// 受け付けない値なら、入力した文字を残して入力し直してもらう
		SetStatus(result.message, true);
		BeginEdit(info, text);
		return;
	}
	pendingSave_ = true;
	SetStatus(result.message, false);
	FlushSave(true);
}

void ConfigScene::UpdateCapture() {
	const KeyboardInput& input = ctx_.input;
	const Capture capture = *capture_;
	// Esc とマウスのクリックは取り消し (割り当てない)
	if (input.Triggered(Key::Escape) || !ctx_.mouse.Presses().empty()) {
		capture_.reset();
		ctx_.input.BlockNewPresses();
		ctx_.mouse.BlockNewPresses();
		SetStatus(ctx_.lang.Tr("割り当てを取り消しました"), false);
		return;
	}
	// コマンドを開くキーは、ほかに割り当てると設定画面でもコマンドが開いてしまうので、ほかのショートカット・打面には割り当てない
	const int commandKey = ctx_.keys.Shortcut(ShortcutId::OpenCommand).key;
	const bool capturingCommand = capture.shortcut && capture.id == ShortcutId::OpenCommand;
	if (commandKey > 0 && input.Triggered(commandKey) && !capturingCommand) {
		SetStatus(ctx_.lang.Format("「{0}」はコマンドを開くキーなので割り当てられません (Esc で取り消し)", KeyConfig::KeyName(commandKey, ctx_.lang)), true);
		return;
	}
	for (int key = 1; key < 256; ++key) {
		if (!input.Triggered(key) || !KeyConfig::IsAssignable(key)) { continue; }
		if (capture.shortcut) {
			// Shift・Ctrl は組み合わせに使うので、それだけでは割り当てない (一緒に押すキーを待つ)
			if (KeyConfig::IsShiftKey(key) || KeyConfig::IsCtrlKey(key)) { continue; }
			const ShortcutKey shortcut{ key, input.ShiftDown(), input.CtrlDown() };
			ctx_.keys.SetShortcut(capture.id, shortcut);
			capture_.reset();
			ctx_.input.BlockNewPresses();
			ctx_.mouse.BlockNewPresses();
			std::string done = ctx_.lang.Format("{0} を {1} にしました", ctx_.lang.Tr(KeyConfig::InfoOf(capture.id).label), KeyConfig::ShortcutText(shortcut, ctx_.lang));
			const auto others = OtherUsesOfShortcut(shortcut, capture.id);
			if (!others.empty()) { done += ctx_.lang.Format(" ({0} と重なっています)", others.front()); }
			SaveKeys(done);
			return;
		}
		const bool adding = capture.slot >= (int)ctx_.keys.Keys(capture.pad).size();
		ctx_.keys.SetPadKey(capture.pad, capture.slot, key);
		capture_.reset();
		ctx_.input.BlockNewPresses();
		ctx_.mouse.BlockNewPresses();
		const std::string pad = ctx_.lang.Tr(KeyConfig::PadLabel(capture.pad));
		std::string done = adding ? ctx_.lang.Format("{0} に {1} を足しました", pad, KeyConfig::KeyName(key, ctx_.lang)) :
			ctx_.lang.Format("{0} の {1} 番目を {2} にしました", pad, capture.slot + 1, KeyConfig::KeyName(key, ctx_.lang));
		const auto others = OtherUsesOfPadKey(key, capture.pad, capture.slot);
		if (!others.empty()) { done += ctx_.lang.Format(" ({0} と重なっています)", others.front()); }
		SaveKeys(done);
		return;
	}
}

void ConfigScene::SwitchPage(int page) {
	const int count = (int)pages_.size();
	pageIndex_ = ((page % count) + count) % count;
	repeat_.Reset();
}

void ConfigScene::MoveCursor(int delta) {
	Page& page = CurrentPage();
	int count = 0;
	switch (page.kind) {
	case PageKind::Settings:  count = (int)page.items.size(); break;
	case PageKind::Keys:      count = (int)KeyConfig::Pads.size(); break;
	case PageKind::Shortcuts: count = KeyConfig::kShortcutCount; break;
	}
	if (count == 0) { return; }
	page.cursor = std::clamp(page.cursor + delta, 0, count - 1);
	if (page.kind == PageKind::Keys) { keySlot_ = std::clamp(keySlot_, 0, KeySlotCount(KeyConfig::Pads[page.cursor]) - 1); }
	EnsureVisible(page);
}

void ConfigScene::EnsureVisible(Page& page) {
	if (page.kind == PageKind::Keys) { return; }
	const int rows = VisibleRows();
	if (page.cursor < page.scroll) { page.scroll = page.cursor; }
	if (page.cursor >= page.scroll + rows) { page.scroll = page.cursor - rows + 1; }
}

// 値を 1 段階変える: 真偽値は切り替え、選択肢は前後、数は ± step (Shift で ×10、Ctrl で ×0.1 (小数のみ))
void ConfigScene::Step(const SettingInfo& info, int direction) {
	const std::string current = ctx_.config.ValueOf(info);
	switch (info.type) {
	case SettingType::Bool:
		ChangeSetting(info, current == "true" ? "false" : "true", false);
		return;
	case SettingType::Choice: {
		const std::vector<std::string> choices = info.Choices();
		const auto found = std::find(choices.begin(), choices.end(), current);
		const int index = found == choices.end() ? 0 : (int)(found - choices.begin());
		const int count = (int)choices.size();
		ChangeSetting(info, choices[((index + direction) % count + count) % count], false);
		return;
	}
	case SettingType::Int:
	case SettingType::Double: {
		double value = 0;
		if (!NumberParse::TryDouble(current, value)) { return; }
		double step = info.step;
		if (ctx_.input.ShiftDown()) { step *= 10; }
		if (ctx_.input.CtrlDown() && info.type == SettingType::Double) { step /= 10; }
		if (info.type == SettingType::Int) { step = (std::max)(1.0, std::round(step)); }
		double next = value + direction * step;
		// 0.1 + 0.2 のような誤差が残らないよう、刻みと今の値の桁で丸める
		const int digits = (std::max)(DecimalsOf(step, 6), DecimalsOf(value, 6));
		const double scale = std::pow(10.0, digits);
		next = std::round(next * scale) / scale;
		// 範囲の端で止める (min を含まない項目は、それより下げない)
		if (next > info.max) { next = info.max; }
		if (next < info.min || (info.minExclusive && next <= info.min)) {
			if (info.minExclusive) { return; }
			next = info.min;
		}
		if (next == value) { return; }
		ChangeSetting(info, info.type == SettingType::Int ? NumberParse::ToString((long long)std::llround(next)) : NumberParse::ToString(next), false);
		return;
	}
	case SettingType::String:
		return;
	}
}

void ConfigScene::Activate() {
	Page& page = CurrentPage();
	EnsureVisible(page); // ホイールで一覧を動かしていても、入力欄・割り当て待ちの行を見えるようにする
	switch (page.kind) {
	case PageKind::Settings: {
		if (page.items.empty()) { return; }
		const SettingInfo& info = *page.items[page.cursor];
		if (info.type == SettingType::Bool) {
			Step(info, 1);
			FlushSave(true);
		}
		else if (info.type == SettingType::Choice || info.list != SettingList::None) {
			OpenDropdown(info, PartsOf(page.cursor - page.scroll, &info, false).value);
		}
		else {
			BeginEdit(info, ctx_.config.ValueOf(info));
		}
		return;
	}
	case PageKind::Keys: {
		BeginPadCapture(KeyConfig::Pads[page.cursor], keySlot_);
		return;
	}
	case PageKind::Shortcuts: {
		BeginShortcutCapture(KeyConfig::Shortcuts()[page.cursor].id);
		return;
	}
	}
}

void ConfigScene::ResetSelected() {
	Page& page = CurrentPage();
	switch (page.kind) {
	case PageKind::Settings:
		if (!page.items.empty()) { ChangeSetting(*page.items[page.cursor], page.items[page.cursor]->DefaultValue(), true); }
		return;
	case PageKind::Keys: {
		const DrumPad pad = KeyConfig::Pads[page.cursor];
		ctx_.keys.ResetPad(pad);
		keySlot_ = std::clamp(keySlot_, 0, KeySlotCount(pad) - 1);
		SaveKeys(ctx_.lang.Format("{0} を既定の割り当てに戻しました", ctx_.lang.Tr(KeyConfig::PadLabel(pad))));
		return;
	}
	case PageKind::Shortcuts: {
		ResetShortcut(KeyConfig::Shortcuts()[page.cursor]);
		return;
	}
	}
}

void ConfigScene::ClearSelectedKey() {
	Page& page = CurrentPage();
	if (page.kind == PageKind::Keys) {
		const DrumPad pad = KeyConfig::Pads[page.cursor];
		if (keySlot_ >= (int)ctx_.keys.Keys(pad).size()) { return; } // 「追加」の枠
		const int key = ctx_.keys.Keys(pad)[(size_t)keySlot_];
		ctx_.keys.RemovePadKey(pad, keySlot_);
		keySlot_ = std::clamp(keySlot_, 0, KeySlotCount(pad) - 1);
		SaveKeys(ctx_.lang.Format("{0} の {1} の割り当てを外しました (後ろを詰めました)", ctx_.lang.Tr(KeyConfig::PadLabel(pad)), KeyConfig::KeyName(key, ctx_.lang)));
	}
	else if (page.kind == PageKind::Shortcuts) {
		const ShortcutInfo& info = KeyConfig::Shortcuts()[page.cursor];
		if (KeyConfig::MustHaveKey(info.id)) {
			SetStatus(ctx_.lang.Format("{0} の割り当ては外せません (設定画面に入れなくなるため)", ctx_.lang.Tr(info.label)), true);
			return;
		}
		ctx_.keys.SetShortcut(info.id, ShortcutKey{});
		SaveKeys(ctx_.lang.Format("{0} の割り当てを外しました", ctx_.lang.Tr(info.label)));
	}
}

// ------------------------------------------------------------
// プルダウン (候補のある文字列の項目)
// ------------------------------------------------------------

std::vector<ConfigScene::ListItem> ConfigScene::ListItems(const SettingInfo& info) const {
	std::vector<ListItem> items;
	// 選択肢の項目 (EnvironmentMode・スキンの設定): 選択肢そのもの (直接入力は無し)
	if (info.type == SettingType::Choice) {
		for (const std::string& choice : info.Choices()) { items.push_back({ choice, info.ChoiceLabel(choice) }); }
		return items;
	}
	const VideoEncoders::Result probed = ctx_.encoders.Snapshot();
	const std::string autoName(VideoEncoders::AutoName);
	switch (info.list) {
	case SettingList::None:
		break;
	case SettingList::VideoEncoders: {
		items.push_back({ autoName, autoName + "   " + (probed.done ? ctx_.lang.Format("この環境では {0}", VideoEncoders::AutoPick(probed)) : ctx_.lang.Tr("(使えるものを調べています…)")) });
		for (const std::string& name : probed.usable) {
			const VideoEncoders::Candidate* candidate = VideoEncoders::Find(name);
			items.push_back({ name, name + "   " + (candidate != nullptr ? ctx_.lang.Tr(candidate->label) : std::string()) });
		}
		if (!probed.done) { items.push_back({ "", ctx_.lang.Tr("使えるエンコーダを調べています…"), false }); }
		else if (!probed.ffmpegFound) { items.push_back({ "", ctx_.lang.Tr("ffmpeg を起動できません (tools に置くか、FfmpegPath を確かめてください)"), false }); }
		break;
	}
	case SettingList::AudioEncoders: {
		// 使えるもの (この環境の ffmpeg に入っていて、録画の拡張子の入れ物に入れられるもの)。入れ物に入らないものは、選べない行で出す
		const AudioEncoders::Result audio = ctx_.audioEncoders.Snapshot();
		for (size_t i = 0; i < audio.states.size() && i < AudioEncoders::Candidates.size(); ++i) {
			const AudioEncoders::Candidate& candidate = AudioEncoders::Candidates[i];
			const std::string label = std::string(candidate.name) + "   " + ctx_.lang.Tr(candidate.label);
			if (audio.states[i] == AudioEncoders::State::Usable) { items.push_back({ std::string(candidate.name), label }); }
			else if (audio.states[i] == AudioEncoders::State::NoContainer) {
				items.push_back({ "", label + "   " + ctx_.lang.Format("(.{0} の録画には入れられません)", audio.extension), false });
			}
		}
		if (!audio.done) { items.push_back({ "", ctx_.lang.Tr("使えるエンコーダを調べています…"), false }); }
		else if (!audio.ffmpegFound) { items.push_back({ "", ctx_.lang.Tr("ffmpeg を起動できません (tools に置くか、FfmpegPath を確かめてください)"), false }); }
		break;
	}
	case SettingList::RecordContainers: {
		// 入れ物と、今の映像・音声のエンコーダを入れられないと分かっていれば、そのこと (選べる: 入れ物を先に選んでから、エンコーダを選び直せるように)
		const std::string video = VideoEncoders::PeekEncoder(ctx_.config, probed);
		const std::string audio = AudioEncoders::NameOf(ctx_.config.RecordAudioEncoder);
		for (const RecordContainers::Candidate& candidate : RecordContainers::Candidates) {
			// (入れられないものがあれば、説明の代わりにそれを出す: 行に収まるように)
			std::string rejected;
			for (const std::string& name : RecordContainers::Rejected(candidate.extension, video, audio)) { rejected += (rejected.empty() ? "" : "・") + name; }
			items.push_back({ std::string(candidate.extension), std::string(candidate.extension) + "   " +
				(rejected.empty() ? ctx_.lang.Tr(candidate.label) : ctx_.lang.Format("× {0} は入れられません", rejected)) });
		}
		break;
	}
	case SettingList::AudioEncoderArgs: {
		// 今のエンコーダのおすすめ (おすすめが無いものは「渡さない」)
		const std::string encoder = AudioEncoders::NameOf(ctx_.config.RecordAudioEncoder);
		const std::string recommended(AudioEncoders::RecommendedArgs(encoder));
		items.push_back({ recommended, (recommended.empty() ? ctx_.lang.Tr("(渡さない)") : recommended) + "   " + ctx_.lang.Format("{0} のおすすめ", encoder) });
		break;
	}
	case SettingList::Folders: {
		// 足してあるフォルダ (選ぶと外す)・フォルダを選んで足す・曲の一覧を読み直す
		for (const std::filesystem::path& folder : ctx_.config.SongFolderPaths()) {
			const std::string name = Encoding::FromPath(folder);
			std::error_code error;
			const bool exists = std::filesystem::is_directory(folder, error);
			items.push_back({ "remove:" + name, "×  " + name + (exists ? std::string() : "   " + ctx_.lang.Tr("(ありません)")) });
		}
		items.push_back({ "add:", ctx_.lang.Tr("＋ フォルダを選んで足す…") });
		items.push_back({ "reload:", ctx_.lang.Tr("↻ 曲の一覧を読み直す (設定画面を閉じるとき)") });
		break;
	}
	case SettingList::AudioDrivers:
		// (直接入力は無し: この環境で選べるものだけ。Auto は今使っているもの)
		items.push_back({ "Auto", "Auto   " + ctx_.lang.Format("(今は {0})", sys::CurrentAudioDriver().empty() ? ctx_.lang.Tr("音を出せていません") : sys::CurrentAudioDriver()) });
		for (const std::string& driver : sys::AudioDrivers()) { items.push_back({ driver, driver }); }
		return items;
	case SettingList::RenderDrivers:
		// (直接入力は無し: この環境で選べるものだけ。Auto は今使っているもの)
		items.push_back({ "Auto", "Auto   " + ctx_.lang.Format("(今は {0})", gfx::DriverName()) });
		for (const std::string& driver : sys::RenderDrivers()) { items.push_back({ driver, driver }); }
		return items;
	case SettingList::Languages:
		// (直接入力は無し: Languages フォルダにあるものだけ)
		for (const Localization::Available& language : Localization::List()) { items.push_back({ language.code, language.code + "   " + language.name }); }
		return items;
	case SettingList::VideoEncoderArgs: {
		// 今のエンコーダ (Auto なら選ぶもの) のおすすめ
		const std::string encoder = VideoEncoders::PeekEncoder(ctx_.config, probed);
		const std::string recommended(VideoEncoders::RecommendedArgs(encoder));
		items.push_back({ autoName, autoName + "   " + (encoder.empty() ? ctx_.lang.Tr("(エンコーダを調べています…)") : ctx_.lang.Format("{0} のおすすめ", encoder)) });
		if (!encoder.empty()) { items.push_back({ recommended, recommended }); }
		break;
	}
	case SettingList::Skins:
		// (直接入力は無し: Skins フォルダにあるものだけ)
		for (const std::string& name : Skin::List()) { items.push_back({ name, name }); }
		if (items.empty()) { items.push_back({ "", ctx_.lang.Tr("(Skins フォルダにスキンがありません)"), false }); }
		return items;
	case SettingList::SkinElements: {
		// 今のスキンの、画面ごとの要素 (選ぶと表示・非表示を入れ替える。■ 出す・□ 隠す)
		const std::string& skin = ctx_.skin.FolderName();
		for (size_t s = 0; s < (size_t)SkinScreen::Count; ++s) {
			const auto& names = ctx_.skin.Elems((SkinScreen)s);
			if (!names || names->empty()) { continue; }
			const std::string screen = Skin::ScreenName((SkinScreen)s);
			items.push_back({ "", "― " + ctx_.lang.Tr(kSkinScreenLabels[s]) + " ―", false });
			for (const std::string& name : *names) {
				const bool hidden = ctx_.config.SkinElementHidden(skin, screen, name);
				items.push_back({ "toggle:" + screen + "|" + name, (hidden ? "□ " : "■ ") + name + (hidden ? "   " + ctx_.lang.Tr("(隠す)") : std::string()) });
			}
		}
		items.push_back({ "show:", ctx_.lang.Tr("すべて表示する") });
		return items;
	}
	}
	items.push_back({ "", ctx_.lang.Tr("直接入力…"), true, true });
	return items;
}

void ConfigScene::OpenDropdown(const SettingInfo& info, const Rect& anchor) {
	if (const std::string blocker = SettingActions::Blocker(ctx_, info); !blocker.empty()) {
		SetStatus(blocker, true);
		return;
	}
	if (info.list == SettingList::VideoEncoders || info.list == SettingList::VideoEncoderArgs) {
		ctx_.encoders.Probe(ctx_.config.FfmpegPath); // 初めてなら裏で調べ始める (1 秒ほど)
	}
	if (info.list == SettingList::AudioEncoders) {
		ctx_.audioEncoders.Probe(ctx_.config.FfmpegPath, ctx_.config.RecordExtension); // 初めてか、拡張子を変えたなら裏で調べ始める (0.2 秒ほど)
	}
	Dropdown dropdown;
	dropdown.info = &info;
	dropdown.anchor = anchor;
	// (一覧が動いている途中なら、着いた位置にして、プルダウンもその行の位置に出す)
	dropdown.anchor.y -= RowShift();
	CurrentPage().shown = CurrentPage().scroll;
	// 今の値の行を選んでおく
	const std::vector<ListItem> items = ListItems(info);
	const std::string current = ctx_.config.ValueOf(info);
	for (int i = 0; i < (int)items.size(); ++i) {
		const bool same = VideoEncoders::IsAuto(current) ? items[i].value == VideoEncoders::AutoName : items[i].value == current;
		if (same && !items[i].typeIn) { dropdown.cursor = i; break; }
	}
	// (選べない行 (見出しなど) なら、その後の選べる行)
	while (dropdown.cursor + 1 < (int)items.size() && !items[(size_t)dropdown.cursor].enabled) { ++dropdown.cursor; }
	dropdown.scroll = (std::max)(0, dropdown.cursor - DropdownMaxRows + 1);
	dropdown_ = dropdown;
	repeat_.Reset();
	ctx_.input.BlockNewPresses();
	ctx_.mouse.BlockNewPresses();
}

void ConfigScene::CloseDropdown() {
	dropdown_.reset();
	ctx_.input.BlockNewPresses();
	ctx_.mouse.BlockNewPresses();
}

void ConfigScene::ChooseListItem(const SettingInfo& info, const ListItem& item) {
	const std::optional<Dropdown> kept = dropdown_;
	CloseDropdown();
	if (info.list == SettingList::SkinElements) {
		// 要素の表示・非表示を入れ替える (プルダウンは開いたまま。続けて選べるように)
		const std::string& skin = ctx_.skin.FolderName();
		std::string message;
		std::string value;
		if (item.value.starts_with("toggle:")) {
			const std::string rest = item.value.substr(7);
			const size_t bar = rest.find('|');
			const std::string screen = rest.substr(0, bar), element = rest.substr(bar + 1);
			value = ctx_.config.SkinElementToggled(skin, screen, element);
			message = ctx_.config.SkinElementHidden(skin, screen, element) ? ctx_.lang.Format("{0} を出しました", element) : ctx_.lang.Format("{0} を隠しました", element);
		}
		else {
			value = ctx_.config.SkinElementsShown(skin);
			message = ctx_.lang.Tr("スキンの要素をすべて出しました");
		}
		ChangeSetting(info, value, true);
		if (!statusError_) { SetStatus(message, false); }
		dropdown_ = kept;
		return;
	}
	if (item.typeIn) {
		BeginEdit(info, ctx_.config.ValueOf(info));
		return;
	}
	if (info.list == SettingList::Folders) {
		// フォルダの一覧: 外す・選ぶ窓を出す・読み直す
		if (item.value.starts_with("remove:")) { RemoveFolder(info, item.value.substr(7)); }
		else if (item.value == "add:") {
			pickingFor_ = &info;
			const std::vector<std::filesystem::path> folders = ctx_.config.SongFolderPaths();
			std::error_code error;
			const std::filesystem::path start = folders.empty() ? std::filesystem::current_path(error) : std::filesystem::absolute(folders.back(), error);
			sys::PickFolder(Encoding::FromPath(start));
			SetStatus(ctx_.lang.Tr("足すフォルダを選んでください"), false);
		}
		else if (item.value == "reload:") {
			ctx_.songsReloadRequested = true;
			SetStatus(ctx_.lang.Tr("設定画面を閉じるときに、曲の一覧を読み直します"), false);
		}
		return;
	}
	const std::string before = ctx_.config.ValueOf(info);
	ChangeSetting(info, item.value, true);
	// エンコーダを選び直したら、引数をそのエンコーダのおすすめ (Auto) に戻す (前のエンコーダの引数は通らないことが多い)
	if (info.list == SettingList::VideoEncoders && before != ctx_.config.ValueOf(info) && !VideoEncoders::IsAuto(ctx_.config.RecordEncoderArgs)) {
		const std::string message = status_;
		if (const SettingInfo* args = GameConfig::FindSetting("RecordEncoderArgs")) {
			ChangeSetting(*args, std::string(VideoEncoders::AutoName), true);
			SetStatus(message + ctx_.lang.Tr("。引数は Auto (おすすめ) に戻しました"), statusError_);
		}
	}
	// 音声のエンコーダを選び直したら、引数をそのエンコーダのおすすめにする (-b:a は FLAC・PCM には要らないなど、エンコーダごとに違うため)
	if (info.list == SettingList::AudioEncoders && before != ctx_.config.ValueOf(info)) {
		const std::string message = status_;
		const std::string recommended(AudioEncoders::RecommendedArgs(AudioEncoders::NameOf(ctx_.config.RecordAudioEncoder)));
		const SettingInfo* args = GameConfig::FindSetting("RecordAudioArgs");
		if (args != nullptr && ctx_.config.RecordAudioArgs != recommended) {
			ChangeSetting(*args, recommended, true);
			SetStatus(message + (recommended.empty() ? ctx_.lang.Tr("。引数は渡さないようにしました (おすすめ)") : ctx_.lang.Format("。引数はおすすめの {0} にしました", recommended)), statusError_);
		}
	}
}

void ConfigScene::RemoveFolder(const SettingInfo& info, const std::string& folder) {
	std::string joined;
	for (const std::filesystem::path& path : ctx_.config.SongFolderPaths()) {
		const std::string name = Encoding::FromPath(path);
		if (name == folder) { continue; }
		joined += (joined.empty() ? "" : ";") + name;
	}
	ChangeSetting(info, joined, true);
	SetStatus(ctx_.lang.Format("{0} を外しました (設定画面を閉じるときに、曲の一覧を読み直します)", folder), false);
}

void ConfigScene::AddFolder(const SettingInfo& info, const std::string& folder) {
	// ゲームのフォルダの中なら、ゲームのフォルダからの相対パスにする (ゲームのフォルダごと動かしても使えるように)
	std::error_code error;
	const std::filesystem::path picked = Encoding::ToPath(folder);
	const std::filesystem::path base = std::filesystem::current_path(error);
	std::filesystem::path stored = picked;
	if (!error) {
		const std::filesystem::path relative = picked.lexically_relative(base);
		if (!relative.empty() && relative.native().find(std::filesystem::path("..").native()) != 0) { stored = relative; }
	}
	const std::string name = Encoding::FromPath(stored);
	for (const std::filesystem::path& path : ctx_.config.SongFolderPaths()) {
		if (path == stored) {
			SetStatus(ctx_.lang.Format("{0} はもう足してあります", name), true);
			return;
		}
	}
	const std::string current = ctx_.config.ValueOf(info);
	ChangeSetting(info, current.empty() ? name : current + ";" + name, true);
	SetStatus(ctx_.lang.Format("{0} を足しました (設定画面を閉じるときに、曲の一覧を読み直します)", name), false);
}

ConfigScene::Rect ConfigScene::DropdownRect(int count) const {
	const Dropdown& d = *dropdown_;
	const int rows = (std::min)(count, DropdownMaxRows);
	const int height = rows * DropdownItemHeight + 8;
	// 値の部分の下に出す。画面の下に収まらなければ上に出す
	int y = d.anchor.Bottom() + 4;
	if (y + height > LayoutHeight() - 8) { y = d.anchor.y - 4 - height; }
	const int width = (std::max)(d.anchor.w, 480);
	return Rect{ d.anchor.Right() - width, (std::max)(y, 8), width, height };
}

ConfigScene::Rect ConfigScene::DropdownItemRect(int visibleIndex, int count) const {
	const Rect box = DropdownRect(count);
	return Rect{ box.x + 4, box.y + 4 + visibleIndex * DropdownItemHeight, box.w - 8, DropdownItemHeight };
}

void ConfigScene::UpdateDropdown() {
	Dropdown& d = *dropdown_;
	const SettingInfo& info = *d.info;
	const std::vector<ListItem> items = ListItems(info); // 調べ終わると増える
	const int count = (int)items.size();
	const int rows = (std::min)(count, DropdownMaxRows);
	const int maxScroll = (std::max)(0, count - rows);
	// 選んでいる行が見える所まで、一覧を送る (キーで動かしたとき)
	auto keepVisible = [&] {
		if (d.cursor < d.scroll) { d.scroll = d.cursor; }
		if (d.cursor >= d.scroll + rows) { d.scroll = d.cursor - rows + 1; }
		d.scroll = std::clamp(d.scroll, 0, maxScroll);
	};
	// 選べない行は飛ばす
	auto move = [&](int delta) {
		int next = d.cursor;
		for (int i = 0; i < count; ++i) {
			next = std::clamp(next + delta, 0, count - 1);
			if (items[(size_t)next].enabled) {
				d.cursor = next;
				break;
			}
		}
		keepVisible();
	};
	// 行の数が変わったときのために、範囲に収める (毎フレームは、選んでいる行まで送らない: ホイールで回した分が戻ってしまう)
	d.cursor = std::clamp(d.cursor, 0, count - 1);
	d.scroll = std::clamp(d.scroll, 0, maxScroll);

	MouseInput& mouse = ctx_.mouse;
	// ホイール: 一覧を回す。選んでいる行が外に出たら、見えている端の行に移す (回した後の Enter で、見えない行を選ばないように)
	const bool wheeled = mouse.Wheel() != 0;
	if (wheeled) {
		d.scroll = std::clamp(d.scroll - mouse.Wheel(), 0, maxScroll);
		const bool above = d.cursor < d.scroll;
		if (above || d.cursor >= d.scroll + rows) {
			for (int v = 0; v < rows; ++v) {
				const int index = above ? d.scroll + v : d.scroll + rows - 1 - v;
				if (index < count && items[(size_t)index].enabled) {
					d.cursor = index;
					break;
				}
			}
		}
	}
	// マウスが乗った行を選ぶ
	if (wheeled || MouseX() != hoverX_ || MouseY() != hoverY_) { // 動かしたか回したときだけ (キーで選んだ行を、止まっているマウスが上書きしないように)
		hoverX_ = MouseX();
		hoverY_ = MouseY();
		for (int v = 0; v < rows; ++v) {
			const int index = d.scroll + v;
			if (index < count && items[(size_t)index].enabled && DropdownItemRect(v, count).Contains(MouseX(), MouseY())) { d.cursor = index; }
		}
	}
	for (const MouseInput::Click& click : mouse.Presses()) {
		if ((click.button & Mouse::Right) != 0) {
			CloseDropdown();
			return;
		}
		if ((click.button & Mouse::Left) == 0) { continue; }
		for (int v = 0; v < rows; ++v) {
			const int index = d.scroll + v;
			if (index >= count || !DropdownItemRect(v, count).Contains(ToLayout(click.x), ToLayout(click.y))) { continue; }
			if (items[(size_t)index].enabled) { ChooseListItem(info, items[(size_t)index]); }
			return;
		}
		if (!DropdownRect(count).Contains(ToLayout(click.x), ToLayout(click.y))) {
			CloseDropdown();
			return;
		}
	}

	const KeyboardInput& input = ctx_.input;
	if (input.Triggered(Key::Escape)) {
		CloseDropdown();
		return;
	}
	if (Repeat(Key::Up)) { move(-1); }
	if (Repeat(Key::Down)) { move(1); }
	if ((input.Triggered(Key::Return) || input.Triggered(Key::NumpadEnter)) && items[(size_t)d.cursor].enabled) {
		ChooseListItem(info, items[(size_t)d.cursor]);
	}
}

void ConfigScene::DrawDropdown() const {
	if (!dropdown_) { return; }
	const Dropdown& d = *dropdown_;
	const std::vector<ListItem> items = ListItems(*d.info);
	const int count = (int)items.size();
	const int rows = (std::min)(count, DropdownMaxRows);
	const Rect box = DropdownRect(count);
	Fill(box.x - 2, box.y - 2, box.w + 4, box.h + 4, kAccent);
	Fill(box.x, box.y, box.w, box.h, kPanel);
	const std::string current = ctx_.config.ValueOf(*d.info);
	for (int v = 0; v < rows; ++v) {
		const int index = d.scroll + v;
		if (index >= count) { break; }
		const ListItem& item = items[(size_t)index];
		const Rect r = DropdownItemRect(v, count);
		if (index == d.cursor && item.enabled) { Fill(r.x, r.y, r.w, r.h, kRowSelected); }
		const bool chosen = !item.typeIn && item.enabled && (item.value == current || (item.value == VideoEncoders::AutoName && VideoEncoders::IsAuto(current)));
		const Color color = !item.enabled ? kSub : chosen ? kAccent : kText;
		const std::string text = Fit(textFont_, (chosen ? "● " : "   ") + item.label, r.w - 16);
		textFont_.Draw((float)r.x + 8, (float)r.y + (r.h - 16) / 2.f, text, color, kEdge);
	}
	// 全部は入らないときのつまみ
	if (count > rows) {
		const int trackH = box.h - 8;
		const int thumbH = (std::max)(16, trackH * rows / count);
		const int thumbY = box.y + 4 + (trackH - thumbH) * d.scroll / (std::max)(1, count - rows);
		Fill(box.Right() - 6, thumbY, 4, thumbH, kOff);
	}
}

void ConfigScene::BeginEdit(const SettingInfo& info, const std::string& text) {
	if (const std::string blocker = SettingActions::Blocker(ctx_, info); !blocker.empty()) {
		SetStatus(blocker, true);
		return;
	}
	input_ = TextInput::Make(); // 長さの上限は無し
	input_.SetText(text);
	input_.Activate();
	editing_ = true;
	editInfo_ = &info;
	repeat_.Reset();
	// 始めた Enter・クリックが入力欄やほかの操作に届かないように
	ctx_.input.BlockNewPresses();
	ctx_.mouse.BlockNewPresses();
}

void ConfigScene::BeginCapture(const Capture& capture) {
	if (SettingActions::SettingsLocked(ctx_)) {
		SetStatus(ctx_.lang.Tr("録画の書き出し中は変えられません"), true);
		return;
	}
	capture_ = capture;
	repeat_.Reset();
	// 割り当て待ちを始めた Enter・クリックは割り当てない (離すまで「押しっぱなし」扱いにする)
	ctx_.input.BlockNewPresses();
	ctx_.mouse.BlockNewPresses();
	SetStatus("", false);
}

void ConfigScene::BeginPadCapture(DrumPad pad, int slot) {
	Capture capture;
	capture.pad = pad;
	capture.slot = slot;
	BeginCapture(capture);
}

void ConfigScene::BeginShortcutCapture(ShortcutId id) {
	Capture capture;
	capture.shortcut = true;
	capture.id = id;
	BeginCapture(capture);
}

void ConfigScene::ResetShortcut(const ShortcutInfo& info) {
	ctx_.keys.SetShortcut(info.id, info.defaultKey);
	SaveKeys(ctx_.lang.Format("{0} を既定の {1} に戻しました", ctx_.lang.Tr(info.label), KeyConfig::ShortcutText(info.defaultKey, ctx_.lang)));
}

void ConfigScene::ChangeSetting(const SettingInfo& info, const std::string& value, bool saveNow) {
	SettingActions::Result result = SettingActions::Change(ctx_, info, value, false);
	SetStatus(result.message, !result.ok);
	if (!result.ok) { return; }
	pendingSave_ = true;
	if (saveNow) { FlushSave(true); }
}

void ConfigScene::SaveKeys(const std::string& done) {
	std::string notice;
	const bool saved = SettingActions::Save(ctx_, notice);
	SetStatus(done + (notice.empty() ? std::string() : "。" + notice), !saved);
}

// 変えた値を config.json に保存する。←→ を押し続けている間は待つ (離したときに 1 回だけ保存する)
void ConfigScene::FlushSave(bool force) {
	if (!pendingSave_) { return; }
	if (!force && (ctx_.input.IsDown(Key::Left) || ctx_.input.IsDown(Key::Right))) { return; }
	pendingSave_ = false;
	std::string notice;
	const bool saved = SettingActions::Save(ctx_, notice);
	if (!saved) { SetStatus(notice, true); }
	else if (!notice.empty()) { SetStatus(status_ + (status_.empty() ? "" : "。") + notice, statusError_); }
}

void ConfigScene::SetStatus(std::string text, bool error) {
	status_ = std::move(text);
	statusError_ = error;
	if (status_.empty()) { statusTimer_.Stop(); }
	else { statusTimer_.Start(); }
}

void ConfigScene::Back() {
	FlushSave(true);
	ctx_.scene.FadeTo(SceneId::SongSelect);
}

// ------------------------------------------------------------
// 重なりの確認
// ------------------------------------------------------------

std::vector<std::string> ConfigScene::OtherUsesOfPadKey(int key, DrumPad pad, int slot) const {
	std::vector<std::string> uses;
	if (key == 0) { return uses; }
	for (DrumPad other : KeyConfig::Pads) {
		const auto& keys = ctx_.keys.Keys(other);
		for (int i = 0; i < (int)keys.size(); ++i) {
			if (keys[(size_t)i] == key && !(other == pad && i == slot) && other != pad) {
				uses.push_back(ctx_.lang.Format("打面 {0}", ctx_.lang.Tr(KeyConfig::PadLabel(other))));
				break;
			}
		}
	}
	for (const ShortcutInfo& info : KeyConfig::Shortcuts()) {
		if (ctx_.keys.Shortcut(info.id).key == key) { uses.push_back(ctx_.lang.Format("ショートカット {0}", ctx_.lang.Tr(info.label))); }
	}
	return uses;
}

std::vector<std::string> ConfigScene::OtherUsesOfShortcut(const ShortcutKey& key, ShortcutId id) const {
	std::vector<std::string> uses;
	if (key.key == 0) { return uses; }
	for (const ShortcutInfo& info : KeyConfig::Shortcuts()) {
		if (info.id != id && ctx_.keys.Shortcut(info.id) == key) { uses.push_back(ctx_.lang.Format("ショートカット {0}", ctx_.lang.Tr(info.label))); }
	}
	for (DrumPad pad : KeyConfig::Pads) {
		const auto& keys = ctx_.keys.Keys(pad);
		if (std::find(keys.begin(), keys.end(), key.key) != keys.end()) { uses.push_back(ctx_.lang.Format("打面 {0}", ctx_.lang.Tr(KeyConfig::PadLabel(pad)))); }
	}
	return uses;
}

// ------------------------------------------------------------
// 大きさ (配置の px と画面の px)
// ------------------------------------------------------------

double ConfigScene::WantedScale() const {
	const int w = ctx_.skin.ScreenX, h = ctx_.skin.ScreenY;
	const double wanted = ctx_.config.ConfigGuiScale > 0 ? ctx_.config.ConfigGuiScale : h / 720.0;
	const double largest = (std::min)((double)w / MinLayoutWidth, (double)h / MinLayoutHeight);
	return std::clamp(wanted, 0.5, (std::max)(0.5, largest));
}

void ConfigScene::UpdateScale() {
	scale_ = WantedScale();
	if (itemFont_.IsValid() && fontScale_ == scale_) { return; }
	fontScale_ = scale_;
	titleFont_.Create(28, 6, 1, scale_);
	itemFont_.Create(20, 5, 1, scale_);
	textFont_.Create(16, 4, 1, scale_);
	smallFont_.Create(14, 4, 1, scale_);
	wrapWidth_ = -1; // (折り返しを測り直す)
}

int ConfigScene::LayoutWidth() const { return (int)std::ceil(ctx_.skin.ScreenX / scale_); }
int ConfigScene::LayoutHeight() const { return (int)std::ceil(ctx_.skin.ScreenY / scale_); }
int ConfigScene::ToScreen(int v) const { return (int)std::lround(v * scale_); }
int ConfigScene::ToLayout(int px) const { return (int)std::floor(px / scale_); }
int ConfigScene::MouseX() const { return ToLayout(ctx_.mouse.X()); }
int ConfigScene::MouseY() const { return ToLayout(ctx_.mouse.Y()); }

void ConfigScene::Fill(int x, int y, int w, int h, Color color) const {
	gfx::DrawBox(ToScreen(x), ToScreen(y), ToScreen(x + w), ToScreen(y + h), color);
}

void ConfigScene::Frame(int x, int y, int w, int h, Color color) const {
	gfx::DrawBox(ToScreen(x), ToScreen(y), ToScreen(x + w), ToScreen(y + h), color, false);
}

void ConfigScene::SetClip(int x1, int y1, int x2, int y2) const {
	gfx::SetClip(ToScreen(x1), ToScreen(y1), ToScreen(x2), ToScreen(y2));
}

void ConfigScene::ScaledFont::Create(int size, int thick, int edge, double scale) {
	scale_ = scale;
	font_ = Font::Create("", (std::max)(1, (int)std::lround(size * scale)), thick, edge > 0 ? (std::max)(1, (int)std::lround(edge * scale)) : 0);
}

int ConfigScene::ScaledFont::Width(const std::string& text) const {
	return (int)std::ceil(font_.Width(text) / scale_);
}

void ConfigScene::ScaledFont::Draw(float x, float y, const std::string& text, Color color, Color edgeColor) const {
	font_.Draw(std::round(x * (float)scale_), std::round(y * (float)scale_), text, color, edgeColor);
}

// ------------------------------------------------------------
// 配置 (配置の px。1280 × 720 で読みやすい大きさ。画面の大きさは LayoutWidth × LayoutHeight)
// ------------------------------------------------------------

ConfigScene::Rect ConfigScene::TabRect(int index) const {
	return Rect{ 12, 76 + index * 50, 184, 44 };
}

ConfigScene::Rect ConfigScene::ListRect() const {
	const int w = LayoutWidth(), h = LayoutHeight();
	return Rect{ 212, 72, w - 212 - 16, h - 72 - 156 };
}

ConfigScene::Rect ConfigScene::DetailRect() const {
	const int w = LayoutWidth(), h = LayoutHeight();
	return Rect{ 212, h - 148, w - 212 - 16, 136 };
}

int ConfigScene::VisibleRows() const {
	return (std::max)(1, (ListRect().h + 4) / RowPitch);
}

ConfigScene::RowParts ConfigScene::PartsOf(int visibleIndex, const SettingInfo* info, bool hasReset) const {
	const Rect list = ListRect();
	RowParts parts;
	parts.row = Rect{ list.x, list.y + visibleIndex * RowPitch + RowShift(), list.w - 14, RowPitch - 6 };
	const int right = parts.row.Right() - 16;
	const int cy = parts.row.y + parts.row.h / 2;
	const SettingType type = info != nullptr ? info->type : SettingType::String;
	int valueWidth = 0;
	switch (type) {
	case SettingType::Bool:
		parts.toggle = Rect{ right - 64, cy - 14, 64, 28 };
		parts.value = Rect{ right - 150, cy - 16, 150, 32 };
		valueWidth = 150;
		break;
	case SettingType::Choice:
		parts.right = Rect{ right - 36, cy - 16, 36, 32 };
		parts.box = Rect{ right - 36 - 4 - 200, cy - 16, 200, 32 };
		parts.left = Rect{ parts.box.x - 4 - 36, cy - 16, 36, 32 };
		valueWidth = 36 + 4 + 200 + 4 + 36;
		parts.value = Rect{ right - valueWidth, cy - 16, valueWidth, 32 };
		break;
	case SettingType::Int:
	case SettingType::Double:
		parts.plus = Rect{ right - 36, cy - 16, 36, 32 };
		parts.box = Rect{ right - 36 - 4 - 170, cy - 16, 170, 32 };
		parts.minus = Rect{ parts.box.x - 4 - 36, cy - 16, 36, 32 };
		valueWidth = 36 + 4 + 170 + 4 + 36;
		parts.value = Rect{ right - valueWidth, cy - 16, valueWidth, 32 };
		break;
	case SettingType::String:
		valueWidth = 420;
		if (info != nullptr && info->list != SettingList::None) {
			parts.open = Rect{ right - 36, cy - 16, 36, 32 };
			parts.box = Rect{ right - valueWidth, cy - 16, valueWidth - 36 - 4, 32 };
			parts.value = Rect{ right - valueWidth, cy - 16, valueWidth, 32 };
		}
		else {
			parts.box = Rect{ right - valueWidth, cy - 16, valueWidth, 32 };
			parts.value = parts.box;
		}
		break;
	}
	parts.leftEdge = parts.value.x;
	if (info != nullptr && (type == SettingType::Int || type == SettingType::Double)) {
		// すぐ設定できる値のボタン (値の欄の左に並べる)
		parts.presetCount = (int)(std::min)(info->presets.size(), parts.presets.size());
		const int width = 48, gap = 4;
		int x = parts.value.x - 12 - parts.presetCount * (width + gap) + gap;
		for (int i = 0; i < parts.presetCount; ++i) {
			parts.presets[i] = Rect{ x, cy - 14, width, 28 };
			x += width + gap;
		}
		if (parts.presetCount > 0) { parts.leftEdge = parts.presets[0].x; }
	}
	if (hasReset) { parts.reset = Rect{ parts.leftEdge - 12 - 56, cy - 14, 56, 28 }; }
	return parts;
}

ConfigScene::RowParts ConfigScene::ShortcutPartsOf(int visibleIndex, bool hasReset) const {
	const Rect list = ListRect();
	RowParts parts;
	parts.row = Rect{ list.x, list.y + visibleIndex * RowPitch + RowShift(), list.w - 14, RowPitch - 6 };
	const int right = parts.row.Right() - 16;
	const int cy = parts.row.y + parts.row.h / 2;
	parts.box = Rect{ right - 240, cy - 16, 240, 32 };
	parts.value = parts.box;
	if (hasReset) { parts.reset = Rect{ parts.value.x - 12 - 56, cy - 14, 56, 28 }; }
	return parts;
}

int ConfigScene::KeySlotCount(DrumPad pad) const {
	const int count = (int)ctx_.keys.Keys(pad).size();
	return count < KeyConfig::kMaxKeysPerPad ? count + 1 : count;
}

int ConfigScene::KeyColumns() const {
	int columns = 10;
	for (DrumPad pad : KeyConfig::Pads) { columns = (std::max)(columns, KeySlotCount(pad)); }
	return columns;
}

ConfigScene::Rect ConfigScene::KeyCellRect(int padRow, int slot) const {
	const Rect list = ListRect();
	const int labelWidth = 120;
	const int gap = 8;
	const int columns = KeyColumns();
	const int cellWidth = (list.w - labelWidth - gap * (columns - 1) - 8) / columns;
	return Rect{ list.x + labelWidth + slot * (cellWidth + gap), list.y + 44 + padRow * 76, cellWidth, 60 };
}

// ------------------------------------------------------------
// 描画
// ------------------------------------------------------------

std::string ConfigScene::Fit(const ScaledFont& font, const std::string& text, int width) const {
	if (font.Width(text) <= width) { return text; }
	// 収まる長さを文字の境目で探す (二分探索)。bounds は先頭から何バイトまでで文字が切れるか
	std::vector<size_t> bounds{ 0 };
	for (size_t i = 0; i < text.size();) {
		i += (std::min)(CharLength((unsigned char)text[i]), text.size() - i);
		bounds.push_back(i);
	}
	size_t low = 0, high = bounds.size() - 1;
	while (low < high) {
		const size_t mid = (low + high + 1) / 2;
		if (font.Width(text.substr(0, bounds[mid]) + "…") <= width) { low = mid; }
		else { high = mid - 1; }
	}
	return text.substr(0, bounds[low]) + "…";
}

const std::vector<std::string>& ConfigScene::Wrap(const ScaledFont& font, const std::string& text, int width) const {
	if (text == wrapText_ && width == wrapWidth_) { return wrapLines_; }
	wrapText_ = text;
	wrapWidth_ = width;
	wrapLines_.clear();
	std::string line;
	for (size_t i = 0; i < text.size();) {
		const size_t length = (std::min)(CharLength((unsigned char)text[i]), text.size() - i);
		const std::string next = line + text.substr(i, length);
		if (!line.empty() && font.Width(next) > width) {
			wrapLines_.push_back(line);
			line = text.substr(i, length);
		}
		else {
			line = next;
		}
		i += length;
	}
	if (!line.empty()) { wrapLines_.push_back(line); }
	return wrapLines_;
}

void ConfigScene::Draw() {
	UpdateScale();
	const int w = LayoutWidth(), h = LayoutHeight();
	Fill(0, 0, w, h, kBack);
	DrawBackdrop();
	DrawHeader();
	DrawTabs();
	const Page& page = CurrentPage();
	switch (page.kind) {
	case PageKind::Settings:  DrawSettingsPage(page); break;
	case PageKind::Keys:      DrawKeysPage(page); break;
	case PageKind::Shortcuts: DrawShortcutsPage(page); break;
	}
	DrawDetail();
	DrawDropdown();
}

void ConfigScene::DrawBackdrop() const {
	const int w = LayoutWidth(), h = LayoutHeight();
	// 目標のずれ: ページ (横)・一覧の送り (縦)・マウスの位置 (少し)。なめらかに寄せる
	const Page& page = CurrentPage();
	const double targetX = pageIndex_ * 160.0 + (MouseX() - w / 2.0) * 0.05;
	const double targetY = page.shown * (double)RowPitch + (MouseY() - h / 2.0) * 0.05;
	const double now = Clock::NowSec();
	if (backdropTime_ < 0) {
		backdropX_ = targetX;
		backdropY_ = targetY;
	}
	const double dt = std::clamp(now - backdropTime_, 0.0, 0.1);
	backdropTime_ = now;
	const double k = 1 - std::exp(-dt * 6);
	backdropX_ += (targetX - backdropX_) * k;
	backdropY_ += (targetY - backdropY_) * k;
	// 3 つの層 (奥ほどゆっくり動き、薄く小さい)。太鼓の面のような輪を、決まった並びで敷き詰める
	struct Layer { double depth; float radius; int alpha; int count; };
	static constexpr Layer kLayers[] = { { 0.12, 46, 40, 14 }, { 0.3, 72, 55, 9 }, { 0.6, 110, 70, 6 } };
	for (int l = 0; l < (int)std::size(kLayers); ++l) {
		const Layer& layer = kLayers[l];
		const double spanX = w + layer.radius * 4.0, spanY = h + layer.radius * 4.0;
		for (int i = 0; i < layer.count; ++i) {
			// (決まった並び: 黄金比で散らす)
			const double baseX = std::fmod((i + 1) * 0.618033988749 + l * 0.37, 1.0) * spanX;
			const double baseY = std::fmod((i + 1) * 0.381966011250 * 2.3 + l * 0.21, 1.0) * spanY;
			const double x = std::fmod(std::fmod(baseX - backdropX_ * layer.depth, spanX) + spanX, spanX) - layer.radius * 2.0;
			const double y = std::fmod(std::fmod(baseY - backdropY_ * layer.depth, spanY) + spanY, spanY) - layer.radius * 2.0;
			const float k = (float)scale_;
			gfx::SetBlend(gfx::Blend::Alpha, layer.alpha);
			gfx::DrawCircle((float)x * k, (float)y * k, layer.radius * k, kRow, true);
			gfx::SetBlend(gfx::Blend::Alpha, layer.alpha * 2);
			gfx::DrawCircle((float)x * k, (float)y * k, layer.radius * 0.62f * k, kPanel, false, 3 * k);
		}
	}
	gfx::SetBlend(gfx::Blend::Normal);
}

void ConfigScene::DrawHeader() const {
	const int w = LayoutWidth();
	Fill(0, 0, w, 60, kPanel);
	Fill(0, 58, w, 2, kAccent);
	const std::string heading = ctx_.lang.Tr("設定");
	titleFont_.Draw(24, 14, heading, kText, kEdge);
	const std::string path = std::string("› ") + ctx_.lang.Tr(CurrentPage().title);
	itemFont_.Draw(24 + (float)titleFont_.Width(heading) + 14, 20, path, kSub, kEdge);
	// 結果 (保存した・受け付けなかったなど)。しばらくしたら消す
	// (右端はデバッグ表示 (DebugScreen) と重ならないように空けておく)
	if (!status_.empty() && statusTimer_.Elapsed() < 6) {
		const int left = 24 + titleFont_.Width(heading) + 14 + itemFont_.Width(path) + 40;
		const std::string text = Fit(textFont_, (statusError_ ? "× " : "") + status_, w - 150 - left);
		textFont_.Draw((float)left, 22, text, statusError_ ? kBad : kGood, kEdge);
	}
}

void ConfigScene::DrawTabs() const {
	const int h = LayoutHeight();
	gfx::SetBlend(gfx::Blend::Alpha, 215); // (少し透かす)
	Fill(0, 60, 200, h - 60, kPanel);
	gfx::SetBlend(gfx::Blend::Normal);
	const int mx = MouseX(), my = MouseY();
	for (int i = 0; i < (int)pages_.size(); ++i) {
		const Rect r = TabRect(i);
		const bool selected = i == pageIndex_;
		const bool hovered = r.Contains(mx, my);
		if (selected) { Fill(r.x, r.y, r.w, r.h, kRowSelected); Fill(r.x, r.y, 4, r.h, kAccent); }
		else if (hovered) { Fill(r.x, r.y, r.w, r.h, kRowHover); }
		// キーとショートカットのページは見出しの色を変える
		const unsigned int color = selected ? kText : (pages_[i].kind == PageKind::Settings ? kSub : Rgb(130, 170, 200));
		itemFont_.Draw((float)r.x + 20, (float)r.y + (r.h - 20) / 2.f, ctx_.lang.Tr(pages_[i].title), color, kEdge);
	}
	smallFont_.Draw(16, (float)h - 52, "Tab / PageUp・Down", kSub, kEdge);
	smallFont_.Draw(16, (float)h - 32, ctx_.lang.Tr("でページを切り替え"), kSub, kEdge);
}

void ConfigScene::DrawRowBack(const Rect& rect, bool selected, bool hovered) const {
	// (地は少し透かす: 後ろの背景の模様 (視差効果) が見えるように)
	gfx::SetBlend(gfx::Blend::Alpha, selected ? 235 : 200);
	Fill(rect.x, rect.y, rect.w, rect.h, selected ? kRowSelected : (hovered ? kRowHover : kRow));
	gfx::SetBlend(gfx::Blend::Normal);
	if (selected) { Fill(rect.x, rect.y, 4, rect.h, kAccent); }
}

void ConfigScene::DrawButton(const Rect& rect, const std::string& text, bool hovered, bool enabled) const {
	Fill(rect.x, rect.y, rect.w, rect.h, hovered && enabled ? Rgb(78, 86, 108) : Rgb(60, 66, 84));
	const int tw = itemFont_.Width(text);
	itemFont_.Draw((float)rect.x + (rect.w - tw) / 2.f, (float)rect.y + (rect.h - 20) / 2.f, text, enabled ? kText : kSub, kEdge);
}

void ConfigScene::DrawScrollBar(const Page& page, int count) const {
	const int rows = VisibleRows();
	if (count <= rows) { return; }
	const Rect list = ListRect();
	// まだ上・下に項目があるときは、その端をぼかす (背景の色へだんだん消していく)。
	// 下は、行を切る端 (行の間の隙間も含めて) まで。動いている間は、見えている位置 (shown) で濃さを変える (端に着くと消える)
	constexpr int kFade = 48, kStrips = 16;
	const int bottom = list.y + rows * RowPitch;
	const double topAmount = std::clamp(page.shown, 0.0, 1.0);
	const double bottomAmount = std::clamp(count - rows - page.shown, 0.0, 1.0);
	for (int i = 0; i < kStrips; ++i) {
		const int alpha = 255 * (kStrips - i) / kStrips;
		const int y0 = kFade * i / kStrips, y1 = kFade * (i + 1) / kStrips;
		if (topAmount > 0) {
			gfx::SetBlend(gfx::Blend::Alpha, (int)(alpha * topAmount));
			Fill(list.x, list.y + y0, list.w - 8, y1 - y0, kBack);
		}
		if (bottomAmount > 0) {
			gfx::SetBlend(gfx::Blend::Alpha, (int)(alpha * bottomAmount));
			Fill(list.x, bottom - y1, list.w - 8, y1 - y0, kBack);
		}
	}
	gfx::SetBlend(gfx::Blend::Normal);
	const int trackX = list.Right() - 6;
	const int trackH = rows * RowPitch - 6;
	Fill(trackX, list.y, 6, trackH, kRow);
	const int thumbH = (std::max)(24, trackH * rows / count);
	const int thumbY = list.y + (int)std::lround((trackH - thumbH) * page.shown / (std::max)(1, count - rows));
	Fill(trackX, thumbY, 6, thumbH, kOff);
}

void ConfigScene::DrawSettingValue(const RowParts& parts, const SettingInfo& info, bool selected) const {
	const int mx = MouseX(), my = MouseY();
	const std::string value = ctx_.config.ValueOf(info);
	const float textY = (float)parts.value.y + (parts.value.h - 20) / 2.f;
	switch (info.type) {
	case SettingType::Bool: {
		const bool on = value == "true";
		const Rect& t = parts.toggle;
		Fill(t.x, t.y, t.w, t.h, on ? kGood : kOff);
		const int knob = t.h - 6;
		Fill(on ? t.Right() - 3 - knob : t.x + 3, t.y + 3, knob, knob, kText);
		const char* label = on ? "true" : "false";
		itemFont_.Draw((float)t.x - 14 - itemFont_.Width(label), textY, label, on ? kText : kSub, kEdge);
		return;
	}
	case SettingType::Choice: {
		DrawButton(parts.left, "◀", parts.left.Contains(mx, my));
		DrawButton(parts.right, "▶", parts.right.Contains(mx, my));
		const Rect& b = parts.box;
		Fill(b.x, b.y, b.w, b.h, kField);
		if (b.Contains(mx, my) || (dropdown_ && dropdown_->info == &info)) { Frame(b.x, b.y, b.w, b.h, kOff); }
		const std::string shown = Fit(itemFont_, info.ChoiceLabel(value), b.w - 40);
		const int tw = itemFont_.Width(shown);
		itemFont_.Draw((float)b.x + (b.w - tw) / 2.f, textY, shown, selected ? kAccent : kText, kEdge);
		// クリックで一覧が開くことの印
		smallFont_.Draw((float)b.Right() - 18, (float)b.y + (b.h - 14) / 2.f, "▼", kSub, kEdge);
		return;
	}
	case SettingType::Int:
	case SettingType::Double: {
		const bool editingThis = editing_ && editInfo_ == &info;
		for (int p = 0; p < parts.presetCount; ++p) {
			const std::string label = NumberParse::ToString(info.presets[p]);
			DrawButton(parts.presets[p], label.c_str(), parts.presets[p].Contains(mx, my), !editingThis);
		}
		DrawButton(parts.minus, "−", parts.minus.Contains(mx, my), !editingThis);
		DrawButton(parts.plus, "+", parts.plus.Contains(mx, my), !editingThis);
		const Rect& b = parts.box;
		Fill(b.x, b.y, b.w, b.h, kField);
		if (editingThis) {
			Frame(b.x, b.y, b.w, b.h, kAccent);
			input_.Draw(ToScreen(b.x + 8), ToScreen(b.y + (b.h - 16) / 2), &textFont_.Raw(), ToScreen(16));
			return;
		}
		if (b.Contains(mx, my)) { Frame(b.x, b.y, b.w, b.h, kOff); }
		std::string text = value;
		if (!info.unit.empty()) { text += " " + ctx_.lang.Tr(info.unit); }
		text = Fit(itemFont_, text, b.w - 12);
		const int tw = itemFont_.Width(text);
		itemFont_.Draw((float)b.x + (b.w - tw) / 2.f, textY, text, selected ? kAccent : kText, kEdge);
		return;
	}
	case SettingType::String: {
		const Rect& b = parts.box;
		if (info.list != SettingList::None) {
			const bool editingThis = editing_ && editInfo_ == &info;
			const bool openThis = dropdown_ && dropdown_->info == &info;
			DrawButton(parts.open, "▼", openThis || parts.open.Contains(mx, my), !editingThis);
		}
		Fill(b.x, b.y, b.w, b.h, kField);
		if (editing_ && editInfo_ == &info) {
			Frame(b.x, b.y, b.w, b.h, kAccent);
			input_.Draw(ToScreen(b.x + 8), ToScreen(b.y + (b.h - 16) / 2), &textFont_.Raw(), ToScreen(16));
			return;
		}
		if (b.Contains(mx, my)) { Frame(b.x, b.y, b.w, b.h, kOff); }
		if (info.list == SettingList::SkinElements) {
			// (書いてある文ではなく、今のスキンで隠している数)
			const int hidden = ctx_.config.HiddenSkinElementCount(ctx_.skin.FolderName());
			const std::string text = hidden == 0 ? ctx_.lang.Tr("すべて表示") : ctx_.lang.Format("{0} 個を隠しています", hidden);
			itemFont_.Draw((float)b.x + 10, textY, Fit(itemFont_, text, b.w - 20), selected ? kAccent : kText, kEdge);
		}
		else if (value.empty()) { itemFont_.Draw((float)b.x + 10, textY, ctx_.lang.Tr("(空)"), kSub, kEdge); }
		else { itemFont_.Draw((float)b.x + 10, textY, Fit(itemFont_, value, b.w - 20), selected ? kAccent : kText, kEdge); }
		return;
	}
	}
}

void ConfigScene::DrawSettingsPage(const Page& page) const {
	const int mx = MouseX(), my = MouseY();
	const Rect list = ListRect();
	SetClip(list.x, list.y, list.Right(), list.y + VisibleRows() * RowPitch); // (動いている間に、はみ出す行を切る)
	const auto [firstRow, endRow] = DrawnRows(page);
	for (int v = firstRow; v < endRow; ++v) {
		const int index = page.scroll + v;
		if (index < 0) { continue; }
		if (index >= (int)page.items.size()) { break; }
		const SettingInfo& info = *page.items[index];
		const bool modified = ctx_.config.ValueOf(info) != info.DefaultValue();
		const RowParts parts = PartsOf(v, &info, modified);
		const bool selected = index == page.cursor;
		DrawRowBack(parts.row, selected, parts.row.Contains(mx, my));
		const bool blocked = !SettingActions::Blocker(ctx_, info).empty();
		const int labelRight = (modified ? parts.reset.x : parts.leftEdge) - 12;
		itemFont_.Draw((float)parts.row.x + 20, (float)parts.row.y + 3, Fit(itemFont_, LabelOf(info), labelRight - parts.row.x - 20),
			blocked ? kSub : kText, kEdge);
		smallFont_.Draw((float)parts.row.x + 20, (float)parts.row.y + 27, NameOf(info), kSub, kEdge);
		if (modified) { DrawButton(parts.reset, ctx_.lang.Tr("既定"), parts.reset.Contains(mx, my)); }
		DrawSettingValue(parts, info, selected);
	}
	// スキンのページで、今のスキンに設定が無ければ、そう出す (最後の行の下に)
	if (&page == &pages_[(size_t)skinPage_] && skinItems_.empty()) {
		const int v = (int)page.items.size() - page.scroll;
		if (v >= 0 && v < VisibleRows()) {
			const std::string note = ctx_.lang.Format("スキン {0} には、スキンの設定がありません (skinconfig.json の Settings に書くと、ここに出ます)", ctx_.skin.FolderName());
			textFont_.Draw((float)list.x + 20, (float)(list.y + v * RowPitch + RowShift() + 14), Fit(textFont_, note, list.w - 40), kSub, kEdge);
		}
	}
	gfx::ResetClip();
	DrawScrollBar(page, (int)page.items.size());
}

void ConfigScene::DrawKeysPage(const Page& page) const {
	const Rect list = ListRect();
	const int mx = MouseX(), my = MouseY();
	const std::string guide = ctx_.lang.Format("打面ごとに {0} 個までキーを割り当てられます。枠を選んで Enter (またはクリック) の後、キーを押してください。＋ の枠で足し、BackSpace・右クリックで外します。",
		KeyConfig::kMaxKeysPerPad);
	textFont_.Draw((float)list.x, (float)list.y + 6, guide, kSub, kEdge);
	for (int s = 0; s < KeyColumns(); ++s) {
		const Rect cell = KeyCellRect(0, s);
		const std::string number = NumberParse::ToString(s + 1);
		smallFont_.Draw((float)cell.x + (cell.w - smallFont_.Width(number)) / 2.f, (float)cell.y - 18, number, kSub, kEdge);
	}
	for (int r = 0; r < (int)KeyConfig::Pads.size(); ++r) {
		const DrumPad pad = KeyConfig::Pads[r];
		const bool don = pad == DrumPad::LeftDon || pad == DrumPad::RightDon;
		const Rect first = KeyCellRect(r, 0);
		// 打面の名前 (ドンは赤、カッは青の印)
		Fill(list.x, first.y, 8, first.h, don ? Rgb(230, 80, 60) : kKa);
		itemFont_.Draw((float)list.x + 20, (float)first.y + (first.h - 20) / 2.f, ctx_.lang.Tr(KeyConfig::PadLabel(pad)).c_str(), kText, kEdge);
		const auto& keys = ctx_.keys.Keys(pad);
		for (int s = 0; s < KeySlotCount(pad); ++s) {
			const Rect cell = KeyCellRect(r, s);
			const bool selected = page.cursor == r && keySlot_ == s;
			const bool capturing = capture_ && !capture_->shortcut && capture_->pad == pad && capture_->slot == s;
			const bool adder = s >= (int)keys.size(); // 「追加」の枠
			Fill(cell.x, cell.y, cell.w, cell.h, selected ? kRowSelected : (cell.Contains(mx, my) ? kRowHover : kRow));
			if (selected) { Frame(cell.x, cell.y, cell.w, cell.h, kAccent); Frame(cell.x + 1, cell.y + 1, cell.w - 2, cell.h - 2, kAccent); }
			if (capturing) {
				// 割り当て待ち: 点滅させる
				if ((Clock::NowNs() / 400000000LL) % 2 == 0) { Fill(cell.x + 2, cell.y + 2, cell.w - 4, cell.h - 4, Rgb(90, 60, 40)); }
				const std::string wait = ctx_.lang.Tr("キーを押す");
				smallFont_.Draw((float)cell.x + (cell.w - smallFont_.Width(wait)) / 2.f, (float)cell.y + (cell.h - 14) / 2.f, wait, kAccent, kEdge);
				continue;
			}
			if (adder) {
				const char* plus = "＋";
				itemFont_.Draw((float)cell.x + (cell.w - itemFont_.Width(plus)) / 2.f, (float)cell.y + (cell.h - 20) / 2.f, plus, kSub, kEdge);
				continue;
			}
			const int key = keys[(size_t)s];
			const std::string name = Fit(itemFont_, KeyConfig::KeyName(key, ctx_.lang), cell.w - 8);
			const bool conflict = !OtherUsesOfPadKey(key, pad, s).empty();
			itemFont_.Draw((float)cell.x + (cell.w - itemFont_.Width(name)) / 2.f, (float)cell.y + (cell.h - 20) / 2.f, name,
				conflict ? kBad : kText, kEdge);
		}
	}
}

void ConfigScene::DrawShortcutsPage(const Page& page) const {
	const int mx = MouseX(), my = MouseY();
	const Rect list = ListRect();
	SetClip(list.x, list.y, list.Right(), list.y + VisibleRows() * RowPitch); // (動いている間に、はみ出す行を切る)
	const auto [firstRow, endRow] = DrawnRows(page);
	for (int v = firstRow; v < endRow; ++v) {
		const int index = page.scroll + v;
		if (index < 0) { continue; }
		if (index >= KeyConfig::kShortcutCount) { break; }
		const ShortcutInfo& info = KeyConfig::Shortcuts()[index];
		const ShortcutKey& key = ctx_.keys.Shortcut(info.id);
		const bool modified = key != info.defaultKey;
		const RowParts parts = ShortcutPartsOf(v, modified);
		const bool selected = index == page.cursor;
		DrawRowBack(parts.row, selected, parts.row.Contains(mx, my));
		itemFont_.Draw((float)parts.row.x + 20, (float)parts.row.y + 3, ctx_.lang.Tr(info.label), kText, kEdge);
		smallFont_.Draw((float)parts.row.x + 20, (float)parts.row.y + 27, info.commandName, kSub, kEdge);
		if (modified) { DrawButton(parts.reset, ctx_.lang.Tr("既定"), parts.reset.Contains(mx, my)); }
		const Rect& b = parts.box;
		Fill(b.x, b.y, b.w, b.h, kField);
		const bool capturing = capture_ && capture_->shortcut && capture_->id == info.id;
		if (capturing) {
			Frame(b.x, b.y, b.w, b.h, kAccent);
			if ((Clock::NowNs() / 400000000LL) % 2 == 0) { Fill(b.x + 2, b.y + 2, b.w - 4, b.h - 4, Rgb(90, 60, 40)); }
			const std::string wait = ctx_.lang.Tr("キーを押してください");
			textFont_.Draw((float)b.x + (b.w - textFont_.Width(wait)) / 2.f, (float)b.y + (b.h - 16) / 2.f, wait, kAccent, kEdge);
			continue;
		}
		if (b.Contains(mx, my)) { Frame(b.x, b.y, b.w, b.h, kOff); }
		const std::string text = KeyConfig::ShortcutText(key, ctx_.lang);
		const bool conflict = !OtherUsesOfShortcut(key, info.id).empty();
		itemFont_.Draw((float)b.x + (b.w - itemFont_.Width(text)) / 2.f, (float)b.y + (b.h - 20) / 2.f, text,
			key.key == 0 ? kOff : (conflict ? kBad : (selected ? kAccent : kText)), kEdge);
	}
	gfx::ResetClip();
	DrawScrollBar(page, KeyConfig::kShortcutCount);
}

void ConfigScene::DrawDetail() const {
	const Rect d = DetailRect();
	gfx::SetBlend(gfx::Blend::Alpha, 225); // (少し透かす)
	Fill(d.x, d.y, d.w, d.h, kPanel);
	gfx::SetBlend(gfx::Blend::Normal);
	Fill(d.x, d.y, d.w, 2, Rgb(52, 57, 72));
	const float x = (float)d.x + 18;
	const int textWidth = d.w - 36;
	const Page& page = CurrentPage();
	std::string title, description, info, hint;
	std::vector<std::string> warnings;

	switch (page.kind) {
	case PageKind::Settings: {
		if (page.items.empty()) { break; }
		const SettingInfo& s = *page.items[page.cursor];
		const Localization& lang = ctx_.lang;
		title = LabelOf(s) + "   " + NameOf(s);
		description = DescriptionOf(s);
		auto shown = [&lang](const std::string& value) { return value.empty() ? lang.Tr("(空)") : value; };
		info = lang.Format("型: {0}    受け付ける値: {1}", lang.Tr(s.TypeName()), s.Accepts(lang));
		if (!s.unit.empty()) { info += " (" + ctx_.lang.Tr(s.unit) + ")"; }
		info += lang.Format("    今: {0}    既定: {1}", shown(ctx_.config.ValueOf(s)), shown(s.DefaultValue()));
		if (const std::string blocker = SettingActions::Blocker(ctx_, s); !blocker.empty()) { warnings.push_back(blocker); }
		if (dropdown_ && dropdown_->info->list == SettingList::SkinElements) {
			hint = lang.Tr("↑↓・ホイール: 選ぶ    Enter・クリック: 出す・隠すを切り替え    Esc・右クリック・外をクリック: 閉じる");
		}
		else if (dropdown_) {
			hint = lang.Tr("↑↓・ホイール: 選ぶ    Enter・クリック: 決める    Esc・右クリック・外をクリック: 閉じる");
		}
		else if (editing_) {
			hint = lang.Tr("Enter: 決定    Esc・右クリック: 取り消し    入力欄の外をクリック: 決定");
			if (s.type == SettingType::String && s.allowEmpty) { hint += lang.Tr("    (全部消して決定すると空にできます)"); }
		}
		else if (s.type == SettingType::String && ListOnly(s)) {
			hint = lang.Tr("↑↓: 選ぶ    Enter・クリック: 候補から選ぶ    Delete: 既定値に戻す    Esc: 戻る");
		}
		else if (s.type == SettingType::String && s.list != SettingList::None) {
			hint = lang.Tr("↑↓: 選ぶ    Enter・▼: 候補から選ぶ    入力欄をクリック: 直接入力    Delete: 既定値に戻す    Esc: 戻る");
		}
		else if (s.type == SettingType::String) {
			hint = lang.Tr("↑↓: 選ぶ    Enter・クリック: 入力    Delete: 既定値に戻す    Esc: 戻る");
		}
		else if (s.type == SettingType::Choice) {
			hint = lang.Tr("↑↓: 選ぶ    ←→・◀▶: 切り替え    Enter・名前をクリック: 一覧から選ぶ    Delete: 既定値に戻す    Esc: 戻る");
		}
		else if (s.type == SettingType::Bool) {
			hint = lang.Tr("↑↓: 選ぶ    ←→・Enter・クリック: 切り替え    Delete: 既定値に戻す    Esc: 戻る");
		}
		else {
			hint = lang.Tr(s.type == SettingType::Double ? "↑↓: 選ぶ    ←→・−+: 変える (Shift: ×10 / Ctrl: ×0.1)    Enter・値をクリック: 直接入力    Delete: 既定値    Esc: 戻る"
				: "↑↓: 選ぶ    ←→・−+: 変える (Shift: ×10)    Enter・値をクリック: 直接入力    Delete: 既定値    Esc: 戻る");
		}
		break;
	}
	case PageKind::Keys: {
		const DrumPad pad = KeyConfig::Pads[page.cursor];
		const auto& keys = ctx_.keys.Keys(pad);
		const bool adder = keySlot_ >= (int)keys.size();
		const int key = adder ? 0 : keys[(size_t)keySlot_];
		const Localization& lang = ctx_.lang;
		const std::string padLabel = lang.Tr(KeyConfig::PadLabel(pad));
		title = (adder ? lang.Format("{0} に足す", padLabel) : lang.Format("{0} の {1} 番目", padLabel, keySlot_ + 1)) + "   " + KeyConfig::PadName(pad);
		description = lang.Tr("太鼓の打面に割り当てるキー。演奏・選曲の操作に使います。");
		std::string defaults;
		for (int k : KeyConfig::DefaultKeys(pad)) { defaults += (defaults.empty() ? "" : ", ") + KeyConfig::KeyName(k, lang); }
		info = (adder ? lang.Tr("今: (追加)") : lang.Format("今: {0}", KeyConfig::KeyName(key, lang))) + lang.Format("    既定の割り当て: {0}", defaults);
		if (!adder) {
			for (const std::string& use : OtherUsesOfPadKey(key, pad, keySlot_)) { warnings.push_back(lang.Format("{0} は {1} にも割り当てられています", KeyConfig::KeyName(key, lang), use)); }
		}
		hint = lang.Tr(capture_ ? "割り当てるキーを押してください    Esc・クリック: 取り消し    (Esc とコマンドを開くキーは割り当てられません)" :
			"↑↓←→: 選ぶ    Enter・クリック: 割り当てる (＋ の枠なら足す)    BackSpace・右クリック: 外す (後ろを詰める)    Delete: 打面を既定に戻す    Esc: 戻る");
		break;
	}
	case PageKind::Shortcuts: {
		const ShortcutInfo& s = KeyConfig::Shortcuts()[page.cursor];
		const ShortcutKey& key = ctx_.keys.Shortcut(s.id);
		const Localization& lang = ctx_.lang;
		title = lang.Tr(s.label) + "   " + s.name;
		description = lang.Tr(s.description) + lang.Format("。設定画面と、文字の入力中は反応しません (/Shortcut {0} キー でも変えられます)", s.commandName);
		info = lang.Format("今: {0}    既定: {1}", KeyConfig::ShortcutText(key, lang), KeyConfig::ShortcutText(s.defaultKey, lang));
		for (const std::string& use : OtherUsesOfShortcut(key, s.id)) { warnings.push_back(lang.Format("{0} は {1} にも割り当てられています", KeyConfig::ShortcutText(key, lang), use)); }
		hint = lang.Tr(capture_ ? "割り当てるキーを押してください (Shift・Ctrl と組み合わせられます)    Esc・クリック: 取り消し    (Esc と「/」は割り当てられません)" :
			"↑↓: 選ぶ    Enter・クリック: 割り当てる    BackSpace: 外す    Delete: 既定に戻す    Esc: 戻る");
		break;
	}
	}

	itemFont_.Draw(x, (float)d.y + 10, Fit(itemFont_, title, textWidth), kText, kEdge);
	float y = (float)d.y + 32;
	auto lines = Wrap(textFont_, description, textWidth);
	// (説明は、今の値の行の上に入るだけ。入らなければ最後の行を … で終える)
	constexpr size_t kMaxLines = 3;
	if (lines.size() > kMaxLines) {
		lines.resize(kMaxLines);
		lines.back() = Fit(textFont_, lines.back() + " …", textWidth);
	}
	for (const auto& line : lines) {
		textFont_.Draw(x, y, line, Rgb(200, 205, 215), kEdge);
		y += 17;
	}
	textFont_.Draw(x, (float)d.y + 86, Fit(textFont_, info, textWidth), Rgb(140, 200, 255), kEdge);
	if (!warnings.empty()) {
		const std::string text = Fit(textFont_, ctx_.lang.Format("注意: {0}", warnings.front()), textWidth);
		textFont_.Draw((float)d.Right() - 18 - textFont_.Width(text), (float)d.y + 10, text, kBad, kEdge);
	}
	smallFont_.Draw(x, (float)d.y + 108, Fit(smallFont_, hint, textWidth), kSub, kEdge);
}

} // namespace tmg
