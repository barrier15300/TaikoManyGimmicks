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
	if (SameStop(drawTime)) { return; }
	const bool editing = BeginUpdate<TJANoteData>(drawTime);
	ChartData& cd = session_.chart;
	auto& notes = cd.TJANoteDatas;
	const NoteIndex& index = session_.index;

	// 判定枠の移動量は全ノーツの JPOSAddPx の合計。JPOSSCROLL の無いノーツは 0 のままなので、一覧のものだけ足せばよい
	// TJAPlayer3 の再現では、移動中は「前のフレームからの時間 × 速さ」を足していく (デルタタイム方式)。
	// 終わるフレームでも、そのフレームの分を全部足すので、フレームの間隔によって最後の位置が少しずれる (TJAPlayer3 と同じ)。
	// 譜面制作モードの停止中と、時刻が戻ったときは、開始からの経過時間で求める。
	// OpenTaiko の再現では、次の JPOSSCROLL が始まると、動いている途中の前の JPOSSCROLL はそこで止まる (残りの分は動かない。
	// 掛ける時間が 0 のものは、同じ時刻に次が始まっても終わりの位置まで動く。OpenTaiko が譜面を読んだ後に移動を切り詰めるのと同じ)
	const bool deltaJpos = cd.Environment == GameEnvironment::TJAPlayer && !editing && cd.NowTime >= jposPreviousTime_;
	const bool cutJpos = cd.Environment == GameEnvironment::OpenTaiko;
	double jposX = 0;
	double jposY = 0;
	TJANoteData* moving = nullptr; // (cutJpos: この分岐で最後に始まった JPOSSCROLL)
	for (int i : index.JposNotes()) {
		TJANoteData& item = notes[i];
		const bool started = item.AbsTime < cd.NowTime && OnBranch(item);
		if (cutJpos && started) {
			if (moving != nullptr && moving->JPOSMotionSec > 0 && item.AbsTime < moving->AbsTime + moving->JPOSMotionSec) {
				// 前のものを、このノーツの時刻までに動いた分で止める (もう足した分は引いて、足し直す)
				const double rate = std::clamp((item.AbsTime - moving->AbsTime) / moving->JPOSMotionSec, 0.0, 1.0);
				jposX -= moving->JPOSAddPx_x;
				jposY -= moving->JPOSAddPx_y;
				moving->JPOSAddPx_x = rate * moving->JPOSMotionPx_x;
				moving->JPOSAddPx_y = rate * moving->JPOSMotionPx_y;
				moving->JPOSFlag = 0;
				jposX += moving->JPOSAddPx_x;
				jposY += moving->JPOSAddPx_y;
			}
			moving = &item;
		}
		if (started && item.JPOSFlag == 2) {
			item.JPOSFlag = 1;
			if (deltaJpos) {
				item.JPOSAddPx_x = 0;
				item.JPOSAddPx_y = 0;
			}
		}
		if (started && item.JPOSFlag == 1) {
			if (deltaJpos && !(item.JPOSMotionSec > 0)) {
				// (掛ける時間が 0 の移動は、時間で割らずに、すぐ終わりの位置にする。割ると位置が無限大になり、戻らない)
				item.JPOSAddPx_x = item.JPOSMotionPx_x;
				item.JPOSAddPx_y = item.JPOSMotionPx_y;
				item.JPOSFlag = 0;
			}
			else if (deltaJpos) {
				const double rate = (cd.NowTime - (std::max)(jposPreviousTime_, item.AbsTime)) / item.JPOSMotionSec;
				item.JPOSAddPx_x += rate * item.JPOSMotionPx_x;
				item.JPOSAddPx_y += rate * item.JPOSMotionPx_y;
				if (item.AbsTime + item.JPOSMotionSec < cd.NowTime) { item.JPOSFlag = 0; }
			}
			else {
				const double rate = (cd.NowTime - item.AbsTime) / item.JPOSMotionSec;
				item.JPOSAddPx_x = rate * item.JPOSMotionPx_x;
				item.JPOSAddPx_y = rate * item.JPOSMotionPx_y;
				if (item.AbsTime + item.JPOSMotionSec < cd.NowTime) {
					item.JPOSFlag = 0;
					item.JPOSAddPx_x = item.JPOSMotionPx_x;
					item.JPOSAddPx_y = item.JPOSMotionPx_y;
				}
			}
		}
		jposX += item.JPOSAddPx_x;
		jposY += item.JPOSAddPx_y;
	}
	jposPreviousTime_ = cd.NowTime;

	EndUpdate(notes, editing);
	cd.Note_addx = jposX;
	cd.Note_addy = jposY;
}

