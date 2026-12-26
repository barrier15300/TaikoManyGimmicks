#pragma once
#include "Platform.h"
#include "Chart/ChartTypes.h"

namespace tmg {

// ver0.6α 以前の「.tja に TMG 独自の命令を書いた譜面」を .tmg 形式の行に書き換える
//
// 旧 C# 版 TaikoManyGimmicks (Main.cs の譜面読み込み) が .tja の追加命令をどう解釈していたかを
// そのまま再現するように変換する。旧版は 1 行ずつ「今の値」(nowscroll, nowsize, ...) を書き換え、
// ノーツを置くたびにその値をノーツに写していたので、ここでも同じ「今の値」を持ちながら読む。
//
//   - 引数の読み方: 命令名を取り除き、先頭の空白を 1 つだけ除いて ' ' で区切る (空の要素も残す)。
//                   数値に読めない値は 0 (C# の float.TryParse と同じ)
//   - #SCROLL の複素数・極座標は、旧版と同じ計算で実部・虚部にしてから #SCROLL(実部, 虚部) にする
//   - #GRADATION start 秒 type1 type2
//       (変化前の値を設定する命令)   … 普通に設定され、その種類が「GRADATION 対象」になる
//     #GRADATION end
//       (変化後の値を設定する命令)   … 対象の種類なら変化後の値として覚える。対象外なら普通に設定
//     (次のノーツ)                   … このノーツの時刻の「秒」前から、このノーツの時刻までに変化する。
//                                       次に GRADATION が付いたノーツの手前まで効く
//     #GRADATION init                … ここで効果を止める。以降のノーツは変化前の値に戻る
//     旧版は範囲のノーツそれぞれの値に「変化後 - 変化前」を足していた (範囲のノーツの値がばらばらでも、それぞれが同じだけ変わる)。
//     .tmg の GRADATION は範囲を同じ値にそろえるので、範囲の途中で値の違うノーツが来たら、そこから
//     「そのノーツの値 → そのノーツの値 + 変化量」の GRADATION を同じ時間で掛け直す (時刻は旧版と同じ計算で求める)
//     を #GRADATION(Set, …) #SCROLL(前~後) … #GRADATION(Start) / #GRADATION(End) に書き換える
//   - 譜面分岐 (#N/#E/#M) で、旧版は SCROLL・BPM・MEASURE だけを分岐の開始時点に戻していた。
//     .tmg はすべての値を戻すので、旧版で戻らなかった値は命令を足して前の分岐の終わりの値に合わせる
class TjaToTmgConverter {
public:
	// ver0.6α 以前の TMG の命令 (今の .tja では読まない) の行か。1 行でもあれば、譜面を読む前に .tmg への変換が要る
	static bool IsOldTmgCommand(std::string_view line);
	// .tja の文 (元の行の並び。コメントも含めて渡す) を .tmg の文にする (改行は "\n"。コメントは残す)。
	// 昔の TMG の命令がある譜面は、旧版の動きに合わせる (時刻も、旧版の計算のずれまで)。無い譜面は、今の .tja と同じ動きのまま書き換える (PlainTjaConverter)。
	// 失敗時は nullopt を返し、ErrorLine() に元の行番号 (1 から) が入る
	std::optional<std::string> Convert(const std::vector<std::string_view>& rawLines);
	int ErrorLine() const { return errorLine_; }

private:
	// GRADATION で変化させられる値 (旧版の「今の値」)。scrolli は旧版の内部と同じく画面座標の y の向き
	// (下が正。譜面の虚部とは符号が逆) で持つ
	struct Values {
		double scroll = 1, scrolli = 0;
		double judgeSec = 0, judgeX = 0, judgeY = 0;
		double size = 1;
		// 小節線の太さ・長さ (旧版の既定のスキンの 2 × 130。旧版は #SIZE で変わらなかった)
		double barlineW = DefaultBarlineW, barlineH = DefaultBarlineH;
		double r = 255, g = 255, b = 255, a = 255;
		double angle = 0;
	};
	static constexpr double DefaultBarlineW = 2;
	static constexpr double DefaultBarlineH = 130;
	// GRADATION の対象の種類 (旧 nowgscrollflag など)
	enum Group { GroupScroll, GroupJudgeDelay, GroupSize, GroupColor, GroupAngle, GroupCount };
	// 1 つの命令が設定する値
	struct Assignment {
		Group group = GroupScroll;
		Values values;                                      // 設定後の値
		bool flags[(int)GradationParamType::Count]{};       // 変化後の値として使う値 (旧 nowgradation*flag)
	};
	struct GradationState {
		int state = 0;                  // 0: なし 4: start 後 2: end 後 3: init 後 (旧 nowgradationflag)
		double seconds = 0;
		int mode = 0;
		int curve = 0;
		bool group[GroupCount]{};       // start 側で設定した種類
		bool flags[(int)GradationParamType::Count]{};
		Values to;                      // 変化後の値
	};

	// 効いている GRADATION (旧版で、開始ノーツから次の開始ノーツ・init までの各ノーツに変化量を足していたもの)
	struct ActiveGradation {
		bool on = false;
		bool flags[(int)GradationParamType::Count]{};
		Values from;                    // 今書いている .tmg の範囲の変化前の値
		Values delta;                   // 変化量 (旧版の変化後 - 変化前)
		Values final;                   // 変化し終えたときの値 (旧版は範囲の全ノーツをこの値にしていた)
		double seconds = 0;
		int mode = 0;
		int curve = 0;
		double startTime = 0;           // 旧版の開始ノーツの時刻 (秒)
	};

