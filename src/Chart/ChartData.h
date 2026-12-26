#pragma once
#include "Platform.h"
#include "Chart/ChartSource.h"
#include "Chart/ChartTypes.h"
#include "Chart/DaijiroEnvironment.h"
#include "Chart/DaijiroScoring.h"
#include "Chart/GameEnvironment.h"
#include "Core/Clock.h"
#include "Core/SoundData.h"
#include "Util/FileIo.h"
#include <span>

namespace tmg {

// ChartData の中身。いつまで生きるかで 4 つに分けてある (メンバ名は旧ソース (グローバル CD) と同じ)。
// 新しいメンバは、合うものに足す: 譜面を差し替えるとき (ChartData::SwapParsed) に、入れ替わるか残るかがそれで決まる

// 譜面を読んで決まるもの (差し替えると入れ替わる)
class ChartContent {
public:
	std::optional<ChartFormat> Format; // 読み込んだ (読み込んでいる) 譜面の形式。まだ無ければ空
	bool IsTja() const { return Format == ChartFormat::Tja; }
	bool IsTmg() const { return Format == ChartFormat::Tmg; }
	SCROLLType ScrollType = SCROLLType::Normal;

	// 読み込めたが知らせたいこと (0.6.6α と数式の結果が違うなど。TmgChartParser::Evaluate)。多すぎる分は数だけ数える
	static inline constexpr size_t MaxLoadWarnings = 20;
	std::vector<std::string> LoadWarnings;
	size_t LoadWarningCount = 0;

	std::string Title;
	bool TitleDispFlag = true;

	std::string SubTitle;
	bool SubTitleDispFlag = true;

	double BlankTime = 0;
	double SoulGainRate = 1;       // 魂ゲージの増え方の倍率 (TOTAL: の百分率 / 100。減り方には掛けない)

	// ---- ソフトの再現 (.tja) ----
	// .tja を読んだときの EnvironmentMode (演奏中の環境ごとの動きはこれで分ける。.tmg は None)
	GameEnvironment Environment = GameEnvironment::None;
	// EnvironmentMode = Taikodaijiro (決まりは DaijiroEnvironment)
	std::vector<DaijiroElement> DaijiroElements; // 描くもの (重なりの組ごとにまとめて、組の中は書かれた順)
	std::vector<int> DaijiroGroups;              // 組ごとの、DaijiroElements の始まり (最後に、全体の数)
	std::vector<DaijiroRange> DaijiroRanges;     // 同じ分岐記号 (か、分岐の外) の要素が続くところ (書かれた順。TJANoteData::DaijiroRange)
	bool DaijiroNoScroll = false;                // #SCROLL を 1 つも書いていないか (途中出現が起きる)
	DaijiroScoring DaijiroScore;                 // 点数
	// 太鼓さん大次郎の再現で演奏しているか (.tja だけ)
	bool Daijiro() const { return Environment == GameEnvironment::Taikodaijiro && IsTja(); }
	// EnvironmentMode = Taikojiro で読んだ .tja: BMSCROLL/HBSCROLL の位置を、太鼓さん次郎と同じく区間ごとに px で切り捨てる (JiroEnvironment)
	bool JiroScrollRounding() const { return Environment == GameEnvironment::Taikojiro && IsTja(); }
	std::vector<JiroScrollStop> JiroScrollStops; // 譜面に書かれた順
	std::vector<JiroLaneScroll> JiroLaneScrolls; // 分岐の後の、段ごとの #SCROLL (TJANoteData::JiroLaneScroll)

	// ---- 譜面本体 ----
	std::vector<TJANoteData> TJANoteDatas;
	std::vector<TMGNoteData> TMGNoteDatas;
	// .tmg の #GRADATION・#NOTESPAWN (命令のあった音符だけが持つので、音符の中に置かずにここに並べる。音符は添字を持つ。TmgChartParser::CommitNote)
	std::vector<GradationData> Gradations;
	std::vector<NoteSpawnData> NoteSpawns;
	// .tmg の #CHANGESEVOL・#FORCEEND (命令の後の音符の添字。譜面の順。#LAYERSTART で重ねた譜面の #CHANGESEVOL は時刻の順。
	// 音符の中には持たない: 音符は何十万個にもなるので、音符を大きくしない)
	std::vector<SeVolumeChangeData> SeVolumeChanges;
	std::vector<int> ForceEndNotes;
	// .tmg の、BPM が少しずつ変わる区間・判定枠の動く区間 (音符の順) と、作ってある曲線 (#CURVE)
	std::vector<TempoRegion> TempoRegions;
	std::vector<JposRegion> JposRegions;
	std::vector<JposScrollSource> JposScrolls; // 読んだ #JPOSSCROLL (読んだ順。#LOOP の中のものは、回るたび)
	std::vector<std::shared_ptr<const BezierCurve>> Curves;

