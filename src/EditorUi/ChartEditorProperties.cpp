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
#include <imgui.h>
#include <imgui_internal.h>
#include <misc/cpp/imgui_stdlib.h>

namespace tmg {

namespace {

using Group = NoteTransform::Group;

constexpr ImU32 kChangedColor = IM_COL32(255, 210, 90, 255);
constexpr ImU32 kLockedColor = IM_COL32(140, 170, 220, 255);
constexpr char kMixed[] = "\xE2\x80\x94"; // —

void Tip(const std::string& text) {
	if (!text.empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_DelayNormal | ImGuiHoveredFlags_AllowWhenDisabled)) { ImGui::SetTooltip("%s", text.c_str()); }
}

bool BeginProperties(const char* id) {
	if (!ImGui::BeginTable(id, 2, ImGuiTableFlags_SizingStretchProp)) { return false; }
	ImGui::TableSetupColumn("##name", ImGuiTableColumnFlags_WidthStretch, 1.1f);
	ImGui::TableSetupColumn("##value", ImGuiTableColumnFlags_WidthStretch, 1.0f);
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
	return primary != nullptr && primary->locked[(size_t)group] && ActiveGradation() == nullptr;
}

void ChartEditor::PropertyMenu(const std::string& label, const char* id, Group group, const TransformField* field) {
	if (!ImGui::BeginPopup(id)) { return; }
	TransformState& t = transform_;
	const Localization& lang = ctx_.lang;
	GradationEdit* grad = TransformWriter::Gradable(group) ? ActiveGradation() : nullptr;
	ImGui::TextDisabled("%s", label.c_str());
	ImGui::Separator();
	if (ImGui::MenuItem(EditorUi::Label(lang.Tr("元の値に戻す"), "propReset").c_str(), nullptr, false, GroupChanged(group))) {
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
		if (ImGui::MenuItem(EditorUi::Label(lang.Tr("後ろの音符にも"), "propCarry").c_str(), nullptr, TransformCarries(group))) {
			t.draft.carryFlip[(size_t)group] = !t.draft.carryFlip[(size_t)group];
			TouchTransform();
		}
		Tip(lang.Tr("入れると、変えた値を後ろの音符にも続ける (元の値に戻す命令を書かない)"));
	}
	const bool many = grad != nullptr || t.picks.size() > 1;
	if (ImGui::MenuItem(EditorUi::Label(grad != nullptr ? lang.Tr("全部のキーにそろえる") : lang.Tr("選んだもの全部にそろえる"), "propAlign").c_str(), nullptr, false, many)) {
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
		if (ImGui::MenuItem(EditorUi::Label(lang.Tr("始めから終わりへ少しずつ..."), "propLerp").c_str(), nullptr, false, t.picks.size() > 1)) {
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
	ImGui::EndPopup();
}

void ChartEditor::PropertyLabel(const std::string& label, const char* id, Group group, const TransformField* field, double step) {
	TransformState& t = transform_;
	const bool changed = field != nullptr ? FieldChanged(group, *field) : GroupChanged(group), locked = GroupLocked(group);
	const ImVec2 at = ImGui::GetCursorScreenPos();
	const std::string button = std::string("##label") + id;
	ImGui::InvisibleButton(button.c_str(), ImVec2((std::max)(ImGui::GetContentRegionAvail().x, 1.0f), ImGui::GetFrameHeight()), ImGuiButtonFlags_MouseButtonLeft | ImGuiButtonFlags_MouseButtonRight);
	const std::string popup = std::string("##menu") + id;
	if (field != nullptr && !locked) {
		// 名前をドラッグ: 値を変える (Shift で細かく)
		if (ImGui::IsItemHovered()) { ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeEW); }
		if (ImGui::IsItemActivated() && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
			t.fieldStart = t.draft;
			t.fieldDragValue = 0;
		}
		if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 3)) {
			t.fieldDragValue += ImGui::GetIO().MouseDelta.x * step * 0.1 * (ImGui::GetIO().KeyShift ? 0.1 : 1);
			// (動かし始めたときの値から変える)
			t.draft.RestoreValues(t.fieldStart);
			const NoteTransform* edited = EditedTransform(group);
			if (edited != nullptr) {
				const double start = field->Get(*edited, PrimaryEntry()).value_or(0);
				const double unit = step * (ImGui::GetIO().KeyShift ? 0.01 : 0.1);
				ApplyTransformField(*field, std::round((start + t.fieldDragValue) / unit) * unit, t.settings.combine, t.fieldStart);
			}
		}
	}
	if (ImGui::IsItemHovered() && ImGui::IsMouseReleased(ImGuiMouseButton_Right)) { ImGui::OpenPopup(popup.c_str()); }
	const bool carry = changed && NoteTransform::Persistent(group) && TransformCarries(group);
	ImGui::GetWindowDrawList()->AddText(ImVec2(at.x, at.y + ImGui::GetStyle().FramePadding.y), locked ? kLockedColor : changed ? kChangedColor : ImGui::GetColorU32(ImGuiCol_Text), (label + (carry ? " \xE2\x86\x92" : "")).c_str());
	if (locked) { Tip(ctx_.lang.Tr("GRADATION で変わる値です (区間の始めの音符を選ぶと、キーの値を変えられます)")); }
	else if (changed) { Tip(ctx_.lang.Tr("変えた値 (右クリックで元に戻す・後ろの音符にも・そろえる)")); }
	PropertyMenu(label, popup.c_str(), group, field);
}

bool ChartEditor::PropertyNumber(const std::string& label, const char* id, Group group, const TransformField& field, const PropertyStyle& style) {
	TransformField grouped = field;
	grouped.group = group;
	ImGui::TableNextRow();
	ImGui::TableNextColumn();
	ImGui::BeginDisabled(!style.enabled);
	PropertyLabel(label, id, group, style.enabled ? &grouped : nullptr, style.step);
	ImGui::TableNextColumn();
	const bool changed = PropertyValue(id, group, grouped, style);
	ImGui::EndDisabled();
	return changed;
}

bool ChartEditor::PropertyCheck(const std::string& label, const char* id, Group group, bool NoteTransform::* member, const std::string& tip) {
	ImGui::TableNextRow();
	ImGui::TableNextColumn();
	PropertyLabel(label, id, group, nullptr, 0);
	ImGui::TableNextColumn();
	const NoteTransform* edited = EditedTransform(group);
	if (edited == nullptr) { return false; }
	bool value = edited->*member;
	bool mixed = false;
	for (const TransformEntry* entry : PickedEntries()) { mixed = mixed || entry->desired.*member != value; }
	ImGui::PushItemFlag(ImGuiItemFlags_MixedValue, mixed);
	const bool pressed = ImGui::Checkbox((std::string("##") + id).c_str(), &value);
	ImGui::PopItemFlag();
	Tip(tip);
	if (!pressed) { return false; }
	for (TransformEntry* entry : PickedEntries()) { entry->desired.*member = value; }
	TouchTransform();
	return true;
}

// ------------------------------------------------------------
// プロパティのパネル
// ------------------------------------------------------------

