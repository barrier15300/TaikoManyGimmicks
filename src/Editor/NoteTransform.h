#pragma once
#include "Platform.h"
#include "Chart/ChartTypes.h"
#include <array>
#include <optional>

namespace tmg {

class ChartData;
class Localization;

// 譜面エディター: 音符・小節線のトランスフォーム (位置・向き・大きさ・見え方。譜面の命令にする前の値)
//
// 音符は「判定のときの位置」から、スクロールの向きへまっすぐ進んでくる (PlayField::NoteOffsets):
//   位置(t) = 判定のときの位置 + (音符の時刻 + 判定のずれ - t) × (BPM ÷ 240 × NoteDrawRate) × スクロール
// 座標は画面座標 (左上が (0, 0)、y は下が正)。譜面に書く #SCROLL の虚部・極座標の角度は上・反時計回りが正なので、
// 書くとき (TransformWriter) に符号を反転する
class NoteTransform {
public:
	// 値のまとまり (命令 1 つに当たる。変えたまとまりだけを書く)
	enum class Group { Scroll, Hit, Delay, Size, Angle, Barline, BarlineShow, Color, Alpha, Sudden, Spawn, Dummy, Jpos, Bpm, HiSpeed, Measure, Count };
	static inline constexpr int GroupCount = (int)Group::Count;
	using GroupMask = std::array<bool, GroupCount>;
	// まとまりの値を変える命令の名前 (文に書いてあるかを見るのに使う)
	static std::string_view CommandOf(Group group);

	double scrollX = 1, scrollY = 0;   // スクロール (実部と、画面の向きの虚部。#SCROLL)
	double hitX = 0, hitY = 0;         // 判定のときの位置 (判定枠からのずれ。px。#JUDGEDELAY の Pos)
	double delaySec = 0;               // 判定のずれ (秒。正なら、その分だけ遅れて判定の位置に着く。#JUDGEDELAY の Sec)
	double size = 1;                   // 大きさ (#SIZE)
	double angle = 0;                  // 角度 (度。#ANGLE)
	double barlineW = 0, barlineH = 0; // 小節線の太さ・長さ (#BARLINESIZE)
	bool barlineShown = true;          // 小節線を出す (#BARLINEON・#BARLINEOFF)
	double colorR = 255, colorG = 255, colorB = 255; // 色 (0〜255。255 でそのまま。#COLOR)
	double alpha = 255;                // 不透明度 (0〜255。#ALPHA)
	double suddenSpawn = 0, suddenMotion = 0; // 判定の何秒前に出て、何秒前に動き出すか (どちらも 0 なら無し。#SUDDEN)
	bool spawn = false;                // 判定の spawnSec 秒前に出る (#NOTESPAWN の Spawn)
	double spawnSec = 0;
	bool vanish = false;               // 判定の vanishSec 秒前に消える (#NOTESPAWN の Vanish)
	double vanishSec = 0;
	double bpm = 120;                  // BPM (#BPMCHANGE)
	double hiSpeed = 1;                // 流れる速さの倍率 (#HISPEED。#BMSCROLL・#HBSCROLL のとき)
	double beat = 1;                   // 拍子 (#MEASURE。4/4 なら 1)
	bool dummy = false;                // ダミー (判定しない。#DUMMYSTART 〜 #DUMMYEND)
	// 判定枠を動かす (#JPOSSCROLL。その音符の時刻から jposSec 秒かけて、判定枠を (jposX, jposY) px 動かす。
	// jposDefault なら元の位置へ戻す)。ほかと違い、命令のあった音符だけのもの (後ろの音符には続かない)
	bool jpos = false;
	double jposSec = 0;
	double jposX = 0, jposY = 0;
	bool jposDefault = false;

	// 読み込んだ譜面 chart の音符 notes[index] (notes は chart のノーツの配列) の値 (.tja はスクロール・SUDDEN・JPOSSCROLL・小節線を出すかだけ)。
	// chart からは、小節線 (小節線を出すか) と #NOTESPAWN を読む。
	// now: #GRADATION の区間の中の音符の、今の時刻の値 (NoteTimeline::ParamsOf)。無ければ、書いてある値
	static NoteTransform Of(const std::vector<TMGNoteData>& notes, size_t index, const ChartData& chart, const TMGNoteParams* now = nullptr);
	static NoteTransform Of(const std::vector<TJANoteData>& notes, size_t index, const ChartData& chart);
	// seconds 秒後の音符から見た値 (#NOTESPAWN の出る・消えるは、命令のあった音符の時刻で決まるので、後ろの音符からは秒数が増える)
	NoteTransform SeenLater(double seconds) const;
	// 続いていく値か (#JPOSSCROLL は命令のあった音符だけのもの。後ろの音符を元の値に戻すときに見る)
	static bool Persistent(Group group) { return group != Group::Jpos; }

