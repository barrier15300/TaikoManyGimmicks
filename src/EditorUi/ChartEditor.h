#pragma once
#include "Platform.h"
#include "Core/Clock.h"
#include "Editor/ChartLines.h"
#include "Editor/ChartSourceMap.h"
#include "Editor/NoteEditing.h"
#include "Editor/NoteTransform.h"
#include "Editor/TempoEstimate.h"
#include "Editor/TimeWarp.h"
#include "Editor/TransformState.h"
#include "Editor/Waveform.h"
#include "Editor/JposScrollConverter.h"
#include "EditorUi/CurveWindow.h"
#include "Render/NoteRenderer.h"
#include "Sdl/EditorWindow.h"
#include "Sdl/Graphics.h"
#include "Chart/ChartLint.h"
#include "Editor/CommandRemover.h"
#include "Editor/CourseWriter.h"
#include "Chart/ChartResult.h"
#include "Chart/ChartData.h"
#include <array>
#include <atomic>
#include <thread>
#include "Util/Encoding.h"

namespace tmg::gui {
class Gui;        // Gui/Gui.h
class TextEditor; // Gui/TextEditor.h
class Vec2;
} // namespace tmg::gui

namespace tmg {

class GameContext;
class TimeAxisView; // EditorUi/ChartEditorDraw.h
class NoteLocator;
class EditorKeymap;   // Editor/EditorKeys.h
enum class EditorKey;

// 譜面エディター (試作。ゲームとは別のウィンドウ「TMG Editor」。Sdl/EditorWindow)
//
// 譜面制作モードで譜面を読み込んでいるときに、ショートカット (OpenEditor。既定 F7) か /Editor で開く。
// 画面の部品は src/Gui (gui::Gui)、見た目は src/Ui/editor.rcss。Visual Studio・VS Code のように、パネルをドッキングして並べ替えられる。
// 並べ方とパネルの表示・非表示は、作業フォルダ (config.json と同じところ) の editor_layout.ini に保存する。
// 上にメニュー (ファイル・表示・設定)、下に状態の行。パネル:
//   - テキスト: 譜面のファイルを色分けして編集する (gui::TextEditor。Editor/ChartHighlight)。ファイルごとのタブ。
//     Ctrl+S で、元の文字コード (Shift-JIS なら Shift-JIS に戻す。書けない文字があれば保存しない)・改行・BOM のまま
//     ファイルを置き換える (FileIo::WriteFileAtomic)。読み込んでいる譜面のファイルなら、譜面の読み直し (ReloadChart と同じ) を頼む
//   - 波形: 曲の波形・RMS の包絡線・立ち上がりの目印 (Waveform)
//   - スペクトログラム・立ち上がり: 曲のスペクトログラムと、段ごとの立ち上がり (スペクトル流束)・その強さと目印 (Spectrogram)
//   - タイムライン: 小節線・ノーツ・命令 (BPM・SCROLL・DELAY・GOGO・分岐など) を見る (見るだけ。ChartEditorTime.cpp)
//   - 音符のエディター: 時間軸の上で音符を置く・消す (1 次元。分割数は自由。連打・風船は 2 回続けて置いた間。ChartEditorNotes.cpp・NoteEditing)
//   - トランスフォーム: ゲームが描いた画面の上で、音符・小節線を道具で動かす (2 次元。ChartEditorTransform.cpp)
//   - プロパティ: 選んだ音符・小節線の値 (ChartEditorProperties.cpp)・近くのもの・書く行の差分
//   - エクスプローラー: 開いているファイル (選んでいるタブ) と同じフォルダの譜面・音・画像のファイル。譜面をダブルクリックでテキストのタブに開く
//   - インスペクター: テキストのカーソル (かタイムラインの小節) の近くの命令を、行・時刻・小節と並べる。値を書き換えられる
// 波形・スペクトログラム・立ち上がり・タイムライン・音符のエディターは同じ時間軸 (拡大・送り・今の時刻) を使う。
// 時間軸は曲の時刻 (秒。曲のファイルの頭が 0) で、譜面の時刻 (AbsTime・NowTime) から BlankTime を引いたもの。
//
// ゲームの処理 (Update) も描画 (Draw) もメインスレッドで呼ぶ (GameContext が持つ。SceneDirector が呼ぶ)
class ChartEditor {
public:
	explicit ChartEditor(GameContext& ctx);
	~ChartEditor();
	ChartEditor(const ChartEditor&) = delete;
	ChartEditor& operator=(const ChartEditor&) = delete;

	// 開く (もう開いていれば前に出す)。開けないときは、その理由 (画面に出す文) を返す。開けたら空。
	// activate: 入力を受けるウィンドウにするか (起動時の --editor では、ゲームのウィンドウから入力を奪わない)
	std::string Open(bool activate = true);
	bool IsOpen() const;
	// どれかのタブに、保存していない変更があるか
	bool HasUnsavedChanges() const;
	// ゲームを終えてよいか: 保存していない変更があれば確かめる (ゲームの画面のダイアログ。やめたら false)
	bool ConfirmQuit() const;
	// 譜面を読み込み終えたら開く (起動時の引数 --editor)
	void OpenWhenLoaded() { openWhenLoaded_ = true; }

	// ゲームの処理 1 回分 (SceneDirector::Proc)
	void Update();
	// 描画 1 回分 (SceneDirector::DrawFrame。ゲームの画面を出した後)。開いていれば、エディターのウィンドウを 1 フレーム描く
	void Draw();
	// 保存したので譜面を読み直してほしいか (PlayingScene が見る。ReloadChart のショートカットと同じ読み直し)
	bool TakeReloadRequest();
	// F5: 小節 barline から再生してほしいか (PlayingScene が、譜面制作モードで止めているときに見る)
	bool TakePlayRequest(int& barline);
	// 波形・タイムラインの「ここから再生」: 譜面の時刻 chartTime から再生してほしいか (小節の途中からでも。PlayingScene が見る)
	bool TakePlayTimeRequest(double& chartTime);
	// トランスフォームに映す、ゲームのノーツだけの絵 (背景なし) と、描いたノーツ。PlayingRenderer が、欲しがっているときだけ (WantedNotesLayer が null でないとき)、
	// そのフレームに描いたノーツを、ゲームがノーツを描く範囲 (画面の中心から ±DrawRange) の絵に描き直す
	class NotesLayer {
	public:
		RenderTarget target;
		double x0 = 0, y0 = 0;      // 絵の左上 (ゲームの画面の座標)
		std::vector<NoteSprite> sprites; // 描いたノーツ (奥から。判定枠からの位置)
		double originX = 0, originY = 0; // そのときの判定枠
		bool wanted = false;        // トランスフォームが欲しがっている (前のエディターのフレームで映した)
		bool drawn = false;         // ゲームが描いた
	};
	NotesLayer* WantedNotesLayer() { return notesLayer_.wanted ? &notesLayer_ : nullptr; }
	// 決めた位置 (譜面の px。トランスフォームの画面の座標) の近くにあるノーツを調べる (出ていないものも。PlayingRenderer が、次のフレームに調べて入れる)
	class NearbyQuery {
	public:
		class Item {
		public:
			int note = -1;          // ノーツの番号 (今ゲームに出ている譜面)
			double distance = 0;    // 決めた位置からの距離 (譜面の px)
			bool drawn = false;     // 今描いている
		};
		bool wanted = false;        // 調べてほしい
		bool answered = false;      // 調べた
		double x = 0, y = 0, radius = 0;
		std::vector<Item> items;    // 記述順
	};
	NearbyQuery* WantedNearbyQuery() { return nearbyQuery_.wanted ? &nearbyQuery_ : nullptr; }
	// 変えている値の譜面 (まだ書いていないもの) と、ゲームの譜面を入れ替えてほしいか (PlayingScene が、譜面制作モードで止めているときに見る)。
	// 入れ替える譜面 (無ければ nullptr)。入れ替えたら FinishChartSwap を呼ぶ
	ChartData* TakeChartSwap();
	void FinishChartSwap();
	// ゲームが譜面を読み込んだ (演奏画面に入った)
	void OnChartLoaded();
	// 時刻を送っている (タイムラインの目盛りをドラッグした・コマ送りした): 映してほしい譜面の時刻 (止めているときだけ)。小節を送ったらやめる (ClearScrub)
	std::optional<double> ScrubTime() const;
	void ClearScrub() { scrub_.reset(); }
	// エディターのウィンドウで押した小節送りのキー (PgUp・PgDn など。キー設定のもの): 移ってほしい小節 (PlayingScene が、譜面制作モードで止めているときに見る)
	bool TakeBarMoveRequest(int& barline);
	// F5: 再生を止めてほしいか (PlayingScene が見る。ReloadChart と同じく、読み直して止める)
	bool TakeStopRequest();
	// エクスプローラーの「この譜面を読み込む」: 読み込んでほしい譜面のファイル (SceneDirector が見る。ファイルを落としたときと同じ)
	bool TakeLoadRequest(std::string& path, int& course);
	// 譜面の読み込みに失敗した (譜面制作モードでエディターを開いているとき。ChartLoader が読み込み画面で待つ):
	// そのファイルを開いてエラーの行に印を付ける。直して保存すると TakeRetryRequest が true になる
	void ReportLoadError(const ChartDiagnosis& error, const std::string& chartPath, int course);
	void ClearLoadError();
	bool TakeRetryRequest();
	// 難易度 (コース) を選び直した: そのコースで読み直してほしい (PlayingScene・読めなかった譜面を直している ChartLoader が受け取る)
	bool TakeCourseRequest(int& course);
	// 読めたが知らせたいこと (0.6.6α と数式の結果が違うなど。止めずにエディターに出す)
	void ReportLoadWarnings(const std::vector<std::string>& warnings, size_t total); // (無ければ、前の知らせを消す)
	// その譜面を読み込んでほしい (SceneDirector が TakeLoadRequest で受け取る。/MakeChart)
	// course: 読むコース (無ければ、最後に書かれたコース)
	void RequestLoad(const std::string& path, int course = 3) {
		loadRequest_ = path;
		loadRequestCourse_ = course;
	}

