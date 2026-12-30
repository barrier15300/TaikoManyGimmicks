#include "EditorUi/ChartEditor.h"
#include "Editor/ProfileScope.h"
#include "App/GameContext.h"
#include <chrono>
#include <cstdio>
#include "App/SettingActions.h"
#include "Scenes/PlayingScene.h"
#include "App/ChartSetup.h"
#include "Chart/ChartCommand.h"
#include "Chart/ChartSource.h"
#include "Chart/ChartLint.h"
#include "Sdl/EditorWindow.h"
#include "Core/Dialog.h"
#include "Util/FileIo.h"
#include "Chart/ChartSyntax.h"
#include "Util/NumberParse.h"
#include "Util/Text.h"
#include "Util/WorkerThread.h"
#include "Editor/EditorKeys.h"

#include "EditorUi/ChartEditorUi.h"

#if TMG_EDITOR
#include "Editor/ChartHighlight.h"
#include "EditorUi/ChartEditorDraw.h"
#include "Gui/TextEditor.h"
#include "Util/TextLines.h"
#else
// (エディターの入っていないビルド: unique_ptr を消せるように)
namespace tmg {
class EditorKeymap {};
}
namespace tmg::gui {
class Gui {};
class TextEditor {};
} // namespace tmg::gui
#endif

