#pragma once
#include "Platform.h"
#include "Skin/SkinTypes.h"
#include "Util/MathEx.h"

namespace tmg {

// ノーツの種類 (譜面の数字そのまま)
//   '0' 空白 / '1' ドン / '2' カッ / '3' ドン(大) / '4' カッ(大)
//   '5' 連打 / '6' 連打(大) / '7' 風船 / '8' 連打終端 / '9' くす玉
// メンバ名・列挙子名は旧ソースと同じにしてある (比較しやすくするため)

// 連打 ('5' / '6')・風船 ('7' 風船 / '9' くす玉)・そのどちらか
inline bool IsRollType(char type) { return type == '5' || type == '6'; }
inline bool IsBalloonType(char type) { return type == '7' || type == '9'; }
inline bool IsRollOrBalloonType(char type) { return type == '5' || type == '6' || type == '7' || type == '9'; }

enum class SCROLLType {
	Normal,
	BMScroll,
	HBScroll
};

enum class BranchType {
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

enum class GOGOTime {
	Null,
	GOGOStart,
	GOGOEnd,
};

// 譜面に書いてあった命令 (ノーツの WrittenEvents の印。読み込んだときに付け、演奏中は書き換えない)。
// GOGOFlag・JPOSFlag は演奏の進みで倒されるので、譜面エディターのタイムラインはこちらを見る
class WrittenEvent {
public:
	WrittenEvent() = delete;
	static inline constexpr std::uint8_t GogoStart = 1 << 0;
	static inline constexpr std::uint8_t GogoEnd = 1 << 1;
	static inline constexpr std::uint8_t Jpos = 1 << 2;
};

enum class NoteSpawnType {
	Init,
	Spawn,
	Vanish,
	Dispose_Spawn,
	Dispose_Vanish,
};

enum class GradationType {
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

class NoteSpawnData {
public:
	double Sec = 0;
	NoteSpawnType Type = NoteSpawnType::Init;
};

// #GRADATION の値と値の間の動き方
class GradationEase {
public:
	EaseMode mode = EaseMode::In;
	EaseCurve curve = EaseCurve::Linear;
	double Rate(double x) const { return Easing::Rate(x, mode, curve); }
	bool operator==(const GradationEase&) const = default;
};

class GradationData {
public:
	GradationType Flag = GradationType::Null;
	GradationEase Ease;
	std::vector<GradationEase> Eases; // 区間 (値と値の間) ごとの動き方 (値の数 - 1 個。空なら、どの区間も Ease)
	const GradationEase& EaseOf(int segment) const { return Eases.empty() ? Ease : Eases[(size_t)std::clamp(segment, 0, (int)Eases.size() - 1)]; }
	// 値の並びの数が決まっていれば、その数 (決まっていなければ 0)
	size_t KeyCount() const { return Eases.empty() ? KeyTimes.size() : Eases.size() + 1; }
	double OffsetSec = 0;
	double MotionTime = 0;
	double MotionSec[(int)GradationParamType::Count]{};
	std::vector<double> Param[(int)GradationParamType::Count];
	// 値 (キー) の時刻 (掛ける秒数を 1 とした割合。始めが 0、終わりが 1)。空なら等しい間隔。値の数が同じ命令にだけ効く
	std::vector<double> KeyTimes;
	// #VARIABLE(Write, v, a~b) の v を使った式 (Math.sin(v) など) の GRADATION: Param は v の値の並びで、
	// 書く値は、その時点の v で式を計算し直したもの (FormulaScope::GradationOf)。nullptr なら Param の値をそのまま書く
	std::shared_ptr<const std::function<double(double)>> Formula[(int)GradationParamType::Count];
	int Phase[(int)GradationParamType::Count]{};
	// Param の値 (式があれば v の値) から、書く値にする
	double Output(int param, double input) const { return Formula[param] ? (*Formula[param])(input) : input; }
	// 演奏中、変化し終えて最後の値を書き込んだか (以降は何もしない)。
	// 旧実装は Flag を Null にしていたが、そうすると「次の GRADATION の開始ノーツ」が目印にならなくなり、
	// まだ変化中の前の GRADATION が後ろの GRADATION の範囲まで書き換えてしまっていた
	bool Finished = false;