	std::vector<BarlineData> BarlineDatas;
	// 読んだファイル (0 は譜面のファイル。#INCLUDE で取り込んだもの。.tja は空) と、取り込んだ所 (BarlineData::Include の番号。0 は譜面のファイル)
	std::vector<std::string> SourceFiles;
	std::vector<IncludeSite> Includes;

	std::vector<BranchData> BranchDatas;
	std::vector<BranchBlock> BranchBlocks; // 書かれた #N/#E/#M (ノーツは添字 BranchBlock を持つ)

	// 歌詞の一覧。ノーツは添字 (LyricIndex) だけを持つ。0 番は「歌詞なし」
	std::vector<std::string> Lyrics{ std::string() };
};

// 曲と、読み込んだファイル (差し替えても残る)
class ChartSong {
public:
	SoundData Song;
	std::string SongPath;          // 曲のファイル (録画の音声に使う。曲なしなら空)
	std::optional<FileIo::Stamp> SongStamp; // 読んだときの SongPath の大きさと更新時刻 (読み直すとき、変わっていなければ Song をそのまま使う)
	int SongVolume255 = 255;       // 曲の音量 (0..255。Sound::SetVolume255 に渡した値)
	// 曲の効果音の音量 (百分率。ヘッダーの SEVOL:。無い・設定 ChartHeaderSound を切ったときは 100。ChartSetup::FinishSong が決める)
	double HeaderSeVolume = 100;
	// 実際の再生速度 (曲の周波数を整数に丸めて変えるので、設定の SongPlaySpeed から少しずれる。ChartSetup::FinishSong)。
	// 演奏の時計・曲の同期・録画はこちらを使う (設定の値は書き換えない)
	double PlaySpeed = 1;

	std::string SourcePath;        // 譜面ファイル
	bool SourceFromDrag = false;   // ドロップ (起動時の引数) で読んだか
	int SourceCourse = 3;          // 選んだコース (無ければ ChartLoader::SelectCourse が選び直す)
	unsigned int ParseSeed = 0;    // 解析に使った乱数の種 (同じ種で読み直すと同じ譜面になる)
};

// 今見ている所: 停止中か・表示している小節・時計・今の段 (差し替えても残る)
class ChartView {
public:
	bool ChartCreateMode = false; // 譜面制作モードで「停止中(小節送り)」のとき true
	int BarlineIndex = 0;
	ChartClock NowClock;   // 演奏の時計 (演奏を始めた時点から。旧 GetNowTime)
	double NowTime = 0;    // 曲頭からの現在時刻 (秒)
	BranchType NowBranchFlag = BranchType::Null;
};

// 演奏で変わるもの (差し替えると入れ替わる)。描く時刻で決まるもの (音符の位置・SUDDEN など) は NoteTimeline が持つ
class ChartProgress {
public:
	// ---- ゴーゴータイム ----
	bool GOGOFlag = false;

	// ---- 音符・分岐ごとの状態 (ChartData::ResetStates が、読み終えた譜面に合わせて作る) ----
	std::vector<NoteState> NoteStates;                 // 音符ごと (TJANoteDatas・TMGNoteDatas と同じ番号)
	std::vector<BranchState> BranchStates;             // #BRANCHSTART ごと (BranchDatas と同じ番号)
	std::vector<DaijiroRangeState> DaijiroRangeStates; // 太鼓さん大次郎の再現の、範囲ごと (DaijiroRanges と同じ番号)

	// ---- 譜面分岐 ----
	int BranchRevision = 0; // 分岐が決まる (NoteState::branch が変わる) たびに増える (NoteIndex が分岐ごとの一覧を作り直す)
	ABranchType NowBranchAnimation = ABranchType::Null;
	int DaijiroAnimationGroup = -1; // 太鼓さん大次郎の再現: 今の段の切り替えのアニメーションを始めた #BRANCHSTART の添字 (BranchGroupOf)
	DaijiroLaneState DaijiroLane;   // 〃 段の切り替えの、演奏中の状態
	bool LevelHold = false;
	long BranchScore = 0;
	long BranchGood = 0;
	long BranchOk = 0;
	long BranchBad = 0;
	long BranchRoll = 0;
	double BranchRate = 0;