void ChartEditor::DrawPropertiesPanel() {
	DockBesideOnFirstUse(Panel::Inspector);
	if (!ImGui::Begin(EditorUi::PanelWindowName(ctx_.lang, Panel::Properties).c_str(), &panelOpen_[(size_t)Panel::Properties])) {
		ImGui::End();
		return;
	}
	TransformState& t = transform_;
	const Localization& lang = ctx_.lang;
	const ChartData& cd = ctx_.session.chart;
	if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) { t.focusedNow = true; }
	// スクロールの位置: 譜面を読み直している間 (値を出せない・選んだ音符を探し直している) は、中身が短くなって頭に戻されるので、
	// その前の位置を覚えておき、値を出せるようになったら戻す
	PropertiesScroll& scroll = propertiesScroll_;
	const bool loaded = ctx_.scene.Is(SceneId::Playing) && !cd.BarlineDatas.empty();
	const TransformEntry* primary = loaded ? PrimaryEntry() : nullptr;
	if (primary == nullptr && (!loaded || !t.picks.empty())) { scroll.hold = true; }
	else if (primary != nullptr) {
		if (scroll.hold || scroll.test >= 0) { ImGui::SetScrollY(scroll.test >= 0 ? scroll.test : scroll.y); }
		scroll.hold = false;
		scroll.test = -1;
		scroll.y = ImGui::GetScrollY();
	}
	if (!loaded) {
		ImGui::TextDisabled("%s", lang.Tr("譜面を読み込んでいません").c_str());
		ImGui::End();
		return;
	}
	if (primary == nullptr) {
		ImGui::TextWrapped("%s", lang.Tr("トランスフォームの画面で、音符か小節線を選ぶと、値が出ます。数を書けば、選んだものを全部その値にします。+0.5 (足す)・*2 (掛ける)・1~2 (始めから終わりへ少しずつ)・— + 1 (— はそれぞれの今の値) とも書けます。名前をドラッグしても変えられます。右クリックで、元に戻す・後ろの音符にも・そろえる").c_str());
		ImGui::End();
		return;
	}
	const bool tmg = cd.TMGChartFlag;
	// 選んでいるもの
	const std::string name = lang.Format("小節 {0} の {1} 文字目", primary->key.barline, primary->key.slot + 1);
	ImGui::TextWrapped("%s", t.picks.size() > 1 ? lang.Format("{0} 個を選んでいます (値は {1})", (int)t.picks.size(), name).c_str() : name.c_str());
	ChartSourceMap::Slot slot;
	if (Document* doc = ChartDocument(); doc != nullptr && TransformUsable() && BaseLocator().Position(primary->key.barline, primary->key.slot, slot)) {
		if (ImGui::SmallButton(EditorUi::Label(lang.Format("テキストの {0} 行目へ", ChartLineLabel(mapSource_, slot.line)), "jumpTransform").c_str())) { JumpToChartLine(mapSource_, slot.line); }
	}
	if (GradationEdit* grad = ActiveGradation()) {
		// 動かすキー
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(lang.Tr("動かすキー").c_str());
		const int count = (int)grad->keys.size();
		for (int k = 0; k < count; ++k) {
			const std::string label = (k == 0 ? lang.Tr("始め") : k == count - 1 ? lang.Tr("終わり") : std::to_string(k + 1)) + "###key" + std::to_string(k);
			EditorDraw::SameLineIfFits(ImGui::CalcTextSize(label.c_str(), nullptr, true).x + 12, 4);
			ImGui::PushStyleColor(ImGuiCol_Button, k == t.editKey ? EditorDraw::AccentColor : IM_COL32(51, 51, 55, 255));
			if (ImGui::SmallButton(label.c_str())) { t.editKey = k; }
			if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) { ScrubTo(grad->KeyTime((size_t)k) - cd.BlankTime); }
			ImGui::PopStyleColor();
			Tip(lang.Format("{0} 秒。ダブルクリックで、その時刻へ送る", EditorUi::Seconds(grad->KeyTime((size_t)k) - cd.BlankTime)));
		}
	}
	ImGui::BeginDisabled(!TransformUsable());
	const double timeUnit = TransformTimeUnit(primary->bpm);
	PropertyStyle style;
	DrawLerpProperties();

	// ---- 動き ----
	if (tmg && ImGui::CollapsingHeader(EditorUi::Label(lang.Tr("判定の位置"), "hitHeader").c_str(), ImGuiTreeNodeFlags_DefaultOpen) && BeginProperties("##hit")) {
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
		ImGui::EndTable();
	}
	if (ImGui::CollapsingHeader(EditorUi::Label(lang.Tr("スクロール"), "scrollHeader").c_str(), ImGuiTreeNodeFlags_DefaultOpen)) { DrawScrollProperties(); }
	DrawLookProperties(*primary);
	if (ImGui::CollapsingHeader(EditorUi::Label(lang.Tr("見える区間 (判定の何秒前)"), "spanHeader").c_str(), ImGuiTreeNodeFlags_DefaultOpen)) { DrawSpanProperties(); }
	if (tmg && !primary->OnlyBarline() && ImGui::CollapsingHeader(EditorUi::Label(lang.Tr("判定"), "judgeHeader").c_str(), ImGuiTreeNodeFlags_DefaultOpen) && BeginProperties("##judge")) {
		PropertyCheck(lang.Tr("ダミー (判定しない)"), "dummy", Group::Dummy, &NoteTransform::dummy, lang.Tr("判定しない・不可にならない・オートも叩かない音符にする (#DUMMYSTART 〜 #DUMMYEND)"));
		ImGui::EndTable();
	}
	DrawJposProperties(*primary);
	DrawTempoProperties(*primary);
	DrawExtraProperties(*primary);
	if (tmg) { DrawGradationProperties(); }
	ImGui::EndDisabled();
	DrawLerpPopup();
	ImGui::End();
}

void ChartEditor::DrawScrollProperties() {
	TransformState& t = transform_;
	TransformSettings& s = t.settings;
	const Localization& lang = ctx_.lang;
	const bool tmg = ctx_.session.chart.TMGChartFlag;
	if (ctx_.session.chart.ScrollType == SCROLLType::BMScroll) {
		ImGui::TextDisabled("%s", lang.Tr("(#BMSCROLL の譜面は、スクロールが効きません)").c_str());
		return;
	}
	if (tmg) {
		// 同じ値を両方の形で出し、書く形だけを選ぶ
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(lang.Tr("書く形").c_str());
		ImGui::SameLine();
		if (ImGui::RadioButton(EditorUi::Label(lang.Tr("複素数"), "propComplex").c_str(), !s.polar)) { s.polar = false; }
		Tip(lang.Tr("#SCROLL(実部, 虚部) の形で書く (刻みも実部・虚部)"));
		ImGui::SameLine();
		if (ImGui::RadioButton(EditorUi::Label(lang.Tr("極座標"), "propPolar").c_str(), s.polar)) { s.polar = true; }
		Tip(lang.Tr("#SCROLL(半径, 分割数, 角度) の形で書く (刻みも半径・角度)"));
	}
	if (!BeginProperties("##scroll")) { return; }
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
		ImGui::TableNextRow();
		ImGui::TableNextColumn();
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(lang.Tr("分割数").c_str());
		ImGui::TableNextColumn();
		ImGui::SetNextItemWidth(-FLT_MIN);
		if (ImGui::InputDouble("##polarDiv", &s.polarDiv, 0, 0, "%.6g")) { s.polarDiv = (std::max)(s.polarDiv, 1.0); }
	}
	ImGui::EndTable();
}