	// キーの時刻 times の、進み x (0〜1) がどの区間 (0 から) の中か。local: その区間の中の進み (0〜1)
	static int KeySegment(const std::vector<double>& times, double x, double& local) {
		const int segments = (int)times.size() - 1;
		int k = 0;
		while (k < segments - 1 && x >= times[(size_t)k + 1]) { ++k; }
		const double span = times[(size_t)k + 1] - times[(size_t)k];
		local = span > 0 ? std::clamp((x - times[(size_t)k]) / span, 0.0, 1.0) : 1.0;
		return k;
	}
};

// 太鼓さん次郎の BM/HB スクロールで、正の #DELAY が作る表示上の停止。
struct JiroScrollStop {
	double start = 0;
	double duration = 0;
	double bpm = 0;
};

// .tja のノーツ 1 個 (実際には「ノーツ or 命令の発生点」)
class TJANoteData {
public:
	double AbsTime = 0;   // 曲頭からの時刻 (秒)
	double RelaTime = 0;  // 次のノーツまでの間隔 (秒)
	double BMTime = 0;    // BMSCROLL/HBSCROLL 用の補正時刻
	// EnvironmentMode = Taikojiro の BMSCROLL/HBSCROLL (太鼓さん次郎は BPMCHANGE で区切った区間ごとに位置を px で切り捨てる。JiroEnvironment)
	int JiroBreakCount = 0;     // このノーツまで (このノーツを含む) の BPMCHANGE (区間の区切り) の数 (TjaChartParser)
	double JiroSegmentPx = 0;   // BPMCHANGE のノーツ: 手前の区間の長さ (太鼓さん次郎の論理画面の px。スクロール 1) (TjaChartParser)
	double JiroOffsetX = 0;     // 区間の丸めによる位置補正。整数座標で描くノーツでは判定枠からの距離 (小節)
	double JiroOffsetY = 0;
	int JiroFollowNote = -1;   // 逆走くす玉の始点に使う同時刻の音符
	bool JiroTimedPosition = false; // 次郎の時刻参照と 32bit 座標で位置を計算する
	double DelayTime = 0;

	double Scroll = 1;
	double Scrolli = 0;   // 虚数部 (複素数スクロール)。画面座標の y と同じ向き (下が正) で持つ。譜面の表記 (上が正) とは符号が逆

	double BPM = 0;
	double Beat = 1;

	BranchType IsBranch = BranchType::Null;
	bool BranchStart = false;
	bool Section = false;
	bool LevelHold = false;

	double SuddenSpawnSec = 0;
	double SuddenMotionSec = 0;
	int SuddenFlag = 0;   // 2:出現待ち 1:停止中 0:通常

	double JPOSMotionSec = 0;
	double JPOSMotionPx_x = 0;
	double JPOSAddPx_x = 0;
	int JPOSFlag = 0;     // 2:開始待ち 1:移動中 0:なし

	bool RollFlag = false;
	unsigned int RollEndIndex = 0;
	int BalloonCount = 0;
	int BalloonFlag = 0;  // 1:叩ける 2:終了済み

	GOGOTime GOGOFlag = GOGOTime::Null;
	std::uint8_t WrittenEvents = 0; // 譜面に書いてあった命令 (WrittenEvent の印。演奏中は書き換えない)

	bool BpmchangeFlag = false;
	bool BpmSpawnFlag = false;

	bool BMFlag = false;

	bool DummyFlag = false;

	bool HitFlag = false;

	bool Barline = false;

	int LyricIndex = 0; // ChartData::Lyrics の添字 (0 は歌詞なし)。ノーツごとに文字列を持たない (メモリの断片化を防ぐ)

	// EnvironmentMode = Taikodaijiro の重なり (ChartData::DaijiroSlots の添字。-1 なら重ならない。DaijiroEnvironment)
	int DaijiroNoteSlot = -1;    // ノーツ
	int DaijiroBarlineSlot = -1; // このノーツの位置の小節線
	// 書かれている #BRANCHSTART (ChartData::BranchDatas の添字。分岐の外なら -1)。
	// 大次郎の再現で、その #BRANCHSTART で選んだ分岐のノーツを後の分岐で消さないのに使う (BranchDirector::SettleNotesBefore)
	int BranchGroup = -1;
	// 太鼓さん大次郎の再現: 段の切り替えで、切り替え元の段と一緒に抜けていくダミーにした #BRANCHSTART の添字 (BranchDirector)
	int DaijiroLeaveGroup = -1;
	// 太鼓さん大次郎の再現: 後の #BRANCHSTART が同じ段をもう一度選んで、共通になったダミー (段が切り替わっても抜けていかない。BranchDirector)
	bool DaijiroKeptDummy = false;
	// 書かれている分岐 (#N/#E/#M。分岐の外なら Null)。IsBranch と違い、分岐を決めても書き換えない。
	// 大次郎の再現で、分岐を決めて Null に確定したノーツも、段の切り替えのアニメーションでは書かれている段と一緒に動かすのに使う
	BranchType WrittenBranch = BranchType::Null;

	char Type = '0';

	// 分岐を書き換える
	void SetBranch(BranchType branch) { IsBranch = branch; }
};

// .tmg のノーツ 1 個
class TMGNoteData {
public:
	double AbsTime = 0;
	double RelaTime = 0;
	// BMSCROLL/HBSCROLL (演奏中に PlayingRenderer::DrawTmgNotes が毎フレーム作る): 基準のノーツ (判定枠を過ぎた最後のノーツ (BMFlag)。無ければ先頭) の時刻と、
	// 基準のノーツからこのノーツまでの道のり (間のノーツごとの「次のノーツまでの時間 × そのノーツの BPM × HISPEED」の和)。位置は PlayField::NoteOffsets
	double BMTime = 0;
	double BMDistance = 0;
	double DelayTime = 0;