	// パネル (ドッキングするウィンドウ)
	enum class Panel { Text, Waveform, Spectrogram, Onset, Timeline, Explorer, Inspector, Notes, Transform, Nearby, Tempo, Properties, Diff, Count };

private:
	// 開いているファイル (テキストのタブ 1 つ)
	class Document {
	public:
		explicit Document(gui::Gui& ui);
		~Document();
		std::string path;                       // UTF-8
		TextEncoding encoding = TextEncoding::Utf8;
		bool encodingFromTitle = false;         // 文字コードを TITLE の文字から決めた (取り込むファイルに引き継ぐ。ゲームの読み方と同じ)
		std::string bom;                        // 元のファイルの BOM (保存するときに付け直す)
		std::string newline = "\n";             // 元のファイルの改行 ("\r\n" か "\n")
		bool roundTrips = true;                 // 読んだ文を元の文字コードに戻すと元のバイト列になるか (ならなければ、保存で中身が変わることがある)
		std::filesystem::file_time_type writeTime{}; // 読んだ・書いたときのファイルの更新時刻 (外で書き換えられたかを見る)
		std::string savedText;                  // 読んだ・書いたときの文 (改行は "\n"。未保存の変更があるかを比べる)
		std::unique_ptr<gui::TextEditor> text;
		bool dirty = false;                     // 未保存の変更がある
		bool externalChange = false;            // 未保存の変更があるうちに、ファイルが外で書き換えられた
		bool overwriteAsked = false;            // 外で書き換えられたファイルに保存しようとして、1 回知らせた (もう一度保存したら上書きする)
		std::vector<int> blockLines;            // #START・#END の行 (変わったら全部を色分けし直す)
		std::vector<int> rollLines;             // 終わりで連打・風船の区間の中にある行 (行 × 10 + 区間の頭の数字。変わったら全部を色分けし直す)
		int editVersion = 0;                    // 文を書き換えるたびに増える (書き方の確かめが、どの文のものか)
		Stopwatch sinceEdit;                    // 最後に書き換えてからの時間 (書き方の確かめは、少し止まってから)
		int lintedVersion = -1;                 // 書き方を確かめた文 (editVersion)
		bool lintStale = false;                 // 確かめた後に、一緒に読むかもしれないほかのファイルの文が変わった (確かめ直す)
		// 書き方の確かめの結果 (エラーがあれば。line は 1 から)
		bool lintError = false;
		int lintLine = 0;
		std::string lintText;
		std::map<int, std::string> lintNotices; // 読めたが、書き間違いかもしれない行 (知らない命令。行は 1 から)
		std::vector<ChartLint::Course> courses; // 書いてあるコース (書き方の確かめで調べたもの)
		int noteCount = 0, measureCount = 0;    // ファイル全体の音符 (0・8 以外の数字) と小節 (',') の数
		std::vector<std::pair<int, int>> foldRegions; // 畳める範囲 (行 [始まり, 終わり]。変わったら text に渡し直す)
	};
	// 読み込みのエラー (ReportLoadError)
	class LoadErrorState {
	public:
		bool active = false;
		std::string path;
		std::string chart; // 読もうとした譜面と、そのコース
		int course = 0;
		int line = 0;     // 1 から (0 は行に関係しない)
		std::string text; // 何が起きたか
	};
	LoadErrorState loadError_;
	bool retryRequested_ = false;
	std::vector<std::string> loadWarnings_; // 読めたときの知らせ (テキストの上に出す。閉じるまで)
	size_t loadWarningTotal_ = 0;
	// 書き方の確かめ (ChartLint を裏のスレッドで)
	class LintJob {
	public:
		std::thread worker;
		std::atomic<bool> done = false;
		Document* doc = nullptr;  // 確かめている文書 (終わったときに、まだ開いているかを見る)
		int version = 0;
		std::optional<ChartDiagnosis> result;
		ChartNotices notices;
		std::optional<std::vector<ChartLint::Course>> courses; // (ヘッダーを読めたら)
	};
	LintJob lint_;
	void UpdateLint();                       // 選んでいる文書の書き方を、書き換えて少し止まったら確かめる (毎フレーム)
	void FinishLint();                       // 終わっていれば (wait なら終わるまで待って) 結果を受け取る
	void UpdateErrorMarkers(Document& doc);  // テキストの行の印 (読み込みのエラー・書き方の確かめ)
	bool SamePath(const std::string& a, const std::string& b) const;
	// 選んでいる範囲の数 (状態の行。選び直すか書き換えたときだけ数え直す)
	class SelectionCount {
	public:
		Document* doc = nullptr;
		int version = -1;
		int selection = -1; // (選び直した回数)
		int characters = 0, notes = 0, measures = 0;
	};
	SelectionCount selectionCount_;
	// 確認の窓
	enum class Confirm { None, ReloadFromDisk, CloseWindow, CloseDocument };
	// エクスプローラーのフォルダの中身 (開いたときに読む)
	class FolderEntry {
	public:
		std::string name;  // UTF-8
		std::string path;  // UTF-8
		bool folder = false;
		int kind = 0;      // 0: フォルダ・1: 譜面・2: 音・3: 画像・4: 文・5: そのほか
	};
	// スペクトログラムの画像 (見えるところの分だけ作る)
	class SpectrumTiles {
	public:
		std::shared_ptr<const Spectrogram> source; // 作った元
		double floor = 0, gamma = 1;               // 作ったときの濃淡 (toneFloor_・toneGamma_)
		std::vector<Texture> level, flux;          // タイルごとの画像 (まだ作っていなければ無効)
	};
	static inline constexpr int TileColumns = 2048; // 画像 1 枚の列の数

	bool CanOpen(std::string& reason) const;
	// ---- 文書 (ChartEditor.cpp) ----
	// keepView: テキストの見ている位置とカーソルを残す (外で書き換えられたファイルを読み直すとき)
	bool LoadDocument(Document& doc, const std::string& path, std::string& error, bool keepView = false);
	Document* OpenDocument(const std::string& path, bool select, std::string& error); // 開いていればそれを選ぶ
	Document* FindDocument(const std::string& path);
	Document* ActiveDocument();
	Document* ChartDocument(); // 読み込んでいる譜面のファイルの文書
	const Document* ChartDocument() const;
	Document* CourseDocument(); // 難易度を選び直す譜面の文書 (読み込んでいる譜面か、読めなくて直している譜面)
	bool Save(Document& doc);
	bool ReloadFromDisk(Document& doc); // (読めたら true)
	void CloseDocument(Document& doc);
	void RequestClose(Document& doc); // タブを閉じる (未保存の変更があれば確認する)
	// 元に戻す・やり直す (テキストに入力していないときの Ctrl+Z・Ctrl+Y と、メニュー)。
	// 保存してあった文書は、戻した後の文も保存する (GUI のエディターの書き換えは、いつも保存してあるので、譜面と文をそろえる)
	// doc を元に戻す・やり直す。ノーツエディター・トランスフォームの最後の書き換え (lastChartEdit_) がまだ一番新しければ、
	// それをまとめて戻す (preferGroup なら doc がその中に無くても。テキストの欄の外のショートカット)
	void UndoRedo(Document& doc, bool redo, bool preferGroup = false);
	Document* EditTarget();           // テキストに入力していないときの、元に戻す・やり直すの相手 (読み込んでいる譜面。無ければ選んでいるタブ)
	bool FindNext(Document& doc, bool backward); // 検索の欄の文を、カーソルの位置から探して選ぶ
	void ReplaceNext(Document& doc);  // 選んでいる文が探す文なら置き換えて、次を探す
	void ReplaceAll(Document& doc);   // 探す文を全部置き換える (1 回で元に戻せる)
	void OpenFind(bool replace);      // 検索 (replace なら置換も) の欄を出す
	// カーソルのところの名前の定義 (#VARIABLE(Define, …)・#FUNCTION(Define, …)) へ移る。#INCLUDE の行なら、そのファイルを開く
	void GoToDefinition(Document& doc);
	void DrawKeySettings();           // プリファレンスの「キー」
	void Close();
	// エディターのウィンドウと、その部品を片付ける
	void CloseWindow();
	void SyncWithChart();   // 読み込んでいる譜面・曲が変わったら、開くファイル・波形を合わせる
	void CheckDiskChange(); // ファイルが外で書き換えられたか (1 秒ごと)
	void SetStatus(std::string text, bool error = false);
	std::string KeyHint(EditorKey key, const char* sentence) const; // 文の後ろに足す、割り当てているキーの説明 " (sentence の {0} にキーの名前)"。割り当てが無ければ空
	void UpdateFont();      // 設定の EditorFont・EditorFontSize を反映する
	void UpdateSourceMap(); // 譜面を読み直したら、文と時刻の対応を作り直す
	bool MapUsable(const Document& doc) const; // doc の行が、読み込んだ譜面と対応しているか
	void AfterProgrammaticEdit(Document& doc); // 文をコードから書き換えた後 (未保存の印・色分け)
	std::string CurrentText(const Document& doc) const; // エディターの今の文 (改行は "\n")
	// text (改行は "\n") を、doc のファイルと同じ文字コード・改行・BOM にしたもの (その文字コードで書けない文字があれば nullopt)
	static std::optional<std::string> FileBytes(const Document& doc, const std::string& text);
	std::vector<std::string> CurrentLines(const Document& doc) const;
	double SongNow() const; // 今の時刻 (曲の時刻。秒)
	// F5: 譜面制作モードで止めていれば、テキストのカーソルの小節から再生する (未保存の変更があれば、保存して読み直してから)。再生中なら止める
	void PlayFromCursor();
	int LoadedCourse();             // 読み込んでいる (読もうとした) コース
	static const ChartLint::Course* CourseOfLine(const Document& doc, int line); // line 行目のコース (前のコースの #END の次の行から、そのコースの #END まで。無ければ nullptr)
	bool CanChangeCourse(const Document* doc);     // 難易度を選び直せるか (できなければ、訳を知らせる)
	bool RequestCourse(int course, bool moveText); // 難易度を選び直す (未保存の変更は保存する。moveText: テキストのカーソルを、そのコースの #START へ)
	// 書いていない難易度 course を、今の難易度から作って文に足し、読み込む (CourseWriter)
	void AddCourse(int course, CourseWriter::Content content);
	int CourseToCopy(const Document& doc); // そのとき元にする難易度 (doc.courses の番号。読み込んでいるもの。無ければ -1)
	void DrawCourseMenu();          // メニューバーの「難易度」
	void DrawAddCourseMenus(const Document& doc); // その中の、書いていない難易度
	void SeekToTextCursor();        // タイムライン (今の時刻) を、テキストのカーソルの位置へ動かす
	double SlotTime(int barline, int slot) const; // 小節の何文字目かの時刻 (今ゲームに出ている譜面の時刻。音符の無い文字は、前後の音符の間を等分)
	void PlayFromBarline(int barline); // 小節 barline から再生する (再生中なら止める)
	void PlayFromTime(double songTime); // 曲の時刻 songTime から再生する (小節の途中からでも。再生中なら止める)
	// 小節 barline の頭が曲の時刻 songTime に来るように、譜面の OFFSET を書き換えて保存する (読み直す)。barline 1 なら「ここを OFFSET に」
	bool AlignBarlineTo(int barline, double songTime);
	double playTimeRequest_ = -1;   // 再生を頼む譜面の時刻 (負なら頼んでいない)
	int alignBarline_ = 1;          // 右クリックのメニューの「小節 N の頭をここに合わせる」の N
	void RequestPlayAtLine(const std::string& path, int line); // ファイル path の line 行目 (0 から。負なら今の小節) の小節から再生を頼む
	void UpdatePendingPlay();         // 保存して読み直した後の再生

