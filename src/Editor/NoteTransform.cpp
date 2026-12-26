#include "Editor/NoteTransform.h"
#include "Chart/ChartData.h"
#include "Chart/ChartSyntax.h"
#include "Editor/NoteEditing.h"
#include "Util/Formula.h"
#include "Util/Localization.h"
#include "Util/NumberParse.h"
#include "Util/Text.h"

#include <numeric>

namespace tmg {

namespace {

constexpr double kEpsilon = 1e-9;

using Field = double NoteTransform::*;
using Group = NoteTransform::Group;

// 命令の行の、1 つ目の引数 (無ければ空)
std::string FirstArgument(std::string_view line) {
	const std::vector<std::string> args = ChartSyntax::Arguments(std::string(line));
	return args.empty() ? std::string() : args.front();
}

// まとまりごとの数の値
constexpr Field kScrollFields[] = { &NoteTransform::scrollX, &NoteTransform::scrollY };
constexpr Field kHitFields[] = { &NoteTransform::hitX, &NoteTransform::hitY };
constexpr Field kDelayFields[] = { &NoteTransform::delaySec };
constexpr Field kSizeFields[] = { &NoteTransform::size };
constexpr Field kAngleFields[] = { &NoteTransform::angle };
constexpr Field kBarlineFields[] = { &NoteTransform::barlineW, &NoteTransform::barlineH };
constexpr Field kColorFields[] = { &NoteTransform::colorR, &NoteTransform::colorG, &NoteTransform::colorB };
constexpr Field kAlphaFields[] = { &NoteTransform::alpha };
constexpr Field kSuddenFields[] = { &NoteTransform::suddenSpawn, &NoteTransform::suddenMotion };
constexpr Field kBpmFields[] = { &NoteTransform::bpm };
constexpr Field kHiSpeedFields[] = { &NoteTransform::hiSpeed };
constexpr Field kMeasureFields[] = { &NoteTransform::beat };
constexpr Field kJposFields[] = { &NoteTransform::jposSec, &NoteTransform::jposX, &NoteTransform::jposY };

std::span<const Field> FieldsOf(Group group) {
	switch (group) {
	case Group::Scroll: return kScrollFields;
	case Group::Hit: return kHitFields;
	case Group::Delay: return kDelayFields;
	case Group::Size: return kSizeFields;
	case Group::Angle: return kAngleFields;
	case Group::Barline: return kBarlineFields;
	case Group::Color: return kColorFields;
	case Group::Alpha: return kAlphaFields;
	case Group::Sudden: return kSuddenFields;
	case Group::Jpos: return kJposFields;
	case Group::Bpm: return kBpmFields;
	case Group::HiSpeed: return kHiSpeedFields;
	case Group::Measure: return kMeasureFields;
	default: return {};
	}
}

bool Differs(double a, double b) { return std::abs(a - b) > kEpsilon; }

std::string Number(double value) { return TransformWriter::Number(value); }

// GRADATION の値の並び (a~b~c。全部同じなら 1 つ)
std::string Join(const std::vector<std::string>& values) {
	if (std::all_of(values.begin(), values.end(), [&](const std::string& value) { return value == values.front(); })) { return values.front(); }
	std::string text;
	for (size_t i = 0; i < values.size(); ++i) { text += (i > 0 ? "~" : "") + values[i]; }
	return text;
}
template<class F>
std::string Series(std::span<const NoteTransform> keys, F&& value) {
	std::vector<std::string> values;
	for (const NoteTransform& key : keys) { values.push_back(value(key)); }
	return Join(values);
}

} // namespace

// ------------------------------------------------------------
// 値
// ------------------------------------------------------------

namespace {

// 文の順で index の手前 (index も) の、一番近い小節の頭で、小節線を出すことになっているか
template<class Note>
bool BarlineShownAt(const std::vector<Note>& notes, size_t index, const std::vector<BarlineData>& barlines) {
	// (FirstNote は小節線の順に大きくなる)
	auto it = std::upper_bound(barlines.begin(), barlines.end(), (int)index, [](int value, const BarlineData& bar) { return value < bar.FirstNote; });
	while (it != barlines.begin()) {
		--it;
		if (it->FirstNote < 0) { continue; }
		// (小節線を出す小節の頭には、音符が無くても点が残る。残っていなければ出さない)
		if (it->FirstNote >= (int)notes.size()) { return false; }
		const Note& head = notes[(size_t)it->FirstNote];
		return head.Barline && head.AbsTime == it->AbsTime;
	}
	return true;
}

} // namespace

std::string_view NoteTransform::CommandOf(Group group) {
	switch (group) {
	case Group::Scroll: return "#SCROLL";
	case Group::Hit: case Group::Delay: return "#JUDGEDELAY";
	case Group::Size: return "#SIZE";
	case Group::Angle: return "#ANGLE";
	case Group::Barline: return "#BARLINESIZE";
	case Group::BarlineShow: return "#BARLINEO"; // (#BARLINEON・#BARLINEOFF)
	case Group::Color: return "#COLOR";
	case Group::Alpha: return "#ALPHA";
	case Group::Sudden: return "#SUDDEN";
	case Group::Spawn: return "#NOTESPAWN";
	case Group::Dummy: return "#DUMMY"; // (#DUMMYSTART・#DUMMYEND)
	case Group::Jpos: return "#JPOSSCROLL";
	case Group::Bpm: return "#BPMCHANGE";
	case Group::HiSpeed: return "#HISPEED";
	case Group::Measure: return "#MEASURE";
	default: return {};
	}
}

NoteTransform NoteTransform::Of(const std::vector<TMGNoteData>& notes, size_t index, const ChartData& chart, const TMGNoteParams* now) {
	const TMGNoteData& note = notes[index];
	const TMGNoteParams& params = now != nullptr ? *now : note;
	NoteTransform v;
	if (note.JPOSFlag != 0) {
		v.jpos = true;
		v.jposSec = note.JPOSMotionSec;
		v.jposDefault = note.JPOSDefaultPosFlag;
		v.jposX = v.jposDefault ? 0 : note.JPOSMotionPx_x;
		v.jposY = v.jposDefault ? 0 : note.JPOSMotionPx_y;
	}
	if (note.ScrollPolarFlag) {
		const double angle = 2 * std::numbers::pi / params.ScrollDivValue * params.ScrollTheta;
		v.scrollX = params.ScrollRadius * std::cos(angle);
		v.scrollY = -params.ScrollRadius * std::sin(angle);
	}
	else {
		v.scrollX = params.Scroll;
		v.scrollY = params.Scrolli;
	}
	v.hitX = params.JudgeDelayX;
	v.hitY = params.JudgeDelayY;
	v.delaySec = params.JudgeDelaySec;
	v.size = params.Size;
	v.angle = params.Angle * 180 / std::numbers::pi;
	v.barlineW = params.BarlineSizeW;
	v.barlineH = params.BarlineSizeH;
	v.barlineShown = BarlineShownAt(notes, index, chart.BarlineDatas);
	v.colorR = params.ColorR;
	v.colorG = params.ColorG;
	v.colorB = params.ColorB;
	v.alpha = params.Alpha;
	v.suddenSpawn = note.SuddenSpawnSec;
	v.suddenMotion = note.SuddenMotionSec;
	v.dummy = note.DummyFlag;
	v.bpm = note.BPM;
	v.hiSpeed = note.HiSpeed;
	v.beat = note.Beat;
	// NOTESPAWN は命令のあった音符だけが持つ: その時刻から数えて、そこから次の同じ種類 (か Init) の手前までの音符を出す・消す (NoteTimeline::ApplyNoteSpawn)。
	// 前へたどって、効いている出る・消えるを、この音符の判定からの秒数で読む
	bool shown = true, shownKnown = false, spawnOpen = true, vanishOpen = true;
	for (size_t i = index + 1; i-- > 0 && (spawnOpen || vanishOpen);) {
		const std::span<const NoteSpawnData> spawns = chart.NoteSpawnsOf(notes[i]);
		if (spawns.empty()) { continue; }
		const double later = note.AbsTime - notes[i].AbsTime;
		auto isSpawn = [](const NoteSpawnData& item) { return item.Type == NoteSpawnType::Spawn; };
		auto isVanish = [](const NoteSpawnData& item) { return item.Type == NoteSpawnType::Vanish; };
		// (初めに出ているかは、一番近い命令のあった音符の 1 つ目で決まる。#LAYERSTART の流れの頭に置いたものは、前の流れのものを止める Init の次)
		if (!shownKnown) {
			const auto first = std::find_if(spawns.begin(), spawns.end(), [](const NoteSpawnData& item) { return item.Type != NoteSpawnType::Init; });
			shown = first == spawns.end() || !isSpawn(*first);
			shownKnown = true;
		}
		bool spawnHere = false, vanishHere = false, initHere = false;
		for (const NoteSpawnData& item : spawns) {
			if (isSpawn(item) && spawnOpen) {
				v.spawn = true;
				v.spawnSec = item.Sec + later;
			}
			if (isVanish(item) && vanishOpen) {
				v.vanish = true;
				v.vanishSec = item.Sec + later;
			}
			spawnHere = spawnHere || isSpawn(item);
			vanishHere = vanishHere || isVanish(item);
			initHere = initHere || item.Type == NoteSpawnType::Init;
		}
		spawnOpen = spawnOpen && !spawnHere && !initHere;
		vanishOpen = vanishOpen && !vanishHere && !initHere;
	}
	// (初めから出ていて、消える前に出す命令は、効いていない)
	if (v.spawn && shown && !(v.vanish && v.vanishSec > v.spawnSec)) {
		v.spawn = false;
		v.spawnSec = 0;
	}
	return v;
}

NoteTransform NoteTransform::Of(const std::vector<TJANoteData>& notes, size_t index, const ChartData& chart) {
	const TJANoteData& note = notes[index];
	NoteTransform v;
	if (note.JPOSFlag != 0) {
		v.jpos = true;
		v.jposSec = note.JPOSMotionSec;
		v.jposX = note.JPOSMotionPx_x;
		v.jposY = note.JPOSMotionPx_y;
	}
	std::tie(v.scrollX, v.scrollY) = chart.ScrollOf(note);
	v.suddenSpawn = note.SuddenSpawnSec;
	v.suddenMotion = note.SuddenMotionSec;
	v.bpm = note.BPM;
	v.beat = note.Beat;
	v.barlineShown = BarlineShownAt(notes, index, chart.BarlineDatas);
	return v;
}

NoteTransform NoteTransform::SeenLater(double seconds) const {
	NoteTransform v = *this;
	v.spawnSec += seconds;
	v.vanishSec += seconds;
	return v;
}

bool NoteTransform::Same(Group group, const NoteTransform& other) const {
	if (group == Group::Jpos) {
		if (jpos != other.jpos) { return false; }
		if (!jpos) { return true; }
		if (jposDefault != other.jposDefault || std::abs(jposSec - other.jposSec) > kEpsilon) { return false; }
		return jposDefault || (std::abs(jposX - other.jposX) <= kEpsilon && std::abs(jposY - other.jposY) <= kEpsilon);
	}
	if (group == Group::BarlineShow) { return barlineShown == other.barlineShown; }
	if (group == Group::Dummy) { return dummy == other.dummy; }
	if (group == Group::Spawn) {
		return spawn == other.spawn && vanish == other.vanish && (!spawn || !Differs(spawnSec, other.spawnSec)) && (!vanish || !Differs(vanishSec, other.vanishSec));
	}
	for (Field field : FieldsOf(group)) {
		if (Differs(this->*field, other.*field)) { return false; }
	}
	return true;
}

bool NoteTransform::SameAll(const NoteTransform& other) const {
	for (int g = 0; g < GroupCount; ++g) {
		if (!Same((Group)g, other)) { return false; }
	}
	return true;
}

void NoteTransform::Copy(Group group, const NoteTransform& from) {
	if (group == Group::Jpos) {
		jpos = from.jpos;
		jposDefault = from.jposDefault;
		for (Field field : FieldsOf(group)) { this->*field = from.*field; }
		return;
	}
	if (group == Group::BarlineShow) {
		barlineShown = from.barlineShown;
		return;
	}
	if (group == Group::Dummy) {
		dummy = from.dummy;
		return;
	}
	if (group == Group::Spawn) {
		spawn = from.spawn;
		spawnSec = from.spawnSec;
		vanish = from.vanish;
		vanishSec = from.vanishSec;
		return;
	}
	for (Field field : FieldsOf(group)) { this->*field = from.*field; }
}

void NoteTransform::CopySpawnHalf(bool spawnHalf, const NoteTransform& from) {
	if (spawnHalf) {
		spawn = from.spawn;
		spawnSec = from.spawnSec;
	}
	else {
		vanish = from.vanish;
		vanishSec = from.vanishSec;
	}
}

bool NoteTransform::WritesSpawn(std::string_view line) {
	const std::string kind = FirstArgument(line);
	return kind == "Spawn" || kind == "1";
}

bool NoteTransform::WritesVanish(std::string_view line) {
	const std::string kind = FirstArgument(line);
	return kind == "Vanish" || kind == "2";
}

// ------------------------------------------------------------
// 見える区間
// ------------------------------------------------------------

VisibleSpan VisibleSpan::Of(const NoteTransform& value) {
	VisibleSpan span;
	if (value.suddenSpawn > 0 || value.suddenMotion > 0) {
		if (value.suddenSpawn < AlwaysSec) { span.appear = value.suddenSpawn; }
		if (value.suddenMotion < value.suddenSpawn - kEpsilon) { span.move = value.suddenMotion; }
	}
	if (value.spawn && (!span.appear || value.spawnSec < *span.appear)) { span.appear = value.spawnSec; }
	if (value.vanish) { span.vanish = value.vanishSec; }
	return span;
}

void VisibleSpan::Write(NoteTransform& value, bool tmg, bool sudden) const {
	value.suddenSpawn = value.suddenMotion = 0;
	value.spawn = value.vanish = false;
	value.spawnSec = value.vanishSec = 0;
	if (move) {
		value.suddenSpawn = (std::max)(appear.value_or(AlwaysSec), 0.0);
		value.suddenMotion = *move;
	}
	else if (appear && *appear > 0 && (sudden || !tmg)) { value.suddenSpawn = value.suddenMotion = *appear; }
	else if (appear && tmg) {
		value.spawn = true;
		value.spawnSec = *appear;
	}
	if (vanish && tmg) {
		value.vanish = true;
		value.vanishSec = *vanish;
	}
}

bool VisibleSpan::operator==(const VisibleSpan& other) const {
	auto same = [](const std::optional<double>& a, const std::optional<double>& b) {
		return a.has_value() == b.has_value() && (!a || std::abs(*a - *b) <= 1e-6); // (命令に書く数は小数 6 桁まで)
	};
	return same(appear, other.appear) && same(move, other.move) && same(vanish, other.vanish);
}

// ------------------------------------------------------------
// GRADATION の設定
// ------------------------------------------------------------

void GradationSetting::SpreadTimes(size_t count) {
	times.resize(count);
	for (size_t k = 0; k < count; ++k) { times[k] = count > 1 ? (double)k / (double)(count - 1) : 0; }
}

void GradationSetting::SetEase(size_t segment, const GradationEase& ease) {
	if (segment < each.size()) {
		each[segment] = ease;
		return;
	}
	mode = (int)ease.mode;
	curve = (int)ease.curve;
}

void GradationSetting::SetEach(bool on, size_t segments, size_t segment) {
	const GradationEase ease = EaseOf(segment);
	each.clear();
	if (on) { each.assign(segments, ease); }
	else { SetEase(segment, ease); }
}

bool GradationSetting::EvenTimes() const {
	for (size_t k = 0; k < times.size(); ++k) {
		if (std::abs(times[k] - (double)k / (double)(std::max)(times.size() - 1, (size_t)1)) > 1e-6) { return false; }
	}
	return true;
}

// ------------------------------------------------------------
// 譜面に書いてあった GRADATION
// ------------------------------------------------------------

GradationRead GradationRead::Of(const ChartData& chart, size_t index, const NoteTransform& base, double addScroll) {
	GradationRead read;
	const double add = addScroll != 0 ? addScroll : 1; // (スクロール: 書いてある値 × AddSCROLL が読み込んだ値)
	const GradationData* gradation = index < chart.TMGNoteDatas.size() ? chart.GradationOf(chart.TMGNoteDatas[index]) : nullptr;
	if (gradation == nullptr || gradation->Flag != GradationType::Start) { return read; }
	const GradationData& g = *gradation;
	using P = GradationParamType;
	size_t count = 0;
	for (const GradationTrack& track : g.Tracks) {
		if (track.formula) { return read; } // (#VARIABLE の a~b を使った式: 値の並びが式の入力なので、そのままは出せない)
		count = (std::max)(count, track.values.size());
	}
	if (count < 2) { return read; }
	read.ok = true;
	read.setting.mode = std::clamp((int)g.EaseOf(0).mode, 0, (int)std::size(GradationSetting::ModeNames) - 1);
	read.setting.curve = std::clamp((int)g.EaseOf(0).curve, 0, (int)std::size(GradationSetting::CurveNames) - 1);
	if (g.Eases.size() + 1 == count) { read.setting.each = g.Eases; }
	read.setting.offsetSec = g.OffsetSec;
	read.setting.motionSec = g.MotionTime;
	read.keys.assign(count, base);
	if (g.KeyTimes.size() == count) { read.setting.times = g.KeyTimes; }
	else { read.setting.SpreadTimes(count); }
	// k 番目のキー (時刻 k / (count - 1)) の値。値の数が違う命令は、その命令の値の並びを直線で見積もる
	auto valueAt = [&](P param, size_t k, double fallback) {
		const std::span<const double> values = g.Values(param);
		if (values.empty()) { return fallback; }
		if (values.size() == 1) { return values[0]; }
		if (values.size() == count) { return values[k]; }
		read.approximate = true;
		const double at = (double)k / (double)(count - 1) * (double)(values.size() - 1);
		const auto i = (std::min)((size_t)at, values.size() - 2);
		return values[i] + (values[i + 1] - values[i]) * (at - (double)i);
	};
	auto has = [&](P param) { return g.Values(param).size() > 1; };
	auto mark = [&](Group group) { read.moving[(size_t)group] = true; };
	const bool polar = !g.Values(P::ScrollRadius).empty() || !g.Values(P::ScrollTheta).empty();
	if (polar) {
		read.polar = true;
		read.polarDiv = valueAt(P::ScrollDivValue, 0, 360);
		if (!(read.polarDiv > 0)) { read.polarDiv = 360; }
		read.polarSeries.div = read.polarDiv;
		for (size_t k = 0; k < count; ++k) {
			const double radius = valueAt(P::ScrollRadius, k, std::hypot(base.scrollX, base.scrollY));
			const double div = valueAt(P::ScrollDivValue, k, read.polarDiv);
			const double theta = valueAt(P::ScrollTheta, k, 0);
			const double angle = 2 * std::numbers::pi / (div > 0 ? div : 360) * theta;
			read.keys[k].scrollX = radius * std::cos(angle);
			read.keys[k].scrollY = -radius * std::sin(angle);
			// (分割数がキーごとに違えば、読んだときの分割数の単位にして覚える)
			read.polarSeries.radius.push_back(radius / add);
			read.polarSeries.theta.push_back(div > 0 && div != read.polarDiv ? theta / div * read.polarDiv : theta);
		}
		read.setting.polarTurns = read.polarSeries.turns = read.polarSeries.CountTurns();
		mark(Group::Scroll);
	}
	else if (has(P::Scroll) || has(P::Scrolli)) {
		for (size_t k = 0; k < count; ++k) {
			read.keys[k].scrollX = valueAt(P::Scroll, k, base.scrollX);
			read.keys[k].scrollY = valueAt(P::Scrolli, k, base.scrollY); // (Scrolli は画面の向きで持っている)
		}
		mark(Group::Scroll);
	}
	auto fill = [&](std::initializer_list<std::pair<P, double NoteTransform::*>> fields, Group group, double scale = 1) {
		bool any = false;
		for (const auto& [param, field] : fields) { any = any || has(param); }
		if (!any) { return; }
		for (size_t k = 0; k < count; ++k) {
			for (const auto& [param, field] : fields) { read.keys[k].*field = valueAt(param, k, base.*field / scale) * scale; }
		}
		mark(group);
	};
	fill({ { P::JudgeDelayX, &NoteTransform::hitX }, { P::JudgeDelayY, &NoteTransform::hitY } }, Group::Hit);
	fill({ { P::JudgeDelaySec, &NoteTransform::delaySec } }, Group::Delay);
	fill({ { P::Size, &NoteTransform::size } }, Group::Size);
	fill({ { P::Angle, &NoteTransform::angle } }, Group::Angle, 180 / std::numbers::pi); // (Angle はラジアンで持っている)
	fill({ { P::BarlineSizeW, &NoteTransform::barlineW }, { P::BarlineSizeH, &NoteTransform::barlineH } }, Group::Barline);
	fill({ { P::ColorR, &NoteTransform::colorR }, { P::ColorG, &NoteTransform::colorG }, { P::ColorB, &NoteTransform::colorB } }, Group::Color);
	fill({ { P::Alpha, &NoteTransform::alpha } }, Group::Alpha);
	return read;
}

// ------------------------------------------------------------
// 命令
// ------------------------------------------------------------

std::string TransformWriter::Number(double value) { return NumberParse::ToTrimmed(value, 6); }

double TransformWriter::PolarTheta(const NoteTransform& value) const {
	const double div = polarDiv > 0 ? polarDiv : 360;
	return std::atan2(-value.scrollY, value.scrollX) / (2 * std::numbers::pi / div);
}

NoteTransform TransformWriter::Plain(const NoteTransform& value) const {
	NoteTransform plain = value;
	if (addScroll != 0) {
		plain.scrollX /= addScroll;
		plain.scrollY /= addScroll;
	}
	return plain;
}

bool TransformWriter::Gradable(Group group) {
	switch (group) {
	case Group::BarlineShow: case Group::Sudden: case Group::Spawn: case Group::Dummy: case Group::Jpos: case Group::Bpm: case Group::HiSpeed: case Group::Measure: return false;
	default: return true;
	}
}

bool TransformWriter::Near(Group group, const NoteTransform& a, const NoteTransform& b) {
	const std::span<const Field> fields = FieldsOf(group);
	if (fields.empty() || group == Group::Jpos) { return a.Same(group, b); }
	return std::all_of(fields.begin(), fields.end(), [&](Field field) { return std::abs(a.*field - b.*field) <= 1e-4 * (std::max)(1.0, std::abs(b.*field)); });
}

std::string TransformWriter::MeasureText(double beat) const {
	// 分母が 4 の倍数の分数 (4/4・3/4・7/8 など) で書けなければ、.tmg は数、.tja は 4 を分母にした分数 (命令に書く桁で同じなら、書けたとみなす)
	for (const int denominator : { 4, 8, 12, 16, 24, 32, 48, 64, 96, 192 }) {
		const double numerator = std::round(beat * denominator);
		if (std::abs(beat - numerator / denominator) < 1e-6) { return Number(numerator) + "/" + std::to_string(denominator); }
	}
	return tmg ? Number(beat) : Number(beat * 4) + "/4";
}

bool TransformWriter::Read(const std::string& line, const Localization& lang, NoteTransform& value, NoteTransform::GroupMask& touched) const {
	const std::string_view name = NoteEditing::CommandNameOf(line);
	auto touch = [&touched](Group group) { touched[(size_t)group] = true; };
	if (name == "#BARLINEON" || name == "#BARLINEOFF") {
		value.barlineShown = name == "#BARLINEON";
		touch(Group::BarlineShow);
		return true;
	}
	if (!tmg) {
		const std::string rest = Text::Trim(line.substr((std::min)(line.find(name) + name.size(), line.size())));
		std::vector<std::string> parts;
		for (const std::string& part : Text::Split(rest, name == "#MEASURE" ? '/' : ' ')) {
			if (!Text::Trim(part).empty()) { parts.push_back(Text::Trim(part)); }
		}
		// (ゲームと同じ読み方。"inf" も読む)
		auto parse = [&](const std::string& text) {
			try { return ChartSyntax::TjaReal(text); }
			catch (const std::exception&) { throw FormulaError(lang.Format("「{0}」の数を読めません", line)); }
		};
		auto number = [&](size_t i) { return i < parts.size() ? parse(parts[i]) : 0.0; };
		if (name == "#SCROLL") {
			const std::optional<ChartSyntax::ComplexScroll> complex = rest.find('i') != std::string::npos ? ChartSyntax::SplitComplexScroll("#SCROLL " + rest) : std::nullopt;
			value.scrollX = (complex ? parse(complex->real) : number(0)) * addScroll;
			const double imag = complex ? parse(complex->imag) * (complex->plus ? 1 : -1) * addScroll : 0;
			value.scrollY = imagDown ? imag : -imag;
			touch(Group::Scroll);
			return true;
		}
		if (name == "#SUDDEN") {
			value.suddenSpawn = number(0);
			value.suddenMotion = number(1);
			touch(Group::Sudden);
			return true;
		}
		if (name == "#JPOSSCROLL") {
			value.jpos = true;
			value.jposSec = number(0);
			// (距離は複素数でもよい: 虚部で縦。向きは 1 で書いた向きのまま、0 か省くと逆。ゲームの読み方と同じ ChartSyntax::TjaComplex)
			std::pair<double, double> distance;
			try { distance = ChartSyntax::TjaComplex(parts.size() > 1 ? parts[1] : "0"); }
			catch (const std::exception&) { throw FormulaError(lang.Format("「{0}」の数を読めません", line)); }
			const double sign = number(2) == 1 ? 1 : -1;
			value.jposX = distance.first * sign;
			value.jposY = distance.second * sign;
			touch(Group::Jpos);
			return true;
		}
		if (name == "#BPMCHANGE") {
			value.bpm = number(0);
			touch(Group::Bpm);
			return true;
		}
		if (name == "#MEASURE") {
			value.beat = number(1) != 0 ? number(0) / number(1) : number(0);
			touch(Group::Measure);
			return true;
		}
		return false;
	}
	if (line.find('(') == std::string::npos) { return false; }
	const std::vector<std::string> args = ChartSyntax::Arguments(line);
	auto number = [&](size_t i) { return i < args.size() ? Formula::Evaluate(args[i], lang) : 0.0; };
	auto kind = [&](const char* word, const char* digit) { return !args.empty() && (args[0] == word || args[0] == digit); };
	if (name == "#SCROLL" && args.size() <= 3) {
		if (args.size() == 3) {
			const double radius = number(0), angle = 2 * std::numbers::pi / number(1) * number(2);
			value.scrollX = radius * std::cos(angle) * addScroll;
			value.scrollY = -radius * std::sin(angle) * addScroll;
		}
		else {
			value.scrollX = number(0) * addScroll;
			value.scrollY = args.size() == 2 ? -number(1) * addScroll : 0;
		}
		touch(Group::Scroll);
		return true;
	}
	if (name == "#JUDGEDELAY") {
		const bool both = kind("Sec_Pos", "3"), sec = kind("Sec", "1"), pos = kind("Pos", "2");
		value.delaySec = sec || both ? number(1) : 0;
		value.hitX = pos ? number(1) : both ? number(2) : 0;
		value.hitY = pos ? number(2) : both ? number(3) : 0;
		touch(Group::Hit);
		touch(Group::Delay);
		return true;
	}
	if (name == "#NOTESPAWN") {
		if (kind("Spawn", "1")) {
			value.spawn = true;
			value.spawnSec = number(1);
		}
		else if (kind("Vanish", "2")) {
			value.vanish = true;
			value.vanishSec = number(1);
		}
		else { value.spawn = value.vanish = false; }
		touch(Group::Spawn);
		return true;
	}
	if (name == "#JPOSSCROLL" && args.size() >= 2) {
		value.jpos = true;
		value.jposSec = number(0);
		value.jposDefault = args[1] == "Default" || (args.size() > 2 && args[2] == "Default");
		value.jposX = value.jposDefault ? 0 : number(1);
		value.jposY = value.jposDefault ? 0 : number(2);
		touch(Group::Jpos);
		return true;
	}
	if (name == "#DUMMYSTART" || name == "#DUMMYEND") {
		value.dummy = name == "#DUMMYSTART";
		touch(Group::Dummy);
		return true;
	}
	// 数を順に並べる命令
	class Plain {
	public:
		std::string_view name;
		Group group;
	};
	constexpr Plain plain[] = {
		{ "#SIZE", Group::Size }, { "#ANGLE", Group::Angle }, { "#COLOR", Group::Color }, { "#ALPHA", Group::Alpha }, { "#BARLINESIZE", Group::Barline },
		{ "#SUDDEN", Group::Sudden }, { "#BPMCHANGE", Group::Bpm }, { "#HISPEED", Group::HiSpeed }, { "#MEASURE", Group::Measure },
	};
	for (const Plain& item : plain) {
		if (name != item.name) { continue; }
		const std::span<const Field> fields = FieldsOf(item.group);
		if (args.size() != fields.size()) { return false; }
		for (size_t i = 0; i < fields.size(); ++i) { value.*fields[i] = number(i); }
		touch(item.group);
		return true;
	}
	return false;
}

std::string TransformWriter::SecText(double sec) const {
	if (tmg && secDivision > 0 && secBpm > 0) {
		// 1 小節 (240 ÷ BPM 秒) の k / 分割数 にちょうど合えば、式で書く
		const double steps = sec / (240 / secBpm / secDivision);
		const double rounded = std::round(steps);
		if (std::abs(steps - rounded) < 1e-6 && std::abs(rounded) < 1e9) {
			const auto k = (long long)rounded;
			if (k == 0) { return "0"; }
			const long long divisor = std::gcd(std::abs(k), (long long)secDivision);
			const long long numerator = std::abs(k) / divisor, denominator = secDivision / divisor;
			std::string text = std::string(k < 0 ? "-" : "") + "240/" + Number(secBpm);
			if (numerator != 1) { text += "*" + std::to_string(numerator); }
			if (denominator != 1) { text += "/" + std::to_string(denominator); }
			return text;
		}
	}
	return Number(sec);
}

std::vector<std::string> TransformWriter::Commands(const NoteTransform& from, const NoteTransform& to, bool barline, std::vector<std::string>* removed, const NoteTransform::GroupMask& forced) const {
	std::vector<std::string> commands;
	auto changed = [&](Group group) { return forced[(size_t)group] || !from.Same(group, to); };

	if (changed(Group::Bpm)) { commands.push_back(tmg ? "#BPMCHANGE(" + Number(to.bpm) + ")" : "#BPMCHANGE " + Number(to.bpm)); }
	if (changed(Group::Measure)) { commands.push_back(tmg ? "#MEASURE(" + MeasureText(to.beat) + ")" : "#MEASURE " + MeasureText(to.beat)); }
	if (tmg && changed(Group::HiSpeed)) { commands.push_back("#HISPEED(" + Number(to.hiSpeed) + ")"); }
	// 判定枠を動かす (.tja: #JPOSSCROLL 秒 距離 向き (1 で右、0 で左)。縦にも動かすなら、距離を複素数 x+yi で書いて向き 1 (虚部が正なら下))
	if (changed(Group::Jpos) && !daijiro) {
		if (!to.jpos) {
			if (removed != nullptr) { removed->push_back("#JPOSSCROLL"); }
		}
		else if (!tmg) {
			if (to.jposY == 0) { commands.push_back("#JPOSSCROLL " + Number(to.jposSec) + " " + Number(std::abs(to.jposX)) + " " + (to.jposX < 0 ? "0" : "1")); }
			else {
				commands.push_back("#JPOSSCROLL " + Number(to.jposSec) + " " + Number(to.jposX) + (to.jposY < 0 ? "-" : "+") + Number(std::abs(to.jposY)) + "i 1");
			}
		}
		else if (to.jposDefault) {
			commands.push_back("#JPOSSCROLL(" + SecText(to.jposSec) + ", Default, Default)");
		}
		else {
			commands.push_back("#JPOSSCROLL(" + SecText(to.jposSec) + ", " + Number(to.jposX) + ", " + Number(to.jposY) + ")");
		}
	}

	if (changed(Group::Scroll)) {
		const NoteTransform plain = Plain(to); // (文に書く単位)
		const double real = plain.scrollX;
		const double up = -plain.scrollY; // 譜面の表記の虚部 (上が正)
		if (!tmg) {
			const double imag = imagDown ? plain.scrollY : up;
			commands.push_back(Differs(imag, 0) ? "#SCROLL " + Number(real) + (imag < 0 ? "-" : "+") + Number(std::abs(imag)) + "i" : "#SCROLL " + Number(real));
		}
		else if (polar) {
			commands.push_back("#SCROLL(" + Number(std::hypot(plain.scrollX, plain.scrollY)) + ", " + Number(polarDiv > 0 ? polarDiv : 360) + ", " + Number(PolarTheta(plain)) + ")");
		}
		else {
			commands.push_back(Differs(up, 0) ? "#SCROLL(" + Number(real) + ", " + Number(up) + ")" : "#SCROLL(" + Number(real) + ")");
		}
	}
	if (changed(Group::Sudden) && !daijiro) {
		commands.push_back(tmg ? "#SUDDEN(" + SecText(to.suddenSpawn) + ", " + SecText(to.suddenMotion) + ")" : "#SUDDEN " + Number(to.suddenSpawn) + " " + Number(to.suddenMotion));
	}
	if (barline && changed(Group::BarlineShow)) {
		// (向かいの命令がすぐ上にあれば消す)
		if (removed != nullptr) { removed->push_back(to.barlineShown ? "#BARLINEOFF" : "#BARLINEON"); }
		commands.push_back(std::string(to.barlineShown ? "#BARLINEON" : "#BARLINEOFF") + (tmg ? "()" : ""));
	}
	if (!tmg) { return commands; }

	if (changed(Group::Dummy)) {
		if (removed != nullptr) { removed->push_back(to.dummy ? "#DUMMYEND" : "#DUMMYSTART"); }
		commands.push_back(to.dummy ? "#DUMMYSTART()" : "#DUMMYEND()");
	}
	if (changed(Group::Hit) || changed(Group::Delay)) {
		const bool moved = Differs(to.hitX, 0) || Differs(to.hitY, 0);
		const bool delayed = Differs(to.delaySec, 0);
		const std::string position = Number(to.hitX) + ", " + Number(to.hitY);
		if (moved && delayed) { commands.push_back("#JUDGEDELAY(Sec_Pos, " + SecText(to.delaySec) + ", " + position + ")"); }
		else if (moved) { commands.push_back("#JUDGEDELAY(Pos, " + position + ")"); }
		else if (delayed) { commands.push_back("#JUDGEDELAY(Sec, " + SecText(to.delaySec) + ")"); }
		else { commands.push_back("#JUDGEDELAY(Init)"); }
	}
	if (changed(Group::Size)) { commands.push_back("#SIZE(" + Number(to.size) + ")"); }
	if (changed(Group::Angle)) { commands.push_back("#ANGLE(" + Number(to.angle) + ")"); }
	if (barline && changed(Group::Barline)) { commands.push_back("#BARLINESIZE(" + Number(to.barlineW) + ", " + Number(to.barlineH) + ")"); }
	if (changed(Group::Color)) { commands.push_back("#COLOR(" + Number(to.colorR) + ", " + Number(to.colorG) + ", " + Number(to.colorB) + ")"); }
	if (changed(Group::Alpha)) { commands.push_back("#ALPHA(" + Number(to.alpha) + ")"); }
	if (changed(Group::Spawn)) {
		// (前の命令は書き換えるので、出る・消えるの今の値をそのまま、起こる順に並べる (初めに出ているかは 1 つ目で決まる)。どちらも無ければ初めに戻す。
		//  片方だけをやめる命令は無いので、前に効いていた片方をやめるなら、初めに戻してから残りを書く)
		const std::string spawn = "#NOTESPAWN(Spawn, " + SecText(to.spawnSec) + ")", vanish = "#NOTESPAWN(Vanish, " + SecText(to.vanishSec) + ")";
		const bool vanishFirst = to.spawn && to.vanish && to.vanishSec > to.spawnSec;
		if ((from.spawn && !to.spawn) || (from.vanish && !to.vanish) || (!to.spawn && !to.vanish)) { commands.push_back("#NOTESPAWN(Init)"); }
		if (vanishFirst) { commands.push_back(vanish); }
		if (to.spawn) { commands.push_back(spawn); }
		if (to.vanish && !vanishFirst) { commands.push_back(vanish); }
	}
	return commands;
}

int PolarSeries::CountTurns() const {
	double extra = 0;
	for (size_t k = 1; k < theta.size(); ++k) {
		const double delta = theta[k] - theta[k - 1];
		extra += delta - std::remainder(delta, div);
	}
	return (int)std::lround(extra / div);
}

PolarSeries TransformWriter::PolarOf(std::span<const NoteTransform> keys, const GradationSetting& setting, std::span<const NoteTransform> knownKeys, const PolarSeries* known) const {
	// 角度は前のキーから近い向きへ回し (1 回転を超えて飛ばない。半周ちょうどなら反時計回り)、回る数を、キーの間に 1 回転ずつ割り振って足す
	// (途中のキーの向きは変えない。割り切れない分は後ろのキーの間へ)。
	// 書いてあったものを書き直すときは、スクロールを変えなかったキーは書いてあったまま。変えたキーは、書いてあった半径の符号のまま、
	// そのキーに書いてあった角度にいちばん近い向きにする (回った数も残る。半周ちょうどなら、前のキーに近い方)。
	// 回る数は、読んだときから変えた分だけを割り振る
	PolarSeries series;
	series.div = polarDiv > 0 ? polarDiv : 360;
	const double div = series.div;
	const bool keep = known != nullptr && known->Fits(keys.size()) && knownKeys.size() == keys.size() && known->div == div;
	const double eps = 1e-9 * div;
	const int extraTurns = setting.polarTurns - (keep ? known->turns : 0);
	double previous = 0;
	for (size_t k = 0; k < keys.size(); ++k) {
		double r = 0, value = 0;
		if (keep && keys[k].Same(Group::Scroll, knownKeys[k])) {
			r = known->radius[k];
			value = known->theta[k];
		}
		else {
			const NoteTransform plain = Plain(keys[k]);
			r = std::hypot(plain.scrollX, plain.scrollY);
			value = PolarTheta(plain);
			if (keep && known->radius[k] < 0) { // (負の半径: 向きを半周回して、同じ点を指す)
				r = -r;
				value += div / 2;
			}
			if (keep) {
				const double original = known->theta[k];
				double offset = std::remainder(value - original, div);
				if (std::abs(std::abs(offset) - div / 2) < eps) { offset = k > 0 && previous < original ? -div / 2 : div / 2; }
				value = original + offset;
			}
			else if (k > 0) {
				double step = std::remainder(value - previous, div);
				if (std::abs(step + div / 2) < eps) { step = div / 2; }
				value = previous + step;
			}
		}
		previous = value;
		const double turns = std::trunc((double)extraTurns * (double)k / (double)(keys.size() - 1));
		series.radius.push_back(r);
		series.theta.push_back(value + turns * div);
	}
	series.turns = series.CountTurns();
	return series;
}

std::vector<std::string> TransformWriter::GradationBlock(std::span<const NoteTransform> keys, const GradationSetting& setting, bool barline,
	std::span<const NoteTransform> knownKeys, const PolarSeries* known) const {
	std::vector<std::string> values;
	if (!tmg || keys.size() < 2) { return values; }
	// キーのどれかが始めの値と違うまとまりだけを、全部のキーの値で書く (値の数をそろえて、キーの時刻を命令どうしで合わせる)
	auto changed = [&](Group group) {
		if (group == Group::Scroll && polar && setting.polarTurns != 0) { return true; } // (1 周回るものは、キーの向きが同じでも書く)
		// (書いてあった半径・角度の並びが変わるものも: 半径が 0 を通るなど、キーの向きが同じでも間で動く)
		if (group == Group::Scroll && polar && known != nullptr && known->Fits(keys.size()) && knownKeys.size() == keys.size() && known->Varies()) { return true; }
		return std::any_of(keys.begin() + 1, keys.end(), [&](const NoteTransform& key) { return !keys.front().Same(group, key); });
	};
	auto number = [](double NoteTransform::* field) { return [field](const NoteTransform& key) { return Number(key.*field); }; };

	if (changed(Group::Scroll)) {
		if (polar) {
			// 極座標: 半径と角度を変える (角度をまっすぐ変えるので、向きが回る)
			const PolarSeries series = PolarOf(keys, setting, knownKeys, known);
			const auto texts = [](const std::vector<double>& numbers) {
				std::vector<std::string> out;
				for (const double value : numbers) { out.push_back(Number(value)); }
				return out;
			};
			values.push_back("#SCROLL(" + Join(texts(series.radius)) + ", " + Number(series.div) + ", " + Join(texts(series.theta)) + ")");
		}
		else {
			const double add = addScroll != 0 ? addScroll : 1;
			values.push_back("#SCROLL(" + Series(keys, [add](const NoteTransform& key) { return Number(key.scrollX / add); }) + ", " + Series(keys, [add](const NoteTransform& key) { return Number(-key.scrollY / add); }) + ")");
		}
	}
	if (changed(Group::Hit) || changed(Group::Delay)) {
		const std::string seconds = Series(keys, [this](const NoteTransform& key) { return SecText(key.delaySec); });
		const std::string position = Series(keys, number(&NoteTransform::hitX)) + ", " + Series(keys, number(&NoteTransform::hitY));
		const bool moved = std::any_of(keys.begin(), keys.end(), [](const NoteTransform& key) { return Differs(key.hitX, 0) || Differs(key.hitY, 0); });
		const bool delayed = std::any_of(keys.begin(), keys.end(), [](const NoteTransform& key) { return Differs(key.delaySec, 0); });
		if (moved && delayed) { values.push_back("#JUDGEDELAY(Sec_Pos, " + seconds + ", " + position + ")"); }
		else if (delayed) { values.push_back("#JUDGEDELAY(Sec, " + seconds + ")"); }
		else { values.push_back("#JUDGEDELAY(Pos, " + position + ")"); }
	}
	if (changed(Group::Size)) { values.push_back("#SIZE(" + Series(keys, number(&NoteTransform::size)) + ")"); }
	if (changed(Group::Angle)) { values.push_back("#ANGLE(" + Series(keys, number(&NoteTransform::angle)) + ")"); }
	if (barline && changed(Group::Barline)) { values.push_back("#BARLINESIZE(" + Series(keys, number(&NoteTransform::barlineW)) + ", " + Series(keys, number(&NoteTransform::barlineH)) + ")"); }
	if (changed(Group::Color)) {
		values.push_back("#COLOR(" + Series(keys, number(&NoteTransform::colorR)) + ", " + Series(keys, number(&NoteTransform::colorG)) + ", " + Series(keys, number(&NoteTransform::colorB)) + ")");
	}
	if (changed(Group::Alpha)) { values.push_back("#ALPHA(" + Series(keys, number(&NoteTransform::alpha)) + ")"); }
	if (values.empty()) { return values; }

	// (進み方・曲線: 区間ごとに違えば並びで)
	std::vector<GradationEase> eases;
	for (size_t k = 0; k + 1 < keys.size() && setting.each.size() + 1 == keys.size(); ++k) { eases.push_back(setting.EaseOf(k)); }
	if (eases.empty()) { eases.push_back(setting.EaseOf(0)); }
	const auto series = [&eases](auto&& index, const auto& names) {
		const bool same = std::all_of(eases.begin(), eases.end(), [&](const GradationEase& ease) { return index(ease) == index(eases.front()); });
		std::string text;
		for (size_t k = 0; k < (same ? 1 : eases.size()); ++k) { text += (k > 0 ? "~" : "") + std::string(names[(size_t)std::clamp(index(eases[k]), 0, (int)std::size(names) - 1)]); }
		return text;
	};
	const std::string modes = series([](const GradationEase& ease) { return (int)ease.mode; }, GradationSetting::ModeNames);
	const std::string curves = series([](const GradationEase& ease) { return (int)ease.curve; }, GradationSetting::CurveNames);
	// (キーの時刻: 等しい間隔なら省く)
	std::string times;
	if (setting.times.size() == keys.size() && !setting.EvenTimes()) {
		for (size_t k = 0; k < setting.times.size(); ++k) { times += (k > 0 ? "~" : ", ") + Number(setting.times[k]); }
	}
	std::vector<std::string> block;
	block.push_back("#GRADATION(Set, " + modes + ", " + curves + ", " + SecText(setting.offsetSec) + ", " + SecText(setting.motionSec) + times + ")");
	block.insert(block.end(), values.begin(), values.end());
	block.push_back("#GRADATION(Start)");
	return block;
}

} // namespace tmg
