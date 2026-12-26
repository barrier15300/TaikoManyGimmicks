#pragma once
#include "Platform.h"
#include "Chart/ChartData.h"
#include "Chart/ChartInfo.h"
#include "Chart/ChartResult.h"
#include "App/ChartSetup.h"
#include "Chart/LoadProgress.h"
#include "Core/Clock.h"
#include "Config/GameConfig.h"
#include "Song/AudioFetcher.h"

namespace tmg {

class GameContext;
class Skin;

// 選曲 (またはドラッグ&ドロップ) された譜面を読み込み、演奏画面へ進める (旧 ChartLoadProcess)
//
//   1. (メイン) 演奏状態をリセットし、読む譜面を決める
//   2. (ワーカースレッド) ChartSource で譜面ファイルを読み (.tmg の #INCLUDE は、パーサーがその行に来たときに読む)、ChartInfoReader でヘッダと
//      コースの範囲を求め、TjaChartParser / TmgChartParser で選んだコースを読む。
//      ワーカーは専用の ChartData (work_) と設定のコピーだけを触り、ゲームの状態には触れない
//   3. (メイン) .tja に .tmg 専用命令があれば変換を確認 → TjaToTmgConverter で .tmg に書き換えてから 2 へ
//      エラーならダイアログを出して選曲画面へ (ダイアログはメインスレッドで出す)
//   4. (メイン) 読めた譜面を演奏状態と入れ替え、曲 (WAVE:) を別のスレッドで読み始める (Sound::LoadAsync)
//   5. (メイン) 曲を読み終えたら再生速度・音量を設定して演奏画面へ
// 1 と 3～5 は Update() を毎ティック呼んで進める。解析中も曲の読み込み中も、読み込み画面の描画とフェードは止まらない。
class ChartLoader {
public:
	explicit ChartLoader(GameContext& ctx) : ctx_(ctx) {}
	~ChartLoader();
	ChartLoader(const ChartLoader&) = delete;
	ChartLoader& operator=(const ChartLoader&) = delete;

	// 1 を行い、2 を始める
	void Start();
	// 毎ティック呼ぶ。画面を切り替えた (読み込みが終わった・やめた) ら true
	bool Update();
	// 解析中か、曲を読み終えるのを待っているか
	bool IsBusy() const { return phase_ != Phase::Idle; }
	// WAVEURL: の音源を取得中か (Esc で中止できる)
	bool IsFetching() const { return phase_ == Phase::FetchingSong; }
	const AudioFetcher& Fetcher() const { return fetcher_; }

	// 読み込み画面に出す「今何をしているか」の 1 行 (ヒープを使わずに書く)
	template<size_t N>
	void StatusText(FixedText<N>& text, const Localization& lang) const {
		if (phase_ == Phase::WaitingFix) {
			text.Append("%s", lang.Tr("読み込めませんでした。譜面エディターで直して保存すると、読み直します  [Esc で選曲画面へ]").c_str());
			return;
		}
		if (phase_ == Phase::FetchingSong) { fetcher_.StatusText(text, lang); }
		else { progress_.Describe(text, lang); }
		text.Append("  %s", lang.Format("[{0} 秒]", std::format("{:.1f}", elapsed_.Elapsed())).c_str());
		if (phase_ == Phase::Parsing) { text.Append("  %s", lang.Tr("[Esc で中止]").c_str()); }
	}
	// 進み具合 (0..1。分かる段階のときだけ)
	std::optional<double> Fraction() const {
		if (phase_ == Phase::FetchingSong) {
			const double percent = fetcher_.Progress();
			return percent >= 0 ? std::optional<double>(percent / 100) : std::nullopt;
		}
		return progress_.Fraction();
	}
	// 取得を止めて選曲画面へ戻る
	void CancelFetch();
	// 解析中なら止める (止まると選曲画面へ戻る。終わるまでは Update を呼び続ける)
	void CancelParse();
	bool IsParsing() const { return phase_ == Phase::Parsing; }
	// 読めなかった譜面を、譜面エディターで直すのを待っているか (Esc で選曲画面へ戻る: GiveUpFix)
	bool IsWaitingFix() const { return phase_ == Phase::WaitingFix; }
	void GiveUpFix();