	// ---- 成績 ----
	long Score = 0;
	long Good = 0;
	long Ok = 0;
	long Bad = 0;
	long Combo = 0;
	long Roll = 0;
	double Rate = 0;

	int AddScore = 0;

	long SoulMaxProgress = 0; // (音符の数から決まる: ChartSetup)
	long SoulProgress = 0;

	// 判定した音符の数 (全体・分岐の条件に使う分)
	long HitNote() const { return Good + Ok + Bad; }
	long BranchHitNote() const { return BranchGood + BranchOk + BranchBad; }

	// ---- 進行状態 ----
	int NowActiveRollNum = 0;
	int NowActiveBalloonNum = 0;

	double NowBPM = 0;

	double NowHiSpeed = 0;

	int NowLyricIndex = 0; // 今の歌詞 (Lyrics の添字)

	double Note_addx = 0; // JPOSSCROLL による判定枠の移動量
	double Note_addy = 0;
};

// 演奏中の譜面と演奏状態 (旧グローバル CD)
class ChartData : public ChartContent, public ChartSong, public ChartView, public ChartProgress {
public:
	// 良 1 回で増える量 (可はこの半分)
	static constexpr int SoulAddProgress = 135;
	int SoulGain() const { return (int)std::llround(SoulAddProgress * SoulGainRate); }

	// ノーツが書かれている #BRANCHSTART (BranchDatas の添字。分岐の外なら -1)
	template<class Note>
	int BranchGroupOf(const Note& note) const { return note.BranchBlock < 0 ? -1 : BranchBlocks[(size_t)note.BranchBlock].group; }
	// 段の中に書かれたノーツで、その段が今の段か
	template<class Note>
	bool OnOwnLane(const Note& note) const { return note.IsBranch != BranchType::Null && note.IsBranch == NowBranchFlag; }
	// index 番目の連打・風船・くす玉の終点 (.tja。無ければ nullptr)
	const TJANoteData* RollEndOf(int index) const {
		const size_t end = TJANoteDatas[(size_t)index].RollEndIndex;
		return (int)end > index && end < TJANoteDatas.size() ? &TJANoteDatas[end] : nullptr;
	}
	// index 番目の連打・風船を今叩き始められる段か (OnPlayableBranch に加えて、太鼓さん大次郎の再現では、今の段が自分の段か、分岐の外。
	// 始まった連打・風船は、段が変わっても続く: NoteProgress::AdvanceNote)
	bool CanRoll(int index) const {
		if (!OnPlayableBranch(index)) { return false; }
		if (!Daijiro()) { return true; }
		const TJANoteData& note = TJANoteDatas[(size_t)index];
		return note.IsBranch == BranchType::Null || OnOwnLane(note) || StartsWithSwitch(note);
	}
	// 太鼓さん大次郎の再現: 段が変わったのと同じコマに始まる、元の段の連打・風船か (コマとの位置で変わるので、平均の半コマまで)
	bool StartsWithSwitch(const TJANoteData& note) const {
		return note.IsBranch == DaijiroLane.previous && note.AbsTime >= DaijiroLane.switched && note.AbsTime < DaijiroLane.switched + DaijiroEnvironment::FrameLength / 2;
	}
	// group 番目の #BRANCHSTART で流れる分岐 (決めた後はその分岐、決める前は今の分岐)
	BranchType FlowBranchOf(int group) const {
		const BranchType chosen = BranchStates[(size_t)group].chosen;
		return chosen != BranchType::Null ? chosen : NowBranchFlag;
	}
	// block 番目の #N/#E/#M のまとまり (-1 なら分岐の外) が、今の流れに入っているか
	bool BlockFlows(int block) const {
		return block < 0 || BranchBlocks[(size_t)block].branch == FlowBranchOf(BranchBlocks[(size_t)block].group);
	}