void NoteTimeline::UpdateTmg(double drawTime) {
	if (SameStop(drawTime)) { return; }
	const bool editing = BeginUpdate<TMGNoteData>(drawTime);
	ChartData& cd = session_.chart;
	auto& notes = cd.TMGNoteDatas;
	const NoteIndex& index = session_.index;

	// JPOSSCROLL (Default 指定なら、それまでの移動量を打ち消す位置へ戻る。「それまで」は一覧で前にあるノーツの合計。
	// 一覧は配列の順。#LAYERSTART で重ねた譜面では時刻の順)
	double jposX = 0;
	double jposY = 0;
	for (int i : index.JposNotes()) {
		TMGNoteData& item = notes[i];
		const bool onBranch = OnBranch(item);
		if (item.AbsTime < cd.NowTime && item.JPOSFlag == 2 && onBranch) {
			item.JPOSFlag = 1;
		}
		if (item.AbsTime < cd.NowTime && item.JPOSFlag == 1 && onBranch) {
			// (打ち消すのは、この移動が終わる時刻まで (途中なら今まで) に動いた分。フレームの間隔で変わらないように、時刻から求める)
			if (item.JPOSDefaultPosFlag) { std::tie(item.JPOSMotionPx_x, item.JPOSMotionPx_y) = JposTakenBack(i, (std::min)(cd.NowTime, item.AbsTime + item.JPOSMotionSec)); }
			item.JPOSAddPx_x = ((cd.NowTime - item.AbsTime) / item.JPOSMotionSec) * item.JPOSMotionPx_x;
			item.JPOSAddPx_y = ((cd.NowTime - item.AbsTime) / item.JPOSMotionSec) * item.JPOSMotionPx_y;
			if (item.AbsTime + item.JPOSMotionSec < cd.NowTime) {
				item.JPOSFlag = 0;
				item.JPOSAddPx_x = item.JPOSMotionPx_x;
				item.JPOSAddPx_y = item.JPOSMotionPx_y;
			}
		}
		jposX += item.JPOSAddPx_x;
		jposY += item.JPOSAddPx_y;
	}

	// NOTESPAWN は、効く順に。ただし、段が変わって今から流れるもののうち、前に進めたときまでに時刻を過ぎていたものは、今まとめて効くので、書かれた順に
	const double before = editing || drawTime_ < spawnTime_ ? -std::numeric_limits<double>::infinity() : spawnTime_;
	spawnTime_ = drawTime_;
	if (cd.BranchRevision != spawnBranchRevision_) {
		spawnBranchRevision_ = cd.BranchRevision;
		for (const int i : index.SpawnNotes()) {
			for (int k = 0; k < notes[i].NoteSpawnCount && OnBranch(notes[i]); ++k) { ApplyNoteSpawn(i, k, before); }
		}
	}
	for (const NoteIndex::Step& step : spawnSteps_) {
		if (OnBranch(notes[step.note])) { ApplyNoteSpawn(step.note, step.index, drawTime_); }
	}
	UpdateGradations(notes);

	EndUpdate(notes, editing);
	cd.Note_addx = jposX;
	cd.Note_addy = jposY;
}

std::pair<double, double> NoteTimeline::JposTakenBack(int index, double time) const {
	const auto& notes = session_.chart.TMGNoteDatas;
	double x = 0, y = 0;
	for (const int i : session_.index.JposNotes()) {
		if (i == index) { break; }
		const TMGNoteData& item = notes[i];
		if (!(item.AbsTime < time) || item.JPOSFlag == 2) { continue; } // (2: まだ始まっていない・叩けない段のもの)
		const double rate = item.AbsTime + item.JPOSMotionSec < time ? 1 : (time - item.AbsTime) / item.JPOSMotionSec;
		x += rate * item.JPOSMotionPx_x;
		y += rate * item.JPOSMotionPx_y;
	}
	return { -x, -y };
}

template<class Note>
bool NoteTimeline::BeginUpdate(double drawTime) {
	drawTime_ = drawTime;
	ChartData& cd = session_.chart;
	auto& notes = cd.Notes<Note>();
	NoteIndex& index = session_.index;
	index.Refresh(cd);
	EnsureInitialState(notes);
	if constexpr (std::is_same_v<Note, TJANoteData>) { ApplyJiroLaneScroll(); }
	const bool editing = cd.ChartCreateMode;
	if (editing) { RestoreForEdit(notes); }

	for (int i : index.SuddenNotes()) { UpdateSudden(notes, i); }
	CollectStoppedSudden(notes);
	UpdateBmScroll(notes);
	return editing;
}

template<class Note>
void NoteTimeline::EndUpdate(std::vector<Note>& notes, bool editing) {
	ApplyPassedEvents(notes);
	if (editing) { KeepGogoStartForEdit(); }
}

template<class Note>
void NoteTimeline::EnsureInitialState(const std::vector<Note>& notes) {
	const NoteIndex& index = session_.index;
	if (initialRevision_ == index.BuildRevision()) { return; }
	initialRevision_ = index.BuildRevision();
	const ChartData& cd = session_.chart;

	initialSudden_.clear();
	for (int i : index.SuddenNotes()) { initialSudden_.push_back(notes[i].SuddenFlag); }
	initialJpos_.clear();
	for (int i : index.JposNotes()) {
		const Note& note = notes[i];
		JposState state;
		state.flag = note.JPOSFlag;
		state.motionX = note.JPOSMotionPx_x;
		state.addX = note.JPOSAddPx_x;
		state.motionY = note.JPOSMotionPx_y;
		state.addY = note.JPOSAddPx_y;
		initialJpos_.push_back(state);
	}
	initialGogo_.clear();
	for (int i : index.EventNotes()) { initialGogo_.push_back(notes[i].GOGOFlag); }
	initialSpawn_.clear();
	initialDisplay_.clear();
	spawnSteps_.clear();
	spawnTime_ = -std::numeric_limits<double>::infinity();
	if constexpr (std::is_same_v<Note, TMGNoteData>) {
		for (int i : index.SpawnNotes()) {
			int k = 0;
			for (const auto& spawn : cd.NoteSpawnsOf(notes[i])) {
				initialSpawn_.push_back(spawn.Type);
				spawnSteps_.push_back({ notes[i].AbsTime - spawn.Sec, i, k++ });
			}
		}
		NoteIndex::SortSteps(spawnSteps_);
		if (!index.SpawnNotes().empty()) {
			initialDisplay_.reserve(notes.size());
			for (const auto& note : notes) { initialDisplay_.push_back(note.DisplayFlag ? 1 : 0); }
		}
	}
	initialBpm_ = cd.NowBPM;
	initialHiSpeed_ = cd.NowHiSpeed;
	initialLyric_ = cd.NowLyricIndex;
	initialLevelHold_ = cd.LevelHold;
	initialGogoFlag_ = cd.GOGOFlag;
}