	// ---- 画面の枠 (ChartEditor.cpp。TMG_EDITOR が無いビルドでは空) ----
	void DrawUi();
	void DrawMenuBar();
	void DrawStatusBar();
	void DrawDockSpace();         // パネルを並べる所 (並べ方が無ければ、既定の並べ方にする)
	// 重さを測る (TMG_EDITOR_PROFILE=ファイル のときだけ。部分ごとの時間を足していき、120 フレームごとに平均をファイルに書き足す)
	class Profile {
	public:
		static constexpr int Parts = 16;
		std::string path;            // (空なら測らない)
		bool checked = false;
		std::array<double, Parts> total{};
		int frames = 0;
	};
	Profile profile_;
	template <class F> void Timed(int part, const char* name, F&& body);
	const char* profileNames_[Profile::Parts] = {};
	void FlushProfile();
	void DrawFontSettings();      // エディターのフォントと文字の大きさ (「設定」メニューとプリファレンス)
	void DrawPreferences();       // プリファレンスの窓 (エディターの設定をまとめたもの)
	// 変化の曲線 (.tmg の #CURVE) を描く窓。name の曲線が選んでいる文書にあれば、それを開く
	void OpenCurveWindow(const std::string& name = "");
	std::string CurveAtCursor(const Document& doc); // カーソルが #CURVE の行にあれば、その曲線の名前 (無ければ空)
	void DrawCurveWindow();
	void WriteCurve(Document& doc); // 描いた曲線を、文書の文に書く
	const std::vector<CurveCommand>& CurvesOf(const Document& doc); // 文書の #CURVE (文を書き換えたら読み直す)
	CurveWindow curveWindow_;
	class WrittenCurves {
	public:
		const Document* doc = nullptr;
		int version = -1;
		std::vector<CurveCommand> items;
	};
	WrittenCurves writtenCurves_;
	bool prefsOpen_ = false;      // プリファレンスの窓を出している
	void BuildDefaultLayout();
	void ReadSetting(std::string_view section, std::string_view key, std::string_view value); // editor_layout.ini の [TMGEditor][section] の 1 行
	std::string WriteSettings() const;
	void LoadLayout();
	void ReadWindowPlacement(); // editor_layout.ini の [TMGEditor][Window] (ウィンドウを開く前に読む)
	void TrackWindowPlacement(); // 位置・大きさが変わったら、保存するように印を付ける
	void SaveLayout(bool force);
	void DrawConfirmPopup();
	void DrawTextPanel();
	void DrawEditMenu();
	void DrawFindBar(Document& doc);  // 検索の欄 (Ctrl+F)
	void RunTests();        // 動作確認用 (環境変数 TMG_EDITOR_TEST_*。ChartEditor.cpp)
	void RunFocusTest();    // 動作確認用 (TMG_EDITOR_TEST_FOCUS)

	// ---- 時間軸のパネル (ChartEditorTime.cpp) ----
	void DrawWaveformPanel();
	void DrawSpectrogramPanel(bool onset);
	// ノーツとのずれの線を文にする。off: BPM が違うとみなせるほど、ずれが動いている
	std::string DriftText(const TempoEstimate::Drift& drift, bool& off) const;
	// BPM 推定: 曲の時間ごとの BPM の見当 (TempoEstimate) と、譜面の BPM を並べたグラフ
	void DrawTempoPanel();
	class TempoCache {
	public:
		std::shared_ptr<const Spectrogram> source; // (頼んだときのスペクトログラム・目安。変わったら作り直す)
		double guide = 0;
		bool guideChart = false;
		bool notes = false;
		int chartKey = 0;
		TempoEstimate result;      // 出しているもの
		std::thread worker;        // 裏で作っている (TempoEstimate::Build は 0.1〜1 秒ほどかかるので)
		std::atomic<bool> done = false;
		TempoEstimate next;        // (裏で作ったもの。done になったら result に)
	};
	TempoCache tempo_;
	void JoinTempo();
	double tempoGuide_ = 0;         // BPM 推定の目安の BPM (0 なら使わない。editor_layout.ini の TempoGuide)
	bool tempoGuideChart_ = false;  // 譜面の BPM (時刻ごと) を目安にする (TempoGuideChart)
	bool tempoSharp_ = true;        // 変化をくっきり出す (逆畳み込みの値で描く。TempoSharp)
	bool tempoNotes_ = true;        // ノーツに合わせて測る (TempoNotes)
	void DrawTimelinePanel();
	void DrawFollowControls(); // 今の時刻を追いかけるか・追いかける位置 (タイムラインのツールバーと、設定のメニュー)
	void FillAxisView(TimeAxisView& view, float left, float top, float right, float bottom) const; // 時間軸に音符を並べるパネルの、描く範囲と時刻の対応
	// 時間軸のパネルの共通のマウス操作 (ホイールで送る・Ctrl + ホイールで拡大縮小・ドラッグで送る・クリックで小節へ移る)。x0・width はその欄の左端と幅。
	// クリックした (ほとんど動かさずに放した) ら true (clickTime にその時刻)
	// drag: ドラッグで送る (ほかのものをドラッグしているときは false)
	bool HandleTimeAxisInput(float x0, float width, double& clickTime, bool drag = true);
	// 時間軸のパネルの右クリックのメニュー (直前の部品の上で右クリックしたら開く。songTime: マウスの時刻)
	void TimeAxisContextMenu(double songTime);
	double menuTime_ = 0;           // 右クリックのメニューを開いた時刻 (曲の時刻)
	void DrawSpectrumToolbar(bool onset); // スペクトログラムの細かさ (時間方向) と窓の大きさ (立ち上がりのパネルでは、目印の見つけ方も)
	void FollowPlayhead();
	void SetFollow(bool follow);    // 今の時刻を追いかけるかを切り替える (知らせも出す)
	void MoveToNearestBarline(double songTime);
	void JumpTextToBarline(int barline); // テキストの、その小節の行へ移る
	bool axisFocused_ = false;      // 時間軸のパネル (波形・タイムライン・ノーツエディターなど) を選んでいる (前のフレーム。F5 は今の小節から)
	void DrawBarlinesAndPlayhead(float x0, float y0, float x1, float y1);
	void EnsureSpectrumTiles(int first, int last, bool onset);