	// text を歌詞の一覧に加えて添字を返す (空なら 0。直前と同じならそれを使う)
	int AddLyric(const std::string& text) {
		if (text.empty()) { return 0; }
		if (Lyrics.size() > 1 && Lyrics.back() == text) { return (int)Lyrics.size() - 1; }
		Lyrics.push_back(text);
		return (int)Lyrics.size() - 1;
	}
	const std::string& LyricText(int index) const {
		return index > 0 && index < (int)Lyrics.size() ? Lyrics[index] : Lyrics.front();
	}
	const std::string& NowLyric() const { return LyricText(NowLyricIndex); }

	// 今の段の #SCROLL (x, y)。太鼓さん次郎の再現では、分岐の後の音符の #SCROLL が、今の段で変わることがある (JiroLaneScroll)
	std::pair<double, double> ScrollOf(const TJANoteData& note) const {
		if (note.JiroLaneScroll < 0) { return { note.Scroll, note.Scrolli }; }
		const JiroLaneScroll& scroll = JiroLaneScrolls[(size_t)note.JiroLaneScroll];
		const size_t lane = JiroLaneScroll::LaneOf(NowBranchFlag);
		return { scroll.x[lane], scroll.y[lane] };
	}

	// 音符の #GRADATION (命令の無い音符なら nullptr)
	const GradationData* GradationOf(const TMGNoteData& note) const {
		return note.GradationIndex >= 0 && note.GradationIndex < (int)Gradations.size() ? &Gradations[(size_t)note.GradationIndex] : nullptr;
	}
	// 音符の #GRADATION の種類 (命令の無い音符なら Null)
	GradationType GradationFlagOf(const TMGNoteData& note) const {
		const GradationData* gradation = GradationOf(note);
		return gradation != nullptr ? gradation->Flag : GradationType::Null;
	}
	// 音符の #NOTESPAWN の並び (命令の無い音符なら空)
	std::span<const NoteSpawnData> NoteSpawnsOf(const TMGNoteData& note) const {
		if (note.NoteSpawnCount <= 0 || note.NoteSpawnFirst < 0 || (size_t)note.NoteSpawnFirst + (size_t)note.NoteSpawnCount > NoteSpawns.size()) { return {}; }
		return { NoteSpawns.data() + note.NoteSpawnFirst, (size_t)note.NoteSpawnCount };
	}

	// 音符 note が、BPM が少しずつ変わる区間 (#TEMPOSTART〜#TEMPOEND) の中なら、その区間 (区間の後の最初の音符は入らない。無ければ nullptr)
	const TempoRegion* TempoRegionOf(int note) const {
		const auto after = std::ranges::upper_bound(TempoRegions, note, {}, &TempoRegion::First);
		return after != TempoRegions.begin() && (after - 1)->Contains(note) ? &*(after - 1) : nullptr;
	}

	// 効果音の音量 (百分率): time (秒) までに過ぎた、今の分岐の #CHANGESEVOL のうち、並びでいちばん後ろのもの (無ければ HeaderSeVolume)
	double SeVolumeAt(double time) const {
		double volume = HeaderSeVolume;
		for (const SeVolumeChangeData& change : SeVolumeChanges) {
			if (change.Note < 0 || change.Note >= (int)TMGNoteDatas.size()) { continue; }
			const TMGNoteData& note = TMGNoteDatas[(size_t)change.Note];
			if (note.AbsTime < time && OnPlayableBranch(change.Note)) { volume = change.Volume; }
		}
		return volume;
	}
	// time (秒) までに過ぎた、今の分岐の #FORCEEND (from 秒より後のもの) のうち、いちばん早いものの時刻 (無ければ nullopt)
	std::optional<double> ForceEndTime(double time, double from) const {
		std::optional<double> first;
		for (const int index : ForceEndNotes) {
			if (index < 0 || index >= (int)TMGNoteDatas.size()) { continue; }
			const TMGNoteData& note = TMGNoteDatas[(size_t)index];
			if (note.AbsTime >= from && note.AbsTime < first.value_or(time) && OnPlayableBranch(index)) { first = note.AbsTime; }
		}
		return first;
	}

	// 分岐の切り替えの動きの進み具合 (切り替わってから since 秒。動き出す前は負、終わると 1 を越える)
	double BranchMotionProgress(double since) const {
		return Daijiro() ? (since - DaijiroEnvironment::BranchAnimationDelay) / DaijiroEnvironment::BranchAnimationDuration : since / 0.1;
	}