	// 読んだ譜面の、ノーツの索引・描くノーツを選ぶ表・SE 音符の文字を作る。重い譜面では時間が掛かるので、演奏を始める前に済ませる
	// (読み込み画面の終わりと、譜面制作モードで譜面を差し替えたとき)
	static void PrepareNotes(GameContext& ctx);

private:
	enum class Phase {
		Idle,
		Parsing,      // ワーカースレッドで解析中
		FetchingSong, // WAVEURL: の音源を yt-dlp で取得している (キャッシュに無いとき)
		WaitingSong,  // 曲の非同期読み込みを待っている
		WaitingFix,   // 読めなかった譜面を、譜面エディターで直して保存するのを待っている (譜面制作モードでエディターを開いているとき)
	};

	// ワーカースレッドに渡すもの・返してもらうもの
	class ParseJob {
	public:
		// ---- 入力 (開始前にメインスレッドで決める) ----
		std::string path;
		bool fromDrag = false;
		int course = 0;
		ChartReadOptions options; // 読み方 (設定とスキンの寸法の写し。解析中に / コマンドで変えられても影響しない)
		unsigned int seed = 0;  // RandomRate・Math.random 用の乱数の種
		LoadProgress* progress = nullptr; // 進み具合を書く先

		// ---- 出力 ----
		enum class Outcome { Loaded, NeedsConversion, Failed };
		Outcome outcome = Outcome::Failed;
		ChartDiagnosis error;
		bool resetChartOnError = true;
		ChartInfo info;          // 曲の読み込み (WAVE: / SONGVOL: / SEVOL:) に使う
	};

	void ResetSession();
	// course / seed: 演奏データを書き出すために読み直すとき、演奏したときの値 (無ければ選んだコース・新しい乱数の種)
	void LaunchParse(const std::string& path, bool fromDrag, std::optional<int> course = std::nullopt, std::optional<unsigned int> seed = std::nullopt);
	void JoinWorker();
	// ワーカースレッドの本体。job と chart と lang (読むだけ) 以外には触れない
	static void Parse(ParseJob& job, const Localization& lang, ChartData& chart);
	static const CourseInfo* SelectCourse(const ChartInfo& info, int course, bool fromDrag);
	void OnParsed();
	bool ConfirmConversion(const std::string& path) const;
	// 失敗したら false (エラー表示と選曲画面への移動は済んでいる)
	bool ConvertToTmg(std::string& path, bool fromDrag);
	void AdoptParsedChart();
	void Finish(bool loaded);

	void AbortToSongSelect(bool resetChart);
	static void ShowError(const std::string& message);
	// 変換の失敗: message を出して選曲画面へ。いつも false (ConvertToTmg がそのまま返す)
	bool FailConversion(const std::string& message);

	GameContext& ctx_;
	Phase phase_ = Phase::Idle;

	std::thread worker_;
	std::atomic<bool> parsed_ = false; // ワーカーが終わった (job_ と work_ を読んでよい)
	ParseJob job_;
	ChartData work_;  // ワーカーが書き込む譜面。読み終えたら演奏状態 (session.chart) と入れ替える (領域は使い回す)

	std::string barlinePath_; // 引き継いだ小節の番号 (ChartData::BarlineIndex) の譜面
	ChartSetup::SongRequest song_;
	// 直すのを待っている譜面 (WaitingFix。読み直すときの引数)
	std::string fixPath_;
	bool fixFromDrag_ = false;
	std::optional<int> fixCourse_;
	unsigned int fixSeed_ = 0;
	bool fixResetChart_ = true;
	AudioFetcher fetcher_;
	LoadProgress progress_;
	Stopwatch elapsed_; // 読み込みを始めてからの時間
};

} // namespace tmg
