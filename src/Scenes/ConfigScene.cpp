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

// 背景 (文書の後ろに描くもの) の色
constexpr Color kBack = Rgb(22, 24, 30);
constexpr Color kCircle = Rgb(38, 42, 53);
constexpr Color kRing = Rgb(32, 35, 44);

// スキンの画面 (SkinScreen の順) の、設定画面に出す名前
constexpr std::array<const char*, (size_t)SkinScreen::Count> kSkinScreenLabels = {
	TrKey("タイトル画面"), TrKey("選曲画面"), TrKey("読み込み画面"), TrKey("演奏画面"), TrKey("結果画面"), TrKey("一時停止の画面") };

// 候補から選ぶだけの文字列の項目 (入力欄をクリックしても、直接入力せずに候補を出す)
bool ListOnly(const SettingInfo& info) {
	return info.list == SettingList::Skins || info.list == SettingList::SkinElements;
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
	editing_ = false;
	capture_.reset();
	dropdown_.reset();
	pointerDown_ = false;
	backdropTime_ = -1;
	status_.clear();
	statusTimer_.Stop();
	repeat_.Reset();
	RefreshSkinItems();
	view_ = ConfigView::Open();
	if (!view_) { return; }
	view_->SetListOffset(CurrentPage().scroll);
	if (const char* test = std::getenv("TMG_TEST_CONFIG")) {
		// (テスト: "ページ[,行[,1]]"。行を選び、3 つ目が 1 ならその行のプルダウンを開く)
		const std::vector<std::string> parts = Text::Split(test, ',');
		auto part = [&parts](size_t i) { return i < parts.size() ? NumberParse::Leading<int>(parts[i]) : 0; };
		SwitchPage(std::clamp(part(0), 0, (int)pages_.size() - 1));
		Page& page = CurrentPage();
		page.cursor = std::clamp(part(1), 0, (std::max)(0, RowCount(page) - 1));
		view_->KeepRowVisible();
		if (part(2) == 1 && page.kind == PageKind::Settings && !page.items.empty()) { OpenDropdown(*page.items[(size_t)page.cursor]); }
	}
}

void ConfigScene::OnExit() {
	if (view_) { CurrentPage().scroll = view_->ListOffset(); }
	view_.reset();
	editing_ = false;
	capture_.reset();
	dropdown_.reset();
	FlushSave(true);
}

// ------------------------------------------------------------
// 処理
// ------------------------------------------------------------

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
}

std::string ConfigScene::LabelOf(const SettingInfo& info) const { return info.IsSkinSetting() ? info.label : ctx_.lang.Tr(info.label); }

std::string ConfigScene::DescriptionOf(const SettingInfo& info) const {
	if (!info.IsSkinSetting()) { return ctx_.lang.Tr(info.description); }
	return info.description.empty() ? ctx_.lang.Format("スキン {0} の設定 (スキンの skinconfig.json の Settings に書いてあるもの)", ctx_.skin.FolderName()) : info.description;
}

std::string ConfigScene::NameOf(const SettingInfo& info) const { return info.IsSkinSetting() ? "settings." + info.name : info.name; }

void ConfigScene::Update() {
	RefreshSkinItems();
	if (std::string picked; sys::TakePickedFolder(picked) && pickingFor_ != nullptr) {
		AddFolder(*pickingFor_, picked);
		pickingFor_ = nullptr;
	}
	if (!view_) {
		// (文書を開けなかった。戻ることだけできるようにする)
		if (ctx_.input.Triggered(Key::Escape) || !ctx_.mouse.Presses().empty()) { Back(); }
		return;
	}
	PointView();
	if (editing_) { UpdateEditing(); }
	else if (capture_) { UpdateCapture(); }
	else if (dropdown_) {
		UpdateDropdown();
		FlushSave(false);
	}
	else {
		UpdateMouse();
		if (!editing_ && !capture_ && !dropdown_ && ctx_.scene.Is(SceneId::Config)) { UpdateKeyboard(); }
		FlushSave(false);
	}
}

void ConfigScene::PointView() {
	const MouseInput& mouse = ctx_.mouse;
	for (const MouseInput::Click& click : mouse.Presses()) {
		if ((click.button & Mouse::Left) != 0) { pointerDown_ = true; }
	}
	if ((input::MouseButtons() & Mouse::Left) == 0) { pointerDown_ = false; }
	view_->SetPointer(mouse.X(), mouse.Y(), pointerDown_);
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
	const MouseInput& mouse = ctx_.mouse;
	if (mouse.Wheel() != 0) { view_->Wheel(mouse.Wheel()); } // (選んでいる行は変えない)
	for (const MouseInput::Click& click : mouse.Presses()) {
		const ConfigView::Part part = view_->PartAt(click.x, click.y);
		if ((click.button & Mouse::Right) != 0) {
			// キーのページで割り当ての枠の上なら、その割り当てを外す (後ろを詰める)
			Page& page = CurrentPage();
			if (page.kind == PageKind::Keys && part.name == "cell" && part.sub < (int)ctx_.keys.Keys(KeyConfig::Pads[(size_t)part.index]).size()) {
				page.cursor = part.index;
				keySlot_ = part.sub;
				ClearSelectedKey();
				return;
			}
			Back();
			return;
		}
		if ((click.button & Mouse::Left) != 0) {
			Press(part);
			return;
		}
	}
}