	// ---- 音符のエディターと、GUI のエディターからの譜面の書き換え (ChartEditorNotes.cpp) ----
	void DrawNotesPanel();
	void DrawNotesToolbar();
	void UpdateNotesSnapshot();       // 譜面を読み直し終えたら、描く譜面の写しを作り直す
	// 命令を置く・消す (ノーツエディター)。songTime に一番近い分割の位置 (拍子は小節の頭)
	bool PlaceCommandAt(double songTime, bool remove);
	// GUI のエディターで譜面を書き換えられるか (書き換えられなければ、その理由)
	// draft: ノーツエディターの書き換え (未保存の変更があっても、その文を裏で読み終えていれば書き換えられる。保存はしない)
	bool CanEditChart(std::string& reason, bool draft = false) const;
	// 書き換え edit を譜面のテキストに入れて保存する (読み直しを頼む)。error が None でなければ知らせるだけ (NothingToDo なら nothing の文)
	// save: 書き換えたら保存して読み直す (トランスフォームなど)。false なら保存しない (ノーツエディター。Ctrl+S・F5 で保存)
	bool CommitChartEdit(NoteEditing::Error error, const NoteEditing::Edit& edit, const std::string& done, const std::string& nothing, bool save = true);
	bool CommitNotesEdit(NoteEditing::Error error, const NoteEditing::Edit& edit, const std::string& done, const std::string& nothing);
	// 小節のマス目の数 (分割数は 4/4 の 1 小節あたり。拍子を掛けたもの。整数にならなければ分割数)
	int TicksOf(const ChartSourceMap::Measure& m) const;

	// ---- 保存していない文を裏で読んだもの (ノーツエディターが、保存せずに書き換えを続けるため。UpdateDraft) ----
	// (version は、ChartEditVersion)
	ChartReadJob draftJob_;
	std::unique_ptr<const ParsedChart> draft_;       // 最後に読めたもの
	std::unique_ptr<const ParsedChart> draftFailed_; // 最後に読めなかったもの (その理由)
	int draftGeneration_ = 0;                        // 読み直した回数 (ノーツエディターの写しを作り直す。減らさない)
	void UpdateDraft();      // 読み込んでいる譜面のタブに未保存の変更があれば、その文を裏で読む (毎フレーム)
	void ResetDraft();       // 下書きを捨てる
	// 別の譜面に移った: 前の譜面で選んでいた・変えていた音符 (トランスフォーム) と、ノーツエディターの下書きを捨てる
	void ForgetPreviousChart();
	// 今の文を読み終えている (読み込んでいる譜面のタブに未保存の変更があり、その文を読めた)
	bool DraftCurrent() const;
	bool DraftFailed() const; // 今の文は読めなかった
	// ノーツエディターが使う譜面: 未保存の変更があれば裏で読んだもの (読めたものがあれば)、無ければゲームが読んだもの
	bool NotesUseDraft() const;
	const ChartSourceMap& NotesMap() const { return NotesText().map; }
	const std::vector<std::string>& NotesLines() const { return NotesSource().lines; }
	const ChartLines& NotesSource() const { return NotesText().source; }
	const ChartText& NotesText() const { return NotesUseDraft() ? *draft_->text : *loaded_; }
	const ChartData& NotesChart() const;
	// songTime に一番近い、小節を division_ 等分した位置
	bool SnapToGrid(double songTime, const ChartSourceMap::Measure*& measure, int& position, double& snappedSongTime) const;
	// ノーツエディターをクリックした: 左は置く・右 (erase) は消す。命令を選んでいれば命令を、無ければ音符を (ClickNote・EraseNote)
	void NotesClick(double songTime, bool erase);
	void ClickNote(double songTime); // 左クリック: 音符を置く (連打・風船は、2 回続けて置いた間)
	void EraseNote(double songTime); // 右クリック: 音符を消す (連打・風船は、始まりと終わりを一緒に)
	// 小節を grid 等分した position 番目に type を置く ('0' なら、その文字だけを消す)
	bool PlaceNote(const ChartSourceMap::Measure& measure, int grid, int position, char type);
	// 2 つの位置 (どちらが先でもよい) の間を連打・風船 type にする (間の音符は消す)
	bool PlaceRoll(const ChartSourceMap::Measure& a, int aGrid, int aPosition, const ChartSourceMap::Measure& b, int bGrid, int bPosition, char type);
	// その位置の音符を消す (連打・風船は、間の位置でも、始まりと終わりを一緒に)
	bool EraseAt(const ChartSourceMap::Measure& measure, int grid, int position);

	// ---- トランスフォーム: 値を変える (ChartEditorTransformEdit.cpp) ----
	const ChartData& TransformBase() const;   // 動かす前の譜面 (変えている値の譜面を映しているときも)
	NoteLocator BaseLocator() const;          // 動かす前の譜面・今ゲームに出ている譜面の、音符と文の対応
	NoteLocator LiveLocator() const;
	bool TransformUsable() const;             // 選べる・書き換えられる (文と譜面が対応している)
	bool FillTransformEntry(TransformEntry& entry, int note) const;
	void ResolveTransformSelection();         // 譜面を読み直したら、選んでいる・変えている音符を探し直す
	void ResolveTransformLive();              // 今ゲームに出ている譜面の音符を探し直す
	void TouchTransform();                    // 値を変えた
	TransformEntry* PrimaryEntry();           // 最後に選んだ音符
	GradationEdit* ActiveGradation();         // 選んでいる音符の GRADATION (無ければ nullptr)
	std::vector<TransformEntry*> PickedEntries(); // 選んでいる音符 (文の順)
	bool IsPickedLive(int live) const;
	bool AddTransformPick(const TransformKey& key);
	void FinishTransformPicks();
	// 今ゲームに出ている譜面の音符の番号で選ぶ (add: 今の選択に足す。もう選んでいれば外す)
	bool PickTransformNote(int live, bool add);
	void PickTransformNotes(const std::vector<int>& lives, bool add, int primary = -1); // (primary: 値を出す・つまむ音符にするもの)
	bool PickTransformSlot(int barline, int slot, bool add); // 小節と、その何文字目かで選ぶ
	void PickTransformRange(int live);        // 最後に選んだ音符から live までを選ぶ
	void ClearTransformPicks();
	void SyncTransformGradation();
	void ReadTransformGradation(const TransformEntry& first);
	void SetTransformGradation(bool on);      // 選んでいる音符を、時刻で変わる動きにする・やめる
	// 欄・取っ手が動かす値 (最後に選んだ音符か、GRADATION の動かすキー。group が GRADATION で変えられないまとまりなら、いつも音符)
	NoteTransform* EditedTransform(NoteTransform::Group group = NoteTransform::Group::Count);
	// 選んでいる音符の値 field を変える (value: 最後に選んだ音符の新しい値。start: 動かし始めたときの値)。
	// timeBased: 同じ値にするとき、判定からの秒数ではなく時刻をそろえる
	void ApplyTransformField(const TransformField& field, double value, TransformCombine combine, const TransformDraft& start, bool timeBased = false);
	void LerpTransformField(const TransformField& field, double from, double to); // 始めから終わりへ、少しずつ変える
	// 音符 1 つの値を決める (返り値: その値を入れたまとまり)
	NoteTransform::GroupMask SetTransformField(TransformEntry& entry, const TransformField& field, double value);
	// Lerp で、文の順で index 番目の音符の値を決める (最初の音符には、値が変わらなくても命令を書く)
	void SetLerpField(const std::vector<TransformEntry*>& picked, size_t index, const TransformField& field, double value);
	std::vector<double> TransformRates(const std::vector<TransformEntry*>& picked) const;
	// 選んだ範囲の、音符の無い文字 ('0') と、その割合 (Lerp で、音符の時刻を変える命令を書くところ)
	std::vector<std::pair<TransformKey, double>> LerpZeroSlots(const std::vector<TransformEntry*>& picked) const;
	// 選んだ音符の一番後ろの、次のもの (音符だけを選んでいるなら、次の音符。無ければ nullopt)
	std::optional<TransformEntry> TransformAfter(const std::vector<TransformEntry*>& picked) const;
	static NoteTransform::GroupMask TransformFieldGroups(const TransformEntry& entry, const TransformField& field); // その値を入れると変わるまとまり
	TransformEntry* AddTransformEntry(const TransformKey& key); // (選ばずに) 値を変える音符に足す。見つからなければ nullptr
	// Lerp の終わりの値を入れる音符 (選んだものの次。拍子なら次の小節の頭。入れない設定なら、前に入れたものを探すだけ。無ければ nullptr)
	TransformEntry* LerpEndEntry(const std::vector<TransformEntry*>& picked, bool measure);
	void SetLerpEnd(TransformEntry& end, NoteTransform::Group group, const NoteTransform& value); // 終わりの値を入れる (入れない設定なら、前に入れた値を元に戻す)
	bool ApplyLerpText();                     // 命令文のひな形 (TransformState::lerpText) で、選んだ音符の値を少しずつ変える
	// スクロールを 1 変えると、今の時刻の位置が動く距離 (px)。これより短いと、位置からスクロールを決めない
	double TransformTravel(const TransformEntry& entry, const NoteTransform& value) const;
	static inline constexpr double MinScrollTravel = 4;
	TransformField PositionField(bool vertical); // この時刻の位置 (判定枠から。px)
	bool TransformCarries(NoteTransform::Group group) const;   // 後ろの音符にも続けるか
	std::pair<double, double> TransformPivotPoint();           // 操作の起点 (判定枠から。px)
	void TrackTransformHistory(bool busy);    // 動かし終えたら、戻せるように前の値を覚える
	void UndoTransform(bool redo);            // 変えている値 (まだ適用していないもの) を 1 つ戻す・やり直す
	void ResetTransform();                    // 変えている値を全部捨てる
	bool TransformHasChanges() const;         // 適用していない変更があるか
	TransformWriter TransformFormat(double noteBpm) const; // 命令の書き方 (今の設定)
	TransformWriter TransformFormat(const GradationEdit& grad) const; // その GRADATION の命令の書き方 (書く形は GRADATION ごと)
	double TransformTimeUnit(double noteBpm) const;        // 秒数の刻み (秒。0 なら合わせない)
	std::vector<NoteEditing::CommandInsert> TransformInserts() const; // 変えた値を書く命令 (音符ごとに、その前後に入れる行)
	const TransformOutput& TransformResult(); // 変えた値を書いた文 (変えるたびに作り直す)
	bool ApplyTransform();
	void AdoptTransformPreview(const std::string& done);
	void UpdateTransformPreview();            // 変えた値の譜面を裏で読んで、ゲームに映す (毎フレーム)
	void CheckTransformResult();
	static const char* TransformGroupName(NoteTransform::Group group);
	TransformState transform_;
	NotesLayer notesLayer_;
	NearbyQuery nearbyQuery_;
	TransformKey nearbyAnchor_; // 近くのものの一覧で、Shift + クリックの始まりになるもの (Shift を押さずに最後にクリックしたもの)
	// 時刻を送る
	std::optional<double> scrub_;             // 送っている時刻 (曲の時刻)
	bool scrubDragging_ = false;              // タイムラインの目盛りをドラッグしている
	bool CanScrub() const;
	void ScrubTo(double songTime);
	void StepFrames(int frames);              // コマ送り

