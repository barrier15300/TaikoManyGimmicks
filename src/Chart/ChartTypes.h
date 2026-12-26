#pragma once
#include "Platform.h"
#include "Chart/KeyMotion.h"
#include "Chart/TempoCurve.h"
#include "Util/MathEx.h"
#include <span>

namespace tmg {

// ノーツの種類 (譜面の数字そのまま)
//   '0' 空白 / '1' ドン / '2' カッ / '3' ドン(大) / '4' カッ(大)
//   '5' 連打 / '6' 連打(大) / '7' 風船 / '8' 連打終端 / '9' くす玉
// メンバ名・列挙子名は旧ソースと同じにしてある (比較しやすくするため)
//
// 音符 (TJANoteData・TMGNoteData)・分岐 (BranchData) が持つのは、譜面に書いてあることだけ。読み終えたら変えない。
// 演奏で変わる状態は別に持つ (どちらも音符と同じ番号の一覧):
//   - 叩いた・残りの打数・今の段で叩けるか など、ゲーム処理が決めるもの: NoteState (ChartProgress::NoteStates)
//   - SUDDEN・NOTESPAWN・BMSCROLL の位置・#GRADATION の今の値 など、描く時刻で決まるもの: NoteTimeline

// 連打 ('5' / '6')・風船 ('7' 風船 / '9' くす玉)・そのどちらか
inline bool IsRollType(char type) { return type == '5' || type == '6'; }
inline bool IsBalloonType(char type) { return type == '7' || type == '9'; }
inline bool IsRollOrBalloonType(char type) { return type == '5' || type == '6' || type == '7' || type == '9'; }

enum class SCROLLType {
	Normal,
	BMScroll,
	HBScroll
};

// (音符ごとに持つ列挙は 1 バイト。音符のデータを小さくするため)
enum class BranchType : std::uint8_t {
	Null,
	Normal,
	Expert,
	Master,
	NotDisplay,
};

// 分岐条件 (#BRANCHSTART p / r / s)
enum class IfBranchType {
	Null,
	Parfect,
	Roll,
	Score,
};

// 分岐切り替えアニメーション (遷移元_遷移先)
enum class ABranchType {
	Null,
	Normal_Expert,
	Normal_Master,
	Expert_Normal,
	Expert_Master,
	Master_Normal,
	Master_Expert,
};

// 分岐の切り替えの動きの (元, 先)
class BranchTransition {
public:
	BranchTransition() = delete;
	static std::optional<std::pair<BranchType, BranchType>> Ends(ABranchType transition) {
		switch (transition) {
		case ABranchType::Normal_Expert: return std::pair{ BranchType::Normal, BranchType::Expert };
		case ABranchType::Normal_Master: return std::pair{ BranchType::Normal, BranchType::Master };
		case ABranchType::Expert_Normal: return std::pair{ BranchType::Expert, BranchType::Normal };
		case ABranchType::Expert_Master: return std::pair{ BranchType::Expert, BranchType::Master };
		case ABranchType::Master_Normal: return std::pair{ BranchType::Master, BranchType::Normal };
		case ABranchType::Master_Expert: return std::pair{ BranchType::Master, BranchType::Expert };
		default: return std::nullopt;
		}
	}
};

enum class GOGOTime : std::uint8_t {
	Null,
	GOGOStart,
	GOGOEnd,
};

enum class NoteSpawnType : std::uint8_t {
	Init,
	Spawn,
	Vanish,
};

enum class GradationType : std::uint8_t {
	Null,
	Set,
	Start,
	End
};

// #GRADATION で変化させられるパラメータ
enum class GradationParamType {
	Scroll,
	Scrolli,
	ScrollRadius,
	ScrollDivValue,
	ScrollTheta,
	JudgeDelaySec,
	JudgeDelayX,
	JudgeDelayY,
	ColorR,
	ColorG,
	ColorB,
	Alpha,
	Size,
	Angle,
	BarlineSizeW,
	BarlineSizeH,
	Count
};

// #NOTESPAWN 1 つ (ChartData::NoteSpawns。命令のあった音符が TMGNoteData::NoteSpawnFirst から NoteSpawnCount 個を持つ)
class NoteSpawnData {
public:
	double Sec = 0;
	NoteSpawnType Type = NoteSpawnType::Init;
};

// .tmg の #CHANGESEVOL 1 つ (ChartData::SeVolumeChanges)
class SeVolumeChangeData {
public:
	int Note = 0;        // 命令の後の音符 (TMGNoteDatas の添字)。この音符の時刻から変わる
	double Volume = 100; // 効果音の音量 (百分率。ヘッダーの SEVOL: と同じ)
};

// #GRADATION で変える値 1 つ (GradationData::Tracks)
class GradationTrack {
public:
	GradationParamType param = GradationParamType::Scroll;
	// 値 (キー) の並び。formula があれば、その入力 (#VARIABLE(Write, v, a~b) の v の値) の並び
	std::vector<double> values;
	// #VARIABLE(Write, v, a~b) の v を使った式 (Math.sin(v) など) の GRADATION: 書く値は、その時点の v で式を計算し直したもの
	// (FormulaScope::GradationOf)。nullptr なら values の値をそのまま書く
	std::shared_ptr<const std::function<double(double)>> formula;
	bool fixed = false; // 設定 ConstantSCROLL でスクロールを固定しているので、演奏では変えない (譜面エディターは values を読む)
	// values の値 (式があれば v の値) から、書く値にする
	double Output(double input) const { return formula ? (*formula)(input) : input; }
	// 演奏中に値が変わるか
	bool Moves() const { return !fixed && values.size() > 1; }
	bool operator==(const GradationTrack&) const = default;
};

// #GRADATION 1 つ (ChartData::Gradations。命令のあった音符が TMGNoteData::GradationIndex で指す。同じ内容なら、同じ 1 つを指す)。
// 音符の中には置かない (ほとんどの音符が持つ譜面もあるが、持たない音符まで大きくしないように)。
// 値は変えるものの分だけ持つ (16 種類のうち、1 つの #GRADATION が変えるのはふつう 1〜3 種類なので、全種類の置き場は持たない。
// 演奏中の今の区間は持たずに、そのつど求める)。値の並びの動き方 (KeyMotion) は、掛ける秒数 MotionTime を全体とする
class GradationData : public KeyMotion {
public:
	GradationType Flag = GradationType::Null;
	double OffsetSec = 0;
	double MotionTime = 0;
	// 変える値ごとの並び (GradationParamType の順。変えない値は持たない)
	std::vector<GradationTrack> Tracks;

