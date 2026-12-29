#pragma once
#include <array>
#include <functional>
#include <optional>
#include <span>
#include <vector>

namespace tmg {

class Spectrogram;

// 曲の時間ごとの BPM の見当 (譜面エディターの「BPM 推定」のパネル)
//
// スペクトログラムの立ち上がりの強さ (Spectrogram::strength) から:
//   - 強さから、前後 SmoothSec (±0.1 秒) の平均を引いたもの (0 未満は 0) を、拍の手がかりにする
//   - StepSec (0.1 秒) ごとに、前後 WindowSec / 2 (±3 秒) の手がかりの自己相関 (ずらして重ねたときの合い方) を、
//     MinBpm〜MaxBpm (60〜300) の 1 拍の長さのずらし方で求める
//   - 自己相関の山 (前後より大きいところ) を候補にし、放物線で列より細かく 1 拍の長さを決める
//   - 候補ごとに、窓の中に 1 拍と 16 分音符 (1 拍の 1/4) のマス目を置き、マス目の上の手がかりの平均 ÷ 窓全体の平均 (乗り方) を、
//     マス目をずらす位置のうち一番乗るところで求める (手がかりは前後 1 列の大きい方で見る。窓全体の平均も同じに)。
//     1 拍か 16 分のどちらかの乗り方が MinAlignment (1.3) より小さい・16 分のマス目の上 ÷ マス目の間 (半分ずらした位置) が
//     MinContrast (2.0) より小さい候補は、リズムが合わないので捨てる
//   - 音符の長さの聞き分け: 窓の中の音の頭 (手がかりの山。前後の列から放物線で、列より細かい時刻) の、隣どうしの間隔を、
//     候補の 1 拍の長さで割って、音符の長さ (NoteValues: 1 小節・2 分・付点 4 分・4 分・付点 8 分・8 分・3 連符 (12 分)・16 分・
//     6 連符 (24 分)・32 分) のどれかに当てはめる (長さの NoteTolerance (8%) か MinNoteTolerance (0.02 拍) の大きい方の中で一番近いもの)。
//     山の大きさで重みを付けて、それぞれの音符の長さで説明できた割合 (shares) と、よく使われる音符ほど重みの高い説明のつき方 (rhythm。0〜1) を出す
//     (間違った BPM では、16 分が 3 連符に見えたり、8 分が説明できない長さになったりして、説明のつき方が下がる)
//   - 選び方 (目安が無いとき): 学習したモデル (TempoModel.h。tools/TrainTempoModel.py が、いくつもの曲の譜面の BPM を正解にして学習した重み) の点
//     (候補の特徴 (自己相関・マス目の乗り方・説明のつき方・捨てたか・BPM の高さ・音符の長さの割合など) の重み付きの和) の一番大きいものを選ぶ。
//     捨てた候補も、捨てたことを特徴の 1 つにして比べる (速い曲では、正しい BPM の 16 分のマス目が細かすぎて捨てられやすいため)
//   - 選び方 (目安があるとき): 捨てなかった候補から、自己相関 × 好みの重み × 説明のつき方 の一番大きいもの (規則)。
//     規則の好みの重みは、PreferredBpm (150) から離れる (対数で) ほど少し下げる (特徴の書き出しで、学習と比べるのにも使う)
//   - 詰める: 窓の中の音の頭を、選んだ長さの 16 分のマス目に当てはめ、山の大きさで重みを付けた最小二乗で、マス目の間隔を決め直す
//     (2 回。マス目から 1/4 以上離れた山は使わない。列の刻み (11.6ms) より細かく決まる)
//   - 確からしさ: その合い方 ÷ ずらさないときの合い方 (0〜1)
// 目安の BPM (guide。曲の時刻 → おおよその BPM。0 以下なら目安なし) を与えると:
//   - 候補を目安の前後 GuideRange (±15%) だけにし (倍・半分などを取り違えない)、好みの重みも目安を真ん中に GuideOctaves (0.1 オクターブ) の幅にする
//     (60〜300 の外の BPM も探せる)。合う候補が無ければ、目安の半分・倍の前後でも探し、見つけた BPM を目安の側にそろえる
//     (譜面は 330 で、音は 165 で刻んでいる、など)
// ノーツ (notes。譜面の叩く音符の、曲の時刻と拍の位置) を与えると、窓の中に、窓の真ん中の区間 (BPM が変わらず #DELAY も無いところ。真ん中より前の最後のノーツの区間) の
// ノーツが MinAnchorNotes (8) 個以上ある窓では、ノーツに合わせて測る:
//   - ノーツから使うのは「何拍目か」(拍の位置) だけで、時刻は音の頭から測る (譜面の BPM が違っていれば、音の BPM が出る。倍・半分を取り違えない)。
//     区間ごとにするのは、BPM が大きく変わるところ (倍にするなど) をまたいで 1 つの速さで当てはめると、両側が混ざるため
//   - 合わせ方: ノーツの譜面の時刻を、窓の真ん中を中心に伸び縮み (±AnchorStretch) ・ずらし して、ノーツの上の手がかりの和が一番大きいところを探す。
//     譜面はおおよそ合っているはずなので、ずらしはまず ±2 × AnchorTolerance で探し、音の頭が足りなければ ±半拍まで広げる
//     (ずらしの少ないほうを少し好む)。前の窓が同じ区間で測れていれば、そのずらしの前後を探す (譜面の BPM が少しずれていて、
//     ノーツが音から少しずつ離れていくところでも、たどっていける。0 の前後も探して良いほうを選ぶのも試したが、ずれていく譜面で 16 分ずれた合わせ方に戻ってしまった。
//     そのかわり、譜面が合っていても、たどるうちに 16 分ずれた合わせ方へ流れていく窓が少しある (譜面が合っている 19 曲で 5%))
//   - そこから前後 AnchorTolerance (35ms) と 1/8 拍の小さい方の中の、一番近い手がかりの山 (窓の手がかりの平均より大きいもの) を、ノーツごとの音の頭にし、
//     音の頭の時刻 = 切片 + 拍の位置 × 1 拍の長さ を、山の大きさで重みを付けた最小二乗で決める (ずれの大きいもの (重み付きの RMS の 3 倍) を除いてもう一度)。
//     BPM = 60 ÷ 1 拍の長さ
//   - 音の頭が見つかったノーツが MinAnchorHit (70%) より少ない・見つかったノーツが MinAnchorBeats (2 拍) と MinAnchorSpanSec (2 秒。窓の 1/3) に
//     わたらない窓 (曲の頭・休みの前後など、窓の一部にしかノーツが無いところ) は、音だけの見当にする
//   - 確からしさは、音の頭が見つかったノーツの割合
// 曲全体の見当: 確からしさで重みを付けた、見当の中央値
// 逆畳み込み (sharp): 窓ごとの見当は、窓 (前後 WindowSec / 2) の中で均したものなので、BPM が変わるところでは、
//   窓の長さだけなだらかになる (窓の長さで結果が変わる)。そこで、見当 (log2 BPM) を「窓の間隔ごとの本当の BPM に、窓の形を畳み込んだもの」と見て、
//   Σ 確からしさ × |畳み込んだもの − 見当| + SharpenWeight ÷ StepSec × Σ |隣どうしの差| を一番小さくする本当の BPM を求める
//   (全変動を小さくするので、段々の形になる。誤差は絶対値なので、飛び離れた見当に引っぱられにくい。0 の近く (HuberOctaves まで) だけ 2 乗にして、なめらかに)。
//   変化は、確からしさ × 秒 の和が SharpenWeight を越える見当に支えられていれば残る (点の間隔によらない)。
//   窓の形: 窓が間隔ごとの受け持ちを覆う割合 (箱) × 受け持ちの音の強さ (手がかりの 2 乗の和)。窓の中では、音の大きいところほど見当に効くため
//   (静かなところから大きい音に変わると、見当は早めに大きい音の側の値になる)。
//   解き方は ADMM (交互方向乗数法。SharpenIterations 回)。解く前に、見当のオクターブを前の点にそろえ (倍・半分の取り違えで段ができないように。
//   位相の展開と同じ)、解いた後に、まとまりごとに戻す (まとまりの中の点のオクターブの多数決)。
//   求めた BPM の隣どうしの差 (ChangeOctaves より大きいものを変化とみる) で、間隔を、平ら・段 (StepMergeSec より短く続く変化。
//   2 つ以上続くものは、間の点を近い方の側に寄せて 1 つの段に)・坂 (それより長く続く変化: なだらかな変化) に分け、
//   平らな間隔でつながった区間は、区間の中の窓の中が平らな点 (無ければ区間の全部の点) の見当の、重み付きの中央値にする (窓の中の見当の範囲に収める)。
//   なだらかな変化は見当のまま: 坂の中と、同じ向きの段が RampGapSec より近くに続くところ (なだらかな変化 (リタルダンドなど) を段々に分けたもの。
//   窓より細かい段々は分けられない) の最初の段から最後の段まで
// ノーツとのずれの線 (drift): ノーツに合わせて測った点の、ノーツと音の頭のずれ (noteOffset) を、曲の頭から終わりまでの 1 本の線として見る。
//   譜面の BPM が音とわずかに違うと、ずれは時間とともに同じ割合で増えていくので、線の傾きが、譜面の BPM の誤差そのものになる
//   (窓ごとの BPM では見分けられない、0.01% ほどの誤差まで分かる)。
//   - 点の一部は、16 分音符 1 つ分ずれた所へ合ってしまう。最小二乗では引っぱられるので、前後 DriftNear (6ms) にいちばん多くの点が乗る線を探し、
//     乗った点だけで当てはめ直す
//   - 点の DriftFit (7 割) 以上が乗り、乗った点が曲の DriftSpread (7 割) 以上に広がり、曲の DriftCover (35%) 以上を点が覆うときだけ出す
//     (確かめ: 手元の 133 曲で、譜面の BPM をわざと 0.02〜0.1% ずらすと、約半分の曲で出て、傾きの変わり方の誤差は 95% が 0.003% 以内)
//   - 頭のずれには、音の頭の鋭さによる曲ごとの偏り (およそ −20〜+25ms) があるので、OFFSET の正しさは言えない
// 窓ごとに、2 番目の候補 (倍・半分など、選んだものと RunnerUpGap (3%) 以上違うもので点の一番高いもの) の BPM も覚える
// 音の頭から拍を推し量る目安で、譜面の BPM を決めるものではない
class TempoEstimate {
public:
	static inline constexpr double WindowSec = 6;
	static inline constexpr double StepSec = 0.1;
	static inline constexpr double SmoothSec = 0.1;
	static inline constexpr double MinBpm = 60;
	static inline constexpr double MaxBpm = 300;
	static inline constexpr double PreferredBpm = 150;
	static inline constexpr double PriorOctaves = 1.2; // (好みの重みの幅。オクターブ)
	static inline constexpr double MinAlignment = 1.3; // (これより乗らない候補は捨てる)
	static inline constexpr double MinContrast = 2.0;  // (16 分のマス目の上 ÷ マス目の間 がこれより小さい候補は捨てる)
	static inline constexpr double GuideRange = 1.15;  // (目安があるときに探す範囲: 目安 ÷ これ 〜 目安 × これ)
	static inline constexpr double GuideOctaves = 0.1; // (目安があるときの好みの重みの幅)
	static inline constexpr double PeakRatio = 2.0;    // (音の頭にする山: 窓の手がかりの平均のこの倍より大きいもの)
	static inline constexpr double NoteTolerance = 0.08;     // (音符の長さに当てはめる幅: 長さのこの割合)
	static inline constexpr double MinNoteTolerance = 0.02;  // (… か、この拍の大きい方)
	static inline constexpr double MaxNoteBeats = 4.5;       // (これより長い間隔は数えない: 音の切れ目)
	static inline constexpr double RunnerUpGap = 0.03;       // (2 番目の候補: 選んだ BPM とこの割合以上違うもの)
	static inline constexpr double SharpenWeight = 0.6;      // (逆畳み込み: 変化の重さ。確からしさ × 秒 の和がこれを越える見当に支えられた変化だけ残す)
	static inline constexpr double HuberOctaves = 0.002;     // (逆畳み込み: 誤差をここまでは 2 乗 (なめらかに)、その先は絶対値で数える)
	static inline constexpr int SharpenIterations = 800;     // (逆畳み込みを解く回数)
	static inline constexpr double ChangeOctaves = 0.0001;   // (逆畳み込みで、これより大きい隣どうしの差を変化とみる)
	static inline constexpr double StepMergeSec = 0.6;       // (これより短く続く変化は、1 つの段にまとめる。長いものは坂)
	static inline constexpr double RampGapSec = 9;           // (同じ向きの段がこれより近くに続けば、なだらかな変化として見当のままにする (窓の 1.5 倍))
	static inline constexpr int MinAnchorNotes = 8;          // (ノーツに合わせて測る: 窓の中にこれだけのノーツが要る)
	static inline constexpr double AnchorStretch = 0.05;     // (ノーツの時刻を伸び縮みして探す幅)
	static inline constexpr double AnchorTolerance = 0.035;  // (ノーツの音の頭を探す範囲: 前後これ (秒) と 1/8 拍の小さい方)
	static inline constexpr double MinAnchorHit = 0.7;       // (音の頭が見つかったノーツがこの割合より少なければ、音だけの見当にする)
	static inline constexpr double MinAnchorBeats = 2;       // (音の頭が見つかったノーツが、この拍数にわたらなければ、音だけの見当にする)
	static inline constexpr double MinAnchorSpanSec = WindowSec / 3; // (… この秒数にわたらなくても)