	void ConvertLine(const std::string& line, std::vector<std::string>& out);
	// 普通の命令 (GRADATION の対象にならないもの)。対応しないものは nullopt
	std::optional<std::string> ConvertSimpleCommand(const std::string& line);
	// GRADATION の対象になる命令 (#SCROLL #JUDGEDELAY #SIZE #COLOR #ANGLE)。それ以外は nullopt
	std::optional<Assignment> ReadAssignment(const std::string& line) const;
	void ApplyAssignment(const Assignment& assignment, std::vector<std::string>& out);
	void ConvertGradationCommand(const std::string& line, std::vector<std::string>& out);
	void ConvertBranchCommand(char branch, std::vector<std::string>& out);
	// ノーツを置く直前: end 後なら GRADATION を書き出し、状態を戻す (旧版はノーツを置くたびに戻していた)
	void BeforeNote(std::vector<std::string>& out, double noteTime);
	// GRADATION を書き出す。from → from + delta へ、時刻 offset 秒前から seconds 秒で変化する
	void WriteGradation(const ActiveGradation& g, const Values& from, double offset, std::vector<std::string>& out);
	// 区切った直線で書く GRADATION (旧版の向き・終わりの値の飛び・.tmg と式の違うイージングを再現する)
	// jumps: 終わりに値・向きが飛ぶ (最後の区切りを 1 フレーム以内にする)
	void WriteSampledGradation(const ActiveGradation& g, const Values& from, double offset, bool jumps, std::vector<std::string>& out);
	// 向きが変わる・終わりに値が飛ぶ GRADATION を式で書く (イージングの値が 0〜1 を出ない曲線のとき。WriteGradation)
	void WriteFormulaGradation(const ActiveGradation& g, const Values& from, std::vector<std::string>& out);
	// 式の GRADATION で使う変数の名前 (イージングした進み。0〜1、変化し終えたちょうどそのときだけ 1)
	static inline constexpr const char* ProgressVariable = "gradE";
	static int SegmentsFor(const ActiveGradation& g, bool jumps);
	static double OldEaseRate(double x, int mode, int curve); // 旧版の GetEasingRate (type2 は 0 が直線)
	// 旧版と同じ時刻の進め方 (ノーツ 1 個 = 240 / BPM / 小節のノーツ数 × 拍子)。line はノーツ行
	void AdvanceTime(const std::string& line);
	int CountBarNotes() const; // 今の行から ',' までのノーツの数 (旧版と同じく '#' を含む行は飛ばす)

	static double* Slot(Values& values, GradationParamType param);
	static const double* Slot(const Values& values, GradationParamType param) { return Slot(const_cast<Values&>(values), param); }
	// 旧版の負のスクロールでの向きの補正 (ノーツの四隅を反転していた分を #ANGLE に足す)
	static bool Flipped(const Values& values);
	static double ShownAngle(const Values& values);
	// .tmg は小節線の太さ・長さに #SIZE を掛けるので、旧版と同じ大きさになるよう #SIZE で割った値を書く
	static std::string BarlineCommand(const Values& values);
	// 今の値を設定する .tmg の命令 (種類ごと)
	std::vector<std::string> CommandsFor(Group group, const Values& values) const;

	// ---- 旧版と同じ引数の読み方 ----
	static std::string OldArgument(const std::string& line, size_t nameLength);
	static std::vector<std::string> OldSplit(const std::string& text, char delimiter);
	static double TryFloat(const std::string& text);
	static std::optional<int> TryInt(const std::string& text);
	static double ParseFloat(const std::string& text); // 読めなければ例外 (C# の float.Parse)
	// 数を書くときに許す誤差 (値の大きさに対する割合。Number)
	static inline constexpr double NumberTolerance = 1e-10;
	// 旧版の時刻 (float) とのずれを #DELAY で直す最小の大きさ (秒)
	static inline constexpr double DriftThreshold = 1e-6;
	static std::string Number(double value);
	static std::string Range(double from, double to);

	static std::string EaseArguments(int mode, int curve); // "#GRADATION(Set, ..." の動き方・曲線 ("Out, Cubic" など)

	Values now_;
	Values branchBase_;
	int branchCount_ = 0;
	bool inBranch_ = false;
	GradationState gradation_;
	ActiveGradation active_;
	// 時刻 (旧版の nowabstime。秒)
	const std::vector<std::string>* lines_ = nullptr;
	int lineIndex_ = 0;
	double headerBpm_ = 120;
	double bpm_ = 120;
	double measure_ = 1;
	double time_ = 0;               // .tmg で読んだときの時刻 (秒。.tmg と同じ double の計算)
	// 旧版の時刻 (ミリ秒)。旧版は float で足していたので、.tmg (double) と少しずつずれる。
	// ずれた分はノーツ行の前に #DELAY を足して旧版の時刻に合わせる
	float oldMs_ = 0;
	float oldBpm_ = 120;
	float oldMeasure_ = 1;
	float branchOldMs_ = 0, branchOldBpm_ = 120, branchOldMeasure_ = 1;
	double branchTime_ = 0, branchBpm_ = 120, branchMeasure_ = 1;
	int barNotes_ = 0;
	bool inBar_ = false;
	bool lastGradationGroups_[GroupCount]{}; // 直前の GRADATION で変化させた種類 (init で戻す)
	bool started_ = false;
	bool progressDefined_ = false; // ProgressVariable を #VARIABLE(Define, …) したか (#START ごと)
	int errorLine_ = 0;
};

} // namespace tmg