void ChartEditor::DrawLookProperties(const TransformEntry& primary) {
	TransformState& t = transform_;
	const Localization& lang = ctx_.lang;
	const bool tmg = ctx_.session.chart.TMGChartFlag;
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
		ImGui::TableNextRow();
		ImGui::TableNextColumn();
		PropertyLabel(lang.Tr("色・不透明度"), "color", GroupChanged(Group::Alpha) ? Group::Alpha : Group::Color, nullptr, 0);
		ImGui::EndTable(); // (色の欄は、幅をいっぱいに使う)
		ImGui::SetNextItemWidth(-FLT_MIN);
		const NoteTransform* edited = EditedTransform(Group::Color);
		if (edited == nullptr) { return; }
		const bool locked = GroupLocked(Group::Color) || GroupLocked(Group::Alpha);
		float color[4] = { (float)(edited->colorR / 255), (float)(edited->colorG / 255), (float)(edited->colorB / 255), (float)(edited->alpha / 255) };
		const double before[] = { edited->colorR, edited->colorG, edited->colorB, edited->alpha };
		ImGui::BeginDisabled(locked);
		const ImGuiColorEditFlags flags = ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreviewHalf | ImGuiColorEditFlags_HDR | ImGuiColorEditFlags_Uint8 | ImGuiColorEditFlags_NoLabel;
		if (ImGui::ColorEdit4("##colorEdit", color, flags)) {
			constexpr double NoteTransform::* fields[] = { &NoteTransform::colorR, &NoteTransform::colorG, &NoteTransform::colorB, &NoteTransform::alpha };
			const TransformDraft start = t.draft;
			for (int i = 0; i < 4; ++i) {
				const double value = std::clamp(std::round(color[i] * 255.0), 0.0, i == 3 ? 255.0 : 511.0);
				if (value != before[i]) { ApplyTransformField(TransformField::Of(fields[i]), value, t.settings.combine == TransformCombine::Lerp ? TransformCombine::Same : t.settings.combine, start); }
			}
		}
		ImGui::EndDisabled();
		Tip(lang.Tr("255 で元の色。小さいとその色を引き、大きいとその色を足す (511 まで)。四角を押すと、色を選ぶ窓が出る"));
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
	if (bar && ImGui::CollapsingHeader(EditorUi::Label(lang.Tr("小節線"), "barHeader").c_str(), ImGuiTreeNodeFlags_DefaultOpen) && BeginProperties("##bar")) {
		barline();
		if (tmg && only) { look(); }
		else { ImGui::EndTable(); }
	}
	if (tmg && !only && ImGui::CollapsingHeader(EditorUi::Label(lang.Tr("見た目"), "lookHeader").c_str(), ImGuiTreeNodeFlags_DefaultOpen) && BeginProperties("##look")) { look(); }
	if (!tmg && !bar) { ImGui::TextDisabled("%s", lang.Tr("(.tja には、判定の位置・大きさ・角度・色を書けません)").c_str()); }
}

