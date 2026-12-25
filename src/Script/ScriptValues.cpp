#include "Script/ScriptValues.h"
#include "App/GameContext.h"
#include "Util/NumberParse.h"

namespace tmg {

namespace {

using Source = ScriptValues::Source;
using Where = ScriptValues::Where;

constexpr const char* kCourseNames[SongData::kCourseCount] = { "easy", "normal", "hard", "oni", "edit" };

const ChartData& Chart(const Source& s) { return s.ctx->session.chart; }

void Push(ScriptOut& out, double value) { out.Number(value); }
void Push(ScriptOut& out, long value) { out.Integer(value); }
void Push(ScriptOut& out, int value) { out.Integer(value); }
void Push(ScriptOut& out, bool value) { out.Bool(value); }
void Push(ScriptOut& out, const char* value) {
	if (value != nullptr) { out.String(value); }
	else { out.Nil(); }
}
void Push(ScriptOut& out, const std::string& value) { out.String(value); }

// 選曲画面で選んでいる曲 (Where::SongSelect の値だけが使う。Readable で確かめてある)
const SongData& CursorSong(const Source& s) { return s.ctx->songs.Songs()[(size_t)s.ctx->selection.cursorSong]; }

// 演奏している譜面の曲 (選曲画面から始めたときだけ。落とした譜面などは一覧の曲と違うので無い)
const SongData* PlayingSong(const Source& s) {
	const int index = s.ctx->selection.songIndex;
	const auto& songs = s.ctx->songs.Songs();
	if (index < 0 || index >= (int)songs.size() || songs[(size_t)index].path != Chart(s).SourcePath) { return nullptr; }
	return &songs[(size_t)index];
}

// 演奏の時計 (起きた時刻はこの時計で覚えている。結果画面では、演奏が終わったときの時刻のまま。まだ始まっていなければ 0)
double PlayClock(const Source& s) {
	const double now = s.ctx->session.anim[Anim::NowTime];
	return std::isfinite(now) && now != AnimationTimers::Never ? now : 0;
}

// 最後に起きてからの秒 (まだ起きていなければ nil)
void PushSince(ScriptOut& out, const Source& s, Anim id) {
	const double at = s.ctx->session.anim[id];
	if (at == AnimationTimers::Never || !std::isfinite(at)) { out.Nil(); }
	else { Push(out, PlayClock(s) - at); }
}

// 叩いている連打・風船の種類 (game.roll_kind。まだ叩いていなければ nullptr)
const char* RollKind(char type) {
	switch (type) {
	case '5': return "roll";
	case '6': return "big_roll";
	case '7': return "balloon";
	case '9': return "kusudama";
	default:  return nullptr;
	}
}

// 叩いている連打・風船が、まだ叩ける (続いている) か
bool Rolling(const Source& s) {
	const RollTally& roll = s.ctx->session.roll;
	bool active = false;
	Chart(s).ForEachNoteList([&](const auto& notes) {
		if (roll.note < 0 || roll.note >= (int)notes.size()) { return; }
		const auto& note = notes[(size_t)roll.note];
		active = roll.type == '7' || roll.type == '9' ? note.BalloonFlag == 1 && note.BalloonCount > 0 : note.RollFlag;
	});
	return active;
}

const char* BranchName(BranchType branch) {
	switch (branch) {
	case BranchType::Normal: return "normal";
	case BranchType::Expert: return "expert";
	case BranchType::Master: return "master";
	default:                 return "none";
	}
}

const char* ScrollName(SCROLLType type) {
	switch (type) {
	case SCROLLType::BMScroll: return "bmscroll";
	case SCROLLType::HBScroll: return "hbscroll";
	default:                   return "normal";
	}
}

const char* EnvironmentName(GameEnvironment environment) {
	switch (environment) {
	case GameEnvironment::Taikojiro:    return "taikojiro";
	case GameEnvironment::Taikodaijiro: return "taikodaijiro";
	case GameEnvironment::TJAPlayer:    return "tjaplayer";
	case GameEnvironment::OpenTaiko:    return "opentaiko";
	default:                            return "default";
	}
}

// 読める値の表 (変わらない)
constexpr ScriptValues::Value kValues[] = {
	// ---- どの画面でも ----
	{ "scene", Where::Anywhere, [](ScriptOut& out, const Source& s) { Push(out, ScriptValues::SceneName(s.scene)); } },
	{ "now", Where::Anywhere, [](ScriptOut& out, const Source& s) { Push(out, s.now); } },
	{ "delta", Where::Anywhere, [](ScriptOut& out, const Source& s) { Push(out, s.delta); } },
	{ "fps", Where::Anywhere, [](ScriptOut& out, const Source&) { Push(out, (double)sys::Fps()); } },
	{ "screen_width", Where::Anywhere, [](ScriptOut& out, const Source& s) { Push(out, s.ctx->skin.ScreenX); } },
	{ "screen_height", Where::Anywhere, [](ScriptOut& out, const Source& s) { Push(out, s.ctx->skin.ScreenY); } },
	{ "skin_name", Where::Anywhere, [](ScriptOut& out, const Source& s) { Push(out, s.ctx->skin.Name); } },
	{ "language", Where::Anywhere, [](ScriptOut& out, const Source& s) { Push(out, s.ctx->lang.Code()); } },
	{ "autoplay", Where::Anywhere, [](ScriptOut& out, const Source& s) { Push(out, s.ctx->config.AutoPlayFlag); } },
	{ "lane_x", Where::Anywhere, [](ScriptOut& out, const Source& s) { Push(out, s.ctx->skin.Lane.x); } },
	{ "lane_y", Where::Anywhere, [](ScriptOut& out, const Source& s) { Push(out, s.ctx->skin.Lane.y); } },
	{ "lane_width", Where::Anywhere, [](ScriptOut& out, const Source& s) { Push(out, s.ctx->skin.Lane.width); } },
	{ "lane_height", Where::Anywhere, [](ScriptOut& out, const Source& s) { Push(out, s.ctx->skin.Lane.height); } },
	{ "note_width", Where::Anywhere, [](ScriptOut& out, const Source& s) { Push(out, s.ctx->skin.Note.width); } },
	{ "note_height", Where::Anywhere, [](ScriptOut& out, const Source& s) { Push(out, s.ctx->skin.Note.height); } },
	{ "mouse_x", Where::Anywhere, [](ScriptOut& out, const Source& s) { Push(out, s.ctx->mouse.X()); } },
	{ "mouse_y", Where::Anywhere, [](ScriptOut& out, const Source& s) { Push(out, s.ctx->mouse.Y()); } },

	// ---- 譜面 ----
	{ "title", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, Chart(s).Title); } },
	{ "subtitle", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, Chart(s).SubTitle); } },
	{ "title_visible", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, Chart(s).TitleDispFlag); } },
	{ "subtitle_visible", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, Chart(s).SubTitleDispFlag); } },
	{ "course", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, Chart(s).SourceCourse); } },
	{ "course_name", Where::Chart, [](ScriptOut& out, const Source& s) {
		const int course = Chart(s).SourceCourse;
		if (course >= 0 && course < SongData::kCourseCount) { Push(out, kCourseNames[course]); }
		else { out.Nil(); }
	} },
	{ "level", Where::Chart, [](ScriptOut& out, const Source& s) {
		const SongData* song = PlayingSong(s);
		const int course = Chart(s).SourceCourse;
		if (song != nullptr && course >= 0 && course < SongData::kCourseCount) { Push(out, song->level[course]); }
		else { out.Nil(); }
	} },
	{ "chart_type", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, Chart(s).TMGChartFlag ? "tmg" : "tja"); } },
	{ "environment", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, EnvironmentName(Chart(s).Environment)); } },
	{ "scroll_type", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, ScrollName(Chart(s).ScrollType)); } },
	{ "play_speed", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, Chart(s).PlaySpeed); } },
	{ "note_total", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, Chart(s).SoulMaxProgress / 100); } }, // (魂ゲージの最大は音符の数 × 100)

	// ---- 進行 ----
	{ "time", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, Chart(s).NowTime - Chart(s).BlankTime); } },
	{ "bpm", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, Chart(s).NowBPM); } },
	{ "hispeed", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, Chart(s).TMGChartFlag ? Chart(s).NowHiSpeed : 1.0); } },
	{ "bar", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, s.CurrentBar().index); } },
	{ "bar_count", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, (std::max)(0, (int)Chart(s).BarlineDatas.size() - 1)); } },
	{ "bar_progress", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, s.CurrentBar().progress); } },
	{ "gogo", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, Chart(s).GOGOFlag); } },
	// (太鼓さん大次郎の再現で、今の段が隠れたままなら "none"。DaijiroLaneState)
	{ "branch", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, BranchName(Chart(s).DaijiroLane.hidden ? BranchType::Null : Chart(s).NowBranchFlag)); } },
	{ "branch_from", Where::Chart, [](ScriptOut& out, const Source& s) {
		if (const auto move = BranchTransition::Ends(Chart(s).NowBranchAnimation)) { Push(out, BranchName(move->first)); }
		else { out.Nil(); }
	} },
	{ "branch_to", Where::Chart, [](ScriptOut& out, const Source& s) {
		if (const auto move = BranchTransition::Ends(Chart(s).NowBranchAnimation)) { Push(out, BranchName(move->second)); }
		else { out.Nil(); }
	} },
	{ "branch_progress", Where::Chart, [](ScriptOut& out, const Source& s) {
		if (!BranchTransition::Ends(Chart(s).NowBranchAnimation)) { out.Nil(); }
		else { Push(out, std::clamp(Chart(s).BranchMotionProgress(PlayClock(s) - s.ctx->session.anim[Anim::Branch]), 0.0, 1.0)); }
	} },
	{ "level_hold", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, Chart(s).LevelHold); } },
	{ "lyric", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, Chart(s).NowLyric()); } },
	{ "paused", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, Chart(s).ChartCreateMode); } },
	// ---- 一時停止 (演奏中の Esc) ----
	{ "pause_menu", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, s.scene == SceneId::Playing && s.ctx->session.pause.open); } },
	{ "pause_cursor", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, s.ctx->session.pause.cursor + 1); } },
	{ "pause_items", Where::Chart, [](ScriptOut& out, const Source& s) {
		const Localization& lang = s.ctx->lang;
		const std::string items[PlaySession::PauseMenu::ItemCount] = { lang.Tr("続ける"), lang.Tr("やり直す"), lang.Tr("選曲画面へ") };
		ScriptTable table;
		table.items.assign(std::begin(items), std::end(items));
		out.Table(table);
	} },
	{ "pause_title", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, s.ctx->lang.Tr("一時停止")); } },
	{ "pause_hint", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, s.ctx->lang.Tr("↑↓・カッ: 選ぶ    Enter・Space・ドン: 決める    Esc: 続ける")); } },
	{ "judge_x", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, s.ctx->field.OriginX()); } },
	{ "judge_y", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, s.ctx->field.OriginY()); } },

	// ---- 成績 ----
	{ "score", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, Chart(s).Score); } },
	{ "good", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, Chart(s).Good); } },
	{ "ok", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, Chart(s).Ok); } },
	{ "bad", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, Chart(s).Bad); } },
	{ "roll", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, Chart(s).Roll); } },
	{ "combo", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, Chart(s).Combo); } },
	{ "max_combo", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, s.ctx->session.maxCombo); } },
	{ "rate", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, Chart(s).Rate); } },
	{ "soul", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, Chart(s).SoulProgress); } },
	{ "soul_max", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, Chart(s).SoulMaxProgress); } },
	{ "soul_rate", Where::Chart, [](ScriptOut& out, const Source& s) {
		Push(out, Chart(s).SoulMaxProgress > 0 ? (double)Chart(s).SoulProgress / (double)Chart(s).SoulMaxProgress : 0.0);
	} },
	{ "branch_good", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, Chart(s).BranchGood); } },
	{ "branch_ok", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, Chart(s).BranchOk); } },
	{ "branch_bad", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, Chart(s).BranchBad); } },
	{ "branch_roll", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, Chart(s).BranchRoll); } },
	// (太鼓さん大次郎の再現では、総得点で分岐する。DaijiroBranches)
	{ "branch_score", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, Chart(s).Daijiro() ? Chart(s).Score : Chart(s).BranchScore); } },
	{ "branch_rate", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, Chart(s).BranchRate); } },
	// ---- 叩いている (最後に叩いた) 連打・風船 ----
	{ "roll_count", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, s.ctx->session.roll.count); } },
	{ "roll_kind", Where::Chart, [](ScriptOut& out, const Source& s) {
		if (const char* kind = RollKind(s.ctx->session.roll.type)) { Push(out, kind); }
		else { out.Nil(); }
	} },
	{ "rolling", Where::Chart, [](ScriptOut& out, const Source& s) { Push(out, Rolling(s)); } },
	{ "balloon_remaining", Where::Chart, [](ScriptOut& out, const Source& s) {
		const RollTally& roll = s.ctx->session.roll;
		if (roll.type == '7' || roll.type == '9') { Push(out, roll.remaining); }
		else { out.Nil(); }
	} },

	// ---- 起きてからの秒 (まだなら nil) ----
	{ "since_don_left", Where::Chart, [](ScriptOut& out, const Source& s) { PushSince(out, s, Anim::MINITAIKO_DON_L); } },
	{ "since_don_right", Where::Chart, [](ScriptOut& out, const Source& s) { PushSince(out, s, Anim::MINITAIKO_DON_R); } },
	{ "since_ka_left", Where::Chart, [](ScriptOut& out, const Source& s) { PushSince(out, s, Anim::MINITAIKO_KA_L); } },
	{ "since_ka_right", Where::Chart, [](ScriptOut& out, const Source& s) { PushSince(out, s, Anim::MINITAIKO_KA_R); } },
	{ "since_combo", Where::Chart, [](ScriptOut& out, const Source& s) { PushSince(out, s, Anim::COMBOBOUNCE); } },
	{ "since_score", Where::Chart, [](ScriptOut& out, const Source& s) { PushSince(out, s, Anim::SCOREBOUNCE); } },
	{ "since_lane_don", Where::Chart, [](ScriptOut& out, const Source& s) { PushSince(out, s, Anim::SCROLLFIELD_DON); } },
	{ "since_lane_ka", Where::Chart, [](ScriptOut& out, const Source& s) { PushSince(out, s, Anim::SCROLLFIELD_KA); } },
	{ "since_lane_roll", Where::Chart, [](ScriptOut& out, const Source& s) { PushSince(out, s, Anim::SCROLLFIELD_ROLL); } },
	{ "since_lane_hit", Where::Chart, [](ScriptOut& out, const Source& s) { PushSince(out, s, Anim::SCROLLFIELD_HIT); } },
	{ "since_gogo", Where::Chart, [](ScriptOut& out, const Source& s) {
		if (Chart(s).GOGOFlag) { PushSince(out, s, Anim::GOGOTime); }
		else { out.Nil(); }
	} },
	{ "since_branch", Where::Chart, [](ScriptOut& out, const Source& s) { PushSince(out, s, Anim::Branch); } },

	// ---- 読み込み画面 ----
	{ "loading_title", Where::Loading, [](ScriptOut& out, const Source& s) { Push(out, s.loading->title); } },
	{ "loading_status", Where::Loading, [](ScriptOut& out, const Source& s) { Push(out, s.loading->status); } },
	{ "loading_rate", Where::Loading, [](ScriptOut& out, const Source& s) {
		if (s.loading->rate) { Push(out, *s.loading->rate); }
		else { out.Nil(); }
	} },
	{ "tip", Where::Loading, [](ScriptOut& out, const Source& s) { Push(out, s.loading->tip); } },

	// ---- 選曲画面 ----
	{ "choosing_course", Where::Anywhere, [](ScriptOut& out, const Source& s) { Push(out, s.scene == SceneId::SongSelect && s.ctx->selection.choosingCourse); } },
	{ "cursor_course", Where::SongSelect, [](ScriptOut& out, const Source& s) {
		const int course = s.ctx->selection.course;
		if (course >= 0 && course < SongData::kCourseCount) { Push(out, kCourseNames[course]); }
		else { out.Nil(); }
	} },
	{ "song_title", Where::SongSelect, [](ScriptOut& out, const Source& s) { Push(out, CursorSong(s).title); } },
	{ "song_subtitle", Where::SongSelect, [](ScriptOut& out, const Source& s) { Push(out, CursorSong(s).subtitle); } },
	{ "song_bpm", Where::SongSelect, [](ScriptOut& out, const Source& s) { Push(out, CursorSong(s).bpm); } },
	{ "song_levels", Where::SongSelect, [](ScriptOut& out, const Source& s) { out.Table(ScriptValues::Levels(CursorSong(s))); } },
};

} // namespace