	// param を変える並び (変えなければ nullptr)
	const GradationTrack* Find(GradationParamType param) const {
		for (const GradationTrack& track : Tracks) {
			if (track.param == param) { return &track; }
		}
		return nullptr;
	}
	// param の値の並び (変えなければ空)
	std::span<const double> Values(GradationParamType param) const {
		const GradationTrack* track = Find(param);
		return track != nullptr ? std::span<const double>(track->values) : std::span<const double>();
	}
	// param を変える並び (無ければ、GradationParamType の順の場所に空の並びを足す)
	GradationTrack& TrackFor(GradationParamType param) {
		auto it = std::find_if(Tracks.begin(), Tracks.end(), [param](const GradationTrack& track) { return track.param >= param; });
		if (it != Tracks.end() && it->param == param) { return *it; }
		GradationTrack track;
		track.param = param;
		return *Tracks.insert(it, std::move(track));
	}
	bool operator==(const GradationData&) const = default;
};

// #TEMPOSTART〜#TEMPOEND 1 つ (ChartData::TempoRegions): BPM が少しずつ変わる区間。
// 音符の時刻と BPM (その音符の所の BPM) は、読み込みのときに決めてある。これは、#BMSCROLL・#HBSCROLL の流れと、今の BPM を求めるのに使う。
// 道のりは、流れた長さ (秒 × BPM ÷ 240。4/4 の 1 小節を 1 とする)。止まっている間 (#DELAY) も、そこの BPM で流れる
class TempoRegion {
public:
	int First = 0;                 // 区間の始めの音符 (TMGNoteDatas の添字)
	std::vector<double> Travels;   // First から続く音符ごとの、区間の始めからの道のり。最後のものは、区間の後の最初の音符 (Last)
	int Last() const { return First + (int)Travels.size() - 1; }
	class Pause {
	public:
		double position = 0; // 区間の中の位置 (TempoCurve)
		double seconds = 0;  // 時刻を進める秒数 (負なら戻す)
	};
	std::vector<Pause> Pauses;     // 区間の中の #DELAY (書かれた順)
	std::shared_ptr<const TempoCurve> Curve; // (読み終えた譜面では、必ずある)
	bool Flows = true;             // 流れる速さも変わるか (設定 ConstantBPM で速さを固定していれば false)