TransformField ChartEditor::SpanField(std::optional<double> VisibleSpan::* member) {
	const bool tmg = ctx_.session.chart.TMGChartFlag;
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
	const bool tmg = ctx_.session.chart.TMGChartFlag;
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

void ChartEditor::DrawSpanProperties() {
	TransformState& t = transform_;
	const Localization& lang = ctx_.lang;
	const bool tmg = ctx_.session.chart.TMGChartFlag;
	const TransformEntry* primary = PrimaryEntry();
	if (primary == nullptr || !BeginProperties("##span")) { return; }
	const VisibleSpan span = VisibleSpan::Of(primary->desired);
	auto row = [&](const std::string& label, const char* id, std::optional<double> VisibleSpan::* member, double initial, bool enabled, const std::string& tip) {
		// (まとまりは SUDDEN と NOTESPAWN のどちらかが変わっていれば色を付ける)
		const Group group = GroupChanged(Group::Spawn) ? Group::Spawn : Group::Sudden;
		ImGui::TableNextRow();
		ImGui::TableNextColumn();
		ImGui::BeginDisabled(!enabled);
		bool on = (span.*member).has_value();
		if (ImGui::Checkbox((std::string("##on") + id).c_str(), &on)) { SetSpan(member, on ? std::optional<double>(initial) : std::nullopt); }
		ImGui::SameLine();
		const TransformField field = SpanField(member);
		PropertyLabel(label, id, group, on ? &field : nullptr, TransformTimeUnit(primary->bpm) > 0 ? TransformTimeUnit(primary->bpm) : 0.1);
		ImGui::TableNextColumn();
		if (on) {
			PropertyStyle style;
			style.digits = 6;
			style.timeBased = t.settings.spanByTime;
			style.tip = tip;
			PropertyValue(id, group, field, style);
		}
		ImGui::EndDisabled();
	};
	row(lang.Tr("出る"), "appear", &VisibleSpan::appear, 1, true, lang.Tr("判定の何秒前に出るか (入れなければ、初めから出ている)"));
	row(lang.Tr("動き出す"), "motion", &VisibleSpan::move, 0.5, true, lang.Tr("判定の何秒前に動き出すか (それまでは、動き出す位置で止まっている。入れなければ止まらない)"));
	row(lang.Tr("消える"), "vanish", &VisibleSpan::vanish, 0.5, tmg, lang.Tr("判定の何秒前に消えるか (負なら判定の後。入れなければ消えない)"));
	ImGui::EndTable();
	if (t.picks.size() > 1) {
		ImGui::Checkbox(EditorUi::Label(lang.Tr("時刻でそろえる"), "spanByTime").c_str(), &t.settings.spanByTime);
		Tip(lang.Tr("入れると、選んだ音符を同じ時刻に出す・消す。入れなければ、それぞれの判定から同じ秒数にする"));
	}
	// 書く命令
	std::string command;
	const NoteTransform& v = primary->desired;
	if (v.suddenSpawn > 0 || v.suddenMotion > 0) { command = "#SUDDEN"; }
	if (v.spawn) { command += (command.empty() ? "" : " + ") + std::string("#NOTESPAWN(Spawn)"); }
	if (v.vanish) { command += (command.empty() ? "" : " + ") + std::string("#NOTESPAWN(Vanish)"); }
	if (!command.empty()) { ImGui::TextDisabled("%s", lang.Format("(書く命令: {0})", command).c_str()); }
}

// 数の欄 (名前は別に置いたもの)
bool ChartEditor::PropertyValue(const char* id, Group group, const TransformField& field, const PropertyStyle& style) {
	TransformState& t = transform_;
	const Localization& lang = ctx_.lang;
	ImGui::SetNextItemWidth(-FLT_MIN);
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
	ImGui::BeginDisabled(GroupLocked(group));
	ImGui::PushStyleColor(ImGuiCol_Text, FieldChanged(group, field) ? kChangedColor : ImGui::GetColorU32(ImGuiCol_Text));
	ImGui::InputText((std::string("##") + id).c_str(), &shown, ImGuiInputTextFlags_AutoSelectAll);
	ImGui::PopStyleColor();
	ImGui::EndDisabled();
	const bool deactivated = ImGui::IsItemDeactivated(), edit = ImGui::IsItemDeactivatedAfterEdit();
	if (ImGui::IsItemActive()) {
		t.fieldId = id;
		t.fieldText = shown;
	}
	Tip(style.tip);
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
	const bool tmg = ctx_.session.chart.TMGChartFlag;
	if (!ImGui::CollapsingHeader(EditorUi::Label(lang.Tr("判定枠を動かす"), "jposHeader").c_str(), primary.desired.jpos ? ImGuiTreeNodeFlags_DefaultOpen : 0) || !BeginProperties("##jpos")) { return; }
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
	ImGui::EndTable();
}

void ChartEditor::DrawGradationProperties() {
	TransformState& t = transform_;
	const Localization& lang = ctx_.lang;
	if (!ImGui::CollapsingHeader(EditorUi::Label(lang.Tr("時刻で変わる動き (GRADATION)"), "gradationHeader").c_str(), t.activeGrad >= 0 ? ImGuiTreeNodeFlags_DefaultOpen : 0)) { return; }
	GradationEdit* grad = ActiveGradation();
	bool on = grad != nullptr;
	if (ImGui::Checkbox(EditorUi::Label(lang.Tr("値を時刻で変える"), "gradation").c_str(), &on)) {
		SetTransformGradation(on);
		grad = ActiveGradation();
	}
	Tip(lang.Tr("選んだ音符 (いくつか選んだら、最初から最後まで) の値を、時刻で変える (#GRADATION)。キーを選んで、それぞれの値を決める。キーの時刻は、タイムラインの帯でも動かせる"));
	const TransformEntry* primary = PrimaryEntry();
	if (grad == nullptr) {
		const bool inside = primary != nullptr && std::any_of(primary->locked.begin(), primary->locked.end(), [](bool locked) { return locked; });
		if (inside) { ImGui::TextWrapped("%s", lang.Tr("この音符は、書いてある GRADATION の区間の中です。区間の始めの音符を選ぶと、キーの値を変えられます").c_str()); }
		return;
	}
	if (grad->fromChart) {
		ImGui::TextDisabled("%s", lang.Tr("(譜面に書いてあった GRADATION です)").c_str());
		if (grad->approximate) { ImGui::TextColored(ImVec4(1, 0.7f, 0.4f, 1), "%s", lang.Tr("※ 命令ごとに値の数が違うので、キーの値を見積もりました (適用すると、どの命令も同じ数の値になります)").c_str()); }
	}
	// 区間
	ImGui::TextDisabled("%s", lang.Format("区間: 小節 {0} の {1} 文字目 〜 小節 {2} の {3} 文字目", grad->first.barline, grad->first.slot + 1, grad->last.barline, grad->last.slot + 1).c_str());
	const std::vector<TransformEntry*> picked = PickedEntries();
	if (picked.size() > 1 && picked.back()->key != grad->last) {
		if (ImGui::SmallButton(EditorUi::Label(lang.Tr("終わりを、選んだ音符までにする"), "gradRange").c_str())) {
			grad->last = picked.back()->key;
			grad->lastNote = picked.back()->note;
			TouchTransform();
		}
	}
	GradationSetting& g = grad->setting;
	const double unit = TransformTimeUnit(grad->bpm);
	if (BeginProperties("##grad")) {
		auto name = [](const std::string& text) {
			ImGui::TableNextRow();
			ImGui::TableNextColumn();
			ImGui::AlignTextToFramePadding();
			ImGui::TextUnformatted(text.c_str());
			ImGui::TableNextColumn();
			ImGui::SetNextItemWidth(-FLT_MIN);
		};
		// 進み方・曲線 (区間ごとに決めるなら、動かすキーから次のキーまでのもの)
		const int segments = (int)grad->keys.size() - 1;
		const int segment = std::clamp(t.editKey, 0, segments - 1);
		const bool each = !g.each.empty();
		if (each) { g.each.resize((size_t)segments, g.each.back()); }
		const GradationEase ease = g.EaseOf((size_t)segment);
		int mode = (int)ease.mode, curve = (int)ease.curve;
		auto easeName = [&](const std::string& text) { return each ? lang.Format("{0} ({1}〜{2})", text, segment + 1, segment + 2) : text; };
		name(easeName(lang.Tr("進み方")));
		bool easeChanged = ImGui::Combo("##gradMode", &mode, GradationSetting::ModeNames, (int)std::size(GradationSetting::ModeNames));
		name(easeName(lang.Tr("曲線")));
		easeChanged |= ImGui::Combo("##gradCurve", &curve, GradationSetting::CurveNames, (int)std::size(GradationSetting::CurveNames));
		if (easeChanged) {
			g.SetEase((size_t)segment, GradationEase{ (EaseMode)mode, (EaseCurve)curve });
			TouchTransform();
		}
		if (segments > 1 || each) {
			name(lang.Tr("区間ごとに決める"));
			bool on = each;
			if (ImGui::Checkbox("##gradEach", &on)) {
				g.SetEach(on, (size_t)segments, (size_t)segment);
				TouchTransform();
			}
			Tip(lang.Tr("進み方・曲線を、キーとキーの間ごとに決める (#GRADATION(Set, In~Out, …))。動かすキーから次のキーまでのものを、上の欄で選ぶ"));
		}
		name(lang.Tr("始める (判定の何秒前)"));
		if (ImGui::InputDouble("##gradOffset", &g.offsetSec, unit > 0 ? unit : 0.1, 1, "%.4f")) { TouchTransform(); }
		Tip(lang.Tr("最初の音符の判定の、この秒数だけ前から変わり始める"));
		name(lang.Tr("掛ける秒数"));
		if (ImGui::InputDouble("##gradTime", &g.motionSec, unit > 0 ? unit : 0.1, 1, "%.4f")) {
			g.motionSec = (std::max)(g.motionSec, 0.001);
			TouchTransform();
		}
		if (t.settings.polar) {
			name(lang.Tr("回る数 (反時計回り)"));
			if (ImGui::InputInt("##gradTurns", &g.polarTurns, 1, 1)) { TouchTransform(); }
		}
		// キー
		const int count = (int)grad->keys.size();
		t.editKey = std::clamp(t.editKey, 0, count - 1);
		name(lang.Format("キー {0} の時刻 (%)", t.editKey + 1));
		if (g.times.size() != grad->keys.size()) { g.SpreadTimes(grad->keys.size()); }
		double percent = g.times[(size_t)t.editKey] * 100;
		ImGui::BeginDisabled(t.editKey == 0 || t.editKey == count - 1);
		if (ImGui::InputDouble("##gradKeyTime", &percent, 1, 10, "%.3f")) {
			g.times[(size_t)t.editKey] = std::clamp(percent / 100, g.times[(size_t)t.editKey - 1], g.times[(size_t)t.editKey + 1]);
			TouchTransform();
		}
		ImGui::EndDisabled();
		Tip(lang.Tr("掛ける秒数の中の、このキーの時刻 (等しい間隔でなければ、#GRADATION(Set, …) の 6 つ目に書く)。タイムラインの帯のひし形をドラッグしても動かせる"));
		ImGui::EndTable();
	}
	if (ImGui::SmallButton(EditorUi::Label(lang.Tr("キーを足す"), "addKey").c_str())) { AddGradationKey(*grad, -1); }
	Tip(lang.Tr("選んでいるキーの後ろに、キーを足す (値は、その時刻の値)"));
	ImGui::SameLine();
	ImGui::BeginDisabled(t.editKey == 0 || t.editKey == (int)grad->keys.size() - 1);
	if (ImGui::SmallButton(EditorUi::Label(lang.Tr("このキーを消す"), "removeKey").c_str())) { RemoveGradationKey(*grad, t.editKey); }
	ImGui::EndDisabled();
	ImGui::SameLine();
	ImGui::BeginDisabled(g.EvenTimes());
	if (ImGui::SmallButton(EditorUi::Label(lang.Tr("等しい間隔に"), "evenKeys").c_str())) {
		g.SpreadTimes(grad->keys.size());
		TouchTransform();
	}
	ImGui::EndDisabled();
	// 値の変わり方のグラフ
	ImGui::SetNextItemWidth(-FLT_MIN);
	const int shown = ShownGradField(*grad);
	if (ImGui::BeginCombo("##gradField", lang.Tr(GradFieldLabel(shown)).c_str())) {
		for (int i = 0; i < GradFieldCount(); ++i) {
			if (ImGui::Selectable((lang.Tr(GradFieldLabel(i)) + "###gradField" + std::to_string(i)).c_str(), i == shown)) { t.gradField = i; }
		}
		ImGui::EndCombo();
	}
	const float width = (std::max)(ImGui::GetContentRegionAvail().x, 40.0f), height = ImGui::GetFontSize() * 7;
	const ImVec2 p0 = ImGui::GetCursorScreenPos(), p1(p0.x + width, p0.y + height);
	ImGui::InvisibleButton("##gradGraph", ImVec2(width, height));
	ImDrawList* draw = ImGui::GetWindowDrawList();
	draw->AddRectFilled(p0, p1, EditorDraw::Background);
	const double start = grad->KeyTime(0), end = grad->KeyTime(grad->keys.size() - 1);
	DrawGradationCurve(*grad, shown, p0, p1, start, end);
	const double now = ctx_.session.chart.NowTime;
	if (end > start && now >= start && now <= end) {
		const float x = p0.x + (float)((now - start) / (end - start)) * width;
		draw->AddLine(ImVec2(x, p0.y), ImVec2(x, p1.y), EditorDraw::PlayheadColor);
	}
	if (ImGui::IsItemHovered() && end > start) {
		const double at = start + (ImGui::GetIO().MousePos.x - p0.x) / width * (end - start);
		ImGui::SetTooltip("%s", lang.Format("{0} 秒: {1}", EditorUi::Seconds(at - ctx_.session.chart.BlankTime), NumberParse::ToTrimmed(GradFieldValue(shown, grad->ValueAt(at)), 4)).c_str());
	}
}

// GRADATION の値の線 (p0〜p1 に、時刻 start〜end の分を描く) とキー
void ChartEditor::DrawGradationCurve(const GradationEdit& grad, int field, const ImVec2& p0, const ImVec2& p1, double start, double end) const {
	ImDrawList* draw = ImGui::GetWindowDrawList();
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
	std::vector<ImVec2> points;
	for (int i = 0; i <= kSamples; ++i) { points.emplace_back(p0.x + (p1.x - p0.x) * (float)i / kSamples, y(values[(size_t)i])); }
	draw->AddPolyline(points.data(), (int)points.size(), IM_COL32(120, 220, 220, 230), 0, 1.5f);
	for (size_t k = 0; k < grad.keys.size(); ++k) {
		const float x = p0.x + (float)((grad.KeyTime(k) - start) / (end - start)) * (p1.x - p0.x);
		draw->AddCircleFilled(ImVec2(x, y(GradFieldValue(field, grad.keys[k]))), 3.5f, (int)k == transform_.editKey ? IM_COL32(255, 210, 60, 255) : IM_COL32(255, 255, 255, 220));
	}
}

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
	const NoteTransform value = grad.ValueAt(grad.KeyTime(0) + grad.setting.motionSec * rate);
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
	grad.keys.erase(grad.keys.begin() + key);
	if ((int)grad.setting.times.size() > key) { grad.setting.times.erase(grad.setting.times.begin() + key); }
	if ((int)grad.setting.each.size() > key) { grad.setting.each.erase(grad.setting.each.begin() + key); } // (前の区間を、次のキーまで延ばす)
	if (even) { grad.setting.SpreadTimes(grad.keys.size()); }
	transform_.editKey = (std::min)(transform_.editKey, (int)grad.keys.size() - 1);
	TouchTransform();
}

