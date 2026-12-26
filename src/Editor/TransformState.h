#pragma once
#include "Platform.h"
#include "Chart/ChartData.h"
#include "Editor/ChartLines.h"
#include "Editor/ChartSourceMap.h"
#include "Editor/LineDiff.h"
#include "Editor/NoteEditing.h"
#include "Editor/NoteTransform.h"
#include <array>
#include <atomic>
#include <functional>
#include <map>
#include <thread>

namespace tmg {

// 譜面エディター: トランスフォーム (音符を画面の上で動かす) の状態 (ChartEditor が持つ)

// 音符の場所 (小節と、その小節の何文字目か。命令の行を足しても、譜面を読み直しても変わらない)
class TransformKey {
public:
	int barline = 0; // 小節 (小節線の番号)
	int slot = 0;    // その小節の何文字目か
	auto operator<=>(const TransformKey&) const = default; // (文の順)
};

// 選んだ・値を変えた音符 1 つ
class TransformEntry {
public:
	TransformKey key;
	int note = -1;        // 動かす前の譜面の音符の番号 (読み直したら探し直す)
	int live = -1;        // 今ゲームに出ている譜面の音符の番号 (動かしている値の譜面を映しているときは、その譜面の)
	char type = '0';
	bool barline = false; // 小節線が付いている (頭の音符か、小節線だけ)
	bool head = false;    // 小節の頭
	double time = 0;      // 音符の時刻 (譜面の時刻)
	double bpm = 0;
	NoteTransform loaded;  // 譜面に書いてある値
	NoteTransform shown;   // 変えなければこうなる値 (書いてある値か、前の音符で変えた値が続いてきたもの)
	NoteTransform desired; // 変えた値 (書くのは「適用」のとき。変えていないまとまりは shown と同じ)
	double liveTime = 0;   // 今ゲームに出ている譜面での時刻 (BPM・#DELAY を変えていると、動かす前と違う)
	std::vector<std::string> extra; // 足す命令 (値として持っていない命令。#DELAY など)
	NoteTransform::GroupMask locked{}; // GRADATION で変わるまとまり (区間の中の音符。値は GRADATION のキーで変える)
	NoteTransform::GroupMask pinned{}; // 値を決めたまとまり (shown と同じ値でも、前の音符の値が続かないように書く)
	NoteTransform::GroupMask forced{}; // 値が変わらなくても命令を書くまとまり (Lerp の最初の音符)
	NoteTransform::GroupMask lerped{}; // Lerp の終わりの値を入れたまとまり (入れない設定で掛け直したら、元に戻す)
	std::vector<std::string> lerpedExtra; // Lerp の終わりの値として足した命令の名前
	// 変えたまとまりか (変えていないまとまりは、前の音符の値が続けば、それに従う)
	bool Edited(NoteTransform::Group group) const { return pinned[(size_t)group] || !shown.Same(group, desired); }
	// 変えたか・書いてある値と違うか
	bool Touched() const;
	bool Changed() const;
	// まとまりを元に戻す・全部を書いてある値に戻す
	void Revert(NoteTransform::Group group);
	void Reset();
	// 変えていないまとまりを、変えなければこうなる値に合わせる
	void Follow(const NoteTransform& value);
	bool OnlyBarline() const { return !(type >= '1' && type <= '9'); }
};

// 時刻で変わる動き (#GRADATION) 1 つ
class GradationEdit {
public:
	TransformKey first, last;   // 始め・終わりの音符
	int firstNote = -1, lastNote = -1;
	double firstTime = 0;
	double bpm = 0;
	bool fromChart = false;     // 譜面に書いてあったものを読んだ
	bool hasEnd = false;        //   その #GRADATION(End) がある
	bool approximate = false;   //   値の数が命令ごとに違ったので、キーの値を見積もった
	bool enabled = true;        // (false なら、書いてあったものを消す。新しいものなら書かない)
	bool polar = false;         // スクロールを極座標で書く (読んだものは書いてあった形、新しいものは作ったときの「書く形」。GRADATION ごとに持つ)
	double polarDiv = 360;      //   その分割数
	GradationSetting setting;
	std::vector<NoteTransform> keys;
	// 読んだときのもの
	GradationSetting loadedSetting;
	std::vector<NoteTransform> loadedKeys;
	TransformKey loadedLast;
	// 極座標で書く半径と角度の並び (書いてあったもの。キーを足す・消すと、演奏の動きが変わらないように、並びにも同じ所で足す・消す) と、
	// それに対応するキー (この後に値を変えたキーは、値から計算し直す: TransformWriter::PolarOf)
	PolarSeries polarSeries;
	std::vector<NoteTransform> polarKeys;