	// 今の BPM と HiSpeed を初めのものにする: 最初の音符を過ぎるまで (時刻 0 ちょうどのコマなど) は、その音符のもの (0 だと、#BMSCROLL・#HBSCROLL の音符の位置が決まらない)
	void SetFirstTempo() {
		ForEachNoteList([&](const auto& notes) {
			if (notes.empty()) { return; }
			NowBPM = notes.front().BPM;
			if constexpr (requires { notes.front().HiSpeed; }) { NowHiSpeed = notes.front().HiSpeed; }
		});
	}
	// 音符・分岐ごとの状態を、演奏する前のものにする (解析の終わりに、パーサーが呼ぶ)
	void ResetStates() {
		NoteStates.clear();
		ForEachNoteList([&](const auto& notes) {
			NoteStates.reserve(notes.size());
			for (const auto& note : notes) {
				NoteState& state = NoteStates.emplace_back();
				state.balloonLeft = note.BalloonCount;
				state.branch = note.IsBranch;
			}
		});
		BranchStates.assign(BranchDatas.size(), BranchState());
		DaijiroRangeStates.assign(DaijiroRanges.size(), DaijiroRangeState());
	}

	// 初期状態に戻す。ノーツなどの配列は中身だけ捨てて確保済みの領域を残す
	// (譜面を読み込むたびに大きな配列を解放・確保し直すと、メモリが断片化するため)
	void Reset() {
		auto tja = std::move(TJANoteDatas);
		auto tmg = std::move(TMGNoteDatas);
		auto bars = std::move(BarlineDatas);
		auto branches = std::move(BranchDatas);
		auto lyrics = std::move(Lyrics);
		auto states = std::move(NoteStates);
		*this = ChartData();
		tja.clear();
		tmg.clear();
		states.clear();
		bars.clear();
		branches.clear();
		lyrics.clear();
		lyrics.emplace_back();
		TJANoteDatas = std::move(tja);
		TMGNoteDatas = std::move(tmg);
		BarlineDatas = std::move(bars);
		BranchDatas = std::move(branches);
		Lyrics = std::move(lyrics);
		NoteStates = std::move(states);
	}

	// 譜面の中身 (ChartContent) と、演奏で変わるもの (ChartProgress) を other と入れ替える。
	// 曲と読み込んだファイル (ChartSong)・時計と表示している小節と今の分岐 (ChartView) はそのまま (譜面エディターが、譜面制作モードの停止中に差し替える)
	void SwapParsed(ChartData& other) {
		std::swap(static_cast<ChartContent&>(*this), static_cast<ChartContent&>(other));
		std::swap(static_cast<ChartProgress&>(*this), static_cast<ChartProgress&>(other));
	}

	// 読み込んだ譜面の種類ごとに、そのノーツの配列で f を呼ぶ (まだ読んでいなければ、何もしない)
	// ノーツ型が要るときは [&]<class Note>(const std::vector<Note>&) { … } のように受ける。
	// (読み終えた音符は書き換えないので、いつも const で渡す。演奏で変わる状態は NoteStates)
	template<class F>
	void ForEachNoteList(F&& f) const {
		if (IsTja()) { f(TJANoteDatas); }
		if (IsTmg()) { f(TMGNoteDatas); }
	}

	// index 番目のノーツを、今の分岐で叩けるか (描くかは Shows)
	bool OnPlayableBranch(int index) const {
		const BranchType branch = NoteStates[(size_t)index].branch;
		return branch == NowBranchFlag || branch == BranchType::Null;
	}

	// index 番目のノーツを描くか。太鼓さん大次郎の再現では、判定できるか (OnPlayableBranch) とは別に、書かれている範囲で決まる
	bool Shows(int index) const {
		const int range = IsTja() ? TJANoteDatas[(size_t)index].DaijiroRange : -1;
		return range >= 0 ? RangeShows(range, NowBranchFlag) : OnPlayableBranch(index);
	}
	// 太鼓さん大次郎の再現: 段 lane のとき、範囲 range (DaijiroRanges の添字) が見えるか
	bool RangeShows(int range, BranchType lane) const {
		const BranchType written = DaijiroRanges[(size_t)range].Branch;
		return DaijiroRangeStates[(size_t)range].kept.value_or(written == BranchType::Null || written == lane);
	}
	// 太鼓さん大次郎の再現: 段の切り替えのアニメーションで、段と一緒に動いている要素か (前から見えていて残るダミーや、分岐の外の要素は動かない)
	bool MovesWithLane(const TJANoteData& element) const {
		return NowBranchAnimation != ABranchType::Null && DaijiroRangeStates[(size_t)element.DaijiroRange].changedBy == DaijiroAnimationGroup;
	}