void ChartEditor::DrawTempoProperties(const TransformEntry& primary) {
	const Localization& lang = ctx_.lang;
	const bool tmg = ctx_.session.chart.TMGChartFlag;
	const bool changed = GroupChanged(Group::Bpm) || GroupChanged(Group::HiSpeed) || GroupChanged(Group::Measure);
	if (!ImGui::CollapsingHeader(EditorUi::Label(lang.Tr("BPM・拍子"), "tempoHeader").c_str(), changed ? ImGuiTreeNodeFlags_DefaultOpen : 0) || !BeginProperties("##tempo")) { return; }
	PropertyStyle style;
	style.digits = 6;
	style.enabled = ctx_.config.ConstantBPM == 0;
	style.tip = style.enabled ? lang.Tr("#BPMCHANGE (この音符から後ろの時刻も変わる)") : lang.Tr("設定の ConstantBPM で、BPM が決まっています");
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
	ImGui::EndTable();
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
		const double scale = writer.addScroll != 0 ? writer.addScroll : 1;
		if (writer.tmg) { return Line(writer, "#SCROLL", { Pair(a.scrollX / scale, b.scrollX / scale), Pair(0.0 - a.scrollY, 0.0 - b.scrollY) }); }
		const double sign = writer.imagDown ? 1 : -1;
		const std::string imag = Pair(a.scrollY * sign + 0.0, b.scrollY * sign + 0.0);
		return "#SCROLL " + Pair(a.scrollX / scale, b.scrollX / scale) + (imag.starts_with('-') ? "" : "+") + imag + "i";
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
		if (!writer.tmg) { return Line(writer, "#JPOSSCROLL", { Pair(a.jposSec, b.jposSec), Pair(std::abs(a.jposX), std::abs(b.jposX)), "1" }); }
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
	const bool tmg = ctx_.session.chart.TMGChartFlag;
	const std::vector<TransformEntry*> picked = PickedEntries();
	// (1 つだけ選んでいるときは、変える相手が無いので出さない)
	if (picked.size() < 2 && ActiveGradation() == nullptr) { return; }
	ImGui::SetNextItemOpen(s.lerpOpen);
	if (const bool open = ImGui::CollapsingHeader(EditorUi::Label(lang.Tr("命令を少しずつ変える (Lerp)"), "lerpHeader").c_str()); open != s.lerpOpen) {
		s.lerpOpen = open;
		ImGui::MarkIniSettingsDirty();
	}
	if (!s.lerpOpen) { return; }
	// (選び直したら、進み方を変えても、前に選んでいたものは変え直さない)
	if (t.lerpPicks != t.picks) { t.lerpApplied = false; }
	ImGui::SetNextItemWidth(-FLT_MIN);
	if (ImGui::BeginCombo("##lerpTemplate", lang.Tr("命令を入れる...").c_str())) {
		for (int i = 0; i < (int)std::size(kLerpTemplates); ++i) {
			if (kLerpTemplates[i].tmg && !tmg) { continue; }
			if (ImGui::Selectable((lang.Tr(kLerpTemplates[i].label) + "###lerpTemplate" + std::to_string(i)).c_str())) { InsertLerpTemplate(i); }
		}
		ImGui::EndCombo();
	}
	Tip(lang.Tr("選んだ始めの音符と、選んだものの次の音符の今の値で、命令を入れる。値を書き換えて「変える」を押す"));
	const bool typed = ImGui::InputTextMultiline("##lerpText", &t.lerpText, ImVec2(-FLT_MIN, ImGui::GetTextLineHeight() * 4 + ImGui::GetStyle().FramePadding.y * 2));
	if (typed) { t.lerpApplied = false; }
	Tip(lang.Tr("1 行に 1 つの命令 (どの命令でもよい)。変えたい値を 1~2 (1~3~2 のように並べてもよい) と書くと、選んだ音符の始めから終わりへ少しずつ変える (終わりの値になるのは、選んだものの次の音符の時刻)"));
	bool again = false;
	ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.45f);
	again |= ImGui::Combo("##lerpTextMode", &s.lerpMode, GradationSetting::ModeNames, (int)std::size(GradationSetting::ModeNames));
	ImGui::SameLine(0, 4);
	ImGui::SetNextItemWidth(-FLT_MIN);
	again |= ImGui::Combo("##lerpTextCurve", &s.lerpCurve, GradationSetting::CurveNames, (int)std::size(GradationSetting::CurveNames));
	again |= ImGui::Checkbox(EditorUi::Label(lang.Tr("時刻で割り振る"), "lerpTextTime").c_str(), &s.lerpByTime);
	Tip(lang.Tr("音符の時刻に合わせて、始めから終わりまでの値を割り振る (入れなければ、順番で等しく)"));
	again |= DrawLerpEndCheck("lerpTextEnd");
	if (again) { ImGui::MarkIniSettingsDirty(); }
	// 曲線と、選んだ音符の割合
	const float width = (std::max)(ImGui::GetContentRegionAvail().x, 40.0f), height = ImGui::GetFontSize() * 4;
	const ImVec2 p0 = ImGui::GetCursorScreenPos(), p1(p0.x + width, p0.y + height);
	ImGui::Dummy(ImVec2(width, height));
	ImDrawList* draw = ImGui::GetWindowDrawList();
	draw->AddRectFilled(p0, p1, EditorDraw::Background);
	auto at = [&](double rate) {
		const double eased = rate <= 0 ? 0 : rate >= 1 ? 1 : Easing::Rate(rate, (EaseMode)s.lerpMode, (EaseCurve)s.lerpCurve);
		return ImVec2(p0.x + 6 + (float)rate * (width - 12), p1.y - 8 - (float)eased * (height - 16));
	};
	draw->PushClipRect(p0, p1, true);
	std::vector<ImVec2> points;
	for (int i = 0; i <= 60; ++i) { points.push_back(at(i / 60.0)); }
	draw->AddPolyline(points.data(), (int)points.size(), IM_COL32(120, 220, 220, 230), 0, 1.5f);
	if (ActiveGradation() == nullptr && picked.size() > 1) {
		for (const double rate : TransformRates(picked)) { draw->AddCircleFilled(at(rate), 3, IM_COL32(255, 210, 90, 255)); }
		// (選んだものの次。終わりの値も書くなら塗る)
		if (s.lerpEnd && TransformAfter(picked)) { draw->AddCircleFilled(at(1), 3, IM_COL32(120, 220, 120, 255)); }
		else { draw->AddCircle(at(1), 3, IM_COL32(255, 210, 90, 160)); }
	}
	draw->PopClipRect();
	ImGui::BeginDisabled(Text::Trim(t.lerpText).empty());
	const bool pressed = ImGui::Button(EditorUi::Label(lang.Tr("変える"), "lerpTextApply").c_str());
	ImGui::EndDisabled();
	Tip(lang.Tr("選んだ音符の値を変える (まだ書かない。変えた後に進み方・曲線を変えると、変え直す)"));
	if (pressed || (again && t.lerpApplied)) {
		t.lerpApplied = ApplyLerpText();
		t.lerpPicks = t.picks;
	}
	ImGui::SameLine();
	if (ImGui::Button(EditorUi::Label(lang.Tr("消す"), "lerpTextClear").c_str())) {
		t.lerpText.clear();
		t.lerpError.clear();
		t.lerpApplied = false;
	}
	if (!t.lerpError.empty()) {
		ImGui::PushTextWrapPos(0);
		ImGui::TextColored(ImVec4(1, 0.6f, 0.4f, 1), "%s", t.lerpError.c_str());
		ImGui::PopTextWrapPos();
	}
}