	// ---- トランスフォーム: 画面 (ChartEditorTransform.cpp) ----
	class TransformCanvas;                    // 画面の座標の対応など (パネルを描く間だけ使う)
	void DrawTransformPanel();
	void DrawTransformToolbar();
	void DrawTransformOptions();              // 道具ごとの設定
	void DrawTransformSnapPopup();
	void DrawTransformHandles(TransformCanvas& canvas);
	// 選んだ音符 (2 つ以上。今の時刻の位置が分かるもの) の真ん中 (重心。ゲームの座標)。動かす道具で、つまんでまとめて動かす
	bool PickedCenter(const TransformCanvas& canvas, double& x, double& y);
	void MovePickedBy(double dx, double dy, const TransformDraft& start); // 選んだ音符の判定の位置を、どれも同じだけ動かす (start: 動かす前)
	void HandleTransformMouse(TransformCanvas& canvas, bool hovered, bool active, bool activated, bool released);
	bool BeginTransformDrag(TransformCanvas& canvas);
	void UpdateTransformDrag(TransformCanvas& canvas);
	void HandleTransformKeys(const TransformCanvas& canvas);
	void DrawTransformConfirm();
	void RunTransformTest(const std::string& script); // 動作確認用 (TMG_EDITOR_TEST_TF)
	// トランスフォームのショートカット (パネルが入力を受けているとき。DrawUi が呼ぶ)。受けたら true
	bool HandleTransformShortcuts();
	// 動作確認用 (TMG_EDITOR_TEST_CANVAS): トランスフォームの画面でのマウス (ゲームの座標)
	class TestCanvasStep {
	public:
		double x = 0, y = 0;
		int button = 0; // 1: 左・2: 右・3: 中
		bool ctrl = false, shift = false, alt = false;
	};
	void DumpTransformTest();
	std::vector<TestCanvasStep> testCanvas_;
	size_t testCanvasAt_ = 0;
	int testCanvasDelay_ = 0;
	int testStopFrames_ = 0; // (再生を止めるまでのフレーム)
	int testCanvasDump_ = 0; // (マウスを全部動かした後、書いた文を書き出すまでのフレーム)

	// ---- プロパティ・近くのもの・差分 (ChartEditorProperties.cpp) ----
	void DrawPropertiesPanel();
	void DrawScrollProperties();
	void DrawLookProperties(const TransformEntry& primary);
	bool DrawUnknownToDaijiro(const char* command); // 太鼓さん大次郎の再現なら、command を使う欄の代わりに、使えない訳を出す (出したら true)
	void DrawSpanProperties();
	void DrawJposProperties(const TransformEntry& primary);
	void DrawGradationProperties();
	void DrawLerpPopup();
	bool DrawLerpEndCheck(const char* id);
	void DrawLerpProperties();                // 命令を少しずつ変える欄
	void InsertLerpTemplate(int index);
	void DrawTempoProperties(const TransformEntry& primary);
	void DrawExtraProperties(const TransformEntry& primary);
	class PropertyStyle;                      // 欄の見せ方
	// 数の欄 1 行 (変えたら true)。group: まとまり (変えたかの色・右クリックのメニュー)
	bool PropertyNumber(const std::string& label, const char* id, NoteTransform::Group group, const TransformField& field, const PropertyStyle& style);
	bool PropertyCheck(const std::string& label, const char* id, NoteTransform::Group group, bool NoteTransform::* field, const std::string& tip);
	bool TypeValue(const std::string& text, NoteTransform::Group group, const TransformField& field, const PropertyStyle& style);
	// TypeValue の中身 (文を読めない・式を計算できないときは例外)
	bool ApplyTypedValue(const std::string& text, NoteTransform::Group group, const TransformField& field, const PropertyStyle& style);
	void TypeTestValue(const std::string& name, const std::string& text); // (動作確認用: 欄に書いたのと同じ)
	bool PropertyValue(const char* id, NoteTransform::Group group, const TransformField& field, const PropertyStyle& style); // 数の欄だけ
	void PropertyLabel(const std::string& label, const char* id, NoteTransform::Group group, const TransformField* field, double step);
	void PropertyMenu(const std::string& label, const char* id, NoteTransform::Group group, const TransformField* field);
	bool GroupChanged(NoteTransform::Group group); // まとまりの値を変えたか
	bool FieldChanged(NoteTransform::Group group, const TransformField& field);
	bool GroupLocked(NoteTransform::Group group);
	// 進み方・曲線を選ぶ欄 (曲線は、初めからあるものの後ろに、譜面の #CURVE で作ったもの)。変えたら true
	bool ModeCombo(std::string_view label, GradationEase& ease);
	bool CurveCombo(std::string_view label, GradationEase& ease);
	// 番号で選ぶ (曲線の番号は、CurveCombo に並ぶ順。試験用)
	GradationEase EaseAt(int mode, int curve) const;
	bool ToolLocked(TransformTool tool);
	TransformField SpanField(std::optional<double> VisibleSpan::* member); // 見える区間の出る・動き出す・消える
	void SetSpan(std::optional<double> VisibleSpan::* member, std::optional<double> value); // 付ける・無しにする
	// GRADATION のグラフに出す値
	static int GradFieldCount();
	static const char* GradFieldLabel(int index);
	static double GradFieldValue(int index, const NoteTransform& value);
	int ShownGradField(const GradationEdit& grad) const;
	void DrawGradationCurve(const GradationEdit& grad, int field, const gui::Vec2& p0, const gui::Vec2& p1, double start, double end) const;
	void AddGradationKey(GradationEdit& grad, double at); // at: 掛ける秒数の中の割合 (負なら、動かしているキーの後ろ)
	void RemoveGradationKey(GradationEdit& grad, int key);
	void DrawNearbyPanel();
	void DrawNearbyList(float height);
	void PickNearbyRow(const std::vector<NearbyQuery::Item>& items, int row); // 一覧の行をクリックした
	void AskNearby(double gameX, double gameY);
	std::string DescribeLive(int live) const;
	std::string TransformTypeName(char type) const; // 音符の種類の名前
	bool SpriteInRange(const NoteSprite& sprite) const;
	void DrawDiffPanel();
	void DrawDiffRows(const TransformOutput& output);
	void DrawTransformSettings();             // プリファレンスのトランスフォームの欄

	// ---- 時間軸の帯 (ChartEditorTransformTime.cpp) ----
	float TransformBandsHeight();             // タイムラインの下に出す帯の高さ (選んでいなければ 0)
	void DrawTransformBands(const TimeAxisView& view, float top, float bottom);
	void UpdateTransformBands(double mouseTime);
	void DrawTimeRuler(const TimeAxisView& view, float top, float bottom); // 目盛り (ドラッグで時刻を送る)
	bool timelineSelecting_ = false;          // タイムラインで、Shift を押しながら音符を選んでいる
	double timelineFrom_ = 0;                 //   その始めの時刻 (曲の時刻)
	void SelectTimelineRange(double from, double to, bool click);
	double SnapTransformTime(double seconds, double noteBpm) const; // (判定からの秒数を刻みに合わせる)