	bool Same(Group group, const NoteTransform& other) const;
	bool SameAll(const NoteTransform& other) const; // どのまとまりも同じか
	void Copy(Group group, const NoteTransform& from);
	// #NOTESPAWN の値の片方 (spawnHalf なら出る、でなければ消える) だけを写す
	void CopySpawnHalf(bool spawnHalf, const NoteTransform& from);
	// #NOTESPAWN の行が決めるのは、出る (Spawn) か・消える (Vanish) か (どちらでもなければ Init)
	static bool WritesSpawn(std::string_view line);
	static bool WritesVanish(std::string_view line);
};

// 見える区間: #SUDDEN と #NOTESPAWN をまとめて、音符が出る・動き出す・消える時刻にしたもの (どれも判定の何秒前か。負なら判定の後)
class VisibleSpan {
public:
	// これより前に出るなら「初めから出ている」とみなす秒数 (#SUDDEN は出る秒数を省けないので、初めから出ているときはこれを書く)
	static inline constexpr double AlwaysSec = 1000;
	std::optional<double> appear; // 出る (無ければ初めから出ている)
	std::optional<double> move;   // 動き出す (無ければ止まらない。あれば、出てから動き出すまで、動き出す位置で止まっている)
	std::optional<double> vanish; // 消える (無ければ消えない)

	static VisibleSpan Of(const NoteTransform& value);
	// value の #SUDDEN・#NOTESPAWN の値にする。止まるなら SUDDEN、出るだけなら NOTESPAWN の Spawn (sudden なら SUDDEN(秒, 秒)。
	// SUDDEN は音符ごとの判定から数えるので、いくつもの音符に同じ秒数を 1 行で書ける)、消えるのは Vanish
	void Write(NoteTransform& value, bool tmg, bool sudden) const;
	bool operator==(const VisibleSpan& other) const;
};

// GRADATION (時刻で変わる動き) の設定 (#GRADATION(Set, 進み方, 曲線, 始める秒数, 掛ける秒数))
class GradationSetting {
public:
	static inline constexpr auto& ModeNames = Easing::ModeNames;
	static inline constexpr auto& CurveNames = Easing::CurveNames;

	int mode = 0;         // ModeNames の番号
	int curve = 0;        // CurveNames の番号
	std::vector<GradationEase> each; // 区間 (キーとキーの間) ごとの進み方と曲線 (キーの数 - 1 個。空なら、どの区間も mode・curve)
	double offsetSec = 0; // 始めの音符の判定の何秒前から変わり始めるか
	double motionSec = 1; // 何秒かけて変わるか
	int polarTurns = 0;   // 極座標で書くとき、終わりの角度に足す回転の数 (反時計回りが正)
	std::vector<double> times; // キーの時刻 (掛ける秒数を 1 とした割合。キーと同じ数。始めが 0、終わりが 1)

	// 等しい間隔の時刻にする (count 個)
	void SpreadTimes(size_t count);
	bool EvenTimes() const;
	void SetEase(size_t segment, const GradationEase& ease);
	// 進み方・曲線を区間ごとに決めるか (segments: 区間の数。やめるなら、どの区間も segment のものに)
	void SetEach(bool on, size_t segments, size_t segment);
	GradationEase EaseOf(size_t segment) const { return segment < each.size() ? each[segment] : GradationEase{ (EaseMode)mode, (EaseCurve)curve }; }
	bool operator==(const GradationSetting&) const = default;
};

// 極座標で書く GRADATION のスクロールの、キーごとの半径と角度 (書き直すとき、値を変えなかったキーはこれで書く)
class PolarSeries {
public:
	std::vector<double> radius;    // (負もある。設定 AddSCROLL を掛ける前の、文に書く値)
	std::vector<double> theta;     // (1 回転を分割数で等分した単位。回った分も足したまま)
	double div = 360;              // theta の分割数
	int turns = 0;                 // 回った数 (これを読んだ・作ったときの GradationSetting::polarTurns)
	bool Fits(size_t count) const { return radius.size() == count && theta.size() == count; }
	// 半径か角度がキーで変わる (キーのスクロールの向きが同じでも、間で動く)
	bool Varies() const {
		auto differs = [](const std::vector<double>& values) { return std::any_of(values.begin(), values.end(), [&](double v) { return v != values.front(); }); };
		return differs(radius) || differs(theta);
	}
	// 角度の並びが、前のキーから近い向きへ回したときより何回転多く回っているか
	int CountTurns() const;
};

// 譜面に書いてあった GRADATION (#GRADATION(Start) の音符の GradationData) を、値の並び (キー) にしたもの
class GradationRead {
public:
	bool ok = false;               // 読めた (式 (#VARIABLE の a~b を使った式) の GRADATION は読まない)
	bool approximate = false;      // 値の数が命令ごとに違うので、間の値を直線で見積もった
	GradationSetting setting;
	std::vector<NoteTransform> keys; // 始めの値から終わりの値まで (2 つ以上)
	std::array<bool, NoteTransform::GroupCount> moving{}; // GRADATION で変わるまとまり
	bool polar = false;            // スクロールを極座標で書いてあった
	double polarDiv = 360;
	PolarSeries polarSeries;       //   その半径と角度