void ConfigScene::Press(const ConfigView::Part& part) {
	if (part.name == "tab") {
		SwitchPage(part.index);
		return;
	}
	Page& page = CurrentPage();
	if (part.index < 0 || part.index >= RowCount(page)) { return; }
	switch (page.kind) {
	case PageKind::Keys:
		if (part.name == "cell") {
			page.cursor = part.index;
			keySlot_ = part.sub;
			BeginPadCapture(KeyConfig::Pads[(size_t)part.index], part.sub);
		}
		return;
	case PageKind::Shortcuts: {
		page.cursor = part.index;
		const ShortcutInfo& info = KeyConfig::Shortcuts()[(size_t)part.index];
		if (part.name == "reset") { ResetShortcut(info); }
		else if (part.name == "box") { BeginShortcutCapture(info.id); }
		return;
	}
	case PageKind::Settings: {
		page.cursor = part.index;
		const SettingInfo& info = *page.items[(size_t)part.index];
		if (part.name == "reset") { ChangeSetting(info, info.DefaultValue(), true); }
		else if (part.name == "preset") { ChangeSetting(info, NumberParse::ToString(info.presets[(size_t)part.sub]), true); }
		else if (part.name == "toggle" || part.name == "more") {
			Step(info, 1);
			FlushSave(true);
		}
		else if (part.name == "less") {
			Step(info, -1);
			FlushSave(true);
		}
		else if (part.name == "open" || (part.name == "box" && (info.type == SettingType::Choice || ListOnly(info)))) { OpenDropdown(info); }
		else if (part.name == "box") { BeginEdit(info); }
		return;
	}
	}
}

void ConfigScene::UpdateEditing() {
	using TextEnd = ui::UiView::TextEnd;
	TextEnd end = view_->TakeTextEnd();
	// マウス: 右クリックで取り消し、入力欄の外を左クリックで決定
	for (const MouseInput::Click& click : ctx_.mouse.Presses()) {
		if ((click.button & Mouse::Right) != 0) { end = TextEnd::Cancel; }
		else if ((click.button & Mouse::Left) != 0 && end == TextEnd::None && !view_->InText(click.x, click.y)) { end = TextEnd::Accept; }
	}
	if (end == TextEnd::None) { return; } // 入力中
	// 確定に使った Enter / Esc / クリックで画面が反応しないように
	ctx_.input.BlockNewPresses();
	ctx_.mouse.BlockNewPresses();
	if (end == TextEnd::Accept) {
		std::string text = view_->Text();
		std::erase(text, '\t');
		const SettingActions::Result result = SettingActions::Change(ctx_, *editInfo_, text, false);
		SetStatus(result.message, !result.ok);
		if (!result.ok) {
			// 受け付けない値なら、入力した文字を残して入力を続けてもらう
			view_->BeginText(text, false);
			return;
		}
		pendingSave_ = true;
	}
	else { SetStatus(ctx_.lang.Tr("入力を取り消しました"), false); }
	view_->EndText();
	editing_ = false;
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
	CurrentPage().scroll = view_->ListOffset();
	pageIndex_ = ((page % count) + count) % count;
	view_->SetListOffset(CurrentPage().scroll);
	repeat_.Reset();
}

int ConfigScene::RowCount(const Page& page) const {
	switch (page.kind) {
	case PageKind::Settings:  return (int)page.items.size();
	case PageKind::Keys:      return (int)KeyConfig::Pads.size();
	case PageKind::Shortcuts: return KeyConfig::kShortcutCount;
	}
	return 0;
}

