// 譜面エディター: トランスフォームで選んだ音符・小節線の値の欄 (プロパティ)・近くのものの一覧・書く行の差分
//
// プロパティ: 選んだものの値を並べる。変えた値には色を付ける。いくつか選んでいて値がばらばらなら「—」。
//   数を書けば、選んだものを全部その値にする。+0.5・-=0.5 (足す・引く)・*2・/2 (掛ける・割る)・1~2 (始めから終わりへ少しずつ)・"— + 1" (— はそれぞれの今の値) とも書ける。数式も書ける。
//   名前をドラッグしても変えられる。右クリックで、元に戻す・後ろの音符にも・選んだもの全部にそろえる・始めから終わりへ少しずつ
#include "EditorUi/ChartEditor.h"
#include "App/GameContext.h"
#include "EditorUi/ChartEditorUi.h"
#include "Editor/NoteEditing.h"
#include "Editor/NoteLocator.h"
#include "Util/Formula.h"
#include "Util/Text.h"

#if TMG_EDITOR
#include "EditorUi/ChartEditorDraw.h"

namespace tmg {

namespace {

using Group = NoteTransform::Group;

constexpr ColorA kChangedColor = Rgba(255, 210, 90);
constexpr ColorA kLockedColor = Rgba(140, 170, 220);
constexpr char kMixed[] = "\xE2\x80\x94"; // —

// 値の表 (左: 名前・右: 値)
bool BeginProperties(gui::Gui& ui, std::string_view id) {
	if (!ui.BeginTable(id, 2)) { return false; }
	ui.TableColumn("##name", gui::ColumnStretch, 1.1f);
	ui.TableColumn("##value", gui::ColumnStretch, 1.0f);
	return true;
}

// 欄に書いた文: そのまま (Same)・足す・掛ける・始めから終わりへ
class TypedValue {
public:
	enum class Kind { Same, Add, Multiply, Lerp, Each } kind = Kind::Same;
	double a = 0, b = 0;
	std::string each; // Each: 音符ごとの式 (kOwn のところに、その音符の今の値を入れる)