template<class Note>
void NoteTimeline::RestoreForEdit(std::vector<Note>& notes) {
	ChartData& cd = session_.chart;
	const NoteIndex& index = session_.index;
	gogoWasOn_ = cd.GOGOFlag;
	gogoStart_ = session_.anim[Anim::GOGOTime];

	const auto& sudden = index.SuddenNotes();
	if (sudden.size() == initialSudden_.size()) {
		for (size_t k = 0; k < sudden.size(); ++k) { notes[sudden[k]].SuddenFlag = initialSudden_[k]; }
	}
	const auto& jpos = index.JposNotes();
	if (jpos.size() == initialJpos_.size()) {
		for (size_t k = 0; k < jpos.size(); ++k) {
			Note& note = notes[jpos[k]];
			const JposState& state = initialJpos_[k];
			note.JPOSFlag = state.flag;
			note.JPOSMotionPx_x = state.motionX; // (TMG の JPOSSCROLL の Default 指定は、移動量を通過したときに書き換える)
			note.JPOSAddPx_x = state.addX;
			note.JPOSMotionPx_y = state.motionY;
			note.JPOSAddPx_y = state.addY;
		}
	}
	const auto& events = index.EventNotes();
	if (events.size() == initialGogo_.size()) {
		for (size_t k = 0; k < events.size(); ++k) { notes[events[k]].GOGOFlag = initialGogo_[k]; }
	}
	if constexpr (std::is_same_v<Note, TMGNoteData>) {
		size_t k = 0;
		for (int i : index.SpawnNotes()) {
			for (auto& spawn : cd.NoteSpawnsOf(notes[i])) {
				if (k < initialSpawn_.size()) { spawn.Type = initialSpawn_[k]; }
				++k;
			}
		}
		if (initialDisplay_.size() == notes.size()) {
			for (size_t i = 0; i < notes.size(); ++i) { notes[i].DisplayFlag = initialDisplay_[i] != 0; }
		}
	}
	cd.NowBPM = initialBpm_;
	cd.NowHiSpeed = initialHiSpeed_;
	cd.NowLyricIndex = initialLyric_;
	cd.LevelHold = initialLevelHold_;
	cd.GOGOFlag = initialGogoFlag_;
}

bool NoteTimeline::SameStop(double drawTime) {
	const ChartData& cd = session_.chart;
	session_.index.Refresh(cd);
	const StopPoint now{ cd.ChartCreateMode, drawTime, cd.NowTime, session_.index.BuildRevision(), cd.BranchRevision, cd.NowBranchFlag };
	return std::exchange(stop_, now) == now && now.stopped;
}

void NoteTimeline::RestoreInitial() {
	ChartData& cd = session_.chart;
	stop_ = {};
	if (initialRevision_ != session_.index.BuildRevision()) { return; }
	cd.ForEachNoteList([&](auto& notes) { RestoreForEdit(notes); });
}

void NoteTimeline::KeepGogoStartForEdit() {
	ChartData& cd = session_.chart;
	if (gogoWasOn_ && cd.GOGOFlag) { // ゴーゴー中のまま: 始まった時刻を引き継ぐ (毎フレーム始め直さない)
		session_.anim[Anim::GOGOTime] = gogoStart_;
	}
}

template<class Note>
bool NoteTimeline::OnBranch(const Note& item) const {
	const ChartData& cd = session_.chart;
	return cd.OnPlayableBranch(item);
}

template<class Note>
bool NoteTimeline::Passed(const Note& item) const {
	const ChartData& cd = session_.chart;
	return cd.ChartCreateMode ? item.AbsTime <= cd.NowTime : item.AbsTime < cd.NowTime;
}

// SUDDEN で止まっているノーツを集める (出現前のノーツは描かれず、動き出したノーツは通常の位置なので要らない)
template<class Note>
void NoteTimeline::CollectStoppedSudden(const std::vector<Note>& notes) {
	stoppedSudden_.clear();
	for (int i : session_.index.SuddenNotes()) {
		if (notes[i].SuddenFlag == 1) { stoppedSudden_.push_back(i); }
	}
}