	bool Contains(int note) const { return note >= First && note < Last(); }
	double TravelOf(int note) const { return Travels[(size_t)(note - First)]; }
	// 区間の始めから elapsed 秒の所の、道のりと BPM
	class Point {
	public:
		double travel = 0;
		double bpm = 0;
	};
	Point At(double elapsed) const {
		double paused = 0; // 止まっている間の道のり
		for (const Pause& pause : Pauses) {
			const double begin = Curve->SecondsTo(pause.position);
			if (elapsed < begin) { break; }
			const double bpm = Curve->BpmAt(pause.position);
			if (elapsed < begin + pause.seconds) { return { pause.position + paused + (elapsed - begin) * bpm / 240, bpm }; }
			elapsed -= pause.seconds;
			paused += pause.seconds * bpm / 240;
		}
		const double position = Curve->PositionAt(elapsed);
		return { position + paused, Curve->BpmAt(position) };
	}
};

// #JPOSSTART〜#JPOSEND 1 つ (ChartData::JposRegions): 判定枠の動き。始めの音符の時刻から終わりの音符の時刻まで、キーの並びをたどる。
// 終わった後は、最後のキーの位置のまま
class JposRegion {
public:
	// 判定枠の位置 1 つ: 区間が始まったときの位置からの px (譜面の値)。home なら、元の位置 (何も動かしていないときの位置)
	class Key {
	public:
		double px = 0;
		bool home = false;
		bool operator==(const Key&) const = default;
	};
	int First = 0; // 始めと終わりの音符 (TMGNoteDatas の添字。同じなら、その時刻に跳ぶ)
	int Last = 0;
	KeyMotion Motion;
	std::vector<Key> X;
	std::vector<Key> Y;
	// 進み rate (0〜1) での、区間が始まったときの位置からの移動量。from: 区間が始まったときの、元の位置からの移動量
	double OffsetOf(const std::vector<Key>& keys, double from, double rate) const {
		return Motion.ValueAt(keys.size(), rate, [&](size_t k) { return keys[k].home ? -from : keys[k].px; });
	}
};

// 読んだ #JPOSSCROLL 1 つの場所 (.tmg。動きそのものは、音符の JPOSFlag などにある)
class JposScrollSource {
public:
	int Note = -1;   // 付いた音符 (TMGNoteDatas の添字。同じ音符の前に、後でもう 1 つ書いてあって効かなければ -1)
	int File = 0;    // 行のあるファイル (ChartContent::SourceFiles の番号)
	int Include = 0; // その取り込んだ所 (ChartContent::Includes の番号)
	int Line = 0;    // 行 (そのファイルの 0 から)
};

// 太鼓さん次郎の BM/HB スクロールで、正の #DELAY が作る表示上の停止。
struct JiroScrollStop {
	double start = 0;
	double duration = 0;
	double bpm = 0;
	int block = -1; // 書かれている #N/#E/#M のまとまり (ChartData::BranchBlocks の添字。分岐の外なら -1)
	bool everyLane = false; // ほかの段にも効く (JiroBranchTimeline)
};

// 太鼓さん次郎の #SCROLL は段ごとに別々に進み、分岐の後も、出ている段の最後の値のまま続く。段で値が違うまま分岐を出たときの、段ごとの値
struct JiroLaneScroll {
	std::array<double, 3> x{}, y{}; // 普通・玄人・達人 (TJANoteData::Scroll・Scrolli と同じ)
	static size_t LaneOf(BranchType branch) { return branch == BranchType::Expert ? 1 : branch == BranchType::Master ? 2 : 0; }
};

// .tja のノーツ 1 個 (実際には「ノーツ or 命令の発生点」)。
// メンバは大きさの順 (8 バイト・4 バイト・1 バイト) に並べてある (間に隙間ができないように。音符は何十万個にもなる)
class TJANoteData {
public:
	// ---- 8 バイト ----
	double AbsTime = 0;   // 曲頭からの時刻 (秒)
	double RelaTime = 0;  // 次のノーツまでの間隔 (秒)
	// EnvironmentMode = Taikojiro の BMSCROLL/HBSCROLL (太鼓さん次郎は BPMCHANGE で区切った区間ごとに位置を px で切り捨てる。JiroEnvironment)
	double JiroSegmentPx = 0;   // BPMCHANGE のノーツ: 手前の区間の長さ (太鼓さん次郎の論理画面の px。スクロール 1) (TjaChartParser)
	double DelayTime = 0;