void ConfigScene::MoveCursor(int delta) {
	Page& page = CurrentPage();
	const int count = RowCount(page);
	if (count == 0) { return; }
	page.cursor = std::clamp(page.cursor + delta, 0, count - 1);
	if (page.kind == PageKind::Keys) { keySlot_ = std::clamp(keySlot_, 0, KeySlotCount(KeyConfig::Pads[(size_t)page.cursor]) - 1); }
	view_->KeepRowVisible();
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
	view_->KeepRowVisible(); // ホイールで一覧を動かしていても、入力欄・割り当て待ちの行を見えるようにする
	switch (page.kind) {
	case PageKind::Settings: {
		if (page.items.empty()) { return; }
		const SettingInfo& info = *page.items[page.cursor];
		if (info.type == SettingType::Bool) {
			Step(info, 1);
			FlushSave(true);
		}
		else if (info.type == SettingType::Choice || info.list != SettingList::None) {
			OpenDropdown(info);
		}
		else {
			BeginEdit(info);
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
	const Localization& lang = ctx_.lang;
	std::vector<ListItem> items;
	auto add = [&items](std::string value, std::string label, std::string note = {}, std::string mark = {}) {
		items.push_back({ .value = std::move(value), .label = std::move(label), .note = std::move(note), .mark = std::move(mark) });
	};
	// 選べない行 (知らせ・選べない理由)
	auto tell = [&items](std::string label, std::string note = {}) { items.push_back({ .label = std::move(label), .note = std::move(note), .enabled = false }); };
	auto tellProbing = [&](bool done, bool ffmpegFound) {
		if (!done) { tell(lang.Tr("使えるエンコーダを調べています…")); }
		else if (!ffmpegFound) { tell(lang.Tr("ffmpeg を起動できません (tools に置くか、FfmpegPath を確かめてください)")); }
	};
	// 選択肢の項目 (EnvironmentMode・スキンの設定): 選択肢そのもの (直接入力は無し)
	if (info.type == SettingType::Choice) {
		for (const std::string& choice : info.Choices()) { add(choice, info.ChoiceLabel(choice)); }
		return items;
	}
	const VideoEncoders::Result probed = ctx_.encoders.Snapshot();
	const std::string autoName(VideoEncoders::AutoName);
	switch (info.list) {
	case SettingList::None:
		break;
	case SettingList::VideoEncoders: {
		add(autoName, autoName, probed.done ? lang.Format("この環境では {0}", VideoEncoders::AutoPick(probed)) : lang.Tr("(使えるものを調べています…)"));
		for (const std::string& name : probed.usable) {
			const VideoEncoders::Candidate* candidate = VideoEncoders::Find(name);
			add(name, name, candidate != nullptr ? lang.Tr(candidate->label) : std::string());
		}
		tellProbing(probed.done, probed.ffmpegFound);
		break;
	}
	case SettingList::AudioEncoders: {
		// 使えるもの (この環境の ffmpeg に入っていて、録画の拡張子の入れ物に入れられるもの)。入れ物に入らないものは、選べない行で出す
		const AudioEncoders::Result audio = ctx_.audioEncoders.Snapshot();
		for (size_t i = 0; i < audio.states.size() && i < AudioEncoders::Candidates.size(); ++i) {
			const AudioEncoders::Candidate& candidate = AudioEncoders::Candidates[i];
			const std::string name(candidate.name);
			if (audio.states[i] == AudioEncoders::State::Usable) { add(name, name, lang.Tr(candidate.label)); }
			else if (audio.states[i] == AudioEncoders::State::NoContainer) { tell(name, lang.Format("(.{0} の録画には入れられません)", audio.extension)); }
		}
		tellProbing(audio.done, audio.ffmpegFound);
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
			const std::string extension(candidate.extension);
			add(extension, extension, rejected.empty() ? lang.Tr(candidate.label) : lang.Format("× {0} は入れられません", rejected));
		}
		break;
	}
	case SettingList::AudioEncoderArgs: {
		// 今のエンコーダのおすすめ (おすすめが無いものは「渡さない」)
		const std::string encoder = AudioEncoders::NameOf(ctx_.config.RecordAudioEncoder);
		const std::string recommended(AudioEncoders::RecommendedArgs(encoder));
		add(recommended, recommended.empty() ? lang.Tr("(渡さない)") : recommended, lang.Format("{0} のおすすめ", encoder));
		break;
	}
	case SettingList::Folders: {
		// 足してあるフォルダ (選ぶと外す)・フォルダを選んで足す・曲の一覧を読み直す
		for (const std::filesystem::path& folder : ctx_.config.SongFolderPaths()) {
			const std::string name = Encoding::FromPath(folder);
			std::error_code error;
			add("remove:" + name, name, std::filesystem::is_directory(folder, error) ? lang.Tr("外す") : lang.Tr("(ありません)"), "close");
		}
		add("add:", lang.Tr("フォルダを選んで足す…"), {}, "plus");
		add("reload:", lang.Tr("曲の一覧を読み直す (設定画面を閉じるとき)"), {}, "reload");
		break;
	}
	case SettingList::AudioDrivers:
		// (直接入力は無し: この環境で選べるものだけ。Auto は今使っているもの)
		add("Auto", "Auto", lang.Format("(今は {0})", sys::CurrentAudioDriver().empty() ? lang.Tr("音を出せていません") : sys::CurrentAudioDriver()));
		for (const std::string& driver : sys::AudioDrivers()) { add(driver, driver); }
		return items;
	case SettingList::RenderDrivers:
		// (直接入力は無し: この環境で選べるものだけ。Auto は今使っているもの)
		add("Auto", "Auto", lang.Format("(今は {0})", gfx::DriverName()));
		for (const std::string& driver : sys::RenderDrivers()) { add(driver, driver); }
		return items;
	case SettingList::Languages:
		// (直接入力は無し: Languages フォルダにあるものだけ)
		for (const Localization::Available& language : languages_) { add(language.code, language.name, language.code); }
		return items;
	case SettingList::VideoEncoderArgs: {
		// 今のエンコーダ (Auto なら選ぶもの) のおすすめ
		const std::string encoder = VideoEncoders::PeekEncoder(ctx_.config, probed);
		const std::string recommended(VideoEncoders::RecommendedArgs(encoder));
		add(autoName, autoName, encoder.empty() ? lang.Tr("(エンコーダを調べています…)") : lang.Format("{0} のおすすめ", encoder));
		if (!encoder.empty()) { add(recommended, recommended); }
		break;
	}
	case SettingList::Skins:
		// (直接入力は無し: Skins フォルダにあるものだけ)
		for (const std::string& name : Skin::List()) { add(name, name); }
		if (items.empty()) { tell(lang.Tr("(Skins フォルダにスキンがありません)")); }
		return items;
	case SettingList::SkinElements: {
		// 今のスキンの、画面ごとの要素 (選ぶと表示・非表示を入れ替える。出しているものに印)
		const std::string& skin = ctx_.skin.FolderName();
		for (size_t s = 0; s < (size_t)SkinScreen::Count; ++s) {
			const auto& names = ctx_.skin.Elems((SkinScreen)s);
			if (!names || names->empty()) { continue; }
			const std::string screen = Skin::ScreenName((SkinScreen)s);
			items.push_back({ .label = lang.Tr(kSkinScreenLabels[s]), .enabled = false, .caption = true });
			for (const std::string& name : *names) {
				const bool hidden = ctx_.config.SkinElementHidden(skin, screen, name);
				add("toggle:" + screen + "|" + name, name, hidden ? lang.Tr("(隠す)") : std::string(), hidden ? "" : "check");
			}
		}
		add("show:", lang.Tr("すべて表示する"), {}, "reset");
		return items;
	}
	}
	items.push_back({ .label = lang.Tr("直接入力…"), .mark = "edit", .typeIn = true });
	return items;
}

void ConfigScene::OpenDropdown(const SettingInfo& info) {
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
	if (info.list == SettingList::Languages) { languages_ = Localization::List(); } // (言葉のファイルを読むので、毎フレームは調べない)
	Dropdown dropdown;
	dropdown.info = &info;
	dropdown.mouseX = ctx_.mouse.X();
	dropdown.mouseY = ctx_.mouse.Y();
	const std::vector<ListItem> items = ListItems(info);
	dropdown.count = (int)items.size();
	dropdown.cursor = CurrentItem(info, items);
	dropdown_ = dropdown;
	view_->KeepRowVisible();
	view_->KeepItemVisible(false);
	repeat_.Reset();
	ctx_.input.BlockNewPresses();
	ctx_.mouse.BlockNewPresses();
}

int ConfigScene::CurrentItem(const SettingInfo& info, const std::vector<ListItem>& items) const {
	const std::string current = ctx_.config.ValueOf(info);
	const std::string value = VideoEncoders::IsAuto(current) ? std::string(VideoEncoders::AutoName) : current;
	auto found = std::ranges::find_if(items, [&value](const ListItem& item) { return item.enabled && !item.typeIn && item.value == value; });
	if (found == items.end()) { found = std::ranges::find_if(items, &ListItem::enabled); }
	return found != items.end() ? (int)(found - items.begin()) : 0;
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
		BeginEdit(info);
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
	if (statusError_) { return; } // (外せなかった: 最後の 1 つなど)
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
	if (statusError_) { return; }
	SetStatus(ctx_.lang.Format("{0} を足しました (設定画面を閉じるときに、曲の一覧を読み直します)", name), false);
}

void ConfigScene::UpdateDropdown() {
	Dropdown& d = *dropdown_;
	const SettingInfo& info = *d.info;
	const std::vector<ListItem> items = ListItems(info); // 調べ終わると増える
	const int count = (int)items.size();
	if (count != std::exchange(d.count, count) && !d.chosen) {
		d.cursor = CurrentItem(info, items);
		view_->KeepItemVisible(false);
	}
	d.cursor = std::clamp(d.cursor, 0, count - 1);
	auto choose = [&d](int index) {
		d.cursor = index;
		d.chosen = true;
	};
	auto selectable = [&](int index) { return index >= 0 && index < count && items[(size_t)index].enabled; };
	// 選べない行は飛ばす
	auto move = [&](int delta) {
		for (int next = d.cursor + delta; next >= 0 && next < count; next += delta) {
			if (selectable(next)) {
				choose(next);
				break;
			}
		}
		d.byMouse = false;
		view_->KeepItemVisible(true);
	};

	const MouseInput& mouse = ctx_.mouse;
	if (mouse.Wheel() != 0) { view_->Wheel(mouse.Wheel()); }
	if (mouse.Wheel() != 0 || mouse.X() != d.mouseX || mouse.Y() != d.mouseY) {
		d.byMouse = true;
		d.mouseX = mouse.X();
		d.mouseY = mouse.Y();
	}
	if (d.byMouse) {
		// マウスが乗った行を選ぶ。乗っていなくて、ホイールで回して選んでいる行が外に出たら、見えている端の行に移す
		// (回した後の Enter で、見えない行を選ばないように)
		const ConfigView::Part part = view_->PartAt(mouse.X(), mouse.Y());
		const auto [first, last] = view_->VisibleItems();
		if (part.name == "item") {
			if (selectable(part.index)) { choose(part.index); }
		}
		else if (first >= 0 && (d.cursor < first || d.cursor > last)) {
			const int step = d.cursor < first ? 1 : -1;
			for (int i = step > 0 ? first : last; i >= first && i <= last; i += step) {
				if (selectable(i)) {
					choose(i);
					break;
				}
			}
		}
	}
	for (const MouseInput::Click& click : mouse.Presses()) {
		if ((click.button & Mouse::Right) != 0) {
			CloseDropdown();
			return;
		}
		if ((click.button & Mouse::Left) == 0) { continue; }
		const ConfigView::Part part = view_->PartAt(click.x, click.y);
		if (part.name == "item") {
			if (selectable(part.index)) { ChooseListItem(info, items[(size_t)part.index]); }
		}
		else if (part.name != "popup") { CloseDropdown(); }
		return;
	}

	const KeyboardInput& input = ctx_.input;
	if (input.Triggered(Key::Escape)) {
		CloseDropdown();
		return;
	}
	if (Repeat(Key::Up)) { move(-1); }
	if (Repeat(Key::Down)) { move(1); }
	if ((input.Triggered(Key::Return) || input.Triggered(Key::NumpadEnter)) && selectable(d.cursor)) { ChooseListItem(info, items[(size_t)d.cursor]); }
}

void ConfigScene::BeginEdit(const SettingInfo& info) {
	if (const std::string blocker = SettingActions::Blocker(ctx_, info); !blocker.empty()) {
		SetStatus(blocker, true);
		return;
	}
	// (数は、すぐ打ち替えられるように全部を選んでおく)
	view_->BeginText(ctx_.config.ValueOf(info), info.type != SettingType::String);
	view_->KeepRowVisible();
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

int ConfigScene::KeySlotCount(DrumPad pad) const {
	return (std::min)((int)ctx_.keys.Keys(pad).size() + 1, KeyConfig::kMaxKeysPerPad);
}

// ------------------------------------------------------------
// 文書に出すもの
// ------------------------------------------------------------

ConfigView::Model ConfigScene::BuildModel() const {
	const Localization& lang = ctx_.lang;
	const Page& page = CurrentPage();
	ConfigView::Model model;
	model.latin = lang.Code() != "ja" && !lang.Code().starts_with("zh");
	model.heading = lang.Tr("設定");
	for (const Page& other : pages_) { model.tabs.push_back({ lang.Tr(other.title), other.kind == PageKind::Keys }); }
	model.page = pageIndex_;
	model.paging = lang.Tr("ページの切り替え");
	model.title = lang.Tr(page.title);
	model.status = status_;
	model.statusError = statusError_;
	model.statusShown = !status_.empty() && statusTimer_.Elapsed() < StatusSeconds;
	model.cursor = page.cursor;
	model.slot = keySlot_;
	model.resetText = lang.Tr("既定");

	switch (page.kind) {
	case PageKind::Settings:
		for (const SettingInfo* info : page.items) { model.rows.push_back(SettingRow(*info)); }
		if (&page == &pages_[(size_t)skinPage_] && skinItems_.empty()) {
			model.note = lang.Format("スキン {0} には、スキンの設定がありません (skinconfig.json の Settings に書くと、ここに出ます)", ctx_.skin.FolderName());
		}
		if (!page.items.empty()) { DescribeSetting(model, *page.items[(size_t)page.cursor]); }
		break;
	case PageKind::Keys:
		model.guide = lang.Format("打面ごとに {0} 個までキーを割り当てられます。枠を選んで Enter (またはクリック) の後、キーを押してください。＋ の枠で足し、BackSpace・右クリックで外します。",
			KeyConfig::kMaxKeysPerPad);
		for (const DrumPad pad : KeyConfig::Pads) { model.pads.push_back(PadRow(pad)); }
		DescribePad(model, KeyConfig::Pads[(size_t)page.cursor]);
		break;
	case PageKind::Shortcuts:
		for (const ShortcutInfo& info : KeyConfig::Shortcuts()) { model.rows.push_back(ShortcutRow(info)); }
		DescribeShortcut(model, KeyConfig::Shortcuts()[(size_t)page.cursor]);
		break;
	}
	if (dropdown_) {
		model.listOpen = true;
		model.items = DropdownRows();
		model.itemCursor = dropdown_->cursor;
	}
	return model;
}

ConfigView::Row ConfigScene::SettingRow(const SettingInfo& info) const {
	const Localization& lang = ctx_.lang;
	const std::string value = ctx_.config.ValueOf(info);
	ConfigView::Row row;
	row.label = LabelOf(info);
	row.name = NameOf(info);
	row.value = value;
	row.modified = value != info.DefaultValue();
	row.blocked = !SettingActions::Blocker(ctx_, info).empty();
	row.opened = dropdown_ && dropdown_->info == &info;
	if (editing_ && editInfo_ == &info) { row.edit.push_back(0); }
	switch (info.type) {
	case SettingType::Bool:
		row.kind = "toggle";
		row.on = value == "true";
		row.value = lang.Tr(row.on ? "オン" : "オフ");
		break;
	case SettingType::Choice:
		row.kind = "choice";
		row.value = info.ChoiceLabel(value);
		break;
	case SettingType::Int:
	case SettingType::Double:
		row.kind = "number";
		if (!info.unit.empty()) { row.unit = lang.Tr(info.unit); }
		for (const double preset : info.presets) { row.presets.push_back(NumberParse::ToString(preset)); }
		break;
	case SettingType::String:
		row.kind = "text";
		row.listed = info.list != SettingList::None;
		if (info.list == SettingList::SkinElements) {
			// (書いてある文ではなく、今のスキンで隠している数)
			const int hidden = ctx_.config.HiddenSkinElementCount(ctx_.skin.FolderName());
			row.value = hidden == 0 ? lang.Tr("すべて表示") : lang.Format("{0} 個を隠しています", hidden);
		}
		else if (value.empty()) {
			row.value = lang.Tr("(空)");
			row.faint = true;
		}
		break;
	}
	return row;
}

ConfigView::Row ConfigScene::ShortcutRow(const ShortcutInfo& info) const {
	const ShortcutKey& key = ctx_.keys.Shortcut(info.id);
	ConfigView::Row row;
	row.kind = "key";
	row.label = ctx_.lang.Tr(info.label);
	row.name = info.commandName;
	row.modified = key != info.defaultKey;
	row.waiting = capture_ && capture_->shortcut && capture_->id == info.id;
	row.value = row.waiting ? ctx_.lang.Tr("キーを押してください") : KeyConfig::ShortcutText(key, ctx_.lang);
	row.faint = key.key == 0;
	row.conflict = !OtherUsesOfShortcut(key, info.id).empty();
	return row;
}

ConfigView::Pad ConfigScene::PadRow(DrumPad pad) const {
	ConfigView::Pad row;
	row.label = ctx_.lang.Tr(KeyConfig::PadLabel(pad));
	row.don = pad == DrumPad::LeftDon || pad == DrumPad::RightDon;
	const auto& keys = ctx_.keys.Keys(pad);
	for (int s = 0; s < KeySlotCount(pad); ++s) {
		ConfigView::Cell cell;
		cell.adder = s >= (int)keys.size();
		cell.waiting = capture_ && !capture_->shortcut && capture_->pad == pad && capture_->slot == s;
		if (cell.waiting) { cell.text = ctx_.lang.Tr("キーを押す"); }
		else if (!cell.adder) {
			cell.text = KeyConfig::KeyName(keys[(size_t)s], ctx_.lang);
			cell.conflict = !OtherUsesOfPadKey(keys[(size_t)s], pad, s).empty();
		}
		row.cells.push_back(std::move(cell));
	}
	return row;
}

std::vector<ConfigView::Item> ConfigScene::DropdownRows() const {
	const std::string current = ctx_.config.ValueOf(*dropdown_->info);
	std::vector<ConfigView::Item> rows;
	for (ListItem& item : ListItems(*dropdown_->info)) {
		ConfigView::Item row;
		row.chosen = !item.typeIn && item.enabled && (item.value == current || (item.value == VideoEncoders::AutoName && VideoEncoders::IsAuto(current)));
		row.mark = row.chosen ? "check" : std::move(item.mark);
		row.label = std::move(item.label);
		row.note = std::move(item.note);
		row.enabled = item.enabled;
		row.caption = item.caption;
		rows.push_back(std::move(row));
	}
	return rows;
}

void ConfigScene::DescribeSetting(ConfigView::Model& model, const SettingInfo& info) const {
	const Localization& lang = ctx_.lang;
	auto shown = [&lang](const std::string& value) { return value.empty() ? lang.Tr("(空)") : value; };
	auto hint = [&](std::string keys, const char* text) { model.hints.push_back({ std::move(keys), lang.Tr(text) }); };
	model.detailTitle = LabelOf(info);
	model.detailName = NameOf(info);
	model.description = DescriptionOf(info);
	model.warning = SettingActions::Blocker(ctx_, info);
	model.facts = {
		{ lang.Tr("型"), lang.Tr(info.TypeName()) },
		{ lang.Tr("受け付ける値"), info.Accepts(lang) + (info.unit.empty() ? std::string() : " (" + lang.Tr(info.unit) + ")") },
		{ lang.Tr("今"), shown(ctx_.config.ValueOf(info)) },
		{ lang.Tr("既定"), shown(info.DefaultValue()) },
	};
	if (dropdown_) {
		hint("↑↓", TrKey("選ぶ"));
		hint("Enter", info.list == SettingList::SkinElements ? TrKey("出す・隠すを切り替え") : TrKey("決める"));
		hint("Esc", TrKey("閉じる"));
		return;
	}
	if (editing_) {
		hint("Enter", TrKey("決める"));
		hint("Esc", TrKey("取り消し"));
		if (info.type == SettingType::String && info.allowEmpty) { hint("", TrKey("(全部消して決めると、空にできます)")); }
		return;
	}
	hint("↑↓", TrKey("選ぶ"));
	switch (info.type) {
	case SettingType::Bool:
		hint("Enter", TrKey("切り替え"));
		break;
	case SettingType::Choice:
		hint("←→", TrKey("切り替え"));
		hint("Enter", TrKey("候補から選ぶ"));
		break;
	case SettingType::Int:
	case SettingType::Double:
		hint("←→", TrKey("変える"));
		hint("Shift", TrKey("×10"));
		if (info.type == SettingType::Double) { hint("Ctrl", TrKey("×0.1")); }
		hint("Enter", TrKey("直接入力"));
		break;
	case SettingType::String:
		if (info.list == SettingList::None) { hint("Enter", TrKey("入力")); }
		else {
			hint("Enter", TrKey("候補から選ぶ"));
			if (!ListOnly(info)) { hint(lang.Tr("欄をクリック"), TrKey("直接入力")); }
		}
		break;
	}
	hint("Delete", TrKey("既定値に戻す"));
	hint("Esc", TrKey("戻る"));
}

void ConfigScene::DescribePad(ConfigView::Model& model, DrumPad pad) const {
	const Localization& lang = ctx_.lang;
	const auto& keys = ctx_.keys.Keys(pad);
	const bool adder = keySlot_ >= (int)keys.size();
	const int key = adder ? 0 : keys[(size_t)keySlot_];
	const std::string label = lang.Tr(KeyConfig::PadLabel(pad));
	model.detailTitle = adder ? lang.Format("{0} に足す", label) : lang.Format("{0} の {1} 番目", label, keySlot_ + 1);
	model.detailName = KeyConfig::PadName(pad);
	model.description = lang.Tr(capture_ ? "割り当てるキーを押してください (Esc とコマンドを開くキーは割り当てられません)" : "太鼓の打面に割り当てるキー。演奏・選曲の操作に使います。");
	std::string defaults;
	for (const int k : KeyConfig::DefaultKeys(pad)) { defaults += (defaults.empty() ? "" : ", ") + KeyConfig::KeyName(k, lang); }
	model.facts = { { lang.Tr("今"), adder ? lang.Tr("(追加)") : KeyConfig::KeyName(key, lang) }, { lang.Tr("打面の既定"), defaults } };
	if (!adder) {
		if (const auto uses = OtherUsesOfPadKey(key, pad, keySlot_); !uses.empty()) {
			model.warning = lang.Format("{0} は {1} にも割り当てられています", KeyConfig::KeyName(key, lang), uses.front());
		}
	}
	auto hint = [&](std::string keysText, const char* text) { model.hints.push_back({ std::move(keysText), lang.Tr(text) }); };
	if (capture_) {
		hint(lang.Tr("Esc・クリック"), TrKey("取り消し"));
		return;
	}
	hint("↑↓←→", TrKey("選ぶ"));
	hint("Enter", adder ? TrKey("足す") : TrKey("割り当てる"));
	hint(lang.Tr("BackSpace・右クリック"), TrKey("外す"));
	hint("Delete", TrKey("打面を既定に戻す"));
	hint("Esc", TrKey("戻る"));
}

void ConfigScene::DescribeShortcut(ConfigView::Model& model, const ShortcutInfo& info) const {
	const Localization& lang = ctx_.lang;
	const ShortcutKey& key = ctx_.keys.Shortcut(info.id);
	model.detailTitle = lang.Tr(info.label);
	model.detailName = info.name;
	model.description = capture_ ? lang.Tr("割り当てるキーを押してください。Shift・Ctrl と組み合わせられます (Esc とコマンドを開くキーは割り当てられません)")
		: lang.Tr(info.description) + lang.Format("。設定画面と、文字の入力中は反応しません (/Shortcut {0} キー でも変えられます)", info.commandName);
	model.facts = { { lang.Tr("今"), KeyConfig::ShortcutText(key, lang) }, { lang.Tr("既定"), KeyConfig::ShortcutText(info.defaultKey, lang) } };
	if (const auto uses = OtherUsesOfShortcut(key, info.id); !uses.empty()) {
		model.warning = lang.Format("{0} は {1} にも割り当てられています", KeyConfig::ShortcutText(key, lang), uses.front());
	}
	auto hint = [&](std::string keys, const char* text) { model.hints.push_back({ std::move(keys), lang.Tr(text) }); };
	if (capture_) {
		hint(lang.Tr("Esc・クリック"), TrKey("取り消し"));
		return;
	}
	hint("↑↓", TrKey("選ぶ"));
	hint("Enter", TrKey("割り当てる"));
	hint("BackSpace", TrKey("外す"));
	hint("Delete", TrKey("既定値に戻す"));
	hint("Esc", TrKey("戻る"));
}

// ------------------------------------------------------------
// 描画
// ------------------------------------------------------------

double ConfigScene::Scale() const {
	const double w = gfx::ScreenWidth(), h = gfx::ScreenHeight();
	const double wanted = ctx_.config.ConfigGuiScale > 0 ? (std::max)(ctx_.config.ConfigGuiScale, 0.5) : h / 720;
	return (std::min)({ wanted, w / MinLayoutWidth, h / MinLayoutHeight });
}

void ConfigScene::Draw() {
	gfx::DrawBox(0, 0, gfx::ScreenWidth(), gfx::ScreenHeight(), kBack);
	if (!view_) { return; }
	DrawBackdrop();
	view_->SetScale(Scale());
	view_->Show(BuildModel());
	view_->Draw();
}

void ConfigScene::DrawBackdrop() {
	constexpr double kPageStep = 160; // ページ 1 つで動かす量
	const float scale = (float)Scale();
	const double w = gfx::ScreenWidth() / scale, h = gfx::ScreenHeight() / scale;
	// 目標のずれ: ページ (横)・一覧の送り (縦)・マウスの位置 (少し)。なめらかに寄せる
	const double targetX = pageIndex_ * kPageStep + (ctx_.mouse.X() / scale - w / 2) * 0.05;
	const double targetY = view_->ListOffset() + (ctx_.mouse.Y() / scale - h / 2) * 0.05;
	const double now = Clock::NowSec();
	const double before = std::exchange(backdropTime_, now);
	if (before < 0) {
		backdropX_.Jump(targetX);
		backdropY_.Jump(targetY);
	}
	for (auto [offset, target] : { std::pair(&backdropX_, targetX), std::pair(&backdropY_, targetY) }) {
		offset->Follow(target);
		offset->Step(std::clamp(now - before, 0.0, 0.1));
	}
	// 3 つの層 (奥ほどゆっくり動き、薄く小さい)。太鼓の面のような輪を、決まった並びで敷き詰める
	class Layer {
	public:
		double depth;
		float radius;
		int alpha;
		int count;
	};
	static constexpr Layer kLayers[] = { { 0.12, 46, 40, 14 }, { 0.3, 72, 55, 9 }, { 0.6, 110, 70, 6 } };
	const gfx::StateScope state;
	for (int l = 0; l < (int)std::size(kLayers); ++l) {
		const Layer& layer = kLayers[l];
		const double spanX = w + layer.radius * 4.0, spanY = h + layer.radius * 4.0;
		for (int i = 0; i < layer.count; ++i) {
			// (決まった並び: 黄金比で散らす)
			const double baseX = std::fmod((i + 1) * 0.618033988749 + l * 0.37, 1.0) * spanX;
			const double baseY = std::fmod((i + 1) * 0.381966011250 * 2.3 + l * 0.21, 1.0) * spanY;
			const float x = (float)(std::fmod(std::fmod(baseX - backdropX_.Value() * layer.depth, spanX) + spanX, spanX) - layer.radius * 2.0) * scale;
			const float y = (float)(std::fmod(std::fmod(baseY - backdropY_.Value() * layer.depth, spanY) + spanY, spanY) - layer.radius * 2.0) * scale;
			gfx::SetBlend(gfx::Blend::Alpha, layer.alpha);
			gfx::DrawCircle(x, y, layer.radius * scale, kCircle, true);
			gfx::SetBlend(gfx::Blend::Alpha, layer.alpha * 2);
			gfx::DrawCircle(x, y, layer.radius * 0.62f * scale, kRing, false, 3 * scale);
		}
	}
}

} // namespace tmg