	bool Changed() const;
	// キー k の時刻 (譜面の時刻)
	double KeyTime(size_t k) const { return firstTime - setting.offsetSec + setting.motionSec * (k < setting.times.size() ? setting.times[k] : 0); }
	// 時刻 at の値 (キーの間を、進み方と曲線で補う)
	NoteTransform ValueAt(double at) const;
	bool Moving(NoteTransform::Group group) const; // キーで値が変わるまとまりか
};

// 変えている値の全部 (元に戻す・やり直すの 1 つ分)
class TransformDraft {
public:
	std::map<TransformKey, TransformEntry> entries; // 選んでいる音符と、値を変えた音符
	std::vector<GradationEdit> grads;
	NoteTransform::GroupMask carryFlip{};  // 後ろの音符にも続けるかを、設定 (TransformSettings::carryAll) と逆にするまとまり
	// 音符の無い文字 ('0') の前に書く命令 (Lerp で、#BPMCHANGE のような音符の時刻を変える命令を、間の時間も少しずつ変わるように)
	std::map<TransformKey, std::vector<std::string>> slotExtra;
	bool HasChanges() const;
	bool SameValues(const TransformDraft& other) const; // 変えた値が同じか (選んでいるだけの音符は見ない)
	void RestoreValues(const TransformDraft& start);    // 変えた値を start のものに戻す (start に無い音符はそのまま)
};

// 変えている値を書いたときの文 (変えるたびに作り直す)
class TransformOutput {
public:
	int version = -1;
	NoteEditing::Error error = NoteEditing::Error::NothingToDo;
	NoteEditing::Edit edit;
	std::vector<std::string> lines; // 書いた後の文 (error が None のとき)
	std::vector<LineDiff::Row> diff;
	int notes = 0;                  // 命令を書く音符の数
};

// 変えている値の譜面 (書いた後の文を裏で読んだもの) を、ゲームの譜面と入れ替えて映す。
// 入れ替えるのは PlayingScene (譜面制作モードで止めているとき)
class TransformPreview {
public:
	// 裏で読んでいるもの
	std::thread worker;
	std::atomic<bool> done = false;
	int jobVersion = -1, jobSerial = -1;
	bool jobOk = false;
	std::string jobError;
	ChartData jobChart;
	ChartLines jobSource;    // その文 (#INCLUDE を展開した行)
	ChartSourceMap jobMap;
	// 入れ替え
	bool ready = false;      // jobChart と入れ替えるのを待っている
	bool restore = false;    // 元の譜面に戻すのを待っている
	// 入れ替えた後
	bool active = false;     // ゲームに出ているのは、変えている値の譜面
	int version = -1;        //   その版 (TransformState::version)
	ChartData base;          //   入れ替える前の譜面
	ChartLines source;       //   出ている譜面の文 (#INCLUDE を展開した行) と、その対応
	ChartSourceMap map;
	int failedVersion = -1;  // 読めなかった版と、その理由
	std::string error;
	int serial = 0;          // ゲームが譜面を読み込んだ回数 (裏で読んだものが、前の譜面のものなら捨てる)