namespace tmg {

namespace {

} // namespace

namespace {

constexpr int kWindowWidth = 1440;  // エディターのウィンドウの初めの大きさ
constexpr int kWindowHeight = 880;
constexpr char kWindowTitle[] = "TMG Editor";
constexpr char kLayoutFile[] = "editor_layout.ini"; // 並べ方 (作業フォルダ。config.json と同じところ)
#if TMG_EDITOR
// 動作確認用: 入力の列の中の、キーとして押すもの (TMG_EDITOR_TEST_TYPE の "\" と escape の 2 文字。列の中では code の 1 文字)
class TestKey {
public:
	char escape;
	char code;
	gui::Key key;
	int mods;
};
constexpr TestKey kTestKeys[] = {
	{ 't', '\t', gui::Key::Tab, 0 }, { 'n', '\n', gui::Key::Enter, 0 }, { 'b', '\x01', gui::Key::Backspace, 0 }, { 'B', '\x02', gui::Key::Backspace, gui::Shift },
	{ 'D', '\x03', gui::Key::Delete, 0 }, { 'e', '\x04', gui::Key::Escape, 0 }, { 'c', '\x05', gui::Key::C, gui::Ctrl }, { 'x', '\x06', gui::Key::X, gui::Ctrl },
	{ 'v', '\x07', gui::Key::V, gui::Ctrl }, { 'z', '\x08', gui::Key::Z, gui::Ctrl }, { 'y', '\x0b', gui::Key::Y, gui::Ctrl },
	{ 'U', '\x0c', gui::Key::UpArrow, gui::Shift | gui::Alt }, { 'N', '\x0e', gui::Key::DownArrow, gui::Shift | gui::Alt },
	{ 'L', '\x0f', gui::Key::LeftArrow, gui::Shift | gui::Alt }, { 'R', '\x10', gui::Key::RightArrow, gui::Shift | gui::Alt },
	{ 'l', '\x14', gui::Key::LeftArrow, 0 }, { 'u', '\x15', gui::Key::UpArrow, 0 }, { 'h', '\x16', gui::Key::Home, 0 }, { 'E', '\x17', gui::Key::End, 0 },
	{ '>', '\x18', gui::Key::RightArrow, gui::Shift }, { '<', '\x19', gui::Key::LeftArrow, gui::Shift }, { ']', '\x1a', gui::Key::RightArrow, gui::Ctrl | gui::Shift },
	{ 'w', '\x1b', gui::Key::RightArrow, gui::Ctrl }, { 'W', '\x1c', gui::Key::LeftArrow, gui::Ctrl },
	{ '+', '\x7f', gui::Key::DownArrow, gui::Ctrl | gui::Alt }, { 'S', '\x80', gui::Key::Tab, gui::Shift }, { 'H', '\x81', gui::Key::Home, gui::Ctrl },
	{ 'k', '\x86', gui::Key::D, gui::Ctrl }, { 'K', '\x87', gui::Key::L, gui::Ctrl | gui::Shift }, { 'g', '\x88', gui::Key::F12, 0 }, { 'X', '\x89', gui::Key::X, gui::Ctrl | gui::Shift },
	{ '1', '\x82', gui::Key::UpArrow, gui::Alt }, { '2', '\x83', gui::Key::DownArrow, gui::Alt }, { '3', '\x84', gui::Key::LeftArrow, gui::Alt }, { '4', '\x85', gui::Key::RightArrow, gui::Alt },
	{ 'A', '\x1d', gui::Key::DownArrow, gui::Shift }, { 'Q', '\x1e', gui::Key::UpArrow, gui::Shift }, { '$', '\x1f', gui::Key::End, gui::Shift },
	{ 'r', '\x11', gui::Key::RightArrow, 0 }, { 'd', '\x12', gui::Key::DownArrow, 0 }, { 's', '\x13', gui::Key::S, gui::Ctrl },
};

#endif

// 改行を "\n" にそろえる (エディターの中は "\n" だけ。"\r\n" と、"\r" だけの改行も "\n" に)
std::string StripCarriageReturns(std::string_view text) {
	std::string out;
	out.reserve(text.size());
	for (size_t i = 0; i < text.size(); ++i) {
		if (text[i] != '\r') { out += text[i]; }
		else if (i + 1 >= text.size() || text[i + 1] != '\n') { out += '\n'; } // ("\r" だけの改行)
	}
	return out;
}

// "\n" を newline にする (保存するとき)
std::string WithNewlines(const std::string& text, const std::string& newline) {
	if (newline == "\n") { return text; }
	std::string out;
	out.reserve(text.size() + text.size() / 16);
	for (char c : text) {
		if (c == '\n') { out += newline; }
		else { out += c; }
	}
	return out;
}

// ファイルの改行 ("\r\n"・"\n"・"\r" だけ のうち、いちばん多いもの)
std::string DetectNewline(std::string_view text) {
	size_t crlf = 0, lf = 0, cr = 0;
	for (size_t i = 0; i < text.size(); ++i) {
		if (text[i] == '\r') {
			if (i + 1 < text.size() && text[i + 1] == '\n') { ++crlf; ++i; }
			else { ++cr; }
		}
		else if (text[i] == '\n') { ++lf; }
	}
	if (cr > crlf && cr > lf) { return "\r"; }
	return crlf > lf ? "\r\n" : "\n";
}

std::filesystem::file_time_type WriteTimeOf(const std::string& path) {
	std::error_code error;
	const auto time = std::filesystem::last_write_time(Encoding::ToPath(path), error);
	return error ? std::filesystem::file_time_type{} : time;
}

} // namespace

const char* EditorUi::EncodingName(TextEncoding encoding) {
	switch (encoding) {
	case TextEncoding::Utf16LE: return "UTF-16 LE";
	case TextEncoding::Utf16BE: return "UTF-16 BE";
	case TextEncoding::ShiftJis: return "Shift-JIS";
	case TextEncoding::Utf8:
	default: return "UTF-8";
	}
}

std::string EditorUi::FileNameOf(const std::string& path) {
	return Encoding::FromPath(Encoding::ToPath(path).filename());
}

std::string EditorUi::Seconds(double value) {
	return std::format("{:.3f}", value);
}

namespace {

// UTF-8 の先頭のバイトから、その文字のバイト数
size_t Utf8Length(unsigned char c) {
	if ((c & 0xE0) == 0xC0) { return 2; }
	if ((c & 0xF0) == 0xE0) { return 3; }
	if ((c & 0xF8) == 0xF0) { return 4; }
	return 1;
}

} // namespace

const char* EditorUi::CourseName(int course) {
	return course >= 0 && course < (int)std::size(CourseInfo::kNames) ? CourseInfo::kNames[course] : "?";
}

size_t EditorUi::IndexOfColumn(std::string_view line, int column, int tabSize) {
	int col = 0;
	size_t i = 0;
	while (i < line.size() && col < column) {
		const auto c = (unsigned char)line[i];
		col = c == '\t' ? (col / tabSize) * tabSize + tabSize : col + 1;
		i += Utf8Length(c);
	}
	return (std::min)(i, line.size());
}

int EditorUi::ColumnOfIndex(std::string_view line, size_t index, int tabSize) {
	int col = 0;
	for (size_t i = 0; i < line.size() && i < index;) {
		const auto c = (unsigned char)line[i];
		col = c == '\t' ? (col / tabSize) * tabSize + tabSize : col + 1;
		i += Utf8Length(c);
	}
	return col;
}

ChartEditor::Document::Document([[maybe_unused]] gui::Gui& ui) {
#if TMG_EDITOR
	text = std::make_unique<gui::TextEditor>(ui);
	text->SetColors(ChartHighlight::Colors());
#endif
}

ChartEditor::Document::~Document() = default;

ChartEditor::ChartEditor(GameContext& ctx) : ctx_(ctx) {
	panelOpen_.fill(true);
	ui_ = std::make_unique<gui::Gui>();
	keys_ = std::make_unique<EditorKeymap>();
}

ChartEditor::~ChartEditor() {
	if (lint_.worker.joinable()) { lint_.worker.join(); }
	draftJob_.Join();
	transform_.preview.job.Join();
	JoinTempo();
	JoinJposConvert();
	CloseWindow();
}

void ChartEditor::CloseWindow() {
#if TMG_EDITOR
	ui_->Close();
#endif
	ui::CloseEditorWindow();
}

bool ChartEditor::IsOpen() const { return ui::EditorWindowIsOpen(); }

bool ChartEditor::CanOpen(std::string& reason) const {
	const ChartData& cd = ctx_.session.chart;
	if (!ui::EditorAvailable()) {
		reason = ctx_.lang.Tr("このビルドには譜面エディターが入っていません (CMake の TMG_EDITOR)");
		return false;
	}
	if (!ctx_.config.ChartCreateMode) {
		reason = ctx_.lang.Tr("譜面エディターは譜面制作モード (ChartCreateMode) のときに開けます");
		return false;
	}
	if (!ctx_.scene.Is(SceneId::Playing) || cd.SourcePath.empty()) {
		reason = ctx_.lang.Tr("譜面エディターは譜面を読み込んでから開けます");
		return false;
	}
	return true;
}

std::string ChartEditor::Open(bool activate) {
	std::string error;
	if (IsOpen()) {
		ui::OpenEditorWindow(kWindowTitle, window_, activate, error); // 前に出す
		return "";
	}
	if (!CanOpen(error)) { return error; }
	const ChartData& cd = ctx_.session.chart;
	// 前に開いた文書は残す (未保存の変更も、閉じる前の続きから)。読み込んでいる譜面のファイルは無ければ開く
	if (OpenDocument(cd.SourcePath, true, error) == nullptr) {
		return ctx_.lang.Format("譜面のファイルを開けません: {0}", error);
	}
	ReadWindowPlacement();
	if (!ui::OpenEditorWindow(kWindowTitle, window_, activate, error)) {
		return ctx_.lang.Format("譜面エディターのウィンドウを開けません: {0}", error);
	}
	ctx_.EnterCreateModeForEditor(); // (閉じた後に開き直した: 譜面から離れても切らない)
	LoadLayout();
	if (cd.SourcePath != syncedChart_) { ForgetPreviousChart(); } // (閉じている間に別の譜面へ移った)
	syncedChart_ = cd.SourcePath;
	folders_.clear(); // (エクスプローラーのフォルダの中身は、開くたびに読み直す)
	tiles_ = SpectrumTiles{};
	spectrumInput_ = spectrum_;
	wave_.Load(cd.SongPath, spectrum_);
	follow_ = true;
	followOffset_ = 0;
	followTarget_ = std::numeric_limits<double>::quiet_NaN();
	viewStart_ = SongNow() - 1;
	notesAxis_.viewStart = viewStart_;
	notesAxis_.followOffset = 0;
	notesAxis_.followTarget = std::numeric_limits<double>::quiet_NaN();
	confirm_ = Confirm::None;
	mapStale_ = true;
	return "";
}

void ChartEditor::Close() {
	if (lint_.worker.joinable()) { lint_.worker.join(); }
	draftJob_.Join();
	transform_.preview.job.Join();
	JoinTempo();
	JoinJposConvert();
	ClearScrub();
	ResetDraft();
	lint_.doc = nullptr;
	if (IsOpen()) {
		SaveLayout(true);
		// (譜面制作モードは、エディターで譜面を作るためのもの。閉じたら、今の譜面から離れるときに切る:
		// 入れたままだと、次の演奏も止まった状態で開き、成績が残らない)
		ctx_.LeaveCreateModeLater();
	}
	CloseWindow();
	tiles_ = SpectrumTiles{};
	confirm_ = Confirm::None;
	confirmDoc_ = nullptr;
	closeAfterFrame_ = false;
}

bool ChartEditor::TakeReloadRequest() {
	const bool requested = reloadRequested_;
	reloadRequested_ = false;
	return requested;
}

bool ChartEditor::TakePlayRequest(int& barline) {
	if (playRequest_ < 0) { return false; }
	barline = playRequest_;
	playRequest_ = -1;
	return true;
}

bool ChartEditor::TakePlayTimeRequest(double& chartTime) {
	if (playTimeRequest_ < 0) { return false; }
	chartTime = playTimeRequest_;
	playTimeRequest_ = -1;
	return true;
}

bool ChartEditor::TakeBarMoveRequest(int& barline) {
	if (barMoveRequest_ < 0) { return false; }
	barline = barMoveRequest_;
	barMoveRequest_ = -1;
	return true;
}

void ChartEditor::ReportLoadError(const ChartDiagnosis& error, const std::string& chartPath, int course) {
	const Localization& lang = ctx_.lang;
	loadError_.active = true;
	loadError_.path = error.path;
	loadError_.chart = chartPath;
	loadError_.course = course;
	loadError_.line = error.line;
	loadError_.text = error.Reason(lang);
	SetStatus(error.line > 0 ? lang.Format("読み込めませんでした ({0} 行目): {1}", error.line, loadError_.text) : lang.Format("読み込めませんでした: {0}", loadError_.text), true);
#if TMG_EDITOR
	// そのファイルを開いて、エラーの行へ
	std::string openError;
	if (Document* doc = error.path.empty() ? nullptr : OpenDocument(error.path, true, openError)) {
		UpdateErrorMarkers(*doc);
		if (error.line > 0) { JumpToLine(*doc, error.line - 1); }
	}
#endif
}

void ChartEditor::ClearLoadError() {
	loadError_ = LoadErrorState{};
	retryRequested_ = false;
#if TMG_EDITOR
	for (auto& doc : docs_) { UpdateErrorMarkers(*doc); }
#endif
}

bool ChartEditor::TakeCourseRequest(int& course) {
	if (courseRequest_ < 0) { return false; }
	course = courseRequest_;
	courseRequest_ = -1;
	return true;
}

bool ChartEditor::TakeRetryRequest() {
	const bool requested = retryRequested_;
	retryRequested_ = false;
	return requested;
}

void ChartEditor::ReportLoadWarnings(const std::vector<std::string>& warnings, size_t total) {
	loadWarnings_ = warnings;
	loadWarningTotal_ = total;
	if (warnings.empty()) { return; }
	SetStatus(ctx_.lang.Format("読めましたが、知らせが {0} 件あります (テキストの上に出しています)", (int)total));
}

bool ChartEditor::TakeLoadRequest(std::string& path, int& course) {
	if (loadRequest_.empty()) { return false; }
	course = loadRequestCourse_;
	path = std::move(loadRequest_);
	loadRequest_.clear();
	return true;
}

bool ChartEditor::TakeStopRequest() {
	const bool requested = stopRequested_;
	stopRequested_ = false;
	return requested;
}

void ChartEditor::PlayFromCursor() {
#if TMG_EDITOR
	const ChartData& cd = ctx_.session.chart;
	const Localization& lang = ctx_.lang;
	if (!ctx_.config.ChartCreateMode || !ctx_.scene.Is(SceneId::Playing)) {
		SetStatus(lang.Tr("再生できるのは、譜面制作モードで譜面を開いているときだけです"), true);
		return;
	}
	if (!cd.ChartCreateMode) {
		// 再生中: 止める
		stopRequested_ = true;
		playPending_ = false;
		SetStatus(lang.Tr("再生を止めました"));
		return;
	}
	// カーソルの行 (読み込んでいる譜面のタブを選んでいるとき。ほかのタブや、時間軸のパネルを選んでいるときは今の小節から)
	Document* chart = ChartDocument();
	Document* active = ActiveDocument();
	const int line = chart != nullptr && active != nullptr && IsChartFile(active->path) && !axisFocused_ && !transform_.focused ? active->text->GetCursorPosition().line : -1;
	// (時刻を送っていれば、その時刻から)
	if (line < 0 && scrub_) {
		PlayFromTime(*scrub_);
		return;
	}
	ClearScrub();
	if (SaveBeforePlay(line, -1, std::nullopt)) { return; }
	RequestPlayAtLine(line >= 0 ? active->path : std::string(), line);
#endif
}

void ChartEditor::PlayFromTime(double songTime) {
	const ChartData& cd = ctx_.session.chart;
	if (!ctx_.config.ChartCreateMode || !ctx_.scene.Is(SceneId::Playing)) {
		SetStatus(ctx_.lang.Tr("再生できるのは、譜面制作モードで譜面を開いているときだけです"), true);
		return;
	}
	if (!cd.ChartCreateMode) {
		stopRequested_ = true;
		SetStatus(ctx_.lang.Tr("再生を止めました"));
		return;
	}
	if (SaveBeforePlay(-1, -1, songTime)) { return; }
	playTimeRequest_ = (std::max)(0.0, songTime + cd.BlankTime);
	SetStatus(ctx_.lang.Format("{0} 秒から再生します", EditorUi::Seconds(songTime)) + KeyHint(EditorKey::Play, TrKey("{0} で止める")));
}

bool ChartEditor::SaveBeforePlay(int line, int barline, std::optional<double> songTime) {
	// 未保存の変更があれば、保存して読み直してから再生する (UpdatePendingPlay。ノーツエディターで置いたものも、F5 で保存される)
	Document* chart = ChartDocument();
	if (chart == nullptr || !ChartDirty()) { return false; }
	if (!Save(*chart)) { return true; }
	playPending_ = true;
	playPendingLine_ = line;
	playPendingPath_ = line >= 0 && ActiveDocument() != nullptr ? ActiveDocument()->path : std::string();
	playPendingBarline_ = barline;
	playPendingTime_ = songTime;
	return true;
}

bool ChartEditor::AlignBarlineTo(int barline, double songTime) {
#if TMG_EDITOR
	const Localization& lang = ctx_.lang;
	const ChartData& cd = ctx_.session.chart;
	std::string reason;
	Document* doc = ChartDocument();
	if (doc == nullptr || !CanEditChart(reason)) {
		SetStatus(reason, true);
		return false;
	}
	if (barline < 1 || barline >= (int)cd.BarlineDatas.size()) {
		SetStatus(lang.Format("小節 {0} はありません", barline), true);
		return false;
	}
	// OFFSET は「最初の小節が曲の -OFFSET 秒」なので、小節を後ろへ delta 秒ずらすには OFFSET から delta を引く
	const double delta = songTime - (cd.BarlineDatas[(size_t)barline].AbsTime - cd.BlankTime);
	if (!std::isfinite(delta)) {
		SetStatus(lang.Format("小節 {0} の時刻が決まらないので、合わせられません", barline), true);
		return false;
	}
	// 今の OFFSET の行を、ゲームと同じ読み方で探す (名前の前後の空白と行の終わりのコメントを除く。いくつもあれば最後のもの)
	int offsetLine = -1, insertAt = 0;
	double offset = 0;
	bool readable = true;
	std::string offsetIndent, offsetComment;
	for (int i = 0; i < doc->text->GetTotalLines(); ++i) {
		const std::string& line = doc->text->GetLineText(i);
		const std::string_view body = Text::RemoveCommentView(line);
		const std::string_view trimmed = Text::TrimView(body);
		if (trimmed.starts_with("#START")) { break; }
		if (trimmed.starts_with("BPM:") || trimmed.starts_with("TITLE:")) { insertAt = i + 1; }
		const size_t colon = trimmed.find(':');
		if (colon == std::string_view::npos || Text::TrimView(trimmed.substr(0, colon)) != "OFFSET") { continue; }
		offsetLine = i;
		readable = NumberParse::TryDouble(std::string(Text::TrimView(trimmed.substr(colon + 1))), offset);
		offsetIndent = line.substr(0, line.find("OFFSET"));
		offsetComment = line.substr(body.size()); // (行の終わりのコメントは残す)
	}
	if (offsetLine >= 0 && !readable) {
		// (読めない値を 0 とみなして書き換えると、でたらめな OFFSET になる)
		SetStatus(lang.Format("{0} 行目の OFFSET の値を読めないので、書き換えません", offsetLine + 1), true);
		return false;
	}
	const double value = std::round((offset - delta) * 1000) / 1000; // (1ms に丸める)
	const std::string text = "OFFSET:" + NumberParse::ToString(value == 0 ? 0.0 : value);
	if (offsetLine >= 0) {
		ReplaceLine(*doc, offsetLine, offsetIndent + text + (offsetComment.empty() ? "" : " " + offsetComment));
	}
	else {
		const gui::TextPos at(insertAt, 0);
		doc->text->ReplaceRange(at, at, text + "\n");
		AfterProgrammaticEdit(*doc);
	}
	if (!Save(*doc)) { return false; }
	SetStatus(lang.Format("OFFSET を {0} にしました (小節 {1} の頭を {2} 秒に)", NumberParse::ToString(value), barline, EditorUi::Seconds(songTime)));
	return true;
#else
	(void)barline;
	(void)songTime;
	return false; // (エディターを入れない構成では文を持たない)
#endif
}

void ChartEditor::PlayFromBarline(int barline) {
	const ChartData& cd = ctx_.session.chart;
	if (!ctx_.config.ChartCreateMode || !ctx_.scene.Is(SceneId::Playing)) {
		SetStatus(ctx_.lang.Tr("再生できるのは、譜面制作モードで譜面を開いているときだけです"), true);
		return;
	}
	if (!cd.ChartCreateMode) {
		stopRequested_ = true;
		SetStatus(ctx_.lang.Tr("再生を止めました"));
		return;
	}
	ClearScrub();
	if (SaveBeforePlay(-1, barline, std::nullopt)) { return; }
	playRequest_ = std::clamp(barline, 0, (std::max)(0, (int)cd.BarlineDatas.size() - 1));
	SetStatus(ctx_.lang.Format("小節 {0} から再生します", playRequest_) + KeyHint(EditorKey::Play, TrKey("{0} で止める")));
}

void ChartEditor::RequestPlayAtLine(const std::string& path, int line) {
	const ChartData& cd = ctx_.session.chart;
	int barline = cd.BarlineIndex;
	const Document* chart = ChartDocument();
	if (line >= 0 && chart != nullptr && MapUsable(*chart)) {
		int found = 0;
		double time = 0;
		if (loaded_->map.PositionOfLine(loaded_->source.lines, loaded_->source.IndexOf(path, line), found, time)) { barline = found; }
	}
	playRequest_ = barline;
	SetStatus(ctx_.lang.Format("小節 {0} から再生します", barline) + KeyHint(EditorKey::Play, TrKey("{0} で止める")));
}

void ChartEditor::UpdatePendingPlay() {
	if (!playPending_) { return; }
	const ChartData& cd = ctx_.session.chart;
	if (!ctx_.scene.Is(SceneId::Playing) && !ctx_.scene.Is(SceneId::ChartLoad)) {
		playPending_ = false; // (読み直せなかった)
		return;
	}
	// 読み直しが済んで、止めた演奏画面に戻ったら
	if (reloadRequested_ || mapStale_ || !ctx_.scene.Is(SceneId::Playing) || !cd.ChartCreateMode) { return; }
	playPending_ = false;
	if (playPendingTime_) { PlayFromTime(*playPendingTime_); }
	else if (playPendingBarline_ >= 0) { PlayFromBarline(playPendingBarline_); }
	else { RequestPlayAtLine(playPendingPath_, playPendingLine_); }
}

void ChartEditor::SetStatus(std::string text, bool error) {
	status_ = std::move(text);
	statusError_ = error;
	statusTimer_.Start();
}

std::string ChartEditor::KeyHint(EditorKey key, const char* sentence) const {
#if TMG_EDITOR
	const std::string name = keys_->Name(key);
	return name.empty() ? std::string() : " (" + ctx_.lang.Format(sentence, name) + ")";
#else
	(void)key;
	(void)sentence;
	return {};
#endif
}

std::vector<std::string> ChartEditor::CurrentLines(const Document& doc) const {
#if TMG_EDITOR
	return doc.text->GetTextLines();
#else
	(void)doc;
	return {};
#endif
}

// エディターの今の文 (行を "\n" でつなぐ)
std::optional<std::string> ChartEditor::FileBytes(const Document& doc, const std::string& text) {
	std::optional<std::string> encoded = Encoding::Encode(WithNewlines(text, doc.newline), doc.encoding);
	if (encoded) { encoded->insert(0, doc.bom); }
	return encoded;
}

std::string ChartEditor::CurrentText(const Document& doc) const {
	std::string text;
#if TMG_EDITOR
	text.reserve(doc.savedText.size() + 256);
	for (int i = 0; i < doc.text->GetTotalLines(); ++i) {
		if (i > 0) { text += '\n'; }
		text += doc.text->GetLineText(i);
	}
#else
	(void)doc;
#endif
	return text;
}

double ChartEditor::SongNow() const {
	const ChartData& cd = ctx_.session.chart;
	return cd.NowTime - cd.BlankTime;
}

// ------------------------------------------------------------
// 文書
// ------------------------------------------------------------

ChartEditor::Document* ChartEditor::FindDocument(const std::string& path) {
	const std::string key = ChartSource::PathKey(path);
	for (auto& doc : docs_) {
		if (doc->path == path || ChartSource::PathKey(doc->path) == key) { return doc.get(); }
	}
	return nullptr;
}

bool ChartEditor::IsChartFile(const std::string& path) const {
	return IsLoadedChart(path) || loaded_->source.FileIndex(path) >= 0 || (draft_ != nullptr && draft_->text->source.FileIndex(path) >= 0);
}

bool ChartEditor::IsLoadedChart(const std::string& path) const {
	const std::string& chart = ctx_.session.chart.SourcePath;
	return !chart.empty() && (path == chart || ChartSource::PathKey(path) == ChartSource::PathKey(chart));
}

bool ChartEditor::ChartDirty() const {
	return std::any_of(docs_.begin(), docs_.end(), [this](const auto& doc) { return doc->dirty && IsChartFile(doc->path); });
}

bool ChartEditor::HasUnsavedChanges() const {
	return std::any_of(docs_.begin(), docs_.end(), [](const auto& doc) { return doc->dirty; });
}

bool ChartEditor::ConfirmQuit() const {
	if (!HasUnsavedChanges()) { return true; }
	return Dialog::Confirm(ctx_.lang.Tr("譜面エディターに、保存していない変更があります。\n保存せずに終了しますか？"), ctx_.lang.Tr("譜面エディター"), ctx_.lang);
}

std::map<std::string, std::string> ChartEditor::ChartTexts(bool saved) const {
	std::map<std::string, std::string> texts;
	for (const auto& doc : docs_) {
		if (!IsLoadedChart(doc->path) && IsChartFile(doc->path)) { texts[ChartSource::PathKey(doc->path)] = saved ? doc->savedText : CurrentText(*doc); }
	}
	return texts;
}

void ChartEditor::JumpToChartLine(const ChartLines& source, int line) {
	if (line < 0 || line >= (int)source.lines.size()) { return; }
	std::string error;
	Document* doc = OpenDocument(source.PathOf(line), true, error);
	if (doc == nullptr) {
		SetStatus(error, true);
		return;
	}
	JumpToLine(*doc, source.FileLineOf(line));
}

std::string ChartEditor::ChartLineLabel(const ChartLines& source, int line) const {
	if (line < 0 || line >= (int)source.lines.size()) { return "-"; }
	const std::string number = std::to_string(source.FileLineOf(line) + 1);
	return source.files[(size_t)line] == 0 ? number : EditorUi::FileNameOf(source.PathOf(line)) + ":" + number;
}

void ChartEditor::ReplaceDocumentLines(Document& doc, const std::vector<std::string>& before, const std::vector<std::string>& after) {
#if TMG_EDITOR
	// 違う行の範囲だけを置き換える (テキストの「元に戻す」で戻せるように)
	size_t head = 0;
	while (head < before.size() && head < after.size() && before[head] == after[head]) { ++head; }
	size_t tail = 0;
	while (tail < before.size() - head && tail < after.size() - head && before[before.size() - 1 - tail] == after[after.size() - 1 - tail]) { ++tail; }
	std::string text;
	for (size_t i = head; i < after.size() - tail; ++i) { text += after[i] + "\n"; }
	const size_t end = before.size() - tail; // (置き換える行の終わり。この行の頭まで)
	if (end < before.size()) {
		doc.text->ReplaceRange(gui::TextPos((int)head, 0), gui::TextPos((int)end, 0), text);
	}
	else if (head > 0) {
		// (終わりまで: 前の行の終わりから置き換える。終わりの改行は付けない)
		if (!text.empty()) { text.pop_back(); }
		doc.text->ReplaceRange(gui::TextPos((int)head - 1, (std::numeric_limits<int>::max)()), gui::TextPos((int)before.size() - 1, (std::numeric_limits<int>::max)()), "\n" + text);
	}
	else {
		if (!text.empty()) { text.pop_back(); }
		doc.text->ReplaceRange(gui::TextPos(0, 0), gui::TextPos((int)before.size() - 1, (std::numeric_limits<int>::max)()), text);
	}
	AfterProgrammaticEdit(doc);
#else
	(void)doc;
	(void)before;
	(void)after;
#endif
}

ChartEditor::Document* ChartEditor::ActiveDocument() {
	return activeDoc_ >= 0 && activeDoc_ < (int)docs_.size() ? docs_[(size_t)activeDoc_].get() : nullptr;
}

ChartEditor::Document* ChartEditor::ChartDocument() {
	const std::string& path = ctx_.session.chart.SourcePath;
	return path.empty() ? nullptr : FindDocument(path);
}

const ChartEditor::Document* ChartEditor::ChartDocument() const {
	const std::string& path = ctx_.session.chart.SourcePath;
	if (path.empty()) { return nullptr; }
	auto it = std::find_if(docs_.begin(), docs_.end(), [&](const auto& doc) { return doc->path == path; });
	if (it == docs_.end()) { it = std::find_if(docs_.begin(), docs_.end(), [&](const auto& doc) { return IsLoadedChart(doc->path); }); }
	return it != docs_.end() ? it->get() : nullptr;
}

ChartEditor::Document* ChartEditor::CourseDocument() { return loadError_.active ? FindDocument(loadError_.chart) : ChartDocument(); }

const ChartData& ChartEditor::NotesChart() const { return NotesUseDraft() ? draft_->chart : ctx_.session.chart; }

ChartEditor::Document* ChartEditor::OpenDocument(const std::string& path, bool select, std::string& error) {
	Document* doc = FindDocument(path);
	if (doc == nullptr) {
		auto created = std::make_unique<Document>(*ui_);
#if TMG_EDITOR
		created->text->SetKeys(&keys_->TextTable());
		created->text->SetLineClipboard(&lineClipboard_);
#endif
		if (!LoadDocument(*created, path, error)) { return nullptr; }
		docs_.push_back(std::move(created));
		++chartTextsVersion_;
		doc = docs_.back().get();
	}
	if (select) {
		for (size_t i = 0; i < docs_.size(); ++i) {
			if (docs_[i].get() == doc) { selectDoc_ = (int)i; }
		}
		// (テキストのパネルが隠れていても、すぐに「選んでいるタブ」にする: エクスプローラーなどが新しい文書に付いてくるように)
		activeDoc_ = selectDoc_;
	}
	return doc;
}

bool ChartEditor::LoadDocument(Document& doc, const std::string& path, std::string& error, bool keepView) {
	const ProfileScope profile("loadDocument");
	const std::optional<std::string> bytes = FileIo::ReadFileBytes(Encoding::ToPath(path));
	if (!bytes) {
		error = ctx_.lang.Format("{0} を読めません", path);
		return false;
	}
	doc.path = path;
	std::optional<TextEncoding> parent;
	if (const Document* chart = ChartDocument(); chart != nullptr && chart != &doc && chart->encodingFromTitle && IsChartFile(path)) { parent = chart->encoding; }
	const Encoding::Detection detected = Encoding::Detect(*bytes, parent);
	doc.encoding = detected.encoding;
	doc.encodingFromTitle = detected.FromTitle();
	doc.bom = bytes->substr(0, Encoding::BomLength(*bytes));
	const std::string decoded = Encoding::Decode(*bytes, doc.encoding);
	doc.newline = DetectNewline(decoded);
	doc.savedText = StripCarriageReturns(decoded);
	++chartTextsVersion_;
	// 読んだ文をそのまま保存したら、元のバイト列に戻るか (改行が混ざっている・文字コードとして正しくないところがあると戻らない)
	const std::optional<std::string> again = Encoding::Encode(WithNewlines(doc.savedText, doc.newline), doc.encoding);
	doc.roundTrips = again && doc.bom + *again == *bytes;
	doc.writeTime = WriteTimeOf(path);
#if TMG_EDITOR
	doc.text->SetColorizer(ChartHighlight::Colorizer(ChartFormatOf(Encoding::ToPath(path)) == ChartFormat::Tmg));
	if (keepView) { doc.text->SetTextKeepView(doc.savedText); }
	else {
		doc.text->SetText(doc.savedText);
		doc.foldRegions.clear(); // (SetText は畳める範囲も消すので、渡し直す)
	}
	AfterProgrammaticEdit(doc); // (数を数え、書き方の確かめを頼む。まだ書き換えていないので dirty にはならない)
#endif
	doc.dirty = false;
	doc.externalChange = false;
	doc.overwriteAsked = false;
	doc.blockLines.clear();
	doc.rollLines.clear();
	if (&doc == ChartDocument()) { mapStale_ = true; }
	return true;
}

bool ChartEditor::Save(Document& doc) {
#if TMG_EDITOR
	const ProfileScope profile("save");
	if (doc.path.empty()) { return false; }
	// 読み込んでいる譜面を保存するときは、先に、取り込むファイルの保存していない変更も保存する (読み直すときに、それも読むように)
	if (IsLoadedChart(doc.path)) {
		for (auto& other : docs_) {
			if (other.get() != &doc && other->dirty && IsChartFile(other->path) && !Save(*other)) { return false; }
		}
	}
	// ほかのソフトがこのファイルを書き換えていたら、黙って上書きしない (そちらの変更が消える)。
	// 1 回目は知らせて保存をやめ、それでももう一度保存したら上書きする (F5 などが先に行う保存も、ここで止まる)
	if (const auto diskTime = WriteTimeOf(doc.path); !doc.overwriteAsked
		&& (doc.externalChange || (diskTime != std::filesystem::file_time_type{} && diskTime != doc.writeTime))) {
		doc.overwriteAsked = true;
		doc.externalChange = true;
		if (diskTime != std::filesystem::file_time_type{}) { doc.writeTime = diskTime; }
		SetStatus(ctx_.lang.Format("{0} は、ほかのソフトで書き換えられています。上書きしてよければ、もう一度保存してください", EditorUi::FileNameOf(doc.path)), true);
		return false;
	}
	const std::string text = CurrentText(doc);
	const std::optional<std::string> bytes = FileBytes(doc, text);
	if (!bytes) {
		SetStatus(ctx_.lang.Format("{0} で書けない文字があるので、保存しませんでした", EditorUi::EncodingName(doc.encoding)), true);
		return false;
	}
	const std::filesystem::path target = Encoding::ToPath(doc.path);
	std::filesystem::path temp = target;
	temp += ".tmgedit.tmp";
	if (!FileIo::WriteFileAtomic(target, *bytes, temp)) {
		SetStatus(ctx_.lang.Format("{0} に保存できませんでした", doc.path), true);
		return false;
	}
	doc.savedText = text;
	++chartTextsVersion_;
	doc.writeTime = WriteTimeOf(doc.path);
	doc.dirty = false;
	doc.externalChange = false;
	doc.overwriteAsked = false;
	// 読み込んでいる譜面のファイルで、譜面制作モードで演奏画面にいれば、ReloadChart (既定 Q) と同じく止めて読み直す
	// (PlayingScene が TakeReloadRequest を見る)
	if (loadError_.active) {
		// 読み込めなかった譜面を直している: 読み込み画面が読み直す (ChartLoader の WaitingFix)
		retryRequested_ = true;
		SetStatus(ctx_.lang.Tr("保存して、譜面を読み直します"));
	}
	// (読み込み画面の間に保存した分も: 読み終えて演奏画面に入ったら、もう一度読み直す。読み直さないと、前の保存の譜面のままになる)
	else if (ctx_.config.ChartCreateMode && (ctx_.scene.Is(SceneId::Playing) || ctx_.scene.Is(SceneId::ChartLoad)) && IsChartFile(doc.path)) {
		reloadRequested_ = true;
		mapStale_ = true;
		SetStatus(ctx_.lang.Tr("保存して、譜面を読み直しました"));
	}
	else {
		SetStatus(ctx_.lang.Tr("保存しました"));
	}
	return true;
#else
	(void)doc;
	return false;
#endif
}

bool ChartEditor::ReloadFromDisk(Document& doc) {
	std::string error;
	const std::string path = doc.path;
	if (!LoadDocument(doc, path, error, true)) {
		SetStatus(error, true);
		return false;
	}
	SetStatus(ctx_.lang.Tr("ファイルから読み直しました"));
	if (loadError_.active) { retryRequested_ = true; } // (読み込めなかった譜面を外で直した: 読み直す)
	// 読み込んでいる譜面のファイルなら、保存したときと同じく、ゲームにも読み直してもらう。
	// (ゲームの譜面は前の文のまま: 読み直さないと、文と譜面の対応が行の数だけずれて、音符や命令を別の小節に書いてしまう)
	else if (ctx_.config.ChartCreateMode && (ctx_.scene.Is(SceneId::Playing) || ctx_.scene.Is(SceneId::ChartLoad)) && IsChartFile(doc.path)) {
		reloadRequested_ = true;
		mapStale_ = true;
	}
	return true;
}

void ChartEditor::CloseDocument(Document& doc) {
	if (&doc == ChartDocument()) { return; } // (読み込んでいる譜面のファイルは閉じない)
	for (size_t i = 0; i < docs_.size(); ++i) {
		if (docs_[i].get() != &doc) { continue; }
		docs_.erase(docs_.begin() + (std::ptrdiff_t)i);
		++chartTextsVersion_;
		for (const auto& other : docs_) { other->lintStale = true; } // (保存していない文は、もう読まない)
		if (activeDoc_ >= (int)docs_.size()) { activeDoc_ = (int)docs_.size() - 1; }
		selectDoc_ = -1;
		return;
	}
}

namespace {

// 譜面の 1 行の音符 (0・8 以外の数字) と小節 (',') の数を足す (inside: #START〜#END の中。命令・ヘッダーの行と、',' の後ろは数えない)
void CountChartLine(std::string_view line, bool inside, int& notes, int& measures) {
	if (!inside) { return; }
	const size_t comment = line.find("//");
	if (comment != std::string_view::npos) { line = line.substr(0, comment); }
	if (line.find('#') != std::string_view::npos || line.find(':') != std::string_view::npos) { return; }
	for (char c : line) {
		if (c >= '1' && c <= '9' && c != '8') { ++notes; }
		else if (c == ',') {
			++measures;
			break;
		}
	}
}

// テキストを畳める範囲 (行 [始まり, 終わり])。行を順に Add して、最後に Finish で受け取る。
//   #START〜#END・COURSE: から次の COURSE: の前まで・#BRANCHSTART〜#BRANCHEND・#N / #E / #M から次の段の前まで・#GRADATION(Set)〜(End)・
//   #TEMPOSTART〜#TEMPOEND・#JPOSSTART〜#JPOSEND・#LAYERSTART〜#LAYEREND・#LAYERAND から次の範囲の前まで (入れ子も)
//   (「前まで」は、間の空の行を除いた最後の行まで)
class FoldRegionBuilder {
public:
	void Add(int index, std::string_view line) {
		size_t first = 0;
		while (first < line.size() && (line[first] == ' ' || line[first] == '\t')) { ++first; }
		const std::string_view name = NoteEditing::CommandNameOf(line);
		if (const ChartCommand* command = ChartCommand::Find(name); command != nullptr) { AddBlock(command->block, command->part, index); }
		if (name == "#GRADATION") {
			// (引数の始まり: "#GRADATION(Set, …)" か "#GRADATION Set …")
			std::string_view args = line.substr(first + name.size());
			while (!args.empty() && (args.front() == '(' || args.front() == ' ' || args.front() == '\t')) { args.remove_prefix(1); }
			if (args.starts_with("Set")) { gradation_ = index; }
			else if (args.starts_with("End")) {
				Close(gradation_, index);
				gradation_ = -1;
			}
		}
		else if (name.empty() && start_ < 0 && line.substr(first).starts_with("COURSE:")) {
			Close(course_, lastFilled_);
			course_ = index;
		}
		if (first < line.size()) { lastFilled_ = index; }
	}
	std::vector<std::pair<int, int>> Finish() {
		Close(course_, lastFilled_);
		std::sort(regions_.begin(), regions_.end());
		return std::move(regions_);
	}

private:
	// 囲みを作る命令の行
	void AddBlock(ChartCommand::Block block, ChartCommand::Part part, int index) {
		using Block = ChartCommand::Block;
		using Part = ChartCommand::Part;
		switch (block) {
		case Block::Chart:
			AddPair(start_, part, index);
			if (part == Part::End) { layers_.clear(); }
			break;
		case Block::Branch:
			if (part != Part::Start) { Close(section_, lastFilled_); }
			section_ = part == Part::Next ? index : -1;
			if (part != Part::Next) { AddPair(branch_, part, index); }
			break;
		case Block::Tempo: AddPair(tempo_, part, index); break;
		case Block::Jpos: AddPair(jpos_, part, index); break;
		case Block::Layer:
			if (part == Part::Start) { layers_.push_back({ index, -1 }); }
			else if (!layers_.empty()) {
				auto& [group, range] = layers_.back();
				Close(range, lastFilled_);
				if (part == Part::Next) { range = index; }
				else {
					Close(group, index);
					layers_.pop_back();
				}
			}
			break;
		case Block::None: case Block::If: case Block::Loop: break; // (畳まない)
		}
	}
	// 始まりと終わりだけの囲み (open: 開いている始まりの行)
	void AddPair(int& open, ChartCommand::Part part, int index) {
		if (part == ChartCommand::Part::End) { Close(open, index); }
		open = part == ChartCommand::Part::Start ? index : -1;
	}
	void Close(int from, int to) {
		if (from >= 0 && to > from) { regions_.emplace_back(from, to); }
	}
	std::vector<std::pair<int, int>> regions_;
	int start_ = -1, branch_ = -1, section_ = -1, gradation_ = -1, course_ = -1, tempo_ = -1, jpos_ = -1;
	std::vector<std::pair<int, int>> layers_; // 開いている #LAYERSTART の行と、その中の今の #LAYERAND の行 (無ければ -1)
	int lastFilled_ = -1; // 空でない最後の行
};

} // namespace

bool ChartEditor::SamePath(const std::string& a, const std::string& b) const {
	if (a == b) { return true; }
	std::error_code error;
	return std::filesystem::equivalent(Encoding::ToPath(a), Encoding::ToPath(b), error);
}

void ChartEditor::UpdateErrorMarkers(Document& doc) {
#if TMG_EDITOR
	std::map<int, gui::TextEditor::LineMark> marks; // (行の番号は 0 から)
	for (const auto& [line, text] : doc.lintNotices) { marks[line - 1] = { text, false }; }
	if (doc.lintError && doc.lintLine > 0) { marks[doc.lintLine - 1] = { ctx_.lang.Format("書き方: {0}", doc.lintText) }; }
	if (loadError_.active && loadError_.line > 0 && SamePath(loadError_.path, doc.path)) { marks[loadError_.line - 1] = { ctx_.lang.Format("読み込めませんでした: {0}", loadError_.text) }; }
	doc.text->SetMarks(std::move(marks));
#else
	(void)doc;
#endif
}

void ChartEditor::FinishLint() {
	if (!lint_.worker.joinable() || !lint_.done.load(std::memory_order_acquire)) { return; }
	lint_.worker.join();
	// (まだ開いていて、確かめた後に書き換えていなければ、結果を使う)
	Document* doc = lint_.doc;
	lint_.doc = nullptr;
	const bool open = std::any_of(docs_.begin(), docs_.end(), [doc](const auto& item) { return item.get() == doc; });
	if (!open || doc->editVersion != lint_.version) { return; }
	doc->lintedVersion = lint_.version;
	if (lint_.courses) { doc->courses = std::move(*lint_.courses); } // (ヘッダーを読めなければ、前のまま)
	const std::optional<ChartDiagnosis>& result = lint_.result;
	doc->lintError = result.has_value() && (result->path.empty() || SamePath(result->path, doc->path));
	doc->lintLine = doc->lintError ? result->line : 0;
	doc->lintText = doc->lintError ? result->Reason(ctx_.lang) : std::string();
	// (#INCLUDE 先のエラーは、#INCLUDE の行の場所が分からないので、状態の行にだけ出す)
	if (result.has_value() && !doc->lintError) {
		doc->lintError = true;
		doc->lintText = Encoding::FromPath(Encoding::ToPath(result->path).filename()) + ": " + result->Reason(ctx_.lang);
	}
	doc->lintNotices.clear();
	const std::string key = ChartSource::PathKey(doc->path);
	for (const auto& [at, notice] : lint_.notices.Items()) {
		if (ChartSource::PathKey(notice.path) == key) { doc->lintNotices.emplace(notice.line, notice.Reason(ctx_.lang)); }
	}
	UpdateErrorMarkers(*doc);
}

void ChartEditor::UpdateLint() {
	FinishLint();
	if (lint_.worker.joinable()) { return; } // (確かめている途中)
	Document* doc = ActiveDocument();
	auto checked = [](const Document* item) { return item == nullptr || !ChartFormatOf(Encoding::ToPath(item->path)).has_value() || (item->lintedVersion == item->editVersion && !item->lintStale); };
	// (読み込んでいる譜面は、ほかのタブを選んでいても 1 度は確かめる: 難易度の一覧に使う)
	if (Document* chart = CourseDocument(); checked(doc) && chart != nullptr && chart->lintedVersion < 0) { doc = chart; }
	if (checked(doc)) { return; }
	// 書き換えて 0.6 秒止まったら (開いたばかりなら、すぐ)
	if (doc->lintedVersion >= 0 && doc->sinceEdit.IsRunning() && doc->sinceEdit.Elapsed() < 0.6) { return; }
	lint_.doc = doc;
	lint_.version = doc->editVersion;
	lint_.done = false;
	lint_.result.reset();
	lint_.courses.reset();
	lint_.notices = ChartNotices();
	doc->lintStale = false;
	// 読み込んでいる譜面が取り込むファイルは、それだけでは譜面として読めない (#START が無い) ので、取り込む側の譜面を読んで確かめる
	const Document* chart = ChartDocument();
	const Document& source = chart != nullptr && IsChartFile(doc->path) && !IsLoadedChart(doc->path) ? *chart : *doc;
	// (ほかのタブに保存していない変更があれば、取り込むときはその文で読む)
	std::map<std::string, std::string> texts;
	for (const auto& other : docs_) {
		if (other.get() != &source && other->dirty) { texts[ChartSource::PathKey(other->path)] = CurrentText(*other); }
	}
	lint_.worker = WorkerThread::Start([this, path = source.path, own = &source == doc, text = CurrentText(source), texts = std::move(texts),
		options = ChartSetup::ReadOptions(ctx_.config, ctx_.skin, ChartSetup::EnvironmentFor(ctx_.config, source.path))]() mutable {
		lint_.result = ChartLint::Check(path, std::move(text), options, ctx_.lang, own ? &lint_.courses : nullptr, &texts, &lint_.notices);
		lint_.done.store(true, std::memory_order_release);
	}, [this](const std::string&) { // (メモリが足りないときなど: 確かめなかったことにする)
		lint_.result.reset();
		lint_.done.store(true, std::memory_order_release);
	});
}

void ChartEditor::ResetDraft() {
	draft_.reset();
	draftFailed_.reset();
}

void ChartEditor::JoinTempo() {
	if (tempo_.worker.joinable()) { tempo_.worker.join(); }
}

bool ChartEditor::DraftCurrent() const { return NotesUseDraft() && draft_->version == ChartEditVersion(); }

bool ChartEditor::DraftFailed() const { return draftFailed_ != nullptr && draftFailed_->version == ChartEditVersion(); }

bool ChartEditor::NotesUseDraft() const { return draft_ != nullptr && draft_->Mapped() && ChartDirty() && ChartDocument() != nullptr; }

void ChartEditor::UpdateDraft() {
#if TMG_EDITOR
	const Document* doc = ChartDocument();
	const ChartData& cd = ctx_.session.chart;
	const int version = ChartEditVersion();
	// 読み終えたものを受け取る (まだ同じ文で、読んでいる間にゲームが読み直して、曲の前の空白が変わっていなければ)
	if (std::unique_ptr<ParsedChart> read = draftJob_.Take(); read != nullptr && doc != nullptr && read->version == version) {
		constexpr double kSameBlank = 1e-6;
		if (!read->ok) { draftFailed_ = std::move(read); }
		else if (std::abs(read->chart.BlankTime - cd.BlankTime) < kSameBlank) {
			draft_ = std::move(read);
			++draftGeneration_;
		}
	}
	if (draftJob_.Running()) { return; } // (読んでいる途中)
	if (draft_ != nullptr && !ChartDirty()) { ResetDraft(); } // (保存した: もう使わない。大きな譜面では何百 MB にもなる)
	// 読み込んでいる譜面のタブに未保存の変更があれば、その文を読む (読み込んでいる譜面のコース)
	if (doc == nullptr || !ChartDirty() || !ctx_.scene.Is(SceneId::Playing) || cd.SourcePath.empty()) { return; }
	if ((draft_ != nullptr && draft_->version == version) || DraftFailed()) { return; }
	ChartReadJob::Request request;
	request.version = version;
	request.path = doc->path;
	request.text = CurrentText(*doc);
	request.texts = ChartTexts(false); // (取り込むファイルも、開いていれば今の文で読む)
	request.options = ChartSetup::ReadOptions(ctx_.config, ctx_.skin, cd.Environment);
	request.options.RandomRate = 0; // (書いてある音符のまま出す)
	request.course = cd.SourceCourse;
	request.blank = cd.BlankTime;
	draftJob_.Start(std::move(request), ctx_.lang);
#endif
}

void ChartEditor::AfterProgrammaticEdit(Document& doc) {
	const ProfileScope profile("afterEdit");
	++doc.editVersion;
	++chartTextsVersion_;
	doc.sinceEdit.Start();
	// (#INCLUDE で一緒に読むファイルかもしれないので、ほかの文書の書き方も確かめ直す。選んだときに確かめる)
	for (const auto& other : docs_) { other->lintStale = other->lintStale || other.get() != &doc; }
#if TMG_EDITOR
	// 1 行ずつ、保存した文 (行を "\n" でつないだもの) と比べながら見る (入力のたびに呼ぶので、大きな譜面で全部の行を写して 1 つの文にすると重い)
	const std::string& saved = doc.savedText;
	size_t offset = 0; // (saved の中の、次に比べるところ)
	bool same = true;
	std::vector<int> blocks, rolls;
	bool inside = false;
	char roll = 0; // (連打・風船の区間の頭の数字。外なら 0)
	int notes = 0, measures = 0;
	FoldRegionBuilder folds;
	const int count = doc.text->GetTotalLines();
	int commandEnd = -1; // (行をまたぐ命令の、最後の行。続きの行は音符ではない)
	for (int i = 0; i < count; ++i) {
		const std::string& line = doc.text->GetLineText(i);
		if (i > commandEnd) {
			commandEnd = ChartSourceMap::CommandEndLine(count, i, [&doc](int at) -> const std::string& { return doc.text->GetLineText(at); });
			CountChartLine(line, inside, notes, measures);
		}
		folds.Add(i, line);
		if (same && i > 0) {
			same = offset < saved.size() && saved[offset] == '\n';
			++offset;
		}
		if (same) {
			same = saved.size() - offset >= line.size() && saved.compare(offset, line.size(), line) == 0;
			offset += line.size();
		}
		if (ChartHighlight::IsBlockBoundary(line)) {
			blocks.push_back(i);
			inside = NoteEditing::CommandNameOf(line) == "#START";
			roll = 0;
		}
		ChartHighlight::AdvanceRoll(line, inside, roll);
		if (roll != 0) { rolls.push_back(i * 10 + (roll - '0')); } // (行と、区間の頭の数字。頭が変わっても色が変わる)
	}
	doc.dirty = !(same && offset == saved.size());
	doc.noteCount = notes;
	doc.measureCount = measures;
	// 畳める範囲 (変わったら渡し直す。畳んでいる範囲は、始まりの行から始まる範囲が無くなったら開く)
	if (std::vector<std::pair<int, int>> regions = folds.Finish(); regions != doc.foldRegions) {
		doc.foldRegions = std::move(regions);
		doc.text->SetFoldRegions(doc.foldRegions);
	}
	// #START・#END や、連打・風船の区間が行をまたいで変わったら、後ろの行の色も変わるので全部を色分けし直す
	if (blocks != doc.blockLines || rolls != doc.rollLines) {
		if (!doc.blockLines.empty() || !blocks.empty() || !doc.rollLines.empty() || !rolls.empty()) { doc.text->Recolorize(); }
		doc.blockLines = std::move(blocks);
		doc.rollLines = std::move(rolls);
	}
#else
	doc.dirty = !doc.savedText.empty(); // (エディターを入れない構成では文を持たない)
#endif
}

void ChartEditor::ForgetPreviousChart() {
	static_cast<TransformEdits&>(transform_) = TransformEdits();
	ClearScrub();
	draftJob_.Join();
	ResetDraft();
	snap_ = NotesSnapshot();
	rollStart_.reset();
	commandList_ = CommandListState();
	peaks_ = Peaks(); // (前の曲の立ち上がりの目印)
}

void ChartEditor::SyncWithChart() {
	const ChartData& cd = ctx_.session.chart;
	// 別の譜面を読み込んだ: その譜面のファイルを開いて、そのタブを選ぶ (もう開いていても選ぶ。ほかのタブ・未保存の変更はそのまま)
	if (!cd.SourcePath.empty() && (cd.SourcePath != syncedChart_ || FindDocument(cd.SourcePath) == nullptr)) {
		if (cd.SourcePath != syncedChart_) { ForgetPreviousChart(); }
		syncedChart_ = cd.SourcePath;
		std::string error;
		if (OpenDocument(cd.SourcePath, true, error) != nullptr) { SetStatus(ctx_.lang.Format("{0} を開きました", EditorUi::FileNameOf(cd.SourcePath))); }
		else { SetStatus(error, true); }
		mapStale_ = true;
	}
	// 曲 (譜面を読み直しても同じ曲なら読み直さない。選曲画面に戻って空になったときは前の波形を残す)
	if (!cd.SongPath.empty()) { wave_.Load(cd.SongPath, spectrum_); }
	wave_.Poll();
	if (tiles_.source != wave_.Spectrum()) { tiles_ = SpectrumTiles(); }
}

void ChartEditor::CheckDiskChange() {
	if (!diskCheck_.IsRunning()) { diskCheck_.Start(); }
	if (diskCheck_.Elapsed() < 1.0) { return; }
	diskCheck_.Start();
	for (auto& item : docs_) {
		Document& doc = *item;
		const auto time = WriteTimeOf(doc.path);
		if (time == std::filesystem::file_time_type{} || time == doc.writeTime) { continue; }
		if (!doc.dirty) {
			// (読めなかったら、ReloadFromDisk の知らせ (理由) のまま。1 秒後にまた試す)
			if (ReloadFromDisk(doc)) { SetStatus(ctx_.lang.Format("{0} が外で書き換えられたので、読み直しました", EditorUi::FileNameOf(doc.path))); }
			continue;
		}
		doc.writeTime = time; // (知らせるのは 1 回)
		doc.externalChange = true;
	}
}

void ChartEditor::UpdateSourceMap() {
	const ChartData& cd = ctx_.session.chart;
	if (!ctx_.scene.Is(SceneId::Playing) || cd.SourcePath.empty() || reloadRequested_) {
		mapStale_ = true;
		return;
	}
	if (!mapStale_) { return; }
	const ProfileScope profile("sourceMap");
	mapStale_ = false;
	loaded_ = std::make_shared<const ChartText>();
	const Document* doc = ChartDocument();
	if (doc == nullptr) { return; }
	// (読み込んだときのファイルの中身 = 最後に読んだ・保存した文。#INCLUDE は展開する: 小節線の行は、展開した行)
	auto text = std::make_shared<ChartText>();
	text->source = ChartLines::Expand(doc->path, doc->savedText, ChartTexts(true));
	text->map.Build(TransformBase(), text->source);
	loaded_ = std::move(text);
	++mapGeneration_;
	if (loaded_->source.Included()) { // (取り込むファイルのタブは、取り込む側の譜面で確かめ直す)
		for (const auto& other : docs_) { other->lintStale = other->lintStale || !IsLoadedChart(other->path); }
	}
	rollStart_.reset(); // (小節が変わったかもしれないので、置きかけの連打はやめる)
}

bool ChartEditor::MapUsable(const Document& doc) const {
	return loaded_->map.Valid() && !mapStale_ && !reloadRequested_ && !ChartDirty() && IsChartFile(doc.path);
}

void ChartEditor::UpdateFont() {
#if TMG_EDITOR
	const GameConfig& config = ctx_.config;
	if (config.EditorFont == appliedFont_ && config.EditorFontSize == appliedFontSize_) { return; }
	std::string used;
	if (!ui_->SetFont(config.EditorFont, (float)config.EditorFontSize, used) && !config.EditorFont.empty()) {
		SetStatus(ctx_.lang.Format("フォント「{0}」が見つからないので、既定のフォントにしました", config.EditorFont), true);
	}
	appliedFont_ = config.EditorFont;
	appliedFontSize_ = config.EditorFontSize;
	fontInput_ = config.EditorFont;
#endif
}

// ------------------------------------------------------------
// 毎ティック・毎フレーム
// ------------------------------------------------------------

void ChartEditor::Update() {
	if (!reopenFor_.empty()) {
		const ChartData& chart = ctx_.session.chart;
		if (ctx_.scene.Is(SceneId::Playing) && chart.ChartCreateMode && chart.SourcePath == reopenFor_) {
			reopenFor_.clear();
			Open(false);
		}
	}
	// 起動時の --editor: 譜面制作モードで譜面を読み込み終えたら (止めた演奏画面に来たら) 開く
	if (!openWhenLoaded_) { return; }
	const ChartData& cd = ctx_.session.chart;
	if (!ctx_.scene.Is(SceneId::Playing) || !cd.ChartCreateMode || cd.SourcePath.empty()) { return; }
	openWhenLoaded_ = false;
	const std::string error = Open(false);
	if (!error.empty()) { Dialog::Show(error, kWindowTitle, Dialog::Icon::Warning); }
}

void ChartEditor::Draw() {
	if (!IsOpen()) { return; }
	if (ui::TakeEditorCloseRequest()) {
		const bool dirty = std::any_of(docs_.begin(), docs_.end(), [](const auto& doc) { return doc->dirty; });
		if (!dirty) {
			Close();
			return;
		}
		confirm_ = Confirm::CloseWindow; // 未保存の変更があれば聞く
		confirmOpened_ = false;
	}
	// ゲームで譜面を閉じた (選曲画面などへ戻った) ら、エディターも閉じる (未保存の変更があれば、1 回だけ聞く)
	if (ctx_.scene.Is(SceneId::Playing) || ctx_.scene.Is(SceneId::ChartLoad)) { chartClosedAsked_ = false; }
	else if (!chartClosedAsked_) {
		const bool dirty = std::any_of(docs_.begin(), docs_.end(), [](const auto& doc) { return doc->dirty; });
		if (!dirty) {
			Close();
			return;
		}
		chartClosedAsked_ = true;
		confirm_ = Confirm::CloseWindow;
		confirmOpened_ = false;
	}
	if (!profile_.checked) {
		profile_.checked = true;
		if (const char* path = std::getenv("TMG_EDITOR_PROFILE")) { profile_.path = path; }
	}
	Timed(0, "sync", [&] {
		SyncWithChart();
		TrackWindowPlacement();
		CheckDiskChange();
	});
	Timed(1, "sourceMap", [&] { UpdateSourceMap(); });
	if (loadError_.active && ctx_.scene.Is(SceneId::Playing)) {
		ClearLoadError();
		SetStatus(ctx_.lang.Tr("譜面を読み込めました"));
	}
#if TMG_EDITOR
	UpdateLint();
	Timed(10, "draft", [&] { UpdateDraft(); });
#endif
	UpdatePendingPlay();
	UpdateFont();
#if TMG_EDITOR
	if (!ui_->BeginFrame()) { return; }
	DrawUi();
	Timed(2, "render", [&] { ui_->EndFrame(); });
#endif
	FlushProfile();
	if (closeAfterFrame_) { Close(); }
}

template <class F>
void ChartEditor::Timed(int part, const char* name, F&& body) {
	if (profile_.path.empty()) {
		body();
		return;
	}
	const auto start = std::chrono::steady_clock::now();
	body();
	profile_.total[(size_t)part] += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
	profileNames_[part] = name;
}

void ChartEditor::FlushProfile() {
	if (profile_.path.empty() || ++profile_.frames < 120) { return; }
	std::string line;
	for (int i = 0; i < Profile::Parts; ++i) {
		if (profileNames_[i] == nullptr) { continue; }
		line += std::string(profileNames_[i]) + "=" + NumberParse::ToFixed(profile_.total[(size_t)i] / profile_.frames, 3) + " ";
	}
	if (FILE* file = std::fopen(profile_.path.c_str(), "a")) {
		std::fprintf(file, "%s\n", line.c_str());
		std::fclose(file);
	}
	profile_.total.fill(0);
	profile_.frames = 0;
}

#if TMG_EDITOR

// ------------------------------------------------------------
// 画面の枠
// ------------------------------------------------------------

namespace {

// パネルの変わらない名前 (ウィンドウの ID・editor_layout.ini の名前)
constexpr const char* kPanelIds[] = { "Text", "Waveform", "Spectrogram", "Onset", "Timeline", "Explorer", "Inspector", "Notes", "Transform", "Nearby", "Tempo", "Properties", "Diff" };
static_assert(std::size(kPanelIds) == (size_t)ChartEditor::Panel::Count);

constexpr std::string_view kSettingsHead = "[TMGEditor]["; // editor_layout.ini の、エディターの設定の欄の見出し (この後に「欄の名前]」)

// editor_layout.ini の、エディターの設定の欄の行 (名前=値) を、順に read(欄, 名前, 値) に渡す
template <class F>
void ReadSettings(std::string_view ini, F&& read) {
	std::string_view section;
	for (const std::string_view row : TextLines(ini)) {
		const std::string_view line = Text::TrimView(row);
		if (line.starts_with('[')) {
			section = line.starts_with(kSettingsHead) && line.ends_with(']') ? line.substr(kSettingsHead.size(), line.size() - kSettingsHead.size() - 1) : std::string_view();
			continue;
		}
		const size_t equal = line.find('=');
		if (!section.empty() && equal != std::string_view::npos) { read(section, line.substr(0, equal), line.substr(equal + 1)); }
	}
}

} // namespace

std::string EditorUi::PanelTitle(const Localization& lang, ChartEditor::Panel panel) {
	constexpr const char* titles[] = {
		TrKey("テキスト"), TrKey("波形"), TrKey("スペクトログラム"), TrKey("立ち上がり"), TrKey("タイムライン"), TrKey("エクスプローラー"), TrKey("インスペクター"),
		TrKey("ノーツエディター"), TrKey("トランスフォーム"), TrKey("近くのもの"), TrKey("BPM 推定"),
		TrKey("プロパティ"), TrKey("書く行の差分"),
	};
	return lang.Tr(titles[(size_t)panel]);
}

std::string EditorUi::PanelWindowName(const Localization& lang, ChartEditor::Panel panel) { return PanelTitle(lang, panel) + "###" + kPanelIds[(size_t)panel]; }

// 欄: [TMGEditor][Panels] パネルの表示・[TMGEditor][Window] ウィンドウの位置と大きさ (ReadWindowPlacement が、開く前に読む)・
// [TMGEditor][Spectrum] スペクトログラムの作り方・[TMGEditor][View] 時間軸とノーツエディター・[TMGEditor][Transform] トランスフォームの設定・[TMGEditor][Keys] キーの割り当て
void ChartEditor::ReadSetting(std::string_view section, std::string_view key, std::string_view value) {
	if (section == "Panels") {
		for (size_t i = 0; i < std::size(kPanelIds); ++i) {
			if (key == kPanelIds[i]) { panelOpen_[i] = value != "0"; }
		}
		return;
	}
	if (section == "Keys") {
		keys_->Read(key, value); // (既定と違うもの)
		return;
	}
	double number = 0;
	if (!NumberParse::TryDouble(std::string(value), number) || !std::isfinite(number)) { return; }
	const bool on = number != 0;
	if (section == "Transform") { transform_.settings.Read(key, number); }
	else if (section == "View") {
		if (key == "FollowAt") { followAt_ = std::clamp(number, 0.0, 1.0); }
		if (key == "BeatDivisor") { beatDivisor_ = on; }
		if (key == "NoteZoom") { noteZoom_ = (float)std::clamp(number, 0.25, 4.0); }
		if (key == "NotesBpmFlow") { notesBpmFlow_ = on; }
		if (key == "NotesPxPerSec") { notesAxis_.pxPerSec = std::clamp(number, MinPxPerSec, MaxPxPerSec); }
		if (key == "NotesParallel") { notesParallel_ = on; }
		if (key == "TempoGuide") { tempoGuide_ = (std::max)(0.0, number); }
		if (key == "TempoGuideChart") { tempoGuideChart_ = on; }
		if (key == "TempoSharp") { tempoSharp_ = on; }
		if (key == "TempoNotes") { tempoNotes_ = on; }
		if (key == "WheelStep") { wheelStep_ = std::clamp(number, MinWheelStep, MaxWheelStep); }
		if (key == "NotesWheelStep") { notesAxis_.wheelStep = std::clamp(number, MinWheelStep, MaxWheelStep); }
	}
	else if (section == "Spectrum") {
		if (key == "Hop") { spectrum_.hop = (int)number; }
		if (key == "FftSize") { spectrum_.fftSize = (int)number; }
		if (key == "Perceptual") { spectrum_.perceptual = on; }
		if (key == "Sharpen") { spectrum_.sharpen = (int)number; }
		if (key == "Gpu") { spectrum_.gpu = on; }
		if (key == "ToneFloor") { toneFloor_ = std::clamp(number, 0.0, 0.9); }
		if (key == "ToneGamma") { toneGamma_ = std::clamp(number, 0.3, 3.0); }
		if (key == "PeakRatio") { peakSettings_.ratio = std::clamp(number, 1.0, 3.0); }
		if (key == "PeakFloor") { peakSettings_.floor = std::clamp(number, 0.0, 0.5); }
		if (key == "PeakGap") { peakSettings_.minGapMs = std::clamp(number, 5.0, 300.0); }
		spectrum_ = spectrum_.Clamped();
		spectrumInput_ = spectrum_;
	}
}

std::string ChartEditor::WriteSettings() const {
	std::string out;
	auto section = [&out](std::string_view name) { out += std::format("{}{}{}]\n", out.empty() ? "" : "\n", kSettingsHead, name); };
	section("Panels");
	for (size_t i = 0; i < std::size(kPanelIds); ++i) { out += std::format("{}={:d}\n", kPanelIds[i], panelOpen_[i]); }
	if (window_.hasPosition) {
		section("Window");
		out += std::format("Pos={},{}\nSize={},{}\nMaximized={:d}\n", window_.x, window_.y, window_.width, window_.height, window_.maximized);
	}
	section("Spectrum");
	out += std::format("Hop={}\nFftSize={}\nPerceptual={:d}\nPeakRatio={:.3f}\nPeakFloor={:.3f}\nPeakGap={:.1f}\nSharpen={}\nToneFloor={:.3f}\nToneGamma={:.3f}\nGpu={:d}\n",
		spectrum_.hop, spectrum_.fftSize, spectrum_.perceptual, peakSettings_.ratio, peakSettings_.floor, peakSettings_.minGapMs, spectrum_.sharpen, toneFloor_, toneGamma_, spectrum_.gpu);
	section("View");
	out += std::format("FollowAt={:.3f}\nBeatDivisor={:d}\nNoteZoom={:.3f}\nNotesPxPerSec={:.1f}\nNotesParallel={:d}\nNotesBpmFlow={:d}\nWheelStep={:.3f}\nNotesWheelStep={:.3f}\n",
		followAt_, beatDivisor_, noteZoom_, notesAxis_.pxPerSec, notesParallel_, notesBpmFlow_, wheelStep_, notesAxis_.wheelStep);
	out += std::format("TempoGuide={:.3f}\nTempoGuideChart={:d}\nTempoSharp={:d}\nTempoNotes={:d}\n", tempoGuide_, tempoGuideChart_, tempoSharp_, tempoNotes_);
	section("Transform");
	out += transform_.settings.Write();
	section("Keys");
	out += keys_->Write();
	return out;
}

void ChartEditor::LoadLayout() {
	const std::optional<std::string> ini = FileIo::ReadFileBytes(Encoding::ToPath(kLayoutFile));
	if (ini) {
		ReadSettings(*ini, [this](std::string_view section, std::string_view key, std::string_view value) { ReadSetting(section, key, value); });
		ui_->LoadLayout(*ini);
	}
	layoutSave_.Start();
}

void ChartEditor::ReadWindowPlacement() {
	// 初めて開くとき (保存されていなければ) の大きさ
	if (window_.width == 0 || window_.height == 0) {
		window_.width = kWindowWidth;
		window_.height = kWindowHeight;
	}
	const std::optional<std::string> ini = FileIo::ReadFileBytes(Encoding::ToPath(kLayoutFile));
	if (!ini) { return; }
	// [TMGEditor][Window] の欄の Pos=x,y・Size=w,h・Maximized=0|1
	auto pair = [](std::string_view value, int& a, int& b) {
		const size_t comma = value.find(',');
		return comma != std::string_view::npos && NumberParse::TryInt(std::string(value.substr(0, comma)), a) && NumberParse::TryInt(std::string(value.substr(comma + 1)), b);
	};
	ui::EditorWindowPlacement read = window_;
	bool hasPos = false, hasSize = false;
	ReadSettings(*ini, [&](std::string_view section, std::string_view key, std::string_view value) {
		if (section != "Window") { return; }
		if (key == "Pos") { hasPos = pair(value, read.x, read.y); }
		if (key == "Size") { hasSize = pair(value, read.width, read.height) && read.width >= 320 && read.height >= 240; }
		if (key == "Maximized") { read.maximized = value == "1"; }
	});
	if (!hasSize) {
		read.width = window_.width;
		read.height = window_.height;
	}
	read.hasPosition = hasPos;
	window_ = read;
}

void ChartEditor::TrackWindowPlacement() {
	ui::EditorWindowPlacement now;
	if (!ui::GetEditorWindowPlacement(now)) { return; }
	const bool changed = now.x != window_.x || now.y != window_.y || now.width != window_.width || now.height != window_.height ||
		now.maximized != window_.maximized || now.hasPosition != window_.hasPosition;
	window_ = now;
	if (changed) { ui_->MarkDirty(); }
}

void ChartEditor::SaveLayout(bool force) {
	if (!force && layoutSave_.Elapsed() < 2.0) { return; }
	if (!ui_->TakeDirty() && !force) { return; }
	const std::string text = WriteSettings() + "\n" + ui_->SaveLayout();
	layoutSave_.Start();
	const std::filesystem::path target = Encoding::ToPath(kLayoutFile);
	std::filesystem::path temp = target;
	temp += ".tmp";
	if (!FileIo::WriteFileAtomic(target, text, temp)) { SetStatus(ctx_.lang.Format("{0} に保存できませんでした", kLayoutFile), true); }
}

void ChartEditor::BuildDefaultLayout() {
	// 左: エクスプローラー / 右の上: プロパティ・インスペクター / 右の下: 近くのもの・書く行の差分 / 真ん中の上: テキスト・トランスフォーム (タブ) /
	// 真ん中の下: 波形・スペクトログラム・立ち上がり (タブ) と、タイムライン・音符のエディター (タブ)
	using To = gui::Gui::DockSide::To;
	auto place = [this](Panel panel, std::string beside, To to = To::Tab, float ratio = 0.5f) { ui_->DockPlace(kPanelIds[(size_t)panel], { std::move(beside), to, ratio }); };
	ui_->DockClear();
	place(Panel::Text, "");
	place(Panel::Explorer, "", To::Left, 0.17f);
	place(Panel::Properties, "Text", To::Right, 0.27f);
	place(Panel::Nearby, "Properties", To::Down, 0.36f);
	place(Panel::Waveform, "Text", To::Down, 0.48f);
	place(Panel::Timeline, "Waveform", To::Down, 0.5f);
	place(Panel::Transform, "Text");
	place(Panel::Inspector, "Properties");
	place(Panel::Diff, "Nearby");
	for (const Panel panel : { Panel::Spectrogram, Panel::Onset, Panel::Tempo }) { place(panel, "Waveform"); }
	place(Panel::Notes, "Timeline");
	ui_->DockSelect(kPanelIds[(size_t)Panel::Inspector]); // (初めはテキストが見えているので、プロパティより、テキストのカーソルを追うほうを)
}

void ChartEditor::DrawDockSpace() {
	if (resetLayout_ || ui_->DockIsEmpty()) {
		if (resetLayout_) { panelOpen_.fill(true); }
		BuildDefaultLayout();
		resetLayout_ = false;
		ui_->MarkDirty();
	}
	// 覚えている並べ方に無いパネル (後の版で足したもの) は、近いもののタブに
	constexpr std::pair<Panel, Panel> kBeside[] = {
		{ Panel::Notes, Panel::Timeline }, { Panel::Properties, Panel::Inspector }, { Panel::Nearby, Panel::Inspector }, { Panel::Diff, Panel::Inspector }, { Panel::Tempo, Panel::Onset }, { Panel::Transform, Panel::Text },
	};
	for (const auto& [panel, other] : kBeside) {
		if (!ui_->IsDocked(kPanelIds[(size_t)panel])) { ui_->DockPlace(kPanelIds[(size_t)panel], { kPanelIds[(size_t)other] }); }
	}
	std::vector<gui::DockPanel> panels;
	for (size_t i = 0; i < std::size(kPanelIds); ++i) { panels.push_back({ kPanelIds[i], EditorUi::PanelTitle(ctx_.lang, (Panel)i), &panelOpen_[i] }); }
	ui_->DockSpace(panels);
}

void ChartEditor::DrawUi() {
	DrawMenuBar();
	DrawStatusBar();
	DrawDockSpace();

	// (プリファレンスでキーを決めている間は、ほかの操作に使わない)
	const EditorKeymap& keys = *keys_;
	if (keyCapture_ >= 0) {
		HandleGameShortcuts();
		textFocused_ = false;
	}
	else if (keys.Shortcut(*ui_, EditorKey::Save)) {
		// トランスフォームで値を動かしているなら、その適用 (命令を書いて保存して読み直す)。ほかは選んでいるタブを保存
		if (transform_.focused && TransformHasChanges()) {
			if (transform_.settings.confirmDiff) { transform_.confirmOpen = true; }
			else { ApplyTransform(); }
		}
		else if (Document* doc = ActiveDocument()) { Save(*doc); }
	}
	if (keyCapture_ < 0) {
		if (keys.Shortcut(*ui_, EditorKey::Play)) { PlayFromCursor(); }
		if (keys.Shortcut(*ui_, EditorKey::SeekToCursor)) { SeekToTextCursor(); }
		if (keys.Shortcut(*ui_, EditorKey::Follow)) { SetFollow(!follow_); } // 今の時刻を追いかけるかの切り替え
		// 元に戻す・やり直す: テキストに入力しているときは、テキストの部品が自分で受ける (同じ割り当ての表で)。
		// 数や文を入力している欄があれば、その欄が先に受ける
		if (textFocused_) {
			if (Document* doc = ActiveDocument(); doc != nullptr && keys.Shortcut(*ui_, EditorKey::GoToDefinition)) { GoToDefinition(*doc); }
		}
		else if (transform_.focused && HandleTransformShortcuts()) {
			// (トランスフォームが受けた: 動かした値を戻した・やり直した)
		}
		else if (Document* doc = EditTarget()) {
			if (keys.Shortcut(*ui_, EditorKey::Undo)) { UndoRedo(*doc, false, true); }
			else if (keys.Shortcut(*ui_, EditorKey::Redo)) { UndoRedo(*doc, true, true); }
		}
		// 検索・置換 (欄を出す)・次・前を検索、タブを閉じる
		if (ActiveDocument() != nullptr) {
			if (keys.Shortcut(*ui_, EditorKey::Find)) { OpenFind(false); }
			else if (keys.Shortcut(*ui_, EditorKey::Replace)) { OpenFind(true); }
		}
		if (Document* doc = ActiveDocument(); doc != nullptr && !findText_.empty()) {
			if (keys.Shortcut(*ui_, EditorKey::FindNext)) { FindNext(*doc, false); }
			else if (keys.Shortcut(*ui_, EditorKey::FindPrevious)) { FindNext(*doc, true); }
		}
		if (Document* doc = ActiveDocument(); doc != nullptr && keys.Shortcut(*ui_, EditorKey::CloseTab)) { RequestClose(*doc); }
		HandleGameShortcuts();
		textFocused_ = false; // (テキストのパネルが、描くときに決め直す)
	}

	FollowPlayhead();
	axisWidth_ = 0;
	axisFocused_ = false; // (時間軸のパネルが、描くときに決め直す)
	notesLayer_.wanted = false; // (トランスフォームが映すときに決め直す)
	transform_.focused = transform_.focusedNow;
	transform_.focusedNow = false; // (トランスフォーム・プロパティなどのパネルが、描くときに決め直す)
	if (TransformUsable()) { ResolveTransformSelection(); }
	Timed(9, "transformPreview", [&] { UpdateTransformPreview(); });
	if (panelOpen_[(size_t)Panel::Text]) { Timed(3, "text", [&] { DrawTextPanel(); }); }
	if (panelOpen_[(size_t)Panel::Waveform]) { Timed(4, "wave", [&] { DrawWaveformPanel(); }); }
	if (panelOpen_[(size_t)Panel::Spectrogram]) { Timed(5, "spectrum", [&] { DrawSpectrogramPanel(false); }); }
	if (panelOpen_[(size_t)Panel::Onset]) { Timed(6, "onset", [&] { DrawSpectrogramPanel(true); }); }
	if (panelOpen_[(size_t)Panel::Tempo]) { Timed(15, "tempo", [&] { DrawTempoPanel(); }); }
	if (panelOpen_[(size_t)Panel::Timeline]) { Timed(7, "timeline", [&] { DrawTimelinePanel(); }); }
	if (panelOpen_[(size_t)Panel::Notes]) { Timed(8, "notes", [&] { DrawNotesPanel(); }); }
	if (panelOpen_[(size_t)Panel::Transform]) { Timed(9, "transform", [&] { DrawTransformPanel(); }); }
	if (panelOpen_[(size_t)Panel::Nearby]) { Timed(14, "nearby", [&] { DrawNearbyPanel(); }); }
	if (panelOpen_[(size_t)Panel::Properties]) { DrawPropertiesPanel(); }
	if (panelOpen_[(size_t)Panel::Diff]) { DrawDiffPanel(); }
	// (つまんでいる・欄に入力している途中でなければ、戻せるように覚える)
	TrackTransformHistory(transform_.drag != TransformDrag::None || ui_->IsAnyItemActive());
	if (panelOpen_[(size_t)Panel::Explorer]) { Timed(11, "explorer", [&] { DrawExplorerPanel(); }); }
	if (panelOpen_[(size_t)Panel::Inspector]) { Timed(12, "inspector", [&] { DrawInspectorPanel(); }); }
	if (axisWidth_ <= 0) { axisWidth_ = 600; }

	DrawPreferences();
	DrawCurveWindow();
	DrawTransformConfirm();
	DrawConfirmPopup();
	DrawConvertPopup();
	DrawJposConvertPopup();
	DrawCommandCleanPopup();
	RunTests();
	Timed(13, "saveLayout", [&] { SaveLayout(false); });
}

void ChartEditor::HandleGameShortcuts() {
	const std::vector<ui::EditorKeyPress> presses = ui::TakeEditorKeyPresses();
	// (テキストや欄に入力しているときは、そちらが使う: PgUp・PgDn・Home・End はテキストの中を動かす)
	if (presses.empty() || textFocused_ || ui_->Io().wantText) { return; }
	const ChartData& cd = ctx_.session.chart;
	if (!ctx_.scene.Is(SceneId::Playing) || !cd.ChartCreateMode || cd.BarlineDatas.empty()) { return; }
	const int last = (int)cd.BarlineDatas.size() - 1;
	int target = barMoveRequest_ >= 0 ? barMoveRequest_ : cd.BarlineIndex;
	for (const ui::EditorKeyPress& press : presses) {
		const int step = press.shift ? PlayingScene::EditFastStep : 1;
		if (ctx_.keys.ShortcutMatches(ShortcutId::EditNextBar, press.key, press.shift, press.ctrl, true)) { target += step; }
		else if (ctx_.keys.ShortcutMatches(ShortcutId::EditPrevBar, press.key, press.shift, press.ctrl, true)) { target -= step; }
		else if (ctx_.keys.ShortcutMatches(ShortcutId::EditLastBar, press.key, press.shift, press.ctrl, false)) { target = last; }
		else if (ctx_.keys.ShortcutMatches(ShortcutId::EditFirstBar, press.key, press.shift, press.ctrl, false)) { target = 0; }
	}
	target = std::clamp(target, 0, last);
	if (target != cd.BarlineIndex) { barMoveRequest_ = target; }
}

void ChartEditor::DrawMenuBar() {
	if (!ui_->BeginMainMenuBar()) { return; }
	const Localization& lang = ctx_.lang;
	Document* active = ActiveDocument();
	if (ui_->BeginMenu(EditorUi::Label(lang.Tr("ファイル"), "file"))) {
		if (ui_->MenuItem(EditorUi::Label(lang.Tr("保存"), "save"), keys_->Name(EditorKey::Save), false, active != nullptr)) { Save(*active); }
		if (ui_->MenuItem(EditorUi::Label(lang.Tr("ファイルから読み直す"), "reload"), "", false, active != nullptr)) {
			if (active->dirty) {
				confirm_ = Confirm::ReloadFromDisk;
				confirmDoc_ = active;
				confirmOpened_ = false;
			}
			else { ReloadFromDisk(*active); }
		}
		// (.tja だけに効く。ほかのファイルを選んでいるときは押せない)
		const bool tja = active != nullptr && ChartFormatOf(Encoding::ToPath(active->path)) == ChartFormat::Tja;
		if (ui_->MenuItem(EditorUi::Label(lang.Tr(".tja を .tmg に変換..."), "convertToTmg"), "", false, tja)) { BeginConvert(*active); }
		ui_->Separator();
		if (ui_->MenuItem(EditorUi::Label(lang.Tr("エディターを閉じる"), "close"))) {
			const bool dirty = std::any_of(docs_.begin(), docs_.end(), [](const auto& doc) { return doc->dirty; });
			if (dirty) {
				confirm_ = Confirm::CloseWindow;
				confirmOpened_ = false;
			}
			else { closeAfterFrame_ = true; }
		}
		ui_->EndMenu();
	}
	DrawEditMenu();
	if (ui_->BeginMenu(EditorUi::Label(lang.Tr("再生"), "play"))) {
		const bool playing = ctx_.scene.Is(SceneId::Playing) && ctx_.config.ChartCreateMode && !ctx_.session.chart.ChartCreateMode;
		const std::string label = playing ? lang.Tr("止める") : lang.Tr("カーソルの小節から再生");
		if (ui_->MenuItem(EditorUi::Label(label, "playFromCursor"), keys_->Name(EditorKey::Play))) { PlayFromCursor(); }
		if (ui_->MenuItem(EditorUi::Label(lang.Tr("タイムラインをカーソルの位置へ"), "seekToCursor"), keys_->Name(EditorKey::SeekToCursor))) { SeekToTextCursor(); }
		ui_->EndMenu();
	}
	if (ui_->BeginMenu(EditorUi::Label(lang.Tr("表示"), "view"))) {
		for (size_t i = 0; i < panelOpen_.size(); ++i) {
			if (ui_->MenuItem(EditorUi::PanelTitle(lang, (Panel)i) + "###menu" + kPanelIds[i], "", &panelOpen_[i])) { ui_->MarkDirty(); }
		}
		ui_->Separator();
		if (ui_->MenuItem(EditorUi::Label(lang.Tr("並べ方を元に戻す"), "resetLayout"))) { resetLayout_ = true; }
		ui_->EndMenu();
	}
	if (ui_->BeginMenu(EditorUi::Label(lang.Tr("設定"), "settings"))) {
		bool follow = follow_;
		if (ui_->MenuItem(EditorUi::Label(lang.Tr("今の時刻を追いかける"), "follow"), keys_->Name(EditorKey::Follow), &follow)) { SetFollow(follow); }
		// 追いかけるとき、今の時刻を置く位置 (パネルの左端 0% 〜 右端 100%。タイムラインのツールバーにもある)
		float at = (float)(followAt_ * 100);
		ui_->Text(lang.Tr("追いかける位置"));
		if (EditorDraw::SliderWithInput(*ui_, "##followAtMenu", at, 0, 100, "{:.0f} %", 200, 56, 0, "{:.0f}").changed) {
			followAt_ = at / 100.0;
			ui_->MarkDirty();
		}
		ui_->ItemTooltip(lang.Tr("追いかけるとき、今の時刻の線をパネルのどこに置くか (左端 0%・真ん中 50%・右端 100%)"));
		ui_->Separator();
		DrawFontSettings();
		ui_->Separator();
		if (ui_->MenuItem(EditorUi::Label(lang.Tr("プリファレンス..."), "preferences"))) { prefsOpen_ = true; }
		ui_->EndMenu();
	}
	DrawCourseMenu();
	ui_->EndMainMenuBar();
}

void ChartEditor::DrawFontSettings() {
	const Localization& lang = ctx_.lang;
	ui_->Text(lang.Tr("フォント (名前かファイルのパス。空なら既定)"));
	ui_->NextItemWidth(260);
	const bool entered = ui_->InputText("##font", &fontInput_, gui::InputEnter);
	ui_->SameLine();
	if (ui_->Button(EditorUi::Label(lang.Tr("適用"), "applyFont")) || entered) {
		if (const SettingInfo* info = GameConfig::FindSetting("EditorFont")) {
			const SettingActions::Result result = SettingActions::Change(ctx_, *info, fontInput_, true);
			if (!result.ok || !result.message.empty()) { SetStatus(result.message, !result.ok); }
		}
	}
	int size = ctx_.config.EditorFontSize;
	ui_->Text(lang.Tr("文字の大きさ"));
	const EditorDraw::SliderResult sized = EditorDraw::SliderWithInput(*ui_, "##fontSize", size, 8, 48, "{} px", 200, 56);
	if (sized.changed && size != ctx_.config.EditorFontSize) {
		if (const SettingInfo* info = GameConfig::FindSetting("EditorFontSize")) { SettingActions::Change(ctx_, *info, std::to_string(size), sized.done); }
	}
	if (sized.done) {
		std::string message;
		SettingActions::Save(ctx_, message); // (つまみを放したら config.json に保存する)
	}
	// テキストの文字の大きさ (0 なら上と同じ)
	int textSize = ctx_.config.EditorTextFontSize;
	ui_->Text(lang.Tr("テキストの文字の大きさ (0 なら上と同じ)"));
	const EditorDraw::SliderResult textSized = EditorDraw::SliderWithInput(*ui_, "##textFontSize", textSize, 0, 64, textSize == 0 ? lang.Tr("上と同じ") : "{} px", 200, 56);
	if (textSized.changed && textSize != ctx_.config.EditorTextFontSize) {
		if (const SettingInfo* info = GameConfig::FindSetting("EditorTextFontSize")) { SettingActions::Change(ctx_, *info, std::to_string(textSize), textSized.done); }
	}
	if (textSized.done) {
		std::string message;
		SettingActions::Save(ctx_, message);
	}
	ui_->PushWrap(ui_->FontSize() * 36);
	ui_->TextDisabled(lang.Tr("(config.json の EditorFont・EditorFontSize・EditorTextFontSize。「/」コマンドでも変えられます)"));
	ui_->PopWrap();
}

// プリファレンス: エディターの設定をまとめた窓 (パネルの欄・メニューと同じ値を変える。並べ方の editor_layout.ini と config.json に残る)
// ------------------------------------------------------------
// 変化の曲線 (#CURVE) を描く窓
// ------------------------------------------------------------

const std::vector<CurveCommand>& ChartEditor::CurvesOf(const Document& doc) {
	if (writtenCurves_.doc != &doc || writtenCurves_.version != doc.editVersion) { writtenCurves_ = { &doc, doc.editVersion, CurveCommand::ReadAll(CurrentLines(doc), ctx_.lang) }; }
	return writtenCurves_.items;
}

std::string ChartEditor::CurveAtCursor(const Document& doc) {
	if (ChartFormatOf(Encoding::ToPath(doc.path)) != ChartFormat::Tmg) { return ""; }
	const int line = doc.text->GetCursorPosition().line;
	if (NoteEditing::CommandNameOf(doc.text->GetLineText(line)) != "#CURVE") { return ""; }
	const auto& curves = CurvesOf(doc);
	const auto found = std::ranges::find_if(curves, [line](const CurveCommand& curve) { return curve.readable && line >= curve.line && line <= curve.endLine; });
	return found != curves.end() ? found->name : std::string();
}

void ChartEditor::OpenCurveWindow(const std::string& name) {
	const Document* doc = ActiveDocument();
	const CurveCommand* curve = nullptr;
	if (doc != nullptr && !name.empty()) {
		const auto& curves = CurvesOf(*doc);
		const auto found = std::ranges::find(curves, name, &CurveCommand::name);
		if (found != curves.end()) { curve = &*found; }
	}
	curveWindow_.Open(curve);
	ui_->FocusWindow("###curveWindow");
}

void ChartEditor::DrawCurveWindow() {
	if (!curveWindow_.open) { return; }
	const Localization& lang = ctx_.lang;
	Document* doc = ActiveDocument();
	const bool usable = doc != nullptr && ChartFormatOf(Encoding::ToPath(doc->path)) == ChartFormat::Tmg;
	switch (curveWindow_.Draw(*ui_, lang, usable ? CurvesOf(*doc) : std::vector<CurveCommand>(), usable ? EditorUi::FileNameOf(doc->path) : std::string(),
		usable ? std::string() : lang.Tr("書く先がありません (.tmg の譜面のタブを選んでください)"))) {
	case CurveWindow::Action::Write: if (usable) { WriteCurve(*doc); } break;
	case CurveWindow::Action::Copy:
		ui_->SetClipboardText(CurveCommand::TextOf(curveWindow_.Name(), curveWindow_.Between()));
		SetStatus(lang.Tr("命令をコピーしました"));
		break;
	case CurveWindow::Action::None: break;
	}
}

void ChartEditor::WriteCurve(Document& doc) {
	const std::vector<std::string> before = CurrentLines(doc);
	int line = 0;
	const std::vector<std::string> after = CurveCommand::Written(before, doc.text->GetCursorPosition().line, curveWindow_.Name(), curveWindow_.Between(), ctx_.lang, line);
	if (after == before) {
		SetStatus(ctx_.lang.Tr("もう同じ曲線が書いてあります"));
		return;
	}
	ReplaceDocumentLines(doc, before, after);
	SetStatus(ctx_.lang.Format("曲線「{0}」を {1} 行目に書きました", curveWindow_.Name(), line + 1) + "  " + ctx_.lang.Tr("保存すると、ゲームに反映") + KeyHint(EditorKey::Save, "{0}"));
}

void ChartEditor::DrawPreferences() {
	if (!prefsOpen_) { return; }
	const Localization& lang = ctx_.lang;
	ui_->NextWindowSize(Vec2(ui_->FontSize() * 40, ui_->FontSize() * 30), gui::When::First);
	if (!ui_->Begin(lang.Tr("プリファレンス") + "###preferences", &prefsOpen_)) {
		ui_->End();
		return;
	}
	auto row = [this](const std::string& label) {
		ui_->AlignText();
		ui_->Text(label);
		ui_->SameLine(ui_->FontSize() * 20); // (名前の列。一番長い名前が収まる幅)
	};
	if (ui_->BeginTabBar("##prefsTabs")) {
		if (ui_->BeginTab(lang.Tr("全般"))) {
			DrawFontSettings();
			ui_->Separator();
			bool follow = follow_;
			if (ui_->Checkbox(EditorUi::Label(lang.Tr("今の時刻を追いかける"), "prefsFollow"), &follow)) { SetFollow(follow); }
			row(lang.Tr("追いかける位置"));
			float at = (float)(followAt_ * 100);
			if (EditorDraw::SliderWithInput(*ui_, "##prefsFollowAt", at, 0, 100, "{:.0f} %", 200, 56, 0, "{:.0f}").changed) {
				followAt_ = at / 100.0;
				ui_->MarkDirty();
			}
			row(lang.Tr("時間軸の拡大 (波形・タイムライン)"));
			float zoom = (float)pxPerSec_;
			if (EditorDraw::SliderWithInput(*ui_, "##prefsZoom", zoom, (float)MinPxPerSec, (float)MaxPxPerSec, "{:.0f} px/s", 200, 56, gui::SliderLog, "{:.0f}").changed) { pxPerSec_ = zoom; }
			row(lang.Tr("ホイールで送る量 (波形・タイムライン)"));
			float step = (float)(wheelStep_ * 100);
			if (EditorDraw::SliderWithInput(*ui_, "##prefsWheel", step, (float)(MinWheelStep * 100), (float)(MaxWheelStep * 100), "{:.0f} %", 200, 56, gui::SliderLog, "{:.0f}").changed) {
				wheelStep_ = step / 100.0;
				ui_->MarkDirty();
			}
			ui_->ItemTooltip(lang.Tr("ホイール 1 目盛りで、パネルの幅の何 % 送るか (Shift を押しながらなら 5 倍)"));
			ui_->EndTab();
		}
		if (ui_->BeginTab(lang.Tr("ノーツエディター"))) {
			row(lang.Tr("分割数"));
			ui_->NextItemWidth(120);
			if (ui_->InputInt("##prefsDivision", &division_, 1, 4)) { division_ = std::clamp(division_, 1, NoteEditing::MaxSlots); }
			if (ui_->Checkbox(EditorUi::Label(lang.Tr("分割数を拍で出す (osu! 風。1/4 = 1 小節の 16 等分)"), "prefsBeat"), &beatDivisor_)) { ui_->MarkDirty(); }
			if (ui_->Checkbox(EditorUi::Label(lang.Tr("BPM で流す"), "prefsBpmFlow"), &notesBpmFlow_)) { ui_->MarkDirty(); }
			row(lang.Tr("拡大"));
			float zoom = (float)notesAxis_.pxPerSec;
			if (EditorDraw::SliderWithInput(*ui_, "##prefsNotesZoom", zoom, (float)MinPxPerSec, (float)MaxPxPerSec, "{:.0f} px/s", 200, 56, gui::SliderLog, "{:.0f}").changed) {
				notesAxis_.pxPerSec = zoom;
				ui_->MarkDirty();
			}
			row(lang.Tr("音符の大きさの倍率"));
			if (EditorDraw::SliderWithInput(*ui_, "##prefsNoteZoom", noteZoom_, 0.25f, 4.0f, "x{:.2f}", 200, 56, gui::SliderLog).changed) { ui_->MarkDirty(); }
			row(lang.Tr("ホイールで送る量"));
			float notesStep = (float)(notesAxis_.wheelStep * 100);
			if (EditorDraw::SliderWithInput(*ui_, "##prefsNotesWheel", notesStep, (float)(MinWheelStep * 100), (float)(MaxWheelStep * 100), "{:.0f} %", 200, 56, gui::SliderLog, "{:.0f}").changed) {
				notesAxis_.wheelStep = notesStep / 100.0;
				ui_->MarkDirty();
			}
			ui_->ItemTooltip(lang.Tr("ノーツエディターでホイール 1 目盛りに、パネルの幅の何 % 送るか (Shift を押しながらなら 5 倍。波形・タイムラインとは別)"));
			ui_->EndTab();
		}
		if (ui_->BeginTab(lang.Tr("スペクトログラム"))) {
			DrawSpectrumToolbar(true); // (パネルの上の欄と同じもの)
			ui_->EndTab();
		}
		if (ui_->BeginTab(lang.Tr("トランスフォーム"))) {
			DrawTransformSettings();
			ui_->EndTab();
		}
		if (ui_->BeginTab(lang.Tr("キー"), nullptr, prefsKeysTab_ ? gui::TabSelect : 0)) {
			prefsKeysTab_ = false;
			DrawKeySettings();
			ui_->EndTab();
		}
		else if (keyCapture_ >= 0) { keyCapture_ = -1; } // (ほかのタブへ移ったら、決めるのをやめる)
		ui_->EndTabBar();
	}
	ui_->End();
}

void ChartEditor::DrawStatusBar() {
	if (ui_->BeginBottomBar("##statusBar", ui_->FrameHeight())) {
		const ChartData& cd = ctx_.session.chart;
		const Localization& lang = ctx_.lang;
		// 欄ごとに幅を決めて並べる (再生中に小節や秒数の桁が変わっても、右の欄が左右に動かないように。widest: その欄で一番広い文)
		ui_->AlignText();
		float next = ui_->CursorX();
		auto field = [this, &next](const std::string& text, const std::string& widest) {
			ui_->SameLine(next);
			ui_->Text(text);
			next += (std::max)(ui_->TextSize(text).x, ui_->TextSize(widest).x) + 24;
		};
		if (!ctx_.scene.Is(SceneId::Playing)) { field(lang.Tr("譜面を演奏していません"), ""); }
		else {
			const int last = (int)cd.BarlineDatas.size() - 1;
			field(cd.ChartCreateMode ? lang.Tr("停止中") : lang.Tr("再生中"), lang.Tr("停止中"));
			field(lang.Format("小節 {0} / {1}", cd.BarlineIndex, last), lang.Format("小節 {0} / {1}", last, last));
		}
		field(lang.Format("{0} 秒", EditorUi::Seconds(SongNow())), lang.Format("{0} 秒", "-0000.000"));
		field(lang.Format("{0} px/秒", (int)std::lround(pxPerSec_)), lang.Format("{0} px/秒", 4000));
		// 右: 書き方の確かめ・選んでいる範囲 (かファイル全体) の数・カーソルの位置・文字コード・改行
		// (狭くて入らなければ、数・文字コードと改行・カーソルの位置の順に省く。知らせが出ている間は、それを読める幅も空ける)
		const bool notice = statusTimer_.IsRunning() && statusTimer_.Elapsed() < StatusDuration && !status_.empty();
		float right = ui_->WindowSize().x;
		const float room = right - next - (notice ? (std::min)(ui_->TextSize(status_).x, right * 0.25f) + 24 : 0) - 12;
		if (Document* doc = ActiveDocument()) {
			const gui::TextPos cursor = doc->text->GetCursorPosition();
			std::string counts;
			if (doc->text->HasSelection()) {
				// (選び直したか書き換えたときだけ数え直す)
				SelectionCount& c = selectionCount_;
				if (c.doc != doc || c.version != doc->editVersion || c.selection != doc->text->GetSelectionVersion()) {
					c = SelectionCount{ doc, doc->editVersion, doc->text->GetSelectionVersion() };
					const std::string selected = doc->text->GetSelectedText();
					for (unsigned char ch : selected) { c.characters += (ch & 0xC0) != 0x80 && ch != '\n' ? 1 : 0; } // (UTF-8 の文字の数。改行は数えない)
					// (#START〜#END の中かは、選んだ範囲の頭の行で決める)
					bool inside = false;
					for (int i = 0; i < doc->text->GetSelectionStart().line; ++i) {
						const std::string& text = doc->text->GetLineText(i);
						if (ChartHighlight::IsBlockBoundary(text)) { inside = NoteEditing::CommandNameOf(text) == "#START"; }
					}
					const std::vector<std::string> lines = ChartLines::SplitText(selected);
					for (int i = 0; i < (int)lines.size(); i = ChartSourceMap::CommandEndLine(lines, i) + 1) { // (行をまたぐ命令の続きは飛ばす)
						if (ChartHighlight::IsBlockBoundary(lines[(size_t)i])) { inside = NoteEditing::CommandNameOf(lines[(size_t)i]) == "#START"; }
						CountChartLine(lines[(size_t)i], inside, c.notes, c.measures);
					}
				}
				counts = lang.Format("選択: {0} 文字・音符 {1}・小節 {2}", c.characters, c.notes, c.measures);
				if (doc->text->HasManyCursors()) { counts = lang.Format("カーソル {0} 個", doc->text->GetCursorCount()) + "・" + counts; }
			}
			else if (doc->text->HasManyCursors()) { counts = lang.Format("カーソル {0} 個", doc->text->GetCursorCount()); }
			else if (ChartFormatOf(Encoding::ToPath(doc->path)).has_value()) { counts = lang.Format("音符 {0}・小節 {1}", doc->noteCount, doc->measureCount); }
			std::string lintText, lintFull;
			if (ChartFormatOf(Encoding::ToPath(doc->path)).has_value() && doc->lintedVersion >= 0) {
				if (doc->lintError) { lintFull = doc->lintLine > 0 ? lang.Format("× {0} 行目: {1}", doc->lintLine, doc->lintText) : "× " + doc->lintText; }
				else if (!doc->lintNotices.empty()) {
					const auto& [line, text] = *doc->lintNotices.begin();
					lintFull = lang.Format("△ {0} 行目: {1}", line, text);
					if (doc->lintNotices.size() > 1) { lintFull += lang.Format(" (ほか {0} 件)", doc->lintNotices.size() - 1); }
				}
				else { lintFull = lang.Tr("✓ 書き方 OK"); }
				if (room > ui_->FontSize() * 4) { lintText = ui_->Fit(lintFull, (std::min)(right * 0.3f, room)); } // (全部はマウスを乗せたときに)
			}
			const float lintWidth = lintText.empty() ? 0 : ui_->TextSize(lintText).x;
			const std::string place = lang.Format("行 {0}、列 {1}", cursor.line + 1, cursor.column + 1);
			const std::string file = place + "    " + EditorUi::EncodingName(doc->encoding) + (doc->bom.empty() ? "" : " BOM") + "    " + (doc->newline == "\r\n" ? "CRLF" : "LF");
			std::string info;
			for (const std::string& text : { counts.empty() ? file : counts + "    " + file, file, place }) {
				if (ui_->TextSize(text).x + (lintText.empty() ? 0 : lintWidth + 36) <= room) {
					info = text;
					break;
				}
			}
			const float infoLeft = right - ui_->TextSize(info).x - 12;
			right = infoLeft;
			if (!lintText.empty()) {
				// (書き方の確かめの結果は、その左に。エラーなら赤い地に白で。知らない命令だけなら △)
				right = infoLeft - lintWidth - (info.empty() ? 0 : 36);
				ui_->SameLine(right);
				if (doc->lintError) {
					const Vec2 at = ui_->CursorPos();
					ui_->Draw().Fill(Vec2(at.x - 4, at.y), Vec2(at.x + lintWidth + 4, at.y + ui_->FrameHeight()), Rgba(200, 50, 50));
				}
				ui_->Text(lintText);
				if (ui_->IsItemHovered() && (doc->lintError || !doc->lintNotices.empty())) { ui_->SetTooltip(lintFull + "\n" + lang.Tr("書いている途中の文を読んでみた結果 (保存していなくても確かめます)")); }
			}
			ui_->SameLine(infoLeft);
			ui_->Text(info);
		}
		// 知らせは、右の欄の手前まで (入らなければ切って、全部はマウスを乗せたときに)
		if (notice) {
			const std::string text = ui_->Fit(status_, right - next - 24);
			ui_->SameLine(next);
			ui_->TextColored(statusError_ ? Rgba(255, 191, 191) : Rgba(255, 255, 255), text);
			if (text != status_) { ui_->ItemTooltip(status_); }
		}
	}
	ui_->EndBottomBar();
}

void ChartEditor::DrawTextPanel() {
	if (!ui_->Begin(EditorUi::PanelWindowName(ctx_.lang, Panel::Text), &panelOpen_[(size_t)Panel::Text])) {
		ui_->End();
		return;
	}
	const Localization& lang = ctx_.lang;
	if (ui_->BeginTabBar("##documents", gui::TabBarReorder)) {
		Document* chart = ChartDocument();
		Document* closing = nullptr;
		Document* closeOthers = nullptr; // (右クリックの「ほかのタブを閉じる」)
		bool selectedShown = false;
		for (size_t i = 0; i < docs_.size(); ++i) {
			Document& doc = *docs_[i];
			int flags = doc.dirty ? gui::TabUnsaved : 0;
			if (selectDoc_ == (int)i) { flags |= gui::TabSelect; }
			bool open = true;
			const std::string label = EditorUi::FileNameOf(doc.path) + "###doc:" + doc.path;
			const bool visible = ui_->BeginTab(label, &doc == chart ? nullptr : &open, flags);
			ui_->ItemTooltip(doc.path);
			// 右クリック: タブのメニュー
			if (ui_->BeginContextItem("##tabMenu" + std::to_string(i))) {
				if (ui_->MenuItem(EditorUi::Label(lang.Tr("保存"), "saveTab"), keys_->Name(EditorKey::Save), false, doc.dirty)) { Save(doc); }
				if (ui_->MenuItem(EditorUi::Label(lang.Tr("タブを閉じる"), "closeTab"), keys_->Name(EditorKey::CloseTab), false, &doc != chart)) { closing = &doc; }
				if (ui_->MenuItem(EditorUi::Label(lang.Tr("ほかのタブを閉じる"), "closeOthers"), "", false, docs_.size() > 1)) { closeOthers = &doc; }
				ui_->Separator();
				if (ui_->MenuItem(EditorUi::Label(lang.Tr("エクスプローラーのパネルにフォルダを出す"), "revealTab"))) {
					explorerFile_ = doc.path;
					explorerRoot_ = Encoding::FromPath(Encoding::ToPath(doc.path).parent_path());
					panelOpen_[(size_t)Panel::Explorer] = true;
				}
				if (ui_->MenuItem(EditorUi::Label(lang.Tr("パスをコピー"), "copyPath"))) { ui_->SetClipboardText(doc.path); }
				ui_->EndPopup();
			}
			// 選ぶのを頼んだタブ (selectDoc_) があれば、そのタブが出るまでは、ほかのタブが出ていても選んでいるタブにしない
			// (新しく開いたウィンドウ・隠れていたパネルの最初のフレームは、前のタブが出ることがある)
			if (visible && (selectDoc_ < 0 || selectDoc_ == (int)i)) {
				activeDoc_ = (int)i;
				if (selectDoc_ == (int)i) { selectedShown = true; }
			}
			if (visible) {
				// 気を付けること
				if (!doc.roundTrips) {
					EditorDraw::Note(*ui_, lang.Tr("※ このファイルは、保存すると元と同じバイト列にならないところがあります (改行が混ざっている・文字コードとして正しくない文字など)"), Rgba(255, 178, 76));
				}
				if (doc.externalChange) {
					EditorDraw::Note(*ui_, lang.Tr("ファイルが外で書き換えられています (未保存の変更があるので、読み直していません)"), Rgba(255, 128, 128));
				}
				if (loadError_.active && SamePath(loadError_.path, doc.path)) {
					ui_->PushTextColor(Rgba(255, 140, 140));
					ui_->TextWrapped(loadError_.line > 0 ? lang.Format("読み込めませんでした ({0} 行目): {1}", loadError_.line, loadError_.text) : lang.Format("読み込めませんでした: {0}", loadError_.text));
					ui_->PopTextColor();
					EditorDraw::Note(*ui_, lang.Tr("直して保存すると、読み直します (ゲームの読み込み画面で Esc を押すと選曲画面へ)") + KeyHint(EditorKey::Save, TrKey("{0} で保存")));
				}
				if (!loadWarnings_.empty() && &doc == chart) {
					ui_->PushTextColor(Rgba(255, 217, 102));
					const bool open = ui_->TreeNode(lang.Format("読めましたが、知らせが {0} 件あります", (int)loadWarningTotal_) + "###loadWarnings");
					ui_->PopTextColor();
					ui_->SameLine();
					if (ui_->SmallButton(EditorUi::Label(lang.Tr("閉じる"), "closeWarnings"))) { loadWarnings_.clear(); }
					if (open) {
						for (const std::string& warning : loadWarnings_) { ui_->TextWrapped(warning); }
						ui_->TreePop();
					}
				}
				if (findOpen_) { DrawFindBar(doc); }
				if (!testTyping_.empty() && &doc == chart && testMouseAt_ >= testMouse_.size() && testTypingDelay_-- <= 0) {
					// (テスト: テキストの部品を選んで、入力の列に 1 文字入れる)
					focusTextDoc_ = &doc;
					const char typed = testTyping_.front();
					const auto special = std::find_if(std::begin(kTestKeys), std::end(kTestKeys), [typed](const TestKey& key) { return key.code == typed; });
					if (special != std::end(kTestKeys)) {
						ui_->Test({ .mods = special->mods, .keys = { special->key } }); // (キーとして押して離す。Shift なども一緒に)
					}
					else { ui_->Test({ .text = std::string(1, typed) }); }
					testTyping_.erase(testTyping_.begin());
					if (special != std::end(kTestKeys)) { testTypingDelay_ = 8; } // (押す・離すは何フレームかに分けて届くので、次と重ならないように待つ)
				}
				if (testMouseAt_ < testMouse_.size() && &doc == chart && testMouseDelay_-- <= 0) {
					// (テスト: テキストの欄の左上からの位置へ、マウスを動かす・押す・離す)
					const TestMouseStep& step = testMouse_[testMouseAt_++];
					const Vec2 origin = ui_->CursorPos();
					const Vec2 size = ui_->Avail();
					ui_->Test({ .mouse = Vec2(origin.x + (step.xRate ? step.x / 100 * size.x : step.x), origin.y + (step.yRate ? step.y / 100 * size.y : step.y)),
						.button = step.button, .wheel = step.wheel, .mods = step.modifiers });
				}
				// (入力の候補: 出しているときは上下・Enter・Tab・Esc を先に受け取る)
				const bool textFocused = ui_->IsWindowFocused();
				CompletionBeforeRender(doc, textFocused);
				if (focusTextDoc_ == &doc) {
					// (FocusText: テキスト欄に入力を移す)
					ui_->NextWindowFocus();
					focusTextDoc_ = nullptr;
				}
				// (テキストの文字の大きさは UI と別に決められる: EditorTextFontSize。0 なら UI と同じ)
				const int textSize = ctx_.config.EditorTextFontSize;
				ui_->PushFontSize(textSize > 0 ? (float)textSize : ui_->FontSize());
				doc.text->Render("##text", ui_->Avail());
				ui_->PopFontSize();
				if (doc.text->IsTextChanged()) { AfterProgrammaticEdit(doc); }
				CompletionAfterRender(doc, textFocused);
				// 右クリック: 編集のメニュー
				if (ui_->BeginContextItem("##textMenu")) {
					if (ui_->MenuItem(EditorUi::Label(lang.Tr("元に戻す"), "undo"), keys_->Name(EditorKey::Undo), false, doc.text->CanUndo())) {
						doc.text->Undo();
						AfterProgrammaticEdit(doc);
						FocusText(doc);
					}
					if (ui_->MenuItem(EditorUi::Label(lang.Tr("やり直す"), "redo"), keys_->Name(EditorKey::Redo), false, doc.text->CanRedo())) {
						doc.text->Redo();
						AfterProgrammaticEdit(doc);
						FocusText(doc);
					}
					ui_->Separator();
					if (ui_->MenuItem(EditorUi::Label(lang.Tr("切り取り"), "cut"), keys_->Name(EditorKey::Cut))) {
						doc.text->Cut();
						AfterProgrammaticEdit(doc);
						FocusText(doc);
					}
					if (ui_->MenuItem(EditorUi::Label(lang.Tr("コピー"), "copy"), keys_->Name(EditorKey::Copy))) {
						doc.text->Copy();
						FocusText(doc);
					}
					if (ui_->MenuItem(EditorUi::Label(lang.Tr("貼り付け"), "paste"), keys_->Name(EditorKey::Paste))) {
						doc.text->Paste();
						AfterProgrammaticEdit(doc);
						FocusText(doc);
					}
					if (ui_->MenuItem(EditorUi::Label(lang.Tr("すべて選択"), "selectAll"), keys_->Name(EditorKey::SelectAll))) {
						doc.text->SelectAll();
						FocusText(doc);
					}
					if (ui_->MenuItem(EditorUi::Label(lang.Tr("選んだ範囲の命令を消して整える..."), "cleanCommands"), "", false, doc.text->HasSelection() && ChartFormatOf(Encoding::ToPath(doc.path)))) { BeginCommandClean(doc); }
					ui_->Separator();
					if (ui_->MenuItem(EditorUi::Label(lang.Tr("検索"), "find"), keys_->Name(EditorKey::Find))) { OpenFind(false); }
					if (ui_->MenuItem(EditorUi::Label(lang.Tr("置換"), "replace"), keys_->Name(EditorKey::Replace))) { OpenFind(true); }
					if (ui_->MenuItem(EditorUi::Label(lang.Tr("定義へ移る"), "definition"), keys_->Name(EditorKey::GoToDefinition))) { GoToDefinition(doc); }
					if (const std::string curve = CurveAtCursor(doc); !curve.empty() && ui_->MenuItem(EditorUi::Label(lang.Format("曲線「{0}」を描く画面で開く", curve), "openCurve"))) { OpenCurveWindow(curve); }
					if (ui_->MenuItem(EditorUi::Label(lang.Tr("カーソルの小節から再生"), "playHere"), keys_->Name(EditorKey::Play), false, &doc == chart)) { PlayFromCursor(); }
					if (ui_->MenuItem(EditorUi::Label(lang.Tr("タイムラインをカーソルの位置へ"), "seekHere"), keys_->Name(EditorKey::SeekToCursor), false, &doc == chart)) { SeekToTextCursor(); }
					if (const ChartLint::Course* here = &doc == CourseDocument() ? CourseOfLine(doc, doc.text->GetCursorPosition().line) : nullptr; here != nullptr && here->course != LoadedCourse()) {
						if (ui_->MenuItem(EditorUi::Label(lang.Format("この難易度 ({0}) を読み込む", EditorUi::CourseName(here->course)), "courseHere"))) { RequestCourse(here->course, false); }
					}
					ui_->Separator();
					// 畳む (カーソルの行を含む一番内側の範囲。行番号と文の間の印を押しても畳める)
					const int cursorLine = doc.text->GetCursorPosition().line;
					int foldLine = -1;
					for (const auto& [from, to] : doc.foldRegions) {
						if (cursorLine >= from && cursorLine <= to) { foldLine = from; }
					}
					const bool folded = foldLine >= 0 && doc.text->IsFolded(foldLine);
					if (ui_->MenuItem(EditorUi::Label(folded ? lang.Tr("ここを開く") : lang.Tr("ここを畳む"), "foldHere"), "", false, foldLine >= 0)) { doc.text->ToggleFold(foldLine); }
					if (ui_->MenuItem(EditorUi::Label(lang.Tr("すべて畳む"), "foldAll"), "", false, !doc.foldRegions.empty())) { doc.text->FoldAll(); }
					if (ui_->MenuItem(EditorUi::Label(lang.Tr("すべて開く"), "unfoldAll"), "", false, doc.text->HasFolds())) { doc.text->UnfoldAll(); }
					ui_->EndPopup();
				}
				textFocused_ = doc.text->IsFocused();
				ui_->EndTab();
			}
			if (!open) { closing = &doc; }
		}
		ui_->EndTabBar();
		if (selectedShown || selectDoc_ >= (int)docs_.size()) { selectDoc_ = -1; }
		if (closing != nullptr) { RequestClose(*closing); }
		if (closeOthers != nullptr) {
			// 未保存の変更が無い、読み込んでいる譜面でないタブだけを閉じる (未保存のものは残して知らせる)
			bool kept = false;
			for (size_t k = docs_.size(); k-- > 0;) {
				Document& other = *docs_[k];
				if (&other == closeOthers || &other == chart) { continue; }
				if (other.dirty) { kept = true; continue; }
				CloseDocument(other);
			}
			if (kept) { SetStatus(lang.Tr("未保存の変更があるタブは残しました")); }
		}
	}
	ui_->End();
}

void ChartEditor::RequestClose(Document& doc) {
	if (&doc == ChartDocument()) {
		SetStatus(ctx_.lang.Tr("読み込んでいる譜面のタブは閉じられません"));
		return;
	}
	if (doc.dirty) {
		confirm_ = Confirm::CloseDocument;
		confirmDoc_ = &doc;
		confirmOpened_ = false;
	}
	else { CloseDocument(doc); }
}

// ------------------------------------------------------------
// 編集のショートカット (元に戻す・やり直す・検索)
// ------------------------------------------------------------

ChartEditor::Document* ChartEditor::EditTarget() {
	Document* chart = ChartDocument();
	return chart != nullptr ? chart : ActiveDocument();
}

void ChartEditor::UndoRedo(Document& doc, bool redo, bool preferGroup) {
	const Localization& lang = ctx_.lang;
	// (ノーツエディター・トランスフォームが、取り込むファイルもまとめて書き換えたものなら、まとめて戻す・やり直す)
	ChartEditGroup& group = lastChartEdit_;
	auto open = [this](const Document* target) { return std::any_of(docs_.begin(), docs_.end(), [target](const auto& item) { return item.get() == target; }); };
	// (取り込むファイルだけを書き換えたものも、まとめて戻す。そのあとに文を書き換えていれば (版が違えば) 使わない)
	const bool grouped = !group.docs.empty() && group.undone == redo &&
		(preferGroup || std::any_of(group.docs.begin(), group.docs.end(), [&](const auto& item) { return item.first == &doc; })) &&
		std::all_of(group.docs.begin(), group.docs.end(), [&](const auto& item) { return open(item.first) && item.first->editVersion == item.second && (redo ? item.first->text->CanRedo() : item.first->text->CanUndo()); });
	if (grouped) {
		std::vector<Document*> save;
		for (auto& [target, version] : group.docs) {
			const bool wasSaved = !target->dirty;
			if (redo) { target->text->Redo(); }
			else { target->text->Undo(); }
			AfterProgrammaticEdit(*target);
			version = target->editVersion;
			if (wasSaved && target->dirty) { save.push_back(target); }
		}
		group.undone = !redo;
		for (Document* target : save) { Save(*target); }
		for (auto& [target, version] : group.docs) { version = target->editVersion; }
		std::string names;
		for (const auto& [target, version] : group.docs) { names += (names.empty() ? "" : ", ") + EditorUi::FileNameOf(target->path); }
		SetStatus(redo ? lang.Format("やり直しました ({0})", names) : lang.Format("元に戻しました ({0})", names));
		return;
	}
	if (redo ? !doc.text->CanRedo() : !doc.text->CanUndo()) {
		SetStatus(redo ? lang.Tr("やり直せるものがありません") : lang.Tr("元に戻せるものがありません"));
		return;
	}
	const bool wasSaved = !doc.dirty;
	if (redo) { doc.text->Redo(); }
	else { doc.text->Undo(); }
	AfterProgrammaticEdit(doc);
	if (wasSaved && doc.dirty) {
		if (Save(doc)) { SetStatus(redo ? lang.Tr("やり直して、保存しました") : lang.Tr("元に戻して、保存しました")); }
		return;
	}
	SetStatus(redo ? lang.Tr("やり直しました") : lang.Tr("元に戻しました"));
}

void ChartEditor::DrawEditMenu() {
	const Localization& lang = ctx_.lang;
	if (!ui_->BeginMenu(EditorUi::Label(lang.Tr("編集"), "edit"))) { return; }
	Document* doc = ActiveDocument();
	const bool any = doc != nullptr;
	// (メニューを開くとメニューバーがフォーカスを取るので、テキストの編集を選んだら、テキストに入力を戻す)
	if (ui_->MenuItem(EditorUi::Label(lang.Tr("元に戻す"), "undo"), keys_->Name(EditorKey::Undo), false, any && doc->text->CanUndo())) {
		UndoRedo(*doc, false);
		FocusText(*doc);
	}
	if (ui_->MenuItem(EditorUi::Label(lang.Tr("やり直す"), "redo"), keys_->Name(EditorKey::Redo), false, any && doc->text->CanRedo())) {
		UndoRedo(*doc, true);
		FocusText(*doc);
	}
	ui_->Separator();
	if (ui_->MenuItem(EditorUi::Label(lang.Tr("切り取り"), "cut"), keys_->Name(EditorKey::Cut), false, any)) {
		doc->text->Cut();
		AfterProgrammaticEdit(*doc);
		FocusText(*doc);
	}
	if (ui_->MenuItem(EditorUi::Label(lang.Tr("コピー"), "copy"), keys_->Name(EditorKey::Copy), false, any)) {
		doc->text->Copy();
		FocusText(*doc);
	}
	if (ui_->MenuItem(EditorUi::Label(lang.Tr("貼り付け"), "paste"), keys_->Name(EditorKey::Paste), false, any)) {
		doc->text->Paste();
		AfterProgrammaticEdit(*doc);
		FocusText(*doc);
	}
	if (ui_->MenuItem(EditorUi::Label(lang.Tr("すべて選択"), "selectAll"), keys_->Name(EditorKey::SelectAll), false, any)) {
		doc->text->SelectAll();
		FocusText(*doc);
	}
	ui_->Separator();
	// (Alt + 左右の「選んだところを移す」は、テキストのキーだけ)
	if (ui_->MenuItem(EditorUi::Label(lang.Tr("行を上へ移す"), "moveLinesUp"), keys_->Name(EditorKey::MoveLinesUp), false, any)) {
		doc->text->MoveLines(-1);
		AfterProgrammaticEdit(*doc);
		FocusText(*doc);
	}
	if (ui_->MenuItem(EditorUi::Label(lang.Tr("行を下へ移す"), "moveLinesDown"), keys_->Name(EditorKey::MoveLinesDown), false, any)) {
		doc->text->MoveLines(1);
		AfterProgrammaticEdit(*doc);
		FocusText(*doc);
	}
	ui_->Separator();
	if (ui_->MenuItem(EditorUi::Label(lang.Tr("検索"), "find"), keys_->Name(EditorKey::Find), false, any)) { OpenFind(false); }
	if (ui_->MenuItem(EditorUi::Label(lang.Tr("置換"), "replace"), keys_->Name(EditorKey::Replace), false, any)) { OpenFind(true); }
	if (ui_->MenuItem(EditorUi::Label(lang.Tr("次を検索"), "findNext"), keys_->Name(EditorKey::FindNext), false, any && !findText_.empty())) { FindNext(*doc, false); }
	if (ui_->MenuItem(EditorUi::Label(lang.Tr("前を検索"), "findPrevious"), keys_->Name(EditorKey::FindPrevious), false, any && !findText_.empty())) { FindNext(*doc, true); }
	if (ui_->MenuItem(EditorUi::Label(lang.Tr("定義へ移る"), "definition"), keys_->Name(EditorKey::GoToDefinition), false, any)) { GoToDefinition(*doc); }
	ui_->Separator();
	if (ui_->MenuItem(EditorUi::Label(lang.Tr("選んだ範囲の命令を消して整える..."), "cleanCommands"), "", false, any && doc->text->HasSelection() && ChartFormatOf(Encoding::ToPath(doc->path)))) { BeginCommandClean(*doc); }
	if (ui_->MenuItem(EditorUi::Label(lang.Tr("変化の曲線を描く (#CURVE)..."), "drawCurve"), "", false, any && ChartFormatOf(Encoding::ToPath(doc->path)) == ChartFormat::Tmg)) { OpenCurveWindow(CurveAtCursor(*doc)); }
	if (ui_->MenuItem(EditorUi::Label(lang.Tr("#JPOSSCROLL を #JPOSSTART に書き直す..."), "convertJpos"), "", false, any && ChartFormatOf(Encoding::ToPath(doc->path)) == ChartFormat::Tmg)) { BeginJposConvert(*doc); }
	ui_->Separator();
	if (ui_->MenuItem(EditorUi::Label(lang.Tr("タブを閉じる"), "closeTab"), keys_->Name(EditorKey::CloseTab), false, any)) { RequestClose(*doc); }
	ui_->EndMenu();
}

void ChartEditor::DrawFindBar(Document& doc) {
	const Localization& lang = ctx_.lang;
	ui_->AlignText();
	ui_->Text(lang.Tr("検索"));
	ui_->SameLine();
	ui_->NextItemWidth(280);
	if (findFocus_) {
		ui_->FocusHere();
		findFocus_ = false;
	}
	// Enter で次 (Shift + Enter で前)。Esc で閉じる
	const bool entered = ui_->InputText("##find", &findText_, gui::InputEnter | gui::InputSelectAll);
	const bool escaped = ui_->IsItemFocused() && ui_->IsKeyPressed(gui::Key::Escape);
	if (entered) {
		FindNext(doc, ui_->Io().shift);
		findFocus_ = true; // (続けて Enter で次へ進めるように、欄に入力できるままにする)
	}
	ui_->SameLine();
	if (ui_->SmallButton(EditorUi::Label(lang.Tr("次へ"), "findNextButton"))) { FindNext(doc, false); }
	ui_->ItemTooltip(keys_->Name(EditorKey::FindNext));
	ui_->SameLine();
	if (ui_->SmallButton(EditorUi::Label(lang.Tr("前へ"), "findPreviousButton"))) { FindNext(doc, true); }
	ui_->ItemTooltip(keys_->Name(EditorKey::FindPrevious));
	ui_->SameLine();
	auto close = [&] {
		findOpen_ = false;
		FocusText(doc);
	};
	if (ui_->SmallButton(EditorUi::Label(lang.Tr("閉じる"), "findClose")) || escaped) { close(); }
	if (!replaceOpen_ || !findOpen_) { return; }
	// 置換 (英字の大文字・小文字は区別しない。検索と同じ)
	ui_->AlignText();
	ui_->Text(lang.Tr("置換"));
	ui_->SameLine();
	ui_->SetCursorX((std::max)(ui_->CursorX(), ui_->ItemRect().min.x - ui_->WindowPos().x + ui_->TextSize(lang.Tr("検索")).x + ui_->Style().itemSpacing.x));
	ui_->NextItemWidth(280);
	const bool replaceEntered = ui_->InputText("##replace", &replaceText_, gui::InputEnter);
	if (ui_->IsItemFocused() && ui_->IsKeyPressed(gui::Key::Escape)) { close(); }
	ui_->SameLine();
	if (ui_->SmallButton(EditorUi::Label(lang.Tr("置換"), "replaceNext")) || replaceEntered) { ReplaceNext(doc); }
	ui_->ItemTooltip(lang.Tr("選んでいる文が探す文なら置き換えて、次を探す"));
	ui_->SameLine();
	if (ui_->SmallButton(EditorUi::Label(lang.Tr("すべて置換"), "replaceAll"))) { ReplaceAll(doc); }
}

void ChartEditor::OpenFind(bool replace) {
	Document* doc = ActiveDocument();
	if (doc == nullptr) { return; }
	findOpen_ = true;
	findFocus_ = true;
	replaceOpen_ = replace;
	// (1 行の中を選んでいれば、それを探す)
	if (doc->text->HasSelection() && doc->text->GetSelectionStart().line == doc->text->GetSelectionEnd().line) { findText_ = doc->text->GetSelectedText(); }
	panelOpen_[(size_t)Panel::Text] = true;
	ui_->FocusWindow(EditorUi::PanelWindowName(ctx_.lang, Panel::Text));
}

void ChartEditor::ReplaceNext(Document& doc) {
	if (findText_.empty()) { return; }
	if (doc.text->HasSelection() && !doc.text->HasManyCursors() && Text::ToLower(doc.text->GetSelectedText()) == Text::ToLower(findText_)) {
		doc.text->ReplaceSelections(replaceText_);
		AfterProgrammaticEdit(doc);
	}
	FindNext(doc, false);
}

void ChartEditor::ReplaceAll(Document& doc) {
	if (findText_.empty()) { return; }
	// 探す文のあるところを全部選んで、1 回で置き換える
	const std::vector<std::string> lines = CurrentLines(doc);
	const std::string needle = Text::ToLower(findText_);
	const int tab = doc.text->GetTabSize();
	std::vector<std::pair<gui::TextPos, gui::TextPos>> found;
	for (int i = 0; i < (int)lines.size(); ++i) {
		const std::string line = Text::ToLower(lines[(size_t)i]);
		for (size_t at = line.find(needle); at != std::string::npos; at = line.find(needle, at + needle.size())) {
			found.emplace_back(gui::TextPos(i, EditorUi::ColumnOfIndex(lines[(size_t)i], at, tab)), gui::TextPos(i, EditorUi::ColumnOfIndex(lines[(size_t)i], at + needle.size(), tab)));
		}
	}
	if (found.empty()) {
		SetStatus(ctx_.lang.Format("「{0}」は見つかりません", findText_), true);
		return;
	}
	doc.text->SetSelections(found);
	doc.text->ReplaceSelections(replaceText_);
	AfterProgrammaticEdit(doc);
	SetStatus(ctx_.lang.Format("{0} か所を置き換えました", (int)found.size()));
}

void ChartEditor::GoToDefinition(Document& doc) {
	const Localization& lang = ctx_.lang;
	const gui::TextPos at = doc.text->GetCursorPosition();
	const std::string line = doc.text->GetLineText(at.line);
	// #INCLUDE の行: 取り込むファイルを開く (この行を書いたファイルのフォルダから)
	if (NoteEditing::CommandNameOf(line) == "#INCLUDE") {
		const std::vector<std::string> args = ChartSyntax::Arguments(line);
		if (args.empty() || args[0].empty()) { return; }
		std::string error;
		if (OpenDocument(Encoding::SiblingPath(doc.path, args[0]), true, error) == nullptr) { SetStatus(error, true); }
		return;
	}
	// カーソルのところの名前 (英数・'_'・'.')
	auto isName = [](char c) { return std::isalnum((unsigned char)c) != 0 || c == '_' || c == '.' || (unsigned char)c >= 0x80; };
	const size_t index = (std::min)(EditorUi::IndexOfColumn(line, at.column, doc.text->GetTabSize()), line.size());
	size_t first = index, last = index;
	while (first > 0 && isName(line[first - 1])) { --first; }
	while (last < line.size() && isName(line[last])) { ++last; }
	const std::string name = line.substr(first, last - first);
	if (name.empty()) {
		SetStatus(lang.Tr("変数・関数・曲線の名前の上か、#INCLUDE の行で使ってください"), true);
		return;
	}
	// 定義の行か: #VARIABLE(Define, 名前 in 型, …)・#FUNCTION(Define, 名前(…) -> 型, …)・#CURVE(Define, 名前, …)
	auto defines = [&name](const std::string& text) {
		const std::string_view command = NoteEditing::CommandNameOf(text);
		if (command != "#VARIABLE" && command != "#FUNCTION" && command != "#CURVE") { return false; }
		const std::vector<std::string> args = ChartSyntax::Arguments(text);
		if (args.size() < 2 || (args[0] != "Define" && args[0] != "1")) { return false; }
		const std::string& head = args[1];
		const size_t end = head.find_first_of(command == "#FUNCTION" ? "( \t" : " \t");
		return Text::Trim(head.substr(0, end)) == name;
	};
	// この文書 (カーソルより前の一番近いもの。無ければ後ろ)、無ければ #INCLUDE で取り込むファイル (入れ子も。16 段まで)
	const std::vector<std::string> lines = CurrentLines(doc);
	int found = -1;
	for (int i = 0; i < (int)lines.size(); ++i) {
		if (!defines(lines[(size_t)i])) { continue; }
		if (i <= at.line || found < 0) { found = i; }
		if (i > at.line) { break; }
	}
	// (移った先は、定義の名前を選ぶ)
	auto select = [&name](Document& target, int line, const std::string& text) {
		const size_t comma = text.find(',');
		const size_t at = comma == std::string::npos ? std::string::npos : text.find(name, comma);
		if (at == std::string::npos) { return; }
		const int tab = target.text->GetTabSize();
		const gui::TextPos start(line, EditorUi::ColumnOfIndex(text, at, tab)), end(line, EditorUi::ColumnOfIndex(text, at + name.size(), tab));
		target.text->SetSelection(start, end);
	};
	if (found >= 0) {
		JumpToLine(doc, found);
		select(doc, found, lines[(size_t)found]);
		return;
	}
	std::vector<std::pair<std::string, int>> queue; // (ファイル, 深さ)
	for (const std::string& text : lines) {
		if (NoteEditing::CommandNameOf(text) == "#INCLUDE" && !ChartSyntax::Arguments(text).empty()) { queue.emplace_back(Encoding::SiblingPath(doc.path, ChartSyntax::Arguments(text)[0]), 1); }
	}
	for (size_t q = 0; q < queue.size(); ++q) {
		const auto [path, depth] = queue[q];
		std::vector<std::string> fileLines;
		if (const Document* open = FindDocument(path)) { fileLines = CurrentLines(*open); }
		else if (const std::optional<std::string> bytes = FileIo::ReadFileBytes(Encoding::ToPath(path))) {
			fileLines = ChartLines::SplitText(StripCarriageReturns(Encoding::Decode(*bytes, Encoding::Detect(*bytes).encoding)));
		}
		for (int i = 0; i < (int)fileLines.size(); ++i) {
			if (defines(fileLines[(size_t)i])) {
				std::string error;
				if (Document* target = OpenDocument(path, true, error)) {
					JumpToLine(*target, i);
					select(*target, i, fileLines[(size_t)i]);
				}
				else { SetStatus(error, true); }
				return;
			}
			if (depth < 16 && NoteEditing::CommandNameOf(fileLines[(size_t)i]) == "#INCLUDE" && !ChartSyntax::Arguments(fileLines[(size_t)i]).empty()) {
				queue.emplace_back(Encoding::SiblingPath(path, ChartSyntax::Arguments(fileLines[(size_t)i])[0]), depth + 1);
			}
		}
	}
	SetStatus(lang.Format("「{0}」の定義 (#VARIABLE・#FUNCTION の Define) が見つかりません", name), true);
}

void ChartEditor::DrawKeySettings() {
	const Localization& lang = ctx_.lang;
	EditorKeymap& keys = *keys_;
	// キーを決めている: 次に押したキー (修飾キーと一緒に) にする。Esc でやめる
	if (keyCapture_ >= 0) {
		if (ui_->IsKeyPressed(gui::Key::Escape, false)) { keyCapture_ = -1; }
		for (int k = (int)gui::Key::None + 1; keyCapture_ >= 0 && k < (int)gui::Key::Count; ++k) {
			const auto key = (gui::Key)k;
			// (修飾キーだけ・Esc は除く)
			if ((key >= gui::Key::LeftCtrl && key <= gui::Key::RightSuper) || key == gui::Key::Escape || !ui_->IsKeyPressed(key, false)) { continue; }
			const gui::KeyChord chord = ui_->Io().Mods() | key;
			std::vector<gui::KeyChord> chords = keys.Chords((EditorKey)keyCapture_);
			if (keyCaptureIndex_ < chords.size()) { chords[keyCaptureIndex_] = chord; }
			else if (std::find(chords.begin(), chords.end(), chord) == chords.end()) { chords.push_back(chord); }
			keys.Set((EditorKey)keyCapture_, std::move(chords));
			keyCapture_ = -1;
			ui_->MarkDirty();
		}
	}
	ui_->TextWrapped(lang.Tr("割り当てを押してから、キーを押すと変わります (Esc でやめる)。右クリックで消す・＋で足す。* の付いた操作は、Shift を足して押すと選びながら (トランスフォームは細かく) 動きます。"));
	ui_->NextItemWidth(200);
	ui_->InputText("##keyFilter", &keyFilter_, 0, lang.Tr("探す"));
	ui_->SameLine();
	if (ui_->Button(EditorUi::Label(lang.Tr("すべて既定に戻す"), "keysResetAll"))) {
		for (int i = 0; i < (int)EditorKey::Count; ++i) { keys.Reset((EditorKey)i); }
		keyCapture_ = -1;
		ui_->MarkDirty();
	}
	const std::string filter = Text::ToLower(keyFilter_);
	if (!ui_->BeginChild("##keyList", Vec2(0, 0), gui::ChildBorder)) {
		ui_->EndChild();
		return;
	}
	// 組ごとの表 (名前・割り当て・既定に戻す)
	for (int g = 0; g < (int)EditorKeyGroup::Count; ++g) {
		bool header = false;
		auto beginTable = [&] {
			ui_->SeparatorText(lang.Tr(EditorKeymap::GroupName((EditorKeyGroup)g)));
			header = ui_->BeginTable("##keys", 3, gui::TableStripes);
			if (header) {
				ui_->TableColumn("##name", gui::ColumnStretch);
				ui_->TableColumn("##chords", gui::ColumnFixed);
				ui_->TableColumn("##reset", gui::ColumnFixed);
			}
		};
		ui_->PushID(g);
		bool started = false;
		for (int i = 0; i < (int)EditorKey::Count; ++i) {
			const auto key = (EditorKey)i;
			const EditorKeymap::Info& info = EditorKeymap::InfoOf(key);
			if ((int)info.group != g) { continue; }
			const std::string label = lang.Tr(info.label) + (info.shift ? " *" : "");
			if (!filter.empty() && Text::ToLower(label).find(filter) == std::string::npos && Text::ToLower(keys.Name(key)).find(filter) == std::string::npos) { continue; }
			if (!started) {
				started = true;
				beginTable();
			}
			if (!header) { continue; }
			ui_->PushID(i);
			ui_->TableNextRow();
			ui_->TableNextColumn();
			ui_->AlignText();
			ui_->Text(label);
			ui_->ItemTooltip(label); // (欄が狭くて切れたとき)
			ui_->TableNextColumn();
			const std::vector<gui::KeyChord>& chords = keys.Chords(key);
			for (size_t c = 0; c <= chords.size() && c < 3; ++c) {
				ui_->PushID((int)c);
				const bool capturing = keyCapture_ == i && keyCaptureIndex_ == c;
				std::string text = capturing ? lang.Tr("キーを押す...") : c < chords.size() ? EditorKeymap::ChordName(chords[c]) : "+";
				const std::vector<EditorKey> conflicts = c < chords.size() ? keys.Conflicts(key, chords[c]) : std::vector<EditorKey>();
				if (!conflicts.empty()) { ui_->PushTextColor(Rgba(255, 115, 89)); }
				if (ui_->SmallButton(text + "###chord")) {
					keyCapture_ = i;
					keyCaptureIndex_ = c;
				}
				if (!conflicts.empty()) {
					ui_->PopTextColor();
					if (ui_->IsItemHovered()) {
						std::string names;
						for (const EditorKey other : conflicts) { names += "\n" + lang.Tr(EditorKeymap::InfoOf(other).label); }
						ui_->SetTooltip(lang.Tr("同じキーを使っています:") + names);
					}
				}
				if (c < chords.size() && ui_->IsItemClicked(gui::MouseRight)) {
					std::vector<gui::KeyChord> rest = chords;
					rest.erase(rest.begin() + (std::ptrdiff_t)c);
					keys.Set(key, std::move(rest));
					keyCapture_ = -1;
					ui_->MarkDirty();
					ui_->PopID();
					break;
				}
				if (c < chords.size()) { ui_->SameLine(); }
				ui_->PopID();
			}
			ui_->TableNextColumn();
			if (!keys.IsDefault(key)) {
				if (ui_->SmallButton(EditorUi::Label(lang.Tr("既定に戻す"), "reset"))) {
					keys.Reset(key);
					keyCapture_ = -1;
					ui_->MarkDirty();
				}
				if (ui_->IsItemHovered(gui::HoverDelay)) {
					std::string names;
					for (const gui::KeyChord chord : EditorKeymap::Defaults(key)) { names += (names.empty() ? "" : "・") + EditorKeymap::ChordName(chord); }
					ui_->SetTooltip(names);
				}
			}
			ui_->PopID();
		}
		if (header) { ui_->EndTable(); }
		ui_->PopID();
	}
	ui_->EndChild();
}

bool ChartEditor::FindNext(Document& doc, bool backward) {
	if (findText_.empty()) { return false; }
	const std::vector<std::string> lines = CurrentLines(doc);
	if (lines.empty()) { return false; }
	constexpr int kTab = 4; // テキストのタブの幅 (Document の SetTabSize と同じ)
	// テキストの部品の列 (タブは次のタブの位置まで、UTF-8 の 1 文字は 1 列) と、行の中のバイトの位置の対応
	auto columnOf = [](const std::string& line, size_t byte) {
		int column = 0;
		for (size_t i = 0; i < byte && i < line.size(); ++i) {
			const auto c = (unsigned char)line[i];
			if (c == '\t') { column = column / kTab * kTab + kTab; }
			else if ((c & 0xC0) != 0x80) { ++column; }
		}
		return column;
	};
	auto byteOf = [](const std::string& line, int column) {
		int at = 0;
		size_t i = 0;
		for (; i < line.size() && at < column; ++i) {
			const auto c = (unsigned char)line[i];
			if (c == '\t') { at = at / kTab * kTab + kTab; }
			else if ((c & 0xC0) != 0x80) { ++at; }
		}
		while (i < line.size() && ((unsigned char)line[i] & 0xC0) == 0x80) { ++i; } // (文字の途中で止めない)
		return i;
	};
	// 英字の大文字・小文字は区別しない
	const std::string needle = Text::ToLower(findText_);
	const int count = (int)lines.size();
	const gui::TextPos cursor = doc.text->GetCursorPosition();
	const int startLine = std::clamp(cursor.line, 0, count - 1);
	const size_t startByte = byteOf(lines[(size_t)startLine], cursor.column);
	for (int step = 0; step <= count; ++step) {
		const int index = ((startLine + (backward ? -step : step)) % count + count) % count;
		const std::string line = Text::ToLower(lines[(size_t)index]);
		size_t found = std::string::npos;
		if (!backward) {
			// カーソルの行は、カーソルより後ろ (カーソルが前に見つけたところの頭なら、その次) から。1 周して戻ったら行の頭から
			const size_t from = step == 0 ? startByte + (line.compare(startByte, needle.size(), needle) == 0 ? 1 : 0) : 0;
			if (from <= line.size()) { found = line.find(needle, from); }
		}
		else if (step == 0) {
			if (startByte > 0) { found = line.rfind(needle, startByte - 1); }
		}
		else { found = line.rfind(needle); }
		if (found == std::string::npos) { continue; }
		const std::string& original = lines[(size_t)index];
		const gui::TextPos a(index, columnOf(original, found)), b(index, columnOf(original, found + needle.size()));
		doc.text->SetSelection(b, a); // (カーソルは、見つけたところの頭に)
		SetStatus(ctx_.lang.Format("{0} 行目で見つけました", index + 1));
		return true;
	}
	SetStatus(ctx_.lang.Format("「{0}」は見つかりません", findText_), true);
	return false;
}

// 動作確認用 (キーを押さずに確かめるため。REFACTORED.md の「譜面エディター」):
//   TMG_EDITOR_TEST_INSERT: 開いた後に 1 回だけ、その文 ("\n" の 2 文字は改行) を読み込んでいる譜面の
//     TMG_EDITOR_TEST_LINE 行目 (0 から。省くと最後の行の終わり) に入れて保存する
//   TMG_EDITOR_TEST_OPEN: 開いた後に 1 回だけ、そのファイルをテキストのタブに開く (エクスプローラーのダブルクリックと同じ)
//   TMG_EDITOR_TEST_SELECT: 開いた後に 1 回だけ、そのファイルを開いてタブを選ぶ (別の譜面を読み込んだときと同じ)
//   TMG_EDITOR_TEST_LOAD: 文と時刻の対応ができたら 1 回だけ、その譜面をゲームで読み込む (エクスプローラーの「この譜面を読み込む」と同じ)
//     TMG_EDITOR_TEST_LOAD_CLOSED=1 なら、エディターを閉じてから読み込み、読み終えたら開き直す (閉じて別の譜面を選び、F7 で開くのと同じ)
//   TMG_EDITOR_TEST_FIND: 開いた後に 1 回だけ、検索の欄を出して、その文を探す
//   TMG_EDITOR_TEST_UNDO: "1" なら、音符を 1 つ置いて (保存して読み直した後)、Ctrl+Z と同じように元に戻す。"2" なら、その後やり直す
//     ("tf1"・"tf2" なら、音符を置く代わりに TMG_EDITOR_TEST_TF を適用する)
//   文と時刻の対応ができたら 1 回だけ、次のどれか 1 つ (音符のエディター・トランスフォームの操作と同じ。保存して読み直す):
//   TMG_EDITOR_TEST_NOTE: "小節,分割数,位置,種類" (例 "3,16,2,1")。音符を置く (種類 0 で、その文字を消す)
//   TMG_EDITOR_TEST_ROLL: "小節,分割数,位置,小節,分割数,位置,種類" (例 "3,16,4,4,16,8,5")。2 つの位置の間を連打・風船にする
//   TMG_EDITOR_TEST_ERASE: "小節,分割数,位置"。右クリックと同じように消す (連打・風船は始まりと終わりを一緒に)
//   TMG_EDITOR_TEST_COMMAND: "小節,分割数,位置,種類[,値]" (種類 1: BPM・2: 拍子・3: スクロール。値が無ければ消す)。ノーツエディターの命令を置く・消す
//   TMG_EDITOR_TEST_TF: トランスフォームの操作を ';' で並べたもの (例 "pick=3:0;scroll=1:0.5;hit=40:-20;size=1.5")。RunTransformTest
//   TMG_EDITOR_TEST_CANVAS: "x,y,ボタン[c][s][a][*フレーム数];…"。トランスフォームの画面の上で、ゲームの座標へ 1 フレームに 1 つずつマウスを動かす
//     (ボタン 0: 無し・1: 左・2: 右・3: 中。c: Ctrl・s: Shift・a: Alt を押しながら。TMG_EDITOR_TEST_TF より後に始める)。
//     TMG_EDITOR_TEST_APPLY があれば、動かし終えた後に適用する
//   TMG_EDITOR_TEST_PREFS: 空でなければ、プリファレンスの窓を開いておく ("keys" なら「キー」のタブ)
//   TMG_EDITOR_TEST_REPLACE: "探す文|置き換える文|all か next"。開いた後に 1 回だけ置き換えて、保存する
//   TMG_EDITOR_TEST_TEMPOGUIDE: "chart" なら譜面の BPM を、数ならその BPM を、BPM 推定の目安にする
//   TMG_EDITOR_TEST_NOTESBRANCH: ノーツエディターで書き換える分岐 (0: 演奏中の分岐・1: 普通・2: 玄人・3: 達人)
//   TMG_EDITOR_TEST_CURVE: "名前,x,y,x,y,…"。曲線を描く窓を開いて、その曲線を譜面の文に書く (名前だけなら、開くだけ)
//   TMG_EDITOR_TEST_JPOS: "open" / "keep" / "snap"。#JPOSSCROLL を書き直す窓を開く / 時刻を保って・音符にそろえて書き直す
//   TMG_EDITOR_TEST_COURSE: コースの番号 (0〜4。"," で並べる)。120 フレームごとに、難易度を選び直す (メニューの「難易度」と同じ)。
//     後ろに "+timing"・"+copy" を付けると、その難易度を足す (「〜 を足す」の、空の譜面・写す)
//   TMG_EDITOR_TEST_SEEK: "行,列" (0 から)。テキストのカーソルをそこに置いて、タイムラインをその位置へ動かす (Shift+F5 と同じ)
//   TMG_EDITOR_TEST_BAR: その小節へ移る (エディターのウィンドウで小節送りのキーを押したときと同じく、PlayingScene に頼む)
//   TMG_EDITOR_TEST_NEW: "folder:名前" / "file:名前"。読み込んでいる譜面のフォルダに、新しいフォルダ・ファイルを作る (エクスプローラーと同じ)
//   TMG_EDITOR_TEST_EXPLORER: "操作|パス|パス;…" (パスは読み込んでいる譜面のフォルダから)。エクスプローラーの操作を順に行う:
//     copy|もの|先のフォルダ (コピーして貼り付け・Ctrl で落とす)・move|もの|先のフォルダ (切り取って貼り付け・ドラッグで落とす)・rename|もの|新しい名前
//   TMG_EDITOR_TEST_ALIGN: "小節,曲の時刻"。その小節の頭がその時刻に来るように OFFSET を書き換える (波形の右クリックと同じ)
//   TMG_EDITOR_TEST_PLAYTIME: "曲の時刻"。その時刻から再生する (波形のダブルクリックと同じ)
//   TMG_EDITOR_TEST_CLICKS: "曲の時刻[,種類];…;play"。ノーツエディターを順にクリックする (保存しない。前の書き換えを裏で読み終えてから次)。play は F5 と同じ
//   TMG_EDITOR_TEST_CLICK: "曲の時刻[,種類]"。ノーツエディターのその時刻を左クリックしたのと同じ (最後の小節より後ろなら、小節を足して置く)
//   TMG_EDITOR_TEST_TYPE: "行,列,文" (0 から)。テキストのカーソルをそこに置いて、文を 1 フレームに 1 文字ずつ入力する (キーボードと同じ道。
//     "\t"・"\n" などの 2 文字は Tab・Enter などのキーを押す: kTestKeys。TMG_EDITOR_TEST_MOUSE があれば、その後に入力する)
//   TMG_EDITOR_TEST_MOUSE: "x,y,ボタン[*フレーム数];…"。テキストの欄の左上からの位置 (px。% なら欄の大きさの割合) へ、
//     1 フレームに 1 つずつマウスを動かす (ボタンが 1 なら左ボタンを押している。1 の後ろに c・s・a で Ctrl・Shift・Alt も。本当のマウスの代わりに渡す)
//   TMG_EDITOR_TEST_FOCUS: "パネルの番号;操作;…" (パネルは ChartEditor::Panel の番号。7 がノーツエディター)。60 フレーム後にそのパネルを選び、
//     20 フレームごとに操作を 1 つする: キーの名前 (EditorKeymap::ParseChord。"8"・"Keypad0"・"Enter" など) はそのキーを押して離す、
//     "click=曲の時刻" はノーツエディターのその時刻を左クリックしたのと同じ (命令を選んでいれば命令を置く)、"text=文" は文を入力する、
//     "line=行" (0 から) は譜面のテキストのその行へ移る (定義へ移るなどと同じ JumpToLine)。
//     選んだ 10 フレーム後と、操作の 10 フレーム後に、入力を受けているウィンドウ・置くもの・命令の値をログに書く
//   TMG_EDITOR_TEST_PLAY: "行[,1]" (0 から)。テキストのカーソルをその行に置いて、F5 と同じように再生する
//     (2 つ目が 1 なら、先に文の終わりへ改行を足して、未保存の変更がある状態にする: 保存して読み直してから再生するはず)
// TMG_EDITOR_TEST_FOCUS: パネルを選んでから、キー・クリック・入力を順にして、入力を受けているウィンドウなどをログに書く
void ChartEditor::RunFocusTest() {
	TestFocus& t = testFocus_;
	if (t.panel < 0) { return; }
	if (t.reportDelay > 0 && --t.reportDelay == 0) {
		sys::Log(std::format("[TMG] focus test {}: window={} command={} note={} value={} input={}", t.report, ui_->FocusedWindow(),
			noteCommand_, noteType_, commandValue_[noteCommand_], ui_->Io().wantText ? 1 : 0));
	}
	if (t.delay > 0 && --t.delay > 0) { return; }
	t.delay = 20;
	if (!t.focused) {
		t.focused = true;
		panelOpen_[(size_t)t.panel] = true;
		ui_->FocusWindow(EditorUi::PanelWindowName(ctx_.lang, (Panel)t.panel));
		t.report = "start";
		t.reportDelay = 10;
		return;
	}
	if (t.at >= t.steps.size()) { return; }
	const std::string step = t.steps[t.at];
	if (step.starts_with("click=")) {
		std::string reason;
		if (!CanEditChart(reason, true)) {
			t.delay = 1; // (前の書き換えを裏で読み終えるのを待つ)
			return;
		}
		NotesClick(NumberParse::Leading<double>(std::string_view(step).substr(6)), false);
	}
	else if (step.starts_with("text=")) { ui_->Test({ .text = step.substr(5) }); }
	else if (step.starts_with("line=") && ChartDocument() != nullptr) { JumpToLine(*ChartDocument(), NumberParse::Leading<int>(std::string_view(step).substr(5))); }
	else if (const auto chord = EditorKeymap::ParseChord(step)) { ui_->Test({ .mods = *chord & gui::ModMask, .keys = { gui::KeyOf(*chord) } }); }
	else { sys::Log("[TMG] focus test: unknown step " + step); }
	++t.at;
	t.report = step;
	t.reportDelay = 10;
}

void ChartEditor::RunTests() {
	if (testStopFrames_ > 0 && --testStopFrames_ == 0) { PlayFromCursor(); }
	if (testCourseFrames_ > 0 && --testCourseFrames_ % 120 == 0) {
		const std::vector<std::string> courses = Text::Split(std::getenv("TMG_EDITOR_TEST_COURSE"), ',');
		const size_t index = courses.size() - 1 - (size_t)(testCourseFrames_ / 120);
		const int course = NumberParse::Leading<int>(courses[index]);
		if (courses[index].ends_with("+timing")) { AddCourse(course, CourseWriter::Content::Timing); }
		else if (courses[index].ends_with("+copy")) { AddCourse(course, CourseWriter::Content::Copy); }
		else { RequestCourse(course, true); }
		std::fprintf(stderr, "[TMG] course %s: %s\n", courses[index].c_str(), status_.c_str());
	}
	if (testSeekFrames_ > 0 && --testSeekFrames_ == 0) {
		// "行,列" (0 から): テキストのカーソルをそこに置いて、タイムラインをその位置へ
		const std::string spec = std::getenv("TMG_EDITOR_TEST_SEEK");
		const size_t comma = spec.find(',');
		if (comma != std::string::npos && ChartDocument() != nullptr) {
			ChartDocument()->text->SetCursorPosition(gui::TextPos(NumberParse::Leading<int>(spec.substr(0, comma)), NumberParse::Leading<int>(spec.substr(comma + 1))));
			SeekToTextCursor();
			std::fprintf(stderr, "[TMG] seek %s: %s\n", spec.c_str(), status_.c_str());
		}
	}
	if (!testsDone_) {
		testsDone_ = true;
		if (const char* tab = std::getenv("TMG_EDITOR_TEST_PREFS")) {
			prefsOpen_ = *tab != 0;
			prefsKeysTab_ = std::string_view(tab) == "keys";
		}
		if (const char* guide = std::getenv("TMG_EDITOR_TEST_TEMPOGUIDE")) {
			// "chart" なら譜面の BPM を目安に、数ならその BPM を目安に (BPM 推定)
			tempoGuideChart_ = std::string_view(guide) == "chart";
			if (!tempoGuideChart_) { tempoGuide_ = NumberParse::Leading<double>(guide); }
		}
		if (const char* branch = std::getenv("TMG_EDITOR_TEST_NOTESBRANCH")) { notesBranch_ = (BranchType)std::clamp(NumberParse::Leading<int>(branch), 0, 3); }
		if (const char* inspect = std::getenv("TMG_EDITOR_TEST_INSPECT"); inspect != nullptr && ChartDocument() != nullptr) {
			// "行,値" (0 から): インスペクターでその行の命令の値を書き換えたのと同じ
			const std::string spec = inspect;
			const size_t comma = spec.find(',');
			if (comma != std::string::npos) { InspectorSetValue(*ChartDocument(), NumberParse::Leading<int>(spec.substr(0, comma)), spec.substr(comma + 1)); }
		}
		if (std::getenv("TMG_EDITOR_TEST_SEEK") != nullptr) { testSeekFrames_ = 90; }
		if (std::getenv("TMG_EDITOR_TEST_COURSE") != nullptr) { testCourseFrames_ = 120 * (int)Text::Split(std::getenv("TMG_EDITOR_TEST_COURSE"), ',').size(); }
		if (const char* bar = std::getenv("TMG_EDITOR_TEST_BAR")) { barMoveRequest_ = (std::max)(0, NumberParse::Leading<int>(bar)); }
		if (const char* script = std::getenv("TMG_EDITOR_TEST_EXPLORER"); script != nullptr && !ctx_.session.chart.SourcePath.empty()) {
			const std::filesystem::path base = Encoding::ToPath(ctx_.session.chart.SourcePath).parent_path();
			auto full = [&base](const std::string& relative) { return Encoding::FromPath((base / Encoding::ToPath(relative)).lexically_normal()); };
			for (const std::string& step : Text::Split(script, ';')) {
				const std::vector<std::string> f = Text::Split(step, '|');
				if (f.size() != 3) { continue; }
				std::string error;
				if (f[0] == "copy") { TransferEntry(full(f[1]), full(f[2]), true); }
				else if (f[0] == "move") { TransferEntry(full(f[1]), full(f[2]), false); }
				else if (f[0] == "rename" && !RenameEntry(full(f[1]), f[2], error)) { SetStatus(error, true); }
			}
		}
		if (const char* entry = std::getenv("TMG_EDITOR_TEST_NEW"); entry != nullptr && !ctx_.session.chart.SourcePath.empty()) {
			// "folder:名前" / "file:名前": 読み込んでいる譜面のフォルダに作る (エクスプローラーの右クリックと同じ)
			const std::string spec = entry;
			const size_t colon = spec.find(':');
			newEntry_.folder = Encoding::FromPath(Encoding::ToPath(ctx_.session.chart.SourcePath).parent_path());
			newEntry_.isFolder = spec.substr(0, colon) == "folder";
			newEntry_.name = colon == std::string::npos ? std::string() : spec.substr(colon + 1);
			if (!CreateNewEntry()) { SetStatus(newEntry_.error, true); }
			newEntry_.folder.clear();
		}
		if (const char* typing = std::getenv("TMG_EDITOR_TEST_TYPE"); typing != nullptr && ChartDocument() != nullptr) {
			// "行,列,文" (0 から): カーソルをそこに置いて、文を 1 文字ずつ入力する
			const std::string spec = typing;
			const size_t a = spec.find(','), b = a == std::string::npos ? a : spec.find(',', a + 1);
			if (b != std::string::npos) {
				ChartDocument()->text->SetCursorPosition(gui::TextPos(NumberParse::Leading<int>(spec.substr(0, a)), NumberParse::Leading<int>(spec.substr(a + 1, b - a - 1))));
				testTyping_ = spec.substr(b + 1);
				// ("\t" などの 2 文字は、kTestKeys のキー)
				for (size_t pos = testTyping_.find('\\'); pos != std::string::npos && pos + 1 < testTyping_.size(); pos = testTyping_.find('\\', pos + 1)) {
					const auto special = std::find_if(std::begin(kTestKeys), std::end(kTestKeys), [escape = testTyping_[pos + 1]](const TestKey& key) { return key.escape == escape; });
					if (special != std::end(kTestKeys)) { testTyping_.replace(pos, 2, std::string(1, special->code)); }
				}
				ui_->TestClipboard(); // (動作確認では、OS のクリップボードを使わない)
				testTypingDelay_ = 30;
			}
		}
		if (const char* mouse = std::getenv("TMG_EDITOR_TEST_MOUSE")) {
			// "x,y,ボタン[*フレーム数];…": テキストの欄の左上からの位置 (px。% なら欄の大きさの割合) と押しているボタン (左 1・右 2・真ん中 3。
			// 後ろに c・s・a で Ctrl・Shift・Alt、w-3 でホイール)
			std::string_view rest = mouse;
			while (!rest.empty()) {
				const size_t end = rest.find(';');
				std::string step(rest.substr(0, end));
				rest = end == std::string_view::npos ? std::string_view() : rest.substr(end + 1);
				int repeat = 1;
				if (const size_t star = step.find('*'); star != std::string::npos) {
					repeat = (std::max)(1, NumberParse::Leading<int>(std::string_view(step).substr(star + 1)));
					step.resize(star);
				}
				TestMouseStep parsed;
				const size_t a = step.find(','), b = a == std::string::npos ? a : step.find(',', a + 1);
				if (b == std::string::npos) { continue; }
				const std::string x = step.substr(0, a), y = step.substr(a + 1, b - a - 1);
				parsed.x = (float)NumberParse::Leading<double>(x);
				parsed.y = (float)NumberParse::Leading<double>(y);
				parsed.xRate = !x.empty() && x.back() == '%';
				parsed.yRate = !y.empty() && y.back() == '%';
				parsed.button = NumberParse::Leading<int>(std::string_view(step).substr(b + 1));
				const std::string button = step.substr(b + 1);
				if (const size_t wheel = button.find('w'); wheel != std::string::npos) { parsed.wheel = (float)NumberParse::Leading<double>(std::string_view(button).substr(wheel + 1)); }
				parsed.modifiers = (button.find('c') != std::string::npos ? gui::Ctrl : 0) | (button.find('s') != std::string::npos ? gui::Shift : 0) | (button.find('a') != std::string::npos ? gui::Alt : 0);
				testMouse_.insert(testMouse_.end(), repeat, parsed);
			}
			testMouseDelay_ = 30;
		}
		if (const char* path = std::getenv("TMG_EDITOR_TEST_OPEN")) {
			std::string error;
			if (OpenDocument(path, false, error) == nullptr) { SetStatus(error, true); }
		}
		if (const char* path = std::getenv("TMG_EDITOR_TEST_SELECT")) {
			std::string error;
			if (OpenDocument(path, true, error) == nullptr) { SetStatus(error, true); }
		}
		if (const char* spec = std::getenv("TMG_EDITOR_TEST_CURVE"); spec != nullptr && ActiveDocument() != nullptr) {
			const std::vector<std::string> parts = Text::Split(spec, ',');
			std::vector<BezierCurve::Point> between;
			for (size_t i = 1; i + 1 < parts.size(); i += 2) { between.push_back({ NumberParse::Leading<double>(parts[i]), NumberParse::Leading<double>(parts[i + 1]) }); }
			OpenCurveWindow();
			if (!between.empty()) {
				curveWindow_.Set(parts[0], std::move(between));
				WriteCurve(*ActiveDocument());
			}
		}
		if (const char* mode = std::getenv("TMG_EDITOR_TEST_JPOS"); mode != nullptr && ActiveDocument() != nullptr) {
			BeginJposConvert(*ActiveDocument());
			jposConvert_.snap = std::string_view(mode) == "snap";
			if (std::string_view(mode) != "open") { StartJposConvert(); }
		}
		if (const char* spec = std::getenv("TMG_EDITOR_TEST_CLEAN"); spec != nullptr && ActiveDocument() != nullptr) {
			// "始めの行,終わりの行[,open][,shorten]": 行 (1 から) を選んで、命令を消して整える (open: 窓を開くだけ)
			const std::vector<std::string> parts = Text::Split(spec, ',');
			const auto has = [&](std::string_view word) { return std::ranges::find(parts, word) != parts.end(); };
			int first = 0, last = 0;
			if (parts.size() >= 2 && NumberParse::TryInt(parts[0], first) && NumberParse::TryInt(parts[1], last)) {
				ActiveDocument()->text->SetSelection(gui::TextPos(first - 1, 0), gui::TextPos(last, 0));
				clean_.options.shorten = has("shorten");
				BeginCommandClean(*ActiveDocument());
				if (!has("open")) { ApplyCommandClean(); }
			}
		}
		if (const char* text = std::getenv("TMG_EDITOR_TEST_FIND"); text != nullptr && ActiveDocument() != nullptr) {
			findOpen_ = true;
			findText_ = text;
			FindNext(*ActiveDocument(), false);
		}
		if (const char* spec = std::getenv("TMG_EDITOR_TEST_REPLACE"); spec != nullptr && ActiveDocument() != nullptr) {
			// "探す文|置き換える文|all か next": 置き換えて保存する
			const std::vector<std::string> parts = Text::Split(spec, '|');
			if (parts.size() >= 3) {
				OpenFind(true);
				findText_ = parts[0];
				replaceText_ = parts[1];
				if (parts[2] == "all") { ReplaceAll(*ActiveDocument()); }
				else {
					FindNext(*ActiveDocument(), false);
					ReplaceNext(*ActiveDocument());
				}
				Save(*ActiveDocument());
			}
		}
		if (const char* insert = std::getenv("TMG_EDITOR_TEST_INSERT"); insert != nullptr && ChartDocument() != nullptr) {
			Document& doc = *ChartDocument();
			std::string text = insert;
			for (size_t pos = text.find("\\n"); pos != std::string::npos; pos = text.find("\\n", pos + 1)) { text.replace(pos, 2, "\n"); }
			const char* line = std::getenv("TMG_EDITOR_TEST_LINE");
			int row = 0;
			gui::TextPos at(doc.text->GetTotalLines() - 1, 0);
			if (line != nullptr && NumberParse::TryInt(line, row)) { at = gui::TextPos(std::clamp(row, 0, doc.text->GetTotalLines() - 1), 0); }
			else { at.column = (std::numeric_limits<int>::max)(); }
			doc.text->ReplaceRange(at, at, text);
			AfterProgrammaticEdit(doc);
			Save(doc);
		}
		if (const char* focus = std::getenv("TMG_EDITOR_TEST_FOCUS")) {
			const std::vector<std::string> steps = Text::Split(focus, ';');
			if (!steps.empty()) {
				testFocus_.panel = std::clamp(NumberParse::Leading<int>(steps.front()), 0, (int)Panel::Count - 1);
				testFocus_.steps.assign(steps.begin() + 1, steps.end());
				testFocus_.delay = 60;
			}
		}
	}
	RunFocusTest();
	if (const char* clicks = std::getenv("TMG_EDITOR_TEST_CLICKS")) {
		// "曲の時刻[,種類];…;play": ノーツエディターを順にクリックする (保存しない。前の書き換えを裏で読み終えるのを待って、1 フレームに 1 つ)。
		// play は F5 と同じ (保存して読み直してから再生する)
		if (!testClicksParsed_) {
			testClicksParsed_ = true;
			for (const std::string& step : Text::Split(clicks, ';')) { testClicks_.push_back(Text::Trim(step)); }
		}
		std::string reason;
		if (testClickAt_ < testClicks_.size() && CanEditChart(reason, true)) {
			const std::string& step = testClicks_[testClickAt_++];
			if (step == "play") { PlayFromCursor(); }
			else {
				const std::vector<std::string> f = Text::Split(step, ',');
				if (f.size() >= 2 && !f[1].empty()) { noteType_ = f[1][0]; }
				double time = 0;
				if (!f.empty() && NumberParse::TryDouble(f[0], time)) { ClickNote(time); }
			}
		}
		return;
	}
	Document* chart = ChartDocument();
	if (chart == nullptr || !MapUsable(*chart)) { return; }
	if (const char* load = std::getenv("TMG_EDITOR_TEST_LOAD"); load != nullptr && !loadTestDone_) {
		loadTestDone_ = true;
		RequestLoad(load);
		if (std::getenv("TMG_EDITOR_TEST_LOAD_CLOSED") != nullptr) {
			reopenFor_ = load;
			closeAfterFrame_ = true;
		}
		return;
	}
	if (const char* undo = std::getenv("TMG_EDITOR_TEST_UNDO")) {
		// 置く → (読み直した後) 元に戻す → (読み直した後) やり直す
		const std::string_view mode(undo);
		const int last = mode.ends_with("2") ? 3 : 2;
		if (undoTestStage_ == 0) {
			// ("tf" なら、置く代わりに TMG_EDITOR_TEST_TF を適用する: 取り込むファイルもまとめて書き換えたものを、まとめて戻す)
			if (const char* script = std::getenv("TMG_EDITOR_TEST_TF"); mode.starts_with("tf") && script != nullptr) { RunTransformTest(script); }
			else if (const ChartSourceMap::Measure* measure = loaded_->map.MeasureOfBarline(1)) { PlaceNote(*measure, 8, 1, '2'); }
		}
		else if (undoTestStage_ == 1) { UndoRedo(*chart, false); }
		else if (undoTestStage_ == 2 && last == 3) { UndoRedo(*chart, true); }
		if (undoTestStage_ < last) { ++undoTestStage_; }
		return;
	}
	if (noteTestDone_) { return; }
	noteTestDone_ = true;
	// (ノーツエディターの書き換えは保存しないので、テストでは保存して読み直す)
	// (書き換えた譜面のファイルを保存する。取り込むファイルを書き換えたときは、そのファイルも)
	auto saveChart = [this] {
		for (const auto& doc : docs_) {
			if (doc->dirty && IsChartFile(doc->path)) { Save(*doc); }
		}
	};
	// 環境変数の値を ',' で分ける (無ければ空)
	auto fields = [](const char* name) {
		std::vector<std::string> out;
		const char* value = std::getenv(name);
		if (value == nullptr) { return out; }
		std::string_view rest(value);
		for (;;) {
			const size_t comma = rest.find(',');
			out.emplace_back(rest.substr(0, comma));
			if (comma == std::string_view::npos) { break; }
			rest.remove_prefix(comma + 1);
		}
		return out;
	};
	auto integer = [](const std::string& text) {
		int value = 0;
		NumberParse::TryInt(text, value);
		return value;
	};
	auto measureOf = [&](const std::string& text) {
		const ChartSourceMap::Measure* measure = loaded_->map.MeasureOfBarline(integer(text));
		if (measure == nullptr) { SetStatus("TMG_EDITOR_TEST: no such measure", true); }
		return measure;
	};
	if (const auto f = fields("TMG_EDITOR_TEST_NOTE"); f.size() == 4 && !f[3].empty()) {
		if (const ChartSourceMap::Measure* measure = measureOf(f[0])) { PlaceNote(*measure, integer(f[1]), integer(f[2]), f[3][0]); }
		saveChart();
		return;
	}
	if (const auto f = fields("TMG_EDITOR_TEST_ROLL"); f.size() == 7 && !f[6].empty()) {
		const ChartSourceMap::Measure* a = measureOf(f[0]);
		const ChartSourceMap::Measure* b = measureOf(f[3]);
		if (a != nullptr && b != nullptr) { PlaceRoll(*a, integer(f[1]), integer(f[2]), *b, integer(f[4]), integer(f[5]), f[6][0]); }
		saveChart();
		return;
	}
	if (const auto f = fields("TMG_EDITOR_TEST_COMMAND"); f.size() >= 4) {
		// 小節,分割数,位置,種類 (1: BPM・2: 拍子・3: スクロール)[,値] (値が無ければ消す)
		const ChartSourceMap::Measure* measure = measureOf(f[0]);
		if (measure == nullptr) { return; }
		division_ = (std::max)(1, integer(f[1]));
		noteCommand_ = std::clamp(integer(f[3]), 1, 3);
		const bool remove = f.size() < 5;
		if (!remove) { commandValue_[noteCommand_] = f[4]; }
		const double chartTime = measure->TimeAt((double)integer(f[2]) / division_);
		PlaceCommandAt(chartTime - ctx_.session.chart.BlankTime, remove);
		saveChart();
		return;
	}
	if (const auto f = fields("TMG_EDITOR_TEST_ALIGN"); f.size() == 2) {
		// "小節,曲の時刻": 波形の右クリックの「小節 N の頭をここに合わせる」と同じ
		double time = 0;
		if (NumberParse::TryDouble(f[1], time)) { AlignBarlineTo(integer(f[0]), time); }
		return;
	}
	if (const auto f = fields("TMG_EDITOR_TEST_PLAYTIME"); f.size() == 1) {
		// "曲の時刻": 波形のダブルクリック (ここから再生) と同じ
		double time = 0;
		if (NumberParse::TryDouble(f[0], time)) { PlayFromTime(time); }
		return;
	}
	if (const auto f = fields("TMG_EDITOR_TEST_CLICK"); f.size() >= 1) {
		// "曲の時刻[,種類]": ノーツエディターのその時刻を左クリックしたのと同じ (最後の小節より後ろなら、小節を足して置く)
		if (f.size() >= 2 && !f[1].empty()) { noteType_ = f[1][0]; }
		double time = 0;
		if (NumberParse::TryDouble(f[0], time)) { ClickNote(time); }
		saveChart();
		return;
	}
	if (const auto f = fields("TMG_EDITOR_TEST_ERASE"); f.size() == 3) {
		if (const ChartSourceMap::Measure* measure = measureOf(f[0])) { EraseAt(*measure, integer(f[1]), integer(f[2])); }
		saveChart();
		return;
	}
	if (const char* canvas = std::getenv("TMG_EDITOR_TEST_CANVAS")) {
		for (const std::string& step : Text::Split(canvas, ';')) {
			std::vector<std::string> f = Text::Split(step, ',');
			if (f.size() != 3) { continue; }
			int repeat = 1;
			if (const size_t star = f[2].find('*'); star != std::string::npos) {
				repeat = (std::max)(1, NumberParse::Leading<int>(std::string_view(f[2]).substr(star + 1)));
				f[2].resize(star);
			}
			TestCanvasStep parsed;
			parsed.x = NumberParse::Leading<double>(f[0]);
			parsed.y = NumberParse::Leading<double>(f[1]);
			parsed.button = NumberParse::Leading<int>(f[2]);
			parsed.ctrl = f[2].find('c') != std::string::npos;
			parsed.shift = f[2].find('s') != std::string::npos;
			parsed.alt = f[2].find('a') != std::string::npos;
			testCanvas_.insert(testCanvas_.end(), (size_t)repeat, parsed);
		}
		testCanvasDelay_ = 60;
	}
	if (const char* script = std::getenv("TMG_EDITOR_TEST_TF")) {
		RunTransformTest(script);
		return;
	}
	if (const auto f = fields("TMG_EDITOR_TEST_PLAY"); !f.empty()) {
		if (f.size() >= 2 && f[1] == "1") {
			const gui::TextPos end(chart->text->GetTotalLines() - 1, (std::numeric_limits<int>::max)());
			chart->text->ReplaceRange(end, end, "\n");
			AfterProgrammaticEdit(*chart);
		}
		chart->text->SetCursorPosition(gui::TextPos(integer(f[0]), 0));
		for (size_t i = 0; i < docs_.size(); ++i) {
			if (docs_[i].get() == chart) { activeDoc_ = (int)i; }
		}
		PlayFromCursor();
	}
}

// 動作確認用: トランスフォームの操作 (マウスの代わり)。"名前=値" を ';' で並べる (値の中の数は ':' で区切る):
//   pick=小節:何文字目 (1 つ目は選び直す。2 つ目からは足す) / repick=小節:何文字目 (選び直す) / range=始め:終わり (曲の時刻の範囲を選ぶ) / scroll=実部:虚部 (上が正) / hit=X:Y / delay=秒 / size= / angle= /
//   barline=太さ:長さ / barshow=0|1 / color=R:G:B / alpha= / appear=秒 / move=秒 / vanish=秒 / nospan=1 / dummy=0|1 / jpos=秒:X:Y / jposdefault=秒 / nojpos=1 /
//   lerptext=命令文 ('|' で行を分け、',' は ':' と書く) / ease=進み方:曲線 / pos=X:Y (この時刻の位置) / bypos=0|1 / lerpopen=0|1 / lerpend=0|1 / type.欄=書く文 (欄は size・angle・hitX・scrollX。'_' は「—」) / lerptemplate=番号 /
//   combine=0〜2 / lerp=size:始め:終わり (値は size か angle か hitX か hitY の番号 0〜3) / carry=0|1 / polar=分割数 / time=BPM:分割数 / bytime=0|1 / tool=番号 / pivot=番号 / screen=0|1 /
//   grad=進み方:曲線:始める秒数:掛ける秒数[:回る数] (これより後ろの値は、終わりのキーの値) / groupmove=X:Y (真ん中をつまんでまとめて動かす) / gradease=区間:進み方:曲線 (区間ごと。区間は 0 から。負ならやめる) / addkey=割合 / removekey=番号 (1 が始め) / key=番号 (1 が始め) / gradoff=1 /
//   scrub=曲の時刻 / band=種類:始めの時刻:終わりの時刻[:キー] (帯のドラッグ) / undo=回数 / confirm=1 / play=曲の時刻:止めるまでのフレーム / apply=0 (書かない)
// TMG_EDITOR_TEST_DUMP=ファイル: 書いた後の文 (書かなくても) と、書いても決めた値にならないところを、ファイルに書く
void ChartEditor::RunTransformTest(const std::string& script) {
	TransformState& t = transform_;
	bool apply = true, first = true;
	for (const std::string& item : Text::Split(script, ';')) {
		const size_t equal = item.find('=');
		if (equal == std::string::npos) { continue; }
		const std::string name = item.substr(0, equal);
		std::vector<double> values;
		for (const std::string& part : Text::Split(name == "lerptext" || name.starts_with("type.") ? "0" : item.substr(equal + 1), ':')) { values.push_back(NumberParse::Double(part)); }
		auto value = [&values](size_t i) { return i < values.size() ? values[i] : 0.0; };
		const TransformDraft start = t.draft;
		auto set = [&](double NoteTransform::* field, double v, NoteTransform::Group group = NoteTransform::Group::Count) {
			TransformField target = TransformField::Of(field);
			target.group = group;
			ApplyTransformField(target, v, t.settings.combine, start);
		};
		auto flag = [&](bool NoteTransform::* member, bool v) {
			for (TransformEntry* entry : PickedEntries()) { entry->desired.*member = v; }
			TouchTransform();
		};
		if (name == "pick" || name == "repick") {
			if (!PickTransformSlot((int)value(0), (int)value(1), name == "pick" && !first)) { SetStatus("TMG_EDITOR_TEST_TF: no such note", true); }
			first = false;
		}
		else if (name == "scroll") { set(&NoteTransform::scrollX, value(0)); set(&NoteTransform::scrollY, -value(1)); }
		else if (name == "hit") { set(&NoteTransform::hitX, value(0)); set(&NoteTransform::hitY, value(1)); }
		else if (name == "delay") { set(&NoteTransform::delaySec, value(0)); }
		else if (name == "size") { set(&NoteTransform::size, value(0)); }
		else if (name == "angle") { set(&NoteTransform::angle, value(0)); }
		else if (name == "barline") { set(&NoteTransform::barlineW, value(0)); set(&NoteTransform::barlineH, value(1)); }
		else if (name == "barshow") { flag(&NoteTransform::barlineShown, value(0) != 0); }
		else if (name == "dummy") { flag(&NoteTransform::dummy, value(0) != 0); }
		else if (name == "color") { set(&NoteTransform::colorR, value(0)); set(&NoteTransform::colorG, value(1)); set(&NoteTransform::colorB, value(2)); }
		else if (name == "alpha") { set(&NoteTransform::alpha, value(0)); }
		else if (name == "appear") { ApplyTransformField(SpanField(&VisibleSpan::appear), value(0), t.settings.combine, start, t.settings.spanByTime); }
		else if (name == "move") { ApplyTransformField(SpanField(&VisibleSpan::move), value(0), t.settings.combine, start, t.settings.spanByTime); }
		else if (name == "vanish") { ApplyTransformField(SpanField(&VisibleSpan::vanish), value(0), t.settings.combine, start, t.settings.spanByTime); }
		else if (name == "nospan") {
			SetSpan(&VisibleSpan::move, std::nullopt);
			SetSpan(&VisibleSpan::appear, std::nullopt);
			SetSpan(&VisibleSpan::vanish, std::nullopt);
		}
		else if (name == "jpos" || name == "jposdefault") {
			flag(&NoteTransform::jpos, true);
			flag(&NoteTransform::jposDefault, name == "jposdefault");
			set(&NoteTransform::jposSec, value(0), NoteTransform::Group::Jpos);
			set(&NoteTransform::jposX, value(1), NoteTransform::Group::Jpos);
			set(&NoteTransform::jposY, value(2), NoteTransform::Group::Jpos);
		}
		else if (name == "nojpos") { flag(&NoteTransform::jpos, false); }
		else if (name == "combine") { t.settings.combine = (TransformCombine)std::clamp((int)value(0), 0, (int)TransformCombine::Count - 1); }
		else if (name == "lerp") {
			constexpr double NoteTransform::* fields[] = { &NoteTransform::size, &NoteTransform::angle, &NoteTransform::hitX, &NoteTransform::hitY };
			LerpTransformField(TransformField::Of(fields[(size_t)std::clamp((int)value(0), 0, 3)]), value(1), value(2));
		}
		else if (name == "lerptext") {
			// (命令を少しずつ変える。'|' で行を分け、値の ':' は ',' にする)
			t.lerpText = item.substr(equal + 1);
			for (char& ch : t.lerpText) { ch = ch == '|' ? '\n' : ch == ':' ? ',' : ch; }
			ApplyLerpText();
			if (!t.lerpError.empty()) { std::fprintf(stderr, "[TMG] lerptext: %s\n", t.lerpError.c_str()); }
		}
		else if (name == "ease") { t.settings.lerpEase = EaseAt((int)value(0), (int)value(1)); }
		else if (name == "pos") {
			// (この時刻の位置。scrub の後のフレームで効くように、先に時刻を送っておく)
			ApplyTransformField(PositionField(false), value(0), t.settings.combine, start);
			ApplyTransformField(PositionField(true), value(1), t.settings.combine, start);
		}
		else if (name == "lerptemplate") {
			// (ひな形を入れて、そのまま変える: 今の値のままになるはず)
			InsertLerpTemplate((int)value(0));
			ApplyLerpText();
			std::fprintf(stderr, "[TMG] lerptext: %s %s\n", t.lerpText.c_str(), t.lerpError.c_str());
		}
		else if (name.starts_with("type.")) {
			// (欄に書く。'_' は「—」にする)
			std::string typed;
			for (char ch : item.substr(equal + 1)) { typed += ch == '_' ? std::string("\xE2\x80\x94") : std::string(1, ch); }
			TypeTestValue(name.substr(5), typed);
		}
		else if (name == "lerpend") { t.settings.lerpEnd = value(0) != 0; }
		else if (name == "lerpopen") { t.settings.lerpOpen = value(0) != 0; }
		else if (name == "bypos") { t.settings.scrollByPosition = value(0) != 0; }
		else if (name == "carry") { t.settings.carryAll = value(0) != 0; }
		else if (name == "polar") { t.settings.polar = value(0) > 0; t.settings.polarDiv = value(0) > 0 ? value(0) : 360; }
		else if (name == "time") { t.settings.timeByMeasure = value(1) > 0; t.settings.timeBpm = value(0); t.settings.timeDivision = (std::max)((int)value(1), 1); }
		else if (name == "bytime") { t.settings.spanByTime = value(0) != 0; }
		else if (name == "tool") { t.settings.tool = (TransformTool)std::clamp((int)value(0), 0, (int)TransformTool::Count - 1); }
		else if (name == "pivot") { t.settings.pivot = (TransformPivot)std::clamp((int)value(0), 0, (int)TransformPivot::Count - 1); }
		else if (name == "screen") { t.settings.gameScreen = value(0) != 0; }
		else if (name == "grad") {
			SetTransformGradation(true);
			if (GradationEdit* grad = ActiveGradation()) {
				grad->setting.ease = EaseAt((int)value(0), (int)value(1));
				grad->setting.offsetSec = value(2);
				grad->setting.motionSec = value(3);
				grad->setting.polarTurns = (int)value(4);
				t.editKey = (int)grad->keys.size() - 1;
				TouchTransform();
			}
		}
		else if (name == "gradease") {
			// ("区間,進み方,曲線": 区間ごとの進み方・曲線を決める。区間が負なら、区間ごとに決めるのをやめる)
			if (GradationEdit* grad = ActiveGradation()) {
				const size_t segments = grad->keys.size() - 1;
				const auto segment = (size_t)std::clamp((int)value(0), 0, (int)segments - 1);
				if (value(0) < 0 || grad->setting.each.empty()) { grad->setting.SetEach(value(0) >= 0, segments, 0); }
				if (value(0) >= 0) { grad->setting.SetEase(segment, EaseAt((int)value(1), (int)value(2))); }
				TouchTransform();
			}
		}
		else if (name == "groupmove") { MovePickedBy(value(0), value(1), TransformDraft(t.draft)); } // (選んだ音符の真ん中をつまんで動かしたのと同じ)
		else if (name == "propscroll") { propertiesScroll_.test = (float)value(0); } // (プロパティのスクロールの位置)
		else if (name == "gradoff") { SetTransformGradation(false); }
		else if (name == "addkey") { if (GradationEdit* grad = ActiveGradation()) { AddGradationKey(*grad, value(0)); } }
		else if (name == "removekey") { if (GradationEdit* grad = ActiveGradation()) { RemoveGradationKey(*grad, (int)value(0) - 1); } }
		else if (name == "key") { t.editKey = (std::max)((int)value(0) - 1, 0); }
		else if (name == "range") { SelectTimelineRange(value(0), value(1), false); } // (時間の範囲の音符を選ぶ)
		else if (name == "scrub") { ScrubTo(value(0)); }
		else if (name == "confirm") { t.confirmOpen = true; } // (書く行を確かめる窓を出す)
		else if (name == "play") {
			// (曲の時刻から再生し、値 2 のフレームの後に止める)
			PlayFromTime(value(0));
			testStopFrames_ = (int)value(1);
		}
		else if (name == "band") {
			// (時間軸の帯をつまんで、値 1 の時刻 (曲の時刻) から値 2 の時刻へ動かす。値 0: TransformDrag の番号 (Delay が 0)・値 3: キーの番号)
			t.dragStart = t.draft;
			t.drag = (TransformDrag)((int)TransformDrag::Delay + (int)value(0));
			t.dragX = value(1) + ctx_.session.chart.BlankTime;
			t.dragKey = (int)value(3);
			UpdateTransformBands(value(2) + ctx_.session.chart.BlankTime);
			t.drag = TransformDrag::None;
		}
		else if (name == "undo") {
			TrackTransformHistory(false);
			for (int i = 0; i < (int)value(0); ++i) { UndoTransform(false); }
		}
		else if (name == "apply") { apply = value(0) != 0; }
	}
	DumpTransformTest();
	if (apply && !t.picks.empty()) { ApplyTransform(); }
}

void ChartEditor::DumpTransformTest() {
	const char* path = std::getenv("TMG_EDITOR_TEST_DUMP");
	if (path == nullptr) { return; }
	std::string text;
	for (const std::string& line : TransformResult().lines) { text += line + "\n"; }
	for (const std::string& mismatch : transform_.mismatches) { text += "// mismatch: " + mismatch + "\n"; }
	FileIo::WriteFileAtomic(Encoding::ToPath(path), text, Encoding::ToPath(std::string(path) + ".tmp"));
}

void ChartEditor::DrawConfirmPopup() {
	if (confirm_ == Confirm::None) { return; }
	constexpr char kPopupId[] = "###confirm";
	if (!confirmOpened_) {
		ui_->OpenPopup(kPopupId);
		confirmOpened_ = true;
	}
	const Localization& lang = ctx_.lang;
	const std::string title = EditorUi::Label(lang.Tr("確認"), "confirm");
	if (!ui_->BeginModal(title)) {
		confirm_ = Confirm::None;
		return;
	}
	auto finish = [this] {
		confirm_ = Confirm::None;
		confirmDoc_ = nullptr;
		ui_->ClosePopup();
	};
	// (確認している間に文書が閉じられた)
	const bool docExists = std::any_of(docs_.begin(), docs_.end(), [this](const auto& doc) { return doc.get() == confirmDoc_; });
	if ((confirm_ != Confirm::CloseWindow && !docExists) || ui_->IsKeyPressed(gui::Key::Escape)) { finish(); } // (Esc は「キャンセル」と同じ)
	else if (confirm_ == Confirm::ReloadFromDisk) {
		ui_->Text(lang.Format("{0} に未保存の変更があります。変更を捨てて、ファイルから読み直しますか？", EditorUi::FileNameOf(confirmDoc_->path)));
		if (ui_->Button(EditorUi::Label(lang.Tr("読み直す"), "yes"))) {
			ReloadFromDisk(*confirmDoc_);
			finish();
		}
		ui_->SameLine();
		if (ui_->Button(EditorUi::Label(lang.Tr("キャンセル"), "no"))) { finish(); }
	}
	else if (confirm_ == Confirm::CloseDocument) {
		ui_->Text(lang.Format("{0} に未保存の変更があります。閉じますか？", EditorUi::FileNameOf(confirmDoc_->path)));
		if (ui_->Button(EditorUi::Label(lang.Tr("保存して閉じる"), "save"))) {
			if (Save(*confirmDoc_)) { CloseDocument(*confirmDoc_); }
			finish();
		}
		ui_->SameLine();
		if (ui_->Button(EditorUi::Label(lang.Tr("変更を捨てて閉じる"), "discard"))) {
			CloseDocument(*confirmDoc_);
			finish();
		}
		ui_->SameLine();
		if (ui_->Button(EditorUi::Label(lang.Tr("キャンセル"), "no"))) { finish(); }
	}
	else {
		ui_->Text(lang.Tr("未保存の変更があります。エディターを閉じますか？"));
		if (ui_->Button(EditorUi::Label(lang.Tr("保存して閉じる"), "save"))) {
			bool saved = true;
			for (auto& doc : docs_) {
				if (doc->dirty && !Save(*doc)) { saved = false; }
			}
			if (saved) { closeAfterFrame_ = true; }
			finish();
		}
		ui_->SameLine();
		if (ui_->Button(EditorUi::Label(lang.Tr("変更を捨てて閉じる"), "discard"))) {
			// 次に開くときはファイルから読む
			docs_.clear();
			++chartTextsVersion_;
			activeDoc_ = -1;
			closeAfterFrame_ = true;
			finish();
		}
		ui_->SameLine();
		if (ui_->Button(EditorUi::Label(lang.Tr("キャンセル"), "no"))) { finish(); }
	}
	ui_->EndPopup();
}

#else

void ChartEditor::DrawUi() {}
void ChartEditor::RunTests() {}
void ChartEditor::LoadLayout() {}
void ChartEditor::SaveLayout(bool) {}
void ChartEditor::ReadWindowPlacement() {}
void ChartEditor::TrackWindowPlacement() {}

#endif

} // namespace tmg