	static inline constexpr double DriftNear = 0.006;        // (ノーツとのずれの線: 線から前後これ (秒) の点を、乗ったとみなす)
	static inline constexpr double MaxDrift = 0.01;          // (… 傾きをここまで探す (譜面の BPM の誤差 1%))
	static inline constexpr double DriftFit = 0.7;           // (… 点のこの割合が乗らなければ出さない)
	static inline constexpr double DriftSpread = 0.7;        // (… 乗った点が、曲のこの割合に広がっていなければ出さない)
	static inline constexpr double DriftCover = 0.35;        // (… 点が曲のこの割合を覆わなければ出さない)
	static inline constexpr double MinDriftSec = 30;         // (… 曲 (最初のノーツから最後のノーツまで) がこれより短ければ出さない)

	// 聞き分ける音符の長さ
	class NoteValue {
	public:
		const char* name;  // (TrKey。出すときに訳す)
		double beats;      // 長さ (拍。4 分音符が 1)
		double weight;     // よく使われる度合い (0〜1。説明のつき方に掛ける)
	};
	static inline constexpr int NoteValueCount = 10;
	static std::span<const NoteValue> NoteValues();

	// 窓ごとの、候補の BPM 1 つ (特徴を書き出して学習するのにも使う)
	class Candidate {
	public:
		double bpm = 0;
		double period = 0;          // 1 拍の長さ (列)
		double correlation = 0;     // 自己相関 (ずらさないときとの比)
		double beatFit = 0, sixteenthFit = 0, contrast = 0; // マス目の乗り方
		double rhythm = 1;          // 音符の長さの説明のつき方 (0〜1。音の頭が少なくて分からなければ 1)
		std::array<float, NoteValueCount> shares{}; // 音の頭の間隔のうち、それぞれの音符の長さで説明できた割合
		int intervals = 0;          // 数えた間隔の数
		double prior = 0;           // 好みの重み
		bool rejected = false;      // リズムが合わないので捨てた
		double model = 0;           // 学習したモデルの点 (大きいほど正しそう)
		double score = 0;           // 選ぶときの点 (0 なら選ばない)
	};
	class Point {
	public:
		double time = 0;       // 曲の時刻 (秒。窓の真ん中)
		double bpm = 0;
		float confidence = 0;  // 確からしさ (0〜1)
		std::array<float, NoteValueCount> shares{}; // 選んだ候補での、音符の長さの割合 (聞き分けた結果)
		double runnerUp = 0;   // 2 番目に点の高い候補の BPM (選んだものと RunnerUpGap 以上違うもの。詰めていない。無ければ 0)
		double sharp = 0;      // 逆畳み込みで、窓で均す前に戻した BPM (平らな区間は、区間の見当の中央値)
		bool fromNotes = false; // ノーツに合わせて測った (bpm がそれ。confidence は音の頭が見つかったノーツの割合)
		double audioBpm = 0;   // 音だけの見当 (無ければ 0。fromNotes でなければ bpm と同じ)
		int noteCount = 0;     // 窓の中のノーツの数
		float noteHit = 0;     // そのうち音の頭が見つかった割合
		float noteOffset = 0;  // ノーツと音の頭のずれの中央値 (秒。音の頭 − ノーツ。正なら音が遅い)
	};
	// ノーツ 1 つ: 曲の時刻と、譜面の拍の位置 (4 分音符を 1 として数えた位置。#DELAY の間は数えない) と、区間の番号
	class NoteAnchor {
	public:
		double time = 0;
		double beat = 0;
		int segment = 0;  // (BPM が変わる・#DELAY・時刻が戻るところで変わる。同じ区間のノーツだけで測る)
	};
	// ノーツと音の頭のずれを、1 本の線として見たもの
	class Drift {
	public:
		double slope = 0;                      // 1 秒ごとに増えるずれ (秒) = 音の 1 拍の長さ ÷ 譜面の 1 拍の長さ − 1
		double from = 0, to = 0;               // 線の端の曲の時刻 (およそ最初・最後のノーツ)
		double offsetFrom = 0, offsetTo = 0;   // 端でのずれ (秒。正なら音が遅い)
		double fit = 0;                        // 線に乗った点の割合
		double BpmFactor() const { return 1 / (1 + slope); } // 譜面の BPM にこれを掛けると、音と同じ速さになる
	};
	// 点 (ノーツに合わせて測ったものだけを使う) に線を当てはめる。from・to: 最初・最後のノーツの時刻。1 本の線に乗らなければ nullopt
	static std::optional<Drift> MeasureDrift(std::span<const Point> points, double from, double to);

	std::vector<Point> points; // 時刻の順
	std::optional<Drift> drift; // ノーツとのずれの線 (ノーツを渡していない・線に乗らないときは無い)
	double overall = 0;        // 曲全体の見当 (無ければ 0)

	bool Empty() const { return points.empty(); }
	// guide: 曲の時刻 (秒) → 目安の BPM (0 以下なら目安なし。無ければ、どの時刻も目安なし)。
	// notes: ノーツ (時刻の順。空ならノーツは使わない)。
	// sink: 窓ごとの候補 (窓の真ん中の曲の時刻, 候補の並び) を受け取る (特徴を書き出すとき。無ければ呼ばない)
	using CandidateSink = std::function<void(double time, const std::vector<Candidate>&)>;
	static TempoEstimate Build(const Spectrogram& spectrum, const std::function<double(double)>& guide = {}, std::span<const NoteAnchor> notes = {}, const CandidateSink& sink = {});
};

} // namespace tmg