	// 変えている値の譜面は、もうゲームに出ていない (元の譜面に戻した・ゲームが読み直した・書いた)
	void Clear() {
		ready = restore = active = false;
		version = -1;
		base = ChartData();
		source = ChartLines();
		map.Clear();
	}
};

// 道具
enum class TransformTool { Select, Move, Scroll, Rotate, Scale, Color, Count };
// いくつか選んでいるときの、値の変え方 (同じ値にする・今の値に足す・始めから終わりへ少しずつ)
enum class TransformCombine { Same, Add, Lerp, Count };
// 操作の起点
enum class TransformPivot { Primary, Center, Judge, Each, Custom, Count };

// 値 1 つの読み書き (数。無ければ nullopt)
class TransformField {
public:
	std::function<std::optional<double>(const NoteTransform&)> get;
	std::function<void(NoteTransform&, double)> set;
	// 音符によって読み書きの仕方が違う値 (この時刻の位置など) は、こちら (entry: その値を持つ音符)
	std::function<std::optional<double>(const NoteTransform&, const TransformEntry&)> getAt;
	std::function<void(NoteTransform&, double, const TransformEntry&)> setAt;
	std::optional<double> Get(const NoteTransform& v, const TransformEntry* entry) const { return getAt ? (entry != nullptr ? getAt(v, *entry) : std::nullopt) : get(v); }
	void Set(NoteTransform& v, double value, const TransformEntry* entry) const {
		if (!setAt) { set(v, value); }
		else if (entry != nullptr) { setAt(v, value, *entry); }
	}
	NoteTransform::Group group = NoteTransform::Group::Count; // まとまり (GRADATION で変えられない値は、GRADATION を動かしているときも音符ごとに変える)
	static TransformField Make(std::function<std::optional<double>(const NoteTransform&)> get, std::function<void(NoteTransform&, double)> set) {
		TransformField field;
		field.get = std::move(get);
		field.set = std::move(set);
		return field;
	}
	// 拍子 (小節の頭の音符・小節線だけ)
	static TransformField Measure() {
		TransformField field = Of(&NoteTransform::beat);
		field.setAt = [](NoteTransform& v, double value, const TransformEntry& entry) {
			if (entry.head && value > 0) { v.beat = value; }
		};
		return field;
	}
	static TransformField Of(double NoteTransform::* field) {
		return Make([field](const NoteTransform& v) -> std::optional<double> { return v.*field; }, [field](NoteTransform& v, double value) { v.*field = value; });
	}
	// スクロールの速さ (半径。向きはそのまま) と、向き (速さはそのまま。1 回転を div 等分した数。右から来るのが 0、反時計回りが正)
	static TransformField ScrollRadius() {
		return Make([](const NoteTransform& v) -> std::optional<double> { return std::hypot(v.scrollX, v.scrollY); }, [](NoteTransform& v, double value) {
			const double radius = std::hypot(v.scrollX, v.scrollY);
			const double x = radius > 0 ? v.scrollX / radius : 1, y = radius > 0 ? v.scrollY / radius : 0;
			v.scrollX = x * value;
			v.scrollY = y * value;
		});
	}
	static TransformField ScrollDirection(double div) {
		const double unit = 2 * std::numbers::pi / (div > 0 ? div : 360);
		return Make([unit](const NoteTransform& v) -> std::optional<double> { return std::atan2(0.0 - v.scrollY, v.scrollX) / unit; }, [unit](NoteTransform& v, double value) {
			const double radius = std::hypot(v.scrollX, v.scrollY);
			v.scrollX = radius * std::cos(value * unit);
			v.scrollY = -radius * std::sin(value * unit);
		});
	}
};

// トランスフォームの設定 (editor_layout.ini に残す)
class TransformSettings {
public:
	bool gameScreen = false;       // ゲームの画面 (背景なども) を映す (false ならノーツだけ)
	double positionSnap = 10;      // 座標の刻み (px。0 なら合わせない)
	int grid = 0;                  // 座標の刻みの原点 (0: 判定枠・1: 画面の左上・2: 画面の真ん中・3: 操作の起点)
	double scrollSnap = 0.1;       // スクロールの刻み (複素数の実部・虚部)
	double radiusSnap = 0.1;       // 極座標の半径の刻み
	double angleSnap = 15;         // 角度の刻み (度)
	double sizeSnap = 0.1;         // 大きさの刻み
	double timeSnap = 0.1;         // 秒数の刻み (秒)
	bool timeByMeasure = false;    // 秒数を、1 小節の何分のいくつかに合わせて、式で書く
	double timeBpm = 0;            // その BPM (0 なら音符の BPM)
	int timeDivision = 16;         // 1 小節の分割数
	bool polar = false;            // スクロールを極座標で書く
	double polarDiv = 360;         // その分割数
	bool lerpEnd = false;          // Lerp: 選んだものの次の音符に、終わりの値の命令も書く
	bool lerpOpen = false;         // 「命令を少しずつ変える」の欄を開いているか
	bool scrollByPosition = true;  // 向きの道具: この時刻の位置で決める (false なら、向きと速さで決める)
	double leadSec = 1;            // 向きの矢印: 判定の何秒前にいる位置か
	bool rotatePosition = true;    // 回すとき、起点のまわりに判定の位置も回す
	bool rotateScroll = false;     // 回すとき、スクロールの向きも回す
	bool scalePosition = true;     // 大きさを変えるとき、起点からの判定の位置も変える
	bool spanByTime = false;       // 見える区間をそろえるとき、判定からの秒数ではなく、時刻をそろえる
	GradationEase lerpEase;        // 始めから終わりへ変えるときの、進み方と曲線 (作った曲線 (#CURVE) は、次に開いたときには残さない)
	bool lerpByTime = true;        // 音符の時刻で割り振る (false なら順番で等しく)
	bool carryAll = true;          // 後ろの音符にも続ける (まとまりごとに逆にもできる)
	bool confirmDiff = false;      // 適用の前に、書く行を確かめる窓を出す
	bool livePreview = true;       // 変えている値を、すぐゲームに映す
	double frameRate = 60;         // コマ送りの 1 コマ (1 / これ 秒)
	double nearbyRadius = 60;      // 近くのものを探す半径 (px)
	TransformTool tool = TransformTool::Select;
	TransformCombine combine = TransformCombine::Same;
	TransformPivot pivot = TransformPivot::Primary;
	double pivotX = 0, pivotY = 0; // 好きな位置 (判定枠から。px)