	// 譜面 chart の音符 chart.TMGNoteDatas[index] が #GRADATION(Start) の音符なら読む。base: 変わらないまとまりの値 (その音符の値)。
	// addScroll: 設定の AddSCROLL (読み込んだスクロールには掛けてある。文に書く値 (polarSeries) は、これで割る)
	static GradationRead Of(const ChartData& chart, size_t index, const NoteTransform& base, double addScroll = 1);
};

// トランスフォームを譜面の命令にする
class TransformWriter {
public:
	// 書く命令の名前 (すぐ上・下に同じ名前の命令があれば、足さずに書き換える。NoteEditing::InsertCommands の kinds)
	static inline constexpr std::string_view Kinds[] = {
		"#SCROLL", "#JUDGEDELAY", "#SIZE", "#ANGLE", "#BARLINESIZE", "#BARLINEON", "#BARLINEOFF", "#COLOR", "#ALPHA", "#SUDDEN", "#NOTESPAWN",
		"#DUMMYSTART", "#DUMMYEND", "#JPOSSCROLL", "#BPMCHANGE", "#HISPEED", "#MEASURE",
	};

	bool tmg = true;          // .tmg か (.tja は #SCROLL と #SUDDEN だけ)
	bool polar = false;       // #SCROLL を極座標 (半径, 分割数, 角度) で書く
	double polarDiv = 360;    // その分割数 (1 回転を何等分した角度で書くか)
	bool imagDown = false;    // .tja の虚部の向きが下 (TJAPlayer の再現)
	double addScroll = 1;     // 設定の AddSCROLL (読み込みでスクロールに掛かるので、書くときに割る)
	bool daijiro = false;     // 太鼓さん大次郎の再現 (知らない命令の #SUDDEN・#JPOSSCROLL は、数字が音符として読まれるので書かない)
	// 秒数を「240 ÷ BPM × k ÷ 分割数」(1 小節の k / 分割数) の式で書く (.tmg だけ。secDivision が 0 なら数で書く)
	double secBpm = 0;
	int secDivision = 0;

	// from から to に変えるのに要る命令 (変わったまとまりだけ)。barline: 小節線か (#BARLINESIZE を書くか)。
	// removed: 消すべき命令の名前 (#JPOSSCROLL を外したとき。命令で打ち消せないので、その行を消す)
	std::vector<std::string> Commands(const NoteTransform& from, const NoteTransform& to, bool barline, std::vector<std::string>* removed = nullptr, const NoteTransform::GroupMask& forced = {}) const;
	// GRADATION を始める命令 (#GRADATION(Set, …)、キーで違うまとまりの a~b~c の命令、#GRADATION(Start))。違うものが無ければ空。
	// keys: 始めの値から終わりの値まで (2 つ以上。値の間は同じ長さの時間)。
	// 極座標で書いてあったものを書き直すときは、半径・角度の並び (known) と、それに対応するキー (knownKeys) を渡す:
	// スクロールを変えなかったキーは書いてあったまま、変えたキーは書いてあった回り方 (半径の符号・前のキーからの回り方) に合わせる
	std::vector<std::string> GradationBlock(std::span<const NoteTransform> keys, const GradationSetting& setting, bool barline,
		std::span<const NoteTransform> knownKeys = {}, const PolarSeries* known = nullptr) const;
	// 極座標で書くときの、キーごとの半径と角度 (GradationBlock が書くもの)
	PolarSeries PolarOf(std::span<const NoteTransform> keys, const GradationSetting& setting, std::span<const NoteTransform> knownKeys, const PolarSeries* known) const;
	// GRADATION で変えられるまとまりか (出る・消える・ダミー・小節線を出すか・判定枠を動かすは変えられない)
	static bool Gradable(NoteTransform::Group group);

	// 秒数の書き方 (式か数)
	std::string SecText(double sec) const;
	// 書いた値 (小数 6 桁まで) を読んだものと見てよいほど近いか
	static bool Near(NoteTransform::Group group, const NoteTransform& a, const NoteTransform& b);
	// 極座標の角度 (1 回転を polarDiv 等分した単位。反時計回りが正。value は文に書く単位 (Plain))
	double PolarTheta(const NoteTransform& value) const;
	// 文に書く単位の値 (スクロールを AddSCROLL で割ったもの。読み込んだ値は掛けてある)
	NoteTransform Plain(const NoteTransform& value) const;
	// 命令の行 (#GRADATION の値の並びでないもの) を読んで、その値を value に入れる (Commands の逆)。
	// 知っている命令なら true で、touched に変えるまとまりの印を付ける。数式などが読めなければ FormulaError
	bool Read(const std::string& line, const Localization& lang, NoteTransform& value, NoteTransform::GroupMask& touched) const;
	// 拍子の書き方 (3/4 など)
	std::string MeasureText(double beat) const;
	// 命令に書く数 (小数 6 桁まで)
	static std::string Number(double value);
};

} // namespace tmg
