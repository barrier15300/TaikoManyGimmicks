// 譜面エディター: トランスフォームの、値を変えるところ (選ぶ・変える・戻す・命令を書く・ゲームに映す)
//
// 選んだ音符・値を変えた音符 (TransformEntry) ごとに、譜面に書いてある値と、変えた値を持つ (ほかの音符を選んでも、変えた値は残る)。
// 変えた値は、命令の行にして文に入れる (NoteEditing::InsertCommands)。書くのは「適用」のときで、それまでは、書いた後の文を裏で読み、
// ゲームの譜面と入れ替えて映す (TransformPreview。入れ替えるのは PlayingScene)。ゲームが描いた結果をそのまま見ながら動かせる。
// 適用したとき、映している譜面が書いた文のものなら、そのまま使う (読み直さない)
#include "EditorUi/ChartEditor.h"
#include "App/ChartSetup.h"
#include "App/GameContext.h"
#include "Chart/ChartLint.h"
#include "Chart/ChartSource.h"
#include "EditorUi/ChartEditorUi.h"
#include "Editor/CommandLerp.h"
#include "Editor/LineFlows.h"
#include "Editor/NoteLocator.h"
#include "Chart/ChartSyntax.h"
#include "Util/Formula.h"
#include "Util/NumberParse.h"
#include "Util/Text.h"
#include "Util/WorkerThread.h"

#if TMG_EDITOR