// 音符に足す命令 (値として持っていないもの)
void ChartEditor::DrawExtraProperties(const TransformEntry& primary) {
	const Localization& lang = ctx_.lang;
	if (primary.extra.empty() || !ImGui::CollapsingHeader(EditorUi::Label(lang.Tr("足す命令 (元には戻さない)"), "extraHeader").c_str(), ImGuiTreeNodeFlags_DefaultOpen)) { return; }
	std::string removed;
	for (const std::string& line : primary.extra) {
		ImGui::PushID(line.c_str());
		if (ImGui::SmallButton("x")) { removed = NoteEditing::CommandNameOf(line); }
		Tip(lang.Tr("選んだ音符から、この命令を取り除く"));
		ImGui::PopID();
		ImGui::SameLine();
		ImGui::TextUnformatted(line.c_str());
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
	const bool changed = ImGui::Checkbox(EditorUi::Label(lang.Tr("次の音符に、終わりの値も書く"), id).c_str(), &transform_.settings.lerpEnd);
	if (changed) { ImGui::MarkIniSettingsDirty(); }
	Tip(lang.Tr("選んだものの次の音符の前に、終わりの値の命令を書く (入れなければ、次の音符は変えない。次の音符が無ければ書かない)"));
	return changed;
}

void ChartEditor::DrawLerpPopup() {
	TransformState& t = transform_;
	TransformSettings& s = t.settings;
	const Localization& lang = ctx_.lang;
	if (t.lerpOpen) {
		ImGui::OpenPopup("##lerp");
		t.lerpOpen = false;
	}
	if (!ImGui::BeginPopup("##lerp")) { return; }
	ImGui::TextUnformatted(lang.Format("{0}: 始めから終わりへ少しずつ", t.lerpLabel).c_str());
	ImGui::InputDouble(EditorUi::Label(lang.Tr("始めの値"), "lerpFrom").c_str(), &t.lerpFrom, 0, 0, "%.6g");
	ImGui::InputDouble(EditorUi::Label(lang.Tr("終わりの値"), "lerpTo").c_str(), &t.lerpTo, 0, 0, "%.6g");
	Tip(lang.Tr("選んだものの次の音符の時刻での値 (選んだ音符は、その手前まで)"));
	ImGui::Combo(EditorUi::Label(lang.Tr("進み方"), "lerpMode").c_str(), &s.lerpMode, GradationSetting::ModeNames, (int)std::size(GradationSetting::ModeNames));
	ImGui::Combo(EditorUi::Label(lang.Tr("曲線"), "lerpCurve").c_str(), &s.lerpCurve, GradationSetting::CurveNames, (int)std::size(GradationSetting::CurveNames));
	ImGui::Checkbox(EditorUi::Label(lang.Tr("時刻で割り振る"), "lerpByTime").c_str(), &s.lerpByTime);
	DrawLerpEndCheck("lerpEnd");
	if (ImGui::Button(EditorUi::Label(lang.Tr("変える"), "lerpApply").c_str())) {
		LerpTransformField(t.lerpField, t.lerpFrom, t.lerpTo);
		ImGui::CloseCurrentPopup();
	}
	ImGui::EndPopup();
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
	}
	// (譜面を読み直した・入れ替えた直後は、前の譜面の番号が残っていることがある。一覧の途中の行を飛ばすと、一覧の高さが合わなくなるので先に除く)
	int noteCount = 0;
	cd.ForEachNoteList([&](const auto& notes) { noteCount = (int)notes.size(); });
	std::erase_if(items, [noteCount](const NearbyQuery::Item& item) { return item.note < 0 || item.note >= noteCount; });
	ImGui::AlignTextToFramePadding();
	ImGui::TextUnformatted((nearbyQuery_.answered ? lang.Format("近くに {0} 個", (int)items.size()) : lang.Format("出ているもの {0} 個", (int)items.size())).c_str());
	ImGui::SameLine();
	ImGui::SetNextItemWidth(ImGui::GetFontSize() * 4);
	if (ImGui::InputDouble("##nearbyRadius", &t.settings.nearbyRadius, 0, 0, "%.0f px")) {
		t.settings.nearbyRadius = std::clamp(t.settings.nearbyRadius, 1.0, 2000.0);
		ImGui::MarkIniSettingsDirty();
		if (nearbyQuery_.answered) { AskNearby(nearbyQuery_.x, nearbyQuery_.y); }
	}
	Tip(lang.Tr("近くとみなす半径 (px)。トランスフォームの画面を右クリックした位置から探す"));
	ImGui::SameLine();
	ImGui::BeginDisabled(!usable || items.empty());
	if (ImGui::SmallButton(EditorUi::Label(lang.Tr("全部選ぶ"), "pickNearby").c_str())) {
		std::vector<int> lives;
		for (const NearbyQuery::Item& item : items) { lives.push_back(item.note); }
		PickTransformNotes(lives, ImGui::GetIO().KeyCtrl);
	}
	ImGui::EndDisabled();
	if (nearbyQuery_.answered) {
		ImGui::SameLine();
		if (ImGui::SmallButton(EditorUi::Label(lang.Tr("位置をやめる"), "clearNearby").c_str())) { nearbyQuery_ = NearbyQuery(); }
		Tip(lang.Tr("決めた位置をやめて、今出ているものを並べる"));
	}
	const NoteLocator locator = LiveLocator();
	constexpr ImGuiTableFlags flags = ImGuiTableFlags_RowBg | ImGuiTableFlags_ScrollY | ImGuiTableFlags_BordersInnerV | ImGuiTableFlags_SizingStretchProp;
	if (!ImGui::BeginTable("##nearby", 4, flags, ImVec2(0, height))) { return; }
	ImGui::TableSetupScrollFreeze(0, 1);
	ImGui::TableSetupColumn(lang.Tr("小節:文字").c_str(), ImGuiTableColumnFlags_WidthStretch, 2.0f);
	ImGui::TableSetupColumn(lang.Tr("行").c_str(), ImGuiTableColumnFlags_WidthStretch, 0.7f);
	ImGui::TableSetupColumn(lang.Tr("判定まで").c_str(), ImGuiTableColumnFlags_WidthStretch, 1.2f);
	ImGui::TableSetupColumn(lang.Tr("距離").c_str(), ImGuiTableColumnFlags_WidthStretch, 0.9f);
	ImGui::TableHeadersRow();
	int clicked = -1;
	cd.ForEachNoteList([&](const auto& notes) {
		ImGuiListClipper clipper;
		clipper.Begin((int)items.size());
		while (clipper.Step()) {
			for (int row = clipper.DisplayStart; row < clipper.DisplayEnd; ++row) {
				const NearbyQuery::Item& item = items[(size_t)row];
				const auto& note = notes[(size_t)item.note];
				ImGui::TableNextRow();
				ImGui::TableNextColumn();
				ImGui::PushID(item.note);
				if (!item.drawn) { ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled)); }
				int barline = 0, slot = 0;
				ChartSourceMap::Slot at;
				const bool placed = locator.SlotOf(notes, (size_t)item.note, barline, slot);
				const std::string text = (placed ? std::to_string(barline) + ":" + std::to_string(slot + 1) + "  " : std::string()) + TransformTypeName(note.Type) + (item.drawn ? "" : " " + lang.Tr("(出ていない)"));
				if (ImGui::Selectable(text.c_str(), IsPickedLive(item.note), ImGuiSelectableFlags_SpanAllColumns | ImGuiSelectableFlags_NoAutoClosePopups) && usable) { clicked = row; }
				if (ImGui::IsItemHovered()) {
					t.hoverLive = item.note;
					ImGui::SetTooltip("%s", (DescribeLive(item.note) + (item.drawn ? "" : "\n" + lang.Tr("今は出ていません (見える区間の外か、描く範囲の外)"))).c_str());
				}
				if (!item.drawn) { ImGui::PopStyleColor(); }
				ImGui::PopID();
				ImGui::TableNextColumn();
				if (placed && BaseLocator().Position(barline, slot, at)) { ImGui::TextDisabled("%s", ChartLineLabel(mapSource_, at.line).c_str()); }
				ImGui::TableNextColumn();
				ImGui::TextUnformatted(lang.Format("{0} 秒", NumberParse::ToTrimmed(note.AbsTime - cd.NowTime, 3)).c_str());
				ImGui::TableNextColumn();
				if (nearbyQuery_.answered) { ImGui::TextDisabled("%.0f px", item.distance); }
			}
		}
	});
	ImGui::EndTable();
	if (clicked >= 0) { PickNearbyRow(items, clicked); }
}