	double Scroll = 1;
	double Scrolli = 0;   // 虚数部 (複素数スクロール)。画面座標の y と同じ向き (下が正) で持つ。譜面の表記 (上が正) とは符号が逆

	double BPM = 0;
	double Beat = 1;

	double SuddenSpawnSec = 0;
	double SuddenMotionSec = 0;

	double JPOSMotionSec = 0;
	double JPOSMotionPx_x = 0;
	double JPOSMotionPx_y = 0; // 縦 (下が正。距離を複素数で書いた #JPOSSCROLL の虚部)

	// EnvironmentMode = Taikodaijiro: 大次郎と同じ足し方をした時刻 (秒。曲の始まりからではなく、譜面の頭から)。
	// 見えるか・叩けるか・どれが先かを比べるときに使う (DaijiroEnvironment の「時刻」)
	double DaijiroTime = 0;

	// ---- 4 バイト ----
	int JiroBreakCount = 0;     // このノーツまで (このノーツを含む) の BPMCHANGE (区間の区切り) の数 (TjaChartParser)
	int JiroFollowNote = -1;   // 逆走くす玉の始点に使う同時刻の音符
	int JiroLaneScroll = -1;   // 今の段で変わる #SCROLL (ChartData::JiroLaneScrolls の添字。-1 なら変わらない。ChartData::ScrollOf)

	int SuddenFlag = 0;   // 始めの様子。2:出現待ち 1:停止中 0:通常 3:見えないまま (TJAPlayer3・OpenTaiko の、停止を指定しない #SUDDEN の連打・風船の始点)
	int JPOSFlag = 0;     // 2:#JPOSSCROLL がある 0:なし

	unsigned int RollEndIndex = 0;
	int BalloonCount = 0; // 風船の打数

	int LyricIndex = 0; // ChartData::Lyrics の添字 (0 は歌詞なし。LyricChangeFlag のノーツだけが使う)。ノーツごとに文字列を持たない (メモリの断片化を防ぐ)

	// 書かれている #N/#E/#M のまとまり (ChartData::BranchBlocks の添字。分岐の外なら -1)。分岐の中のノーツの流れをたどるのに使う (NoteIndex::Flow)
	int BranchBlock = -1;
	// EnvironmentMode = Taikodaijiro: 書かれている範囲 (ChartData::DaijiroRanges の添字。要素 (DaijiroEnvironment の「重なり」) には必ずある)
	int DaijiroRange = -1;

	// ---- 1 バイト ----
	BranchType IsBranch = BranchType::Null; // 書かれている段 (分岐の外なら Null)
	GOGOTime GOGOFlag = GOGOTime::Null;