	// ノーツ型に応じた配列
	template<class Note>
	const std::vector<Note>& Notes() const {
		if constexpr (std::is_same_v<Note, TMGNoteData>) { return TMGNoteDatas; }
		else { return TJANoteDatas; }
	}

	// 音声なしの譜面を終了する時刻。末尾のノーツ・小節線を判定/表示し終える余裕を 2 秒取る。
	// 音声がある場合の終了条件は従来どおり音源の再生完了とする。
	double SilentEndTime() const {
		double last = BlankTime;
		auto advance = [&last](double t) { if (std::isfinite(t)) { last = (std::max)(last, t); } };
		for (const auto& note : TJANoteDatas) { advance(note.AbsTime); }
		for (const auto& note : TMGNoteDatas) { advance(note.AbsTime); }
		for (const auto& bar : BarlineDatas) { advance(bar.AbsTime); }
		return last + 2.0;
	}

	// 曲の前の空白を seconds だけ足したことにする (解析した後の、時刻を持つものを全部ずらす)。
	// 解析の時刻は曲の頭 (BlankTime) からの相対で決まるので、SongBlankTime を増やして読み直したのと同じになる (ChartLoader)。
	void ShiftTimes(double seconds) {
		BlankTime += seconds;
		for (auto& note : TJANoteDatas) { note.AbsTime += seconds; }
		for (auto& note : TMGNoteDatas) { note.AbsTime += seconds; }
		// 先頭の番兵の RelaTime は最初の時刻そのもの (TjaChartParser・TmgChartParser)
		if (!TJANoteDatas.empty()) { TJANoteDatas[0].RelaTime += seconds; }
		if (!TMGNoteDatas.empty()) { TMGNoteDatas[0].RelaTime += seconds; }
		for (auto& bar : BarlineDatas) {
			bar.AbsTime += seconds;
			for (auto& [from, to] : bar.SlotSpans) {
				from += seconds;
				to += seconds;
			}
		}
		for (auto& branch : BranchDatas) {
			branch.AbsTime += seconds;
			branch.StartTime += seconds;
		}
		for (auto& stop : JiroScrollStops) { stop.start += seconds; }
	}

	// 時刻 time (秒) の小節の番号: その時刻までに始まった小節のうち、並びでいちばん後ろのもの (無ければ 0)。
	// #LAYERSTART で重ねた小節は数えない (元の範囲の小節)。負の #DELAY などで小節線の時刻は前後することがあるので、全部を見る
	int BarlineAt(double time) const {
		int found = 0;
		for (int i = 0; i < (int)BarlineDatas.size(); ++i) {
			const BarlineData& bar = BarlineDatas[(size_t)i];
			if (!bar.Overlay() && bar.AbsTime <= time) { found = i; }
		}
		return found;
	}
	// 小節 index の次の小節 (重ねた小節は飛ばす。無ければ -1)
	int NextBarline(int index) const {
		for (int i = index + 1; i < (int)BarlineDatas.size(); ++i) {
			if (!BarlineDatas[(size_t)i].Overlay()) { return i; }
		}
		return -1;
	}
	// カーソルの小節線の時刻 (譜面制作モード)。BarlineIndex が範囲外でも読める (小節線が無ければ 0)
	double CurrentBarlineTime() const {
		if (BarlineDatas.empty()) { return 0; }
		return BarlineDatas[std::clamp(BarlineIndex, 0, (int)BarlineDatas.size() - 1)].AbsTime;
	}
	// 魂ゲージを 0..最大 に収める (ゲーム処理 1 回ごと。SceneDirector と録画の書き出しが呼ぶ)
	void ClampSoul() {
		if (SoulProgress < 0) { SoulProgress = 0; }
		if (SoulProgress > SoulMaxProgress) { SoulProgress = SoulMaxProgress; }
	}

	// BarlineIndex を小節線の範囲に収める
	void ClampBarlineIndex() {
		BarlineIndex = BarlineDatas.empty() ? 0 : std::clamp(BarlineIndex, 0, (int)BarlineDatas.size() - 1);
	}
};

} // namespace tmg