	// ---- ほかのパネル (ChartEditorTools.cpp) ----
	void DrawExplorerPanel();
	void DrawFolder(const std::string& path, int depth);
	const std::vector<FolderEntry>& FolderEntries(const std::string& path);
	void DrawInspectorPanel();
	void JumpToLine(Document& doc, int line);
	// doc のタブとテキストのパネルを前に出して、テキストの部品に入力する (その文書のテキストを次に描くときに効く)
	void FocusText(Document& doc);
	void ReplaceLine(Document& doc, int line, const std::string& text);
	// インスペクター: line 行目の命令の値 (TJA は命令の後ろ、TMG は括弧の中) を value にする。命令の行でなければ false
	bool InspectorSetValue(Document& doc, int line, const std::string& value);
	// インスペクターの値の欄の下書き (入力している途中の文。文書・行・何番目の引数ごと。元の値が変わったら捨てる)
	class InspectorDraft {
	public:
		std::string original; // 下書きを始めたときの値
		std::string text;
	};
	std::map<std::string, InspectorDraft> inspectorDrafts_;
	// 値の欄 (下書きを使う)。Enter で決めたら true (value に決めた文)。決めていない下書きは黄色で出す
	bool InspectorField(const std::string& key, const std::string& original, std::string& value);

	// ---- テキストの入力の候補 (オートコンプリート) と命令の説明 (ChartEditorAssist.cpp) ----
	class CompletionItem {
	public:
		std::string label;  // 出す名前
		std::string insert; // 語の代わりに入れる文
		std::string detail; // 横に出す説明 (書き方・型など)
		bool curve = false; // #CURVE で作った曲線の名前か
	};
	class CompletionState {
	public:
		bool open = false;
		const Document* doc = nullptr;
		int line = 0, startColumn = 0; // 置き換える語の始まり
		std::string word;              // 今の語 (変わったら候補を作り直す)
		std::vector<CompletionItem> items;
		int selected = 0;
		bool scrollToSelected = false;
		bool requested = false;        // (Ctrl+Space: 語が無くても出す)
	};
	CompletionState completion_;
	// 文書で定義した変数・関数・曲線 (#VARIABLE・#FUNCTION・#CURVE の Define。文を書き換えたら作り直す)
	class DefinedNames {
	public:
		const Document* doc = nullptr;
		int version = -1;
		std::vector<CompletionItem> items;
	};
	DefinedNames definedNames_;
	// 命令にマウスを乗せてからの時間 (少し止めたら説明を出す)
	class HoverHelpState {
	public:
		std::string key;
		double since = 0;
	};
	HoverHelpState hoverHelp_;
	// テキストのパネルで Render の前に呼ぶ (候補を出しているときの上下・Enter・Tab・Esc、Ctrl+Space)
	void CompletionBeforeRender(Document& doc, bool focused);
	// Render の後に呼ぶ (入力に合わせて候補を作る・出す。命令にマウスを乗せたら説明を出す)
	void CompletionAfterRender(Document& doc, bool focused);
	// カーソルの前の語から候補を作る (出せなければ閉じる)
	void UpdateCompletion(Document& doc);
	void AcceptCompletion(Document& doc);
	const std::vector<CompletionItem>& DefinedNamesOf(const Document& doc);
	void DrawCommandHelp(Document& doc);

	GameContext& ctx_;
	std::vector<std::unique_ptr<Document>> docs_;
	int activeDoc_ = -1;            // 選んでいるタブ
	int selectDoc_ = -1;            // 次のフレームで選ぶタブ (-1 なら選ばない)
	const Document* focusTextDoc_ = nullptr; // FocusText: 次に描くときに、テキストの部品に入力を移す文書 (移したら nullptr)
	Stopwatch diskCheck_;
	bool reloadRequested_ = false;
	int playRequest_ = -1;          // 再生を頼む小節 (-1 なら頼んでいない)
	int courseRequest_ = -1;        // 読み直すのを頼むコース (-1 なら頼んでいない)
	int barMoveRequest_ = -1;       // 移るのを頼む小節 (-1 なら頼んでいない)
	void HandleGameShortcuts();     // ゲームのショートカット (小節送り) を、エディターのウィンドウで押したキーから
	bool stopRequested_ = false;    // 再生を止めるのを頼んでいる
	bool playPending_ = false;      // 保存して読み直した後に、playPendingLine_ 行目の小節 (playPendingBarline_ か playPendingTime_ があれば、そこ) から再生する
	int playPendingLine_ = -1;
	std::string playPendingPath_;
	int playPendingBarline_ = -1;   // (小節。-1 なら使わない)
	std::optional<double> playPendingTime_; // (曲の時刻。曲の頭より前なら負。無ければ使わない)
	// 読み込んでいる譜面のタブに未保存の変更があれば、保存して、読み直した後に再生するように覚える (true なら、呼んだところは再生を頼まない)
	bool SaveBeforePlay(int line, int barline, std::optional<double> songTime);
	bool openWhenLoaded_ = false;
	std::string syncedChart_;       // 文書を合わせたときの、読み込んでいる譜面 (変わったら、その譜面のタブを選ぶ)
	bool textFocused_ = false;      // テキストに入力している (その間、Ctrl+Z などはテキストの部品が自分で受ける)
	bool findOpen_ = false;         // 検索の欄を出している
	bool findFocus_ = false;        // 次のフレームで、検索の欄に入力できるようにする
	std::string findText_;          // 探す文
	bool replaceOpen_ = false;      // 検索の欄に、置換の欄も出している
	std::string replaceText_;       // 置き換える文
	std::unique_ptr<gui::Gui> ui_;       // 画面の部品
	std::unique_ptr<EditorKeymap> keys_; // キーの割り当て (editor_layout.ini の [TMGEditor][Keys])
	int keyCapture_ = -1;           // プリファレンスで、キーを決めている操作 (EditorKey。-1: 決めていない)
	size_t keyCaptureIndex_ = 0;    //   その何番目の割り当てか (数と同じなら足す)
	std::string keyFilter_;         // プリファレンスの「キー」の、探す文
	class PropertiesScroll {        // プロパティのスクロールの位置 (譜面を読み直す間も覚えておく)
	public:
		float y = 0;
		bool hold = false;          // 読み直している: 値を出せるようになったら y に戻す
		float test = -1;            // (動作確認用) その位置にする
	};
	PropertiesScroll propertiesScroll_;
	bool prefsKeysTab_ = false;     // (動作確認用) プリファレンスの「キー」のタブを選ぶ
	std::string lineClipboard_;     // テキストで行ごと写した文 (タブで共有。gui::TextEditor::SetLineClipboard)
	int undoTestStage_ = 0;         // 動作確認用 (TMG_EDITOR_TEST_UNDO)
	Confirm confirm_ = Confirm::None;
	Document* confirmDoc_ = nullptr;  // 確認している文書
	bool confirmOpened_ = false;    // confirm_ のポップアップを開いたか (OpenPopup は 1 回だけ)
	bool testsDone_ = false;
	std::string testTyping_;        // TMG_EDITOR_TEST_TYPE: まだ入力していない文字 (1 フレームに 1 文字)
	int testTypingDelay_ = 0;       // (入力を始めるまでのフレーム)
	std::vector<std::string> testClicks_; // TMG_EDITOR_TEST_CLICKS: 順にするクリック
	size_t testClickAt_ = 0;
	bool testClicksParsed_ = false;
	// TMG_EDITOR_TEST_MOUSE: まだ送っていないマウスの動き (1 フレームに 1 つ。位置はテキストの欄の左上から。% なら欄の大きさの割合)
	class TestMouseStep {
	public:
		float x = 0, y = 0;
		bool xRate = false, yRate = false; // (% で書いた)
		int button = 0;                    // (押しているボタン: 左 1・右 2・真ん中 3)
		int modifiers = 0;                 // (gui::Mod)
		float wheel = 0;
	};
	int testSeekFrames_ = 0;
	int testCourseFrames_ = 0;
	std::vector<TestMouseStep> testMouse_;
	size_t testMouseAt_ = 0;
	int testMouseDelay_ = 0;
	bool noteTestDone_ = false;
	// TMG_EDITOR_TEST_FOCUS: 選ぶパネル (-1 なら確かめない)・まだしていない操作・次の操作までのフレーム・ログに書く操作とそれまでのフレーム
	class TestFocus {
	public:
		int panel = -1;
		bool focused = false;
		std::vector<std::string> steps;
		size_t at = 0;
		int delay = 0;
		std::string report;
		int reportDelay = 0;
	};
	TestFocus testFocus_;
	bool closeAfterFrame_ = false;  // このフレームを描き終えたら閉じる (確認の窓で「閉じる」を選んだ)
	bool chartClosedAsked_ = false; // ゲームで譜面を閉じたので、閉じるかを聞いた (未保存の変更があるとき。聞くのは 1 回)
	std::string status_;            // 下に出す知らせ
	bool statusError_ = false;
	Stopwatch statusTimer_;

	// 画面の並べ方
	std::array<bool, (size_t)Panel::Count> panelOpen_{};
	bool resetLayout_ = false;      // 次のフレームで並べ方を既定に戻す
	Stopwatch layoutSave_;          // 並べ方を書く間隔
	std::string appliedFont_;       // 設定したフォント (config の値)
	int appliedFontSize_ = 0;       // (0: まだ設定していない)
	std::string fontInput_;         // 設定のメニューで入力中のフォント