// 一覧の行をクリックした: 選び直す。Ctrl で足す・外す、Shift でそこまでをまとめて (Ctrl + Shift なら足す)
void ChartEditor::PickNearbyRow(const std::vector<NearbyQuery::Item>& items, int row) {
	const TransformState& t = transform_;
	const ImGuiIO& io = ImGui::GetIO();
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
	if (io.KeyShift && !t.picks.empty()) {
		// 始まり: Shift を押さずに最後にクリックしたもの (外した・ほかで選び直したなら、最後に選んだもの)
		const bool kept = std::find(t.picks.begin(), t.picks.end(), nearbyAnchor_) != t.picks.end();
		const TransformKey anchor = kept ? nearbyAnchor_ : t.picks.back();
		const auto start = std::find_if(items.begin(), items.end(), [&](const NearbyQuery::Item& item) { return keyOf(item.note) == anchor; });
		if (start != items.end()) {
			nearbyAnchor_ = anchor;
			const int from = (int)(start - items.begin());
			std::vector<int> lives;
			for (int i = (std::min)(from, row); i <= (std::max)(from, row); ++i) { lives.push_back(items[(size_t)i].note); }
			PickTransformNotes(lives, io.KeyCtrl, live);
			return;
		}
	}
	PickTransformNote(live, io.KeyCtrl);
	if (const std::optional<TransformKey> key = keyOf(live)) { nearbyAnchor_ = *key; }
}

void ChartEditor::DrawNearbyPanel() {
	DockBesideOnFirstUse(Panel::Inspector);
	if (!ImGui::Begin(EditorUi::PanelWindowName(ctx_.lang, Panel::Nearby).c_str(), &panelOpen_[(size_t)Panel::Nearby])) {
		ImGui::End();
		return;
	}
	if (ImGui::IsWindowFocused(ImGuiFocusedFlags_RootAndChildWindows)) { transform_.focusedNow = true; }
	if (!ctx_.scene.Is(SceneId::Playing) || ctx_.session.chart.BarlineDatas.empty()) { ImGui::TextDisabled("%s", ctx_.lang.Tr("譜面を読み込んでいません").c_str()); }
	else { DrawNearbyList(0); }
	ImGui::End();
}

// ------------------------------------------------------------
// 書く行の差分
// ------------------------------------------------------------