	double Scroll = 1;
	double Scrolli = 0;   // 虚数部。画面座標の y と同じ向き (下が正) で持つ。譜面の表記 (上が正) とは符号が逆

	// true なら Radius/DivValue/Theta の極座標スクロール。ScrollTheta は譜面の表記のまま (反時計回りが正) 持ち、
	// 位置の計算で画面座標の向きにする (PlayField::NoteOffsets)
	bool ScrollPolarFlag = false;
	double ScrollRadius = 0;
	double ScrollDivValue = 0;
	double ScrollTheta = 0;

	double HiSpeed = 1;
	bool HiSpeedChangeFlag = false;

	double BPM = 0;
	bool BpmChangeFlag = false;
	bool BMFlag = false;
	double Beat = 1;

	BranchType DrawBranch = BranchType::Null;
	BranchType IsBranch = BranchType::Null;
	bool BranchStart = false;
	bool Section = false;
	bool LevelHold = false;

	double SuddenSpawnSec = 0;
	double SuddenMotionSec = 0;
	int SuddenFlag = 0;

	double JPOSMotionSec = 0;
	double JPOSMotionPx_x = 0;
	double JPOSMotionPx_y = 0;
	double JPOSAddPx_x = 0;
	double JPOSAddPx_y = 0;
	int JPOSFlag = 0;
	bool JPOSDefaultPosFlag = false;

	std::vector<NoteSpawnData> NoteSpawn;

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
	bool Barline = false;

	GradationData Gradation;

	bool RollFlag = false;
	unsigned int RollEndIndex = 0;
	int BalloonCount = 0;
	int BalloonFlag = 0;

	int LyricIndex = 0; // ChartData::Lyrics の添字 (0 は歌詞なし)。ノーツごとに文字列を持たない (メモリの断片化を防ぐ)
	bool LyricChangeFlag = false;

	GOGOTime GOGOFlag = GOGOTime::Null;
	std::uint8_t WrittenEvents = 0; // 譜面に書いてあった命令 (WrittenEvent の印。演奏中は書き換えない)

	bool DummyFlag = false;

	bool HitFlag = false;

	bool DisplayFlag = true;

	char Type = '0';

	// 分岐を書き換える (描画上の分岐 DrawBranch も合わせる)
	void SetBranch(BranchType branch) { IsBranch = branch; DrawBranch = branch; }

	// GradationParamType に対応するメンバ
	static double TMGNoteData::* GradationTarget(GradationParamType param) {
		switch (param) {
		case GradationParamType::Scroll: return &TMGNoteData::Scroll;
		case GradationParamType::Scrolli: return &TMGNoteData::Scrolli;
		case GradationParamType::ScrollRadius: return &TMGNoteData::ScrollRadius;
		case GradationParamType::ScrollDivValue: return &TMGNoteData::ScrollDivValue;
		case GradationParamType::ScrollTheta: return &TMGNoteData::ScrollTheta;
		case GradationParamType::JudgeDelaySec: return &TMGNoteData::JudgeDelaySec;
		case GradationParamType::JudgeDelayX: return &TMGNoteData::JudgeDelayX;
		case GradationParamType::JudgeDelayY: return &TMGNoteData::JudgeDelayY;
		case GradationParamType::ColorR: return &TMGNoteData::ColorR;
		case GradationParamType::ColorG: return &TMGNoteData::ColorG;
		case GradationParamType::ColorB: return &TMGNoteData::ColorB;
		case GradationParamType::Alpha: return &TMGNoteData::Alpha;
		case GradationParamType::Size: return &TMGNoteData::Size;
		case GradationParamType::Angle: return &TMGNoteData::Angle;
		case GradationParamType::BarlineSizeW: return &TMGNoteData::BarlineSizeW;
		case GradationParamType::BarlineSizeH: return &TMGNoteData::BarlineSizeH;
		default: return &TMGNoteData::Scroll;
		}
	}
};

class BarlineData {
public:
	double AbsTime = 0;
	bool DisplayFlag = false;
	// この小節の 1 文字目 (音符か ',') がある行 (#INCLUDE を展開した行の、0 から。取り込みが無ければファイルの行)。番兵は -1。
	// 譜面エディター (Editor/ChartSourceMap) が文と時刻を対応させるためだけに使う (演奏には使わない)
	int SourceLine = -1;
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
	bool Start = false;
	bool BranchFlag = false;
	IfBranchType Type = IfBranchType::Null;
	double ExpertBranch = 0;
	double MasterBranch = 0;
	BranchType Chosen = BranchType::Null; // 決めた分岐 (決める前・条件が無いときは Null)
};

} // namespace tmg