	char Type = '0';

	bool JiroTimedPosition = false; // 次郎の時刻参照と 32bit 座標で位置を計算する
	bool BranchStart = false;
	bool Section = false;
	bool LevelHold = false;

	bool BpmchangeFlag = false;

	bool LyricChangeFlag = false; // ここで歌詞が LyricIndex に変わる

	bool DummyFlag = false;

	bool Barline = false;

	bool DaijiroGogo = false; // EnvironmentMode = Taikodaijiro: ゴーゴーの中に書いたか (点数と炎が変わる。DaijiroScoring・NoteIndex::GogoNotes)

	// (重ねる #LAYERSTART は .tmg だけなので、いつも元の流れ。TMGNoteData::Layer)
	static constexpr int Layer = 0;
	static constexpr bool Overlay() { return false; }
};

// .tmg のノーツの値のうち、#GRADATION で変えられるもの (GradationParamType の順)。
// ノーツが持つのは譜面に書いてある値。#GRADATION の区間の中の、今の値は NoteTimeline::ParamsOf が作る
class TMGNoteParams {
public:
	double Scroll = 1;
	double Scrolli = 0;   // 虚数部。画面座標の y と同じ向き (下が正) で持つ。譜面の表記 (上が正) とは符号が逆

	// 極座標スクロール (ScrollPolarFlag のとき)。ScrollTheta は譜面の表記のまま (反時計回りが正) 持ち、
	// 位置の計算で画面座標の向きにする (PlayField::NoteOffsets)
	double ScrollRadius = 0;
	double ScrollDivValue = 0;
	double ScrollTheta = 0;

	double JudgeDelaySec = 0;
	double JudgeDelayX = 0;
	double JudgeDelayY = 0;

	double ColorR = 255;
	double ColorG = 255;
	double ColorB = 255;
	double Alpha = 255;

	double Size = 1;

	double Angle = 0;

	// 旧実装ではグローバルのスキンから既定値を取っていた。
	// ここでは譜面パーサ (TmgChartParser::NewNote) が既定値を入れる。
	double BarlineSizeW = 0;
	double BarlineSizeH = 0;

	// GradationParamType に対応するメンバ
	static double TMGNoteParams::* GradationTarget(GradationParamType param) {
		switch (param) {
		case GradationParamType::Scroll: return &TMGNoteParams::Scroll;
		case GradationParamType::Scrolli: return &TMGNoteParams::Scrolli;
		case GradationParamType::ScrollRadius: return &TMGNoteParams::ScrollRadius;
		case GradationParamType::ScrollDivValue: return &TMGNoteParams::ScrollDivValue;
		case GradationParamType::ScrollTheta: return &TMGNoteParams::ScrollTheta;
		case GradationParamType::JudgeDelaySec: return &TMGNoteParams::JudgeDelaySec;
		case GradationParamType::JudgeDelayX: return &TMGNoteParams::JudgeDelayX;
		case GradationParamType::JudgeDelayY: return &TMGNoteParams::JudgeDelayY;
		case GradationParamType::ColorR: return &TMGNoteParams::ColorR;
		case GradationParamType::ColorG: return &TMGNoteParams::ColorG;
		case GradationParamType::ColorB: return &TMGNoteParams::ColorB;
		case GradationParamType::Alpha: return &TMGNoteParams::Alpha;
		case GradationParamType::Size: return &TMGNoteParams::Size;
		case GradationParamType::Angle: return &TMGNoteParams::Angle;
		case GradationParamType::BarlineSizeW: return &TMGNoteParams::BarlineSizeW;
		case GradationParamType::BarlineSizeH: return &TMGNoteParams::BarlineSizeH;
		default: return &TMGNoteParams::Scroll;
		}
	}
};

// .tmg のノーツ 1 個。
// メンバは大きさの順 (8 バイト・4 バイト・1 バイト) に並べてある (間に隙間ができないように。音符は何十万個にもなる)。
// 命令のあった音符だけが持つもの (#GRADATION・#NOTESPAWN) は、音符の中に置かずに ChartData の一覧に置き、添字だけを持つ
class TMGNoteData : public TMGNoteParams {
public:
	// ---- 8 バイト ----
	double AbsTime = 0;
	double RelaTime = 0;
	double DelayTime = 0;

