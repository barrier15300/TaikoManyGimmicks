#include "Play/NoteTimeline.h"
#include "Chart/JiroEnvironment.h"
#include "Play/PlaySession.h"

namespace tmg {

double NoteTimeline::TjaDrawTime(double time) const {
	// 重なる停止も譜面に書かれた順に適用する。ほかの段に書かれた停止は効かない。
	for (const auto& stop : session_.chart.JiroScrollStops) {
		if (!stop.everyLane && !session_.chart.BlockFlows(stop.block)) { continue; }
		if (stop.start <= time && time <= stop.start + stop.duration) { time = stop.start; }
	}
	return time;
}

// 旧実装は全ノーツを配列の先頭から順に見ていた (UpdateNote)。何かが起こるのは種類ごとに決まったノーツだけなので、
// 種類ごとの一覧 (NoteIndex。配列の順) だけを、旧実装と同じ 1 ノーツ分の処理で更新する。
// 種類どうしは互いの結果を読まない (SUDDEN・JPOSSCROLL・NOTESPAWN・GRADATION・BPM などは別々の値を書く) ので、
// 種類ごとにまとめて処理しても、1 ノーツずつ全部の処理をした場合と結果は同じになる。
void NoteTimeline::UpdateTja(double drawTime) {
	BeginUpdate<TJANoteData>(drawTime);
	ChartData& cd = session_.chart;
	const auto& notes = cd.TJANoteDatas;
	const std::vector<int>& jposNotes = session_.index.JposNotes();

	// 判定枠の移動量は、JPOSSCROLL の付いたノーツが動かした量 (JposState::addX/Y) の合計
	// TJAPlayer3 の再現では、移動中は「前のフレームからの時間 × 速さ」を足していく (デルタタイム方式)。
	// 終わるフレームでも、そのフレームの分を全部足すので、フレームの間隔によって最後の位置が少しずれる (TJAPlayer3 と同じ)。
	// 譜面制作モードの停止中と、時刻が戻ったときは、開始からの経過時間で求める。
	// OpenTaiko の再現では、次の JPOSSCROLL が始まると、動いている途中の前の JPOSSCROLL はそこで止まる (残りの分は動かない。
	// 掛ける時間が 0 のものは、同じ時刻に次が始まっても終わりの位置まで動く。OpenTaiko が譜面を読んだ後に移動を切り詰めるのと同じ)
	const bool deltaJpos = cd.Environment == GameEnvironment::TJAPlayer && !cd.ChartCreateMode && cd.NowTime >= jposPreviousTime_;
	const bool cutJpos = cd.Environment == GameEnvironment::OpenTaiko;
	double jposX = 0;
	double jposY = 0;
	std::optional<size_t> moving; // (cutJpos: この分岐で最後に始まった JPOSSCROLL。jpos_ の添字)
	for (size_t k = 0; k < jposNotes.size(); ++k) {
		const TJANoteData& item = notes[(size_t)jposNotes[k]];
		JposState& state = jpos_[k];
		const bool started = deltaJpos ? item.AbsTime < cd.NowTime && cd.OnPlayableBranch(jposNotes[k]) : jposScrolls_.Taken(k, EffectList::Clock{ cd.NowTime });
		if (!deltaJpos) { state = JposStart(item); }
		const double now = (std::min)(cd.NowTime, jposEnds_[k]);
		if (cutJpos && started) {
			if (moving) {
				const TJANoteData& before = notes[(size_t)jposNotes[*moving]];
				if (before.JPOSMotionSec > 0 && item.AbsTime < before.AbsTime + before.JPOSMotionSec) {
					// 前のものを、このノーツの時刻までに動いた分で止める (もう足した分は引いて、足し直す)
					JposState& cut = jpos_[*moving];
					const double rate = std::clamp(((std::min)(item.AbsTime, jposEnds_[*moving]) - before.AbsTime) / before.JPOSMotionSec, 0.0, 1.0);
					jposX -= cut.addX;
					jposY -= cut.addY;
					cut.addX = rate * cut.motionX;
					cut.addY = rate * cut.motionY;
					cut.flag = 0;
					jposX += cut.addX;
					jposY += cut.addY;
				}
			}
			moving = k;
		}
		if (started && state.flag == 2) {
			state.flag = 1;
			if (deltaJpos) {
				state.addX = 0;
				state.addY = 0;
			}
		}
		if (started && state.flag == 1) {
			if (deltaJpos && !(item.JPOSMotionSec > 0)) {
				// (掛ける時間が 0 の移動は、時間で割らずに、すぐ終わりの位置にする。割ると位置が無限大になり、戻らない)
				state.addX = state.motionX;
				state.addY = state.motionY;
				state.flag = 0;
			}
			else if (deltaJpos) {
				const double rate = (cd.NowTime - (std::max)(jposPreviousTime_, item.AbsTime)) / item.JPOSMotionSec;
				state.addX += rate * state.motionX;
				state.addY += rate * state.motionY;
				if (item.AbsTime + item.JPOSMotionSec < cd.NowTime) { state.flag = 0; }
			}
			else {
				const double rate = (now - item.AbsTime) / item.JPOSMotionSec;
				state.addX = rate * state.motionX;
				state.addY = rate * state.motionY;
				if (item.AbsTime + item.JPOSMotionSec < now) {
					state.flag = 0;
					state.addX = state.motionX;
					state.addY = state.motionY;
				}
			}
		}
		jposX += state.addX;
		jposY += state.addY;
	}
	jposPreviousTime_ = cd.NowTime;

	ApplyPassedEvents(notes);
	cd.Note_addx = jposX;
	cd.Note_addy = jposY;
}

void NoteTimeline::UpdateTmg(double drawTime) {
	BeginUpdate<TMGNoteData>(drawTime);
	ChartData& cd = session_.chart;
	const auto& notes = cd.TMGNoteDatas;
	const std::vector<int>& jposNotes = session_.index.JposNotes();

	// 判定枠の動き (Default 指定の JPOSSCROLL は、それまでの移動量を打ち消す位置へ戻る。「それまで」は一覧で前にあるものの合計。
	// 一覧は配列の順。#LAYERSTART で重ねた譜面では時刻の順)
	double jposX = 0;
	double jposY = 0;
	for (size_t s = 0; s < jposSteps_.size(); ++s) {
		if (const int region = jposSteps_[s].region; region >= 0) {
			// (区間は、ほかの動きと重ならない (TmgChartParser::CheckJposOverlap) ので、始まった後は、それまでの合計は変わらない)
			jposFrom_[(size_t)region] = { jposX, jposY };
			const auto [x, y] = JposRegionOffset((size_t)region, cd.NowTime);
			jposX += x;
			jposY += y;
			continue;
		}
		const size_t k = (size_t)jposSteps_[s].scroll;
		const TMGNoteData& item = notes[(size_t)jposNotes[k]];
		JposState& state = jpos_[k];
		state = JposStart(item);
		if (jposScrolls_.Taken(k, EffectList::Clock{ cd.NowTime })) {
			const double now = (std::min)(cd.NowTime, jposEnds_[k]);
			// (打ち消すのは、この移動が終わる時刻まで (途中なら今まで) に動いた分。フレームの間隔で変わらないように、時刻から求める)
			if (item.JPOSDefaultPosFlag) { std::tie(state.motionX, state.motionY) = JposTakenBack(s, (std::min)(now, item.AbsTime + item.JPOSMotionSec)); }
			const bool ended = item.AbsTime + item.JPOSMotionSec < now;
			state.flag = ended ? 0 : 1;
			state.addX = ended ? state.motionX : ((now - item.AbsTime) / item.JPOSMotionSec) * state.motionX;
			state.addY = ended ? state.motionY : ((now - item.AbsTime) / item.JPOSMotionSec) * state.motionY;
		}
		jposX += state.addX;
		jposY += state.addY;
	}

	ApplyPassedEvents(notes);
	cd.Note_addx = jposX;
	cd.Note_addy = jposY;
}

std::pair<double, double> NoteTimeline::JposTakenBack(size_t which, double time) const {
	const auto& notes = session_.chart.TMGNoteDatas;
	double x = 0, y = 0;
	for (size_t s = 0; s < which; ++s) {
		if (jposSteps_[s].region >= 0) {
			const auto [regionX, regionY] = JposRegionOffset((size_t)jposSteps_[s].region, time);
			x += regionX;
			y += regionY;
			continue;
		}
		const size_t k = (size_t)jposSteps_[s].scroll;
		const TMGNoteData& item = notes[(size_t)session_.index.JposNotes()[k]];
		if (!(item.AbsTime < time) || jpos_[k].flag == 2) { continue; } // (2: まだ始まっていない・叩けない段のもの)
		const double rate = item.AbsTime + item.JPOSMotionSec < time ? 1 : (time - item.AbsTime) / item.JPOSMotionSec;
		x += rate * jpos_[k].motionX;
		y += rate * jpos_[k].motionY;
	}
	return { -x, -y };
}

std::pair<double, double> NoteTimeline::JposRegionOffset(size_t region, double time) const {
	const ChartData& cd = session_.chart;
	const JposRegion& move = cd.JposRegions[region];
	const TMGNoteData& first = cd.TMGNoteDatas[(size_t)move.First];
	const double start = first.AbsTime, end = cd.TMGNoteDatas[(size_t)move.Last].AbsTime;
	if (!(start < time) || !cd.BlockFlows(first.BranchBlock)) { return { 0, 0 }; }
	const double rate = time < end ? (time - start) / (end - start) : 1;
	const auto& [fromX, fromY] = jposFrom_[region];
	return { move.OffsetOf(move.X, fromX, rate), move.OffsetOf(move.Y, fromY, rate) };
}

void NoteTimeline::BuildJposSteps() {
	const ChartData& cd = session_.chart;
	const std::vector<int>& scrolls = session_.index.JposNotes();
	jposSteps_.clear();
	for (int k = 0; k < (int)scrolls.size(); ++k) { jposSteps_.push_back({ k, -1 }); }
	for (int r = 0; r < (int)cd.JposRegions.size(); ++r) { jposSteps_.push_back({ -1, r }); }
	const auto noteOf = [&](const JposStep& step) { return step.region >= 0 ? cd.JposRegions[(size_t)step.region].First : scrolls[(size_t)step.scroll]; };
	if (!cd.JposRegions.empty()) {
		std::stable_sort(jposSteps_.begin(), jposSteps_.end(), [&](const JposStep& a, const JposStep& b) { return session_.index.Before(cd.TMGNoteDatas, noteOf(a), noteOf(b)); });
	}
	jposFrom_.assign(cd.JposRegions.size(), {});
}

// ------------------------------------------------------------
// 音符の様子
// ------------------------------------------------------------

bool NoteTimeline::Current() const { return chartRevision_ == session_.index.BuildRevision(); }

NoteMotion NoteTimeline::MotionOf(int note) const {
	const size_t i = (size_t)note;
	const ChartData& cd = session_.chart;
	NoteMotion motion;
	if (!Current()) {
		cd.ForEachNoteList([&](const auto& notes) { motion.sudden = notes[i].SuddenFlag; });
		return motion;
	}
	motion.sudden = sudden_[i];
	if (cd.IsTmg()) {
		motion.passed = BmPassed(cd.TMGNoteDatas[i]);
		if (i < bmPlaces_.size()) {
			motion.anchorTime = bmPlaces_[i].anchorTime;
			motion.distance = bmPlaces_[i].distance;
		}
		return motion;
	}
	if (i < bmPosition_.size()) { motion.position = bmPosition_[i]; }
	if (i < jiroOffsets_.size()) {
		motion.jiroX = jiroOffsets_[i].x;
		motion.jiroY = jiroOffsets_[i].y;
	}
	return motion;
}

bool NoteTimeline::Displayed(int note) const {
	return Current() && !displayed_.empty() ? displayed_[(size_t)note] != 0 : session_.chart.TMGNoteDatas[(size_t)note].DisplayFlag;
}

void NoteTimeline::EraseUndisplayed(std::vector<int>& notes) const {
	if (session_.index.SpawnNotes().empty()) { return; }
	std::erase_if(notes, [&](int i) { return !Displayed(i); });
}

JposState NoteTimeline::JposOf(int note) const {
	const std::vector<int>& jposNotes = session_.index.JposNotes();
	const auto found = std::ranges::find(jposNotes, note);
	return Current() && found != jposNotes.end() ? jpos_[(size_t)(found - jposNotes.begin())] : JposState();
}

template<class Note>
JposState NoteTimeline::JposStart(const Note& note) { return JposState{ note.JPOSFlag, note.JPOSMotionPx_x, note.JPOSMotionPx_y, 0, 0 }; }

template<class Note>
void NoteTimeline::BeginUpdate(double drawTime) {
	const ChartData& cd = session_.chart;
	const auto& notes = cd.Notes<Note>();
	session_.index.Refresh(cd);
	drawTime_ = drawTime;
	bmPlaced_ = false;
	++frame_;

	// 命令が効くかを、段が変わったら決め直す。譜面が変わったときと、譜面制作モードで止めているときは、始めから今の段だったことにする
	const bool rebuilt = !Current();
	if (rebuilt) { Rebuild(notes); }
	const Lane lane{ cd.BranchRevision, cd.NowBranchFlag, cd.ChartCreateMode };
	const Lane before = std::exchange(lane_, lane);
	if (rebuilt || (lane.stopped && lane != before)) {
		gameClock_ = {};
		drawClock_ = {};
		gameTime_ = EffectList::Clock::kNever;
	}
	const bool changed = rebuilt || lane.revision != before.revision || lane.branch != before.branch || (lane.stopped && !before.stopped);
	if (changed) { ChangeLanes(); }
	// (演奏中は、時刻が少し戻っても、効いたものは効いたまま。止めた時刻ちょうどのゴーゴーなどは、そこから再生しても効いたまま)
	gameTime_ = cd.NowTime;
	drawClock_.before = lane.stopped ? drawTime : (std::max)(drawClock_.before, drawTime);
	gameClock_.before = lane.stopped ? gameTime_ : (std::max)(gameClock_.before, gameTime_);
	if (lane.stopped) { gameClock_.upTo = gameTime_; }
	if constexpr (std::is_same_v<Note, TMGNoteData>) {
		if (const size_t passed = spawns_.CountPassed(drawClock_); std::exchange(spawnPassed_, passed) != passed || changed) { UpdateNoteSpawns(notes); }
	}

	UpdateSudden(notes);
	UpdateBmScroll<Note>();
}

template<class Note>
void NoteTimeline::Rebuild(const std::vector<Note>& notes) {
	const ChartData& cd = session_.chart;
	const NoteIndex& index = session_.index;
	chartRevision_ = index.BuildRevision();
	bmEditing_ = true;
	bmClock_ = {};
	bmPosition_.clear();
	jiroOffsets_.clear();
	bmPlaces_.clear();
	gogoSwitch_ = -1;

	// SUDDEN: 音符 1 つに、出る・動き出すの 2 つ
	const std::vector<int>& suddens = index.SuddenNotes();
	sudden_.assign(notes.size(), 0); // (後は、SUDDEN に関わるノーツだけを変える)
	suddens_.Clear();
	suddenHeads_.assign(suddens.size(), -1);
	for (size_t k = 0; k < suddens.size(); ++k) {
		const Note& note = notes[(size_t)suddens[k]];
		suddens_.Add(note.AbsTime - note.SuddenSpawnSec, suddens[k]);
		suddens_.Add(note.AbsTime - note.SuddenMotionSec, suddens[k]);
		if (note.SuddenFlag != 2 || !IsRollType(note.Type)) { continue; }
		const auto end = std::ranges::lower_bound(suddens, (int)note.RollEndIndex);
		if (end != suddens.end() && *end == (int)note.RollEndIndex) { suddenHeads_[(size_t)(end - suddens.begin())] = (int)k; }
	}
	suddens_.Finish(EffectList::Order::None);

	jpos_.clear();
	jposScrolls_.Clear();
	for (const int i : index.JposNotes()) {
		jpos_.push_back(JposStart(notes[(size_t)i]));
		jposScrolls_.Add(notes[(size_t)i].AbsTime, i);
	}
	jposScrolls_.Finish(EffectList::Order::None);
	jposEnds_.assign(jpos_.size(), std::numeric_limits<double>::infinity());

	gogos_.Clear();
	holds_.Clear();
	for (const int i : index.EventNotes()) {
		if (notes[(size_t)i].GOGOFlag != GOGOTime::Null) { gogos_.Add(notes[(size_t)i].AbsTime, i); }
		if (notes[(size_t)i].LevelHold) { holds_.Add(notes[(size_t)i].AbsTime, i); }
	}
	gogos_.Finish(EffectList::Order::LateByTime);
	holds_.Finish(EffectList::Order::None);

	spawns_.Clear();
	spawnTypes_.clear();
	spawnSlots_.clear();
	gradations_.Clear();
	gradationSlots_.clear();
	if constexpr (std::is_same_v<Note, TMGNoteData>) {
		for (const int i : index.SpawnNotes()) {
			SpawnSlot slot;
			if (!spawnSlots_.empty()) { slot = spawnSlots_.back(); } // (ここに書いてなければ、前のものが続く)
			const SpawnSource here{ (int)spawns_.Size(), notes[(size_t)i].NoteSpawnCount };
			for (const NoteSpawnData& spawn : cd.NoteSpawnsOf(notes[(size_t)i])) {
				for (const NoteSpawnType type : { NoteSpawnType::Spawn, NoteSpawnType::Vanish }) {
					if (spawn.Type == type || spawn.Type == NoteSpawnType::Init) { slot.Of(type) = here; }
				}
				spawns_.Add(notes[(size_t)i].AbsTime - spawn.Sec, i);
				spawnTypes_.push_back(spawn.Type);
			}
			spawnSlots_.push_back(slot);
		}
		spawns_.Finish(EffectList::Order::LateAsWritten); // (旧実装と同じ)
		displayed_.clear();
		if (!spawnSlots_.empty()) { std::ranges::transform(notes, std::back_inserter(displayed_), [](const TMGNoteData& note) { return (std::uint8_t)(note.DisplayFlag ? 1 : 0); }); }

		size_t values = 0;
		for (const int i : index.GradationNotes()) { // (#GRADATION(Start) のノーツだけ)
			const GradationData& g = *cd.GradationOf(notes[(size_t)i]);
			gradations_.Add(notes[(size_t)i].AbsTime - g.OffsetSec, i);
			gradationSlots_.push_back(GradationSlot{ (int)values });
			values += g.Tracks.size();
		}
		gradations_.Finish(EffectList::Order::None);
		gradationValues_.assign(values, 0);
		BuildJposSteps();
	}
}

void NoteTimeline::ChangeLanes() {
	const ChartData& cd = session_.chart;
	const EffectList::Clock played{ gameTime_ };
	suddens_.ChangeLanes(cd, drawClock_);
	spawns_.ChangeLanes(cd, drawClock_);
	gogos_.ChangeLanes(cd, gameClock_);
	holds_.ChangeLanes(cd, gameClock_);
	gradations_.ChangeLanes(cd, played);
	jposScrolls_.ChangeLanes(cd, played);
	// (判定枠の動きだけは、途中で叩けない段になったら、そこで止まる)
	const std::vector<int>& jposNotes = session_.index.JposNotes();
	for (size_t k = 0; k < jposNotes.size(); ++k) {
		if (cd.OnPlayableBranch(jposNotes[k])) { jposEnds_[k] = std::numeric_limits<double>::infinity(); }
		else { jposEnds_[k] = (std::min)(jposEnds_[k], played.before); }
	}
}

// SUDDEN: 出現時刻になったら停止状態で現れ、動き出し時刻から流れ始める (描画の時刻で決める。UpdateTja/UpdateTmg 参照)
template<class Note>
void NoteTimeline::UpdateSudden(const std::vector<Note>& notes) {
	const std::vector<int>& suddens = session_.index.SuddenNotes();
	stoppedSudden_.clear(); // (出現前のノーツは描かれず、動き出したノーツは通常の位置なので、止まっているものだけ集める)
	for (size_t k = 0; k < suddens.size(); ++k) {
		int state = notes[(size_t)suddens[k]].SuddenFlag;
		// (連打は、終点も一緒に出る。終点の手前で SUDDEN をやめてあれば、終点は初めから流れているので止めない)
		const bool appeared = suddens_.Taken(k * 2, drawClock_) || (suddenHeads_[k] >= 0 && suddens_.Taken((size_t)suddenHeads_[k] * 2, drawClock_));
		if (state == 2 && appeared) { state = 1; }
		if (state == 1 && suddens_.Taken(k * 2 + 1, drawClock_)) { state = 0; }
		sudden_[(size_t)suddens[k]] = (std::uint8_t)state;
		if (state == 1) { stoppedSudden_.push_back(suddens[k]); }
	}
}

template<class Note>
void NoteTimeline::UpdateBmScroll() {
	constexpr bool kTja = std::is_same_v<Note, TJANoteData>;
	const ChartData& cd = session_.chart;
	const bool started = std::exchange(bmEditing_, cd.ChartCreateMode); // 演奏を始めた・譜面制作モードから再生した
	if (cd.ChartCreateMode) { bmClock_ = EffectList::Clock{ EffectList::Clock::kNever, cd.NowTime }; }
	else {
		// 描画時刻は、負の DELAY を挟んで次郎の停止が重なるときだけ戻る。ほかで少し戻っても、過ぎたノーツは過ぎたまま
		const bool back = cd.JiroScrollRounding() && drawTime_ < lastBmDrawTime_;
		bmClock_.before = started || back ? drawTime_ : (std::max)(bmClock_.before, drawTime_);
		if (kTja) { bmClock_.upTo = EffectList::Clock::kNever; } // (.tmg では、止めていた時刻ちょうどのノーツも過ぎたまま)
	}
	lastBmDrawTime_ = drawTime_;
	if (kTja && cd.ScrollType != SCROLLType::Normal) { UpdateReturning(); }
}

void NoteTimeline::BuildReturning() {
	const auto& notes = session_.chart.TJANoteDatas;
	const auto& flow = session_.index.Flow();
	const auto& lanes = session_.index.Lanes();
	returning_.assign(lanes.size(), {});
	laneOfRun_.assign(flow.size(), (int)lanes.size() - 1);
	for (size_t l = 0; l < lanes.size(); ++l) {
		ReturningLane& lane = returning_[l];
		for (int r : lanes[l].runs) {
			if (lanes[l].current || notes[flow[r].first].BranchBlock >= 0) { laneOfRun_[r] = (int)l; } // (今の流れは最後なので、流れている段は今の流れで決まる)
			for (int i = flow[r].first; i <= flow[r].last; ++i) {
				if (!notes[i].BpmchangeFlag) { continue; }
				if (std::isfinite(notes[i].AbsTime)) { lane.byTime.push_back((int)lane.changes.size()); }
				lane.changes.push_back({ i, notes[i].BPM * notes[i].Beat });
			}
		}
		std::stable_sort(lane.byTime.begin(), lane.byTime.end(), [&](int a, int b) { return notes[lane.changes[a].note].AbsTime < notes[lane.changes[b].note].AbsTime; });
	}
}

void NoteTimeline::UpdateReturning() {
	const auto& notes = session_.chart.TJANoteDatas;
	// 流れが変わったか、時刻が戻ったら初めから
	bool rebuild = returningRevision_ != session_.index.Revision();
	for (const ReturningLane& lane : returning_) {
		rebuild = rebuild || (lane.passed > 0 && !BmPassed(notes[lane.changes[lane.byTime[lane.passed - 1]].note]));
	}
	if (rebuild) {
		returningRevision_ = session_.index.Revision();
		BuildReturning();
	}
	for (ReturningLane& lane : returning_) {
		for (; lane.passed < lane.byTime.size(); ++lane.passed) {
			const size_t at = (size_t)lane.byTime[lane.passed];
			if (!BmPassed(notes[lane.changes[at].note])) { break; }
			lane.changes[at].passed = true;
			if (lane.changes[at].direction < 0) { continue; }
			size_t next = at + 1;
			while (next < lane.changes.size() && lane.changes[next].passed) { ++next; }
			if (next == lane.changes.size()) { continue; }
			const ReturningLane::Change& change = lane.changes[next];
			while (!lane.rewrites.empty() && lane.rewrites.back().from >= change.note) { lane.rewrites.pop_back(); }
			lane.rewrites.push_back({ change.note, change.direction < 0, notes[change.note].AbsTime });
		}
	}
}

void NoteTimeline::RebuildBmPositions() {
	const ChartData& cd = session_.chart;
	if (cd.ScrollType == SCROLLType::Normal || std::exchange(bmPlaced_, true)) { return; }
	if (cd.IsTja()) { RebuildTjaPositions(); }
	if (cd.IsTmg()) { RebuildTmgPositions(); }
}

void NoteTimeline::RebuildTmgPositions() {
	const auto& notes = session_.chart.TMGNoteDatas;
	const std::vector<NoteIndex::FlowRun>& flow = session_.index.Flow();
	bmPlaces_.resize(notes.size());
	// BPM が少しずつ変わる区間の中では、道のりは、区間の始めからの道のり (TempoRegion) の差。
	// 過ぎたノーツの後は、今の時刻の道のりから測る (今の BPM は、過ぎたノーツの BPM と違うので)
	const ChartData& cd = session_.chart;
	const TempoRegion* region = nullptr; // 1 つ前のノーツのある区間
	double travelNow = 0;                // 今の時刻の道のり
	const auto enterRegion = [&](int note) {
		const TempoRegion* found = cd.TempoRegions.empty() ? nullptr : cd.TempoRegionOf(note);
		if (found != nullptr && !found->Flows) { found = nullptr; }
		if (found != nullptr && found != region) { travelNow = found->At(drawTime_ - notes[(size_t)found->First].AbsTime).travel; }
		region = found;
	};
	for (const NoteIndex::FlowRun& run : flow) {
		BmPlace place;
		double gap = run.gap;                  // 1 つ前のノーツからの時間
		const TMGNoteData* previous = nullptr; // 元の流れの、1 つ前のノーツ
		if (run.before >= 0) {
			const int from = flow[(size_t)run.before].last;
			previous = &notes[(size_t)from];
			place = bmPlaces_[(size_t)from];
		}
		for (int i = run.first; i <= run.last; ++i) {
			const TMGNoteData& item = notes[(size_t)i];
			if (item.Overlay()) { continue; }
			if (BmPassed(item) || previous == nullptr) { place = BmPlace{ item.AbsTime, 0 }; }
			else {
				enterRegion((int)(previous - notes.data()));
				if (region == nullptr) { place.distance += gap * (previous->BPM * previous->HiSpeed); }
				else if (BmPassed(*previous)) { place = BmPlace{ drawTime_, 240 * (region->TravelOf(i) - travelNow) * previous->HiSpeed }; }
				else { place.distance += 240 * (region->TravelOf(i) - region->TravelOf(i - 1)) * previous->HiSpeed; }
			}
			bmPlaces_[(size_t)i] = place;
			previous = &item;
			gap = item.RelaTime + item.DelayTime;
		}
	}
	// #LAYERSTART で重ねたノーツは、元の流れの同じ時刻の場所に置く (そこに元の流れのノーツがあれば、そのノーツと同じ位置になる)。
	// 重ねた範囲の中の BPM・HISPEED は、流れる速さには効かない (流れは元の範囲が決める)
	for (const NoteIndex::OverlayNote& overlay : session_.index.OverlayNotes()) {
		const TMGNoteData& item = notes[(size_t)overlay.note];
		const TMGNoteData& base = notes[(size_t)overlay.base];
		const BmPlace& from = bmPlaces_[(size_t)overlay.base];
		enterRegion(overlay.base);
		if (region != nullptr) {
			const TempoRegion::Point at = region->At(item.AbsTime - notes[(size_t)region->First].AbsTime);
			bmPlaces_[(size_t)overlay.note] = BmPassed(item) ? BmPlace{ drawTime_, (item.AbsTime - drawTime_) * at.bpm * base.HiSpeed }
				: BmPassed(base) ? BmPlace{ drawTime_, 240 * (at.travel - travelNow) * base.HiSpeed }
				: BmPlace{ from.anchorTime, from.distance + 240 * (at.travel - region->TravelOf(overlay.base)) * base.HiSpeed };
			continue;
		}
		const double speed = base.BPM * base.HiSpeed;
		bmPlaces_[(size_t)overlay.note] = BmPassed(item)
			? BmPlace{ drawTime_, (item.AbsTime - drawTime_) * speed } // 過ぎた: 元の流れの、その場所の速さで離れていく
			: BmPlace{ from.anchorTime, from.distance + overlay.since * speed };
	}
}

void NoteTimeline::RebuildTjaPositions() {
	const ChartData& cd = session_.chart;
	const auto& notes = cd.TJANoteDatas;
	if (notes.empty()) { return; }

	const std::vector<NoteIndex::FlowRun>& flow = session_.index.Flow();
	const bool jiro = cd.JiroScrollRounding();
	bmPosition_.resize(notes.size());
	if (jiro) { jiroOffsets_.resize(notes.size()); }
	if (jiro && jiroRevision_ != session_.index.Revision()) {
		jiroRevision_ = session_.index.Revision();
		BuildJiroSegments();
	}
	const bool bmScroll = cd.ScrollType == SCROLLType::BMScroll; // (BMSCROLL はスクロールを使わない)
	const auto firstStop = jiro ? std::lower_bound(jiroStopsByTime_.begin(), jiroStopsByTime_.end(), drawTime_,
		[](const auto& stop, double time) { return stop.start < time; }) : jiroStopsByTime_.end();
	const size_t firstStopIndex = firstStop - jiroStopsByTime_.begin();
	const int currentTempo = jiro && !jiroTempoNotes_.empty() ? JiroTempoAt(drawTime_) : 0;

	bmRunEnd_.assign(flow.size(), 0);
	// 流れのひと続き r のノーツ i が、逆走区間の前に戻ってくるか (i は r の中で増える順に調べる)
	size_t rewrite = 0;
	const std::vector<ReturningLane::Rewrite>* rewrites = nullptr;
	auto enter = [&](size_t r) {
		rewrites = &returning_[(size_t)laneOfRun_[r]].rewrites;
		rewrite = std::partition_point(rewrites->begin(), rewrites->end(), [&](const auto& w) { return w.from <= flow[r].first; }) - rewrites->begin();
	};
	auto returns = [&](int i) {
		while (rewrite < rewrites->size() && (*rewrites)[rewrite].from <= i) { ++rewrite; }
		return rewrite > 0 && (*rewrites)[rewrite - 1].reverse && notes[i].AbsTime < (*rewrites)[rewrite - 1].start;
	};
	// 自分の BPM で流れるノーツは自分の時刻と BPM で、ほかは今の BPM で流れたとした場合の時刻 time で
	auto place = [&](int i, bool ownBpm, double time) {
		const TJANoteData& n = notes[(size_t)i];
		bmPosition_[(size_t)i] = n.JiroTimedPosition ? 0 : ((ownBpm ? n.AbsTime : time) - drawTime_) / (240 / (ownBpm ? n.BPM : cd.NowBPM));
	};

	if (cd.Environment == GameEnvironment::TJAPlayer) {
		// TJAPlayer3: 判定枠を過ぎたノーツも今の BPM で流れる。今の流れで最後に過ぎたノーツを基準に、前後とも今の BPM でつなぐ
		int anchor = 0;
		for (int i = (int)notes.size() - 1; i > 0; --i) {
			if (BmPassed(notes[i]) && (flow.size() == 1 || cd.OnPlayableBranch(i))) { anchor = i; break; }
		}
		auto interval = [&](const TJANoteData& n) { return (n.RelaTime + n.DelayTime) / (cd.NowBPM / n.BPM); };
		// 流れのひと続き run の始めのノーツと、その前のノーツの間
		auto entry = [&](const NoteIndex::FlowRun& run) { return run.gap / (cd.NowBPM / notes[flow[run.before].last].BPM); };
		size_t anchorRun = 0;
		while (flow[anchorRun].last < anchor) { ++anchorRun; }
		pathRuns_.assign(flow.size(), 0);
		std::vector<double>& times = bmPosition_; // (時刻は、いったんここに作り、最後に距離にする)
		times[(size_t)anchor] = notes[anchor].AbsTime;
		size_t back = anchorRun;
		for (int i = anchor;;) { // 流れをさかのぼる
			pathRuns_[back] = 1;
			for (; i > flow[back].first; --i) { times[(size_t)i - 1] = times[(size_t)i] - interval(notes[i - 1]); }
			if (flow[back].before < 0) { break; }
			const int from = flow[flow[back].before].last;
			times[(size_t)from] = times[(size_t)i] - entry(flow[back]);
			back = (size_t)flow[back].before;
			i = from;
		}
		for (size_t r = 0; r < flow.size(); ++r) { // 残り (基準の後と、ほかの段) を、前から
			if (pathRuns_[r] && r != anchorRun) { continue; }
			const NoteIndex::FlowRun& run = flow[r];
			for (int i = r == anchorRun ? anchor + 1 : run.first; i <= run.last; ++i) {
				times[(size_t)i] = i == run.first ? times[(size_t)flow[run.before].last] + entry(run) : times[(size_t)i - 1] + interval(notes[i - 1]);
			}
		}
		for (size_t r = 0; r < flow.size(); ++r) {
			enter(r);
			for (int i = flow[r].first; i <= flow[r].last; ++i) { place(i, returns(i), times[(size_t)i]); }
		}
		return;
	}

	for (size_t r = 0; r < flow.size(); ++r) {
		const NoteIndex::FlowRun& run = flow[r];
		enter(r);
		double time = 0;
		int chainBreaks = 0; // 足し始めたノーツまでの区切り
		if (run.before >= 0) { // 流れの中で 1 つ前のノーツの続きから
			const TJANoteData& from = notes[flow[run.before].last];
			time = run.direct
				? bmRunEnd_[(size_t)run.before] + (from.RelaTime / (cd.NowBPM / from.BPM) + from.DelayTime / (cd.NowBPM / from.BPM))
				: bmRunEnd_[(size_t)run.before] + run.gap / (cd.NowBPM / from.BPM);
			if (jiro) { chainBreaks = jiroRuns_[run.before].chainBreak; }
		}
		for (int i = run.first; i <= run.last; ++i) {
			const TJANoteData& item = notes[i];
			const bool passed = BmPassed(item);
			const bool returning = returns(i);
			if (passed || i == 0) {
				time = item.AbsTime;
				if (jiro) { chainBreaks = JiroBreakAt(r, item); }
			}
			else {
				if (i != run.first) {
					const TJANoteData& prev = notes[i - 1];
					time += prev.RelaTime / (cd.NowBPM / prev.BPM) + prev.DelayTime / (cd.NowBPM / prev.BPM);
				}
			}
			place(i, passed || returning, time);
			if (!jiro) { continue; }

			JiroOffsets& offsets = jiroOffsets_[(size_t)i];
			offsets = JiroOffsets();
			if (!item.JiroTimedPosition && item.AbsTime < drawTime_) { continue; }
			const auto [scrollX, scrollY] = cd.ScrollOf(item);
			// 描画時刻からノーツまでにある正の #DELAY を、区間丸めとは独立に引く。
			const size_t lastStopIndex = std::upper_bound(firstStop, jiroStopsByTime_.end(), item.AbsTime,
				[](double time, const auto& stop) { return time < stop.start; }) - jiroStopsByTime_.begin();
			if (item.JiroTimedPosition) {
				const int targetTempo = JiroTempoAt(item.AbsTime);
				auto offset = [&](double scroll) {
					return JiroTimedTravel(scroll, item.AbsTime, currentTempo, targetTempo) +
						JiroOffset(scroll, 0, 0, firstStopIndex, lastStopIndex);
				};
				offsets.x = offset(bmScroll ? 1 : scrollX);
				if (!bmScroll) { offsets.y = offset(scrollY); }
				continue;
			}
			const int itemBreak = JiroBreakAt(r, item);
			const int fromBreak = returning ? itemBreak : chainBreaks;
			offsets.x = JiroOffset(bmScroll ? 1 : scrollX, fromBreak, itemBreak, firstStopIndex, lastStopIndex);
			if (!bmScroll) { offsets.y = JiroOffset(scrollY, fromBreak, itemBreak, firstStopIndex, lastStopIndex); }
		}
		bmRunEnd_[r] = time;
		if (jiro) { jiroRuns_[r].chainBreak = chainBreaks; }
	}
}

// 太鼓さん次郎の環境: 区切り (BPMCHANGE) ごとの、手前の区間の長さと、停止・時刻で引く BPM の一覧を作る
void NoteTimeline::BuildJiroSegments() {
	const ChartData& cd = session_.chart;
	const auto& notes = cd.TJANoteDatas;
	const std::vector<NoteIndex::FlowRun>& flow = session_.index.Flow();
	jiroSegments_.clear();
	jiroPreviousBreaks_.clear();
	jiroPrefix_.clear();
	jiroTempoNotes_.clear();
	jiroTempoTimes_.Clear();
	jiroRuns_.assign(flow.size(), JiroRun());
	const auto& rolls = session_.index.RollNotes();
	const bool hasTimedPositions = std::any_of(rolls.begin(), rolls.end(),
		[&](int i) { return notes[i].JiroTimedPosition; });
	if (hasTimedPositions) {
		jiroTempoTimes_.Add(notes.front().AbsTime, 0);
		jiroTempoNotes_.push_back(0);
	}
	for (size_t r = 0; r < flow.size(); ++r) {
		const NoteIndex::FlowRun& run = flow[r];
		JiroRun& state = jiroRuns_[r];
		state.written = run.first == 0 ? 0 : notes[run.first - 1].JiroBreakCount;
		if (run.before >= 0) {
			const JiroRun& from = jiroRuns_[run.before];
			const TJANoteData& last = notes[flow[run.before].last];
			state.entered = JiroBreakAt((size_t)run.before, last);
			state.length = from.length + run.gap * last.BPM * JiroEnvironment::PxPerBpmSec;
			state.measured = from.measured && run.direct;
		}
		int previousBreak = state.entered;
		for (int i = run.first; i <= run.last; ++i) {
			const TJANoteData& note = notes[i];
			if (i > 0 && note.JiroBreakCount != notes[i - 1].JiroBreakCount) {
				jiroSegments_.push_back(state.measured ? note.JiroSegmentPx : state.length);
				jiroPreviousBreaks_.push_back(previousBreak);
				previousBreak = note.JiroBreakCount;
				state.length = 0;
				state.measured = true;
				// (時刻で引く BPM は、今の流れのものだけ)
				if (hasTimedPositions && (flow.size() == 1 || cd.OnPlayableBranch(i))) {
					jiroTempoTimes_.Add(note.AbsTime, (int)jiroTempoNotes_.size());
					jiroTempoNotes_.push_back(i);
				}
			}
			if (i < run.last) { state.length += (note.RelaTime + note.DelayTime) * note.BPM * JiroEnvironment::PxPerBpmSec; }
		}
	}
	if (hasTimedPositions) { jiroTempoTimes_.Sort(); }
	jiroStopsByTime_.clear();
	for (const JiroScrollStop& stop : cd.JiroScrollStops) {
		if (stop.everyLane || cd.BlockFlows(stop.block)) { jiroStopsByTime_.push_back(stop); }
	}
	std::stable_sort(jiroStopsByTime_.begin(), jiroStopsByTime_.end(),
		[](const auto& a, const auto& b) { return a.start < b.start; });
}

// 流れのひと続き run の中のノーツから見て、流れの中で最後に通った区切り (そのノーツを含む。無ければ 0)
int NoteTimeline::JiroBreakAt(size_t run, const TJANoteData& note) const {
	const JiroRun& state = jiroRuns_[run];
	return note.JiroBreakCount > state.written ? note.JiroBreakCount : state.entered;
}

int NoteTimeline::JiroTempoAt(double time) const {
	return (std::max)(0, jiroTempoTimes_.LastNoteIn(jiroTempoTimes_.CountAtOrBefore(time)));
}

double NoteTimeline::JiroTimedTravel(double scroll, double noteTime, int current, int target) {
	if (scroll == 0) { return 0; }
	const auto& notes = session_.chart.TJANoteDatas;
	auto tempo = [&](int section) -> const TJANoteData& { return notes[jiroTempoNotes_[section]]; };
	auto pixels = [scroll](double seconds, double bpm) {
		return JiroEnvironment::PixelSpan(seconds, bpm, scroll);
	};
	const int next = current + 1;
	if (next > target || noteTime < tempo(next).AbsTime) {
		return JiroEnvironment::OffsetFromPixels(pixels(noteTime - drawTime_, tempo(target).BPM));
	}

	// 次郎は始点・終点それぞれの時刻から BPM を引き、区間ごとに整数 px で積算する。
	auto& sums = JiroPrefix(scroll).tempoTravel;
	if (sums.empty()) {
		sums.resize(jiroTempoNotes_.size());
		for (int k = 1; k < (int)sums.size(); ++k) {
			sums[k] = sums[k - 1] + pixels(tempo(k).AbsTime - tempo(k - 1).AbsTime, tempo(k - 1).BPM);
		}
	}
	return JiroEnvironment::OffsetFromPixels(pixels(tempo(next).AbsTime - drawTime_, tempo(current).BPM) +
		sums[target] - sums[next] + pixels(noteTime - tempo(target).AbsTime, tempo(target).BPM));
}

NoteTimeline::JiroOffsetSums& NoteTimeline::JiroPrefix(double scroll) {
	if (jiroPrefix_.size() >= kMaxJiroPrefix && !jiroPrefix_.contains(scroll)) { jiroPrefix_.clear(); }
	return jiroPrefix_[scroll];
}

double NoteTimeline::JiroOffset(double scroll, int fromBreak, int toBreak, size_t firstStop, size_t lastStop) {
	if ((fromBreak == toBreak && firstStop == lastStop) || scroll == 0) { return 0; }
	auto& sums = JiroPrefix(scroll);
	if (sums.rounding.empty()) {
		sums.rounding.resize(jiroSegments_.size() + 1);
		for (size_t k = 0; k < jiroSegments_.size(); ++k) {
			sums.rounding[k + 1] = sums.rounding[jiroPreviousBreaks_[k]] + JiroEnvironment::ScrollRounding(jiroSegments_[k], scroll);
		}
		sums.stops.resize(jiroStopsByTime_.size() + 1);
		for (size_t k = 0; k < jiroStopsByTime_.size(); ++k) {
			const auto& stop = jiroStopsByTime_[k];
			const double px = JiroEnvironment::Truncate(stop.duration * stop.bpm * JiroEnvironment::PxPerBpmSec * scroll);
			sums.stops[k + 1] = sums.stops[k] + px / JiroEnvironment::MeasurePx;
		}
	}
	return (sums.rounding[toBreak] - sums.rounding[fromBreak]) - (sums.stops[lastStop] - sums.stops[firstStop]);
}

// 通過した (叩ける分岐の) ノーツの BPM・歌詞・LEVELHOLD・ゴーゴー
//   - BPM・HiSpeed は旧実装でも「通過したノーツを配列の順に代入」していたので、配列でいちばん後ろの通過済みノーツの値になる
//     (通過したノーツが無ければ、譜面の初めの値)。時刻順の一覧の先頭から「時刻を過ぎた数」までの最大のノーツ番号で求める
//     #LAYERSTART で重ねた譜面では、元の流れのもの (重ねたノーツは数えない)
//   - 歌詞は、最後に過ぎた #LYRIC のもの
//   - LEVELHOLD は、過ぎたものが 1 つでもあれば。ゴーゴーは、最後に効いたもの
template<class Note>
void NoteTimeline::ApplyPassedEvents(const std::vector<Note>& notes) {
	ChartData& cd = session_.chart;
	const NoteIndex& index = session_.index;

	// BPM・歌詞・HiSpeed は位置と表示にだけ効くので描画の時刻で決める (UpdateTja/UpdateTmg を参照)
	const auto passedIn = [&](const NoteIndex::TimeList& list) { return cd.ChartCreateMode ? list.CountAtOrBefore(drawTime_) : list.CountBefore(drawTime_); };
	int last = -1;
	for (int l = 0; l < index.OnBranchListCount(); ++l) {
		const NoteIndex::TimeList& list = index.OnBranchList(l);
		last = (std::max)(last, list.LastNoteIn(passedIn(list)));
	}
	if (last < 0) { cd.SetFirstTempo(); }
	else {
		const Note& item = notes[last];
		cd.NowBPM = item.BPM;
		if constexpr (std::is_same_v<Note, TMGNoteData>) {
			cd.NowHiSpeed = item.HiSpeed;
			// (BPM が少しずつ変わる区間の中なら、今の時刻の BPM)
			const TempoRegion* region = cd.TempoRegionOf(last);
			if (region != nullptr && region->Flows) { cd.NowBPM = region->At(drawTime_ - notes[(size_t)region->First].AbsTime).bpm; }
		}
	}
	if constexpr (std::is_same_v<Note, TJANoteData>) {
		// (太鼓さん大次郎の再現のゴーゴーは、命令を書いた時刻ではなく、過ぎた音符・小節線で決まる: DaijiroEnvironment の「ゴーゴー」)
		if (cd.Daijiro()) {
			// (止めた時刻ちょうどに切り替わるものも、丸めの差しか無いものも、過ぎたことにする)
			const NoteIndex::TimeList& switches = index.GogoNotes();
			const size_t passed = (std::max)(switches.CountBefore(gameClock_.before), switches.CountAtOrBefore(gameClock_.upTo + DaijiroEnvironment::SameTime));
			const bool gogo = passed > 0 && notes[switches.NoteAt(passed - 1)].DaijiroGogo;
			if (gogo && !cd.GOGOFlag) { session_.anim[Anim::GOGOTime] = cd.NowTime; }
			cd.GOGOFlag = gogo;
		}
	}
	cd.NowLyricIndex = 0;
	for (size_t k = passedIn(index.LyricNotes()); k-- > 0;) {
		const int note = index.LyricNotes().NoteAt(k);
		if (!cd.OnPlayableBranch(note)) { continue; }
		cd.NowLyricIndex = notes[(size_t)note].LyricIndex;
		break;
	}

	bool hold = !cd.ChartCreateMode && cd.LevelHold; // (演奏中は、一度止まったら止まったまま)
	for (size_t k = 0; k < holds_.Size() && !hold; ++k) {
		// (太鼓さん大次郎の再現では、今の段の中のものだけ。演奏中は DaijiroBranches が、分岐を決めるのと時刻の順にそろえて見る)
		hold = holds_.Taken(k, gameClock_) && (!cd.Daijiro() || (cd.ChartCreateMode && cd.OnOwnLane(notes[(size_t)holds_.NoteOf(k)])));
	}
	cd.LevelHold = hold;

	if (cd.Daijiro()) { return; }
	const int gogo = gogos_.LastTaken(gameClock_);
	const bool on = gogo >= 0 && notes[(size_t)gogos_.NoteOf((size_t)gogo)].GOGOFlag == GOGOTime::GOGOStart;
	// (炎は、#GOGOSTART のたびに始め直す。止めているときは、炎が点いている間は、始まった時刻をそのままにする)
	if (on && (cd.ChartCreateMode ? !cd.GOGOFlag : gogo != gogoSwitch_)) { session_.anim[Anim::GOGOTime] = cd.NowTime; }
	gogoSwitch_ = gogo;
	cd.GOGOFlag = on;
}

// NOTESPAWN: 「時刻 - 秒数」を過ぎると、付いたノーツから次の同じ種類の NOTESPAWN (か Init) の手前までを表示する / 消す。両方が効いていれば、後から効いたほう
void NoteTimeline::UpdateNoteSpawns(const std::vector<TMGNoteData>& notes) {
	const std::vector<int>& spawnNotes = session_.index.SpawnNotes();
	for (size_t s = 0; s < spawnSlots_.size(); ++s) {
		SpawnSlot& slot = spawnSlots_[s];
		std::optional<bool> shown;
		int latest = -1;
		for (const auto& [type, source] : { std::pair{ NoteSpawnType::Spawn, slot.spawn }, std::pair{ NoteSpawnType::Vanish, slot.vanish } }) {
			for (size_t k = (size_t)source.first; k < (size_t)source.first + (size_t)source.count; ++k) {
				if (spawnTypes_[k] != type || !spawns_.Taken(k, drawClock_) || spawns_.Rank(k) < latest) { continue; }
				latest = spawns_.Rank(k);
				shown = type == NoteSpawnType::Spawn;
			}
		}
		if (std::exchange(slot.shown, shown) == shown) { continue; }
		const size_t end = s + 1 < spawnNotes.size() ? (size_t)spawnNotes[s + 1] : notes.size();
		for (size_t i = (size_t)spawnNotes[s]; i < end; ++i) { displayed_[i] = shown.value_or(notes[i].DisplayFlag) ? 1 : 0; }
	}
}

// GRADATION: 開始ノーツから次の GRADATION 開始/終了ノーツまでの各パラメータを補間する
//
// 値が n 個 ("a~b~c" なら 3 個) のパラメータは n-1 区間に分かれ、区間 phase の値 → 区間 phase+1 の値へ変化する。
// phase は必ず 0..n-2 に収める (旧実装は区間の境目ちょうどや時間 0・NaN のときに n-1 以上になり、範囲外を読んでいた)。
// 始まる前は、譜面に書いてあるまま (最初の値 (区間 0 の始点)。範囲の間に別の値を書いたノーツは、その値)。
TMGNoteParams NoteTimeline::ParamsOf(int note) {
	const NoteIndex& index = session_.index;
	const auto& notes = session_.chart.TMGNoteDatas;
	TMGNoteParams params = notes[(size_t)note];
	const int slotIndex = Current() ? index.GradationSlotOf(note) : -1;
	if (slotIndex < 0) { return params; }
	GradationSlot& slot = gradationSlots_[(size_t)slotIndex];
	if (slot.frame != frame_) {
		slot.frame = frame_;
		ComputeGradation(slotIndex);
	}
	if (!slot.started) { return params; }
	const GradationData& g = *session_.chart.GradationOf(notes[index.GradationNotes()[(size_t)slotIndex]]);
	for (size_t k = 0; k < g.Tracks.size(); ++k) {
		if (g.Tracks[k].Moves()) { params.*TMGNoteParams::GradationTarget(g.Tracks[k].param) = gradationValues_[(size_t)slot.firstValue + k]; }
	}
	return params;
}

// 範囲 slotIndex の今の値を計算する (ノーツの値に重ねるのは ParamsOf)
void NoteTimeline::ComputeGradation(int slotIndex) {
	GradationSlot& slot = gradationSlots_[(size_t)slotIndex];
	const ChartData& cd = session_.chart;
	const GradationData& g = *cd.GradationOf(cd.TMGNoteDatas[session_.index.GradationNotes()[(size_t)slotIndex]]);
	// (叩ける間に始まった変化は、その後で叩けない段になっても、終わりまで進める: 範囲の後ろの、ほかの段・分岐の外のノーツにも効いている)
	slot.started = gradations_.Taken((size_t)slotIndex, EffectList::Clock{ gameTime_ });
	if (!slot.started) { return; } // (始まる前は、譜面に書いてあるまま)
	const double elapsed = gameTime_ - gradations_.TimeOf((size_t)slotIndex); // 変化を始めてからの時間
	const double rate = elapsed < g.MotionTime ? elapsed / g.MotionTime : 1; // (MotionTime が 0 や NaN でも終わったことにする)
	if (std::exchange(slot.ended, rate == 1) && slot.ended) { return; } // (終わりの値は、もう計算してある)
	for (size_t k = 0; k < g.Tracks.size(); ++k) {
		const GradationTrack& track = g.Tracks[k];
		if (track.values.size() > 1) { gradationValues_[(size_t)slot.firstValue + k] = track.Output(g.ValueAt(track.values, rate)); }
	}
}

} // namespace tmg