// SUDDEN: 出現時刻になったら停止状態で現れ、動き出し時刻から流れ始める (描画の時刻で決める。UpdateTja/UpdateTmg 参照)
template<class Note>
void NoteTimeline::UpdateSudden(std::vector<Note>& notes, int index) {
	Note& item = notes[index];
	const bool onBranch = OnBranch(item);
	if (item.AbsTime - item.SuddenSpawnSec < drawTime_ && item.SuddenFlag == 2 && onBranch) {
		item.SuddenFlag = 1;
		// (連打は、終点も一緒に出る。終点の手前で SUDDEN をやめてあれば、終点は初めから流れているので止めない)
		if (IsRollType(item.Type) && notes[item.RollEndIndex].SuddenFlag == 2) { notes[item.RollEndIndex].SuddenFlag = 1; }
	}
	if (item.AbsTime - item.SuddenMotionSec < drawTime_ && item.SuddenFlag == 1 && onBranch) {
		item.SuddenFlag = 0;
	}
}

template<class Note>
void NoteTimeline::UpdateBmScroll(std::vector<Note>& notes) {
	ChartData& cd = session_.chart;
	const NoteIndex& index = session_.index;
	if (cd.ChartCreateMode) { // 停止中は NoteProgress (ApplyEditBoundary・RebuildBpmSpawnForEdit)
		bmEditing_ = true;
		return;
	}
	if (bmEditing_ || bmRevision_ != index.BuildRevision()) {
		// 演奏を始めた・譜面制作モードから再生した: 時刻順に初めから (旧実装の最初のティックの全ノーツ処理と同じ)
		bmEditing_ = false;
		bmRevision_ = index.BuildRevision();
		bmCursor_ = 0;
		passedBpmChanges_.clear();
	}
	else if constexpr (!std::is_same_v<Note, TMGNoteData>) {
		if (cd.JiroScrollRounding() && drawTime_ < lastBmDrawTime_) {
			// 負の DELAY を挟んで停止が重なると、描画時刻だけが戻ることがある。
			for (size_t i = 0; i < notes.size(); ++i) {
				notes[i].BMFlag = false;
				notes[i].BpmSpawnFlag = false;
				notes[i].BpmchangeFlag = i == 0 || notes[i].JiroBreakCount != notes[i - 1].JiroBreakCount;
			}
			bmCursor_ = 0;
			passedBpmChanges_.clear();
		}
	}
	lastBmDrawTime_ = drawTime_;
	if constexpr (!std::is_same_v<Note, TMGNoteData>) {
		if (cd.ScrollType != SCROLLType::Normal && bmFlowRevision_ != index.Revision()) { RefreshBpmSpawn(notes); }
	}
	bmFlowRevision_ = index.Revision();
	// 前のフレームから描画の時刻までに過ぎたノーツを、旧実装と同じく配列の順に処理する
	// (逆走式ダミーはノーツや BPMCHANGE が 0.2ms 未満の間隔で並ぶことがあり、旧実装はそれらを配列の順に処理していた。
	//  時刻の順に変えると BpmSpawnFlag が変わってしまうので、順序は旧実装に合わせる)
	const NoteIndex::TimeList& all = index.All();
	bmWork_.clear();
	while (bmCursor_ < all.Size() && all.TimeAt(bmCursor_) < drawTime_) {
		bmWork_.push_back(all.NoteAt(bmCursor_++));
	}
	std::sort(bmWork_.begin(), bmWork_.end());
	for (int i : bmWork_) {
		notes[i].BMFlag = true;
		if constexpr (!std::is_same_v<Note, TMGNoteData>) {
			if (cd.ScrollType != SCROLLType::Normal && notes[i].BpmchangeFlag) { UpdateBpmSpawn(notes, i); }
		}
	}
}