	double HiSpeed = 1;

	double BPM = 0;
	double Beat = 1;

	double SuddenSpawnSec = 0;
	double SuddenMotionSec = 0;

	double JPOSMotionSec = 0;
	double JPOSMotionPx_x = 0;
	double JPOSMotionPx_y = 0;

	// ---- 4 バイト ----
	int SuddenFlag = 0;   // 始めの様子 (TJANoteData::SuddenFlag と同じ)
	int JPOSFlag = 0;     // 2:#JPOSSCROLL がある 0:なし

	unsigned int RollEndIndex = 0;
	int BalloonCount = 0;

	int LyricIndex = 0; // ChartData::Lyrics の添字 (TJANoteData::LyricIndex と同じ)

	// #GRADATION (ChartData::Gradations の添字。命令の無い音符は -1。ChartData::GradationOf)
	int GradationIndex = -1;
	// #NOTESPAWN (ChartData::NoteSpawns の NoteSpawnFirst から NoteSpawnCount 個。命令の無い音符は 0 個。ChartData::NoteSpawnsOf)
	int NoteSpawnFirst = 0;
	int NoteSpawnCount = 0;

	// この音符のある流れ: 0 なら元の流れ、1 からは #LAYERSTART で重ねた範囲 (範囲ごとに違う番号)。
	// 重ねた音符は、BPM・HISPEED など、元の流れから決まるものには数えない (NoteIndex)。番号は、譜面エディターが同じ流れの音符をたどるのに使う
	int Layer = 0;
	bool Overlay() const { return Layer != 0; }

	// 書かれている #N/#E/#M のまとまり (TJANoteData::BranchBlock と同じ)
	int BranchBlock = -1;

	// ---- 1 バイト ----
	BranchType IsBranch = BranchType::Null; // 書かれている段 (分岐の外なら Null)
	GOGOTime GOGOFlag = GOGOTime::Null;

	char Type = '0';

	bool ScrollPolarFlag = false; // true なら ScrollRadius/DivValue/Theta の極座標スクロール
	bool HiSpeedChangeFlag = false;
	bool BpmChangeFlag = false;

	bool BranchStart = false;
	bool Section = false;
	bool LevelHold = false;

	bool JPOSDefaultPosFlag = false;

	bool Barline = false;

	bool LyricChangeFlag = false; // ここで歌詞が LyricIndex に変わる

	bool DummyFlag = false;

	bool DisplayFlag = true; // 初めに出ているか (#NOTESPAWN)
};

// 風船の、演奏中の様子
enum class BalloonPhase : std::uint8_t {
	Waiting, // まだ・割れた
	Open,    // 叩ける
	Over,    // 割れずに終わった
};

// 音符 1 つの、演奏で変わる状態 (ChartProgress::NoteStates。音符と同じ番号。書き換えるのは、ゲーム処理 (src/Play) だけ)
class NoteState {
public:
	int balloonLeft = 0;                     // 風船の残りの打数
	// どの段なら叩けるか: Null はいつも (分岐の外・決まった段の音符)、NotDisplay は叩けない (選ばれなかった段)、ほかは、その段が今の段のとき
	BranchType branch = BranchType::Null;
	bool hit = false;                        // 判定し終えた (叩いた・見逃した・選ばれなかった段のもの)
	bool gone = false;                       // 叩かれて消えた (叩いた音符・割れた風船)
	bool rolling = false;                    // 連打の区間の中で、叩ける
	BalloonPhase balloon = BalloonPhase::Waiting;