	std::string Write() const;                        // "名前=値" の行を並べる
	void Read(std::string_view name, double value);
};

// つまんでいるもの (後ろの段は、時間軸の帯)
enum class TransformDrag {
	None, Box, MoveX, MoveY, MoveFree, ScrollX, ScrollY, ScrollBody, ScrollTip, RotateRing, ScaleCorner, BarLength, BarWidth, Jpos, Pivot, MoveGroup,
	Delay, Appear, Motion, Vanish, SpanAll, Key, KeysAll,
};

// 譜面 1 つ分の作業 (選んでいる音符・変えている値)。別の譜面に移ったら、まるごと作り直す (ChartEditor::ForgetPreviousChart):
// 前の譜面で選んでいた・変えていた音符を、新しい譜面の同じ位置の音符に当てはめて書かないように
class TransformEdits {
public:
	std::vector<TransformKey> picks; // 選んでいる音符 (最後のものが、値を出す・つまむ音符)
	TransformDraft draft;            // 変えている値
	int activeGrad = -1;             // 選んでいる音符の GRADATION (draft.grads の番号。無ければ -1)
	int editKey = 0;                 // 動かすキー
	double addKeyAt = 0.5;           // 「足す位置」の欄 (掛ける秒数を 1 とした割合)
	std::vector<std::string> mismatches; // 書いても、決めた値と違う値になるところ
	bool dropEdits = false;          // 次に読み直したら、変えている値を捨てる (適用した)
	// 戻す・やり直す
	std::vector<TransformDraft> undo, redo;
	TransformDraft committed;
	// つまむ
	TransformDrag drag = TransformDrag::None;
	TransformDraft dragStart;        // つまみ始めたときの値
	double dragX = 0, dragY = 0;     // つまみ始めた位置 (ゲームの座標。時間軸の帯では dragX が時刻)
	double bandMenuTime = 0;         // 時間軸の帯の GRADATION のメニューを開いた時刻
	double dragValue = 0;            // つまみ始めたときの値 (角度・半径など)
	double dragStartX = 0, dragStartY = 0; // つまみ始めたときの、最後に選んだ音符の位置 (ゲームの座標)
	float pressX = 0, pressY = 0;    // 押した位置 (パネルの座標)
	int pressNote = -1;              // 押したところの音符 (live の番号)
	bool grabPending = false;        // 押したまま動かして選んだ音符を、次のフレームからつまむ
	bool pressed = false;            // 左ボタンを押している (まだ、つまむか選ぶか決めていない)
	int dragKey = -1;                // つまんでいるキー
	int hoverLive = -1;              // 近くのものの一覧でマウスを乗せている音符 (live の番号)
	// 命令を少しずつ変える (プロパティの欄)
	bool lerpApplied = false;        // 変えた (進み方などを変えたら、変え直す)
	std::vector<TransformKey> lerpPicks; //   そのとき選んでいた音符

	bool HasChanges() const { return draft.HasChanges(); }
};

class TransformState : public TransformEdits {
public:
	TransformSettings settings;
	int version = 0;                 // draft (と書き方) を変えるたびに増える
	int committedVersion = 0;        // committed の版
	std::string writeKey;            // 書き方の設定 (変わったら version を増やす)
	int gradField = 0;               // グラフに出す値 (kGradFields の番号)
	TransformOutput output;
	TransformPreview preview;
	int mapGeneration = -1;          // 音符を探したときの mapGeneration_
	float lastClickX = -1e9f, lastClickY = -1e9f; // 前にクリックした位置 (重なっているものを順に選ぶ)
	// 画面
	double zoom = 0;                 // 倍率 (0 なら全体が入る大きさ)
	double centerX = 0, centerY = 0; // パネルの真ん中に出す、ゲームの画面の座標
	bool focused = false;            // パネル (トランスフォーム・プロパティなど) が入力を受けている (前のフレーム)
	bool focusedNow = false;         //   (このフレーム。パネルが描くときに決める)
	bool confirmOpen = false;        // 書く行を確かめる窓を開く
	// プロパティの欄
	std::string fieldId, fieldText;  // 入力している途中の文
	TransformDraft fieldStart;       // 名前をドラッグして値を変え始めたときの値
	double fieldDragValue = 0;
	// Lerp の窓 (始めの値・終わりの値)
	bool lerpOpen = false;
	std::string lerpLabel;
	TransformField lerpField;
	double lerpFrom = 0, lerpTo = 0;
	// 命令を少しずつ変える (プロパティの欄)
	std::string lerpText;            // ひな形 (1 行に 1 つの命令)
	std::string lerpError;           // 読めなかった理由
};

} // namespace tmg
