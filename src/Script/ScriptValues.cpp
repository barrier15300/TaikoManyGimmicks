#include "Script/ScriptValues.h"
#include "App/GameContext.h"

#include <lua.h>

namespace tmg {

namespace {

using Source = ScriptValues::Source;
using Where = ScriptValues::Where;

constexpr const char* kCourseNames[SongData::kCourseCount] = { "easy", "normal", "hard", "oni", "edit" };

const ChartData& Chart(const Source& s) { return s.ctx->session.chart; }

void Push(lua_State* L, double value) { lua_pushnumber(L, value); }
void Push(lua_State* L, long value) { lua_pushinteger(L, value); }
void Push(lua_State* L, int value) { lua_pushinteger(L, value); }
void Push(lua_State* L, bool value) { lua_pushboolean(L, value ? 1 : 0); }
void Push(lua_State* L, const char* value) { lua_pushstring(L, value); }
void Push(lua_State* L, const std::string& value) { lua_pushlstring(L, value.data(), value.size()); }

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
void PushSince(lua_State* L, const Source& s, Anim id) {
	const double at = s.ctx->session.anim[id];
	if (at == AnimationTimers::Never || !std::isfinite(at)) { lua_pushnil(L); }
	else { Push(L, PlayClock(s) - at); }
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
	default:                            return "default";
	}
}

// 読める値の表 (変わらない)
constexpr ScriptValues::Value kValues[] = {
	// ---- どの画面でも ----
	{ "scene", Where::Anywhere, [](lua_State* L, const Source& s) { Push(L, ScriptValues::SceneName(s.scene)); } },
	{ "now", Where::Anywhere, [](lua_State* L, const Source& s) { Push(L, s.now); } },
	{ "delta", Where::Anywhere, [](lua_State* L, const Source& s) { Push(L, s.delta); } },
	{ "fps", Where::Anywhere, [](lua_State* L, const Source&) { Push(L, (double)sys::Fps()); } },
	{ "screen_width", Where::Anywhere, [](lua_State* L, const Source& s) { Push(L, s.ctx->skin.ScreenX); } },
	{ "screen_height", Where::Anywhere, [](lua_State* L, const Source& s) { Push(L, s.ctx->skin.ScreenY); } },
	{ "skin_name", Where::Anywhere, [](lua_State* L, const Source& s) { Push(L, s.ctx->skin.Name); } },
	{ "language", Where::Anywhere, [](lua_State* L, const Source& s) { Push(L, s.ctx->lang.Code()); } },
	{ "autoplay", Where::Anywhere, [](lua_State* L, const Source& s) { Push(L, s.ctx->config.AutoPlayFlag); } },
	{ "hit_note_display", Where::Anywhere, [](lua_State* L, const Source& s) { Push(L, s.ctx->config.HitNoteDisplay); } },
	{ "lane_x", Where::Anywhere, [](lua_State* L, const Source& s) { Push(L, s.ctx->skin.Lane.x); } },
	{ "lane_y", Where::Anywhere, [](lua_State* L, const Source& s) { Push(L, s.ctx->skin.Lane.y); } },
	{ "lane_width", Where::Anywhere, [](lua_State* L, const Source& s) { Push(L, s.ctx->skin.Lane.width); } },
	{ "lane_height", Where::Anywhere, [](lua_State* L, const Source& s) { Push(L, s.ctx->skin.Lane.height); } },
	{ "note_width", Where::Anywhere, [](lua_State* L, const Source& s) { Push(L, s.ctx->skin.Note.width); } },
	{ "note_height", Where::Anywhere, [](lua_State* L, const Source& s) { Push(L, s.ctx->skin.Note.height); } },
	{ "mouse_x", Where::Anywhere, [](lua_State* L, const Source& s) { Push(L, s.ctx->mouse.X()); } },
	{ "mouse_y", Where::Anywhere, [](lua_State* L, const Source& s) { Push(L, s.ctx->mouse.Y()); } },

	// ---- 譜面 ----
	{ "title", Where::Chart, [](lua_State* L, const Source& s) { Push(L, Chart(s).Title); } },
	{ "subtitle", Where::Chart, [](lua_State* L, const Source& s) { Push(L, Chart(s).SubTitle); } },
	{ "title_visible", Where::Chart, [](lua_State* L, const Source& s) { Push(L, Chart(s).TitleDispFlag); } },
	{ "subtitle_visible", Where::Chart, [](lua_State* L, const Source& s) { Push(L, Chart(s).SubTitleDispFlag); } },
	{ "course", Where::Chart, [](lua_State* L, const Source& s) { Push(L, Chart(s).SourceCourse); } },
	{ "course_name", Where::Chart, [](lua_State* L, const Source& s) {
		const int course = Chart(s).SourceCourse;
		if (course >= 0 && course < SongData::kCourseCount) { Push(L, kCourseNames[course]); }
		else { lua_pushnil(L); }
	} },
	{ "level", Where::Chart, [](lua_State* L, const Source& s) {
		const SongData* song = PlayingSong(s);
		const int course = Chart(s).SourceCourse;
		if (song != nullptr && course >= 0 && course < SongData::kCourseCount) { Push(L, song->level[course]); }
		else { lua_pushnil(L); }
	} },
	{ "chart_type", Where::Chart, [](lua_State* L, const Source& s) { Push(L, Chart(s).TMGChartFlag ? "tmg" : "tja"); } },
	{ "environment", Where::Chart, [](lua_State* L, const Source& s) { Push(L, EnvironmentName(Chart(s).Environment)); } },
	{ "scroll_type", Where::Chart, [](lua_State* L, const Source& s) { Push(L, ScrollName(Chart(s).ScrollType)); } },
	{ "play_speed", Where::Chart, [](lua_State* L, const Source& s) { Push(L, Chart(s).PlaySpeed); } },
	{ "note_total", Where::Chart, [](lua_State* L, const Source& s) { Push(L, Chart(s).SoulMaxProgress / 100); } }, // (魂ゲージの最大は音符の数 × 100)

	// ---- 進行 ----
	{ "time", Where::Chart, [](lua_State* L, const Source& s) { Push(L, Chart(s).NowTime - Chart(s).BlankTime); } },
	{ "bpm", Where::Chart, [](lua_State* L, const Source& s) { Push(L, Chart(s).NowBPM); } },
	{ "hispeed", Where::Chart, [](lua_State* L, const Source& s) { Push(L, Chart(s).TMGChartFlag ? Chart(s).NowHiSpeed : 1.0); } },
	{ "bar", Where::Chart, [](lua_State* L, const Source& s) { Push(L, s.CurrentBar().index); } },
	{ "bar_count", Where::Chart, [](lua_State* L, const Source& s) { Push(L, (std::max)(0, (int)Chart(s).BarlineDatas.size() - 1)); } },
	{ "bar_progress", Where::Chart, [](lua_State* L, const Source& s) { Push(L, s.CurrentBar().progress); } },
	{ "gogo", Where::Chart, [](lua_State* L, const Source& s) { Push(L, Chart(s).GOGOFlag); } },
	{ "branch", Where::Chart, [](lua_State* L, const Source& s) { Push(L, BranchName(Chart(s).NowBranchFlag)); } },
	{ "branch_from", Where::Chart, [](lua_State* L, const Source& s) {
		if (const auto move = BranchTransition::Ends(Chart(s).NowBranchAnimation)) { Push(L, BranchName(move->first)); }
		else { lua_pushnil(L); }
	} },
	{ "branch_to", Where::Chart, [](lua_State* L, const Source& s) {
		if (const auto move = BranchTransition::Ends(Chart(s).NowBranchAnimation)) { Push(L, BranchName(move->second)); }
		else { lua_pushnil(L); }
	} },
	{ "branch_progress", Where::Chart, [](lua_State* L, const Source& s) {
		if (!BranchTransition::Ends(Chart(s).NowBranchAnimation)) { lua_pushnil(L); }
		else { Push(L, std::clamp(Chart(s).BranchMotionProgress(PlayClock(s) - s.ctx->session.anim[Anim::Branch]), 0.0, 1.0)); }
	} },
	{ "level_hold", Where::Chart, [](lua_State* L, const Source& s) { Push(L, Chart(s).LevelHold); } },
	{ "lyric", Where::Chart, [](lua_State* L, const Source& s) { Push(L, Chart(s).NowLyric()); } },
	{ "paused", Where::Chart, [](lua_State* L, const Source& s) { Push(L, Chart(s).ChartCreateMode); } },
	// ---- 一時停止 (演奏中の Esc) ----
	{ "pause_menu", Where::Chart, [](lua_State* L, const Source& s) { Push(L, s.scene == SceneId::Playing && s.ctx->session.pause.open); } },
	{ "pause_cursor", Where::Chart, [](lua_State* L, const Source& s) { Push(L, s.ctx->session.pause.cursor + 1); } },
	{ "pause_items", Where::Chart, [](lua_State* L, const Source& s) {
		const Localization& lang = s.ctx->lang;
		const std::string items[PlaySession::PauseMenu::ItemCount] = { lang.Tr("続ける"), lang.Tr("やり直す"), lang.Tr("選曲画面へ") };
		lua_createtable(L, PlaySession::PauseMenu::ItemCount, 0);
		for (int i = 0; i < PlaySession::PauseMenu::ItemCount; ++i) {
			Push(L, items[i]);
			lua_rawseti(L, -2, i + 1);
		}
	} },
	{ "pause_title", Where::Chart, [](lua_State* L, const Source& s) { Push(L, s.ctx->lang.Tr("一時停止")); } },
	{ "pause_hint", Where::Chart, [](lua_State* L, const Source& s) { Push(L, s.ctx->lang.Tr("↑↓・カッ: 選ぶ    Enter・Space・ドン: 決める    Esc: 続ける")); } },
	{ "judge_x", Where::Chart, [](lua_State* L, const Source& s) { Push(L, s.ctx->field.OriginX()); } },
	{ "judge_y", Where::Chart, [](lua_State* L, const Source& s) { Push(L, s.ctx->field.OriginY()); } },

	// ---- 成績 ----
	{ "score", Where::Chart, [](lua_State* L, const Source& s) { Push(L, Chart(s).Score); } },
	{ "good", Where::Chart, [](lua_State* L, const Source& s) { Push(L, Chart(s).Good); } },
	{ "ok", Where::Chart, [](lua_State* L, const Source& s) { Push(L, Chart(s).Ok); } },
	{ "bad", Where::Chart, [](lua_State* L, const Source& s) { Push(L, Chart(s).Bad); } },
	{ "roll", Where::Chart, [](lua_State* L, const Source& s) { Push(L, Chart(s).Roll); } },
	{ "combo", Where::Chart, [](lua_State* L, const Source& s) { Push(L, Chart(s).Combo); } },
	{ "max_combo", Where::Chart, [](lua_State* L, const Source& s) { Push(L, s.ctx->session.maxCombo); } },
	{ "rate", Where::Chart, [](lua_State* L, const Source& s) { Push(L, Chart(s).Rate); } },
	{ "soul", Where::Chart, [](lua_State* L, const Source& s) { Push(L, Chart(s).SoulProgress); } },
	{ "soul_max", Where::Chart, [](lua_State* L, const Source& s) { Push(L, Chart(s).SoulMaxProgress); } },
	{ "soul_rate", Where::Chart, [](lua_State* L, const Source& s) {
		Push(L, Chart(s).SoulMaxProgress > 0 ? (double)Chart(s).SoulProgress / (double)Chart(s).SoulMaxProgress : 0.0);
	} },
	{ "branch_good", Where::Chart, [](lua_State* L, const Source& s) { Push(L, Chart(s).BranchGood); } },
	{ "branch_ok", Where::Chart, [](lua_State* L, const Source& s) { Push(L, Chart(s).BranchOk); } },
	{ "branch_bad", Where::Chart, [](lua_State* L, const Source& s) { Push(L, Chart(s).BranchBad); } },
	{ "branch_roll", Where::Chart, [](lua_State* L, const Source& s) { Push(L, Chart(s).BranchRoll); } },
	{ "branch_score", Where::Chart, [](lua_State* L, const Source& s) { Push(L, Chart(s).BranchScore); } },
	{ "branch_rate", Where::Chart, [](lua_State* L, const Source& s) { Push(L, Chart(s).BranchRate); } },
	// ---- 叩いている (最後に叩いた) 連打・風船 ----
	{ "roll_count", Where::Chart, [](lua_State* L, const Source& s) { Push(L, s.ctx->session.roll.count); } },
	{ "roll_kind", Where::Chart, [](lua_State* L, const Source& s) {
		if (const char* kind = RollKind(s.ctx->session.roll.type)) { Push(L, kind); }
		else { lua_pushnil(L); }
	} },
	{ "rolling", Where::Chart, [](lua_State* L, const Source& s) { Push(L, Rolling(s)); } },
	{ "balloon_remaining", Where::Chart, [](lua_State* L, const Source& s) {
		const RollTally& roll = s.ctx->session.roll;
		if (roll.type == '7' || roll.type == '9') { Push(L, roll.remaining); }
		else { lua_pushnil(L); }
	} },

	// ---- 起きてからの秒 (まだなら nil) ----
	{ "since_don_left", Where::Chart, [](lua_State* L, const Source& s) { PushSince(L, s, Anim::MINITAIKO_DON_L); } },
	{ "since_don_right", Where::Chart, [](lua_State* L, const Source& s) { PushSince(L, s, Anim::MINITAIKO_DON_R); } },
	{ "since_ka_left", Where::Chart, [](lua_State* L, const Source& s) { PushSince(L, s, Anim::MINITAIKO_KA_L); } },
	{ "since_ka_right", Where::Chart, [](lua_State* L, const Source& s) { PushSince(L, s, Anim::MINITAIKO_KA_R); } },
	{ "since_combo", Where::Chart, [](lua_State* L, const Source& s) { PushSince(L, s, Anim::COMBOBOUNCE); } },
	{ "since_score", Where::Chart, [](lua_State* L, const Source& s) { PushSince(L, s, Anim::SCOREBOUNCE); } },
	{ "since_lane_don", Where::Chart, [](lua_State* L, const Source& s) { PushSince(L, s, Anim::SCROLLFIELD_DON); } },
	{ "since_lane_ka", Where::Chart, [](lua_State* L, const Source& s) { PushSince(L, s, Anim::SCROLLFIELD_KA); } },
	{ "since_lane_roll", Where::Chart, [](lua_State* L, const Source& s) { PushSince(L, s, Anim::SCROLLFIELD_ROLL); } },
	{ "since_lane_hit", Where::Chart, [](lua_State* L, const Source& s) { PushSince(L, s, Anim::SCROLLFIELD_HIT); } },
	{ "since_gogo", Where::Chart, [](lua_State* L, const Source& s) {
		if (Chart(s).GOGOFlag) { PushSince(L, s, Anim::GOGOTime); }
		else { lua_pushnil(L); }
	} },
	{ "since_branch", Where::Chart, [](lua_State* L, const Source& s) { PushSince(L, s, Anim::Branch); } },

	// ---- 読み込み画面 ----
	{ "loading_title", Where::Loading, [](lua_State* L, const Source& s) { Push(L, s.loading->title); } },
	{ "loading_status", Where::Loading, [](lua_State* L, const Source& s) { Push(L, s.loading->status); } },
	{ "loading_rate", Where::Loading, [](lua_State* L, const Source& s) {
		if (s.loading->rate) { Push(L, *s.loading->rate); }
		else { lua_pushnil(L); }
	} },
	{ "tip", Where::Loading, [](lua_State* L, const Source& s) { Push(L, s.loading->tip); } },

	// ---- 選曲画面 ----
	{ "choosing_course", Where::Anywhere, [](lua_State* L, const Source& s) { Push(L, s.scene == SceneId::SongSelect && s.ctx->selection.choosingCourse); } },
	{ "cursor_course", Where::SongSelect, [](lua_State* L, const Source& s) {
		const int course = s.ctx->selection.course;
		if (course >= 0 && course < SongData::kCourseCount) { Push(L, kCourseNames[course]); }
		else { lua_pushnil(L); }
	} },
	{ "song_title", Where::SongSelect, [](lua_State* L, const Source& s) { Push(L, CursorSong(s).title); } },
	{ "song_subtitle", Where::SongSelect, [](lua_State* L, const Source& s) { Push(L, CursorSong(s).subtitle); } },
	{ "song_bpm", Where::SongSelect, [](lua_State* L, const Source& s) { Push(L, CursorSong(s).bpm); } },
	{ "song_levels", Where::SongSelect, [](lua_State* L, const Source& s) { ScriptValues::PushLevels(L, CursorSong(s)); } },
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

void ScriptValues::PushLevels(lua_State* L, const SongData& song) {
	lua_createtable(L, 0, SongData::kCourseCount);
	for (int i = 0; i < SongData::kCourseCount; ++i) {
		if (!song.course[i]) { continue; }
		Push(L, song.level[i]);
		lua_setfield(L, -2, kCourseNames[i]);
	}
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
	// (#DELAY の負の値などで小節線の時刻は前後することがあるので、全部を見る)
	size_t last = 0;
	for (size_t i = 0; i < bars.size(); ++i) {
		if (bars[i].AbsTime <= cd.NowTime) { last = i; }
	}
	bar_->index = (int)last;
	if (last + 1 < bars.size()) {
		const double length = bars[last + 1].AbsTime - bars[last].AbsTime;
		if (length > 0) { bar_->progress = std::clamp((cd.NowTime - bars[last].AbsTime) / length, 0.0, 1.0); }
	}
	return *bar_;
}

} // namespace tmg