	bool Settled() const { return hit || gone; }                                // もう叩けない
	bool Going() const { return rolling || balloon == BalloonPhase::Open; }     // 叩いている間の連打・風船
};

// #BRANCHSTART 1 つの、演奏で変わる状態 (ChartProgress::BranchStates。BranchDatas と同じ番号)
class BranchState {
public:
	bool decided = false;                 // もう決めた
	BranchType chosen = BranchType::Null; // 決めた分岐 (決める前・条件が無いときは Null)
};

// #INCLUDE で取り込んだ所 1 つ。同じファイルを何か所で取り込んでも、所ごとに分かれる (#LOOP で同じ行を何回読んでも 1 つ)
class IncludeSite {
public:
	int Parent = -1; // 取り込んだ行のある所 (番号。譜面のファイルそのものなら -1)
	int Line = -1;   // その #INCLUDE の行 (0 から)
	int File = 0;    // 取り込んだファイル (読んだファイルの番号)
	auto operator<=>(const IncludeSite&) const = default;
};

class BarlineData {
public:
	double AbsTime = 0;
	bool DisplayFlag = false; // 小節線を出すと書いてある (#BARLINEOFF・#BARLINEON)。譜面エディターのタイムラインの色だけに使う
	// この小節のある流れ (TMGNoteData::Layer と同じ番号)。重ねた小節は「今の小節」に数えない (ChartData::BarlineAt)
	int Layer = 0;
	bool Overlay() const { return Layer != 0; }
	// この小節の 1 文字目 (音符か ',') がある所 (ChartData::Includes の番号。0 は譜面のファイル) と、そのファイルの行 (0 から)。番兵は -1。
	// 譜面エディター (Editor/ChartSourceMap) が文と時刻を対応させるためだけに使う (演奏には使わない)
	int Include = 0;
	int SourceLine = -1;
	// この小節を書いてある段 (#N・#E・#M の中か)。譜面エディター (Editor/ChartSourceMap) だけが使う
	BranchType Branch = BranchType::Null;
	// この小節線を置いたときの、次に置くノーツの番号 (TJANoteDatas・TMGNoteDatas)。この小節のノーツは、ここから次の小節線のものの前まで。
	// 譜面エディター (ノーツエディター) が、時間の重なった小節のノーツを見分けるためだけに使う (演奏には使わない)
	int FirstNote = -1;
	// この小節の長さ (秒。頭から、小節の最後の文字を置いた後までの時刻の差。負の拍子 (#MEASURE(-1)) なら負。分からなければ NaN)。
	// 譜面エディターが、小節の範囲を決めるためだけに使う (#DELAY で次の小節が前に来て時間が重なっても、その小節の長さが分かる)
	double Length = std::numeric_limits<double>::quiet_NaN();
	// この小節の拍子 (#MEASURE の値。4/4 なら 1、3/4 なら 0.75)。譜面エディターが、小節のマス目の数を決めるためだけに使う
	double Beat = 1;
	// 小節の中の文字ごとの時刻 (頭, 終わり)。小節の途中の #BPMCHANGE・#DELAY などで、頭から終わりまでを等分した時刻と合わない小節だけ持つ
	// (等分なら空)。譜面エディターが、小節の中の位置と時刻を行き来するためだけに使う (ChartParseCommon::SlotSpanRecorder)
	std::vector<std::pair<double, double>> SlotSpans;
};

class BranchData {
public:
	double AbsTime = 0;   // 分岐判定を行う時刻
	double StartTime = 0;   // 分岐区間の開始時刻
	double DaijiroTime = 0; // EnvironmentMode = Taikodaijiro: 分岐区間の開始時刻 (TJANoteData::DaijiroTime と同じ測り方)
	IfBranchType Type = IfBranchType::Null;
	double ExpertBranch = 0;
	double MasterBranch = 0;
};

// #BRANCHSTART の中の、#N/#E/#M のまとまり 1 つ (ChartData::BranchBlocks。書かれた順)
class BranchBlock {
public:
	int group = 0; // 書かれている #BRANCHSTART (ChartData::BranchDatas の添字)
	BranchType branch = BranchType::Null;
};

} // namespace tmg