std::span<const ScriptValues::Value> ScriptValues::All() { return kValues; }

bool ScriptValues::Readable(const Value& value, const Source& source) {
	switch (value.where) {
	case Where::Anywhere: return true;
	case Where::Chart:    return source.scene == SceneId::Playing || source.scene == SceneId::Result;
	case Where::Loading:  return source.loading != nullptr;
	case Where::SongSelect: {
		if (source.scene != SceneId::SongSelect) { return false; }
		const int index = source.ctx->selection.cursorSong;
		return index >= 0 && index < (int)source.ctx->songs.Songs().size();
	}
	}
	return false;
}

std::span<const char* const> ScriptValues::CourseNames() { return kCourseNames; }

ScriptTable ScriptValues::Levels(const SongData& song) {
	ScriptTable table;
	for (int i = 0; i < SongData::kCourseCount; ++i) {
		if (song.course[i]) { table.fields.emplace_back(kCourseNames[i], (long long)song.level[i]); }
	}
	return table;
}

bool ScriptValues::Setting(const GameContext& ctx, std::string_view name, ScriptOut& out) {
	const SkinSetting* setting = ctx.skin.FindSetting(std::string(name));
	if (setting == nullptr) { return false; }
	const std::string value = ctx.config.ValueOf(setting->info);
	switch (setting->info.type) {
	case SettingType::Bool:
		out.Bool(value == "true");
		break;
	case SettingType::Int:
	case SettingType::Double: {
		double number = 0;
		NumberParse::TryDouble(value, number);
		if (setting->info.type == SettingType::Int) { out.Integer((long long)number); }
		else { out.Number(number); }
		break;
	}
	case SettingType::Choice:
	case SettingType::String:
		out.String(value);
		break;
	}
	return true;
}