	static std::optional<TypedValue> Parse(const std::string& source, const Localization& lang) {
		std::string text = Text::Trim(Normalize(source));
		if (text.empty() || text == std::string(1, kOwn)) { return std::nullopt; }
		TypedValue typed;
		auto value = [&lang](const std::string& expression) { return Formula::Evaluate(Text::Trim(expression), lang); };
		if (text.find(kOwn) != std::string::npos) {
			if (text.find('~') != std::string::npos) { throw FormulaError(lang.Tr("「—」(それぞれの今の値) は、~ と一緒には使えません")); }
			typed.kind = Kind::Each;
			typed.each = text;
			typed.OwnValue(1, lang); // (読めるかを確かめる)
			return typed;
		}
		if (const size_t tilde = text.find('~'); tilde != std::string::npos) {
			typed.kind = Kind::Lerp;
			typed.a = value(text.substr(0, tilde));
			typed.b = value(text.substr(tilde + 1));
			return typed;
		}
		const char head = text.front();
		const bool assign = text.size() > 1 && text[1] == '=';
		if (head == '+' || (head == '-' && assign)) {
			typed.kind = Kind::Add;
			typed.a = value(text.substr(assign ? 2 : 1)) * (head == '-' ? -1 : 1);
			return typed;
		}
		if (head == '*' || head == '/') {
			typed.kind = Kind::Multiply;
			typed.a = value(text.substr(assign ? 2 : 1));
			if (head == '/') { typed.a = typed.a != 0 ? 1 / typed.a : 1; }
			return typed;
		}
		typed.a = value(text);
		return typed;
	}
	// Each: 今の値が own の音符の値
	double OwnValue(double own, const Localization& lang) const {
		const std::string number = "(" + std::format("{:.10f}", own) + ")";
		std::string expression;
		for (char c : each) {
			if (c == kOwn) { expression += number; }
			else { expression += c; }
		}
		return Formula::Evaluate(expression, lang);
	}

private:
	static constexpr char kOwn = '\x01';
	// 全角の記号・数字を半角に、「—」(値がばらばらのときに欄に出る印。日本語入力で打つ「ー」なども) を kOwn に
	static std::string Normalize(const std::string& source) {
		std::string text;
		for (size_t i = 0; i < source.size();) {
			const auto c = (unsigned char)source[i];
			const size_t length = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
			if (length != 3 || i + 3 > source.size()) {
				text += source.substr(i, length);
				i += length;
				continue;
			}
			const unsigned code = ((c & 0x0Fu) << 12) | (((unsigned char)source[i + 1] & 0x3Fu) << 6) | ((unsigned char)source[i + 2] & 0x3Fu);
			if (code == 0x2013 || code == 0x2014 || code == 0x2015 || code == 0x2500 || code == 0x30FC || code == 0xFF70) { text += kOwn; }
			else if (code >= 0xFF01 && code <= 0xFF5E) { text += (char)(code - 0xFEE0); }
			else if (code == 0x3000) { text += ' '; }
			else { text += source.substr(i, 3); }
			i += 3;
		}
		return text;
	}
};

// グラフに出す値
class GradField {
public:
	const char* label; // 訳す文
	Group group;
	double (*get)(const NoteTransform&);
};
constexpr GradField kGradFields[] = {
	{ TrKey("スクロール (実部)"), Group::Scroll, [](const NoteTransform& v) { return v.scrollX; } },
	{ TrKey("スクロール (虚部)"), Group::Scroll, [](const NoteTransform& v) { return -v.scrollY; } },
	{ TrKey("判定の位置 X"), Group::Hit, [](const NoteTransform& v) { return v.hitX; } },
	{ TrKey("判定の位置 Y"), Group::Hit, [](const NoteTransform& v) { return v.hitY; } },
	{ TrKey("判定のずれ"), Group::Delay, [](const NoteTransform& v) { return v.delaySec; } },
	{ TrKey("大きさ"), Group::Size, [](const NoteTransform& v) { return v.size; } },
	{ TrKey("角度"), Group::Angle, [](const NoteTransform& v) { return v.angle; } },
	{ TrKey("小節線の太さ"), Group::Barline, [](const NoteTransform& v) { return v.barlineW; } },
	{ TrKey("小節線の長さ"), Group::Barline, [](const NoteTransform& v) { return v.barlineH; } },
	{ TrKey("色 (赤)"), Group::Color, [](const NoteTransform& v) { return v.colorR; } },
	{ TrKey("色 (緑)"), Group::Color, [](const NoteTransform& v) { return v.colorG; } },
	{ TrKey("色 (青)"), Group::Color, [](const NoteTransform& v) { return v.colorB; } },
	{ TrKey("不透明度"), Group::Alpha, [](const NoteTransform& v) { return v.alpha; } },
};

} // namespace

// 欄の見せ方
class ChartEditor::PropertyStyle {
public:
	double step = 1;        // 名前をドラッグしたときの刻み
	int digits = 4;         // 出す小数の桁
	double low = -1e18, high = 1e18;
	bool enabled = true;
	bool timeBased = false; // 同じ値にするとき、時刻をそろえる
	std::string tip;
};

int ChartEditor::GradFieldCount() { return (int)std::size(kGradFields); }
const char* ChartEditor::GradFieldLabel(int index) { return kGradFields[(size_t)std::clamp(index, 0, GradFieldCount() - 1)].label; }
double ChartEditor::GradFieldValue(int index, const NoteTransform& value) { return kGradFields[(size_t)std::clamp(index, 0, GradFieldCount() - 1)].get(value); }
// グラフに出す値: 選んだものが動いていなければ、動いている最初のもの
int ChartEditor::ShownGradField(const GradationEdit& grad) const {
	const int chosen = std::clamp(transform_.gradField, 0, GradFieldCount() - 1);
	auto moves = [&](int index) {
		return std::any_of(grad.keys.begin(), grad.keys.end(), [&](const NoteTransform& key) { return GradFieldValue(index, key) != GradFieldValue(index, grad.keys.front()); });
	};
	if (moves(chosen)) { return chosen; }
	for (int i = 0; i < GradFieldCount(); ++i) {
		if (moves(i)) { return i; }
	}
	return chosen;
}

// ------------------------------------------------------------
// 欄 1 行
// ------------------------------------------------------------

bool ChartEditor::GroupChanged(Group group) {
	if (const GradationEdit* grad = ActiveGradation(); grad != nullptr && TransformWriter::Gradable(group)) {
		if (!grad->fromChart || grad->keys.size() != grad->loadedKeys.size()) { return grad->Moving(group); }
		for (size_t k = 0; k < grad->keys.size(); ++k) {
			if (!grad->keys[k].Same(group, grad->loadedKeys[k])) { return true; }
		}
		return false;
	}
	for (const TransformEntry* entry : PickedEntries()) {
		if (entry->Edited(group)) { return true; }
	}
	return false;
}

bool ChartEditor::FieldChanged(Group group, const TransformField& field) {
	if (!GroupChanged(group)) { return false; }
	auto differs = [&](const NoteTransform& a, const NoteTransform& b, const TransformEntry* entry) {
		const std::optional<double> x = field.Get(a, entry), y = field.Get(b, entry);
		return x.has_value() != y.has_value() || (x && std::abs(*x - *y) > 1e-9);
	};
	if (const GradationEdit* grad = ActiveGradation(); grad != nullptr && TransformWriter::Gradable(group)) {
		const bool same = grad->fromChart && grad->keys.size() == grad->loadedKeys.size();
		for (size_t k = 0; k < grad->keys.size(); ++k) {
			if (differs(grad->keys[k], same ? grad->loadedKeys[k] : grad->keys.front(), PrimaryEntry())) { return true; }
		}
		return false;
	}
	for (const TransformEntry* entry : PickedEntries()) {
		if (differs(entry->shown, entry->desired, entry)) { return true; }
	}
	return false;
}

bool ChartEditor::GroupLocked(Group group) {
	const TransformEntry* primary = PrimaryEntry();
	return primary != nullptr && primary->locked[(size_t)group] && (ActiveGradation() == nullptr || !TransformWriter::Gradable(group));
}

bool ChartEditor::ModeCombo(std::string_view label, GradationEase& ease) {
	int mode = (int)ease.mode;
	if (!ui_->Combo(label, &mode, GradationSetting::ModeNames)) { return false; }
	ease.mode = (EaseMode)mode;
	return true;
}

bool ChartEditor::CurveCombo(std::string_view label, GradationEase& ease) {
	if (!ui_->BeginCombo(label, ease.CurveName())) { return false; }
	const std::string before = ease.CurveName();
	bool changed = false;
	const int count = (int)std::size(GradationSetting::CurveNames) + (int)ctx_.session.chart.Curves.size();
	for (int i = 0; i < count; ++i) {
		const GradationEase choice = EaseAt((int)ease.mode, i);
		if (choice.custom && i == (int)std::size(GradationSetting::CurveNames)) { ui_->Separator(); }
		if (ui_->Selectable(choice.CurveName(), choice.CurveName() == before)) {
			ease = choice;
			changed = true;
		}
	}
	if (ctx_.session.chart.IsTmg()) {
		ui_->Separator();
		if (ui_->Selectable(EditorUi::Label(ctx_.lang.Tr("曲線を描く..."), "drawCurve"))) { OpenCurveWindow(ease.custom ? ease.custom->Name() : std::string()); }
	}
	ui_->EndCombo();
	return changed;
}

GradationEase ChartEditor::EaseAt(int mode, int curve) const {
	constexpr int kBuiltin = (int)std::size(GradationSetting::CurveNames);
	const auto& custom = ctx_.session.chart.Curves;
	GradationEase ease;
	ease.mode = (EaseMode)std::clamp(mode, 0, (int)std::size(GradationSetting::ModeNames) - 1);
	if (curve >= kBuiltin && curve - kBuiltin < (int)custom.size()) { ease.custom = custom[(size_t)(curve - kBuiltin)]; }
	else { ease.curve = (EaseCurve)std::clamp(curve, 0, kBuiltin - 1); }
	return ease;
}

void ChartEditor::PropertyMenu(const std::string& label, const char* id, Group group, const TransformField* field) {
	if (!ui_->BeginPopup(id)) { return; }
	TransformState& t = transform_;
	const Localization& lang = ctx_.lang;
	GradationEdit* grad = TransformWriter::Gradable(group) ? ActiveGradation() : nullptr;
	ui_->TextDisabled(label);
	ui_->Separator();
	if (ui_->MenuItem(EditorUi::Label(lang.Tr("元の値に戻す"), "propReset"), "", false, GroupChanged(group))) {
		if (grad != nullptr) {
			for (size_t k = 0; k < grad->keys.size(); ++k) {
				if (grad->fromChart && grad->keys.size() == grad->loadedKeys.size()) { grad->keys[k].Copy(group, grad->loadedKeys[k]); }
				else if (const TransformEntry* primary = PrimaryEntry()) { grad->keys[k].Copy(group, primary->shown); }
			}
		}
		else {
			for (TransformEntry* entry : PickedEntries()) { entry->Revert(group); }
		}
		TouchTransform();
	}
	if (NoteTransform::Persistent(group)) {
		if (ui_->MenuItem(EditorUi::Label(lang.Tr("後ろの音符にも"), "propCarry"), "", TransformCarries(group))) {
			t.draft.carryFlip[(size_t)group] = !t.draft.carryFlip[(size_t)group];
			TouchTransform();
		}
		ui_->ItemTooltip(lang.Tr("入れると、変えた値を後ろの音符にも続ける (元の値に戻す命令を書かない)"));
	}
	const bool many = grad != nullptr || t.picks.size() > 1;
	if (ui_->MenuItem(EditorUi::Label(grad != nullptr ? lang.Tr("全部のキーにそろえる") : lang.Tr("選んだもの全部にそろえる"), "propAlign"), "", false, many)) {
		if (grad != nullptr) {
			const NoteTransform from = grad->keys[(size_t)std::clamp(t.editKey, 0, (int)grad->keys.size() - 1)];
			for (NoteTransform& key : grad->keys) { key.Copy(group, from); }
		}
		else if (const TransformEntry* primary = PrimaryEntry()) {
			const NoteTransform from = primary->desired;
			for (TransformEntry* entry : PickedEntries()) {
				entry->desired.Copy(group, from);
				entry->pinned[(size_t)group] = true;
			}
		}
		TouchTransform();
	}
	if (field != nullptr && grad == nullptr) {
		if (ui_->MenuItem(EditorUi::Label(lang.Tr("始めから終わりへ少しずつ..."), "propLerp"), "", false, t.picks.size() > 1)) {
			const std::vector<TransformEntry*> picked = PickedEntries();
			t.lerpField = *field;
			t.lerpLabel = label;
			t.lerpFrom = field->Get(picked.front()->desired, picked.front()).value_or(0);
			// (終わりの値は、選んだものの次での値)
			const std::optional<TransformEntry> after = TransformAfter(picked);
			const TransformEntry& end = after ? *after : *picked.back();
			t.lerpTo = field->Get(end.desired, &end).value_or(0);
			t.lerpOpen = true;
		}
	}
	ui_->EndPopup();
}

void ChartEditor::PropertyLabel(const std::string& label, const char* id, Group group, const TransformField* field, double step) {
	TransformState& t = transform_;
	const bool changed = field != nullptr ? FieldChanged(group, *field) : GroupChanged(group), locked = GroupLocked(group);
	const Vec2 at = ui_->CursorPos();
	const std::string button = std::string("##label") + id;
	ui_->InvisibleButton(button, Vec2((std::max)(ui_->Avail().x, 1.0f), ui_->FrameHeight()), gui::ButtonLeft | gui::ButtonRight);
	const std::string popup = std::string("##menu") + id;
	if (field != nullptr && !locked) {
		// 名前をドラッグ: 値を変える (Shift で細かく)
		if (ui_->IsItemHovered()) { ui_->SetCursor(gui::Cursor::ResizeEW); }
		if (ui_->IsItemActivated() && ui_->IsMouseClicked(gui::MouseLeft)) {
			t.fieldStart = t.draft;
			t.fieldDragValue = 0;
		}
		if (ui_->IsItemActive() && ui_->IsMouseDragging(gui::MouseLeft, 3)) {
			t.fieldDragValue += ui_->Io().mouseDelta.x * step * 0.1 * (ui_->Io().shift ? 0.1 : 1);
			// (動かし始めたときの値から変える)
			t.draft.RestoreValues(t.fieldStart);
			const NoteTransform* edited = EditedTransform(group);
			if (edited != nullptr) {
				const double start = field->Get(*edited, PrimaryEntry()).value_or(0);
				const double unit = step * (ui_->Io().shift ? 0.01 : 0.1);
				ApplyTransformField(*field, std::round((start + t.fieldDragValue) / unit) * unit, t.settings.combine, t.fieldStart);
			}
		}
	}
	if (ui_->IsItemHovered() && ui_->IsMouseReleased(gui::MouseRight)) { ui_->OpenPopup(popup); }
	const bool carry = changed && NoteTransform::Persistent(group) && TransformCarries(group);
	ui_->Draw().Text(Vec2(at.x, at.y + ui_->Style().framePadding.y), locked ? kLockedColor : changed ? kChangedColor : EditorDraw::LabelColor, label + (carry ? " \xE2\x86\x92" : ""));
	if (locked) {
		ui_->ItemTooltip(group == Group::Bpm ? ctx_.lang.Tr("BPM が少しずつ変わる区間の中です (テキストの #TEMPOSTART で変えます)")
			: ctx_.lang.Tr("GRADATION で変わる値です (区間の始めの音符を選ぶと、キーの値を変えられます)"));
	}
	else if (changed) { ui_->ItemTooltip(ctx_.lang.Tr("変えた値 (右クリックで元に戻す・後ろの音符にも・そろえる)")); }
	PropertyMenu(label, popup.c_str(), group, field);
}

bool ChartEditor::PropertyNumber(const std::string& label, const char* id, Group group, const TransformField& field, const PropertyStyle& style) {
	TransformField grouped = field;
	grouped.group = group;
	ui_->TableNextRow();
	ui_->TableNextColumn();
	ui_->BeginDisabled(!style.enabled);
	PropertyLabel(label, id, group, style.enabled ? &grouped : nullptr, style.step);
	ui_->TableNextColumn();
	const bool changed = PropertyValue(id, group, grouped, style);
	ui_->EndDisabled();
	return changed;
}

bool ChartEditor::PropertyCheck(const std::string& label, const char* id, Group group, bool NoteTransform::* member, const std::string& tip) {
	ui_->TableNextRow();
	ui_->TableNextColumn();
	PropertyLabel(label, id, group, nullptr, 0);
	ui_->TableNextColumn();
	const NoteTransform* edited = EditedTransform(group);
	if (edited == nullptr) { return false; }
	bool value = edited->*member;
	bool mixed = false;
	for (const TransformEntry* entry : PickedEntries()) { mixed = mixed || entry->desired.*member != value; }
	const bool pressed = ui_->Checkbox(std::string("##") + id, &value, mixed);
	ui_->ItemTooltip(tip);
	if (!pressed) { return false; }
	for (TransformEntry* entry : PickedEntries()) { entry->desired.*member = value; }
	TouchTransform();
	return true;
}

// ------------------------------------------------------------
// プロパティのパネル
// ------------------------------------------------------------

void ChartEditor::DrawPropertiesPanel() {
	if (!ui_->Begin(EditorUi::PanelWindowName(ctx_.lang, Panel::Properties), &panelOpen_[(size_t)Panel::Properties])) {
		ui_->End();
		return;
	}
	TransformState& t = transform_;
	const Localization& lang = ctx_.lang;
	const ChartData& cd = ctx_.session.chart;
	if (ui_->IsWindowFocused()) { t.focusedNow = true; }
	// スクロールの位置: 譜面を読み直している間 (値を出せない・選んだ音符を探し直している) は、中身が短くなって頭に戻されるので、
	// その前の位置を覚えておき、値を出せるようになったら戻す
	PropertiesScroll& scroll = propertiesScroll_;
	const bool loaded = ctx_.scene.Is(SceneId::Playing) && !cd.BarlineDatas.empty();
	const TransformEntry* primary = loaded ? PrimaryEntry() : nullptr;
	if (primary == nullptr && (!loaded || !t.picks.empty())) { scroll.hold = true; }
	else if (primary != nullptr) {
		if (scroll.hold || scroll.test >= 0) { ui_->SetScrollY(scroll.test >= 0 ? scroll.test : scroll.y); }
		scroll.hold = false;
		scroll.test = -1;
		scroll.y = ui_->ScrollY();
	}
	if (!loaded) {
		ui_->TextDisabled(lang.Tr("譜面を読み込んでいません"));
		ui_->End();
		return;
	}
	if (primary == nullptr) {
		ui_->TextWrapped(lang.Tr("トランスフォームの画面で、音符か小節線を選ぶと、値が出ます。数を書けば、選んだものを全部その値にします。+0.5 (足す)・*2 (掛ける)・1~2 (始めから終わりへ少しずつ)・— + 1 (— はそれぞれの今の値) とも書けます。名前をドラッグしても変えられます。右クリックで、元に戻す・後ろの音符にも・そろえる"));
		ui_->End();
		return;
	}
	const bool tmg = cd.IsTmg();
	// 選んでいるもの
	const std::string name = lang.Format("小節 {0} の {1} 文字目", primary->key.barline, primary->key.slot + 1);
	ui_->TextWrapped(t.picks.size() > 1 ? lang.Format("{0} 個を選んでいます (値は {1})", (int)t.picks.size(), name) : name);
	ChartSourceMap::Slot slot;
	if (Document* doc = ChartDocument(); doc != nullptr && TransformUsable() && BaseLocator().Position(primary->key.barline, primary->key.slot, slot)) {
		if (ui_->SmallButton(EditorUi::Label(lang.Format("テキストの {0} 行目へ", ChartLineLabel(loaded_->source, slot.line)), "jumpTransform"))) { JumpToChartLine(loaded_->source, slot.line); }
	}
	if (GradationEdit* grad = ActiveGradation()) {
		// 動かすキー
		ui_->AlignText();
		ui_->Text(lang.Tr("動かすキー"));
		const int count = (int)grad->keys.size();
		for (int k = 0; k < count; ++k) {
			const std::string label = (k == 0 ? lang.Tr("始め") : k == count - 1 ? lang.Tr("終わり") : std::to_string(k + 1)) + "###key" + std::to_string(k);
			ui_->SameLineIfFits(ui_->TextSize(label, true).x + 12, 4);
			if (ui_->ToggleButton(label, k == t.editKey, true)) { t.editKey = k; }
			if (ui_->IsItemHovered() && ui_->IsMouseDoubleClicked(gui::MouseLeft)) { ScrubTo(grad->KeyTime((size_t)k) - cd.BlankTime); }
			ui_->ItemTooltip(lang.Format("{0} 秒。ダブルクリックで、その時刻へ送る", EditorUi::Seconds(grad->KeyTime((size_t)k) - cd.BlankTime)));
		}
	}
	ui_->BeginDisabled(!TransformUsable());
	const double timeUnit = TransformTimeUnit(primary->bpm);
	PropertyStyle style;
	DrawLerpProperties();

	// ---- 動き ----
	if (tmg && ui_->CollapsingHeader(EditorUi::Label(lang.Tr("判定の位置"), "hitHeader"), true) && BeginProperties(*ui_, "##hit")) {
		style = PropertyStyle();
		style.step = t.settings.positionSnap > 0 ? t.settings.positionSnap : 1;
		style.tip = lang.Tr("判定枠からの位置 (px。#JUDGEDELAY の Pos)");
		PropertyNumber(lang.Tr("X"), "hitX", Group::Hit, TransformField::Of(&NoteTransform::hitX), style);
		PropertyNumber(lang.Tr("Y"), "hitY", Group::Hit, TransformField::Of(&NoteTransform::hitY), style);
		style.step = timeUnit > 0 ? timeUnit : 0.1;
		style.digits = 6;
		const NoteTransform* edited = EditedTransform(Group::Delay);
		style.tip = lang.Tr("見た目の上で、判定の位置に着く時刻をずらす (秒。正なら遅れる。#JUDGEDELAY の Sec)。タイムラインの帯でも変えられる");
		if (t.settings.timeByMeasure && timeUnit > 0 && edited != nullptr) { style.tip += "\n" + lang.Format("今は 1 小節の {0} / {1}", EditorUi::Short(edited->delaySec / timeUnit), t.settings.timeDivision); }
		PropertyNumber(lang.Tr("判定のずれ (秒)"), "delay", Group::Delay, TransformField::Of(&NoteTransform::delaySec), style);
		ui_->EndTable();
	}
	if (ui_->CollapsingHeader(EditorUi::Label(lang.Tr("スクロール"), "scrollHeader"), true)) { DrawScrollProperties(); }
	DrawLookProperties(*primary);
	if (ui_->CollapsingHeader(EditorUi::Label(lang.Tr("見える区間 (判定の何秒前)"), "spanHeader"), true)) { DrawSpanProperties(); }
	if (tmg && !primary->OnlyBarline() && ui_->CollapsingHeader(EditorUi::Label(lang.Tr("判定"), "judgeHeader"), true) && BeginProperties(*ui_, "##judge")) {
		PropertyCheck(lang.Tr("ダミー (判定しない)"), "dummy", Group::Dummy, &NoteTransform::dummy, lang.Tr("判定しない・不可にならない・オートも叩かない音符にする (#DUMMYSTART 〜 #DUMMYEND)"));
		ui_->EndTable();
	}
	DrawJposProperties(*primary);
	DrawTempoProperties(*primary);
	DrawExtraProperties(*primary);
	if (tmg) { DrawGradationProperties(); }
	ui_->EndDisabled();
	DrawLerpPopup();
	ui_->End();
}

void ChartEditor::DrawScrollProperties() {
	TransformState& t = transform_;
	TransformSettings& s = t.settings;
	const Localization& lang = ctx_.lang;
	const bool tmg = ctx_.session.chart.IsTmg();
	if (ctx_.session.chart.ScrollType == SCROLLType::BMScroll) {
		EditorDraw::Note(*ui_, lang.Tr("(#BMSCROLL の譜面は、スクロールが効きません)"));
		return;
	}
	if (tmg) {
		// 同じ値を両方の形で出し、書く形だけを選ぶ
		ui_->AlignText();
		ui_->Text(lang.Tr("書く形"));
		ui_->SameLine();
		if (ui_->RadioButton(EditorUi::Label(lang.Tr("複素数"), "propComplex"), !s.polar)) { s.polar = false; }
		ui_->ItemTooltip(lang.Tr("#SCROLL(実部, 虚部) の形で書く (刻みも実部・虚部)"));
		ui_->SameLine();
		if (ui_->RadioButton(EditorUi::Label(lang.Tr("極座標"), "propPolar"), s.polar)) { s.polar = true; }
		ui_->ItemTooltip(lang.Tr("#SCROLL(半径, 分割数, 角度) の形で書く (刻みも半径・角度)"));
	}
	if (!BeginProperties(*ui_, "##scroll")) { return; }
	PropertyStyle style;
	// この時刻の位置で決める
	const TransformEntry* primary = PrimaryEntry();
	const NoteTransform* edited = EditedTransform(Group::Scroll);
	style.step = s.positionSnap > 0 ? s.positionSnap : 1;
	style.enabled = primary != nullptr && edited != nullptr && std::abs(TransformTravel(*primary, *edited)) >= MinScrollTravel;
	style.tip = lang.Tr("今の時刻に、判定枠からどこにいるか (px)。書くと、その位置に来るスクロールになる (判定の時刻に近いと決められないので、時刻を送る)");
	PropertyNumber(lang.Tr("この時刻の位置 X"), "positionX", Group::Scroll, PositionField(false), style);
	PropertyNumber(lang.Tr("この時刻の位置 Y"), "positionY", Group::Scroll, PositionField(true), style);
	style = PropertyStyle();
	style.step = s.scrollSnap > 0 ? s.scrollSnap : 0.1;
	style.digits = 6;
	PropertyNumber(lang.Tr("実部"), "scrollX", Group::Scroll, TransformField::Of(&NoteTransform::scrollX), style);
	style.tip = lang.Tr("上が正 (譜面の書き方と同じ)");
	PropertyNumber(lang.Tr("虚部"), "scrollY", Group::Scroll, TransformField::Make([](const NoteTransform& v) -> std::optional<double> { return -v.scrollY + 0.0; }, [](NoteTransform& v, double value) { v.scrollY = -value; }), style);
	style.step = s.radiusSnap > 0 ? s.radiusSnap : 0.1;
	style.tip = lang.Tr("速さ (向きはそのまま)");
	PropertyNumber(lang.Tr("半径 (速さ)"), "radius", Group::Scroll, TransformField::ScrollRadius(), style);
	style.step = s.angleSnap > 0 ? s.angleSnap : 1;
	style.tip = lang.Tr("右から来るのが 0 度。反時計回りが正 (速さはそのまま)");
	PropertyNumber(lang.Tr("向き (度)"), "degrees", Group::Scroll, TransformField::ScrollDirection(360), style);
	if (tmg && s.polar) {
		style.step = 1;
		style.tip = lang.Tr("1 回転を分割数で割った角度 (譜面に書く数)");
		PropertyNumber(lang.Tr("角度 (1 / 分割数)"), "theta", Group::Scroll, TransformField::ScrollDirection(s.polarDiv), style);
		ui_->TableNextRow();
		ui_->TableNextColumn();
		ui_->AlignText();
		ui_->Text(lang.Tr("分割数"));
		ui_->TableNextColumn();
		ui_->NextItemWidth(-FLT_MIN);
		if (ui_->InputDouble("##polarDiv", &s.polarDiv, 0, 0, "{:.6g}")) { s.polarDiv = (std::max)(s.polarDiv, 1.0); }
	}
	ui_->EndTable();
}

void ChartEditor::DrawLookProperties(const TransformEntry& primary) {
	TransformState& t = transform_;
	const Localization& lang = ctx_.lang;
	const bool tmg = ctx_.session.chart.IsTmg();
	const bool bar = primary.barline || primary.head;
	// 小節線: 出す・太さ・長さ (小節線だけのものは、大きさ・角度・色もここに)
	const bool only = primary.OnlyBarline();
	auto look = [&] {
		PropertyStyle style;
		style.step = t.settings.sizeSnap > 0 ? t.settings.sizeSnap : 0.1;
		style.digits = 6;
		PropertyNumber(lang.Tr("大きさ"), "size", Group::Size, TransformField::Of(&NoteTransform::size), style);
		style.step = t.settings.angleSnap > 0 ? t.settings.angleSnap : 5;
		style.tip = lang.Tr("時計回りが正 (度)");
		PropertyNumber(lang.Tr("角度 (度)"), "angle", Group::Angle, TransformField::Of(&NoteTransform::angle), style);
		// 色と不透明度を 1 つの欄に
		ui_->TableNextRow();
		ui_->TableNextColumn();
		PropertyLabel(lang.Tr("色・不透明度"), "color", GroupChanged(Group::Alpha) ? Group::Alpha : Group::Color, nullptr, 0);
		ui_->EndTable(); // (色の欄は、幅をいっぱいに使う)
		ui_->NextItemWidth(-FLT_MIN);
		const NoteTransform* edited = EditedTransform(Group::Color);
		if (edited == nullptr) { return; }
		const bool locked = GroupLocked(Group::Color) || GroupLocked(Group::Alpha);
		float color[4] = { (float)(edited->colorR / 255), (float)(edited->colorG / 255), (float)(edited->colorB / 255), (float)(edited->alpha / 255) };
		const double before[] = { edited->colorR, edited->colorG, edited->colorB, edited->alpha };
		ui_->BeginDisabled(locked);
		if (ui_->ColorEdit("##colorEdit", color)) {
			constexpr double NoteTransform::* fields[] = { &NoteTransform::colorR, &NoteTransform::colorG, &NoteTransform::colorB, &NoteTransform::alpha };
			const TransformDraft start = t.draft;
			for (int i = 0; i < 4; ++i) {
				const double value = std::clamp(std::round(color[i] * 255.0), 0.0, i == 3 ? 255.0 : 511.0);
				if (value != before[i]) { ApplyTransformField(TransformField::Of(fields[i]), value, t.settings.combine == TransformCombine::Lerp ? TransformCombine::Same : t.settings.combine, start); }
			}
		}
		ui_->EndDisabled();
		ui_->ItemTooltip(lang.Tr("255 で元の色。小さいとその色を引き、大きいとその色を足す (511 まで)。四角を押すと、色を選ぶ窓が出る"));
	};
	auto barline = [&] {
		PropertyCheck(lang.Tr("小節線を出す"), "barlineShown", Group::BarlineShow, &NoteTransform::barlineShown, lang.Tr("#BARLINEON・#BARLINEOFF"));
		if (!tmg) { return; }
		PropertyStyle style;
		style.low = 0;
		PropertyNumber(lang.Tr("太さ (px)"), "barlineW", Group::Barline, TransformField::Of(&NoteTransform::barlineW), style);
		style.step = 10;
		PropertyNumber(lang.Tr("長さ (px)"), "barlineH", Group::Barline, TransformField::Of(&NoteTransform::barlineH), style);
	};
	if (bar && ui_->CollapsingHeader(EditorUi::Label(lang.Tr("小節線"), "barHeader"), true) && BeginProperties(*ui_, "##bar")) {
		barline();
		if (tmg && only) { look(); }
		else { ui_->EndTable(); }
	}
	if (tmg && !only && ui_->CollapsingHeader(EditorUi::Label(lang.Tr("見た目"), "lookHeader"), true) && BeginProperties(*ui_, "##look")) { look(); }
	if (!tmg && !bar) { EditorDraw::Note(*ui_, lang.Tr("(.tja には、判定の位置・大きさ・角度・色を書けません)")); }
}

TransformField ChartEditor::SpanField(std::optional<double> VisibleSpan::* member) {
	const bool tmg = ctx_.session.chart.IsTmg();
	// (いくつもの音符に同じ秒数を書くなら SUDDEN の方が短い。時刻をそろえるなら NOTESPAWN の方が短い)
	const bool many = transform_.picks.size() > 1 && !transform_.settings.spanByTime;
	TransformField field;
	field.group = Group::Sudden;
	field.get = [member](const NoteTransform& v) { return VisibleSpan::Of(v).*member; };
	field.set = [member, tmg, many](NoteTransform& v, double value) {
		VisibleSpan span = VisibleSpan::Of(v);
		span.*member = value;
		span.Write(v, tmg, many || v.suddenSpawn > 0);
	};
	return field;
}

void ChartEditor::SetSpan(std::optional<double> VisibleSpan::* member, std::optional<double> value) {
	const bool tmg = ctx_.session.chart.IsTmg();
	const TransformField field = SpanField(member);
	for (TransformEntry* entry : PickedEntries()) {
		if (value) {
			if (!field.Get(entry->desired, entry)) { field.Set(entry->desired, *value, entry); }
			continue;
		}
		VisibleSpan span = VisibleSpan::Of(entry->desired);
		span.*member = std::nullopt;
		span.Write(entry->desired, tmg, entry->desired.suddenSpawn > 0);
	}
	TouchTransform();
}

bool ChartEditor::DrawUnknownToDaijiro(const char* command) {
	if (!ctx_.session.chart.Daijiro()) { return false; }
	ui_->TextWrapped(ctx_.lang.Format("太鼓さん大次郎の環境では使えません ({0} の数字が、音符として読まれます)", command));
	return true;
}

void ChartEditor::DrawSpanProperties() {
	TransformState& t = transform_;
	const Localization& lang = ctx_.lang;
	const bool tmg = ctx_.session.chart.IsTmg();
	const TransformEntry* primary = PrimaryEntry();
	if (DrawUnknownToDaijiro("#SUDDEN") || primary == nullptr || !BeginProperties(*ui_, "##span")) { return; }
	const VisibleSpan span = VisibleSpan::Of(primary->desired);
	auto row = [&](const std::string& label, const char* id, std::optional<double> VisibleSpan::* member, double initial, bool enabled, const std::string& tip) {
		// (まとまりは SUDDEN と NOTESPAWN のどちらかが変わっていれば色を付ける)
		const Group group = GroupChanged(Group::Spawn) ? Group::Spawn : Group::Sudden;
		ui_->TableNextRow();
		ui_->TableNextColumn();
		ui_->BeginDisabled(!enabled);
		bool on = (span.*member).has_value();
		if (ui_->Checkbox(std::string("##on") + id, &on)) { SetSpan(member, on ? std::optional<double>(initial) : std::nullopt); }
		ui_->SameLine();
		const TransformField field = SpanField(member);
		PropertyLabel(label, id, group, on ? &field : nullptr, TransformTimeUnit(primary->bpm) > 0 ? TransformTimeUnit(primary->bpm) : 0.1);
		ui_->TableNextColumn();
		if (on) {
			PropertyStyle style;
			style.digits = 6;
			style.timeBased = t.settings.spanByTime;
			style.tip = tip;
			PropertyValue(id, group, field, style);
		}
		ui_->EndDisabled();
	};
	row(lang.Tr("出る"), "appear", &VisibleSpan::appear, 1, true, lang.Tr("判定の何秒前に出るか (入れなければ、初めから出ている)"));
	row(lang.Tr("動き出す"), "motion", &VisibleSpan::move, 0.5, true, lang.Tr("判定の何秒前に動き出すか (それまでは、動き出す位置で止まっている。入れなければ止まらない)"));
	row(lang.Tr("消える"), "vanish", &VisibleSpan::vanish, 0.5, tmg, lang.Tr("判定の何秒前に消えるか (負なら判定の後。入れなければ消えない)"));
	ui_->EndTable();
	if (t.picks.size() > 1) {
		ui_->Checkbox(EditorUi::Label(lang.Tr("時刻でそろえる"), "spanByTime"), &t.settings.spanByTime);
		ui_->ItemTooltip(lang.Tr("入れると、選んだ音符を同じ時刻に出す・消す。入れなければ、それぞれの判定から同じ秒数にする"));
	}
	// 書く命令
	std::string command;
	const NoteTransform& v = primary->desired;
	if (v.suddenSpawn > 0 || v.suddenMotion > 0) { command = "#SUDDEN"; }
	if (v.spawn) { command += (command.empty() ? "" : " + ") + std::string("#NOTESPAWN(Spawn)"); }
	if (v.vanish) { command += (command.empty() ? "" : " + ") + std::string("#NOTESPAWN(Vanish)"); }
	if (!command.empty()) { EditorDraw::Note(*ui_, lang.Format("(書く命令: {0})", command)); }
}

// 数の欄 (名前は別に置いたもの)
bool ChartEditor::PropertyValue(const char* id, Group group, const TransformField& field, const PropertyStyle& style) {
	TransformState& t = transform_;
	const Localization& lang = ctx_.lang;
	ui_->NextItemWidth(-FLT_MIN);
	const NoteTransform* edited = EditedTransform(group);
	if (edited == nullptr) { return false; }
	const std::optional<double> value = field.Get(*edited, PrimaryEntry());
	const GradationEdit* grad = TransformWriter::Gradable(group) ? ActiveGradation() : nullptr;
	bool mixed = false;
	if (grad == nullptr) {
		for (const TransformEntry* entry : PickedEntries()) {
			const std::optional<double> other = field.Get(entry->desired, entry);
			mixed = mixed || other.has_value() != value.has_value() || (other && std::abs(*other - *value) > 1e-9);
		}
	}
	const bool editing = t.fieldId == id;
	std::string shown = editing ? t.fieldText : mixed ? kMixed : value ? NumberParse::ToTrimmed(*value, style.digits) : std::string();
	ui_->BeginDisabled(GroupLocked(group));
	ui_->PushTextColor(FieldChanged(group, field) ? kChangedColor : EditorDraw::LabelColor);
	ui_->InputText(std::string("##") + id, &shown, gui::InputSelectAll);
	ui_->PopTextColor();
	ui_->EndDisabled();
	const bool deactivated = ui_->IsItemDeactivated(), edit = ui_->IsItemDeactivatedAfterEdit();
	if (ui_->IsItemActive()) {
		t.fieldId = id;
		t.fieldText = shown;
	}
	ui_->ItemTooltip(style.tip);
	if (!deactivated) { return false; }
	t.fieldId.clear();
	return edit && TypeValue(shown, group, field, style);
}

// 欄に書いた文のとおりに、選んだものの値を変える (変えたら true)
bool ChartEditor::TypeValue(const std::string& text, Group group, const TransformField& field, const PropertyStyle& style) {
	// (「—」を使う式は、音符ごとの値で計算する。値によっては計算できない (0 で割るなど) ので、ここで受ける:
	//  受けないと、例外がエディターの外まで抜けて、ゲームごと落ちる)
	try { return ApplyTypedValue(text, group, field, style); }
	catch (const std::exception& error) {
		SetStatus(error.what(), true);
		return false;
	}
}

bool ChartEditor::ApplyTypedValue(const std::string& text, Group group, const TransformField& field, const PropertyStyle& style) {
	TransformState& t = transform_;
	const Localization& lang = ctx_.lang;
	const NoteTransform* edited = EditedTransform(group);
	if (edited == nullptr) { return false; }
	const std::optional<double> value = field.Get(*edited, PrimaryEntry());
	const GradationEdit* grad = TransformWriter::Gradable(group) ? ActiveGradation() : nullptr;
	const std::optional<TypedValue> typed = TypedValue::Parse(text, lang);
	if (!typed) { return false; }
	auto clamp = [&](double v) { return std::clamp(v, style.low, style.high); };
	if (GradationEdit* target = grad != nullptr ? ActiveGradation() : nullptr; target != nullptr && typed->kind == TypedValue::Kind::Lerp) {
		// (GRADATION: 始めのキーから終わりのキーへ)
		for (size_t k = 0; k < target->keys.size(); ++k) {
			const double rate = target->setting.times.size() == target->keys.size() ? target->setting.times[k] : 0;
			field.Set(target->keys[k], clamp(typed->a + (typed->b - typed->a) * rate), PrimaryEntry());
		}
		TouchTransform();
		return true;
	}
	if (grad != nullptr || typed->kind == TypedValue::Kind::Same) {
		const double base = value.value_or(0);
		const double result = typed->kind == TypedValue::Kind::Add ? base + typed->a : typed->kind == TypedValue::Kind::Multiply ? base * typed->a :
			typed->kind == TypedValue::Kind::Each ? typed->OwnValue(base, lang) : typed->a;
		const TransformDraft start = t.draft;
		ApplyTransformField(field, clamp(result), TransformCombine::Same, start, style.timeBased);
		return true;
	}
	if (typed->kind == TypedValue::Kind::Lerp) {
		LerpTransformField(field, clamp(typed->a), clamp(typed->b));
		return true;
	}
	// (先に全部を計算する: どれかの音符で計算できなければ、どれも変えない)
	std::vector<std::pair<TransformEntry*, double>> results;
	for (TransformEntry* entry : PickedEntries()) {
		const std::optional<double> own = field.Get(entry->desired, entry);
		if (!own) { continue; }
		const double result = typed->kind == TypedValue::Kind::Add ? *own + typed->a : typed->kind == TypedValue::Kind::Multiply ? *own * typed->a : typed->OwnValue(*own, lang);
		results.emplace_back(entry, clamp(result));
	}
	for (const auto& [entry, result] : results) { SetTransformField(*entry, field, result); }
	TouchTransform();
	return true;
}

void ChartEditor::TypeTestValue(const std::string& name, const std::string& text) {
	class Named {
	public:
		const char* name;
		Group group;
		double NoteTransform::* field;
	};
	constexpr Named fields[] = { { "size", Group::Size, &NoteTransform::size }, { "angle", Group::Angle, &NoteTransform::angle }, { "hitX", Group::Hit, &NoteTransform::hitX }, { "scrollX", Group::Scroll, &NoteTransform::scrollX } };
	for (const Named& item : fields) {
		if (name != item.name) { continue; }
		TransformField field = TransformField::Of(item.field);
		field.group = item.group;
		TypeValue(text, item.group, field, PropertyStyle());
	}
}

void ChartEditor::DrawJposProperties(const TransformEntry& primary) {
	const Localization& lang = ctx_.lang;
	const bool tmg = ctx_.session.chart.IsTmg();
	if (!ui_->CollapsingHeader(EditorUi::Label(lang.Tr("判定枠を動かす"), "jposHeader"), true) || DrawUnknownToDaijiro("#JPOSSCROLL") || !BeginProperties(*ui_, "##jpos")) { return; }
	PropertyCheck(lang.Tr("この音符で動かす"), "jpos", Group::Jpos, &NoteTransform::jpos, lang.Tr("この音符の時刻から何秒かけて、判定枠をどれだけ動かすか (#JPOSSCROLL)。画面のひし形をつまんでも決められる。後ろの音符には続かない"));
	if (primary.desired.jpos) {
		PropertyStyle style;
		style.low = 0;
		style.step = 0.1;
		style.digits = 6;
		PropertyNumber(lang.Tr("掛ける秒数"), "jposSec", Group::Jpos, TransformField::Of(&NoteTransform::jposSec), style);
		style = PropertyStyle();
		style.step = transform_.settings.positionSnap > 0 ? transform_.settings.positionSnap : 1;
		style.enabled = !primary.desired.jposDefault;
		PropertyNumber(lang.Tr("動かす X (px)"), "jposX", Group::Jpos, TransformField::Of(&NoteTransform::jposX), style);
		PropertyNumber(lang.Tr("動かす Y (px)"), "jposY", Group::Jpos, TransformField::Of(&NoteTransform::jposY), style);
		if (tmg) {
			PropertyCheck(lang.Tr("元の位置へ戻す"), "jposDefault", Group::Jpos, &NoteTransform::jposDefault, lang.Tr("それまでに動かした分を打ち消して、判定枠を元の位置へ戻す (Default)"));
		}
	}
	ui_->EndTable();
}

void ChartEditor::DrawGradationProperties() {
	TransformState& t = transform_;
	const Localization& lang = ctx_.lang;
	if (!ui_->CollapsingHeader(EditorUi::Label(lang.Tr("時刻で変わる動き (GRADATION)"), "gradationHeader"), true)) { return; }
	GradationEdit* grad = ActiveGradation();
	bool on = grad != nullptr;
	if (ui_->Checkbox(EditorUi::Label(lang.Tr("値を時刻で変える"), "gradation"), &on)) {
		SetTransformGradation(on);
		grad = ActiveGradation();
	}
	ui_->ItemTooltip(lang.Tr("選んだ音符 (いくつか選んだら、最初から最後まで) の値を、時刻で変える (#GRADATION)。キーを選んで、それぞれの値を決める。キーの時刻は、タイムラインの帯でも動かせる"));
	const TransformEntry* primary = PrimaryEntry();
	if (grad == nullptr) {
		const bool inside = primary != nullptr && std::any_of(primary->locked.begin(), primary->locked.end(), [](bool locked) { return locked; });
		if (inside) { ui_->TextWrapped(lang.Tr("この音符は、書いてある GRADATION の区間の中です。区間の始めの音符を選ぶと、キーの値を変えられます")); }
		return;
	}
	if (grad->fromChart) {
		EditorDraw::Note(*ui_, lang.Tr("(譜面に書いてあった GRADATION です)"));
		if (grad->approximate) { EditorDraw::Note(*ui_, lang.Tr("※ 命令ごとに値の数が違うので、キーの値を見積もりました (適用すると、どの命令も同じ数の値になります)"), Rgba(255, 178, 102)); }
	}
	// 区間
	EditorDraw::Note(*ui_, lang.Format("区間: 小節 {0} の {1} 文字目 〜 小節 {2} の {3} 文字目", grad->first.barline, grad->first.slot + 1, grad->last.barline, grad->last.slot + 1));
	const std::vector<TransformEntry*> picked = PickedEntries();
	if (picked.size() > 1 && picked.back()->key != grad->last) {
		if (ui_->SmallButton(EditorUi::Label(lang.Tr("終わりを、選んだ音符までにする"), "gradRange"))) {
			grad->last = picked.back()->key;
			grad->lastNote = picked.back()->note;
			TouchTransform();
		}
	}
	GradationSetting& g = grad->setting;
	const double unit = TransformTimeUnit(grad->bpm);
	if (BeginProperties(*ui_, "##grad")) {
		auto name = [this](const std::string& text) {
			ui_->TableNextRow();
			ui_->TableNextColumn();
			ui_->AlignText();
			ui_->Text(text);
			ui_->TableNextColumn();
			ui_->NextItemWidth(-FLT_MIN);
		};
		// 進み方・曲線 (区間ごとに決めるなら、動かすキーから次のキーまでのもの)
		const int segments = (int)grad->keys.size() - 1;
		const int segment = std::clamp(t.editKey, 0, segments - 1);
		const bool each = !g.each.empty();
		if (each) { g.each.resize((size_t)segments, g.each.back()); }
		GradationEase ease = g.EaseOf((size_t)segment);
		auto easeName = [&](const std::string& text) { return each ? lang.Format("{0} ({1}〜{2})", text, segment + 1, segment + 2) : text; };
		name(easeName(lang.Tr("進み方")));
		bool easeChanged = ModeCombo("##gradMode", ease);
		name(easeName(lang.Tr("曲線")));
		easeChanged |= CurveCombo("##gradCurve", ease);
		if (easeChanged) {
			g.SetEase((size_t)segment, ease);
			TouchTransform();
		}
		if (segments > 1 || each) {
			name(lang.Tr("区間ごとに決める"));
			bool on = each;
			if (ui_->Checkbox("##gradEach", &on)) {
				g.SetEach(on, (size_t)segments, (size_t)segment);
				TouchTransform();
			}
			ui_->ItemTooltip(lang.Tr("進み方・曲線を、キーとキーの間ごとに決める (#GRADATION(Set, In~Out, …))。動かすキーから次のキーまでのものを、上の欄で選ぶ"));
		}
		name(lang.Tr("始める (判定の何秒前)"));
		if (ui_->InputDouble("##gradOffset", &g.offsetSec, unit > 0 ? unit : 0.1, 1, "{:.4f}")) { TouchTransform(); }
		ui_->ItemTooltip(lang.Tr("最初の音符の判定の、この秒数だけ前から変わり始める"));
		name(lang.Tr("掛ける秒数"));
		if (ui_->InputDouble("##gradTime", &g.motionSec, unit > 0 ? unit : 0.1, 1, "{:.4f}")) {
			g.motionSec = (std::max)(g.motionSec, 0.001);
			TouchTransform();
		}
		if (grad->polar) { // (選んでいる #GRADATION の書く形。全体の設定とは別)
			name(lang.Tr("回る数 (反時計回り)"));
			if (ui_->InputInt("##gradTurns", &g.polarTurns, 1, 1)) { TouchTransform(); }
		}
		// キーの位置: 掛ける秒数の中の割合 (%) と、変わり始めてからの秒。どちらの欄でも決められる
		const int count = (int)grad->keys.size();
		t.editKey = std::clamp(t.editKey, 0, count - 1);
		if (g.times.size() != grad->keys.size()) { g.SpreadTimes(grad->keys.size()); }
		// (1 つの行に、% と秒の 2 つの欄を並べる。変えたら true で、rate に割合を入れる)
		const auto position = [&](const std::string& id, double& rate) {
			const float width = (std::max)((ui_->Avail().x - 8) / 2, ui_->FontSize() * 3);
			double percent = rate * 100, seconds = rate * g.motionSec;
			ui_->NextItemWidth(width);
			bool changed = false;
			if (ui_->InputDouble("##percent" + id, &percent, 0, 0, "{:.3f} %")) {
				rate = percent / 100;
				changed = true;
			}
			ui_->ItemTooltip(lang.Tr("掛ける秒数を 100 % とした位置"));
			ui_->SameLine(0, 8);
			ui_->NextItemWidth(width);
			if (ui_->InputDouble("##seconds" + id, &seconds, 0, 0, "{:.4f} " + lang.Tr("秒"))) {
				rate = seconds / (std::max)(g.motionSec, 1e-9);
				changed = true;
			}
			ui_->ItemTooltip(lang.Tr("変わり始めてからの秒数"));
			return changed;
		};
		for (int k = 0; k < count; ++k) {
			ui_->TableNextRow();
			ui_->TableNextColumn();
			if (ui_->Selectable(lang.Format("キー {0} の位置", k + 1) + "###keyRow" + std::to_string(k), k == t.editKey)) { t.editKey = k; }
			ui_->ItemTooltip(lang.Tr("掛ける秒数の中の、このキーの位置 (等しい間隔でなければ、#GRADATION(Set, …) の 6 つ目に書く)。前と後ろのキーの間で動かせる。タイムラインの帯のひし形をドラッグしても動かせる"));
			ui_->TableNextColumn();
			ui_->BeginDisabled(k == 0 || k == count - 1);
			double rate = g.times[(size_t)k];
			if (position("Key" + std::to_string(k), rate)) {
				g.times[(size_t)k] = std::clamp(rate, g.times[(size_t)k - 1], g.times[(size_t)k + 1]);
				t.editKey = k;
				TouchTransform();
			}
			ui_->EndDisabled();
		}
		name(lang.Tr("足す位置"));
		double added = std::clamp(t.addKeyAt, 0.0, 1.0);
		if (position("Add", added)) { t.addKeyAt = std::clamp(added, 0.0, 1.0); }
		ui_->EndTable();
	}
	if (ui_->SmallButton(EditorUi::Label(lang.Tr("この位置に足す"), "addKeyAt"))) { AddGradationKey(*grad, std::clamp(t.addKeyAt, 0.0, 1.0)); }
	ui_->ItemTooltip(lang.Tr("上の「足す位置」に、キーを足す (値は、その時刻の値。ほかのキーの位置は変わらない)"));
	ui_->SameLine();
	if (ui_->SmallButton(EditorUi::Label(lang.Tr("キーを足す"), "addKey"))) { AddGradationKey(*grad, -1); }
	ui_->ItemTooltip(lang.Tr("選んでいるキーと次のキーの真ん中に、キーを足す (値は、その時刻の値)。キーが等しい間隔に並んでいたら、足した後も等しい間隔に並べ直す"));
	ui_->SameLine();
	ui_->BeginDisabled(t.editKey == 0 || t.editKey == (int)grad->keys.size() - 1);
	if (ui_->SmallButton(EditorUi::Label(lang.Tr("このキーを消す"), "removeKey"))) { RemoveGradationKey(*grad, t.editKey); }
	ui_->EndDisabled();
	ui_->SameLine();
	ui_->BeginDisabled(g.EvenTimes());
	if (ui_->SmallButton(EditorUi::Label(lang.Tr("等しい間隔に"), "evenKeys"))) {
		g.SpreadTimes(grad->keys.size());
		TouchTransform();
	}
	ui_->EndDisabled();
	// 値の変わり方のグラフ
	ui_->NextItemWidth(-FLT_MIN);
	const int shown = ShownGradField(*grad);
	if (ui_->BeginCombo("##gradField", lang.Tr(GradFieldLabel(shown)))) {
		for (int i = 0; i < GradFieldCount(); ++i) {
			if (ui_->Selectable(lang.Tr(GradFieldLabel(i)) + "###gradField" + std::to_string(i), i == shown)) { t.gradField = i; }
		}
		ui_->EndCombo();
	}
	const float width = (std::max)(ui_->Avail().x, 40.0f), height = ui_->FontSize() * 7;
	const Vec2 p0 = ui_->CursorPos(), p1(p0.x + width, p0.y + height);
	ui_->InvisibleButton("##gradGraph", Vec2(width, height));
	gui::DrawList* draw = &ui_->Draw();
	draw->Fill(p0, p1, EditorDraw::Background);
	const double start = grad->KeyTime(0), end = grad->KeyTime(grad->keys.size() - 1);
	DrawGradationCurve(*grad, shown, p0, p1, start, end);
	const double now = ctx_.session.chart.NowTime;
	if (end > start && now >= start && now <= end) {
		const float x = p0.x + (float)((now - start) / (end - start)) * width;
		draw->Line(Vec2(x, p0.y), Vec2(x, p1.y), EditorDraw::PlayheadColor);
	}
	if (ui_->IsItemHovered() && end > start) {
		const double at = start + (ui_->Io().mouse.x - p0.x) / width * (end - start);
		ui_->SetTooltip(lang.Format("{0} 秒: {1}", EditorUi::Seconds(at - ctx_.session.chart.BlankTime), NumberParse::ToTrimmed(GradFieldValue(shown, grad->ValueAt(at)), 4)));
	}
}

// GRADATION の値の線 (p0〜p1 に、時刻 start〜end の分を描く) とキー
void ChartEditor::DrawGradationCurve(const GradationEdit& grad, int field, const Vec2& p0, const Vec2& p1, double start, double end) const {
	gui::DrawList* draw = &ui_->Draw();
	if (end <= start || grad.keys.empty()) { return; }
	// 値の範囲 (はみ出す曲線もあるので、細かく見て決める)
	constexpr int kSamples = 120;
	std::vector<double> values;
	double low = 1e300, high = -1e300;
	for (int i = 0; i <= kSamples; ++i) {
		values.push_back(GradFieldValue(field, grad.ValueAt(start + (end - start) * i / kSamples)));
		low = (std::min)(low, values.back());
		high = (std::max)(high, values.back());
	}
	if (high - low < 1e-9) {
		low -= 1;
		high += 1;
	}
	const float pad = 6;
	auto y = [&](double value) { return p1.y - pad - (float)((value - low) / (high - low)) * (p1.y - p0.y - pad * 2); };
	std::vector<Vec2> points;
	for (int i = 0; i <= kSamples; ++i) { points.emplace_back(p0.x + (p1.x - p0.x) * (float)i / kSamples, y(values[(size_t)i])); }
	draw->Polyline(points, Rgba(120, 220, 220, 230), 1.5f);
	for (size_t k = 0; k < grad.keys.size(); ++k) {
		const float x = p0.x + (float)((grad.KeyTime(k) - start) / (end - start)) * (p1.x - p0.x);
		draw->Disc(Vec2(x, y(GradFieldValue(field, grad.keys[k]))), 3.5f, (int)k == transform_.editKey ? Rgba(255, 210, 60) : Rgba(255, 255, 255, 220));
	}
}

namespace {

// キーを足した・消した後の半径と角度の並びを、書く並びにする (回る数も、並びから数え直す: 譜面を読み直したときと同じ数え方)
void KeepPolarSeries(GradationEdit& grad, PolarSeries series) {
	series.turns = grad.setting.polarTurns = series.CountTurns();
	grad.polarSeries = std::move(series);
}

} // namespace

void ChartEditor::AddGradationKey(GradationEdit& grad, double at) {
	TransformState& t = transform_;
	if (grad.setting.times.size() != grad.keys.size()) { grad.setting.SpreadTimes(grad.keys.size()); }
	std::vector<double>& times = grad.setting.times;
	const bool even = grad.setting.EvenTimes();
	size_t after = (size_t)std::clamp(t.editKey, 0, (int)grad.keys.size() - 2);
	double rate = (times[after] + times[after + 1]) / 2;
	if (at >= 0) {
		// 決めた割合に足す
		rate = std::clamp(at, 0.0, 1.0);
		after = 0;
		while (after + 2 < times.size() && times[after + 1] <= rate) { ++after; }
	}
	NoteTransform value = grad.ValueAt(grad.KeyTime(0) + grad.setting.motionSec * rate);
	if (grad.polar && grad.Moving(Group::Scroll)) {
		// (極座標で変わるスクロールは、半径と角度の並びの、その時刻の値。x・y の途中の値だと、回る道筋から外れる)
		const TransformWriter writer = TransformFormat(grad);
		PolarSeries series = writer.PolarOf(grad.keys, grad.setting, grad.polarKeys, &grad.polarSeries);
		double local = 0;
		const auto segment = (size_t)GradationData::KeySegment(times, rate, local);
		const double x = grad.setting.EaseOf(segment).Rate(local);
		const auto insert = [&](std::vector<double>& values) {
			const double at = values[segment] + (values[segment + 1] - values[segment]) * x;
			values.insert(values.begin() + (std::ptrdiff_t)after + 1, at);
			return at;
		};
		const double radius = insert(series.radius) * (writer.addScroll != 0 ? writer.addScroll : 1), angle = insert(series.theta) * 2 * std::numbers::pi / series.div;
		value.scrollX = radius * std::cos(angle);
		value.scrollY = -radius * std::sin(angle);
		KeepPolarSeries(grad, std::move(series));
		grad.polarKeys = grad.keys;
		grad.polarKeys.insert(grad.polarKeys.begin() + (std::ptrdiff_t)after + 1, value);
	}
	grad.keys.insert(grad.keys.begin() + (std::ptrdiff_t)after + 1, value);
	times.insert(times.begin() + (std::ptrdiff_t)after + 1, rate);
	if (after < grad.setting.each.size()) { grad.setting.each.insert(grad.setting.each.begin() + (std::ptrdiff_t)after, grad.setting.each[after]); } // (分けた区間は、同じ進み方・曲線)
	// (欄の「キーを足す」で、等しい間隔だったなら、等しい間隔のまま)
	if (at < 0 && even) { grad.setting.SpreadTimes(grad.keys.size()); }
	t.editKey = (int)after + 1;
	TouchTransform();
}

void ChartEditor::RemoveGradationKey(GradationEdit& grad, int key) {
	if (key <= 0 || key >= (int)grad.keys.size() - 1) { return; }
	const bool even = grad.setting.EvenTimes();
	if (grad.polar && grad.Moving(Group::Scroll)) {
		PolarSeries series = TransformFormat(grad).PolarOf(grad.keys, grad.setting, grad.polarKeys, &grad.polarSeries);
		series.radius.erase(series.radius.begin() + key);
		series.theta.erase(series.theta.begin() + key);
		KeepPolarSeries(grad, std::move(series));
		grad.polarKeys = grad.keys;
		grad.polarKeys.erase(grad.polarKeys.begin() + key);
	}
	grad.keys.erase(grad.keys.begin() + key);
	if ((int)grad.setting.times.size() > key) { grad.setting.times.erase(grad.setting.times.begin() + key); }
	if ((int)grad.setting.each.size() > key) { grad.setting.each.erase(grad.setting.each.begin() + key); } // (前の区間を、次のキーまで延ばす)
	if (even) { grad.setting.SpreadTimes(grad.keys.size()); }
	transform_.editKey = (std::min)(transform_.editKey, (int)grad.keys.size() - 1);
	TouchTransform();
}

void ChartEditor::DrawTempoProperties(const TransformEntry& primary) {
	const Localization& lang = ctx_.lang;
	const bool tmg = ctx_.session.chart.IsTmg();
	const bool changed = GroupChanged(Group::Bpm) || GroupChanged(Group::HiSpeed) || GroupChanged(Group::Measure);
	if (!ui_->CollapsingHeader(EditorUi::Label(lang.Tr("BPM・拍子"), "tempoHeader"), true) || !BeginProperties(*ui_, "##tempo")) { return; }
	PropertyStyle style;
	style.digits = 6;
	style.enabled = ctx_.config.ConstantBPM == 0;
	style.tip = !style.enabled ? lang.Tr("設定の ConstantBPM で、BPM が決まっています")
		: GroupLocked(Group::Bpm) ? lang.Tr("BPM が少しずつ変わる区間の中です (テキストの #TEMPOSTART で変えます)") : lang.Tr("#BPMCHANGE (この音符から後ろの時刻も変わる)");
	PropertyNumber(lang.Tr("BPM"), "bpm", Group::Bpm, TransformField::Of(&NoteTransform::bpm), style);
	style.enabled = true;
	style.step = 0.1;
	if (tmg) {
		style.tip = lang.Tr("#HISPEED (#BMSCROLL・#HBSCROLL のときの流れる速さの倍率)");
		PropertyNumber(lang.Tr("HISPEED"), "hiSpeed", Group::HiSpeed, TransformField::Of(&NoteTransform::hiSpeed), style);
	}
	style.enabled = primary.head;
	style.step = 0.25;
	style.tip = lang.Tr("#MEASURE (4/4 なら 1、3/4 なら 0.75。3/4 とも書ける。小節の頭の音符・小節線だけ)");
	PropertyNumber(lang.Tr("拍子"), "measure", Group::Measure, TransformField::Measure(), style);
	ui_->EndTable();
}

namespace {

// 命令を少しずつ変える欄に入れるひな形
class LerpTemplate {
public:
	const char* label; // 訳す文 (命令の名前)
	bool tmg;          // .tmg だけ
	// 始め・終わりの値から作る
	std::string (*make)(const NoteTransform& a, const NoteTransform& b, const TransformWriter& writer);
};

std::string Pair(double a, double b) { return TransformWriter::Number(a) + "~" + TransformWriter::Number(b); }
// 命令 1 つの書き方 (.tmg は括弧、.tja は空白で区切る)
std::string Line(const TransformWriter& writer, const std::string& name, std::initializer_list<std::string> args) {
	std::string text = name + (writer.tmg ? "(" : " ");
	size_t i = 0;
	for (const std::string& arg : args) { text += (i++ > 0 ? (writer.tmg ? ", " : " ") : "") + arg; }
	return text + (writer.tmg ? ")" : "");
}

constexpr LerpTemplate kLerpTemplates[] = {
	{ TrKey("#SCROLL (複素数)"), false, [](const NoteTransform& a, const NoteTransform& b, const TransformWriter& writer) {
		const NoteTransform pa = writer.Plain(a), pb = writer.Plain(b); // (文に書く単位)
		if (writer.tmg) { return Line(writer, "#SCROLL", { Pair(pa.scrollX, pb.scrollX), Pair(0.0 - pa.scrollY, 0.0 - pb.scrollY) }); }
		const double sign = writer.imagDown ? 1 : -1;
		const std::string imag = Pair(pa.scrollY * sign + 0.0, pb.scrollY * sign + 0.0);
		return "#SCROLL " + Pair(pa.scrollX, pb.scrollX) + (imag.starts_with('-') ? "" : "+") + imag + "i";
	} },
	{ TrKey("#SCROLL (極座標)"), true, [](const NoteTransform& a, const NoteTransform& b, const TransformWriter& writer) {
		const NoteTransform pa = writer.Plain(a), pb = writer.Plain(b); // (文に書く単位)
		return Line(writer, "#SCROLL", { Pair(std::hypot(pa.scrollX, pa.scrollY), std::hypot(pb.scrollX, pb.scrollY)), TransformWriter::Number(writer.polarDiv), Pair(writer.PolarTheta(pa), writer.PolarTheta(pb)) });
	} },
	{ TrKey("#JUDGEDELAY (Pos)"), true, [](const NoteTransform& a, const NoteTransform& b, const TransformWriter& writer) { return Line(writer, "#JUDGEDELAY", { "Pos", Pair(a.hitX, b.hitX), Pair(a.hitY, b.hitY) }); } },
	{ TrKey("#JUDGEDELAY (Sec)"), true, [](const NoteTransform& a, const NoteTransform& b, const TransformWriter& writer) { return Line(writer, "#JUDGEDELAY", { "Sec", Pair(a.delaySec, b.delaySec) }); } },
	{ TrKey("#JUDGEDELAY (Sec_Pos)"), true, [](const NoteTransform& a, const NoteTransform& b, const TransformWriter& writer) { return Line(writer, "#JUDGEDELAY", { "Sec_Pos", Pair(a.delaySec, b.delaySec), Pair(a.hitX, b.hitX), Pair(a.hitY, b.hitY) }); } },
	{ TrKey("#SIZE"), true, [](const NoteTransform& a, const NoteTransform& b, const TransformWriter& writer) { return Line(writer, "#SIZE", { Pair(a.size, b.size) }); } },
	{ TrKey("#ANGLE"), true, [](const NoteTransform& a, const NoteTransform& b, const TransformWriter& writer) { return Line(writer, "#ANGLE", { Pair(a.angle, b.angle) }); } },
	{ TrKey("#COLOR"), true, [](const NoteTransform& a, const NoteTransform& b, const TransformWriter& writer) { return Line(writer, "#COLOR", { Pair(a.colorR, b.colorR), Pair(a.colorG, b.colorG), Pair(a.colorB, b.colorB) }); } },
	{ TrKey("#ALPHA"), true, [](const NoteTransform& a, const NoteTransform& b, const TransformWriter& writer) { return Line(writer, "#ALPHA", { Pair(a.alpha, b.alpha) }); } },
	{ TrKey("#BARLINESIZE"), true, [](const NoteTransform& a, const NoteTransform& b, const TransformWriter& writer) { return Line(writer, "#BARLINESIZE", { Pair(a.barlineW, b.barlineW), Pair(a.barlineH, b.barlineH) }); } },
	{ TrKey("#SUDDEN"), false, [](const NoteTransform& a, const NoteTransform& b, const TransformWriter& writer) { return Line(writer, "#SUDDEN", { Pair(a.suddenSpawn, b.suddenSpawn), Pair(a.suddenMotion, b.suddenMotion) }); } },
	{ TrKey("#NOTESPAWN (Spawn)"), true, [](const NoteTransform& a, const NoteTransform& b, const TransformWriter& writer) { return Line(writer, "#NOTESPAWN", { "Spawn", Pair(a.spawnSec, b.spawnSec) }); } },
	{ TrKey("#NOTESPAWN (Vanish)"), true, [](const NoteTransform& a, const NoteTransform& b, const TransformWriter& writer) { return Line(writer, "#NOTESPAWN", { "Vanish", Pair(a.vanishSec, b.vanishSec) }); } },
	{ TrKey("#JPOSSCROLL"), false, [](const NoteTransform& a, const NoteTransform& b, const TransformWriter& writer) {
		if (!writer.tmg) {
			// (.tja: 秒・距離・向き。左へだけ動くなら、距離は正で、向きが 0。縦にも動くときと、左右が混ざるときは、向きを 1 にして符号のまま書く)
			const std::string sec = Pair(a.jposSec, b.jposSec);
			if (a.jposY != 0 || b.jposY != 0) {
				const std::string vertical = Pair(a.jposY, b.jposY);
				return Line(writer, "#JPOSSCROLL", { sec, Pair(a.jposX, b.jposX) + (vertical.starts_with('-') ? "" : "+") + vertical + "i", "1" });
			}
			if (a.jposX <= 0 && b.jposX <= 0) { return Line(writer, "#JPOSSCROLL", { sec, Pair(std::abs(a.jposX), std::abs(b.jposX)), "0" }); }
			return Line(writer, "#JPOSSCROLL", { sec, Pair(a.jposX, b.jposX), "1" });
		}
		return Line(writer, "#JPOSSCROLL", { Pair(a.jposSec, b.jposSec), Pair(a.jposX, b.jposX), Pair(a.jposY, b.jposY) });
	} },
	{ TrKey("#BPMCHANGE"), false, [](const NoteTransform& a, const NoteTransform& b, const TransformWriter& writer) { return Line(writer, "#BPMCHANGE", { Pair(a.bpm, b.bpm) }); } },
	{ TrKey("#HISPEED"), true, [](const NoteTransform& a, const NoteTransform& b, const TransformWriter& writer) { return Line(writer, "#HISPEED", { Pair(a.hiSpeed, b.hiSpeed) }); } },
	{ TrKey("#MEASURE"), false, [](const NoteTransform& a, const NoteTransform& b, const TransformWriter& writer) { return Line(writer, "#MEASURE", { writer.tmg ? Pair(a.beat, b.beat) : Pair(a.beat * 4, b.beat * 4) + "/4" }); } },
	{ TrKey("#DELAY"), false, [](const NoteTransform&, const NoteTransform&, const TransformWriter& writer) { return Line(writer, "#DELAY", { Pair(0, 0) }); } },
};

} // namespace

void ChartEditor::InsertLerpTemplate(int index) {
	TransformState& t = transform_;
	const std::vector<TransformEntry*> picked = PickedEntries();
	if (picked.empty()) { return; }
	const GradationEdit* grad = ActiveGradation();
	const NoteTransform& a = grad != nullptr ? grad->keys.front() : picked.front()->desired;
	const std::optional<TransformEntry> after = TransformAfter(picked); // (終わりの値は、選んだものの次での値)
	const NoteTransform& b = grad != nullptr ? grad->keys.back() : after ? after->desired : picked.back()->desired;
	if (!t.lerpText.empty() && t.lerpText.back() != '\n') { t.lerpText += '\n'; }
	t.lerpText += kLerpTemplates[(size_t)index].make(a, b, TransformFormat(picked.front()->bpm));
	t.lerpApplied = false;
}

// 命令を少しずつ変える (どの命令でも)
void ChartEditor::DrawLerpProperties() {
	TransformState& t = transform_;
	TransformSettings& s = t.settings;
	const Localization& lang = ctx_.lang;
	const bool tmg = ctx_.session.chart.IsTmg();
	const std::vector<TransformEntry*> picked = PickedEntries();
	// (1 つだけ選んでいるときは、変える相手が無いので出さない)
	if (picked.size() < 2 && ActiveGradation() == nullptr) { return; }
	ui_->NextItemOpen(s.lerpOpen);
	if (const bool open = ui_->CollapsingHeader(EditorUi::Label(lang.Tr("命令を少しずつ変える (Lerp)"), "lerpHeader")); open != s.lerpOpen) {
		s.lerpOpen = open;
		ui_->MarkDirty();
	}
	if (!s.lerpOpen) { return; }
	// (選び直したら、進み方を変えても、前に選んでいたものは変え直さない)
	if (t.lerpPicks != t.picks) { t.lerpApplied = false; }
	ui_->NextItemWidth(-FLT_MIN);
	if (ui_->BeginCombo("##lerpTemplate", lang.Tr("命令を入れる..."))) {
		for (int i = 0; i < (int)std::size(kLerpTemplates); ++i) {
			if (kLerpTemplates[i].tmg && !tmg) { continue; }
			if (ui_->Selectable(lang.Tr(kLerpTemplates[i].label) + "###lerpTemplate" + std::to_string(i))) { InsertLerpTemplate(i); }
		}
		ui_->EndCombo();
	}
	ui_->ItemTooltip(lang.Tr("選んだ始めの音符と、選んだものの次の音符の今の値で、命令を入れる。値を書き換えて「変える」を押す"));
	const bool typed = ui_->InputTextMultiline("##lerpText", &t.lerpText, Vec2(-FLT_MIN, ui_->LineHeight() * 4 + ui_->Style().framePadding.y * 2));
	if (typed) { t.lerpApplied = false; }
	ui_->ItemTooltip(lang.Tr("1 行に 1 つの命令 (どの命令でもよい)。変えたい値を 1~2 (1~3~2 のように並べてもよい) と書くと、選んだ音符の始めから終わりへ少しずつ変える (終わりの値になるのは、選んだものの次の音符の時刻)"));
	bool again = false;
	ui_->NextItemWidth(ui_->Avail().x * 0.45f);
	again |= ModeCombo("##lerpTextMode", s.lerpEase);
	ui_->SameLine(0, 4);
	ui_->NextItemWidth(-FLT_MIN);
	again |= CurveCombo("##lerpTextCurve", s.lerpEase);
	again |= ui_->Checkbox(EditorUi::Label(lang.Tr("時刻で割り振る"), "lerpTextTime"), &s.lerpByTime);
	ui_->ItemTooltip(lang.Tr("音符の時刻に合わせて、始めから終わりまでの値を割り振る (入れなければ、順番で等しく)"));
	again |= DrawLerpEndCheck("lerpTextEnd");
	if (again) { ui_->MarkDirty(); }
	// 曲線と、選んだ音符の割合
	const float width = (std::max)(ui_->Avail().x, 40.0f), height = ui_->FontSize() * 4;
	const Vec2 p0 = ui_->CursorPos(), p1(p0.x + width, p0.y + height);
	ui_->Dummy(Vec2(width, height));
	gui::DrawList* draw = &ui_->Draw();
	draw->Fill(p0, p1, EditorDraw::Background);
	auto at = [&](double rate) {
		const double eased = rate <= 0 ? 0 : rate >= 1 ? 1 : s.lerpEase.Rate(rate);
		return Vec2(p0.x + 6 + (float)rate * (width - 12), p1.y - 8 - (float)eased * (height - 16));
	};
	draw->PushClip(p0, p1);
	std::vector<Vec2> points;
	for (int i = 0; i <= 60; ++i) { points.push_back(at(i / 60.0)); }
	draw->Polyline(points, Rgba(120, 220, 220, 230), 1.5f);
	if (ActiveGradation() == nullptr && picked.size() > 1) {
		for (const double rate : TransformRates(picked)) { draw->Disc(at(rate), 3, Rgba(255, 210, 90)); }
		// (選んだものの次。終わりの値も書くなら塗る)
		if (s.lerpEnd && TransformAfter(picked)) { draw->Disc(at(1), 3, Rgba(120, 220, 120)); }
		else { draw->Circle(at(1), 3, Rgba(255, 210, 90, 160)); }
	}
	draw->PopClip();
	ui_->BeginDisabled(Text::Trim(t.lerpText).empty());
	const bool pressed = ui_->Button(EditorUi::Label(lang.Tr("変える"), "lerpTextApply"));
	ui_->EndDisabled();
	ui_->ItemTooltip(lang.Tr("選んだ音符の値を変える (まだ書かない。変えた後に進み方・曲線を変えると、変え直す)"));
	if (pressed || (again && t.lerpApplied)) {
		t.lerpApplied = ApplyLerpText();
		t.lerpPicks = t.picks;
	}
	ui_->SameLine();
	if (ui_->Button(EditorUi::Label(lang.Tr("消す"), "lerpTextClear"))) {
		t.lerpText.clear();
		t.lerpError.clear();
		t.lerpApplied = false;
	}
	if (!t.lerpError.empty()) {
		EditorDraw::Note(*ui_, t.lerpError, Rgba(255, 153, 102));
	}
}

// 音符に足す命令 (値として持っていないもの)
void ChartEditor::DrawExtraProperties(const TransformEntry& primary) {
	const Localization& lang = ctx_.lang;
	if (primary.extra.empty() || !ui_->CollapsingHeader(EditorUi::Label(lang.Tr("足す命令 (元には戻さない)"), "extraHeader"), true)) { return; }
	std::string removed;
	for (const std::string& line : primary.extra) {
		ui_->PushID(line);
		if (ui_->SmallButton("x")) { removed = NoteEditing::CommandNameOf(line); }
		ui_->ItemTooltip(lang.Tr("選んだ音符から、この命令を取り除く"));
		ui_->PopID();
		ui_->SameLine();
		ui_->Text(line);
	}
	if (removed.empty()) { return; }
	for (TransformEntry* entry : PickedEntries()) {
		std::erase_if(entry->extra, [&](const std::string& line) { return NoteEditing::CommandNameOf(line) == removed; });
	}
	TouchTransform();
}

// 終わりの値も書くか (変えたら true)
bool ChartEditor::DrawLerpEndCheck(const char* id) {
	const Localization& lang = ctx_.lang;
	const bool changed = ui_->Checkbox(EditorUi::Label(lang.Tr("次の音符に、終わりの値も書く"), id), &transform_.settings.lerpEnd);
	if (changed) { ui_->MarkDirty(); }
	ui_->ItemTooltip(lang.Tr("選んだものの次の音符の前に、終わりの値の命令を書く (入れなければ、次の音符は変えない。次の音符が無ければ書かない)"));
	return changed;
}

void ChartEditor::DrawLerpPopup() {
	TransformState& t = transform_;
	TransformSettings& s = t.settings;
	const Localization& lang = ctx_.lang;
	if (t.lerpOpen) {
		ui_->OpenPopup("##lerp");
		t.lerpOpen = false;
	}
	if (!ui_->BeginPopup("##lerp")) { return; }
	ui_->Text(lang.Format("{0}: 始めから終わりへ少しずつ", t.lerpLabel));
	ui_->InputDouble(EditorUi::Label(lang.Tr("始めの値"), "lerpFrom"), &t.lerpFrom, 0, 0, "{:.6g}");
	ui_->InputDouble(EditorUi::Label(lang.Tr("終わりの値"), "lerpTo"), &t.lerpTo, 0, 0, "{:.6g}");
	ui_->ItemTooltip(lang.Tr("選んだものの次の音符の時刻での値 (選んだ音符は、その手前まで)"));
	ModeCombo(EditorUi::Label(lang.Tr("進み方"), "lerpMode"), s.lerpEase);
	CurveCombo(EditorUi::Label(lang.Tr("曲線"), "lerpCurve"), s.lerpEase);
	ui_->Checkbox(EditorUi::Label(lang.Tr("時刻で割り振る"), "lerpByTime"), &s.lerpByTime);
	DrawLerpEndCheck("lerpEnd");
	if (ui_->Button(EditorUi::Label(lang.Tr("変える"), "lerpApply"))) {
		LerpTransformField(t.lerpField, t.lerpFrom, t.lerpTo);
		ui_->ClosePopup();
	}
	ui_->EndPopup();
}

// ------------------------------------------------------------
// 近くのもの
// ------------------------------------------------------------

void ChartEditor::AskNearby(double gameX, double gameY) {
	nearbyQuery_.x = gameX;
	nearbyQuery_.y = gameY;
	nearbyQuery_.radius = transform_.settings.nearbyRadius;
	nearbyQuery_.items.clear();
	nearbyQuery_.wanted = true;
	nearbyQuery_.answered = true; // (前のものは消した。次のゲームのフレームで調べる)
}

void ChartEditor::DrawNearbyList(float height) {
	TransformState& t = transform_;
	const Localization& lang = ctx_.lang;
	const ChartData& cd = ctx_.session.chart;
	const bool usable = TransformUsable();
	// 決めた位置の近くのもの。決めていなければ、今出ているもの (どちらも記述順)
	std::vector<NearbyQuery::Item> items = nearbyQuery_.items;
	if (!nearbyQuery_.answered) {
		for (const NoteSprite& sprite : notesLayer_.sprites) {
			if (SpriteInRange(sprite)) { items.push_back({ sprite.index, 0, true }); }
		}
		std::sort(items.begin(), items.end(), [](const auto& a, const auto& b) { return a.note < b.note; });
		items.erase(std::unique(items.begin(), items.end(), [](const auto& a, const auto& b) { return a.note == b.note; }), items.end());
	}
	// (譜面を読み直した・入れ替えた直後は、前の譜面の番号が残っていることがある。一覧の途中の行を飛ばすと、一覧の高さが合わなくなるので先に除く)
	int noteCount = 0;
	cd.ForEachNoteList([&](const auto& notes) { noteCount = (int)notes.size(); });
	std::erase_if(items, [noteCount](const NearbyQuery::Item& item) { return item.note < 0 || item.note >= noteCount; });
	ui_->AlignText();
	ui_->Text(nearbyQuery_.answered ? lang.Format("近くに {0} 個", (int)items.size()) : lang.Format("出ているもの {0} 個", (int)items.size()));
	ui_->SameLine();
	ui_->NextItemWidth(ui_->FontSize() * 4);
	if (ui_->InputDouble("##nearbyRadius", &t.settings.nearbyRadius, 0, 0, "{:.0f} px")) {
		t.settings.nearbyRadius = std::clamp(t.settings.nearbyRadius, 1.0, 2000.0);
		ui_->MarkDirty();
		if (nearbyQuery_.answered) { AskNearby(nearbyQuery_.x, nearbyQuery_.y); }
	}
	ui_->ItemTooltip(lang.Tr("近くとみなす半径 (px)。トランスフォームの画面を右クリックした位置から探す"));
	ui_->SameLineIfFits(EditorDraw::ButtonWidth(*ui_, lang.Tr("全部選ぶ")), 6);
	ui_->BeginDisabled(!usable || items.empty());
	if (ui_->SmallButton(EditorUi::Label(lang.Tr("全部選ぶ"), "pickNearby"))) {
		std::vector<int> lives;
		for (const NearbyQuery::Item& item : items) { lives.push_back(item.note); }
		PickTransformNotes(lives, ui_->Io().ctrl);
	}
	ui_->EndDisabled();
	if (nearbyQuery_.answered) {
		ui_->SameLineIfFits(EditorDraw::ButtonWidth(*ui_, lang.Tr("位置をやめる")), 6);
		if (ui_->SmallButton(EditorUi::Label(lang.Tr("位置をやめる"), "clearNearby"))) { nearbyQuery_ = NearbyQuery(); }
		ui_->ItemTooltip(lang.Tr("決めた位置をやめて、今出ているものを並べる"));
	}
	const NoteLocator locator = LiveLocator();
	constexpr int flags = gui::TableStripes | gui::TableScroll | gui::TableLinesV;
	if (!ui_->BeginTable("##nearby", 4, flags, height)) { return; }
	ui_->TableColumn(lang.Tr("小節:文字"), gui::ColumnStretch, 2.0f);
	ui_->TableColumn(lang.Tr("行"), gui::ColumnStretch, 0.7f);
	ui_->TableColumn(lang.Tr("判定まで"), gui::ColumnStretch, 1.2f);
	ui_->TableColumn(lang.Tr("距離"), gui::ColumnStretch, 0.9f);
	ui_->TableHeaders();
	int clicked = -1;
	cd.ForEachNoteList([&](const auto& notes) {
		const gui::RowRange rows = ui_->BeginRows((int)items.size());
		for (int row = rows.first; row < rows.last; ++row) {
			const NearbyQuery::Item& item = items[(size_t)row];
			const auto& note = notes[(size_t)item.note];
			ui_->TableNextRow();
			ui_->TableNextColumn();
			ui_->PushID(item.note);
			if (!item.drawn) { ui_->PushTextColor(EditorDraw::DimTextColor); }
			int barline = 0, slot = 0;
			ChartSourceMap::Slot at;
			const bool placed = locator.SlotOf(notes, (size_t)item.note, barline, slot);
			const std::string text = (placed ? std::to_string(barline) + ":" + std::to_string(slot + 1) + "  " : std::string()) + TransformTypeName(note.Type) + (item.drawn ? "" : " " + lang.Tr("(出ていない)"));
			if (ui_->Selectable(text, IsPickedLive(item.note), gui::SelectAllColumns | gui::SelectKeepPopup) && usable) { clicked = row; }
			if (ui_->IsItemHovered()) {
				t.hoverLive = item.note;
				ui_->SetTooltip(DescribeLive(item.note) + (item.drawn ? "" : "\n" + lang.Tr("今は出ていません (見える区間の外か、描く範囲の外)")));
			}
			if (!item.drawn) { ui_->PopTextColor(); }
			ui_->PopID();
			ui_->TableNextColumn();
			if (placed && BaseLocator().Position(barline, slot, at)) { ui_->TextDisabled(ChartLineLabel(loaded_->source, at.line)); }
			ui_->TableNextColumn();
			ui_->Text(lang.Format("{0} 秒", NumberParse::ToTrimmed(note.AbsTime - cd.NowTime, 3)));
			ui_->TableNextColumn();
			if (nearbyQuery_.answered) { ui_->TextDisabled(std::format("{:.0f} px", item.distance)); }
		}
		ui_->EndRows();
	});
	ui_->EndTable();
	if (clicked >= 0) { PickNearbyRow(items, clicked); }
}

// 一覧の行をクリックした: 選び直す。Ctrl で足す・外す、Shift でそこまでをまとめて (Ctrl + Shift なら足す)
void ChartEditor::PickNearbyRow(const std::vector<NearbyQuery::Item>& items, int row) {
	const TransformState& t = transform_;
	const gui::Io& io = ui_->Io();
	const NoteLocator locator = LiveLocator();
	auto keyOf = [&](int live) {
		std::optional<TransformKey> found;
		ctx_.session.chart.ForEachNoteList([&](const auto& notes) {
			TransformKey key;
			if (live >= 0 && live < (int)notes.size() && locator.SlotOf(notes, (size_t)live, key.barline, key.slot)) { found = key; }
		});
		return found;
	};
	const int live = items[(size_t)row].note;
	if (io.shift && !t.picks.empty()) {
		// 始まり: Shift を押さずに最後にクリックしたもの (外した・ほかで選び直したなら、最後に選んだもの)
		const bool kept = std::find(t.picks.begin(), t.picks.end(), nearbyAnchor_) != t.picks.end();
		const TransformKey anchor = kept ? nearbyAnchor_ : t.picks.back();
		const auto start = std::find_if(items.begin(), items.end(), [&](const NearbyQuery::Item& item) { return keyOf(item.note) == anchor; });
		if (start != items.end()) {
			nearbyAnchor_ = anchor;
			const int from = (int)(start - items.begin());
			std::vector<int> lives;
			for (int i = (std::min)(from, row); i <= (std::max)(from, row); ++i) { lives.push_back(items[(size_t)i].note); }
			PickTransformNotes(lives, io.ctrl, live);
			return;
		}
	}
	PickTransformNote(live, io.ctrl);
	if (const std::optional<TransformKey> key = keyOf(live)) { nearbyAnchor_ = *key; }
}

void ChartEditor::DrawNearbyPanel() {
	if (!ui_->Begin(EditorUi::PanelWindowName(ctx_.lang, Panel::Nearby), &panelOpen_[(size_t)Panel::Nearby])) {
		ui_->End();
		return;
	}
	if (ui_->IsWindowFocused()) { transform_.focusedNow = true; }
	if (!ctx_.scene.Is(SceneId::Playing) || ctx_.session.chart.BarlineDatas.empty()) { ui_->TextDisabled(ctx_.lang.Tr("譜面を読み込んでいません")); }
	else { DrawNearbyList(0); }
	ui_->End();
}

// ------------------------------------------------------------
// 書く行の差分
// ------------------------------------------------------------

void ChartEditor::DrawDiffRows(const TransformOutput& output) {
	const Localization& lang = ctx_.lang;
	if (output.diff.empty()) {
		ui_->TextDisabled(lang.Tr("(変えた値がありません)"));
		return;
	}
	gui::DrawList* draw = &ui_->Draw();
	const float lineHeight = ui_->LineStep();
	const float numberWidth = ui_->TextSize("000000").x;
	const Vec2 start = ui_->CursorPos();
	const gui::RowRange rows = ui_->BeginRows((int)output.diff.size(), lineHeight);
	for (int i = rows.first; i < rows.last; ++i) {
		const LineDiff::Row& row = output.diff[(size_t)i];
		const Vec2 at(start.x, start.y + lineHeight * (float)i);
		ui_->SetCursorPos(at);
		const Vec2 to(at.x + (std::max)(ui_->Avail().x, 1.0f), at.y + lineHeight);
		ColorA color = EditorDraw::DimTextColor;
		const char* mark = " ";
		if (row.kind == LineDiff::Kind::Added) {
			draw->Fill(at, to, Rgba(30, 80, 40, 120));
			color = Rgba(150, 230, 160);
			mark = "+";
		}
		else if (row.kind == LineDiff::Kind::Removed) {
			draw->Fill(at, to, Rgba(100, 30, 30, 120));
			color = Rgba(255, 150, 150);
			mark = "-";
		}
		ui_->PushID(i);
		ui_->InvisibleButton("##row", Vec2((std::max)(to.x - at.x, 1.0f), lineHeight));
		// クリック: テキストのその行へ (足す行は、その後ろの元の行)
		if (ui_->IsItemClicked()) {
			int line = row.oldLine;
			for (size_t k = (size_t)i; line < 0 && k < output.diff.size(); ++k) { line = output.diff[k].oldLine; }
			if (line >= 0) { JumpToChartLine(loaded_->source, line); }
		}
		ui_->PopID();
		const float y = at.y + (lineHeight - ui_->FontSize()) / 2;
		if (row.kind == LineDiff::Kind::Gap) {
			draw->Text(Vec2(at.x + numberWidth, y), color, "...");
			continue;
		}
		const int number = row.kind == LineDiff::Kind::Removed ? row.oldLine : row.newLine;
		draw->Text(Vec2(at.x, y), EditorDraw::DimTextColor, std::to_string(number + 1));
		draw->Text(Vec2(at.x + numberWidth, y), color, mark);
		draw->Text(Vec2(at.x + numberWidth + ui_->FontSize(), y), color, row.text);
	}
	ui_->EndRows();
}

void ChartEditor::DrawDiffPanel() {
	if (!ui_->Begin(EditorUi::PanelWindowName(ctx_.lang, Panel::Diff), &panelOpen_[(size_t)Panel::Diff])) {
		ui_->End();
		return;
	}
	const Localization& lang = ctx_.lang;
	if (!ctx_.scene.Is(SceneId::Playing) || ctx_.session.chart.BarlineDatas.empty()) { ui_->TextDisabled(lang.Tr("譜面を読み込んでいません")); }
	else {
		const TransformOutput& output = TransformResult();
		if (output.error == NoteEditing::Error::TextChanged) { EditorDraw::Note(*ui_, lang.Tr("譜面の文が読み込んだときと違うので、書き換えられません")); }
		else {
			if (!output.diff.empty()) { EditorDraw::Note(*ui_, lang.Format("適用すると、{0} か所に命令を書きます (クリックでテキストのその行へ)", output.notes)); }
			if (ui_->BeginChild("##diffRows")) { DrawDiffRows(output); }
			ui_->EndChild();
		}
	}
	ui_->End();
}

// ------------------------------------------------------------
// 設定 (プリファレンス・スナップの窓)
// ------------------------------------------------------------

void ChartEditor::DrawTransformSettings() {
	TransformState& t = transform_;
	TransformSettings& s = t.settings;
	const Localization& lang = ctx_.lang;
	bool changed = false;
	auto row = [this](const std::string& label) {
		ui_->AlignText();
		ui_->Text(label);
		ui_->SameLine(ui_->FontSize() * 17);
		ui_->NextItemWidth(ui_->FontSize() * 8);
	};
	auto number = [&](const std::string& label, const char* id, double& value, double step, const char* format, double low, double high, const std::string& tip = {}) {
		row(label);
		if (ui_->InputDouble(id, &value, step, step * 10, format)) {
			value = std::clamp(value, low, high);
			changed = true;
		}
		ui_->ItemTooltip(tip);
	};
	ui_->SeparatorText(lang.Tr("スナップ (0 なら合わせない)"));
	number(lang.Tr("座標 (px)"), "##setPos", s.positionSnap, 1, "{:.1f}", 0, 1000);
	row(lang.Tr("座標の原点"));
	const std::string grids[] = { lang.Tr("判定枠"), lang.Tr("画面の左上"), lang.Tr("画面の真ん中"), lang.Tr("操作の起点") };
	if (ui_->BeginCombo("##setGrid", grids[(size_t)std::clamp(s.grid, 0, 3)])) {
		for (int i = 0; i < 4; ++i) {
			if (ui_->Selectable(grids[(size_t)i] + "###grid" + std::to_string(i), s.grid == i)) {
				s.grid = i;
				changed = true;
			}
		}
		ui_->EndCombo();
	}
	ui_->ItemTooltip(lang.Tr("座標の刻みを数え始める点 (画面の格子も、ここから引く)"));
	number(lang.Tr("スクロール (複素数)"), "##setScroll", s.scrollSnap, 0.1, "{:.3f}", 0, 100);
	number(lang.Tr("スクロール (極座標の半径)"), "##setRadius", s.radiusSnap, 0.1, "{:.3f}", 0, 100);
	number(lang.Tr("角度 (度)"), "##setAngle", s.angleSnap, 5, "{:.2f}", 0, 360);
	number(lang.Tr("大きさ"), "##setSize", s.sizeSnap, 0.1, "{:.3f}", 0, 10);
	changed |= ui_->Checkbox(EditorUi::Label(lang.Tr("秒数を、小節の比で合わせる"), "setTimeMeasure"), &s.timeByMeasure);
	ui_->ItemTooltip(lang.Tr("秒数を 1 小節 (240 ÷ BPM 秒) の何分のいくつかに合わせて、.tmg では式 (240/BPM*k/分割数) で書く"));
	if (s.timeByMeasure) {
		number(lang.Tr("BPM (0 なら音符の BPM)"), "##setTimeBpm", s.timeBpm, 1, "{:.2f}", 0, 100000);
		row(lang.Tr("1 小節の分割数"));
		if (ui_->InputInt("##setTimeDivision", &s.timeDivision, 1, 4)) {
			s.timeDivision = std::clamp(s.timeDivision, 1, 9600);
			changed = true;
		}
	}
	else { number(lang.Tr("秒数 (秒)"), "##setTime", s.timeSnap, 0.05, "{:.3f}", 0, 60); }
	ui_->SeparatorText(lang.Tr("画面"));
	number(lang.Tr("コマ送り (1 秒のコマ数)"), "##setFrame", s.frameRate, 1, "{:.2f}", 1, 1000);
	number(lang.Tr("向きの矢印の先 (秒前)"), "##setLead", s.leadSec, 0.1, "{:.3f}", 0.001, 60);
	number(lang.Tr("近くのものの半径 (px)"), "##setNearby", s.nearbyRadius, 5, "{:.0f}", 1, 2000);
	ui_->SeparatorText(lang.Tr("書く"));
	changed |= ui_->Checkbox(EditorUi::Label(lang.Tr("変えている値を、すぐゲームに映す"), "setLive"), &s.livePreview);
	ui_->ItemTooltip(lang.Tr("変えるたびに、書いた後の譜面を裏で読んで、ゲームに映す。重い譜面で遅いときは外す"));
	changed |= ui_->Checkbox(EditorUi::Label(lang.Tr("適用の前に、書く行 (差分) を確かめる"), "setConfirm"), &s.confirmDiff);
	ui_->ItemTooltip(lang.Tr("入れると、適用する前に、書く行をテキストの差分で見せて確かめる。パネル「書く行の差分」(表示メニュー) でもいつも見られる"));
	changed |= ui_->Checkbox(EditorUi::Label(lang.Tr("変えた値を、後ろの音符にも続ける"), "setCarry"), &s.carryAll);
	if (changed) { ui_->MarkDirty(); }
}

} // namespace tmg

#endif