void ChartEditor::DrawDiffRows(const TransformOutput& output) {
	const Localization& lang = ctx_.lang;
	if (output.diff.empty()) {
		ImGui::TextDisabled("%s", lang.Tr("(変えた値がありません)").c_str());
		return;
	}
	ImDrawList* draw = ImGui::GetWindowDrawList();
	const float lineHeight = ImGui::GetTextLineHeightWithSpacing();
	const float numberWidth = ImGui::CalcTextSize("000000").x;
	ImGuiListClipper clipper;
	clipper.Begin((int)output.diff.size(), lineHeight);
	while (clipper.Step()) {
		for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i) {
			const LineDiff::Row& row = output.diff[(size_t)i];
			const ImVec2 at = ImGui::GetCursorScreenPos();
			const ImVec2 to(at.x + (std::max)(ImGui::GetContentRegionAvail().x, 1.0f), at.y + lineHeight);
			ImU32 color = EditorDraw::DimTextColor;
			const char* mark = " ";
			if (row.kind == LineDiff::Kind::Added) {
				draw->AddRectFilled(at, to, IM_COL32(30, 80, 40, 120));
				color = IM_COL32(150, 230, 160, 255);
				mark = "+";
			}
			else if (row.kind == LineDiff::Kind::Removed) {
				draw->AddRectFilled(at, to, IM_COL32(100, 30, 30, 120));
				color = IM_COL32(255, 150, 150, 255);
				mark = "-";
			}
			ImGui::PushID(i);
			ImGui::InvisibleButton("##row", ImVec2((std::max)(to.x - at.x, 1.0f), lineHeight));
			// クリック: テキストのその行へ (足す行は、その後ろの元の行)
			if (ImGui::IsItemClicked()) {
				int line = row.oldLine;
				for (size_t k = (size_t)i; line < 0 && k < output.diff.size(); ++k) { line = output.diff[k].oldLine; }
				if (line >= 0) { JumpToChartLine(mapSource_, line); }
			}
			ImGui::PopID();
			if (row.kind == LineDiff::Kind::Gap) {
				draw->AddText(ImVec2(at.x + numberWidth, at.y), color, "...");
				continue;
			}
			const int number = row.kind == LineDiff::Kind::Removed ? row.oldLine : row.newLine;
			draw->AddText(ImVec2(at.x, at.y), EditorDraw::DimTextColor, std::to_string(number + 1).c_str());
			draw->AddText(ImVec2(at.x + numberWidth, at.y), color, mark);
			draw->AddText(ImVec2(at.x + numberWidth + ImGui::GetFontSize(), at.y), color, row.text.c_str());
		}
	}
}

void ChartEditor::DrawDiffPanel() {
	DockBesideOnFirstUse(Panel::Inspector);
	if (!ImGui::Begin(EditorUi::PanelWindowName(ctx_.lang, Panel::Diff).c_str(), &panelOpen_[(size_t)Panel::Diff])) {
		ImGui::End();
		return;
	}
	const Localization& lang = ctx_.lang;
	if (!ctx_.scene.Is(SceneId::Playing) || ctx_.session.chart.BarlineDatas.empty()) { ImGui::TextDisabled("%s", lang.Tr("譜面を読み込んでいません").c_str()); }
	else {
		const TransformOutput& output = TransformResult();
		if (output.error == NoteEditing::Error::TextChanged) { ImGui::TextDisabled("%s", lang.Tr("譜面の文が読み込んだときと違うので、書き換えられません").c_str()); }
		else {
			if (!output.diff.empty()) { ImGui::TextDisabled("%s", lang.Format("適用すると、{0} か所に命令を書きます (クリックでテキストのその行へ)", output.notes).c_str()); }
			if (ImGui::BeginChild("##diffRows")) { DrawDiffRows(output); }
			ImGui::EndChild();
		}
	}
	ImGui::End();
}

// ------------------------------------------------------------
// 設定 (プリファレンス・スナップの窓)
// ------------------------------------------------------------

void ChartEditor::DrawTransformSettings() {
	TransformState& t = transform_;
	TransformSettings& s = t.settings;
	const Localization& lang = ctx_.lang;
	bool changed = false;
	auto row = [](const std::string& label) {
		ImGui::AlignTextToFramePadding();
		ImGui::TextUnformatted(label.c_str());
		ImGui::SameLine(ImGui::GetFontSize() * 17);
		ImGui::SetNextItemWidth(ImGui::GetFontSize() * 8);
	};
	auto number = [&](const std::string& label, const char* id, double& value, double step, const char* format, double low, double high, const std::string& tip = {}) {
		row(label);
		if (ImGui::InputDouble(id, &value, step, step * 10, format)) {
			value = std::clamp(value, low, high);
			changed = true;
		}
		Tip(tip);
	};
	ImGui::SeparatorText(lang.Tr("スナップ (0 なら合わせない)").c_str());
	number(lang.Tr("座標 (px)"), "##setPos", s.positionSnap, 1, "%.1f", 0, 1000);
	row(lang.Tr("座標の原点"));
	const std::string grids[] = { lang.Tr("判定枠"), lang.Tr("画面の左上"), lang.Tr("画面の真ん中"), lang.Tr("操作の起点") };
	if (ImGui::BeginCombo("##setGrid", grids[(size_t)std::clamp(s.grid, 0, 3)].c_str())) {
		for (int i = 0; i < 4; ++i) {
			if (ImGui::Selectable((grids[(size_t)i] + "###grid" + std::to_string(i)).c_str(), s.grid == i)) {
				s.grid = i;
				changed = true;
			}
		}
		ImGui::EndCombo();
	}
	Tip(lang.Tr("座標の刻みを数え始める点 (画面の格子も、ここから引く)"));
	number(lang.Tr("スクロール (複素数)"), "##setScroll", s.scrollSnap, 0.1, "%.3f", 0, 100);
	number(lang.Tr("スクロール (極座標の半径)"), "##setRadius", s.radiusSnap, 0.1, "%.3f", 0, 100);
	number(lang.Tr("角度 (度)"), "##setAngle", s.angleSnap, 5, "%.2f", 0, 360);
	number(lang.Tr("大きさ"), "##setSize", s.sizeSnap, 0.1, "%.3f", 0, 10);
	changed |= ImGui::Checkbox(EditorUi::Label(lang.Tr("秒数を、小節の比で合わせる"), "setTimeMeasure").c_str(), &s.timeByMeasure);
	Tip(lang.Tr("秒数を 1 小節 (240 ÷ BPM 秒) の何分のいくつかに合わせて、.tmg では式 (240/BPM*k/分割数) で書く"));
	if (s.timeByMeasure) {
		number(lang.Tr("BPM (0 なら音符の BPM)"), "##setTimeBpm", s.timeBpm, 1, "%.2f", 0, 100000);
		row(lang.Tr("1 小節の分割数"));
		if (ImGui::InputInt("##setTimeDivision", &s.timeDivision, 1, 4)) {
			s.timeDivision = std::clamp(s.timeDivision, 1, 9600);
			changed = true;
		}
	}
	else { number(lang.Tr("秒数 (秒)"), "##setTime", s.timeSnap, 0.05, "%.3f", 0, 60); }
	ImGui::SeparatorText(lang.Tr("画面").c_str());
	number(lang.Tr("コマ送り (1 秒のコマ数)"), "##setFrame", s.frameRate, 1, "%.2f", 1, 1000);
	number(lang.Tr("向きの矢印の先 (秒前)"), "##setLead", s.leadSec, 0.1, "%.3f", 0.001, 60);
	number(lang.Tr("近くのものの半径 (px)"), "##setNearby", s.nearbyRadius, 5, "%.0f", 1, 2000);
	ImGui::SeparatorText(lang.Tr("書く").c_str());
	changed |= ImGui::Checkbox(EditorUi::Label(lang.Tr("変えている値を、すぐゲームに映す"), "setLive").c_str(), &s.livePreview);
	Tip(lang.Tr("変えるたびに、書いた後の譜面を裏で読んで、ゲームに映す。重い譜面で遅いときは外す"));
	changed |= ImGui::Checkbox(EditorUi::Label(lang.Tr("適用の前に、書く行 (差分) を確かめる"), "setConfirm").c_str(), &s.confirmDiff);
	Tip(lang.Tr("入れると、適用する前に、書く行をテキストの差分で見せて確かめる。パネル「書く行の差分」(表示メニュー) でもいつも見られる"));
	changed |= ImGui::Checkbox(EditorUi::Label(lang.Tr("変えた値を、後ろの音符にも続ける"), "setCarry").c_str(), &s.carryAll);
	if (changed) { ImGui::MarkIniSettingsDirty(); }
}

} // namespace tmg

#endif