void NoteTimeline::RebuildBmTime() {
	ChartData& cd = session_.chart;
	auto& notes = cd.TJANoteDatas;
	if (cd.ScrollType == SCROLLType::Normal || notes.empty()) { return; }

	const std::vector<NoteIndex::FlowRun>& flow = session_.index.Flow();
	const bool jiro = cd.JiroScrollRounding();
	if (jiro && jiroRevision_ != session_.index.Revision()) {
		jiroRevision_ = session_.index.Revision();
		BuildJiroSegments();
	}
	const bool bmScroll = cd.ScrollType == SCROLLType::BMScroll; // (BMSCROLL はスクロールを使わない)
	const auto firstStop = jiro ? std::lower_bound(jiroStopsByTime_.begin(), jiroStopsByTime_.end(), drawTime_,
		[](const auto& stop, double time) { return stop.start < time; }) : jiroStopsByTime_.end();
	const size_t firstStopIndex = firstStop - jiroStopsByTime_.begin();
	const int currentTempo = jiro && !jiroTempoNotes_.empty() ? JiroTempoAt(drawTime_) : 0;

	if (cd.Environment == GameEnvironment::TJAPlayer) {
		// TJAPlayer3: 判定枠を過ぎたノーツも今の BPM で流れる。今の流れで最後に過ぎたノーツを基準に、前後とも今の BPM でつなぐ
		int anchor = 0;
		for (int i = (int)notes.size() - 1; i > 0; --i) {
			if (notes[i].BMFlag && (flow.size() == 1 || cd.OnPlayableBranch(notes[i]))) { anchor = i; break; }
		}
		auto interval = [&](const TJANoteData& n) { return (n.RelaTime + n.DelayTime) / (cd.NowBPM / n.BPM); };
		// 流れのひと続き run の始めのノーツと、その前のノーツの間
		auto entry = [&](const NoteIndex::FlowRun& run) { return run.gap / (cd.NowBPM / notes[flow[run.before].last].BPM); };
		size_t anchorRun = 0;
		while (flow[anchorRun].last < anchor) { ++anchorRun; }
		pathRuns_.assign(flow.size(), 0);
		notes[anchor].BMTime = notes[anchor].AbsTime;
		size_t back = anchorRun;
		for (int i = anchor;;) { // 流れをさかのぼる
			pathRuns_[back] = 1;
			for (; i > flow[back].first; --i) { notes[i - 1].BMTime = notes[i].BMTime - interval(notes[i - 1]); }
			if (flow[back].before < 0) { break; }
			const int from = flow[flow[back].before].last;
			notes[from].BMTime = notes[i].BMTime - entry(flow[back]);
			back = (size_t)flow[back].before;
			i = from;
		}
		for (size_t r = 0; r < flow.size(); ++r) { // 残り (基準の後と、ほかの段) を、前から
			if (pathRuns_[r] && r != anchorRun) { continue; }
			const NoteIndex::FlowRun& run = flow[r];
			for (int i = r == anchorRun ? anchor + 1 : run.first; i <= run.last; ++i) {
				notes[i].BMTime = i == run.first ? notes[flow[run.before].last].BMTime + entry(run) : notes[i - 1].BMTime + interval(notes[i - 1]);
			}
		}
		return;
	}

	for (size_t r = 0; r < flow.size(); ++r) {
		const NoteIndex::FlowRun& run = flow[r];
		double time = 0;
		int chainBreaks = 0; // 足し始めたノーツまでの区切り
		if (run.before >= 0) { // 流れの中で 1 つ前のノーツの続きから
			const TJANoteData& from = notes[flow[run.before].last];
			time = run.direct
				? from.BMTime + (from.RelaTime / (cd.NowBPM / from.BPM) + from.DelayTime / (cd.NowBPM / from.BPM))
				: from.BMTime + run.gap / (cd.NowBPM / from.BPM);
			if (jiro) { chainBreaks = jiroRuns_[run.before].chainBreak; }
		}
		for (int i = run.first; i <= run.last; ++i) {
			TJANoteData& item = notes[i];
			if (item.BMFlag || i == 0) {
				time = item.AbsTime;
				item.BMTime = item.AbsTime;
				if (jiro) { chainBreaks = JiroBreakAt(r, item); }
			}
			else {
				if (i != run.first) {
					const TJANoteData& prev = notes[i - 1];
					time += prev.RelaTime / (cd.NowBPM / prev.BPM) + prev.DelayTime / (cd.NowBPM / prev.BPM);
				}
				item.BMTime = time;
			}

			item.JiroOffsetX = 0;
			item.JiroOffsetY = 0;
			if (!jiro || (!item.JiroTimedPosition && item.AbsTime < drawTime_)) { continue; }
			// 描画時刻からノーツまでにある正の #DELAY を、区間丸めとは独立に引く。
			const size_t lastStopIndex = std::upper_bound(firstStop, jiroStopsByTime_.end(), item.AbsTime,
				[](double time, const auto& stop) { return time < stop.start; }) - jiroStopsByTime_.begin();
			if (item.JiroTimedPosition) {
				const int targetTempo = JiroTempoAt(item.AbsTime);
				auto offset = [&](double scroll) {
					return JiroTimedTravel(scroll, item.AbsTime, currentTempo, targetTempo) +
						JiroOffset(scroll, 0, 0, firstStopIndex, lastStopIndex);
				};
				item.JiroOffsetX = offset(bmScroll ? 1 : item.Scroll);
				if (!bmScroll) { item.JiroOffsetY = offset(item.Scrolli); }
				continue;
			}
			const int itemBreak = JiroBreakAt(r, item);
			const int fromBreak = item.BpmSpawnFlag ? itemBreak : chainBreaks;
			item.JiroOffsetX = JiroOffset(bmScroll ? 1 : item.Scroll, fromBreak, itemBreak, firstStopIndex, lastStopIndex);
			if (!bmScroll) {
				item.JiroOffsetY = JiroOffset(item.Scrolli, fromBreak, itemBreak, firstStopIndex, lastStopIndex);
			}
		}
		if (jiro) { jiroRuns_[r].chainBreak = chainBreaks; }
	}
}

