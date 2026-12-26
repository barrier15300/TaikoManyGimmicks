#include "App/ChartLoader.h"
#include "App/GameContext.h"
#include "App/SkinLoading.h"
#include "Chart/ChartSource.h"
#include "Chart/TjaChartParser.h"
#include "Chart/TjaToTmgConverter.h"
#include "Chart/TmgChartParser.h"
#include "Core/Dialog.h"
#include "Play/SeNotes.h"
#include "Util/Encoding.h"
#include "Util/NumberParse.h"
#include "Util/TextFileReader.h"

namespace tmg {

ChartLoader::~ChartLoader() {
	progress_.RequestCancel(); // 解析中に終了したとき: 止めてもらってから待つ (大きな譜面を読み終わるまで待たない)
	JoinWorker();
}

// ------------------------------------------------------------
// 流れ (メインスレッド)
// ------------------------------------------------------------

void ChartLoader::Start() {
	JoinWorker();
	phase_ = Phase::Idle;
	progress_.Reset();
	elapsed_.Start();
	ctx_.selection.choosingCourse = false;
	// 譜面制作モードで読み直すとき (Q・曲の終わり)、前に読んだ譜面がドロップしたものなら、そのパスとコースで読み直す。
	// ドロップした譜面は選曲画面の一覧に無く、読み込み待ちのパス (dragFilePath) は読み込みを始めたときに空にするので、
	// 一覧の選択から開くと別の譜面になる。読み直す前のリセットでパスが消えるので、先に取っておく
	const ChartData& previous = ctx_.session.chart;
	const bool reloadDropped = previous.ChartCreateMode && previous.SourceFromDrag && !previous.SourcePath.empty() && ctx_.dragFilePath.empty();
	const std::string reloadPath = reloadDropped ? previous.SourcePath : std::string();
	const int reloadCourse = previous.SourceCourse;
	if (!previous.SourcePath.empty()) { barlinePath_ = previous.SourcePath; }
	ResetSession();

	// 演奏データを書き出すために、演奏した譜面を同じコース・同じ乱数の種で読み直す
	if (auto reload = ctx_.record.TakeReload()) {
		ctx_.dragFilePath = "";
		LaunchParse(reload->path, reload->fromDrag, reload->course, reload->seed);
		return;
	}

	if (reloadDropped) {
		LaunchParse(reloadPath, true, reloadCourse);
		return;
	}

	const bool fromDrag = ctx_.dragFilePath != "";
	if (!fromDrag && ctx_.songs.Songs().empty()) {
		AbortToSongSelect(true);
		return;
	}
	const std::string path = fromDrag ? ctx_.dragFilePath : ctx_.songs.Songs()[ctx_.selection.songIndex].path;
	// ドロップされた譜面はドロップ時に決めたコース (Oni) で演奏する (TJA/TMG 共通)
	if (fromDrag) {
		ctx_.dragFilePath = "";
	}
	LaunchParse(path, fromDrag);
}

bool ChartLoader::Update() {
	switch (phase_) {
	case Phase::Idle:
		return false;

	case Phase::Parsing:
		if (!parsed_) { return false; }
		JoinWorker();
		phase_ = Phase::Idle;
		OnParsed();
		// 解析の結果、もう画面を切り替えた (エラー・キャンセル) か、曲を待ち始めた
		if (phase_ == Phase::Idle) { return true; }
		if (phase_ == Phase::WaitingSong) { return Update(); } // 曲がすでに読めていればそのまま進む
		return false;

	case Phase::FetchingSong:
		switch (fetcher_.GetState()) {
		case AudioFetcher::State::Succeeded:
			ChartSetup::LoadSong(ctx_.session.chart, fetcher_.ResultPath());
			progress_.Begin(LoadProgress::Stage::LoadingAudio);
			break;
		case AudioFetcher::State::Failed:
			// 取得できなかったときは、WAVE: のファイルが無いときと同じく曲なしで演奏する
			ShowError(ctx_.lang.Format("音源を取得できませんでした。曲なしで演奏します\n\n{0}\n{1}", song_.fetchUrl, fetcher_.Message()));
			progress_.Begin(LoadProgress::Stage::LoadingAudio);
			break;
		case AudioFetcher::State::Canceled:
			phase_ = Phase::Idle;
			AbortToSongSelect(true);
			return true;
		default:
			return false; // 取得中
		}
		phase_ = Phase::WaitingSong;
		return Update();

	case Phase::WaitingFix:
		// エディターを閉じた: 選曲画面へ。直して保存した: 読み直す
		if (!ctx_.editor.IsOpen()) {
			GiveUpFix();
			return true;
		}
		if (int course = 0; ctx_.editor.TakeCourseRequest(course)) { fixCourse_ = ctx_.selection.course = course; } // (難易度を選び直した)
		if (ctx_.editor.TakeRetryRequest()) { LaunchParse(fixPath_, fixFromDrag_, fixCourse_, fixSeed_); }
		return false;

	case Phase::WaitingSong:
		if (ChartSetup::SongLoading(ctx_.session.chart)) { return false; }
		phase_ = Phase::Idle;
		ChartSetup::FinishSong(ctx_.config, ctx_.skin, ctx_.session.chart, song_);
		Finish(true);
		return true;
	}
	return false;
}

void ChartLoader::LaunchParse(const std::string& path, bool fromDrag, std::optional<int> course, std::optional<unsigned int> seed) {
	// 読み込み画面の表示用 (読み込み画面はゲーム側の ChartData しか見ない)
	ChartData& cd = ctx_.session.chart;
	const bool isTja = ChartFormatOf(Encoding::ToPath(path)) == ChartFormat::Tja; // (.TJA も。大文字小文字は問わない)
	cd.Format = isTja ? ChartFormat::Tja : ChartFormat::Tmg;

	job_ = ParseJob();
	job_.path = path;
	job_.fromDrag = fromDrag;
	job_.course = course.value_or(ctx_.selection.course);
	// 演奏データを書き出すために読み直すときは、演奏したときと同じ種で読む (RandomRate などが同じ結果になる)
	job_.seed = seed.value_or((unsigned int)sys::Random(INT32_MAX));
	job_.progress = &progress_;
	// 再現環境: genre.ini のもの (無ければ設定のもの)。演奏データを書き出すために読み直すときは、演奏したときのもの (設定に入っている)
	const GameEnvironment environment = ctx_.record.OverridesSettings() ? ctx_.config.EnvironmentMode : ChartSetup::EnvironmentFor(ctx_.config, path);
	sys::Log("chart: load " + path + " (course " + std::to_string(job_.course) + (isTja ? std::string(", environment ") + GameConfig::EnvironmentName(environment) : std::string()) + ")");
	// 譜面が決めたスキン (SKIN:) に切り替える (無ければ設定のスキン)。読み込みのスレッドがスキンの寸法を読むので、その前に
	std::string skinProblem;
	ctx_.chartSkin = SkinLoading::OfChart(ctx_, path, skinProblem);
	if (ctx_.skin.FolderName() != SkinLoading::Wanted(ctx_)) { SkinLoading::Load(ctx_, SkinLoading::Wanted(ctx_), false); }
	if (!skinProblem.empty()) { sys::PostNotice(skinProblem, "Skin", sys::MessageKind::Warning); }
	job_.options = ChartSetup::ReadOptions(ctx_.config, ctx_.skin, environment);
	progress_.Begin(LoadProgress::Stage::ReadingFiles);
	work_.Reset();

	parsed_ = false;
	phase_ = Phase::Parsing;
	const Localization& lang = ctx_.lang; // (読むだけ。数式のエラーなどの文を訳す)
	worker_ = std::thread([this, &lang] {
		Parse(job_, lang, work_);
		parsed_ = true;
	});
}

void ChartLoader::CancelParse() {
	if (phase_ == Phase::Parsing) { progress_.RequestCancel(); }
}

void ChartLoader::CancelFetch() {
	if (phase_ != Phase::FetchingSong) { return; }
	fetcher_.Cancel(); // yt-dlp (と ffmpeg) を止める
	phase_ = Phase::Idle;
	AbortToSongSelect(true);
}

void ChartLoader::GiveUpFix() {
	if (phase_ != Phase::WaitingFix) { return; }
	phase_ = Phase::Idle;
	ctx_.editor.ClearLoadError();
	AbortToSongSelect(fixResetChart_);
}

void ChartLoader::JoinWorker() {
	if (worker_.joinable()) { worker_.join(); }
}

// 解析が終わった
void ChartLoader::OnParsed() {
	switch (job_.outcome) {
	case ParseJob::Outcome::Failed:
		// 途中で止めた (読み込み画面の Esc): 何も出さずに選曲画面へ
		if (job_.error.code == ChartError::Canceled) {
			sys::Log("chart: canceled");
			AbortToSongSelect(job_.resetChartOnError);
			return;
		}
		sys::Log("chart: error: " + job_.error.Describe(ctx_.lang));
		// 譜面制作モードで譜面エディターを開いているとき: ダイアログ (ゲームとエディターを止める) は出さず、エディターにエラーの行を示して、
		// 直して保存するのを待つ (保存したら読み直す。Esc で選曲画面へ)
		if (ctx_.config.ChartCreateMode && ctx_.editor.IsOpen()) {
			fixPath_ = job_.path;
			fixFromDrag_ = job_.fromDrag;
			fixCourse_ = job_.course;
			fixSeed_ = job_.seed;
			fixResetChart_ = job_.resetChartOnError;
			ctx_.editor.ReportLoadError(job_.error, job_.path, job_.course);
			phase_ = Phase::WaitingFix;
			return;
		}
		// 譜面を直して読み直せるように、再試行を選べる (同じ譜面・同じコースで読み直す。戻るなら選曲画面へ)
		if (Dialog::AskRetry(ctx_.lang.Format("{0}\n\n譜面を直したら「再試行」で読み直せます", job_.error.Describe(ctx_.lang)), "Error", ctx_.lang)) {
			// (乱数の種も同じにする: 演奏データの書き出しのための読み直しは、演奏したときの種でないと譜面が合わない)
			const std::string path = job_.path;
			LaunchParse(path, job_.fromDrag, job_.course, job_.seed);
			return;
		}
		AbortToSongSelect(job_.resetChartOnError);
		return;

	case ParseJob::Outcome::NeedsConversion: {
		std::string path = job_.path;
		if (!ConfirmConversion(path)) {
			Finish(false);
			return;
		}
		progress_.Begin(LoadProgress::Stage::ConvertingChart);
		if (!ConvertToTmg(path, job_.fromDrag)) { return; }
		LaunchParse(path, job_.fromDrag); // 変換した .tmg を読み直す
		return;
	}

	case ParseJob::Outcome::Loaded:
		AdoptParsedChart();
		song_ = ChartSetup::BeginSong(ctx_.config, ctx_.session.chart, job_.info, job_.path);
		if (!song_.fetchUrl.empty()) {
			fetcher_.Start(song_.fetchUrl, ctx_.config.YtDlpPath, ctx_.config.FfmpegPath, ctx_.lang);
			progress_.Begin(LoadProgress::Stage::FetchingAudio);
			phase_ = Phase::FetchingSong;
			return;
		}
		progress_.Begin(LoadProgress::Stage::LoadingAudio);
		phase_ = Phase::WaitingSong;
		return;
	}
}

namespace {

// 読み直しで引き継ぐ、曲 (と音量・ファイル) と表示している小節 (AdoptParsedChart・ResetSession)
struct SongCarry {
	SoundData song;
	std::string songPath;
	std::optional<FileIo::Stamp> songStamp;
	int songVolume255 = 255;
	int barlineIndex = 0;