	// 時間軸 (曲の時刻)
	Waveform wave_;
	double viewStart_ = 0;          // 左端の時刻 (秒)
	double pxPerSec_ = 120;         // 1 秒の幅 (px)
	double wheelStep_ = 0.1;        // ホイール 1 目盛りで送る量 (パネルの幅の何割。Shift で 5 倍)
	static inline constexpr double WheelShiftRate = 5;
	static inline constexpr double MinWheelStep = 0.01, MaxWheelStep = 1;
	bool follow_ = true;            // 今の時刻を追いかける (ドラッグで送るとやめる)。今の時刻を真ん中に置いたまま送る
	double followAt_ = 0.5;         // 追いかけるとき、今の時刻を置く位置 (パネルの左端 0〜右端 1。editor_layout.ini に保存)
	double followOffset_ = 0;       // 追いかけるときの、決めた位置からのずれ (秒。時刻が跳んだときの差。少しずつ 0 に戻して滑らかに送る)
	double followTarget_ = std::numeric_limits<double>::quiet_NaN(); // 前のフレームの真ん中の時刻
	double followClock_ = 0;        // 前のフレームの時刻 (ui_ の時刻)
	// ノーツエディターの時間軸 (ほかのパネルと別の拡大率・送り位置。DrawNotesPanel の間だけ上の値と入れ替える)
	class AxisState {
	public:
		double viewStart = 0;
		double pxPerSec = 120;
		double followOffset = 0;
		double followTarget = std::numeric_limits<double>::quiet_NaN();
		double followClock = 0;
		float width = 600;
		double wheelStep = 0.1;
	};
	AxisState notesAxis_;
	Spectrogram::Settings spectrum_; // スペクトログラムの作り方 (editor_layout.ini に保存)
	Spectrogram::Settings spectrumInput_; // 欄で変えている途中の値 (決めたら spectrum_ に入れて作り直す)
	double toneFloor_ = 0, toneGamma_ = 1; // スペクトログラムの濃淡 (暗いところを切る・濃淡。editor_layout.ini に保存)
	Spectrogram::PeakSettings peakSettings_; // 立ち上がりの目印の見つけ方 (editor_layout.ini に保存。変えてもすぐ出し直す)
	class Peaks {                   // 見つけた目印 (of・settings が変わったら見つけ直す)
	public:
		std::vector<double> times;
		std::shared_ptr<const Spectrogram> of; // (目印を見つけた元。持っておき、作り直したものと見分ける)
		Spectrogram::PeakSettings settings;
	};
	Peaks peaks_;
	ui::EditorWindowPlacement window_; // ウィンドウの位置と大きさ (editor_layout.ini に保存)
	std::string loadRequest_;       // 読み込んでほしい譜面 (TakeLoadRequest)
	int loadRequestCourse_ = 3;
	bool loadTestDone_ = false;     // 動作確認用 (TMG_EDITOR_TEST_LOAD)
	std::string reopenFor_;         // 動作確認用: この譜面を読み込み終えたら、エディターを開き直す (TMG_EDITOR_TEST_LOAD_CLOSED)
	float axisWidth_ = 600;         // 時間軸のパネルの幅 (今の時刻を追いかけるときに使う。一番広いもの)
	SpectrumTiles tiles_;

	// 読み込んだ譜面の文と、時刻との対応 (作り直している間は空)
	std::shared_ptr<const ChartText> loaded_ = std::make_shared<const ChartText>();
	// ---- 譜面のファイル (読み込んでいる譜面と、#INCLUDE で取り込むファイル) ----
	bool IsChartFile(const std::string& path) const;
	// path が、読み込んでいる譜面のファイルか (選曲画面の譜面は相対パス、落とした譜面は絶対パスで、同じファイルでも書き方が違うことがある)
	bool IsLoadedChart(const std::string& path) const;
	bool ChartDirty() const;              // どれかに保存していない変更がある
	// 譜面のファイルの文が変わった回数 (書き換え・開く・閉じる・保存・読み直し。減らない)。保存していない文を読み直すかの目安
	int ChartEditVersion() const { return chartTextsVersion_; }
	int chartTextsVersion_ = 0;
	// 取り込むファイルのうち、開いているものの文 (ChartSource::PathKey ごと。saved: 保存した文。でなければ今の文)
	std::map<std::string, std::string> ChartTexts(bool saved) const;
	void JumpToChartLine(const ChartLines& source, int line); // 展開した行 line を、そのファイルのタブで出す
	std::string ChartLineLabel(const ChartLines& source, int line) const; // 展開した行の番号 (取り込み先なら "ファイル:行")
	// 展開した行 source を edit で書き換えたものを、ファイルごとの文に戻して書く (取り込むファイルも)。書いたら true
	bool CommitIncludedEdit(const ChartLines& source, const NoteEditing::Edit& edit);
	void ReplaceDocumentLines(Document& doc, const std::vector<std::string>& before, const std::vector<std::string>& after);
	// ノーツエディター・トランスフォームが、いくつかのファイルをまとめて書き換えたもの (元に戻す・やり直すも、まとめて)
	class ChartEditGroup {
	public:
		std::vector<std::pair<Document*, int>> docs; // 書き換えた文書と、そのときの editVersion
		bool undone = false;
	};
	ChartEditGroup lastChartEdit_;
	std::string includeNotice_; // (書いたときの、何か所でも取り込んでいるファイルの知らせ)
	bool mapStale_ = true;

	int mapGeneration_ = 0;         // loaded_ を作り直した回数 (選んでいる音符を探し直すのに使う)

	// 音符のエディター
	int division_ = 16;             // 1 小節を何等分した位置に置くか (自由に決められる)
	bool beatDivisor_ = false;      // 分割数を osu! のように拍で出す (1/4 = 1 小節の 16 等分。editor_layout.ini に保存)
	float noteZoom_ = 1;            // ノーツエディターの音符の大きさの倍率 (editor_layout.ini に保存)
	char noteType_ = '1';
	// ノーツエディターで書き換える分岐 (Null なら、演奏中の分岐 cd.NowBranchFlag に合わせる)
	BranchType notesBranch_ = BranchType::Null;
	bool notesParallel_ = true;     // 分岐を並べて出す (普通・玄人・達人の 3 段。譜面に分岐があるとき)
	BranchType rowBranch_ = BranchType::Null; // 並べて出しているとき、マウスのある段の分岐 (パネルを描く間だけ。NotesBranch はこれを先に見る)
	BranchType NotesBranch() const;
	// 最後の小節より後ろ: 時刻 songTime に置くには、何個の小節を足して (count。1 から)、最後に足した小節の何番目 (position) か。
	// 足す小節の長さは最後の小節と同じ (start: 最後に足す小節の頭・length: 1 小節の長さ。譜面の時刻)。後ろでなければ false
	bool PositionAfterEnd(double songTime, int& count, int& position, double& start, double& length) const;
	// 最後の小節の後ろに count 個の小節を足す (最後に足す小節の position に type の音符。type が '0' なら空の小節だけ)
	bool AppendMeasures(int count, int position, char type);
	bool ChartHasBranches() const;
	void DrawNotesBranchChoice();
	// 命令を置く (ノーツエディター): 0 なら音符を置く。1: BPM・2: 拍子 (#MEASURE)・3: スクロール
	int noteCommand_ = 0;
	std::string commandValue_[4] = { "", "", "4/4", "1" }; // 命令ごとに入れる値 (BPM は空なら、その時刻の BPM)
	bool commandValueFocus_ = false; // 次のフレームで、命令の値の欄に入力する (選んでいる命令のキーをもう一度押した)
	// 描いた譜面の写し (譜面を読み直している間も、前のものを出しておく: 置いたときに点滅しない)
	class SnapNote {
	public:
		double AbsTime = 0;
		char Type = '0';
		BranchType IsBranch = BranchType::Null;
		bool DummyFlag = false;
		unsigned int RollEndIndex = 0;
	};
	class SnapMarker {   // 譜面の文に書いてある命令 1 つ (ノーツエディターの印)
	public:
		double time = 0;     // 効く時刻 (譜面の時刻)
		std::string text;    // 命令の行 (前後の空白を除いたもの)
		unsigned int color = 0;
		std::string label;   // 行の番号 (取り込み先なら "ファイル:行")
		BranchType branch = BranchType::Null; // 分岐の段の中なら、その分岐
	};
	class CommandListState { // ノーツエディターの命令の印にマウスを乗せると出す一覧 (マウスに付いて動かない。入りきらなければ、一覧の中へマウスを動かしてスクロールできる)
	public:
		std::vector<SnapMarker> items; // 並べる命令 (印から写したもの。空なら出していない)
		double time = 0;               // 曲の時刻
		float x = 0;                   // 出す位置: 左の端と、上に出すときの下の端・下に出すときの上の端
		float above = 0, below = 0;
		double until = 0;              // この時刻まで出しておく (印から一覧へマウスを動かす間に消えないように)
		bool fresh = false;            // 出したばかり (スクロールを始めに戻す)
	};
	CommandListState commandList_;
	// 命令の印 (snap_.markers の first から count 個。書き換える分岐のもの) の一覧を出す
	void ShowCommandList(size_t first, size_t count, BranchType branch, float x, float above, float below);
	void DrawCommandList();
	bool notesBpmFlow_ = false;     // ノーツエディターを BPM で流す (BPM が速いところほど音符の間を広く。editor_layout.ini に保存)
	const TimeWarp* axisWarp_ = nullptr;  // 今描いている時間軸の伸び縮み (ノーツエディターを描く間だけ)
	double AxisNow() const;         // 今の時刻 (伸び縮みした時間軸の上の。追いかけに使う)
	void UpdateSnapshotTempo(); // 今の分岐の BPM と叩く音符を写す (写しを作り直したときと、今の分岐が変わったとき)
	// 時間の範囲が重なった小節を並べる段 (分岐ごと。UpdateNotesSnapshot で作る)。
	// 小節は文の順に、空いている一番上の段へ (長さ 0 の小節は段を増やさず一番上)。音符は、その小節の段。
	// #LAYERSTART で重ねた範囲は、範囲ごとに 1 つの段にまとめる (元の流れの下に)。
	// 小節の範囲は ChartSourceMap の頭と終わり (小節の長さから決めたもの。#DELAY で次の小節が前に来たときも重なりが分かる)
	class NoteLanes {
	public:
		int count = 1;                        // 段の数
		std::vector<unsigned char> ofBarline; // 小節 (小節線の番号) の段
		std::vector<unsigned char> ofNote;    // 音符 (NotesSnapshot::notes の番号) の段
		int LaneOf(int barline) const { return barline >= 0 && barline < (int)ofBarline.size() ? ofBarline[(size_t)barline] : 0; }
	};
	class NotesSnapshot {
	public:
		std::vector<SnapNote> notes;
		std::vector<SnapMarker> markers;
		std::vector<ChartSourceMap::Measure> measures;
		std::array<NoteLanes, 4> lanes;       // (BranchType の値ごと)
		int generation = -1;                  // 写した譜面の版 (UpdateNotesSnapshot)
		// 今の分岐のもの (UpdateSnapshotTempo)
		BranchType branch = BranchType::Null; // 作ったときの、今の分岐
		std::vector<std::pair<double, double>> bpm; // BPM の変わるところ (曲の時刻, BPM)
		std::vector<TempoEstimate::NoteAnchor> tempoNotes; // 叩く音符 (ダミーを除く) の曲の時刻と拍の位置 (BPM 推定に渡す。時刻の順)
		TimeWarp warp;                        // BPM で流すときの、時間軸の伸び縮み (bpm から作る)
	};
	NotesSnapshot snap_;
	static inline constexpr int MaxNoteLanes = 8;
	static inline constexpr int VisibleNoteLanes = 3; // 1 つの段に一度に出す、重なった小節の段の数 (多ければ Alt + ホイールで縦に送る)
	std::array<float, 4> laneScroll_{};       // 重なった小節の段を縦に送った量 (段の数。BranchType の値ごと)
	int laneBarBranch_ = -1;                  // スクロールバーをつまんでいる段の分岐 (BranchType の値。-1 なら無し)
	float laneBarGrab_ = 0;                   // つまんだ所 (つまみの上の端から、段の数)
	static inline constexpr float LaneBarWidth = 8; // スクロールバーの幅 (px)
	int notesLane_ = -1;                      // マウスのある段 (ノーツエディターを描く間だけ。-1 なら決めない)
	// 時刻 chartTime の、書き換える分岐の小節 (notesLane_ があれば、その段の小節)
	const ChartSourceMap::Measure* MeasureForEdit(double chartTime) const;