void ScriptOut::Scalar(const ScriptScalar& value) {
	std::visit([this](const auto& v) {
		using T = std::decay_t<decltype(v)>;
		if constexpr (std::is_same_v<T, std::monostate>) { Nil(); }
		else if constexpr (std::is_same_v<T, bool>) { Bool(v); }
		else if constexpr (std::is_same_v<T, long long>) { Integer(v); }
		else if constexpr (std::is_same_v<T, double>) { Number(v); }
		else { String(v); }
	}, value);
}

const char* ScriptValues::SceneName(SceneId id) {
	switch (id) {
	case SceneId::Title:      return "title";
	case SceneId::SongSelect: return "songselect";
	case SceneId::ChartLoad:  return "loading";
	case SceneId::Playing:    return "playing";
	case SceneId::Result:     return "result";
	case SceneId::Config:     return "config";
	default:                  return "end";
	}
}

const ScriptValues::Source::Bar& ScriptValues::Source::CurrentBar() const {
	if (bar_) { return *bar_; }
	bar_.emplace();
	const ChartData& cd = ctx->session.chart;
	const auto& bars = cd.BarlineDatas;
	if (bars.empty()) { return *bar_; }
	bar_->index = cd.BarlineAt(cd.NowTime);
	if (const int next = cd.NextBarline(bar_->index); next >= 0) {
		const double start = bars[(size_t)bar_->index].AbsTime;
		const double length = bars[(size_t)next].AbsTime - start;
		if (length > 0) { bar_->progress = std::clamp((cd.NowTime - start) / length, 0.0, 1.0); }
	}
	return *bar_;
}

} // namespace tmg