namespace tmg {

using Group = NoteTransform::Group;

namespace {

// 音符 notes[index] (notes は譜面 chart のノーツの配列) が GRADATION の区間の中なら、その GRADATION で変わるまとまり
NoteTransform::GroupMask MovingAt(const std::vector<TMGNoteData>& notes, size_t index, const ChartData& chart) {
	for (size_t i = index + 1; i-- > 0;) {
		const GradationType flag = chart.GradationFlagOf(notes[i]);
		if (flag == GradationType::End) { break; }
		if (flag == GradationType::Start) { return GradationRead::Of(chart, i, NoteTransform::Of(notes, i, chart)).moving; }
	}
	return {};
}
NoteTransform::GroupMask MovingAt(const std::vector<TJANoteData>&, size_t, const ChartData&) { return {}; }

// 元の値に戻すときの書き方: スクロールは、その音符に書いてあった形 (複素数・極座標) で
TransformWriter RestoreFormat(TransformWriter writer, const TMGNoteData& note) {
	writer.polar = note.ScrollPolarFlag;
	if (note.ScrollPolarFlag && note.ScrollDivValue > 0) { writer.polarDiv = note.ScrollDivValue; }
	return writer;
}
TransformWriter RestoreFormat(const TransformWriter& writer, const TJANoteData&) { return writer; }

} // namespace

// ------------------------------------------------------------
// 設定・値
// ------------------------------------------------------------

std::string TransformSettings::Write() const {
	std::string text;
	auto put = [&text](const char* name, double value) { text += std::string(name) + "=" + NumberParse::ToString(value) + "\n"; };
	put("GameScreen", gameScreen);
	put("PositionSnap", positionSnap);
	put("Grid", grid);
	put("ScrollSnap", scrollSnap);
	put("RadiusSnap", radiusSnap);
	put("AngleSnap", angleSnap);
	put("SizeSnap", sizeSnap);
	put("TimeSnap", timeSnap);
	put("TimeByMeasure", timeByMeasure);
	put("TimeBpm", timeBpm);
	put("TimeDivision", timeDivision);
	put("Polar", polar);
	put("PolarDiv", polarDiv);
	put("ScrollByPosition", scrollByPosition);
	put("LerpOpen", lerpOpen);
	put("LerpEnd", lerpEnd);
	put("Lead", leadSec);
	put("RotatePosition", rotatePosition);
	put("RotateScroll", rotateScroll);
	put("ScalePosition", scalePosition);
	put("SpanByTime", spanByTime);
	put("LerpMode", (int)lerpEase.mode);
	put("LerpCurve", (int)lerpEase.curve);
	put("LerpByTime", lerpByTime);
	put("CarryAfter", carryAll); // (前の "CarryAll" は、既定が逆だったので読まない)
	put("ConfirmDiff", confirmDiff);
	put("LivePreview", livePreview);
	put("FrameRate", frameRate);
	put("NearbyRadius", nearbyRadius);
	put("Tool", (int)tool);
	put("Combine", (int)combine);
	put("Pivot", (int)pivot);
	put("PivotX", pivotX);
	put("PivotY", pivotY);
	return text;
}

void TransformSettings::Read(std::string_view name, double value) {
	auto in = [&](const char* key) { return name == key; };
	auto choice = [value](int count) { return std::clamp((int)value, 0, count - 1); };
	if (in("GameScreen")) { gameScreen = value != 0; }
	if (in("PositionSnap")) { positionSnap = std::clamp(value, 0.0, 1000.0); }
	if (in("Grid")) { grid = choice(4); }
	if (in("ScrollSnap")) { scrollSnap = std::clamp(value, 0.0, 100.0); }
	if (in("RadiusSnap")) { radiusSnap = std::clamp(value, 0.0, 100.0); }
	if (in("AngleSnap")) { angleSnap = std::clamp(value, 0.0, 360.0); }
	if (in("SizeSnap")) { sizeSnap = std::clamp(value, 0.0, 10.0); }
	if (in("TimeSnap")) { timeSnap = std::clamp(value, 0.0, 60.0); }
	if (in("TimeByMeasure")) { timeByMeasure = value != 0; }
	if (in("TimeBpm")) { timeBpm = (std::max)(value, 0.0); }
	if (in("TimeDivision")) { timeDivision = std::clamp((int)value, 1, 9600); }
	if (in("Polar")) { polar = value != 0; }
	if (in("PolarDiv")) { polarDiv = value > 0 ? value : 360; }
	if (in("ScrollByPosition")) { scrollByPosition = value != 0; }
	if (in("LerpOpen")) { lerpOpen = value != 0; }
	if (in("LerpEnd")) { lerpEnd = value != 0; }
	if (in("Lead")) { leadSec = std::clamp(value, 0.001, 60.0); }
	if (in("RotatePosition")) { rotatePosition = value != 0; }
	if (in("RotateScroll")) { rotateScroll = value != 0; }
	if (in("ScalePosition")) { scalePosition = value != 0; }
	if (in("SpanByTime")) { spanByTime = value != 0; }
	if (in("LerpMode")) { lerpEase.mode = (EaseMode)choice((int)std::size(GradationSetting::ModeNames)); }
	if (in("LerpCurve")) { lerpEase.curve = (EaseCurve)choice((int)std::size(GradationSetting::CurveNames)); }
	if (in("LerpByTime")) { lerpByTime = value != 0; }
	if (in("CarryAfter")) { carryAll = value != 0; }
	if (in("ConfirmDiff")) { confirmDiff = value != 0; }
	if (in("LivePreview")) { livePreview = value != 0; }
	if (in("FrameRate")) { frameRate = std::clamp(value, 1.0, 1000.0); }
	if (in("NearbyRadius")) { nearbyRadius = std::clamp(value, 1.0, 2000.0); }
	if (in("Tool")) { tool = (TransformTool)choice((int)TransformTool::Count); }
	if (in("Combine")) { combine = (TransformCombine)choice((int)TransformCombine::Count); }
	if (in("Pivot")) { pivot = (TransformPivot)choice((int)TransformPivot::Count); }
	if (in("PivotX")) { pivotX = value; }
	if (in("PivotY")) { pivotY = value; }
}

bool GradationEdit::Changed() const {
	if (!fromChart) { return enabled; }
	if (!enabled || setting != loadedSetting || last != loadedLast || keys.size() != loadedKeys.size()) { return true; }
	for (size_t k = 0; k < keys.size(); ++k) {
		if (!keys[k].SameAll(loadedKeys[k])) { return true; }
	}
	return false;
}

bool GradationEdit::Moving(Group group) const {
	// (極座標で 1 周回るものは、キーの向きが同じでも動いている)
	if (group == Group::Scroll && polar && setting.polarTurns != 0) { return true; }
	// (書いてあった半径・角度の並びが変わるもの: 半径が 0 を通るなど、キーの向きが同じでも間で動く)
	if (group == Group::Scroll && polar && polarSeries.Fits(keys.size()) && polarSeries.Varies()) { return true; }
	return TransformWriter::Gradable(group) && std::any_of(keys.begin(), keys.end(), [&](const NoteTransform& key) { return !keys.front().Same(group, key); });
}

NoteTransform GradationEdit::ValueAt(double at) const {
	if (keys.empty()) { return {}; }
	if (keys.size() < 2 || setting.times.size() != keys.size()) { return keys.front(); }
	const double x = setting.motionSec > 0 ? (at - (firstTime - setting.offsetSec)) / setting.motionSec : 1;
	if (x <= 0) { return keys.front(); }
	if (x >= 1) { return keys.back(); }
	double local = 0;
	const int k = GradationData::KeySegment(setting.times, x, local);
	const double rate = setting.EaseOf((size_t)k).Rate(local);
	const NoteTransform& a = keys[(size_t)k];
	const NoteTransform& b = keys[(size_t)k + 1];
	NoteTransform value = a;
	constexpr double NoteTransform::* fields[] = {
		&NoteTransform::scrollX, &NoteTransform::scrollY, &NoteTransform::hitX, &NoteTransform::hitY, &NoteTransform::delaySec, &NoteTransform::size, &NoteTransform::angle,
		&NoteTransform::barlineW, &NoteTransform::barlineH, &NoteTransform::colorR, &NoteTransform::colorG, &NoteTransform::colorB, &NoteTransform::alpha,
	};
	for (double NoteTransform::* field : fields) { value.*field = a.*field + (b.*field - a.*field) * rate; }
	return value;
}

bool TransformEntry::Touched() const {
	if (!extra.empty()) { return true; }
	for (int g = 0; g < NoteTransform::GroupCount; ++g) {
		if (Edited((Group)g)) { return true; }
	}
	return false;
}

bool TransformEntry::Changed() const {
	if (!extra.empty()) { return true; }
	for (int g = 0; g < NoteTransform::GroupCount; ++g) {
		if (forced[(size_t)g] || (Edited((Group)g) && !loaded.Same((Group)g, desired))) { return true; }
	}
	return false;
}

void TransformEntry::Revert(Group group) {
	desired.Copy(group, shown);
	pinned[(size_t)group] = forced[(size_t)group] = lerped[(size_t)group] = false;
}

void TransformEntry::Reset() {
	desired = shown = loaded;
	pinned.fill(false);
	forced.fill(false);
	lerped.fill(false);
	extra.clear();
	lerpedExtra.clear();
}

void TransformEntry::Follow(const NoteTransform& value) {
	for (int g = 0; g < NoteTransform::GroupCount; ++g) {
		const auto group = (Group)g;
		if (locked[(size_t)g] || Edited(group)) { continue; } // (GRADATION の区間の中の値は、今の時刻の値なので合わせない)
		shown.Copy(group, value);
		desired.Copy(group, value);
	}
}

bool TransformDraft::HasChanges() const {
	return std::any_of(entries.begin(), entries.end(), [](const auto& item) { return item.second.Changed(); }) ||
		std::any_of(grads.begin(), grads.end(), [](const GradationEdit& grad) { return grad.Changed(); }) ||
		std::any_of(slotExtra.begin(), slotExtra.end(), [](const auto& item) { return !item.second.empty(); });
}

void TransformDraft::RestoreValues(const TransformDraft& start) {
	for (auto& [key, entry] : entries) {
		const auto it = start.entries.find(key);
		if (it == start.entries.end()) { continue; }
		entry.desired = it->second.desired;
		entry.shown = it->second.shown;
		entry.pinned = it->second.pinned;
		entry.forced = it->second.forced;
		entry.lerped = it->second.lerped;
		entry.extra = it->second.extra;
		entry.lerpedExtra = it->second.lerpedExtra;
	}
	grads = start.grads;
	slotExtra = start.slotExtra;
}

bool TransformDraft::SameValues(const TransformDraft& other) const {
	// (other に無い音符は、変えていないもの。変えていないまとまりの値は、前の音符しだいなので比べない)
	auto same = [](const TransformEntry& a, const TransformEntry& b) {
		for (int g = 0; g < NoteTransform::GroupCount; ++g) {
			const auto group = (Group)g;
			if (a.Edited(group) != b.Edited(group) || (a.Edited(group) && !a.desired.Same(group, b.desired))) { return false; }
		}
		return a.forced == b.forced && a.extra == b.extra;
	};
	auto covered = [&](const TransformDraft& a, const TransformDraft& b) {
		return std::all_of(a.entries.begin(), a.entries.end(), [&](const auto& item) {
			const auto it = b.entries.find(item.first);
			return it != b.entries.end() ? same(item.second, it->second) : !item.second.Touched();
		});
	};
	auto sameGrad = [](const GradationEdit& a, const GradationEdit& b) {
		return a.first == b.first && a.last == b.last && a.enabled == b.enabled && a.setting == b.setting && a.keys.size() == b.keys.size() &&
			std::equal(a.keys.begin(), a.keys.end(), b.keys.begin(), [](const NoteTransform& x, const NoteTransform& y) { return x.SameAll(y); });
	};
	std::vector<const GradationEdit*> mine, theirs; // (変えたものだけ)
	for (const GradationEdit& grad : grads) { if (grad.Changed()) { mine.push_back(&grad); } }
	for (const GradationEdit& grad : other.grads) { if (grad.Changed()) { theirs.push_back(&grad); } }
	return carryFlip == other.carryFlip && slotExtra == other.slotExtra && covered(*this, other) && covered(other, *this) &&
		std::equal(mine.begin(), mine.end(), theirs.begin(), theirs.end(), [&](const GradationEdit* a, const GradationEdit* b) { return sameGrad(*a, *b); });
}

// ------------------------------------------------------------
// 譜面 (動かす前・今ゲームに出ている)
// ------------------------------------------------------------

const ChartData& ChartEditor::TransformBase() const { return transform_.preview.active ? transform_.preview.base : ctx_.session.chart; }

NoteLocator ChartEditor::BaseLocator() const { return NoteLocator(map_, mapSource_.lines, TransformBase().BarlineDatas, ctx_.session.chart.NowBranchFlag); }

NoteLocator ChartEditor::LiveLocator() const {
	const TransformPreview& preview = transform_.preview;
	return NoteLocator(preview.active ? preview.map : map_, preview.active ? preview.source.lines : mapSource_.lines, ctx_.session.chart.BarlineDatas, ctx_.session.chart.NowBranchFlag);
}

bool ChartEditor::TransformUsable() const {
	const Document* doc = ChartDocument();
	// (再生中は、叩いた音符が消えていくので、文と対応させられない)
	return doc != nullptr && MapUsable(*doc) && ctx_.scene.Is(SceneId::Playing) && ctx_.session.chart.ChartCreateMode;
}

// 動かす前の譜面の音符 note の、書いてある値など (見つからなければ false)
bool ChartEditor::FillTransformEntry(TransformEntry& entry, int note) const {
	const ChartData& cd = TransformBase();
	bool found = false;
	cd.ForEachNoteList([&](const auto& notes) {
		if (found || note < 0 || note >= (int)notes.size()) { return; }
		const auto& item = notes[(size_t)note];
		entry.note = note;
		entry.type = item.Type;
		entry.barline = item.Barline;
		entry.head = entry.key.slot == 0 && BaseLocator().IsHead(notes, (size_t)note, entry.key.barline);
		entry.time = item.AbsTime;
		entry.bpm = item.BPM;
		entry.loaded = NoteTransform::Of(notes, (size_t)note, cd);
		entry.locked = MovingAt(notes, (size_t)note, cd); // (区間の中: キーで変わるまとまりは、始めの音符の GRADATION で変える)
		if (cd.IsTmg() && cd.TempoRegionOf(note) != nullptr) { entry.locked[(size_t)Group::Bpm] = true; } // (BPM は、区間の #TEMPOSTART で決まる)
		found = true;
	});
	return found;
}

void ChartEditor::ResolveTransformLive() {
	TransformState& t = transform_;
	if (!t.preview.active) {
		for (auto& [key, entry] : t.draft.entries) {
			entry.live = entry.note;
			entry.liveTime = entry.time;
			entry.Follow(entry.loaded);
		}
		return;
	}
	const NoteLocator locator = LiveLocator();
	ctx_.session.chart.ForEachNoteList([&](const auto& notes) {
		for (auto& [key, entry] : t.draft.entries) {
			entry.live = locator.NoteOf(notes, key.barline, key.slot);
			entry.liveTime = entry.live >= 0 ? notes[(size_t)entry.live].AbsTime : entry.time;
			// (前の音符で変えた値が続いていれば、それが今の値。出ているのが前の版の譜面なら、入れ替わるのを待つ)
			if (entry.live >= 0 && t.preview.version == t.version) { entry.Follow(NoteTransform::Of(notes, (size_t)entry.live, ctx_.session.chart)); }
		}
	});
}

void ChartEditor::ResolveTransformSelection() {
	TransformState& t = transform_;
	if (t.mapGeneration == mapGeneration_) { return; }
	// 譜面を読み直した: 選んでいた・変えていた音符 (小節と何文字目か) を探し直す。変えていないまとまりは、書いてある値を読み直す
	t.mapGeneration = mapGeneration_;
	const ChartData& cd = TransformBase();
	const NoteLocator locator = BaseLocator();
	auto renew = [&cd](GradationEase& ease) {
		if (!ease.custom) { return true; }
		const auto found = std::ranges::find(cd.Curves, ease.custom->Name(), [](const auto& curve) { return curve->Name(); });
		if (found == cd.Curves.end()) { return false; }
		ease.custom = *found;
		return true;
	};
	if (!renew(t.settings.lerpEase)) { t.settings.lerpEase.custom = nullptr; }
	auto refresh = [&](TransformDraft& draft) {
		for (GradationEdit& grad : draft.grads) {
			renew(grad.setting.ease); // (無くなった曲線は、名前を残す: 書いたときに、無いことが分かる)
			for (GradationEase& ease : grad.setting.each) { renew(ease); }
		}
		if (t.dropEdits) { draft.slotExtra.clear(); } // (適用した: '0' の前に入れる命令も、もう書いた)
		std::erase_if(draft.entries, [&](auto& item) {
			TransformEntry& entry = item.second;
			int note = -1;
			cd.ForEachNoteList([&](const auto& notes) { note = locator.NoteOf(notes, entry.key.barline, entry.key.slot); });
			if (note < 0 || !FillTransformEntry(entry, note)) { return true; }
			if (t.dropEdits) { entry.Reset(); }
			for (int g = 0; g < NoteTransform::GroupCount; ++g) {
				if (!entry.Edited((Group)g)) { entry.desired.Copy((Group)g, entry.loaded); }
			}
			entry.shown = entry.loaded;
			return false;
		});
		std::erase_if(draft.grads, [&](GradationEdit& grad) {
			if (t.dropEdits || (grad.fromChart && !grad.Changed())) { return true; } // (選んでいれば、下で読み直す)
			int first = -1, last = -1;
			cd.ForEachNoteList([&](const auto& notes) {
				first = locator.NoteOf(notes, grad.first.barline, grad.first.slot);
				last = locator.NoteOf(notes, grad.last.barline, grad.last.slot);
				if (first < 0) { return; }
				grad.firstTime = notes[(size_t)first].AbsTime;
				grad.bpm = notes[(size_t)first].BPM;
			});
			grad.firstNote = first;
			grad.lastNote = last;
			return first < 0 || last < 0;
		});
	};
	refresh(t.draft);
	for (TransformDraft& draft : t.undo) { refresh(draft); }
	for (TransformDraft& draft : t.redo) { refresh(draft); }
	t.dropEdits = false;
	std::erase_if(t.picks, [&](const TransformKey& key) { return !t.draft.entries.contains(key); });
	ResolveTransformLive();
	SyncTransformGradation();
	TouchTransform();
	t.committed = t.draft;
	t.committedVersion = t.version;
}

void ChartEditor::TouchTransform() { ++transform_.version; }

// ------------------------------------------------------------
// 選ぶ
// ------------------------------------------------------------

TransformEntry* ChartEditor::PrimaryEntry() {
	TransformState& t = transform_;
	if (t.picks.empty()) { return nullptr; }
	const auto it = t.draft.entries.find(t.picks.back());
	return it != t.draft.entries.end() ? &it->second : nullptr;
}

GradationEdit* ChartEditor::ActiveGradation() {
	TransformState& t = transform_;
	return t.activeGrad >= 0 && t.activeGrad < (int)t.draft.grads.size() && t.draft.grads[(size_t)t.activeGrad].enabled ? &t.draft.grads[(size_t)t.activeGrad] : nullptr;
}

bool ChartEditor::IsPickedLive(int live) const {
	return std::any_of(transform_.picks.begin(), transform_.picks.end(), [&](const TransformKey& key) {
		const auto it = transform_.draft.entries.find(key);
		return it != transform_.draft.entries.end() && it->second.live == live;
	});
}

// 選んでいる音符 (文の順)
std::vector<TransformEntry*> ChartEditor::PickedEntries() {
	TransformState& t = transform_;
	std::vector<TransformKey> keys = t.picks;
	std::sort(keys.begin(), keys.end());
	std::vector<TransformEntry*> entries;
	for (const TransformKey& key : keys) {
		const auto it = t.draft.entries.find(key);
		if (it != t.draft.entries.end()) { entries.push_back(&it->second); }
	}
	return entries;
}

TransformEntry* ChartEditor::AddTransformEntry(const TransformKey& key) {
	TransformState& t = transform_;
	if (const auto it = t.draft.entries.find(key); it != t.draft.entries.end()) { return &it->second; }
	TransformEntry entry;
	entry.key = key;
	int note = -1;
	const NoteLocator locator = BaseLocator();
	TransformBase().ForEachNoteList([&](const auto& notes) {
		if (note < 0) { note = locator.NoteOf(notes, key.barline, key.slot); }
	});
	if (note < 0 || !FillTransformEntry(entry, note)) { return nullptr; }
	entry.Reset();
	return &t.draft.entries.emplace(key, entry).first->second;
}

bool ChartEditor::AddTransformPick(const TransformKey& key) {
	TransformState& t = transform_;
	if (AddTransformEntry(key) == nullptr) { return false; }
	std::erase(t.picks, key);
	t.picks.push_back(key);
	return true;
}

void ChartEditor::FinishTransformPicks() {
	TransformState& t = transform_;
	// 選んでいなくて、値も変えていない音符は覚えておかない
	std::erase_if(t.draft.entries, [&](const auto& item) {
		return !item.second.Touched() && std::find(t.picks.begin(), t.picks.end(), item.first) == t.picks.end();
	});
	ResolveTransformLive();
	SyncTransformGradation();
	t.drag = TransformDrag::None;
	// (選んだだけでは、変えた値は変わらない)
	if (t.committedVersion == t.version) { t.committed = t.draft; }
}

bool ChartEditor::PickTransformNote(int live, bool add) {
	TransformState& t = transform_;
	const NoteLocator locator = LiveLocator();
	TransformKey key;
	bool found = false;
	ctx_.session.chart.ForEachNoteList([&](const auto& notes) {
		if (found || live < 0 || live >= (int)notes.size()) { return; }
		found = locator.SlotOf(notes, (size_t)live, key.barline, key.slot);
	});
	if (found && add && std::find(t.picks.begin(), t.picks.end(), key) != t.picks.end()) {
		// Ctrl + クリックで、選んでいた音符を外す
		std::erase(t.picks, key);
		FinishTransformPicks();
		return true;
	}
	if (!add) { t.picks.clear(); }
	found = found && AddTransformPick(key);
	if (!found) { SetStatus(ctx_.lang.Tr("その音符は、譜面の文と対応させられません (小節の音符の数が、文と読み込んだ譜面で違います)"), true); }
	FinishTransformPicks();
	return found;
}

void ChartEditor::PickTransformNotes(const std::vector<int>& lives, bool add, int primary) {
	TransformState& t = transform_;
	if (!add) { t.picks.clear(); }
	const NoteLocator locator = LiveLocator();
	std::vector<TransformKey> keys;
	std::optional<TransformKey> last;
	ctx_.session.chart.ForEachNoteList([&](const auto& notes) {
		for (int live : lives) {
			TransformKey key;
			if (live < 0 || live >= (int)notes.size() || !locator.SlotOf(notes, (size_t)live, key.barline, key.slot)) { continue; }
			keys.push_back(key);
			if (live == primary) { last = key; }
		}
	});
	std::sort(keys.begin(), keys.end());
	for (const TransformKey& key : keys) { AddTransformPick(key); }
	if (last) { AddTransformPick(*last); } // (最後に選んだものが、値を出す・つまむ音符になる)
	FinishTransformPicks();
	if (keys.size() < lives.size()) { SetStatus(ctx_.lang.Format("{0} 個は、譜面の文と対応させられないので選びませんでした", (int)(lives.size() - keys.size())), true); }
}

bool ChartEditor::PickTransformSlot(int barline, int slot, bool add) {
	if (!add) { transform_.picks.clear(); }
	const bool found = AddTransformPick({ barline, slot });
	FinishTransformPicks();
	return found;
}

void ChartEditor::PickTransformRange(int live) {
	const TransformEntry* primary = PrimaryEntry();
	if (primary == nullptr || primary->live < 0) {
		PickTransformNote(live, false);
		return;
	}
	// 最後に選んだ音符から live までの、音符・小節線 (今の分岐) を足す (live を最後に: 値を出す・つまむ音符にする)
	const int from = (std::min)(primary->live, live), to = (std::max)(primary->live, live);
	const NoteLocator locator = LiveLocator();
	std::vector<int> range;
	ctx_.session.chart.ForEachNoteList([&](const auto& notes) {
		for (int i = from; i <= to && i < (int)notes.size(); ++i) {
			if (NoteLocator::IsObject(notes[(size_t)i].Type, notes[(size_t)i].Barline) && locator.OnBranch(notes[(size_t)i])) { range.push_back(i); }
		}
	});
	PickTransformNotes(range, true, live);
}

void ChartEditor::ClearTransformPicks() {
	transform_.picks.clear();
	FinishTransformPicks();
}

// 選んでいる中で一番前の音符が #GRADATION(Start) の音符なら、その GRADATION を出す (書いてあったものは読む)
void ChartEditor::SyncTransformGradation() {
	TransformState& t = transform_;
	t.activeGrad = -1;
	// (選んでいないものの、変えていない GRADATION は覚えておかない)
	const std::vector<TransformEntry*> picked = PickedEntries();
	const TransformKey* first = picked.empty() ? nullptr : &picked.front()->key;
	std::erase_if(t.draft.grads, [&](const GradationEdit& grad) { return !grad.Changed() && (first == nullptr || grad.first != *first); });
	if (first == nullptr) { return; }
	for (size_t i = 0; i < t.draft.grads.size(); ++i) {
		if (t.draft.grads[i].first == *first) { t.activeGrad = (int)i; }
	}
	if (t.activeGrad < 0) { ReadTransformGradation(*picked.front()); }
	// (区間の外の音符も選んでいれば、音符ごとの値を変える)
	if (t.activeGrad >= 0 && t.draft.grads[(size_t)t.activeGrad].last < picked.back()->key && t.draft.grads[(size_t)t.activeGrad].fromChart) { t.activeGrad = -1; }
	if (t.activeGrad >= 0) { t.editKey = std::clamp(t.editKey, 0, (int)t.draft.grads[(size_t)t.activeGrad].keys.size() - 1); }
}

void ChartEditor::ReadTransformGradation(const TransformEntry& first) {
	TransformState& t = transform_;
	const ChartData& cd = TransformBase();
	const std::vector<TMGNoteData>& notes = cd.TMGNoteDatas;
	if (!cd.IsTmg() || first.note < 0 || first.note >= (int)notes.size()) { return; }
	const GradationRead read = GradationRead::Of(cd, (size_t)first.note, first.loaded, ctx_.config.AddSCROLL);
	if (!read.ok) { return; }
	GradationEdit grad;
	grad.first = grad.last = first.key;
	grad.firstNote = grad.lastNote = first.note;
	grad.firstTime = first.time;
	grad.bpm = first.bpm;
	grad.fromChart = true;
	grad.approximate = read.approximate;
	grad.setting = grad.loadedSetting = read.setting;
	grad.keys = grad.loadedKeys = read.keys;
	// 区間の終わり: 次の #GRADATION の音符の手前
	int end = first.note + 1;
	while (end < (int)notes.size() && cd.GradationFlagOf(notes[(size_t)end]) != GradationType::Start && cd.GradationFlagOf(notes[(size_t)end]) != GradationType::End) { ++end; }
	grad.hasEnd = end < (int)notes.size() && cd.GradationFlagOf(notes[(size_t)end]) == GradationType::End;
	const NoteLocator locator = BaseLocator();
	const int last = locator.PreviousObject(notes, end, notes[(size_t)first.note].Layer);
	if (last > first.note && locator.SlotOf(notes, (size_t)last, grad.last.barline, grad.last.slot)) { grad.lastNote = last; }
	else { grad.last = first.key; }
	grad.loadedLast = grad.last;
	// (書く形は、この GRADATION に書いてあった形のまま。全体の「書く形」は変えない: 変えると、ほかの GRADATION の形まで変わる)
	grad.polar = read.polar;
	grad.polarDiv = read.polarDiv;
	grad.polarSeries = read.polarSeries;
	grad.polarKeys = read.keys;
	t.draft.grads.push_back(std::move(grad));
	t.activeGrad = (int)t.draft.grads.size() - 1;
}

void ChartEditor::SetTransformGradation(bool on) {
	TransformState& t = transform_;
	const std::vector<TransformEntry*> picked = PickedEntries();
	if (picked.empty()) { return; }
	if (t.activeGrad >= 0) {
		t.draft.grads[(size_t)t.activeGrad].enabled = on;
		if (!on && !t.draft.grads[(size_t)t.activeGrad].fromChart) {
			t.draft.grads.erase(t.draft.grads.begin() + t.activeGrad);
			t.activeGrad = -1;
		}
	}
	else if (on) {
		// 始めの値は一番前の音符、終わりの値は一番後ろの音符の、今の値から (1 つだけなら同じ値)
		GradationEdit grad;
		grad.first = picked.front()->key;
		grad.last = picked.back()->key;
		grad.firstNote = picked.front()->note;
		grad.lastNote = picked.back()->note;
		grad.firstTime = picked.front()->time;
		grad.bpm = picked.front()->bpm;
		grad.polar = t.settings.polar; // (新しいものは、今の「書く形」で)
		grad.polarDiv = t.settings.polarDiv;
		grad.keys = { picked.front()->desired, picked.back()->desired };
		grad.setting.motionSec = picked.size() > 1 ? (std::max)(picked.back()->time - picked.front()->time, 0.001) : 1;
		grad.setting.SpreadTimes(2);
		// (音符ごとに変えていた値は、キーの値に移す)
		for (TransformEntry* entry : picked) {
			for (int g = 0; g < NoteTransform::GroupCount; ++g) {
				if (TransformWriter::Gradable((Group)g)) { entry->Revert((Group)g); }
			}
		}
		t.draft.grads.push_back(std::move(grad));
		t.activeGrad = (int)t.draft.grads.size() - 1;
		t.editKey = 1;
	}
	TouchTransform();
}

// ------------------------------------------------------------
// 値を変える
// ------------------------------------------------------------

NoteTransform* ChartEditor::EditedTransform(Group group) {
	if (GradationEdit* grad = group == Group::Count || TransformWriter::Gradable(group) ? ActiveGradation() : nullptr) { return &grad->keys[(size_t)std::clamp(transform_.editKey, 0, (int)grad->keys.size() - 1)]; }
	TransformEntry* primary = PrimaryEntry();
	return primary != nullptr ? &primary->desired : nullptr;
}

void ChartEditor::ApplyTransformField(const TransformField& field, double value, TransformCombine combine, const TransformDraft& start, bool timeBased) {
	TransformState& t = transform_;
	TouchTransform();
	// GRADATION: 動かすキーの値だけを変える
	if (GradationEdit* grad = field.group == Group::Count || TransformWriter::Gradable(field.group) ? ActiveGradation() : nullptr) {
		field.Set(grad->keys[(size_t)std::clamp(t.editKey, 0, (int)grad->keys.size() - 1)], value, PrimaryEntry());
		return;
	}
	const std::vector<TransformEntry*> picked = PickedEntries();
	const TransformEntry* primary = PrimaryEntry();
	if (primary == nullptr) { return; }
	auto before = [&](const TransformEntry& entry) -> std::optional<double> {
		const auto it = start.entries.find(entry.key);
		return field.Get(it != start.entries.end() ? it->second.desired : entry.desired, &entry);
	};
	const std::optional<double> primaryBefore = before(*primary);
	switch (combine) {
	case TransformCombine::Add:
		for (TransformEntry* entry : picked) {
			const std::optional<double> own = before(*entry);
			if (entry == primary) { SetTransformField(*entry, field, value); }
			else if (own && primaryBefore) { SetTransformField(*entry, field, *own + (value - *primaryBefore)); }
		}
		break;
	case TransformCombine::Lerp: {
		// 一番前・最後に選んだ音符 (動かしている)・一番後ろの間を、少しずつ変える
		const auto at = (size_t)(std::find(picked.begin(), picked.end(), primary) - picked.begin());
		const std::vector<double> rates = TransformRates(picked);
		const double first = at == 0 ? value : before(*picked.front()).value_or(value);
		const double last = at + 1 == picked.size() ? value : before(*picked.back()).value_or(value);
		for (size_t i = 0; i < picked.size(); ++i) {
			const bool front = i <= at;
			const double from = front ? rates.front() : rates[at], to = front ? rates[at] : rates.back();
			const double local = to > from ? (rates[i] - from) / (to - from) : 1;
			const double rate = t.settings.lerpEase.Rate(local);
			const double a = front ? first : value, b = front ? value : last;
			SetLerpField(picked, i, field, i == at ? value : a + (b - a) * rate);
		}
		break;
	}
	case TransformCombine::Same:
	default:
		for (TransformEntry* entry : picked) { SetTransformField(*entry, field, value + (timeBased ? entry->time - primary->time : 0)); }
		break;
	}
}

NoteTransform::GroupMask ChartEditor::SetTransformField(TransformEntry& entry, const TransformField& field, double value) {
	// (今と同じ値でも、決めたことにする)
	const NoteTransform::GroupMask set = TransformFieldGroups(entry, field);
	field.Set(entry.desired, value, &entry);
	for (int g = 0; g < NoteTransform::GroupCount; ++g) {
		if (!set[(size_t)g]) { continue; }
		entry.pinned[(size_t)g] = true;
		entry.lerped[(size_t)g] = false;
	}
	return set;
}

NoteTransform::GroupMask ChartEditor::TransformFieldGroups(const TransformEntry& entry, const TransformField& field) {
	// (違う 2 つの値を入れてみて、変わるところ)
	NoteTransform a = entry.desired, b = entry.desired;
	field.Set(a, 0.5, &entry);
	field.Set(b, 1, &entry);
	NoteTransform::GroupMask set{};
	for (int g = 0; g < NoteTransform::GroupCount; ++g) { set[(size_t)g] = !a.Same((Group)g, b); }
	return set;
}

TransformEntry* ChartEditor::LerpEndEntry(const std::vector<TransformEntry*>& picked, bool measure) {
	TransformState& t = transform_;
	TransformKey key;
	if (measure) {
		const auto head = std::find_if(picked.rbegin(), picked.rend(), [](const TransformEntry* entry) { return entry->head; });
		if (head == picked.rend()) { return nullptr; }
		key.barline = -1;
		TransformBase().ForEachNoteList([&](const auto& notes) { key.barline = BaseLocator().NextBarline(notes, (*head)->key.barline); });
		if (key.barline < 0) { return nullptr; }
	}
	else if (const std::optional<TransformEntry> after = TransformAfter(picked)) { key = after->key; }
	else { return nullptr; }
	if (t.settings.lerpEnd) { return AddTransformEntry(key); }
	const auto it = t.draft.entries.find(key);
	return it != t.draft.entries.end() ? &it->second : nullptr;
}

void ChartEditor::SetLerpEnd(TransformEntry& end, Group group, const NoteTransform& value) {
	const auto g = (size_t)group;
	if (!transform_.settings.lerpEnd) {
		if (end.lerped[g]) { end.Revert(group); }
		return;
	}
	if (end.locked[g] || (group == Group::Measure && !end.head)) { return; }
	end.desired.Copy(group, value);
	end.pinned[g] = end.forced[g] = end.lerped[g] = true;
}

void ChartEditor::SetLerpField(const std::vector<TransformEntry*>& picked, size_t index, const TransformField& field, double value) {
	const NoteTransform::GroupMask set = SetTransformField(*picked[index], field, value);
	for (int g = 0; g < NoteTransform::GroupCount; ++g) {
		if (set[(size_t)g]) { picked[index]->forced[(size_t)g] = index == 0; }
	}
}

// 選んでいる音符 (文の順) の、[一番前の音符, 一番後ろの音符の次) を 0〜1 とした割合 (時刻か順番)。
// 終わりの値になるのは選んだものの次なので、選んだ音符はどれも 1 にならない (続けて次から選べば、値が重ならずにつながる)
std::vector<double> ChartEditor::TransformRates(const std::vector<TransformEntry*>& picked) const {
	std::vector<double> rates(picked.size(), 0.0);
	if (picked.empty()) { return rates; }
	const TransformEntry& last = *picked.back();
	double end = last.time;
	if (const std::optional<TransformEntry> after = TransformAfter(picked)) { end = after->time; }
	else if (const ChartData& cd = TransformBase(); last.key.barline >= 0 && last.key.barline < (int)cd.BarlineDatas.size()) {
		// (次が無ければ、小節の終わり)
		const BarlineData& bar = cd.BarlineDatas[(size_t)last.key.barline];
		end = bar.AbsTime + bar.Length;
	}
	const double span = end - picked.front()->time;
	const bool byTime = transform_.settings.lerpByTime && end > last.time && span > 0; // (次が同じ時刻か前にあるなら、順番で)
	for (size_t i = 0; i < picked.size(); ++i) {
		rates[i] = byTime ? std::clamp((picked[i]->time - picked.front()->time) / span, 0.0, 1.0) : (double)i / (double)picked.size();
	}
	return rates;
}

std::optional<TransformEntry> ChartEditor::TransformAfter(const std::vector<TransformEntry*>& picked) const {
	if (picked.empty()) { return std::nullopt; }
	const TransformEntry& last = *picked.back();
	const bool notesOnly = std::none_of(picked.begin(), picked.end(), [](const TransformEntry* entry) { return entry->OnlyBarline(); });
	auto next = [notesOnly](const NoteLocator& locator, const auto& notes, int index) {
		return index < 0 ? -1 : notesOnly ? locator.NextNote(notes, index) : locator.NextObject(notes, index);
	};
	TransformEntry after;
	const ChartData& base = TransformBase();
	base.ForEachNoteList([&](const auto& notes) {
		after.note = next(BaseLocator(), notes, last.note);
		if (after.note < 0) { return; }
		const auto& note = notes[(size_t)after.note];
		if (!BaseLocator().SlotOf(notes, (size_t)after.note, after.key.barline, after.key.slot)) {
			after.note = -1;
			return;
		}
		after.type = note.Type;
		after.time = note.AbsTime;
		after.bpm = note.BPM;
		after.loaded = NoteTransform::Of(notes, (size_t)after.note, base);
	});
	if (after.note < 0) { return std::nullopt; }
	after.Reset();
	// (今ゲームに出ている値)
	const ChartData& cd = ctx_.session.chart;
	cd.ForEachNoteList([&](const auto& notes) {
		after.live = next(LiveLocator(), notes, last.live);
		if (after.live >= 0) { after.Follow(NoteTransform::Of(notes, (size_t)after.live, cd)); }
	});
	return after;
}

std::vector<std::pair<TransformKey, double>> ChartEditor::LerpZeroSlots(const std::vector<TransformEntry*>& picked) const {
	std::vector<std::pair<TransformKey, double>> zeros;
	if (picked.empty()) { return zeros; }
	const std::vector<double> rates = TransformRates(picked);
	// 範囲: [一番前の音符, 一番後ろの音符の次) (次が無ければ、一番後ろの音符の小節の終わりまで)
	const std::optional<TransformEntry> after = TransformAfter(picked);
	const TransformKey first = picked.front()->key;
	const int lastBarline = after ? after->key.barline : picked.back()->key.barline;
	double end = after ? after->time : picked.back()->time;
	const ChartSourceMap::Measure* firstMeasure = map_.MeasureOfBarline(first.barline);
	for (int barline = first.barline; barline <= lastBarline; ++barline) {
		const ChartSourceMap::Measure* m = map_.MeasureOfBarline(barline);
		if (m == nullptr || m->slots <= 0) { continue; }
		if (firstMeasure != nullptr && m->layer != firstMeasure->layer) { continue; } // (間に書いてある、#LAYERSTART で重ねた別の範囲の小節には書かない)
		// (見ている分岐の小節だけ: 小節線の番号はほかの分岐の小節も続けて数えるので、間にある別の分岐の小節に書かない)
		if (m->branch != BranchType::Null && m->branch != TransformBase().NowBranchFlag) { continue; }
		const std::vector<ChartSourceMap::Slot> slots = ChartSourceMap::SlotsOf(mapSource_.lines, *m);
		if (!after && barline == lastBarline) { end = (std::max)(end, m->end); }
		for (int s = 0; s < (int)slots.size(); ++s) {
			const TransformKey key{ barline, s };
			if (key < first || (after && !(key < after->key))) { continue; }
			const ChartSourceMap::Slot& slot = slots[(size_t)s];
			if (slot.line < 0 || slot.line >= (int)mapSource_.lines.size() || slot.column >= mapSource_.lines[(size_t)slot.line].size() || mapSource_.lines[(size_t)slot.line][slot.column] != '0') { continue; }
			// 時刻から、前後の選んだ音符の割合の間に
			const double time = m->TimeAt((double)s / m->slots);
			size_t i = 0;
			while (i + 1 < picked.size() && !(key < picked[i + 1]->key)) { ++i; }
			const double from = picked[i]->time, to = i + 1 < picked.size() ? picked[i + 1]->time : end;
			const double next = i + 1 < picked.size() ? rates[i + 1] : 1.0;
			const double local = to > from ? std::clamp((time - from) / (to - from), 0.0, 1.0) : 0.0;
			zeros.emplace_back(key, rates[i] + (next - rates[i]) * local);
		}
	}
	return zeros;
}

void ChartEditor::LerpTransformField(const TransformField& field, double from, double to) {
	const std::vector<TransformEntry*> picked = PickedEntries();
	const std::vector<double> rates = TransformRates(picked);
	const TransformSettings& s = transform_.settings;
	for (size_t i = 0; i < picked.size(); ++i) {
		const double rate = s.lerpEase.Rate(rates[i]);
		SetLerpField(picked, i, field, from + (to - from) * rate);
	}
	if (TransformEntry* end = LerpEndEntry(picked, field.group == Group::Measure)) {
		const NoteTransform::GroupMask set = TransformFieldGroups(*end, field);
		NoteTransform value = end->desired;
		field.Set(value, to, end);
		for (int g = 0; g < NoteTransform::GroupCount; ++g) {
			if (set[(size_t)g]) { SetLerpEnd(*end, (Group)g, value); }
		}
	}
	TouchTransform();
}

bool ChartEditor::ApplyLerpText() {
	TransformState& t = transform_;
	const TransformSettings& s = t.settings;
	const Localization& lang = ctx_.lang;
	t.lerpError.clear();
	const TransformWriter writer = TransformFormat(0);
	const std::vector<TransformEntry*> picked = PickedEntries();
	GradationEdit* grad = ActiveGradation();
	const std::vector<double> rates = TransformRates(picked);
	TransformEntry* end = grad == nullptr ? LerpEndEntry(picked, false) : nullptr;
	TransformEntry* measureEnd = grad == nullptr ? LerpEndEntry(picked, true) : nullptr;
	const TransformDraft before = t.draft;
	bool any = false;
	// 音符に足す命令 (値として持っていないもの。同じ名前があれば書き換える)
	// 音符の時刻を変える命令 (音符の無い文字 '0' の前にも書く)
	constexpr std::string_view kTimingCommands[] = { "#BPMCHANGE" };
	const std::vector<std::pair<TransformKey, double>> zeros = grad == nullptr ? LerpZeroSlots(picked) : std::vector<std::pair<TransformKey, double>>();
	auto addExtra = [](TransformEntry& entry, const std::string& line) {
		const std::string_view name = NoteEditing::CommandNameOf(line);
		const auto same = std::find_if(entry.extra.begin(), entry.extra.end(), [&](const std::string& other) { return NoteEditing::CommandNameOf(other) == name; });
		if (same != entry.extra.end()) { *same = line; }
		else { entry.extra.push_back(line); }
	};
	for (const std::string& source : Text::Split(t.lerpText, '\n')) {
		if (Text::Trim(source).empty()) { continue; }
		std::optional<CommandLerp> lerp = CommandLerp::Parse(source, writer.tmg, lang, t.lerpError);
		// 1 つの値に、その割合の命令文を入れる (値として持っていない命令なら、音符に足す命令にする)
		auto apply = [&](NoteTransform& value, double rate, TransformEntry* entry) {
			const std::string line = lerp->At(rate, s.lerpEase);
			NoteTransform read = value;
			NoteTransform::GroupMask touched{};
			if (writer.Read(line, lang, read, touched)) {
				for (int g = 0; g < NoteTransform::GroupCount; ++g) {
					const auto group = (Group)g;
					if (!touched[(size_t)g] || (group == Group::Measure && entry != nullptr && !entry->head)) { continue; } // (拍子は、小節の頭だけ)
					if (entry != nullptr && entry->locked[(size_t)g]) {
						const char* reason = group == Group::Bpm ? TrKey("小節 {0} の {1} 文字目は #TEMPOSTART の区間の中なので、{2} を変えられません")
							: TrKey("小節 {0} の {1} 文字目は GRADATION の区間の中なので、{2} を変えられません");
						t.lerpError = lang.Format(reason, entry->key.barline, entry->key.slot + 1, lang.Tr(TransformGroupName(group)));
						continue;
					}
					if (entry == nullptr && !TransformWriter::Gradable(group)) {
						t.lerpError = lang.Format("{0} は、GRADATION では変えられません", lang.Tr(TransformGroupName(group)));
						continue;
					}
					value.Copy(group, read);
					if (entry != nullptr) {
						entry->pinned[(size_t)g] = true;
						entry->lerped[(size_t)g] = false;
						// (最初の音符には、値が変わらなくても命令を書く。拍子は、最初の小節の頭)
						const auto first = std::find_if(picked.begin(), picked.end(), [group](const TransformEntry* other) { return group != Group::Measure || other->head; });
						entry->forced[(size_t)g] = entry == *first;
					}
				}
				// (書く形も、ひな形に合わせる)
				if (touched[(size_t)Group::Scroll] && writer.tmg) {
					const std::vector<std::string> args = ChartSyntax::Arguments(line);
					// (GRADATION のキーに書くなら、その GRADATION の書く形を変える。全体の設定は変えない)
					bool& polar = grad != nullptr ? grad->polar : t.settings.polar;
					double& polarDiv = grad != nullptr ? grad->polarDiv : t.settings.polarDiv;
					polar = args.size() == 3;
					if (polar) { polarDiv = (std::max)(Formula::Evaluate(args[1], lang), 1.0); }
				}
				return;
			}
			if (entry == nullptr) {
				t.lerpError = lang.Format("{0} は、GRADATION では変えられません", std::string(NoteEditing::CommandNameOf(line)));
				return;
			}
			addExtra(*entry, line);
			std::erase(entry->lerpedExtra, std::string(NoteEditing::CommandNameOf(line)));
		};
		// 選んだものの次に、終わりの値を入れる (入れない設定なら、前に入れたものを取り除く)
		auto applyEnd = [&] {
			const std::string line = lerp->At(1, s.lerpEase);
			NoteTransform value = end != nullptr ? end->desired : measureEnd->desired;
			NoteTransform::GroupMask touched{};
			if (writer.Read(line, lang, value, touched)) {
				for (int g = 0; g < NoteTransform::GroupCount; ++g) {
					TransformEntry* target = (Group)g == Group::Measure ? measureEnd : end;
					if (touched[(size_t)g] && target != nullptr) { SetLerpEnd(*target, (Group)g, value); }
				}
				return;
			}
			if (end == nullptr) { return; }
			const std::string name(NoteEditing::CommandNameOf(line));
			const bool added = std::find(end->lerpedExtra.begin(), end->lerpedExtra.end(), name) != end->lerpedExtra.end();
			if (s.lerpEnd) {
				addExtra(*end, line);
				if (!added) { end->lerpedExtra.push_back(name); }
			}
			else if (added) {
				std::erase_if(end->extra, [&](const std::string& other) { return NoteEditing::CommandNameOf(other) == name; });
				std::erase(end->lerpedExtra, name);
			}
		};
		if (lerp) {
			try {
				if (grad != nullptr) {
					for (size_t k = 0; k < grad->keys.size(); ++k) { apply(grad->keys[k], k < grad->setting.times.size() ? grad->setting.times[k] : 0, nullptr); }
				}
				else {
					for (size_t i = 0; i < picked.size(); ++i) { apply(picked[i]->desired, rates[i], picked[i]); }
					if (end != nullptr || measureEnd != nullptr) { applyEnd(); }
					// (音符の時刻を変える命令は、間の '0' の前にも。前に書いたものは書き直す)
					const std::string name(NoteEditing::CommandNameOf(Text::Trim(source)));
					if (std::find(std::begin(kTimingCommands), std::end(kTimingCommands), name) != std::end(kTimingCommands)) {
						// (前に入れた同じ命令は、今の範囲の外のものも消す: 残すと、次に適用したときにまた書かれる)
						for (auto& [key, lines] : t.draft.slotExtra) {
							std::erase_if(lines, [&](const std::string& other) { return NoteEditing::CommandNameOf(other) == name; });
						}
						for (const auto& [key, rate] : zeros) { t.draft.slotExtra[key].push_back(lerp->At(rate, s.lerpEase)); }
					}
				}
				any = true;
			}
			catch (const std::exception& error) { t.lerpError = error.what(); }
		}
		if (!t.lerpError.empty()) {
			t.draft.RestoreValues(before); // (1 行でも書けなければ、変えない)
			ResolveTransformLive();
			return false;
		}
	}
	if (any) { TouchTransform(); }
	return any;
}

TransformField ChartEditor::PositionField(bool vertical) {
	// この時刻の位置 (判定枠から。px): 判定の位置 + スクロール × (スクロールを 1 変えると動く距離)
	TransformField field;
	field.group = Group::Scroll;
	field.getAt = [this, vertical](const NoteTransform& v, const TransformEntry& entry) -> std::optional<double> {
		const double travel = TransformTravel(entry, v);
		if (std::abs(travel) < MinScrollTravel) { return std::nullopt; } // (判定の時刻に近いと、スクロールを変えても動かない)
		return vertical ? v.hitY + v.scrollY * travel : v.hitX + v.scrollX * travel;
	};
	field.setAt = [this, vertical](NoteTransform& v, double value, const TransformEntry& entry) {
		const double travel = TransformTravel(entry, v);
		if (std::abs(travel) < MinScrollTravel) { return; }
		if (vertical) { v.scrollY = (value - v.hitY) / travel; }
		else { v.scrollX = (value - v.hitX) / travel; }
	};
	return field;
}

bool ChartEditor::TransformCarries(Group group) const { return transform_.settings.carryAll != transform_.draft.carryFlip[(size_t)group]; }

// 操作の起点 (判定枠からの位置。px)
std::pair<double, double> ChartEditor::TransformPivotPoint() {
	const TransformState& t = transform_;
	const NoteTransform* edited = EditedTransform();
	switch (t.settings.pivot) {
	case TransformPivot::Judge: return { 0, 0 };
	case TransformPivot::Custom: return { t.settings.pivotX, t.settings.pivotY };
	case TransformPivot::Center: {
		const std::vector<TransformEntry*> picked = PickedEntries();
		if (picked.empty()) { return { 0, 0 }; }
		double left = 1e18, top = 1e18, right = -1e18, bottom = -1e18;
		for (const TransformEntry* entry : picked) {
			left = (std::min)(left, entry->desired.hitX);
			right = (std::max)(right, entry->desired.hitX);
			top = (std::min)(top, entry->desired.hitY);
			bottom = (std::max)(bottom, entry->desired.hitY);
		}
		return { (left + right) / 2, (top + bottom) / 2 };
	}
	default: return edited != nullptr ? std::pair{ edited->hitX, edited->hitY } : std::pair{ 0.0, 0.0 };
	}
}

// ------------------------------------------------------------
// 戻す・やり直す
// ------------------------------------------------------------

void ChartEditor::TrackTransformHistory(bool busy) {
	TransformState& t = transform_;
	// 書き方の設定 (書く形・秒数の刻みなど) を変えたときも、書く行が変わる
	const TransformSettings& s = t.settings;
	const std::string key = std::format("{}|{}|{}|{}|{}|{}", s.polar, s.polarDiv, s.timeByMeasure, s.timeBpm, s.timeDivision, s.carryAll);
	if (key != t.writeKey) {
		t.writeKey = key;
		TouchTransform();
		if (!t.HasChanges()) { t.committedVersion = t.version; }
	}
	if (busy || t.version == t.committedVersion) { return; } // (動かし終えてから)
	if (!t.draft.SameValues(t.committed)) {
		constexpr size_t kHistoryLimit = 100;
		t.undo.push_back(t.committed);
		if (t.undo.size() > kHistoryLimit) { t.undo.erase(t.undo.begin()); }
		t.redo.clear();
	}
	t.committed = t.draft;
	t.committedVersion = t.version;
}

void ChartEditor::UndoTransform(bool redo) {
	TransformState& t = transform_;
	std::vector<TransformDraft>& from = redo ? t.redo : t.undo;
	std::vector<TransformDraft>& to = redo ? t.undo : t.redo;
	if (from.empty()) { return; }
	to.push_back(t.draft);
	TransformDraft restored = std::move(from.back());
	from.pop_back();
	// (選んでいる音符は、値が無ければ書いてある値で残す)
	for (const TransformKey& key : t.picks) {
		if (restored.entries.contains(key)) { continue; }
		TransformEntry entry = t.draft.entries[key];
		entry.Reset();
		restored.entries.emplace(key, std::move(entry));
	}
	t.draft = std::move(restored);
	TouchTransform();
	FinishTransformPicks();
	t.committed = t.draft;
	t.committedVersion = t.version;
	SetStatus(redo ? ctx_.lang.Tr("動かした値をやり直しました") : ctx_.lang.Tr("動かした値を戻しました"));
}

void ChartEditor::ResetTransform() {
	TransformState& t = transform_;
	for (auto& [key, entry] : t.draft.entries) { entry.Reset(); }
	t.draft.grads.clear();
	t.draft.carryFlip.fill(false);
	t.draft.slotExtra.clear();
	TouchTransform();
	FinishTransformPicks();
}

bool ChartEditor::TransformHasChanges() const { return transform_.HasChanges(); }

// ------------------------------------------------------------
// 書く
// ------------------------------------------------------------

TransformWriter ChartEditor::TransformFormat(const GradationEdit& grad) const {
	TransformWriter writer = TransformFormat(grad.bpm);
	writer.polar = grad.polar; // (書く形は GRADATION ごと)
	writer.polarDiv = grad.polarDiv;
	return writer;
}

TransformWriter ChartEditor::TransformFormat(double noteBpm) const {
	const TransformSettings& s = transform_.settings;
	TransformWriter writer;
	writer.tmg = ctx_.session.chart.IsTmg();
	writer.polar = s.polar;
	writer.polarDiv = s.polarDiv;
	writer.imagDown = ctx_.session.chart.Environment == GameEnvironment::TJAPlayer;
	writer.addScroll = ctx_.config.AddSCROLL;
	writer.daijiro = ctx_.session.chart.Daijiro();
	writer.secBpm = s.timeBpm > 0 ? s.timeBpm : std::abs(noteBpm);
	writer.secDivision = s.timeByMeasure ? s.timeDivision : 0;
	return writer;
}

double ChartEditor::TransformTimeUnit(double noteBpm) const {
	const TransformSettings& s = transform_.settings;
	const double bpm = s.timeBpm > 0 ? s.timeBpm : std::abs(noteBpm);
	return s.timeByMeasure && bpm > 0 ? 240 / bpm / s.timeDivision : s.timeSnap;
}

std::vector<NoteEditing::CommandInsert> ChartEditor::TransformInserts() const {
	const TransformState& t = transform_;
	const ChartData& cd = TransformBase();
	const NoteLocator locator = BaseLocator();
	// 音符の文字の位置ごとに入れる命令 (GRADATION と、音符ごとの値が同じところにあればまとめる)
	std::map<std::pair<int, size_t>, NoteEditing::CommandInsert> bySlot;
	auto itemAt = [&](const ChartSourceMap::Slot& slot) -> NoteEditing::CommandInsert& {
		NoteEditing::CommandInsert& item = bySlot[{ slot.line, slot.column }];
		item.slot = slot;
		return item;
	};
	auto append = [](std::vector<std::string>& to, const std::vector<std::string>& from) {
		for (const std::string& command : from) {
			if (std::find(to.begin(), to.end(), command) == to.end()) { to.push_back(command); }
		}
	};
	// 音符の後ろで元の値に戻す命令 (全部の命令を決めてから入れる。次の音符の前に同じ名前の命令を書くなら、それは戻さない:
	// 戻す命令は、すぐ下の同じ名前の命令の行を書き換えるので、次の音符のために書いた命令を消してしまう)
	class PendingRestore {
	public:
		ChartSourceMap::Slot at;            // 戻す命令を書く音符
		std::optional<ChartSourceMap::Slot> next; // 次の音符 (分からなければ無し)
		std::vector<std::string> commands;
	};
	std::vector<PendingRestore> restores;
	auto restoreAfter = [&](const ChartSourceMap::Slot& at, std::optional<ChartSourceMap::Slot> next, std::vector<std::string> commands) {
		if (!commands.empty()) { restores.push_back(PendingRestore{ at, next, std::move(commands) }); }
	};
	auto slotOfNote = [&](const auto& notes, int note) -> std::optional<ChartSourceMap::Slot> {
		TransformKey key;
		ChartSourceMap::Slot slot;
		if (note < 0 || !locator.SlotOf(notes, (size_t)note, key.barline, key.slot) || !locator.Position(key.barline, key.slot, slot)) { return std::nullopt; }
		return slot;
	};
	// 2 つの文字の間の文が決め直すまとまり (そこから後ろは、文に書いてある値になる): 続いてくる流れ (重ねる範囲・分岐の段) の中の、
	// 同じ名前の命令・#RESETCOMMAND と、そのまとまりを動かす #GRADATION (moving(): 間にある #GRADATION で変わるまとまり)
	const LineFlows flows(mapSource_.lines);
	class Between {
	public:
		NoteTransform::GroupMask set{};
		// #NOTESPAWN の出る・消えるを決め直すか (片方だけなら、もう片方は前の値が続くので、set には入れない)
		bool spawn = false, vanish = false;

		bool operator[](Group group) const { return set[(size_t)group]; }
		bool HalfSpawn() const { return !(*this)[Group::Spawn] && spawn != vanish; }
	};
	auto writtenBetween = [&](const ChartSourceMap::Slot& a, const ChartSourceMap::Slot& b, auto&& moving) {
		Between found;
		NoteTransform::GroupMask& set = found.set;
		std::optional<NoteTransform::GroupMask> moved;
		for (int line = (std::min)(a.line, b.line) + 1; line < (std::max)(a.line, b.line); ++line) {
			const std::string_view name = NoteEditing::CommandNameOf(mapSource_.lines[(size_t)line]);
			if (name.empty() || !flows.On(line, a.line, b.line)) { continue; }
			if (name == "#GRADATION" && !moved) { moved = moving(); }
			if (name == NoteTransform::CommandOf(Group::Spawn)) {
				if (NoteTransform::WritesSpawn(mapSource_.lines[(size_t)line])) { found.spawn = true; }
				else if (NoteTransform::WritesVanish(mapSource_.lines[(size_t)line])) { found.vanish = true; }
				else { set[(size_t)Group::Spawn] = true; }
				continue;
			}
			for (int g = 0; g < NoteTransform::GroupCount; ++g) {
				if (name == "#RESETCOMMAND" || name.starts_with(NoteTransform::CommandOf((Group)g)) || (name == "#GRADATION" && (*moved)[(size_t)g])) { set[(size_t)g] = true; }
			}
			if (name == "#TEMPOSTART" || name == "#TEMPOEND") { set[(size_t)Group::Bpm] = true; }
		}
		if (found.spawn && found.vanish) { set[(size_t)Group::Spawn] = true; }
		return found;
	};
	constexpr auto still = [] { return NoteTransform::GroupMask{}; }; // (#GRADATION を見ない)
	// 音符の文字 at の前に書く命令 commands は、すぐ上の同じ名前の行を書き換える。そこに #NOTESPAWN(Init) があれば、
	// 書き換えた後も、前の音符の出る・消えるが続いてこないように、初めに戻してから書く
	auto keepSpawnInit = [&](const ChartSourceMap::Slot& at, std::vector<std::string>& commands) {
		const std::string_view name = NoteTransform::CommandOf(Group::Spawn);
		auto isInit = [&](const std::string& line) { return NoteEditing::CommandNameOf(line) == name && !NoteTransform::WritesSpawn(line) && !NoteTransform::WritesVanish(line); };
		const auto first = std::find_if(commands.begin(), commands.end(), [&](const std::string& command) { return NoteEditing::CommandNameOf(command) == name; });
		if (first == commands.end() || isInit(*first)) { return; }
		for (int line = at.line - 1; line >= 0; --line) {
			const std::string& text = mapSource_.lines[(size_t)line];
			const std::string_view command = NoteEditing::CommandNameOf(text);
			if (command.empty() ? !Text::TrimView(Text::RemoveCommentView(text)).empty() : NoteEditing::IsBoundary(command)) { return; }
			if (!isInit(text)) { continue; }
			commands.insert(first, std::string(name) + "(Init)");
			return;
		}
	};

	// 重ねる範囲の境目 (#LAYERSTART・#LAYERAND・#LAYEREND の行): at より後ろで、next (無ければ文の終わり) より前の、最初のもの。
	// #LAYERSTART の所の状態は、重ねるどの範囲にも続き、元の範囲の終わりの状態は #LAYEREND の後ろに続くので、
	// 次の音符との間に境目があれば、境目の手前で元の値に戻す
	auto edgeAfter = [&](const ChartSourceMap::Slot& at, const std::optional<ChartSourceMap::Slot>& next) -> std::optional<ChartSourceMap::Slot> {
		const int line = map_.NextLayerLine(at.line, next ? next->line : (int)mapSource_.lines.size());
		return line >= 0 ? std::optional(ChartSourceMap::Slot{ line, 0 }) : std::nullopt;
	};
	auto opensLayers = [&](const std::optional<ChartSourceMap::Slot>& edge) {
		return edge && ChartSourceMap::LayerMarkOf(mapSource_.lines[(size_t)edge->line]) == ChartSourceMap::LayerMark::Start;
	};
	// 音符の文字 at (key) のすぐ後ろに書いた命令が効き始める時刻: 次に読む文字の時刻 (小節の中に無ければ、小節の終わり)
	auto timeAfter = [&](const TransformKey& key, const ChartSourceMap::Slot& at) {
		const ChartSourceMap::Measure* m = map_.MeasureOfBarline(key.barline);
		const std::vector<ChartSourceMap::Slot> slots = ChartSourceMap::SlotsOf(mapSource_.lines, *m);
		size_t next = (size_t)key.slot + 1;
		if (NoteEditing::QuietAfter(mapSource_.lines[(size_t)at.line], at.column)) {
			while (next < slots.size() && slots[next].line == at.line) { ++next; } // (その行の後ろに書くので)
		}
		return next < slots.size() ? m->TimeAt((double)next / (double)slots.size()) : m->end;
	};

	std::vector<int> touched; // 変える音符の番号 (小さい順)
	for (const auto& [key, entry] : t.draft.entries) {
		if (entry.Touched()) { touched.push_back(entry.note); }
	}
	std::sort(touched.begin(), touched.end());

	cd.ForEachNoteList([&](const auto& notes) {
		auto valuesAt = [&](int note) { return NoteTransform::Of(notes, (size_t)note, cd); };
		// 音符 from から to までの間に効く #GRADATION で変わるまとまり (from の所で続いているものと、その後 to までに始まるもの)
		auto movingBetween = [&](int from, int to) {
			NoteTransform::GroupMask moving = MovingAt(notes, (size_t)from, cd);
			if constexpr (std::is_same_v<std::decay_t<decltype(notes.front())>, TMGNoteData>) {
				for (int i = from + 1; i <= to; ++i) {
					if (cd.GradationFlagOf(notes[(size_t)i]) != GradationType::Start) { continue; }
					const NoteTransform::GroupMask more = MovingAt(notes, (size_t)i, cd);
					for (int g = 0; g < NoteTransform::GroupCount; ++g) { moving[(size_t)g] = moving[(size_t)g] || more[(size_t)g]; }
				}
			}
			return moving;
		};
		// ---- 音符ごとの値 ----
		// 前から順に、その音符の前で効いている値 (state) から、その音符の値 (target) にする命令を前に書く。
		// 後ろの音符に続けないまとまりは、次の音符を変えないなら、後ろで元の値に戻す
		class Written { // 書いた音符 1 つ
		public:
			const TransformEntry* entry = nullptr;
			ChartSourceMap::Slot slot;
			NoteTransform left;                 // その値
			NoteTransform::GroupMask carried{}; // 変えた値が、離れた後ろの音符にも続くまとまり
		};
		std::vector<Written> done;
		for (const auto& [key, entry] : t.draft.entries) {
			ChartSourceMap::Slot slot;
			if (!entry.Touched() || entry.note < 0 || entry.note >= (int)notes.size() || !locator.Position(key.barline, key.slot, slot)) { continue; }
			const TransformWriter writer = TransformFormat(entry.bpm);
			NoteTransform state = entry.loaded;
			NoteTransform::GroupMask carried{};
			// (状態がここへ続いてくる、すぐ前の書いた音符。ほかの重ねる範囲・ほかの段のものは飛ばす)
			if (const auto from = std::find_if(done.rbegin(), done.rend(), [&](const Written& other) { return flows.Reaches(other.slot.line, slot.line); }); from != done.rend()) {
				const TransformEntry& previous = *from->entry;
				carried = from->carried;
				// 前の音符で変えた値が、そのまま効いている (すぐ前か、後ろに続けるまとまり。間の文が変えるまとまりは除く)
				const bool adjacent = locator.NextObject(notes, previous.note) == entry.note && flows.Same(from->slot.line, slot.line);
				const Between set = writtenBetween(from->slot, slot, [&] { return movingBetween(previous.note, entry.note); });
				const NoteTransform later = from->left.SeenLater(entry.time - previous.time);
				for (int g = 0; g < NoteTransform::GroupCount; ++g) {
					const auto group = (Group)g;
					// (小節線を出すかは、小節の頭だけのもの。途中の音符が持つのは頭の値なので、変えていなければ、そこで効いている値とは限らない)
					const bool known = adjacent && (group != Group::BarlineShow || previous.head || previous.Edited(group));
					if (set[group]) { carried[(size_t)g] = false; }
					else if (NoteTransform::Persistent(group) && (known || carried[(size_t)g])) { state.Copy(group, later); }
				}
				// (文が決め直す側は、文の値)
				if (set.HalfSpawn()) { state.CopySpawnHalf(set.spawn, entry.loaded); }
			}
			NoteTransform target = entry.loaded;
			for (int g = 0; g < NoteTransform::GroupCount; ++g) {
				const auto group = (Group)g;
				const bool carries = NoteTransform::Persistent(group) && TransformCarries(group);
				if (entry.locked[(size_t)g]) {
					// (GRADATION で変わるまとまりは、今の時刻の値を読んだものなので書かない)
					state.Copy(group, entry.desired);
					target.Copy(group, entry.desired);
					carried[(size_t)g] = false;
					continue;
				}
				if (entry.Edited(group)) { target.Copy(group, entry.desired); }
				else if (carries) { target.Copy(group, state); }
				carried[(size_t)g] = carries && (entry.Edited(group) || carried[(size_t)g]);
			}
			state.Copy(Group::Measure, target); // (拍子は、後でまとめて)
			NoteEditing::CommandInsert& item = itemAt(slot);
			NoteTransform::GroupMask forced = entry.forced;
			forced[(size_t)Group::Measure] = false;
			std::vector<std::string> commands = writer.Commands(state, target, true, &item.removed, forced);
			keepSpawnInit(slot, commands);
			append(item.before, commands);
			append(item.before, entry.extra);
			const int next = locator.NextObject(notes, entry.note);
			const std::optional<ChartSourceMap::Slot> nextSlot = slotOfNote(notes, next);
			const std::optional<ChartSourceMap::Slot> edge = edgeAfter(slot, nextSlot);
			const bool nextChanged = next >= 0 && std::binary_search(touched.begin(), touched.end(), next) && (!nextSlot || flows.Same(slot.line, nextSlot->line));
			if (edge ? next >= 0 || opensLayers(edge) : next >= 0 && !nextChanged) {
				const std::optional<ChartSourceMap::Slot>& until = edge ? edge : nextSlot;
				Between set = until ? writtenBetween(slot, *until, still) : Between();
				// (境目の手前に #NOTESPAWN が書いてあれば、戻す命令がその行を書き換えてしまうので、戻さない)
				if (edge && set.HalfSpawn()) { set.set[(size_t)Group::Spawn] = true; }
				const double at = timeAfter(key, slot); // (戻す命令が効き始める時刻)
				const NoteTransform original = edge ? entry.loaded.SeenLater(at - entry.time) : valuesAt(next).SeenLater(at - notes[(size_t)next].AbsTime);
				const NoteTransform from = target.SeenLater(at - entry.time);
				NoteTransform to = from;
				for (int g = 0; g < NoteTransform::GroupCount; ++g) {
					const auto group = (Group)g;
					if (NoteTransform::Persistent(group) && group != Group::Measure && !set[group] && !TransformCarries(group) && !entry.loaded.Same(group, target)) { to.Copy(group, original); }
				}
				restoreAfter(slot, edge ? std::nullopt : nextSlot, RestoreFormat(writer, notes[(size_t)(edge ? entry.note : next)]).Commands(from, to, true));
			}
			done.push_back(Written{ &entry, slot, target, carried });
		}

		// ---- 拍子 ----
		// 小節の途中では変えられないので、頭に書き、変えない小節の頭で元に戻す
		const TransformEntry* bar = nullptr; // すぐ前の、拍子を変えた小節
		ChartSourceMap::Slot barSlot;
		for (const auto& [key, entry] : t.draft.entries) {
			ChartSourceMap::Slot slot;
			if (!entry.head || !entry.Edited(Group::Measure) || !locator.Position(key.barline, key.slot, slot)) { continue; }
			const TransformWriter writer = TransformFormat(entry.bpm);
			auto write = [&](const ChartSourceMap::Slot& at, const NoteTransform& value) {
				NoteTransform from = value;
				from.beat = value.beat + 1; // (違う値から変えたことにして、命令を書く)
				append(itemAt(at).before, writer.Commands(from, value, true));
			};
			// (すぐ前の小節で変えたか、後ろに続けるなら、その拍子が効いている)
			const bool follows = bar != nullptr && (TransformCarries(Group::Measure) || locator.NextBarline(notes, bar->key.barline) == key.barline) &&
				!writtenBetween(barSlot, slot, still)[Group::Measure]; // (拍子は #GRADATION では変わらない)
			if (entry.forced[(size_t)Group::Measure] || !(follows ? bar->desired : entry.loaded).Same(Group::Measure, entry.desired)) { write(slot, entry.desired); }
			bar = &entry;
			barSlot = slot;
			const int after = locator.NextBarline(notes, key.barline);
			ChartSourceMap::Slot afterSlot;
			const bool found = after >= 0 && locator.Position(after, 0, afterSlot);
			if (const std::optional<ChartSourceMap::Slot> edge = edgeAfter(slot, found ? std::optional(afterSlot) : std::nullopt); opensLayers(edge)) {
				// (次が #LAYERSTART なら、重ねる範囲にも続かないように、この小節の後ろで戻す)
				const ChartSourceMap::Measure* m = map_.MeasureOfBarline(key.barline);
				ChartSourceMap::Slot last;
				if (!TransformCarries(Group::Measure) && !writtenBetween(slot, *edge, still)[Group::Measure] && locator.Position(key.barline, (std::max)(m->slots - 1, 0), last)) {
					append(itemAt(last).after, writer.Commands(entry.desired, entry.loaded, true));
				}
				continue;
			}
			if (!found || TransformCarries(Group::Measure) || writtenBetween(slot, afterSlot, still)[Group::Measure]) { continue; }
			const bool written = std::any_of(t.draft.entries.begin(), t.draft.entries.end(), [after](const auto& other) {
				return other.first.barline == after && other.second.head && other.second.Edited(Group::Measure);
			});
			if (written) { continue; }
			NoteTransform original = entry.desired;
			original.beat = cd.BarlineDatas[(size_t)after].Beat;
			write(afterSlot, original);
		}

		// ---- 時刻で変わる動き ----
		for (const GradationEdit& grad : t.draft.grads) {
			ChartSourceMap::Slot firstSlot, lastSlot;
			if (!grad.Changed() || grad.firstNote < 0 || grad.lastNote < 0 || grad.firstNote >= (int)notes.size() || grad.lastNote >= (int)notes.size() ||
				!locator.Position(grad.first.barline, grad.first.slot, firstSlot) || !locator.Position(grad.last.barline, grad.last.slot, lastSlot)) {
				continue;
			}
			const TransformWriter writer = TransformFormat(grad);
			// 始めの音符の前で効いている値 (書いてあった GRADATION は取り除くので、その前の音符の値)
			NoteTransform state = valuesAt(grad.firstNote);
			NoteTransform::GroupMask forced{}; // (前の値が分からないので、値が変わらなくても書くまとまり)
			if (grad.fromChart) {
				const auto& start = notes[(size_t)grad.firstNote];
				const int before = locator.PreviousObject(notes, grad.firstNote, start.Layer);
				// (重ねた範囲の初めの音符: 前の値は #LAYERSTART の所から続いてきたもの。GRADATION で変えていたまとまりだけが分からない)
				const bool inherited = before < 0 && start.Overlay();
				if (inherited) { forced = MovingAt(notes, (size_t)grad.firstNote, cd); }
				const NoteTransform left = before >= 0 ? valuesAt(before).SeenLater(notes[(size_t)grad.firstNote].AbsTime - notes[(size_t)before].AbsTime) : NoteTransform();
				// (前の音符も GRADATION の区間の中なら、そこで変わるまとまりの値は分からないので、読んだときの始めの値とみなす)
				const NoteTransform::GroupMask unknown = before >= 0 ? MovingAt(notes, (size_t)before, cd) : NoteTransform::GroupMask{};
				for (int g = 0; g < NoteTransform::GroupCount; ++g) {
					const auto group = (Group)g;
					if (!TransformWriter::Gradable(group)) { continue; }
					const bool known = !unknown[(size_t)g] && !inherited && (before >= 0 || group != Group::Barline);
					state.Copy(group, known ? left : grad.loadedKeys.front());
				}
			}
			NoteTransform fixed = state;  // 動かさないまとまりの値 (ふつうの命令で書く)
			std::vector<NoteTransform> keys = grad.keys;
			NoteTransform::GroupMask moving{}, changed{};
			for (int g = 0; g < NoteTransform::GroupCount; ++g) {
				const auto group = (Group)g;
				moving[(size_t)g] = grad.enabled && grad.Moving(group);
				if (!TransformWriter::Gradable(group)) {
					for (NoteTransform& key : keys) { key.Copy(group, keys.front()); }
					continue;
				}
				if (!moving[(size_t)g]) { fixed.Copy(group, keys.front()); }
				else { forced[(size_t)g] = false; }
				changed[(size_t)g] = !grad.keys.back().Same(group, grad.fromChart ? grad.loadedKeys.back() : valuesAt(grad.lastNote));
			}
			NoteEditing::CommandInsert& head = itemAt(firstSlot);
			head.gradation = true;
			append(head.before, writer.Commands(state, fixed, true, &head.removed, forced));
			// (書いてあった極座標のものを、同じ分割数で書き直すなら、書いてあった半径と角度に合わせる)
			head.block = grad.enabled ? writer.GradationBlock(keys, grad.setting, true, grad.polarKeys, &grad.polarSeries) : std::vector<std::string>();
			// 終わり: 新しい GRADATION・区間を変えたもの・終わりの値を変えたもの・消したもの
			const bool tailChanged = !grad.fromChart || !grad.enabled || head.block.empty() || grad.last != grad.loadedLast ||
				(grad.hasEnd && std::any_of(changed.begin(), changed.end(), [](bool value) { return value; }));
			if (!tailChanged) { continue; }
			ChartSourceMap::Slot oldEnd;
			if (grad.fromChart && grad.hasEnd && locator.Position(grad.loadedLast.barline, grad.loadedLast.slot, oldEnd)) { itemAt(oldEnd).gradationEnd = true; }
			const int next = locator.NextObject(notes, grad.lastNote);
			const std::optional<ChartSourceMap::Slot> nextSlot = slotOfNote(notes, next);
			const std::optional<ChartSourceMap::Slot> edge = edgeAfter(lastSlot, nextSlot);
			if (!head.block.empty()) {
				// (書いてあった GRADATION に終わりが無ければ、足さない)
				if (grad.fromChart && !grad.hasEnd && grad.last == grad.loadedLast) { continue; }
				NoteEditing::CommandInsert& tail = itemAt(lastSlot);
				tail.gradationEnd = true;
				tail.afterBlock = { "#GRADATION(End)" };
			}
			if (next < 0 && !opensLayers(edge)) { continue; }
			// 終わりの後ろは終わりの値のままなので、次の音符の値 (間に重ねる範囲の境目があれば、書いてあった終わりの値) に戻す
			NoteTransform ending = fixed;
			for (int g = 0; g < NoteTransform::GroupCount; ++g) {
				if (moving[(size_t)g]) { ending.Copy((Group)g, keys.back()); }
			}
			const NoteTransform original = !edge ? valuesAt(next) : grad.fromChart ? grad.loadedKeys.back() : valuesAt(grad.lastNote);
			// (境目の手前に、そのまとまりの命令が書いてあれば、そこから先はその値なので戻さない)
			const Between set = edge ? writtenBetween(lastSlot, *edge, still) : Between();
			NoteTransform to = ending;
			for (int g = 0; g < NoteTransform::GroupCount; ++g) {
				const auto group = (Group)g;
				if (TransformWriter::Gradable(group) && !TransformCarries(group) && !set[group]) { to.Copy(group, original); }
			}
			restoreAfter(lastSlot, edge ? std::nullopt : nextSlot, RestoreFormat(writer, notes[(size_t)(edge ? grad.lastNote : next)]).Commands(ending, to, true));
		}
	});
	for (PendingRestore& restore : restores) {
		std::vector<std::string> commands;
		const auto nextItem = restore.next ? bySlot.find({ restore.next->line, restore.next->column }) : bySlot.end();
		for (std::string& command : restore.commands) {
			const std::string_view name = NoteEditing::CommandNameOf(command);
			const bool rewritten = nextItem != bySlot.end() && std::any_of(nextItem->second.before.begin(), nextItem->second.before.end(),
				[&](const std::string& other) { return NoteEditing::CommandNameOf(other) == name; });
			if (!rewritten) { commands.push_back(std::move(command)); }
		}
		append(itemAt(restore.at).after, commands);
	}
	// 音符の無い文字 ('0') の前に書く命令 (Lerp の #BPMCHANGE)
	for (const auto& [key, lines] : t.draft.slotExtra) {
		ChartSourceMap::Slot slot;
		if (!lines.empty() && locator.Position(key.barline, key.slot, slot)) { append(itemAt(slot).before, lines); }
	}
	std::vector<NoteEditing::CommandInsert> inserts;
	for (auto& [at, item] : bySlot) {
		if (!item.before.empty() || !item.block.empty() || !item.afterBlock.empty() || !item.after.empty() || !item.removed.empty() || item.gradation || item.gradationEnd) { inserts.push_back(std::move(item)); }
	}
	return inserts;
}

const TransformOutput& ChartEditor::TransformResult() {
	TransformState& t = transform_;
	TransformOutput& out = t.output;
	if (out.version == t.version) { return out; }
	out = TransformOutput();
	out.version = t.version;
	if (!TransformUsable() || !t.HasChanges()) { return out; }
	const std::vector<NoteEditing::CommandInsert> inserts = TransformInserts();
	out.notes = (int)inserts.size();
	out.error = inserts.empty() ? NoteEditing::Error::NothingToDo : NoteEditing::InsertCommands(mapSource_.lines, inserts, TransformWriter::Kinds, out.edit);
	if (out.error == NoteEditing::Error::None) {
		out.lines = NoteEditing::Applied(mapSource_.lines, out.edit);
		out.diff = LineDiff::Make(mapSource_.lines, out.lines, 2);
	}
	return out;
}

bool ChartEditor::ApplyTransform() {
	TransformState& t = transform_;
	const Localization& lang = ctx_.lang;
	std::string reason;
	if (!CanEditChart(reason)) {
		SetStatus(reason, true);
		return false;
	}
	const TransformOutput output = TransformResult();
	const TransformPreview& preview = t.preview;
	const bool adoptable = output.error == NoteEditing::Error::None && preview.active && preview.version == t.version && preview.source.lines == output.lines;
	const std::string done = lang.Format("{0} か所に命令を書きました", output.notes);
	if (!CommitChartEdit(output.error, output.edit, done, lang.Tr("変えた値がありません"))) { return false; }
	t.dropEdits = true;
	t.undo.clear();
	t.redo.clear();
	// 書いた文の譜面をもう映していれば、読み直さずにそのまま使う
	const Document* doc = ChartDocument();
	if (adoptable && doc != nullptr && !ChartDirty() && reloadRequested_) { AdoptTransformPreview(done); }
	return true;
}

void ChartEditor::AdoptTransformPreview(const std::string& done) {
	TransformPreview& preview = transform_.preview;
	reloadRequested_ = false;
	mapStale_ = false;
	map_ = std::move(preview.map);
	mapSource_ = std::move(preview.source);
	preview.Clear();
	++preview.serial; // (裏で読んでいるものは、前の文のもの)
	++mapGeneration_;
	rollStart_.reset();
	ResolveTransformSelection();
	SetStatus(done);
}

// ------------------------------------------------------------
// ゲームに映す
// ------------------------------------------------------------

void ChartEditor::JoinTransformPreview() {
	if (transform_.preview.worker.joinable()) { transform_.preview.worker.join(); }
}

void ChartEditor::OnChartLoaded() {
	// ゲームが譜面を読み込んだ: 前の譜面に入れ替えるものは捨てる
	TransformPreview& preview = transform_.preview;
	preview.Clear();
	preview.failedVersion = -1;
	++preview.serial;
	nearbyQuery_ = NearbyQuery();
	notesLayer_.sprites.clear(); // (前の譜面の音符の番号)
}

ChartData* ChartEditor::TakeChartSwap() {
	TransformPreview& preview = transform_.preview;
	// (エディターを閉じた: 元の譜面に戻す)
	if (preview.active && !IsOpen()) { preview.restore = true; }
	if (preview.restore && preview.active) { return &preview.base; }
	preview.restore = false;
	return preview.ready && preview.jobSerial == preview.serial ? &preview.jobChart : nullptr;
}

void ChartEditor::FinishChartSwap() {
	TransformPreview& preview = transform_.preview;
	if (preview.restore) { preview.Clear(); }
	else {
		// (入れ替えて出てきた譜面: 初めてなら元の譜面。そうでなければ前に映していたもの)
		if (!preview.active) { preview.base = std::move(preview.jobChart); }
		preview.jobChart = ChartData();
		// (行だけでなく、行ごとの元のファイル・行も一緒に。適用して mapSource_ にしたとき、行の番号からファイルの行を引くので)
		preview.source = std::move(preview.jobSource);
		preview.map = std::move(preview.jobMap);
		preview.version = preview.jobVersion;
		preview.active = true;
		preview.ready = false;
	}
	ResolveTransformLive();
	CheckTransformResult();
	if (nearbyQuery_.answered) { nearbyQuery_.wanted = true; } // (音符の番号が変わったので、調べ直す)
}

void ChartEditor::UpdateTransformPreview() {
	TransformState& t = transform_;
	TransformPreview& preview = t.preview;
	const ChartData& cd = ctx_.session.chart;
	// 読み終えたものを受け取る (前の譜面・前の文のものなら捨てる)
	if (preview.worker.joinable() && preview.done.load(std::memory_order_acquire)) {
		preview.worker.join();
		if (preview.jobSerial == preview.serial) {
			if (preview.jobOk) {
				preview.ready = true;
			}
			else {
				preview.failedVersion = preview.jobVersion;
				preview.error = preview.jobError;
			}
		}
		else { preview.jobChart = ChartData(); }
	}
	const bool stopped = ctx_.scene.Is(SceneId::Playing) && cd.ChartCreateMode;
	if (!stopped) { return; }
	const bool wanted = t.settings.livePreview && TransformUsable() && t.HasChanges();
	if (!wanted) {
		preview.ready = false;
		if (preview.active) { preview.restore = true; }
		return;
	}
	preview.restore = false;
	if (preview.worker.joinable() || preview.ready || preview.version == t.version || preview.failedVersion == t.version) { return; }
	const TransformOutput& output = TransformResult();
	if (output.error != NoteEditing::Error::None) {
		// (書くものが無い: 元の譜面のまま)
		if (preview.active) { preview.restore = true; }
		return;
	}
	const Document* doc = ChartDocument();
	std::string text;
	std::map<std::string, std::string> texts; // (取り込むファイルの、書いた後の文)
	auto join = [](const std::vector<std::string>& lines) {
		std::string joined;
		for (size_t i = 0; i < lines.size(); ++i) {
			if (i > 0) { joined += '\n'; }
			joined += lines[i];
		}
		return joined;
	};
	if (mapSource_.Included()) {
		// (ファイルごとの文に戻す。書く前の文は保存した文)
		std::vector<std::vector<std::string>> current;
		for (const std::string& path : mapSource_.paths) {
			const Document* file = FindDocument(path);
			if (file != nullptr) { current.push_back(ChartLines::SplitText(file->savedText)); }
			else { current.push_back(ChartLines::ReadLines(path).value_or(std::vector<std::string>())); }
		}
		std::map<int, std::vector<std::string>> changed;
		if (mapSource_.Split(output.lines, current, changed).kind != ChartLines::SplitError::Kind::None) {
			preview.failedVersion = t.version;
			preview.error = ctx_.lang.Tr("#INCLUDE で取り込むファイルに書き分けられません");
			return;
		}
		text = join(changed.contains(0) ? changed[0] : current[0]);
		for (const auto& [file, lines] : changed) {
			if (file > 0) { texts[ChartSource::PathKey(mapSource_.paths[(size_t)file])] = join(lines); }
		}
	}
	else { text = join(output.lines); }
	preview.jobSource = ChartLines(); // (展開は裏で)
	preview.jobVersion = t.version;
	preview.jobSerial = preview.serial;
	preview.jobOk = false;
	preview.jobError.clear();
	preview.done = false;
	preview.worker = WorkerThread::Start([this, &preview, path = doc->path, text = std::move(text), texts = std::move(texts), options = ChartSetup::ReadOptions(ctx_.config, ctx_.skin, cd.Environment), course = cd.SourceCourse, seed = cd.ParseSeed, blank = cd.BlankTime]() mutable {
		preview.jobChart = ChartData();
		preview.jobSource = ChartLines::Expand(path, text, texts);
		const ChartResult<void> result = ChartLint::ParseCourse(path, std::move(text), options, ctx_.lang, course, preview.jobChart, seed, &texts);
		preview.jobOk = (bool)result;
		if (result) {
			// (曲の前の空白をゲームの譜面に合わせる: ゲームは読み込むときに空白を足すことがある。行と時刻の対応は、合わせた時刻で作る)
			preview.jobChart.ShiftTimes(blank - preview.jobChart.BlankTime);
			preview.jobMap.Build(preview.jobChart, preview.jobSource);
		}
		else { preview.jobError = result.Error().line > 0 ? ctx_.lang.Format("{0} 行目: {1}", result.Error().line, result.Error().Reason(ctx_.lang)) : result.Error().Reason(ctx_.lang); }
		preview.done.store(true, std::memory_order_release);
	}, [&preview](const std::string& reason) { // (メモリが足りないときなど: 読めなかったことにする)
		preview.jobOk = false;
		preview.jobError = reason;
		preview.done.store(true, std::memory_order_release);
	});
}

// 映した譜面を読んで、決めた値になっているかを確かめる (GRADATION の区間の中・ほかの命令との組み合わせで、ならないことがある)
void ChartEditor::CheckTransformResult() {
	TransformState& t = transform_;
	t.mismatches.clear();
	if (!t.preview.active || t.preview.version != t.version) { return; }
	const Localization& lang = ctx_.lang;
	const ChartData& cd = ctx_.session.chart;
	cd.ForEachNoteList([&](const auto& notes) {
		for (const auto& [key, entry] : t.draft.entries) {
			if (!entry.Touched() || entry.live < 0 || entry.live >= (int)notes.size()) { continue; }
			const NoteTransform now = NoteTransform::Of(notes, (size_t)entry.live, cd);
			std::string wrong;
			for (int g = 0; g < NoteTransform::GroupCount; ++g) {
				const auto group = (Group)g;
				if (!entry.Edited(group) || entry.locked[(size_t)g]) { continue; }
				bool same = false;
				if (group == Group::Sudden || group == Group::Spawn) { same = VisibleSpan::Of(now) == VisibleSpan::Of(entry.desired); }
				else { same = TransformWriter::Near(group, now, entry.desired); }
				if (!same) { wrong += (wrong.empty() ? "" : "・") + lang.Tr(TransformGroupName(group)); }
			}
			if (!wrong.empty()) { t.mismatches.push_back(lang.Format("小節 {0} の {1} 文字目: {2}", key.barline, key.slot + 1, wrong)); }
		}
	});
}

const char* ChartEditor::TransformGroupName(Group group) {
	switch (group) {
	case Group::Scroll: return TrKey("スクロール");
	case Group::Hit: return TrKey("判定の位置");
	case Group::Delay: return TrKey("判定のずれ");
	case Group::Size: return TrKey("大きさ");
	case Group::Angle: return TrKey("角度");
	case Group::Barline: return TrKey("小節線の太さ・長さ");
	case Group::BarlineShow: return TrKey("小節線を出す");
	case Group::Color: return TrKey("色");
	case Group::Alpha: return TrKey("不透明度");
	case Group::Sudden: case Group::Spawn: return TrKey("見える区間");
	case Group::Dummy: return TrKey("ダミー");
	case Group::Jpos: return TrKey("判定枠を動かす");
	case Group::Bpm: return TrKey("BPM");
	case Group::HiSpeed: return TrKey("HISPEED");
	case Group::Measure: return TrKey("拍子");
	default: return "";
	}
}

// ------------------------------------------------------------
// 時刻を送る
// ------------------------------------------------------------

bool ChartEditor::CanScrub() const { return IsOpen() && ctx_.scene.Is(SceneId::Playing) && ctx_.session.chart.ChartCreateMode && !ctx_.session.chart.BarlineDatas.empty(); }

void ChartEditor::ScrubTo(double songTime) {
	if (!CanScrub()) {
		SetStatus(ctx_.lang.Tr("時刻を送れるのは、譜面制作モードで止めているときだけです"), true);
		return;
	}
	const ChartData& cd = ctx_.session.chart;
	scrub_ = std::clamp(songTime, -cd.BlankTime, cd.SilentEndTime() - cd.BlankTime);
}

void ChartEditor::StepFrames(int frames) {
	const double frame = 1 / transform_.settings.frameRate;
	// (前のコマ送りの続きから。コマの境目にそろえる)
	const double now = scrub_.value_or(SongNow());
	ScrubTo((std::round(now / frame) + frames) * frame);
}

std::optional<double> ChartEditor::ScrubTime() const {
	if (!scrub_ || !IsOpen()) { return std::nullopt; }
	return *scrub_ + ctx_.session.chart.BlankTime;
}

} // namespace tmg

#else

namespace tmg {

// (エディターの入っていないビルド)
void ChartEditor::OnChartLoaded() {}
ChartData* ChartEditor::TakeChartSwap() { return nullptr; }
void ChartEditor::FinishChartSwap() {}
std::optional<double> ChartEditor::ScrubTime() const { return std::nullopt; }
void ChartEditor::JoinTransformPreview() {}
const ChartData& ChartEditor::TransformBase() const { return ctx_.session.chart; }

} // namespace tmg

#endif