	static SongCarry Take(ChartData& cd) {
		return SongCarry{ std::move(cd.Song), std::move(cd.SongPath), cd.SongStamp, cd.SongVolume255, cd.BarlineIndex };
	}
	void Restore(ChartData& cd) {
		cd.Song = std::move(song);
		cd.SongPath = std::move(songPath);
		cd.SongStamp = songStamp;
		cd.SongVolume255 = songVolume255;
		cd.BarlineIndex = barlineIndex;
	}
};

} // namespace

// 読めた譜面を演奏状態にする。曲 (ResetSession で残したもの) と表示位置を引き継ぐ
void ChartLoader::AdoptParsedChart() {
	ChartData& cd = ctx_.session.chart;
	SongCarry carry = SongCarry::Take(cd);
	const bool chartCreateMode = cd.ChartCreateMode;

	std::swap(cd, work_); // 配列はムーブで入れ替わるだけ (コピーしない)
	work_.Reset();        // 前の譜面の中身を捨てる (領域は次の読み込みで使い回す)

	carry.Restore(cd);
	if (ChartSource::PathKey(barlinePath_) != ChartSource::PathKey(job_.path)) { cd.BarlineIndex = 0; } // (別の譜面は、初めから)
	cd.ChartCreateMode = chartCreateMode;
	cd.SourcePath = job_.path;
	cd.SourceFromDrag = job_.fromDrag;
	cd.ParseSeed = job_.seed;
	cd.SourceCourse = job_.course;
}

// 前回の演奏状態を捨てる。曲は残す (やり直し・譜面制作モードの読み直しで、同じ曲ならそのまま使う。違えば ChartSetup::BeginSong が捨てる)。
// 譜面制作モードで再読み込みする場合は、題名と表示位置も引き継ぐ
void ChartLoader::ResetSession() {
	ChartData& cd = ctx_.session.chart;
	// 配列は中身だけ捨てて領域を使い回す (ChartData::Reset)
	SongCarry carry = SongCarry::Take(cd);
	if (!cd.ChartCreateMode) {
		cd.Reset();
		carry.barlineIndex = 0;
		carry.Restore(cd);
	}
	else {
		std::string title = std::move(cd.Title);
		std::string subTitle = std::move(cd.SubTitle);
		cd.Reset();
		carry.Restore(cd);
		cd.ChartCreateMode = true;
		cd.Title = std::move(title);
		cd.SubTitle = std::move(subTitle);
	}
	ctx_.session.anim.ResetAll();
	ctx_.session.hits.Clear();
}

// ------------------------------------------------------------
// 解析 (ワーカースレッド)
// ------------------------------------------------------------

namespace {

// 最初のノーツが「見た目で 1 小節分」流れてくる時間 (秒)。普通のスクロールで、1 小節 (SCROLL 1) の距離を
// 240 / (BPM × |SCROLL|) 秒で進むので、その時間だけ前から見えているとよい。
// SCROLL が小さいと長くなりすぎるので |SCROLL| は 0.25 で止める (4 小節分まで)。
// 測れないもの (BMSCROLL・HBSCROLL、極座標のスクロール、#JUDGEDELAY、BPM か SCROLL が 0) は 0 (足さない)
constexpr double kMinLeadScroll = 0.25;

template<class Note>
double LeadInShortfall(const std::vector<Note>& notes, SCROLLType scrollType) {
	if (scrollType != SCROLLType::Normal) { return 0; }
	const Note* first = nullptr;
	for (const Note& note : notes) {
		if (note.Type == '0') { continue; } // 番兵・命令だけの点・空の小節
		if (first == nullptr || note.AbsTime < first->AbsTime) { first = &note; }
	}
	if (first == nullptr || first->BPM <= 0) { return 0; }
	if constexpr (std::is_same_v<Note, TMGNoteData>) {
		if (first->ScrollPolarFlag || first->JudgeDelaySec != 0) { return 0; }
	}
	const double speed = std::hypot(first->Scroll, first->Scrolli);
	if (speed <= 0) { return 0; }
	const double lead = 240 / (first->BPM * (std::max)(speed, kMinLeadScroll));
	return (std::max)(0.0, lead - first->AbsTime);
}

} // namespace

void ChartLoader::Parse(ParseJob& job, const Localization& lang, ChartData& chart) {
	try {
		const bool isTja = ChartFormatOf(Encoding::ToPath(job.path)) == ChartFormat::Tja;
		const ChartFormat format = isTja ? ChartFormat::Tja : ChartFormat::Tmg;
		chart.Format = format;
		job.resetChartOnError = isTja; // (旧実装どおり .tja の読み込み失敗だけ演奏状態を消す)

		// (#INCLUDE は展開せず、パーサーがその行に来たときに読む)
		auto source = ChartSource::Load(job.path, format, ChartSource::Includes::Defer, job.progress);
		if (!source) {
			job.error = source.Error();
			job.outcome = ParseJob::Outcome::Failed;
			return;
		}

		if (isTja && TjaChartParser::RequiresTmgConversion(*source)) {
			job.outcome = ParseJob::Outcome::NeedsConversion; // 確認ダイアログはメインスレッドで出す
			return;
		}

		// 1. ヘッダとコースの範囲  2. 選んだコースのノーツ (BaseTaikoProject の GetChartInfo → GetNoteDatas)
		if (job.progress != nullptr) { job.progress->Begin(LoadProgress::Stage::ReadingHeader); }
		auto info = ChartInfoReader().Read(*source);
		if (!info) {
			job.error = info.Error();
			job.outcome = ParseJob::Outcome::Failed;
			return;
		}
		const CourseInfo* course = SelectCourse(*info, job.course, job.fromDrag);
		if (course == nullptr) {
			job.error = ChartDiagnosis(ChartError::CourseNotFound, job.path);
			job.outcome = ParseJob::Outcome::Failed;
			return;
		}

		if (job.progress != nullptr) { job.progress->Begin(LoadProgress::Stage::Parsing); }
		auto parse = [&] {
			if (isTja) {
				TjaChartParser parser(job.options, chart, job.seed);
				parser.SetProgress(job.progress);
				return parser.Parse(*source, *info, *course);
			}
			TmgChartParser parser(job.options, chart, job.seed, lang);
			parser.SetProgress(job.progress);
			return parser.Parse(*source, *info, *course);
		};
		ChartResult<void> result = parse();
		// 最初のノーツが見た目で 1 小節分流れる前に譜面が始まるように、足りなければ曲の前の空白を足す
		// (時刻はすべて曲の頭からの相対なので、読み直さずに全部ずらせばよい。前は読み直していて、読み込みが 2 回になっていた)
		if (result) {
			const double shortfall = isTja ? LeadInShortfall(chart.TJANoteDatas, chart.ScrollType) : LeadInShortfall(chart.TMGNoteDatas, chart.ScrollType);
			if (shortfall > 0.001) { chart.ShiftTimes(shortfall); }
		}
		if (!result) {
			job.error = result.Error();
			job.resetChartOnError = false;
			job.outcome = ParseJob::Outcome::Failed;
			return;
		}
		job.info = std::move(*info);
		job.outcome = ParseJob::Outcome::Loaded;
	}
	catch (...) {
		// 想定外の例外でもスレッドから外へは投げない
		job.error = ChartDiagnosis(ChartError::ReadError, job.path);
		job.outcome = ParseJob::Outcome::Failed;
	}
}

// 選んだコース。ドロップされた譜面に Oni が無ければ、最後に書かれたコースを使う
const CourseInfo* ChartLoader::SelectCourse(const ChartInfo& info, int courseId, bool fromDrag) {
	const CourseInfo* course = info.FindCourse(courseId);
	if (course == nullptr && fromDrag && !info.courses.empty()) {
		course = &info.courses.back();
	}
	return course;
}

// ------------------------------------------------------------
// .tja → .tmg 変換 (メインスレッド)
// ------------------------------------------------------------

bool ChartLoader::ConfirmConversion(const std::string& path) const {
	return Dialog::Confirm(ctx_.lang.Format("{0}に\n"
		".tmg専用のver0.6α以前の命令文が検出されました\n"
		".tmg用の譜面に変換しますか？\n\n"
		"※注意※\n\n"
		"完璧な変換を保証しません\n"
		"元の.tjaは残し、別の.tmgを作成します\n"
		"同名の.tmgがある場合は変換しません\n", path), "Convert？", ctx_.lang);
}

bool ChartLoader::ConvertToTmg(std::string& path, bool fromDrag) {
	TextFileReader reader;
	if (!reader.Read(path)) {
		return FailConversion(ChartDiagnosis(ChartError::ReadError, path).Describe(ctx_.lang));
	}
	// 変換器に渡す行 (コメントと前後の空白を除いたもの。変換器が行を書き換えるので、ここだけは行ごとの文字列にする)。
	// (コメントを除くと WAVEURL: の "https://" の後ろも切れてしまうので、その行だけ元の行から読む)
	std::vector<std::string> lines;
	lines.reserve(reader.LineCount());
	for (const std::string_view raw : reader.LineViews()) {
		std::string line(Text::TrimView(Text::RemoveCommentView(raw)));
		if (line.starts_with("WAVEURL:")) { line = "WAVEURL:" + ChartInfoReader::UrlValue(raw); }
		lines.push_back(std::move(line));
	}

	TjaToTmgConverter converter;
	if (!converter.Convert(lines)) {
		return FailConversion(ctx_.lang.Format("{0}の\n{1}行目でよろしくない書き方をしていたため、変換作業を中止します\nファイルの中身が変わっていることはないのでご安心を", path, NumberParse::ToString(converter.ErrorLine())));
	}
	// 元の .tja は保持する。出力先が存在するときは絶対に上書きしない。
	std::filesystem::path target = Encoding::ToPath(path);
	target.replace_extension(L".tmg");
	std::filesystem::path temporary = target;
	temporary += L".converting";
	std::error_code error;
	if (std::filesystem::exists(target, error) || std::filesystem::exists(temporary, error) || error) {
		return FailConversion(ctx_.lang.Format("変換先の .tmg または作業ファイルが既にあります。元の .tja は変更していません\n{0}", Encoding::FromPath(target)));
	}
	// 同じフォルダの作業ファイルに書いてから、別名 .tmg へ確定する。
	// Windows 上での rename は既存ターゲットを置き換えず、成功時は同一ボリューム内で確定する。
	// (書き方は今までと同じ: テキストモードで 1 行ずつ。Windows では改行が CRLF になる)
	const bool written = [&] {
		std::ofstream out(temporary, std::ios::out);
		if (!out.is_open()) { return false; }
		for (const std::string& line : lines) { out << line << '\n'; }
		out.close();
		return !out.fail();
	}();
	if (!written) {
		std::filesystem::remove(temporary, error);
		return FailConversion(ctx_.lang.Tr("変換結果を書き込めませんでした。元の .tja は変更していません"));
	}
	error.clear();
	std::filesystem::rename(temporary, target, error);
	if (error) {
		std::filesystem::remove(temporary, error);
		return FailConversion(ctx_.lang.Format(".tmg の作成に失敗しました。元の .tja は変更していません\n{0}", Encoding::FromPath(target)));
	}
	const std::string tmgPath = Encoding::FromPath(target);

	// 新しい .tmg に選曲リストの参照を更新する
	if (!fromDrag) {
		if (auto song = ctx_.songs.ReadSong(tmgPath)) {
			ctx_.songs.Songs()[ctx_.selection.songIndex] = std::move(*song);
		}
	}
	path = tmgPath;
	return true;
}

// ------------------------------------------------------------
// 終わり (メインスレッド)
// ------------------------------------------------------------

void ChartLoader::Finish(bool loaded) {
	ChartData& cd = ctx_.session.chart;
	sys::Log(loaded ? "chart: loaded (" + std::to_string(cd.IsTja() ? cd.TJANoteDatas.size() : cd.TMGNoteDatas.size()) + " notes)" : std::string("chart: not loaded"));
	if (loaded) {
		// 読めたが知らせたいこと (0.6.6α と数式の結果が違うなど)。録画の書き出し中は止めないように出さない
		if (ctx_.config.ChartCreateMode && ctx_.editor.IsOpen()) {
			ctx_.editor.ReportLoadWarnings(cd.LoadWarnings, cd.LoadWarningCount); // (止めずに、エディターに出す。無ければ、前の知らせを消す)
		}
		else if (!cd.LoadWarnings.empty() && !ctx_.record.OverridesSettings()) {
			std::string text = ctx_.lang.Tr("譜面は読み込めましたが、次の数式は TMG ver0.6.6α と読み方が違います。\n"
				"(0.6.6α は演算子を % → / → * → + → − の順に計算し、括弧の前の符号を捨て、括弧の数が合わなくても読んでいました。"
				"同じ形の式は最初の 1 か所だけ出しています)\n");
			for (const std::string& warning : cd.LoadWarnings) { text += "\n" + warning; }
			if (cd.LoadWarningCount > cd.LoadWarnings.size()) { text += ctx_.lang.Format("\nほか {0} 件", cd.LoadWarningCount - cd.LoadWarnings.size()); }
			Dialog::Notify(text, "Chart", false);
		}

		PrepareNotes(ctx_);

		// 演奏開始時刻は PlayingScene::OnEnter で、実際に演奏画面へ入った時点に設定する
		cd.ChartCreateMode = ctx_.config.ChartCreateMode;
		cd.ClampBarlineIndex(); // 譜面制作モードで読み直すと前の譜面の小節番号が残っている
		if (!ctx_.config.ChartCreateMode) { ctx_.scene.FadeTo(SceneId::Playing); }
		else { ctx_.scene.ChangeTo(SceneId::Playing); }
	}
	else {
		cd.Reset();
		ctx_.scene.FadeTo(SceneId::SongSelect);
	}
}

void ChartLoader::PrepareNotes(GameContext& ctx) {
	const ChartData& cd = ctx.session.chart;
	ctx.session.index.Build(cd);
	ctx.field.UpdateOrigin(ctx.skin, cd); // (1 小節の長さは、譜面の環境で変わる)
	if (cd.Daijiro()) { ctx.daijiroSprites.Prepare(cd, ctx.session.index.BuildRevision(), ctx.field.DaijiroVanishTravel()); }
	else { ctx.culler.Prepare(cd, ctx.session.index, NoteCuller::MetricsFor(ctx.skin, ctx.field)); }
	ctx.session.seNotes = SeNotes::Build(cd);
}

void ChartLoader::AbortToSongSelect(bool resetChart) {
	ctx_.scene.ChangeTo(SceneId::SongSelect);
	ChartData& cd = ctx_.session.chart;
	if (resetChart) { cd.Reset(); }
	else if (!cd.ChartCreateMode) { ChartSetup::ReleaseSong(cd); } // (やり直しのために残した曲を、選曲画面まで持っていかない)
}

bool ChartLoader::FailConversion(const std::string& message) {
	ShowError(message);
	AbortToSongSelect(true);
	return false;
}

void ChartLoader::ShowError(const std::string& message) {
	Dialog::Show(message, "Error", Dialog::Icon::Error);
}

} // namespace tmg