	// 連打・風船: 1 回目に置いた端 (2 回目に置いた位置との間が連打になる)
	class RollStart {
	public:
		int barline = 0;            // 小節 (小節線の番号)
		int grid = 1;               // その小節を何等分した
		int position = 0;           //   何番目か
	};
	std::optional<RollStart> rollStart_;

	// エクスプローラー・インスペクター
	std::string explorerFile_;      // エクスプローラーのフォルダを決めたときの、開いているファイル
	std::string explorerRoot_;      // エクスプローラーに出すフォルダ
	// エクスプローラーで新しく作るもの (右クリックの「新しいフォルダ」「新しいファイル」。名前を入れる窓)
	class NewEntryState {
	public:
		std::string folder;         // 作るところ (空なら作っていない)
		bool isFolder = false;
		std::string name;
		std::string error;
		bool openRequested = false; // 次に窓を開く
	};
	NewEntryState newEntry_;
	// .tja を .tmg に変換する (「ファイル」のメニュー。作るファイルの名前を入れる窓)
	class ConvertState {
	public:
		std::string path;           // 変換する .tja (空なら変換していない)
		std::string name;           // 作るファイルの名前
		std::string error;
		bool openRequested = false; // 次に窓を開く
	};
	ConvertState convert_;
	void BeginConvert(const Document& doc);
	void DrawConvertPopup();
	bool ConvertToTmg(); // convert_ のとおりに作って開く (できなければ convert_.error に理由)
	// #JPOSSCROLL を #JPOSSTART〜#JPOSEND に書き直す窓 (メニューの「編集」)。譜面を何度か読むので、裏で行う
	class JposConvert {
	public:
		std::string path;           // 書き直すファイル (空なら書き直していない)
		int version = -1;           // 裏に渡した文 (そのタブの editVersion)
		bool snap = false;          // 動き終わりを音符にそろえる
		bool openRequested = false; // 次に窓を開く
		bool finished = false;      // 書き直した (残したものを見せている)
		std::string error;
		std::thread worker;
		std::atomic<bool> done = false;
		JposScrollConverter::Result result;
	};
	JposConvert jposConvert_;
	void BeginJposConvert(const Document& doc);
	void DrawJposConvertPopup();
	void StartJposConvert();
	void FinishJposConvert(); // 裏の処理が終わったら、文を書き換える
	void JoinJposConvert();
	// 選んだ範囲の命令を消して整える窓 (メニューの「編集」と、テキストの右クリック)
	class CommandClean {
	public:
		std::string path;           // 整えるファイル (空なら整えていない)
		int version = -1;           // 下の行を取ったときの文 (そのタブの editVersion)
		std::vector<std::string> lines;
		ChartLines expanded;
		int first = 0, last = -1;   // 選んだ行
		std::vector<CommandRemover::Kind> kinds;
		bool names = false;         // 範囲の中に、名前を作る命令 (#VARIABLE など) がある
		CommandRemover::Result result; // 今の選び方で整えたもの (窓に数を出す)
		bool openRequested = false; // 次に窓を開く
		// 選び方 (次に開いたときも同じ)
		std::map<std::string, bool> chosen; // 既定から変えた種類 (既定: 見た目の命令は消す・ほかは残す)
		CommandRemover::Options options;
	};
	CommandClean clean_;
	void BeginCommandClean(const Document& doc);
	void DrawCommandCleanPopup();
	void PreviewCommandClean(); // clean_.result を作り直す
	void ApplyCommandClean();
	void NewEntryMenuItems(const std::string& folder); // 右クリックのメニューの「新しいフォルダ...」「新しいファイル...」
	void DrawNewEntryPopup();
	bool CreateNewEntry();
	// エクスプローラーで選んでいるもの (クリックした行)・切り取り / コピーしたもの・名前を変える窓・ごみ箱へ移すかの確かめ
	std::string explorerSelected_;
	class ExplorerClip {
	public:
		std::string path; // (空なら無い)
		bool cut = false;
	};
	ExplorerClip explorerClip_;
	class RenameState {
	public:
		std::string path;           // 名前を変えるもの (空なら変えていない)
		std::string name;
		std::string error;
		bool openRequested = false;
	};
	RenameState rename_;
	std::string trashRequest_;      // ごみ箱へ移してよいか確かめるもの (空なら無い)
	bool trashOpenRequested_ = false;
	// 一覧を描いた後に行う操作 (一覧を描いている間に書き換えると、描いている一覧が無くなるため)
	class ExplorerAction {
	public:
		enum class Kind { None, Paste, Move, Copy, Trash } kind = Kind::None;
		std::string path;   // 移す・写す・消すもの
		std::string folder; // 貼り付ける・移す先
	};
	ExplorerAction explorerAction_;
	// 描いた行 (ウィンドウの座標) と、そこへ落としたときの先のフォルダ (OS から落としたファイルの先を決める)
	class ExplorerRow {
	public:
		float left = 0, top = 0, right = 0, bottom = 0;
		std::string folder;
	};
	std::vector<ExplorerRow> explorerRows_;
	// 1 行 (フォルダ・ファイル) の、選ぶ・ドラッグで移す・右クリックのメニュー (parent: そのものがあるフォルダ)
	void ExplorerEntryItem(const std::string& path, const std::string& parent, bool folder);
	void EntryMenuItems(const std::string& path, const std::string& parent, bool folder);
	void ExplorerShortcuts(const std::string& root);
	void RunExplorerAction();
	// from を folder の中へ移す・写す (同じ名前があれば「名前 (2)」)。できたら true
	bool TransferEntry(const std::string& from, const std::string& folder, bool copy);
	bool RenameEntry(const std::string& path, const std::string& name, std::string& error);
	bool TrashEntry(const std::string& path);
	// path (かその中) を、移す・名前を変える・消すことができないか (未保存のタブ・読み込んでいる譜面がある)。できなければ reason に理由
	bool EntryLocked(const std::string& path, std::string& reason) const;
	void RepointDocuments(const std::string& from, const std::string& to); // (開いているタブのパスを、移した先に)
	void DrawRenamePopup();
	void DrawTrashPopup();
	void AcceptExplorerDrops(const std::string& root);
	std::map<std::string, std::vector<FolderEntry>> folders_;
	bool inspectorFollowsTimeline_ = false; // インスペクターをタイムラインの小節に合わせる (false ならテキストのカーソル)
	int inspectorCenter_ = -1;      // インスペクターの真ん中の行 (変わったら、その行が見えるように送る)
	std::pair<std::string, int> inspectorShape_; // インスペクターの時刻が今の文と合っていたときの、ファイルと行の数

	static inline constexpr double MinPxPerSec = 4;
	static inline constexpr double MaxPxPerSec = 4000;
	static inline constexpr double StatusDuration = 6.0; // 知らせを出しておく秒数
};

} // namespace tmg