// 太鼓さん次郎の環境: 分岐の後のノーツの #SCROLL を、今の段のものにする (JiroLaneScroll)
void NoteTimeline::ApplyJiroLaneScroll() {
	ChartData& cd = session_.chart;
	if (cd.JiroLaneScrolls.empty() || laneScrollRevision_ == session_.index.Revision()) { return; }
	laneScrollRevision_ = session_.index.Revision();
	const size_t lane = JiroLaneScroll::LaneOf(cd.NowBranchFlag);
	for (TJANoteData& note : cd.TJANoteDatas) {
		if (note.JiroLaneScroll < 0) { continue; }
		const JiroLaneScroll& scroll = cd.JiroLaneScrolls[(size_t)note.JiroLaneScroll];
		note.Scroll = scroll.x[lane];
		note.Scrolli = scroll.y[lane];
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
				if (hasTimedPositions && (flow.size() == 1 || cd.OnPlayableBranch(note))) {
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

void NoteTimeline::UpdateBpmSpawn(std::vector<TJANoteData>& notes, int i) {
	notes[i].BpmchangeFlag = false;
	if (notes[i].BPM * notes[i].Beat < 0) { return; }
	const auto& lanes = session_.index.Lanes();
	if (lanes.size() > 1) { passedBpmChanges_.push_back(i); }
	for (const NoteIndex::FlowLane& lane : lanes) { ShowReturningNotes(notes, lane, i); }
}

// 段の流れ lane で、変化点 i の次の (まだ通過していない) 変化点を探し、そこから後ろのノーツの BpmSpawnFlag を決める (i がその段に無ければ何もしない)
void NoteTimeline::ShowReturningNotes(std::vector<TJANoteData>& notes, const NoteIndex::FlowLane& lane, int i) {
	const auto& flow = session_.index.Flow();
	bool found = false;
	int next = -1;
	bool reverse = false;
	for (int r : lane.runs) {
		const NoteIndex::FlowRun& run = flow[r];
		if (run.last < i) { continue; }
		if (!found) {
			if (run.first > i) { return; }
			found = true;
		}
		for (int k = (std::max)(run.first, i + 1); k <= run.last; ++k) {
			if (next < 0) {
				if (!notes[k].BpmchangeFlag) { continue; }
				next = k;
				reverse = notes[k].BPM * notes[k].Beat < 0;
			}
			// 逆走区間: その変化点より手前に戻ってくるノーツを先に出す (分岐の外のノーツは、今の流れで決める)
			if (lane.current || notes[k].BranchBlock >= 0) { notes[k].BpmSpawnFlag = reverse && notes[k].AbsTime < notes[next].AbsTime; }
		}
	}
}

void NoteTimeline::RefreshBpmSpawn(std::vector<TJANoteData>& notes) {
	const ChartData& cd = session_.chart;
	const auto& lanes = session_.index.Lanes();
	if (lanes.empty()) { return; }
	for (size_t k = passedBpmChanges_.size(); k-- > 0;) {
		const int i = passedBpmChanges_[k];
		if (!cd.BlockFlows(notes[i].BranchBlock)) { continue; }
		ShowReturningNotes(notes, lanes.back(), i);
		return;
	}
}

// 通過した (叩ける分岐の) ノーツの BPM・歌詞・LEVELHOLD・ゴーゴー
//   - BPM・歌詞・HiSpeed は旧実装でも「通過したノーツを配列の順に代入」していたので、配列でいちばん後ろの通過済みノーツの値になる
//     (通過したノーツが無ければ前の値のまま)。時刻順の一覧の先頭から「時刻を過ぎた数」までの最大のノーツ番号で求める
//     #LAYERSTART で重ねた譜面では、BPM・HiSpeed は元の流れのもの (重ねたノーツは数えない)、歌詞は最後に過ぎた #LYRIC のもの
//   - LEVELHOLD・ゴーゴーは付いているノーツだけを配列の順に見る (ゴーゴーは 1 回きり)
template<class Note>
void NoteTimeline::ApplyPassedEvents(std::vector<Note>& notes) {
	ChartData& cd = session_.chart;
	const NoteIndex& index = session_.index;

	// BPM・歌詞・HiSpeed は位置と表示にだけ効くので描画の時刻で決める (UpdateTja/UpdateTmg を参照)
	const auto passedIn = [&](const NoteIndex::TimeList& list) { return cd.ChartCreateMode ? list.CountAtOrBefore(drawTime_) : list.CountBefore(drawTime_); };
	int last = -1;
	for (int l = 0; l < index.OnBranchListCount(); ++l) {
		const NoteIndex::TimeList& list = index.OnBranchList(l);
		last = (std::max)(last, list.LastNoteIn(passedIn(list)));
	}
	if (last >= 0) {
		const Note& item = notes[last];
		cd.NowBPM = item.BPM;
		cd.NowLyricIndex = item.LyricIndex;
		if constexpr (std::is_same_v<Note, TMGNoteData>) { cd.NowHiSpeed = item.HiSpeed; }
	}
	if constexpr (std::is_same_v<Note, TJANoteData>) {
		// (太鼓さん大次郎の再現のゴーゴーは、命令を書いた時刻ではなく、過ぎた音符・小節線で決まる: DaijiroEnvironment の「ゴーゴー」)
		if (cd.Daijiro()) {
			// (停止中と、そこから再生し始めた最初のコマでは、ちょうどの時刻に切り替わるものも過ぎたことにする。丸めの差しか無いものも同じ)
			if (cd.ChartCreateMode) { stoppedAt_ = cd.NowTime; }
			else if (cd.NowTime != stoppedAt_) { stoppedAt_ = std::numeric_limits<double>::quiet_NaN(); } // (動き出したら忘れる)
			const bool stopped = cd.NowTime == stoppedAt_;
			const NoteIndex::TimeList& switches = index.GogoNotes();
			const size_t passed = stopped ? switches.CountAtOrBefore(cd.NowTime + DaijiroEnvironment::SameTime) : switches.CountBefore(cd.NowTime);
			const bool gogo = passed > 0 && notes[switches.NoteAt(passed - 1)].DaijiroGogo;
			if (gogo && !cd.GOGOFlag) { session_.anim[Anim::GOGOTime] = cd.NowTime; }
			cd.GOGOFlag = gogo;
		}
	}
	if (index.Layered()) {
		cd.NowLyricIndex = initialLyric_;
		for (size_t k = passedIn(index.LyricNotes()); k-- > 0;) {
			const Note& item = notes[index.LyricNotes().NoteAt(k)];
			if (!OnBranch(item)) { continue; }
			cd.NowLyricIndex = item.LyricIndex;
			break;
		}
	}

	const bool daijiro = cd.Daijiro();
	for (int i : index.EventNotes()) {
		Note& item = notes[i];
		if (!(Passed(item) && OnBranch(item))) { continue; }
		// (太鼓さん大次郎の再現では、今の段の中のものだけ。演奏中は DaijiroBranches が、分岐を決めるのと時刻の順にそろえて見る)
		if (item.LevelHold && (!daijiro || (cd.ChartCreateMode && cd.OnOwnLane(item)))) {
			cd.LevelHold = true;
		}
		if (item.GOGOFlag == GOGOTime::GOGOStart) {
			item.GOGOFlag = GOGOTime::Null;
			session_.anim[Anim::GOGOTime] = cd.NowTime;
			cd.GOGOFlag = true;
		}
		if (item.GOGOFlag == GOGOTime::GOGOEnd) {
			item.GOGOFlag = GOGOTime::Null;
			cd.GOGOFlag = false;
		}
	}
}

// NOTESPAWN (ノーツ index の which 番目): 「時刻 - 秒数」が now より前なら、このノーツから次の同じ種類の NOTESPAWN の手前までを表示する / 消す
void NoteTimeline::ApplyNoteSpawn(int index, int which, double now) {
	ChartData& cd = session_.chart;
	auto& notes = cd.TMGNoteDatas;
	auto& spawn = cd.NoteSpawnsOf(notes[index])[(size_t)which];
	const NoteSpawnType type = spawn.Type;
	if ((type != NoteSpawnType::Spawn && type != NoteSpawnType::Vanish) || !(notes[index].AbsTime - spawn.Sec < now)) { return; }
	const NoteSpawnType done = type == NoteSpawnType::Spawn ? NoteSpawnType::Dispose_Spawn : NoteSpawnType::Dispose_Vanish;

	// k 番目のノーツが types のいずれかの NOTESPAWN を持っているか
	auto hasSpawnOf = [&notes, &cd](int k, std::initializer_list<NoteSpawnType> types) {
		for (const auto& spawn : cd.NoteSpawnsOf(notes[k])) {
			for (auto t : types) {
				if (spawn.Type == t) { return true; }
			}
		}
		return false;
	};

	for (int k = index, size = (int)notes.size(); k < size; ++k) {
		if (k != index && hasSpawnOf(k, { type, done, NoteSpawnType::Init })) { break; }
		notes[k].DisplayFlag = type == NoteSpawnType::Spawn;
	}
	spawn.Type = done;
}

// GRADATION: 開始ノーツから次の GRADATION 開始/終了ノーツまでの各パラメータを補間する
//
// 値が n 個 ("a~b~c" なら 3 個) のパラメータは n-1 区間に分かれ、区間 phase の値 → 区間 phase+1 の値へ変化する。
// phase は必ず 0..n-2 に収める (旧実装は区間の境目ちょうどや時間 0・NaN のときに n-1 以上になり、範囲外を読んでいた)。
// 始まる前 (譜面制作モードで時刻を戻したとき) は、読み込んだときの値 (最初の値 (区間 0 の始点)。範囲の間に別の値を書いたノーツは、その値) に戻す。
void NoteTimeline::EnsureGradationState() {
	const NoteIndex& index = session_.index;
	if (gradationRevision_ == index.BuildRevision()) { return; }
	gradationRevision_ = index.BuildRevision();
	const ChartData& cd = session_.chart;
	const auto& notes = cd.TMGNoteDatas;
	const std::vector<int>& starts = index.GradationNotes(); // (#GRADATION(Start) のノーツだけ)

	gradationSlots_.assign(starts.size(), GradationSlot());
	size_t values = 0;
	for (size_t k = 0; k < starts.size(); ++k) {
		const GradationData& g = *cd.GradationOf(notes[starts[k]]);
		GradationSlot& slot = gradationSlots_[k];
		slot.start = notes[starts[k]].AbsTime - g.OffsetSec;
		slot.firstValue = (int)values;
		slot.frame = gradationFrame_; // (まだ計算しない: 次の UpdateGradations から)
		values += g.Tracks.size();
	}
	gradationValues_.assign(values, 0);
	noteStamp_.assign(notes.size(), 0); // 版 0 どうしは「反映済み」(まだ何も計算していない)

	gradationWritten_.clear();
	for (int i = 0; i < (int)notes.size(); ++i) {
		const int slot = index.GradationSlotOf(i);
		if (slot < 0) { continue; }
		for (const GradationTrack& track : cd.GradationOf(notes[starts[(size_t)slot]])->Tracks) {
			const double written = notes[i].*TMGNoteData::GradationTarget(track.param);
			if (track.Moves() && written != track.Output(track.values.front())) { gradationWritten_.push_back({ i, track.param, written }); }
		}
	}
	gradationTime_ = -std::numeric_limits<double>::infinity();
	gradationBranchRevision_ = -1;
}

void NoteTimeline::UpdateGradations(const std::vector<TMGNoteData>& notes) {
	EnsureGradationState();
	const ChartData& cd = session_.chart;
	const double now = cd.NowTime;
	const bool stopped = cd.ChartCreateMode && gradationEditing_;
	const bool branchChanged = cd.BranchRevision != gradationBranchRevision_ || cd.NowBranchFlag != gradationBranch_;
	if (branchChanged || now < gradationTime_) {
		const double before = (std::min)(gradationTime_, now);
		const std::vector<int>& starts = session_.index.GradationNotes();
		for (size_t k = 0; k < gradationSlots_.size(); ++k) {
			GradationSlot& slot = gradationSlots_[k];
			// (停止中に段を選び直したら、始めからその段だったときの形にする)
			slot.reached = !(branchChanged && stopped) && (slot.reached || slot.playable) && slot.start < before;
			slot.playable = cd.OnPlayableBranch(notes[starts[k]]);
			slot.done = false;
		}
	}
	++gradationFrame_;
	gradationTime_ = now;
	gradationEditing_ = cd.ChartCreateMode;
	gradationBranchRevision_ = cd.BranchRevision;
	gradationBranch_ = cd.NowBranchFlag;
}

void NoteTimeline::Materialize(int note) {
	EnsureGradationState();
	const NoteIndex& index = session_.index;
	const int slotIndex = index.GradationSlotOf(note);
	if (slotIndex < 0) { return; }
	GradationSlot& slot = gradationSlots_[(size_t)slotIndex];
	if (slot.frame != gradationFrame_) {
		slot.frame = gradationFrame_;
		ComputeGradation(slotIndex);
	}
	if (noteStamp_[note] == slot.stamp) { return; }
	noteStamp_[note] = slot.stamp;
	auto& notes = session_.chart.TMGNoteDatas;
	const GradationData& g = *session_.chart.GradationOf(notes[index.GradationNotes()[(size_t)slotIndex]]);
	TMGNoteData& target = notes[note];
	for (size_t k = 0; k < g.Tracks.size(); ++k) {
		if (!g.Tracks[k].Moves()) { continue; }
		target.*TMGNoteData::GradationTarget(g.Tracks[k].param) = gradationValues_[(size_t)slot.firstValue + k];
	}
	if (slot.waiting) {
		auto written = std::lower_bound(gradationWritten_.begin(), gradationWritten_.end(), note, [](const WrittenValue& value, int i) { return value.note < i; });
		for (; written != gradationWritten_.end() && written->note == note; ++written) { target.*TMGNoteData::GradationTarget(written->param) = written->value; }
	}
}

// 範囲 slotIndex の今の値を計算する (ノーツに書くのは Materialize)
void NoteTimeline::ComputeGradation(int slotIndex) {
	GradationSlot& slot = gradationSlots_[(size_t)slotIndex];
	const ChartData& cd = session_.chart;
	const GradationData& g = *cd.GradationOf(cd.TMGNoteDatas[session_.index.GradationNotes()[(size_t)slotIndex]]);
	const double elapsed = gradationTime_ - slot.start; // 変化を始めてからの時間
	const bool started = (slot.playable || slot.reached) && elapsed > 0;
	if (started ? slot.done : slot.waiting) { return; } // (前に計算したときのまま)
	const bool finished = started && !(elapsed < g.MotionTime); // MotionTime が 0 や NaN でも終わったことにする
	slot.waiting = !started;
	slot.done = finished;

	for (size_t k = 0; k < g.Tracks.size(); ++k) {
		const GradationTrack& track = g.Tracks[k];
		const int segments = (int)track.values.size() - 1;
		if (segments < 1) { continue; }
		const double progress = elapsed / g.SegmentSec(track); // 何区間目か (小数部が区間内の進み)
		int phase = 0;   // 今の区間
		double rate = 0; // 区間の中の進み (動き方を掛けたもの)
		if (!started) {
			phase = 0;
			rate = 0;
		}
		else if (finished || !(progress < segments)) { // NaN もここ
			phase = segments - 1;
			rate = 1;
		}
		else if (g.KeyTimes.size() == (size_t)segments + 1) {
			// キーの時刻が決めてある (#GRADATION(Set, …) の 6 つ目)
			double local = 0;
			phase = GradationData::KeySegment(g.KeyTimes, elapsed / g.MotionTime, local);
			rate = g.EaseOf(phase).Rate(local);
		}
		else {
			phase = std::clamp((int)std::floor(progress), 0, segments - 1);
			rate = g.EaseOf(phase).Rate(progress - phase);
		}
		const double from = track.values[(size_t)phase];
		const double to = track.values[(size_t)phase + 1];
		gradationValues_[(size_t)slot.firstValue + k] = track.Output(from + (to - from) * rate);
	}
	++slot.stamp;
}

} // namespace tmg
