// 譜面エディター: エクスプローラー (譜面のフォルダのファイル) とインスペクター (カーソルの近くの命令)
#include "EditorUi/ChartEditor.h"
#include "App/ChartSetup.h"
#include "App/GameContext.h"
#include "EditorUi/ChartEditorUi.h"
#include "Util/Text.h"
#include "Chart/ChartCommand.h"
#include "Chart/ChartSource.h"
#include "Chart/ChartSyntax.h"
#include "Chart/ChartTemplate.h"
#include "Chart/TjaToTmgConverter.h"
#include "Editor/CommandHelp.h"
#include "Editor/NoteLocator.h"
#include "Sdl/System.h"
#include "Util/FileIo.h"

#if TMG_EDITOR
#include "Editor/EditorKeys.h"
#include "EditorUi/ChartEditorDraw.h"
#include "Gui/TextEditor.h"
#include "Util/TextLines.h"
#include "Util/WorkerThread.h"
#include <cwctype>

namespace tmg {

namespace {

// エクスプローラーのファイルの種類 (拡張子。小文字。1: 譜面・2: 音・3: 画像・4: 文。ほかは 5: そのほか)
class FileKind {
public:
	const wchar_t* extension;
	int kind;
};
constexpr FileKind kFileKinds[] = {
	{ L".tja", 1 }, { L".tmg", 1 },
	{ L".ogg", 2 }, { L".wav", 2 }, { L".mp3", 2 }, { L".flac", 2 }, { L".opus", 2 },
	{ L".png", 3 }, { L".jpg", 3 }, { L".jpeg", 3 }, { L".bmp", 3 }, { L".webp", 3 },
	{ L".txt", 4 }, { L".lua", 4 }, { L".json", 4 }, { L".md", 4 }, { L".ini", 4 }, { L".csv", 4 }, { L".xml", 4 }, { L".yaml", 4 }, { L".yml", 4 }, { L".log", 4 }, { L".cfg", 4 },
};
constexpr int kTextKind = 4, kOtherKind = 5;
constexpr char kDragEntry[] = "entry"; // エクスプローラーの中で持って移すもの (中身はパス)
constexpr ColorA kKindColors[] = {
	Rgba(219, 204, 140), // フォルダ
	Rgba(156, 219, 255), // 譜面
	Rgba(199, 158, 255), // 音
	Rgba(140, 217, 153), // 画像
	Rgba(217, 217, 217), // 文
	Rgba(153, 153, 153), // そのほか
};

int KindOf(const std::filesystem::path& path) {
	std::wstring extension = path.extension().wstring();
	for (wchar_t& c : extension) { c = (wchar_t)std::towlower(c); }
	for (const FileKind& kind : kFileKinds) {
		if (extension == kind.extension) { return kind.kind; }
	}
	return kOtherKind;
}

// 命令の引数の名前と、選ぶもの (引数ごと)。名前は訳す文
class ArgumentSpec {
public:
	const char* label;
	std::vector<std::string> choices; // (空なら自由に書く)
};
// 命令の引数の並び (count: 引数の数。first: 1 つ目の引数 (種類)。customCurves: 文の #CURVE で作った曲線の名前。合うものが無ければ空)
std::vector<ArgumentSpec> ArgumentsOf(std::string_view name, size_t count, std::string_view first, bool tmg, const std::vector<std::string>& customCurves) {
	using A = ArgumentSpec;
	const std::vector<std::string> easeModes(std::begin(Easing::ModeNames), std::end(Easing::ModeNames));
	std::vector<std::string> easeCurves(std::begin(Easing::CurveNames), std::end(Easing::CurveNames));
	easeCurves.insert(easeCurves.end(), customCurves.begin(), customCurves.end());
	if (name == "#SCROLL" && tmg) {
		if (count == 2) { return { A{ TrKey("実部"), {} }, A{ TrKey("虚部 (上が正)"), {} } }; }
		if (count == 3) { return { A{ TrKey("半径"), {} }, A{ TrKey("分割数"), {} }, A{ TrKey("角度"), {} } }; }
	}
	if (name == "#JUDGEDELAY") {
		std::vector<A> args{ A{ TrKey("種類"), { "Init", "Sec", "Pos", "Sec_Pos" } } };
		if (first == "Sec" || first == "1") { args.push_back(A{ TrKey("秒"), {} }); }
		if (first == "Pos" || first == "2") { args.insert(args.end(), { A{ "X", {} }, A{ "Y", {} } }); }
		if (first == "Sec_Pos" || first == "3") { args.insert(args.end(), { A{ TrKey("秒"), {} }, A{ "X", {} }, A{ "Y", {} } }); }
		return args;
	}
	if (name == "#GRADATION") {
		if (first == "Set") {
			std::vector<A> args{ A{ TrKey("操作"), { "Set", "Start", "End" } }, A{ TrKey("進み方"), easeModes }, A{ TrKey("曲線"), easeCurves }, A{ TrKey("始める秒数"), {} }, A{ TrKey("掛ける秒数"), {} } };
			if (count > args.size()) { args.push_back(A{ TrKey("キーの時刻"), {} }); } // (書いてあるときだけ)
			return args;
		}
		return { A{ TrKey("操作"), { "Set", "Start", "End" } } };
	}
	if (name == "#TEMPOSTART" || name == "#JPOSSTART") {
		std::vector<A> args{ A{ TrKey("進み方"), easeModes }, A{ TrKey("曲線"), easeCurves } };
		if (name == "#TEMPOSTART") { args.push_back(A{ TrKey("BPM の並び"), {} }); }
		else { args.insert(args.end(), { A{ TrKey("X の並び"), {} }, A{ TrKey("Y の並び"), {} } }); }
		if (count > args.size()) { args.push_back(A{ TrKey("キーの時刻"), {} }); } // (書いてあるときだけ)
		return args;
	}
	if (name == "#CURVE") {
		std::vector<A> args{ A{ TrKey("操作"), { "Define", "Undef" } }, A{ TrKey("名前"), {} } };
		// (間の点: 曲げる点 2 つ [, 通る点, 曲げる点 2 つ]…)
		for (size_t i = args.size(); i < count; ++i) {
			const size_t value = i - 2;
			const bool anchor = value / 2 % 3 == 2;
			args.push_back(A{ value % 2 == 0 ? (anchor ? TrKey("通る点 X") : TrKey("曲げる点 X")) : (anchor ? TrKey("通る点 Y") : TrKey("曲げる点 Y")), {} });
		}
		return args;
	}
	if (name == "#NOTESPAWN") {
		if (first == "Init" || first == "0") { return { A{ TrKey("種類"), { "Init", "Spawn", "Vanish" } } }; }
		return { A{ TrKey("種類"), { "Init", "Spawn", "Vanish" } }, A{ TrKey("秒"), {} } };
	}
	if (name == "#SUDDEN") { return { A{ TrKey("出る (秒前)"), {} }, A{ TrKey("動き出す (秒前)"), {} } }; }
	if (name == "#JPOSSCROLL") {
		if (tmg) { return { A{ TrKey("秒"), {} }, A{ "X", {} }, A{ "Y", {} } }; }
		return { A{ TrKey("秒"), {} }, A{ TrKey("距離 (x+yi なら縦にも)"), {} }, A{ TrKey("向き (0 左・1 右)"), { "0", "1" } } };
	}
	if (name == "#BRANCHSTART") { return { A{ TrKey("条件"), { "p", "r", "s" } }, A{ TrKey("玄人"), {} }, A{ TrKey("達人"), {} } }; }
	if (name == "#LAYERSTART") { return { A{ TrKey("そろえる側"), { "Start", "End" } } }; }
	if (name == "#COLOR") { return { A{ "R", {} }, A{ "G", {} }, A{ "B", {} } }; }
	if (name == "#BARLINESIZE") { return { A{ TrKey("太さ"), {} }, A{ TrKey("長さ"), {} } }; }
	if (name == "#VARIABLE") {
		if (first == "Undef" || first == "0") { return { A{ TrKey("操作"), { "Define", "Write", "Undef" } }, A{ TrKey("名前"), {} } }; }
		return { A{ TrKey("操作"), { "Define", "Write", "Undef" } }, A{ TrKey("名前"), {} }, A{ TrKey("値"), {} } };
	}
	if (name == "#FUNCTION") { return { A{ TrKey("操作"), { "Define", "Undef" } }, A{ TrKey("定義"), {} }, A{ TrKey("式"), {} } }; }
	return {};
}

// 引数を取らない命令 (値の欄を出さない)
bool TakesNoArgument(std::string_view name) {
	const ChartCommand* command = ChartCommand::Find(name);
	return command != nullptr && command->noArgument;
}

// 引数の文を分ける (.tmg・TJA の #BRANCHSTART: 括弧の外の ','。TJA の #SUDDEN・#JPOSSCROLL: 空白)。separator に区切りを返す
std::vector<std::string> SplitArguments(const std::string& value, bool spaces, std::string& separator) {
	std::vector<std::string> args;
	if (spaces) {
		separator = " ";
		std::string current;
		for (char c : value) {
			if (c == ' ' || c == '\t') {
				if (!current.empty()) { args.push_back(current); }
				current.clear();
			}
			else { current += c; }
		}
		if (!current.empty()) { args.push_back(current); }
		return args;
	}
	separator = ", ";
	int depth = 0;
	bool quoted = false;
	std::string current;
	for (char c : value) {
		if (c == '"') { quoted = !quoted; }
		if (!quoted && c == '(') { ++depth; }
		if (!quoted && c == ')') { --depth; }
		if (!quoted && depth == 0 && c == ',') {
			args.push_back(Text::Trim(current));
			current.clear();
			continue;
		}
		current += c;
	}
	args.push_back(Text::Trim(current));
	return args;
}

// 命令の行を、名前・値 (TJA は名前の後ろ、TMG は括弧の中)・値の前と後ろに分ける。命令でなければ false
class CommandLine {
public:
	std::string name;   // #BPMCHANGE など
	std::string value;
	std::string before; // 値の前 (名前と空白か "(")
	std::string after;  // 値の後ろ (")" とコメント)

	bool Parse(const std::string& line) {
		const std::string_view found = NoteEditing::CommandNameOf(line);
		if (found.empty()) { return false; }
		name = found;
		const size_t q = (size_t)(found.data() - line.data()) + found.size();
		const size_t comment = (std::min)(line.find("//", q), line.size());
		size_t v = q;
		while (v < comment && (line[v] == ' ' || line[v] == '\t')) { ++v; }
		if (v < comment && line[v] == '(') {
			// TMG: 括弧の中 (最後の ')' まで)
			const size_t close = line.rfind(')', comment == line.size() ? std::string::npos : comment);
			const size_t end = close != std::string::npos && close > v ? close : comment;
			before = line.substr(0, v + 1);
			value = line.substr(v + 1, end - v - 1);
			after = line.substr(end);
			return true;
		}
		size_t end = comment;
		while (end > v && (line[end - 1] == ' ' || line[end - 1] == '\t')) { --end; }
		before = v > q ? line.substr(0, v) : line.substr(0, q) + " ";
		value = line.substr(v, end - v);
		after = line.substr(end);
		return true;
	}
};

} // namespace

// ------------------------------------------------------------
// エクスプローラー
// ------------------------------------------------------------

const std::vector<ChartEditor::FolderEntry>& ChartEditor::FolderEntries(const std::string& path) {
	if (auto it = folders_.find(path); it != folders_.end()) { return it->second; }
	std::vector<FolderEntry> entries;
	std::error_code error;
	for (auto it = std::filesystem::directory_iterator(Encoding::ToPath(path), std::filesystem::directory_options::skip_permission_denied, error);
		!error && it != std::filesystem::directory_iterator(); it.increment(error)) {
		FolderEntry entry;
		entry.folder = it->is_directory(error);
		entry.kind = entry.folder ? 0 : KindOf(it->path());
		if (entry.kind < 0) { continue; }
		entry.name = Encoding::FromPath(it->path().filename());
		entry.path = Encoding::FromPath(it->path());
		entries.push_back(std::move(entry));
	}
	std::sort(entries.begin(), entries.end(), [](const FolderEntry& a, const FolderEntry& b) {
		if (a.folder != b.folder) { return a.folder; }
		return a.name < b.name;
	});
	return folders_.emplace(path, std::move(entries)).first->second;
}

void ChartEditor::DrawFolder(const std::string& path, int depth) {
	const Document* active = ActiveDocument();
	// 開いているファイルのフォルダ (上のフォルダへ移ったときに、そこまでのフォルダを初めから開いておく)
	const std::string fileFolder = Encoding::FromPath(Encoding::ToPath(explorerFile_).parent_path());
	for (const FolderEntry& entry : FolderEntries(path)) {
		ui_->PushTextColor(kKindColors[(size_t)entry.kind]);
		if (entry.folder) {
			const size_t length = entry.path.size();
			const bool onPath = fileFolder.starts_with(entry.path) && (fileFolder.size() == length || fileFolder[length] == '/' || fileFolder[length] == '\\');
			if (onPath) { ui_->NextItemOpen(true, gui::When::First); }
			const int folderFlags = gui::TreeOpenByArrow | gui::TreeOpenByDouble |
				(explorerSelected_ == entry.path ? gui::TreeSelected : 0);
			const bool open = ui_->TreeNode(entry.name + "###" + entry.path, folderFlags);
			ui_->PopTextColor();
			ExplorerEntryItem(entry.path, path, true);
			if (open) {
				if (depth < 8) { DrawFolder(entry.path, depth + 1); }
				ui_->TreePop();
			}
			continue;
		}
		int flags = gui::TreeLeaf | gui::TreeNoPush;
		if ((active != nullptr && active->path == entry.path) || explorerSelected_ == entry.path) { flags |= gui::TreeSelected; }
		ui_->TreeNode(entry.name + "###" + entry.path, flags);
		ui_->PopTextColor();
		const bool rowHovered = ui_->IsItemHovered();
		ExplorerEntryItem(entry.path, path, false);
		if (ui_->IsItemHovered(gui::HoverDelay)) {
			const bool text = entry.kind == 1 || entry.kind == kTextKind;
			ui_->SetTooltip(entry.path + "\n" + ctx_.lang.Tr(text ? "ダブルクリックでテキストのタブに開く" : "ダブルクリックで、OS の既定のアプリで開く"));
		}
		// ダブルクリック: 譜面・文はテキストのタブに、ほかは OS の既定のアプリで開く
		if (rowHovered && ui_->IsMouseDoubleClicked(gui::MouseLeft)) {
			if (entry.kind == 1 || entry.kind == kTextKind) {
				std::string error;
				if (OpenDocument(entry.path, true, error) == nullptr) { SetStatus(error, true); }
			}
			else { sys::OpenWithDefaultApp(entry.path); }
		}
		// 右クリック: テキストのタブに開く・ゲームで読み込む (演奏画面で、この譜面に切り替える)・同じフォルダに新しく作る
		if (ui_->BeginContextItem("##menu:" + entry.path)) {
			if (entry.kind == 1 || entry.kind == kTextKind) {
				if (ui_->MenuItem(EditorUi::Label(ctx_.lang.Tr("テキストのタブに開く"), "openTab"))) {
					std::string error;
					if (OpenDocument(entry.path, true, error) == nullptr) { SetStatus(error, true); }
				}
			}
			if (ui_->MenuItem(EditorUi::Label(ctx_.lang.Tr("既定のアプリで開く"), "openDefault"))) { sys::OpenWithDefaultApp(entry.path); }
			if (entry.kind == 1) {
				if (ui_->MenuItem(EditorUi::Label(ctx_.lang.Tr("この譜面を読み込む"), "loadChart"))) {
					if (TransformHasChanges()) {
						SetStatus(ctx_.lang.Tr("トランスフォームで変えた値があります。適用するか元に戻してから、ほかの譜面を読み込んでください"), true);
					}
					else {
						RequestLoad(entry.path);
						SetStatus(ctx_.lang.Format("{0} を読み込みます", entry.name));
					}
				}
				ui_->Separator();
			}
			EntryMenuItems(entry.path, path, false);
			ui_->EndPopup();
		}
	}
}

void ChartEditor::DrawExplorerPanel() {
	if (!ui_->Begin(EditorUi::PanelWindowName(ctx_.lang, Panel::Explorer), &panelOpen_[(size_t)Panel::Explorer])) {
		ui_->End();
		return;
	}
	const Localization& lang = ctx_.lang;
	// 開いているファイル (選んでいるタブ。無ければ読み込んでいる譜面) と同じフォルダを出す。タブを選び直したら、そのファイルのフォルダに移る
	const Document* active = ActiveDocument();
	const std::string& file = active != nullptr ? active->path : ctx_.session.chart.SourcePath;
	if (file.empty()) {
		ui_->TextDisabled(lang.Tr("ファイルを開いていません"));
		ui_->End();
		return;
	}
	const std::string fileFolder = Encoding::FromPath(Encoding::ToPath(file).parent_path());
	if (file != explorerFile_) {
		explorerFile_ = file;
		explorerRoot_ = fileFolder;
	}
	// 上のフォルダへ・読み直す・(上へ移っているときだけ) 開いているファイルのフォルダへ戻る
	const std::filesystem::path rootPath = Encoding::ToPath(explorerRoot_);
	const bool hasParent = rootPath.has_parent_path() && rootPath.parent_path() != rootPath;
	ui_->BeginDisabled(!hasParent);
	if (ui_->SmallButton(EditorUi::Label(lang.Tr("上のフォルダへ"), "up"))) { explorerRoot_ = Encoding::FromPath(rootPath.parent_path()); }
	ui_->EndDisabled();
	ui_->SameLineIfFits(EditorDraw::ButtonWidth(*ui_, lang.Tr("最新の状態にする")), 6);
	if (ui_->SmallButton(EditorUi::Label(lang.Tr("最新の状態にする"), "refresh"))) { folders_.clear(); }
	if (explorerRoot_ != fileFolder && ui_->SmallButton(EditorUi::Label(lang.Tr("開いているファイルのフォルダへ"), "home"))) { explorerRoot_ = fileFolder; }
	ui_->Separator();
	const std::string root = explorerRoot_;
	const std::string rootName = Encoding::FromPath(Encoding::ToPath(root).filename());
	explorerRows_.clear();
	ui_->PushTextColor(kKindColors[0]);
	const bool open = ui_->TreeNode((rootName.empty() ? root : rootName) + "###root:" + root, gui::TreeOpen);
	ui_->PopTextColor();
	ui_->ItemTooltip(root + "\n" + lang.Tr("右クリックで、新しいフォルダ・ファイルを作る"));
	explorerRows_.push_back(ExplorerRow{ ui_->ItemRect().min.x, ui_->ItemRect().min.y, ui_->ItemRect().max.x, ui_->ItemRect().max.y, root });
	// (一番上のフォルダにも、ドラッグしたものを落とせる)
	if (ui_->BeginDropTarget()) {
		if (const std::string* dragged = ui_->AcceptDragPayload(kDragEntry)) {
			explorerAction_ = ExplorerAction{ ui_->Io().ctrl ? ExplorerAction::Kind::Copy : ExplorerAction::Kind::Move, *dragged, root };
		}
		ui_->EndDropTarget();
	}
	if (ui_->BeginContextItem("##rootMenu")) {
		NewEntryMenuItems(root);
		ui_->Separator();
		if (ui_->MenuItem(EditorUi::Label(lang.Tr("貼り付け"), "pasteRoot"), keys_->Name(EditorKey::Paste), false, !explorerClip_.path.empty())) { explorerAction_ = ExplorerAction{ ExplorerAction::Kind::Paste, {}, root }; }
		if (ui_->MenuItem(EditorUi::Label(lang.Tr("OS のエクスプローラーで開く"), "revealRoot"))) { sys::RevealInFileManager(root, false); }
		ui_->EndPopup();
	}
	if (open) {
		DrawFolder(root, 0);
		ui_->TreePop();
	}
	// 空いた所の右クリック: 一番上のフォルダに作る・貼り付ける・OS のエクスプローラーで開く・最新の状態にする
	if (ui_->BeginContextWindow("##explorerBlank", false)) {
		NewEntryMenuItems(root);
		ui_->Separator();
		if (ui_->MenuItem(EditorUi::Label(lang.Tr("貼り付け"), "pasteBlank"), keys_->Name(EditorKey::Paste), false, !explorerClip_.path.empty())) { explorerAction_ = ExplorerAction{ ExplorerAction::Kind::Paste, {}, root }; }
		if (ui_->MenuItem(EditorUi::Label(lang.Tr("OS のエクスプローラーで開く"), "revealBlank"))) { sys::RevealInFileManager(root, false); }
		if (ui_->MenuItem(EditorUi::Label(lang.Tr("最新の状態にする"), "refreshBlank"))) { folders_.clear(); }
		ui_->EndPopup();
	}
	// 空いた所を左クリック: 選ぶのをやめる
	if (ui_->IsWindowHovered() && !ui_->IsAnyItemHovered() && ui_->IsMouseClicked(gui::MouseLeft)) { explorerSelected_.clear(); }
	// OS から持ってきたファイル: 落とす先のフォルダの行を囲む。落としたら写す
	{
		const Vec2 windowMin = ui_->WindowPos();
		const Vec2 windowMax(windowMin.x + ui_->WindowSize().x, windowMin.y + ui_->WindowSize().y);
		ui::SetEditorDropZone(windowMin.x, windowMin.y, windowMax.x, windowMax.y);
		float x = 0, y = 0;
		if (ui::EditorDragPosition(x, y) && x >= windowMin.x && x < windowMax.x && y >= windowMin.y && y < windowMax.y) {
			const ExplorerRow* target = &explorerRows_.front();
			for (const ExplorerRow& row : explorerRows_) {
				if (y >= row.top && y < row.bottom) { target = &row; }
			}
			for (const ExplorerRow& row : explorerRows_) {
				if (row.folder == target->folder) { ui_->Draw().Frame(Vec2(row.left, row.top), Vec2(row.right, row.bottom), Rgba(90, 170, 255), 2, 2); }
			}
			ui_->SetTooltip(lang.Format("{0} へ写す", target->folder));
		}
	}
	AcceptExplorerDrops(root);
	ExplorerShortcuts(root);
	RunExplorerAction();
	DrawNewEntryPopup();
	DrawRenamePopup();
	DrawTrashPopup();
	ui_->End();
}

void ChartEditor::ExplorerEntryItem(const std::string& path, const std::string& parent, bool folder) {
	// 選ぶ (左・右クリック)
	if (ui_->IsItemClicked(gui::MouseLeft) || ui_->IsItemClicked(gui::MouseRight)) { explorerSelected_ = path; }
	explorerRows_.push_back(ExplorerRow{ ui_->ItemRect().min.x, ui_->ItemRect().min.y, ui_->ItemRect().max.x, ui_->ItemRect().max.y, folder ? path : parent });
	// 切り取ったものは薄く (名前の上に、背景の色を薄く重ねる)
	if (explorerClip_.cut && explorerClip_.path == path) {
		ui_->Draw().Fill(ui_->ItemRect().min, ui_->ItemRect().max, Rgba(37, 37, 38, 140));
	}
	// ドラッグで移す (Ctrl を押しながら落とすと写す)
	if (ui_->BeginDragSource()) {
		ui_->SetDragPayload(kDragEntry, path);
		ui_->Text(Encoding::FromPath(Encoding::ToPath(path).filename()));
		ui_->TextDisabled(ctx_.lang.Tr("フォルダに落とすと移す (Ctrl を押しながらなら写す)"));
		ui_->EndDragSource();
	}
	if (ui_->BeginDropTarget()) {
		if (const std::string* dragged = ui_->AcceptDragPayload(kDragEntry)) {
			explorerAction_ = ExplorerAction{ ui_->Io().ctrl ? ExplorerAction::Kind::Copy : ExplorerAction::Kind::Move, *dragged, folder ? path : parent };
		}
		ui_->EndDropTarget();
	}
	// 右クリック (フォルダ。ファイルは、譜面の項目を足して DrawFolder が出す)
	if (folder && ui_->BeginContextItem("##folderMenu:" + path)) {
		EntryMenuItems(path, parent, true);
		ui_->EndPopup();
	}
}

void ChartEditor::EntryMenuItems(const std::string& path, const std::string& parent, bool folder) {
	const Localization& lang = ctx_.lang;
	const std::string pasteFolder = folder ? path : parent;
	if (ui_->MenuItem(EditorUi::Label(lang.Tr("切り取り"), "cutEntry"), keys_->Name(EditorKey::Cut))) { explorerClip_ = ExplorerClip{ path, true }; }
	if (ui_->MenuItem(EditorUi::Label(lang.Tr("コピー"), "copyEntry"), keys_->Name(EditorKey::Copy))) { explorerClip_ = ExplorerClip{ path, false }; }
	if (ui_->MenuItem(EditorUi::Label(lang.Tr("貼り付け"), "pasteEntry"), keys_->Name(EditorKey::Paste), false, !explorerClip_.path.empty())) { explorerAction_ = ExplorerAction{ ExplorerAction::Kind::Paste, {}, pasteFolder }; }
	ui_->Separator();
	if (ui_->MenuItem(EditorUi::Label(lang.Tr("名前を変える..."), "renameEntry"), keys_->Name(EditorKey::ExplorerRename))) {
		rename_ = RenameState{ path, Encoding::FromPath(Encoding::ToPath(path).filename()), {}, true };
	}
	if (ui_->MenuItem(EditorUi::Label(lang.Tr("ごみ箱へ移す..."), "trashEntry"), keys_->Name(EditorKey::ExplorerTrash))) {
		trashRequest_ = path;
		trashOpenRequested_ = true;
	}
	ui_->Separator();
	if (ui_->MenuItem(EditorUi::Label(lang.Tr("OS のエクスプローラーで開く"), "revealEntry"))) { sys::RevealInFileManager(path, true); }
	ui_->Separator();
	NewEntryMenuItems(pasteFolder);
}

void ChartEditor::ExplorerShortcuts(const std::string& root) {
	// (エクスプローラーを選んでいて、欄に入力していないとき: 選んでいるものに)
	const gui::Io& io = ui_->Io();
	if (!ui_->IsWindowFocused() || io.wantText || ui_->IsAnyPopupOpen()) { return; }
	const std::string& selected = explorerSelected_;
	std::error_code error;
	const bool selectedFolder = !selected.empty() && std::filesystem::is_directory(Encoding::ToPath(selected), error);
	const std::string pasteFolder = selected.empty() ? root : selectedFolder ? selected : Encoding::FromPath(Encoding::ToPath(selected).parent_path());
	const EditorKeymap& keys = *keys_;
	if (keys.Pressed(*ui_, EditorKey::Cut) && !selected.empty()) { explorerClip_ = ExplorerClip{ selected, true }; }
	else if (keys.Pressed(*ui_, EditorKey::Copy) && !selected.empty()) { explorerClip_ = ExplorerClip{ selected, false }; }
	else if (keys.Pressed(*ui_, EditorKey::Paste) && !explorerClip_.path.empty()) { explorerAction_ = ExplorerAction{ ExplorerAction::Kind::Paste, {}, pasteFolder }; }
	else if (keys.Pressed(*ui_, EditorKey::ExplorerRename) && !selected.empty()) { rename_ = RenameState{ selected, Encoding::FromPath(Encoding::ToPath(selected).filename()), {}, true }; }
	else if (keys.Pressed(*ui_, EditorKey::ExplorerTrash) && !selected.empty()) {
		trashRequest_ = selected;
		trashOpenRequested_ = true;
	}
}

void ChartEditor::RunExplorerAction() {
	ExplorerAction action = std::move(explorerAction_);
	explorerAction_ = ExplorerAction();
	switch (action.kind) {
	case ExplorerAction::Kind::Paste:
		if (TransferEntry(explorerClip_.path, action.folder, !explorerClip_.cut) && explorerClip_.cut) { explorerClip_ = ExplorerClip(); }
		break;
	case ExplorerAction::Kind::Move: TransferEntry(action.path, action.folder, false); break;
	case ExplorerAction::Kind::Copy: TransferEntry(action.path, action.folder, true); break;
	case ExplorerAction::Kind::Trash: TrashEntry(action.path); break;
	case ExplorerAction::Kind::None: break;
	}
}

namespace {

// 比べるためのパス (絶対パスにして、. と .. を除く。選曲画面の譜面は相対パス、落とした譜面は絶対パスなので、そろえてから比べる)
std::filesystem::path ComparablePath(const std::filesystem::path& path) {
	std::error_code error;
	const std::filesystem::path full = std::filesystem::absolute(path, error);
	return (error ? path : full).lexically_normal();
}

// パスの 1 段の名前が同じか (Windows は大文字小文字を区別しない)
bool SameName(const std::filesystem::path& a, const std::filesystem::path& b) {
#ifdef _WIN32
	const std::wstring& x = a.native();
	const std::wstring& y = b.native();
	return x.size() == y.size() && std::equal(x.begin(), x.end(), y.begin(), [](wchar_t p, wchar_t q) { return std::towlower(p) == std::towlower(q); });
#else
	return a == b;
#endif
}

// path が folder そのものか、その中か
bool PathWithin(const std::filesystem::path& path, const std::filesystem::path& folder) {
	const std::filesystem::path a = ComparablePath(path), b = ComparablePath(folder);
	auto ai = a.begin();
	for (auto bi = b.begin(); bi != b.end(); ++bi, ++ai) {
		if (bi->empty()) { continue; } // (終わりの区切り)
		if (ai == a.end() || !SameName(*ai, *bi)) { return false; }
	}
	return true;
}

// フォルダ・ファイルの名前に使えるか (使えなければ error に理由)
bool CheckEntryName(const std::string& name, const Localization& lang, std::string& error) {
	if (name.empty() || name == "." || name == ".." || name.find_first_of("\\/:*?\"<>|") != std::string::npos) {
		error = lang.Tr("名前に使えない文字があります (\\ / : * ? \" < > | は使えません)");
		return false;
	}
	return true;
}

// folder の中の、name と同じ名前が無い名前 (あれば「名前 (2).拡張子」「名前 (3)」…)
std::filesystem::path FreeName(const std::filesystem::path& folder, const std::filesystem::path& name) {
	std::error_code error;
	std::filesystem::path target = folder / name;
	for (int n = 2; std::filesystem::exists(target, error) && n < 1000; ++n) {
		target = folder / (name.stem().native() + std::filesystem::path(" (" + std::to_string(n) + ")").native() + name.extension().native());
	}
	return target;
}

} // namespace

bool ChartEditor::EntryLocked(const std::string& path, std::string& reason) const {
	const Localization& lang = ctx_.lang;
	const std::filesystem::path target = Encoding::ToPath(path);
	if (!ctx_.session.chart.SourcePath.empty() && PathWithin(Encoding::ToPath(ctx_.session.chart.SourcePath), target)) {
		reason = lang.Tr("読み込んでいる譜面は、移す・名前を変える・ごみ箱へ移すことができません (別の譜面を読み込んでから)");
		return true;
	}
	for (const auto& doc : docs_) {
		if (doc->dirty && PathWithin(Encoding::ToPath(doc->path), target)) {
			reason = lang.Format("{0} に未保存の変更があります (保存するか、タブを閉じてから)", EditorUi::FileNameOf(doc->path));
			return true;
		}
	}
	return false;
}

void ChartEditor::RepointDocuments(const std::string& from, const std::string& to) {
	const std::filesystem::path source = ComparablePath(Encoding::ToPath(from)), destination = Encoding::ToPath(to);
	for (auto& doc : docs_) {
		const std::filesystem::path current = ComparablePath(Encoding::ToPath(doc->path));
		if (!PathWithin(current, source)) { continue; }
		const std::filesystem::path relative = current.lexically_relative(source);
		doc->path = Encoding::FromPath(relative == "." ? destination : destination / relative); // ("." はそのものを移した)
	}
}

bool ChartEditor::TransferEntry(const std::string& from, const std::string& folder, bool copy) {
	const Localization& lang = ctx_.lang;
	const std::filesystem::path source = Encoding::ToPath(from), destinationFolder = Encoding::ToPath(folder);
	std::error_code error;
	if (from.empty() || !std::filesystem::exists(source, error)) {
		SetStatus(lang.Tr("移す・写すものが見つかりません"), true);
		return false;
	}
	if (PathWithin(destinationFolder, source)) {
		if (!copy && source.lexically_normal().parent_path() == destinationFolder.lexically_normal()) { return false; } // (同じフォルダ: 何もしない)
		SetStatus(lang.Tr("フォルダを、そのフォルダの中へは移せません"), true);
		return false;
	}
	if (!copy && source.lexically_normal().parent_path() == destinationFolder.lexically_normal()) { return false; } // (同じフォルダ: 何もしない)
	std::string reason;
	if (!copy && EntryLocked(from, reason)) {
		SetStatus(reason, true);
		return false;
	}
	const std::filesystem::path target = FreeName(destinationFolder, source.filename());
	if (copy) {
		std::filesystem::copy(source, target, std::filesystem::copy_options::recursive, error);
	}
	else {
		std::filesystem::rename(source, target, error);
		if (error == std::errc::cross_device_link) {
			// (ドライブが違うと rename できない: 写してから消す。ほかの失敗 (中のファイルをほかのソフトが開いているなど) では写さない:
			//  写せても元を消し切れず、移しかけのフォルダが両方に残る)
			error.clear();
			std::filesystem::copy(source, target, std::filesystem::copy_options::recursive, error);
			if (!error) { std::filesystem::remove_all(source, error); }
			else {
				// (写せなかった: 写しかけを片づけて、元のままにする)
				std::error_code ignored;
				std::filesystem::remove_all(target, ignored);
			}
		}
		if (!error) { RepointDocuments(from, Encoding::FromPath(target)); }
	}
	folders_.clear();
	if (error) {
		const std::string name = Encoding::FromPath(source.filename());
		SetStatus(copy ? lang.Format("{0} を写せませんでした ({1})", name, error.message()) : lang.Format("{0} を移せませんでした ({1})", name, error.message()), true);
		return false;
	}
	explorerSelected_ = Encoding::FromPath(target);
	const std::string name = Encoding::FromPath(source.filename()), where = Encoding::FromPath(destinationFolder);
	SetStatus(copy ? lang.Format("{0} を {1} へ写しました", name, where) : lang.Format("{0} を {1} へ移しました", name, where));
	return true;
}

bool ChartEditor::RenameEntry(const std::string& path, const std::string& name, std::string& error) {
	const Localization& lang = ctx_.lang;
	const std::string trimmed = Text::Trim(name);
	if (!CheckEntryName(trimmed, lang, error)) { return false; }
	std::string reason;
	if (EntryLocked(path, reason)) {
		error = reason;
		return false;
	}
	const std::filesystem::path source = Encoding::ToPath(path);
	const std::filesystem::path target = source.parent_path() / Encoding::ToPath(trimmed);
	if (target == source) { return true; }
	std::error_code code;
	// (大文字・小文字だけを変えるときは、同じものがあることになる)
	if (std::filesystem::exists(target, code) && !std::filesystem::equivalent(source, target, code)) {
		error = lang.Format("{0} はもうあります", trimmed);
		return false;
	}
	std::filesystem::rename(source, target, code);
	folders_.clear();
	if (code) {
		error = lang.Format("名前を変えられませんでした ({0})", code.message());
		return false;
	}
	RepointDocuments(path, Encoding::FromPath(target));
	if (explorerSelected_ == path) { explorerSelected_ = Encoding::FromPath(target); }
	if (explorerClip_.path == path) { explorerClip_.path = Encoding::FromPath(target); }
	SetStatus(lang.Format("{0} を {1} にしました", Encoding::FromPath(source.filename()), trimmed));
	return true;
}

bool ChartEditor::TrashEntry(const std::string& path) {
	const Localization& lang = ctx_.lang;
	std::string reason;
	if (EntryLocked(path, reason)) {
		SetStatus(reason, true);
		return false;
	}
	std::string error;
	if (!sys::MoveToTrash(path, error)) {
		SetStatus(lang.Format("{0} をごみ箱へ移せませんでした ({1})", EditorUi::FileNameOf(path), error), true);
		return false;
	}
	folders_.clear();
	// (中のファイルを開いていたタブは閉じる。未保存の変更は無い: EntryLocked)
	const std::filesystem::path target = Encoding::ToPath(path);
	for (size_t i = docs_.size(); i-- > 0;) {
		if (PathWithin(Encoding::ToPath(docs_[i]->path), target)) { CloseDocument(*docs_[i]); }
	}
	if (explorerSelected_ == path) { explorerSelected_.clear(); }
	if (explorerClip_.path == path) { explorerClip_ = ExplorerClip(); }
	SetStatus(lang.Format("{0} をごみ箱へ移しました", EditorUi::FileNameOf(path)));
	return true;
}

// 名前を変える窓 (Enter・「変える」で変える。Esc・「やめる」でやめる)
void ChartEditor::DrawRenamePopup() {
	const Localization& lang = ctx_.lang;
	RenameState& r = rename_;
	if (r.openRequested) {
		ui_->OpenPopup("###renameEntry");
		r.openRequested = false;
	}
	if (!ui_->BeginModal(lang.Tr("名前を変える") + "###renameEntry")) { return; }
	ui_->TextDisabled(r.path);
	if (ui_->IsWindowAppearing()) { ui_->FocusHere(); }
	ui_->NextItemWidth(ui_->FontSize() * 20);
	const bool entered = ui_->InputText("##renameName", &r.name, gui::InputEnter | gui::InputSelectAll);
	if (!r.error.empty()) { ui_->TextColored(Rgba(255, 128, 102), r.error); }
	if (ui_->Button(EditorUi::Label(lang.Tr("名前を変える"), "doRename")) || entered) {
		r.error.clear();
		if (RenameEntry(r.path, r.name, r.error)) {
			r.path.clear();
			ui_->ClosePopup();
		}
	}
	ui_->SameLine();
	if (ui_->Button(EditorUi::Label(lang.Tr("やめる"), "cancelRename")) || ui_->IsKeyPressed(gui::Key::Escape)) {
		r.path.clear();
		ui_->ClosePopup();
	}
	ui_->EndPopup();
}

// ごみ箱へ移してよいかの確かめ
void ChartEditor::DrawTrashPopup() {
	const Localization& lang = ctx_.lang;
	if (trashOpenRequested_) {
		ui_->OpenPopup("###trashEntry");
		trashOpenRequested_ = false;
	}
	if (!ui_->BeginModal(lang.Tr("ごみ箱へ移す") + "###trashEntry")) { return; }
	ui_->Text(lang.Format("{0} をごみ箱へ移しますか？", EditorUi::FileNameOf(trashRequest_)));
	ui_->TextDisabled(trashRequest_);
	if (ui_->Button(EditorUi::Label(lang.Tr("ごみ箱へ移す"), "doTrash")) || ui_->IsKeyPressed(gui::Key::Enter)) {
		explorerAction_ = ExplorerAction{ ExplorerAction::Kind::Trash, trashRequest_, {} };
		trashRequest_.clear();
		ui_->ClosePopup();
	}
	ui_->SameLine();
	if (ui_->Button(EditorUi::Label(lang.Tr("やめる"), "cancelTrash")) || ui_->IsKeyPressed(gui::Key::Escape)) {
		trashRequest_.clear();
		ui_->ClosePopup();
	}
	ui_->EndPopup();
}

void ChartEditor::AcceptExplorerDrops(const std::string& root) {
	for (const ui::EditorDrop& drop : ui::TakeEditorDrops()) {
		// (落とした位置の行のフォルダ。行の外なら一番上のフォルダ)
		std::string folder = root;
		for (const ExplorerRow& row : explorerRows_) {
			if (drop.y >= row.top && drop.y < row.bottom) { folder = row.folder; }
		}
		TransferEntry(drop.path, folder, true);
	}
}

void ChartEditor::NewEntryMenuItems(const std::string& folder) {
	const Localization& lang = ctx_.lang;
	const bool makeFolder = ui_->MenuItem(EditorUi::Label(lang.Tr("新しいフォルダ..."), "newFolder"));
	const bool makeFile = ui_->MenuItem(EditorUi::Label(lang.Tr("新しいファイル..."), "newFile"));
	if (!makeFolder && !makeFile) { return; }
	newEntry_.folder = folder;
	newEntry_.isFolder = makeFolder;
	newEntry_.name = makeFolder ? lang.Tr("新しいフォルダ") : "new.tmg";
	newEntry_.error.clear();
	newEntry_.openRequested = true;
}

// 新しいフォルダ・ファイルの名前を入れる窓 (Enter・「作る」で作る。Esc・「やめる」でやめる)
void ChartEditor::DrawNewEntryPopup() {
	const Localization& lang = ctx_.lang;
	NewEntryState& n = newEntry_;
	if (n.openRequested) {
		ui_->OpenPopup("###newEntry");
		n.openRequested = false;
	}
	const std::string title = (n.isFolder ? lang.Tr("新しいフォルダ") : lang.Tr("新しいファイル")) + "###newEntry";
	if (!ui_->BeginModal(title)) { return; }
	ui_->TextDisabled(n.folder);
	if (ui_->IsWindowAppearing()) { ui_->FocusHere(); }
	ui_->NextItemWidth(ui_->FontSize() * 20);
	const bool entered = ui_->InputText("##newName", &n.name, gui::InputEnter | gui::InputSelectAll);
	if (!n.isFolder) { ui_->TextDisabled(lang.Tr("(.tmg・.tja なら、譜面のひな形を書いて作ります)")); }
	if (!n.error.empty()) { ui_->TextColored(Rgba(255, 128, 102), n.error); }
	if (ui_->Button(EditorUi::Label(lang.Tr("作る"), "create")) || entered) {
		if (CreateNewEntry()) {
			n.folder.clear();
			ui_->ClosePopup();
		}
	}
	ui_->SameLine();
	if (ui_->Button(EditorUi::Label(lang.Tr("やめる"), "cancelNew")) || ui_->IsKeyPressed(gui::Key::Escape)) {
		n.folder.clear();
		ui_->ClosePopup();
	}
	ui_->EndPopup();
}

bool ChartEditor::CreateNewEntry() {
	const Localization& lang = ctx_.lang;
	NewEntryState& n = newEntry_;
	const std::string name = Text::Trim(n.name);
	if (!CheckEntryName(name, lang, n.error)) { return false; }
	const std::filesystem::path target = Encoding::ToPath(n.folder) / Encoding::ToPath(name);
	std::error_code error;
	if (std::filesystem::exists(target, error)) {
		n.error = lang.Format("{0} はもうあります", name);
		return false;
	}
	if (n.isFolder) {
		if (!std::filesystem::create_directory(target, error)) {
			n.error = lang.Format("{0} を作れませんでした", name);
			return false;
		}
	}
	else {
		// 譜面なら、ひな形を書く (ヘッダーを全部。TITLE はファイルの名前。UTF-8・BOM なし)
		const auto format = ChartFormatOf(target);
		std::string text;
		if (format) { text = ChartTemplate::Text(*format, Encoding::FromPath(target.stem())); }
		std::filesystem::path temp = target;
		temp += ".tmgedit.tmp";
		if (!FileIo::WriteFileAtomic(target, text, temp)) {
			n.error = lang.Format("{0} を作れませんでした", name);
			return false;
		}
	}
	folders_.clear(); // (一覧を読み直す)
	SetStatus(lang.Format("{0} を作りました", Encoding::FromPath(target)));
	if (!n.isFolder && KindOf(target) == 1) {
		std::string openError;
		if (OpenDocument(Encoding::FromPath(target), true, openError) == nullptr) { SetStatus(openError, true); }
	}
	return true;
}

// ------------------------------------------------------------
// .tja を .tmg に変換する
// ------------------------------------------------------------

void ChartEditor::BeginConvert(const Document& doc) {
	const std::filesystem::path source = Encoding::ToPath(doc.path);
	std::filesystem::path name = source.filename();
	name.replace_extension(L".tmg");
	convert_.path = doc.path;
	convert_.name = Encoding::FromPath(FreeName(source.parent_path(), name).filename());
	convert_.error.clear();
	convert_.openRequested = true;
}

void ChartEditor::DrawConvertPopup() {
	const Localization& lang = ctx_.lang;
	ConvertState& c = convert_;
	if (c.openRequested) {
		ui_->OpenPopup("###convertToTmg");
		c.openRequested = false;
	}
	if (!ui_->BeginModal(lang.Tr(".tmg に変換") + "###convertToTmg")) { return; }
	ui_->Text(lang.Format("{0} を .tmg の書き方に直して、新しいファイルを作ります。元の .tja はそのまま残ります", EditorUi::FileNameOf(c.path)));
	if (ChartSetup::EnvironmentFor(ctx_.config, c.path) != GameEnvironment::None) {
		ui_->TextColored(Rgba(255, 217, 102), lang.Tr("※ 演奏環境の再現 (EnvironmentMode) は .tja だけに効きます。.tmg では、再現しないときの動きになります"));
	}
	if (ui_->IsWindowAppearing()) { ui_->FocusHere(); }
	ui_->NextItemWidth(ui_->FontSize() * 24);
	const bool entered = ui_->InputText("##convertName", &c.name, gui::InputEnter | gui::InputSelectAll);
	if (!c.error.empty()) { ui_->TextColored(Rgba(255, 128, 102), c.error); }
	if ((ui_->Button(EditorUi::Label(lang.Tr("変換する"), "doConvert")) || entered) && ConvertToTmg()) {
		c.path.clear();
		ui_->ClosePopup();
	}
	ui_->SameLine();
	if (ui_->Button(EditorUi::Label(lang.Tr("やめる"), "cancelConvert")) || ui_->IsKeyPressed(gui::Key::Escape)) {
		c.path.clear();
		ui_->ClosePopup();
	}
	ui_->EndPopup();
}

// ------------------------------------------------------------
// #JPOSSCROLL を #JPOSSTART〜#JPOSEND に書き直す
// ------------------------------------------------------------

void ChartEditor::BeginJposConvert(const Document& doc) {
	if (jposConvert_.worker.joinable()) { // (途中でやめたものが、まだ終わっていない)
		SetStatus(ctx_.lang.Tr("前の書き直しの後始末をしています。少し待ってください"), true);
		return;
	}
	jposConvert_.path = doc.path;
	jposConvert_.error = JposScrollConverter::Uses(CurrentLines(doc)) ? std::string() : ctx_.lang.Tr("このファイルに #JPOSSCROLL はありません");
	jposConvert_.result = JposScrollConverter::Result();
	jposConvert_.finished = false;
	jposConvert_.openRequested = true;
}

void ChartEditor::StartJposConvert() {
	JposConvert& c = jposConvert_;
	const auto doc = std::find_if(docs_.begin(), docs_.end(), [&c](const auto& item) { return item->path == c.path; });
	if (doc == docs_.end()) { return; }
	std::map<std::string, std::string> texts; // (ほかのタブに保存していない変更があれば、取り込むときはその文で読む)
	for (const auto& other : docs_) {
		if (other != *doc && other->dirty) { texts[ChartSource::PathKey(other->path)] = CurrentText(*other); }
	}
	c.version = (*doc)->editVersion;
	c.error.clear();
	c.done = false;
	c.worker = WorkerThread::Start([this, path = c.path, text = CurrentText(**doc), times = c.snap ? JposScrollConverter::Times::Snap : JposScrollConverter::Times::Keep, texts = std::move(texts),
		options = ChartSetup::ReadOptions(ctx_.config, ctx_.skin, ChartSetup::EnvironmentFor(ctx_.config, c.path))] {
		auto result = JposScrollConverter(options, ctx_.lang).Convert(path, text, times, texts);
		if (result) { jposConvert_.result = std::move(*result); }
		else { jposConvert_.error = result.Error().line > 0 ? ctx_.lang.Format("{0} 行目: {1}", result.Error().line, result.Error().Reason(ctx_.lang)) : result.Error().Reason(ctx_.lang); }
		jposConvert_.done.store(true, std::memory_order_release);
	}, [this](const std::string& reason) { // (メモリが足りないときなど)
		jposConvert_.error = reason;
		jposConvert_.done.store(true, std::memory_order_release);
	});
}

void ChartEditor::JoinJposConvert() {
	if (jposConvert_.worker.joinable()) { jposConvert_.worker.join(); }
}

void ChartEditor::FinishJposConvert() {
	const Localization& lang = ctx_.lang;
	JposConvert& c = jposConvert_;
	if (!c.worker.joinable() || !c.done.load(std::memory_order_acquire)) { return; }
	c.worker.join();
	if (c.path.empty() || !c.error.empty()) { return; } // (途中でやめた・読めなかった)
	const auto doc = std::find_if(docs_.begin(), docs_.end(), [&c](const auto& item) { return item->path == c.path; });
	if (doc == docs_.end() || (*doc)->editVersion != c.version) {
		c.error = lang.Tr("書き直している間に文が変わったので、やめました。もう一度押してください");
		return;
	}
	c.finished = true;
	if (c.result.converted > 0) { ReplaceDocumentLines(**doc, CurrentLines(**doc), ChartLines::SplitText(c.result.text)); }
	SetStatus(lang.Format("#JPOSSCROLL の行を {0} 行書き直しました", c.result.converted) + "  " + lang.Tr("保存すると、ゲームに反映") + KeyHint(EditorKey::Save, "{0}"));
}

void ChartEditor::DrawJposConvertPopup() {
	const Localization& lang = ctx_.lang;
	JposConvert& c = jposConvert_;
	FinishJposConvert();
	if (c.openRequested) {
		ui_->OpenPopup("###convertJpos");
		c.openRequested = false;
	}
	if (!ui_->BeginModal(lang.Tr("#JPOSSCROLL を書き直す") + "###convertJpos")) { return; }
	const auto close = [&] {
		c.path.clear();
		ui_->ClosePopup();
	};
	const bool running = c.worker.joinable();
	if (c.finished) {
		ui_->Text(lang.Format("#JPOSSCROLL の行を {0} 行書き直しました", c.result.converted));
		if (c.result.left.empty()) { close(); } // (全部書き直せたら、知らせはステータスバーだけ)
		else {
			ui_->TextColored(Rgba(255, 217, 102), lang.Format("{0} か所は、そのまま残しました:", c.result.left.size()));
			constexpr size_t kShown = 12;
			for (size_t i = 0; i < c.result.left.size() && i < kShown; ++i) {
				const JposScrollConverter::Left& left = c.result.left[i];
				ui_->Text(left.line >= 0 ? lang.Format("{0} 行目: {1}", left.line + 1, left.reason) : left.reason);
			}
			if (c.result.left.size() > kShown) { ui_->Text(lang.Format("ほか {0} か所", c.result.left.size() - kShown)); }
		}
		if (ui_->Button(EditorUi::Label(lang.Tr("閉じる"), "closeJpos")) || ui_->IsKeyPressed(gui::Key::Escape) || ui_->IsKeyPressed(gui::Key::Enter)) { close(); }
		ui_->EndPopup();
		return;
	}
	ui_->Text(lang.Format("{0} の #JPOSSCROLL を、全部の難易度で #JPOSSTART〜#JPOSEND に書き直します", EditorUi::FileNameOf(c.path)));
	ui_->Text(lang.Tr("書き直した後は、テキストの「元に戻す」で戻せます"));
	ui_->Separator();
	ui_->BeginDisabled(running);
	if (ui_->RadioButton(EditorUi::Label(lang.Tr("動き終わる時刻を保つ (音符の間で終わるものは、キーの時刻を書く)"), "jposKeep"), !c.snap)) { c.snap = false; }
	if (ui_->RadioButton(EditorUi::Label(lang.Tr("動き終わりを、近い方の音符にそろえる (書き方は短くなる)"), "jposSnap"), c.snap)) { c.snap = true; }
	ui_->EndDisabled();
	if (!c.error.empty()) { ui_->TextColored(Rgba(255, 128, 102), c.error); }
	if (running) { ui_->Text(lang.Tr("譜面を読んで、書き直しています…")); }
	ui_->BeginDisabled(running);
	if (ui_->Button(EditorUi::Label(lang.Tr("書き直す"), "doJpos"))) { StartJposConvert(); }
	ui_->EndDisabled();
	ui_->SameLine();
	if (ui_->Button(EditorUi::Label(lang.Tr("やめる"), "cancelJpos")) || ui_->IsKeyPressed(gui::Key::Escape)) { close(); }
	ui_->EndPopup();
}

// ------------------------------------------------------------
// 選んだ範囲の命令を消して整える
// ------------------------------------------------------------

void ChartEditor::BeginCommandClean(const Document& doc) {
	const std::optional<ChartFormat> format = ChartFormatOf(Encoding::ToPath(doc.path));
	if (!format || !doc.text->HasSelection()) { return; }
	CommandClean& c = clean_;
	c.path = doc.path;
	c.version = doc.editVersion;
	c.lines = CurrentLines(doc);
	c.expanded = ChartLines::Expand(doc.path, CurrentText(doc), ChartTexts(false));
	const gui::TextPos start = doc.text->GetSelectionStart(), end = doc.text->GetSelectionEnd();
	c.first = start.line;
	c.last = end.line > start.line && end.column == 0 ? end.line - 1 : end.line; // (次の行の頭までなら、その行は選んでいない)
	c.kinds = CommandRemover::Find(c.lines, *format, c.first, c.last);
	c.names = false;
	for (int i = c.first; i <= c.last && i < (int)c.lines.size(); ++i) {
		const std::string_view name = ChartSyntax::LineCommand(c.lines[(size_t)i]);
		c.names = c.names || name == "#VARIABLE" || name == "#FUNCTION" || name == "#CURVE";
	}
	c.openRequested = true;
	PreviewCommandClean();
}

void ChartEditor::PreviewCommandClean() {
	CommandClean& c = clean_;
	c.options.kinds.clear();
	for (const CommandRemover::Kind& kind : c.kinds) {
		const auto chosen = c.chosen.find(kind.key);
		if (chosen != c.chosen.end() ? chosen->second : kind.look) { c.options.kinds.insert(kind.key); }
	}
	c.result = CommandRemover::Remove(c.lines, *ChartFormatOf(Encoding::ToPath(c.path)), c.first, c.last, c.options, &c.expanded);
}

void ChartEditor::ApplyCommandClean() {
	const Localization& lang = ctx_.lang;
	CommandClean& c = clean_;
	c.openRequested = false;
	const auto doc = std::find_if(docs_.begin(), docs_.end(), [&c](const auto& item) { return item->path == c.path; });
	if (doc == docs_.end() || (*doc)->editVersion != c.version) {
		SetStatus(lang.Tr("窓を開いている間に文が変わったので、やめました"), true);
		return;
	}
	ReplaceDocumentLines(**doc, c.lines, c.result.lines);
	// 整えた範囲を選んでおく (続けて直せるように)
	if (c.result.last >= c.result.first) { (*doc)->text->SetSelection(gui::TextPos(c.result.first, 0), gui::TextPos(c.result.last, (std::numeric_limits<int>::max)())); }
	else { (*doc)->text->SetCursorPosition(gui::TextPos(c.result.first, 0)); }
	FocusText(**doc);
	SetStatus(lang.Format("命令を {0} 個消して、{1} か所をつなぎました", c.result.removed, c.result.joined));
}

void ChartEditor::DrawCommandCleanPopup() {
	const Localization& lang = ctx_.lang;
	CommandClean& c = clean_;
	if (c.openRequested) {
		ui_->OpenPopup("###cleanCommands");
		c.openRequested = false;
	}
	if (!ui_->BeginModal(lang.Tr("選んだ範囲の命令を消して整える") + "###cleanCommands")) { return; }
	const auto close = [&] {
		c.path.clear();
		c.lines.clear();
		c.expanded = ChartLines();
		c.result = CommandRemover::Result();
		ui_->ClosePopup();
	};
	bool changed = false;
	ui_->Text(lang.Format("{0} の {1}〜{2} 行目", EditorUi::FileNameOf(c.path), c.first + 1, c.last + 1));
	if (c.kinds.empty()) { ui_->TextDisabled(lang.Tr("選んだ範囲に、消せる命令はありません")); }
	// 種類の一覧 (見出しを押すと、その下の全部)
	const auto list = [&](bool look, const std::string& title, const char* id) {
		const auto mine = [look](const CommandRemover::Kind& kind) { return kind.look == look; };
		const auto chosen = [&](const CommandRemover::Kind& kind) { return mine(kind) && c.options.kinds.contains(kind.key); };
		const auto all = std::ranges::count_if(c.kinds, mine), on = std::ranges::count_if(c.kinds, chosen);
		if (all == 0) { return; }
		ui_->Separator();
		bool every = on == all;
		if (ui_->Checkbox(EditorUi::Label(title, id), &every, on > 0 && on < all)) {
			for (const CommandRemover::Kind& kind : c.kinds) {
				if (mine(kind)) { c.chosen[kind.key] = every; }
			}
			changed = true;
		}
		if (!ui_->BeginTable(std::string("##") + id, 3)) { return; }
		for (const CommandRemover::Kind& kind : c.kinds) {
			if (!mine(kind)) { continue; }
			ui_->TableNextColumn();
			bool remove = chosen(kind);
			const std::string label = kind.key.empty() ? lang.Tr("ゲームが知らない命令") : kind.label;
			if (ui_->Checkbox(EditorUi::Label(std::format("{} ({})", label, kind.count), ("kind" + kind.key).c_str()), &remove)) {
				c.chosen[kind.key] = remove;
				changed = true;
			}
		}
		ui_->EndTable();
	};
	list(true, lang.Tr("見た目・流れ方の命令"), "look");
	list(false, lang.Tr("音符の時刻や遊び方が変わる命令"), "timing");
	ui_->Separator();
	changed = ui_->Checkbox(EditorUi::Label(lang.Tr("範囲の後ろの動きを変えない (消した命令の最後の値を、後ろに書く)"), "keepAfter"), &c.options.keepAfter) || changed;
	if (c.names) { changed = ui_->Checkbox(EditorUi::Label(lang.Tr("使わなくなった #VARIABLE・#FUNCTION・#CURVE も消す"), "unusedNames"), &c.options.unusedNames) || changed; }
	changed = ui_->Checkbox(EditorUi::Label(lang.Tr("小節の文字をいちばん少なくする (1000100010001000, → 1111,)"), "shorten"), &c.options.shorten) || changed;
	if (changed) { PreviewCommandClean(); }
	ui_->Separator();
	const CommandRemover::Result& result = c.result;
	ui_->Text(lang.Format("命令を {0} 個消して、{1} か所をつなぎます", result.removed, result.joined));
	if (result.shortened > 0) { ui_->Text(lang.Format("{0} 小節の文字を減らします", result.shortened)); }
	if (result.restored > 0) { ui_->Text(lang.Format("範囲の後ろに、値を {0} 行書きます", result.restored)); }
	if (result.kept > 0) { ui_->TextColored(Rgba(255, 217, 102), lang.Format("始まりか終わりが範囲の外にあるので、{0} 個は残します", result.kept)); }
	if (result.lost > 0) { ui_->TextColored(Rgba(255, 217, 102), lang.Format("{0} 個の値は後ろに書けないので、範囲の後ろの動きが変わります (#IF・#LOOP・取り込むファイルの中で決まるもの)", result.lost)); }
	const bool same = result.lines == c.lines;
	ui_->BeginDisabled(same);
	if (ui_->Button(EditorUi::Label(lang.Tr("整える"), "doClean")) || (!same && ui_->IsKeyPressed(gui::Key::Enter))) {
		ApplyCommandClean();
		close();
		ui_->EndDisabled();
		ui_->EndPopup();
		return;
	}
	ui_->EndDisabled();
	ui_->SameLine();
	if (ui_->Button(EditorUi::Label(lang.Tr("やめる"), "cancelClean")) || ui_->IsKeyPressed(gui::Key::Escape)) { close(); }
	ui_->EndPopup();
}

bool ChartEditor::ConvertToTmg() {
	const Localization& lang = ctx_.lang;
	ConvertState& c = convert_;
	const std::string name = Text::Trim(c.name);
	if (!CheckEntryName(name, lang, c.error)) { return false; }
	const std::filesystem::path target = Encoding::ToPath(c.path).parent_path() / Encoding::ToPath(name);
	if (ChartFormatOf(target) != ChartFormat::Tmg) {
		c.error = lang.Tr("名前の終わりは .tmg にしてください");
		return false;
	}
	std::error_code code;
	if (std::filesystem::exists(target, code)) {
		c.error = lang.Format("{0} はもうあります", name);
		return false;
	}
	const auto doc = std::find_if(docs_.begin(), docs_.end(), [&c](const auto& item) { return item->path == c.path; });
	if (doc == docs_.end()) {
		c.error = lang.Format("{0} が閉じられています", EditorUi::FileNameOf(c.path));
		return false;
	}
	// (保存していない変更も、書いてあるとおりに変換する)
	const std::string text = CurrentText(**doc);
	TjaToTmgConverter converter;
	const std::optional<std::string> converted = converter.Convert(TextLines(text, TextLines::Tail::Ignore).All());
	if (!converted) {
		c.error = lang.Format("{0} 行目を読めないので、変換できません", converter.ErrorLine());
		return false;
	}
	std::filesystem::path temp = target;
	temp += ".tmgedit.tmp";
	const std::optional<std::string> bytes = FileBytes(**doc, *converted); // (元のファイルと同じ文字コード・改行で書く)
	if (!bytes || !FileIo::WriteFileAtomic(target, *bytes, temp)) {
		c.error = lang.Format("{0} を作れませんでした", name);
		return false;
	}
	folders_.clear(); // (エクスプローラーの一覧を読み直す)
	const std::string made = Encoding::FromPath(target);
	SetStatus(lang.Format("{0} を作りました", made));
	const bool loaded = IsLoadedChart(c.path);
	std::string error;
	if (OpenDocument(made, true, error) == nullptr) {
		SetStatus(error, true);
		return true;
	}
	// ゲームで開いている譜面なら、そのまま .tmg のほうに切り替える (トランスフォームで動かしている値があれば、そのまま)
	if (loaded && !TransformHasChanges()) { RequestLoad(made, LoadedCourse()); }
	return true;
}

// ------------------------------------------------------------
// インスペクター
// ------------------------------------------------------------

void ChartEditor::JumpToLine(Document& doc, int line) {
	doc.text->SetSelection(gui::TextPos(line, (std::numeric_limits<int>::max)()), gui::TextPos(line, 0)); // (行を選んで、カーソルは行の頭に)
	FocusText(doc);
}

void ChartEditor::FocusText(Document& doc) {
	for (size_t i = 0; i < docs_.size(); ++i) {
		if (docs_[i].get() == &doc) { selectDoc_ = (int)i; }
	}
	panelOpen_[(size_t)Panel::Text] = true; // (隠していれば出す)
	ui_->FocusWindow(EditorUi::PanelWindowName(ctx_.lang, Panel::Text));
	focusTextDoc_ = &doc; // (パネルの中の、テキストの欄まで移すのは、描くとき)
}

void ChartEditor::JumpTextToBarline(int barline) {
	Document* doc = ChartDocument();
	const ChartSourceMap::Measure* measure = loaded_->map.MeasureOfBarline(barline);
	if (doc == nullptr || measure == nullptr || !MapUsable(*doc)) {
		SetStatus(ctx_.lang.Tr("その小節の行が分かりません (譜面のテキストを保存して読み直すと分かります)"), true);
		return;
	}
	JumpToChartLine(loaded_->source, measure->firstLine);
	SetStatus(ctx_.lang.Format("小節 {0} の行 ({1} 行目) へ移りました", barline, ChartLineLabel(loaded_->source, measure->firstLine)));
}

int ChartEditor::LoadedCourse() {
	// (選んだコースが無ければ、最後に書かれたコースを読む: ChartLoader::SelectCourse)
	const int course = loadError_.active ? loadError_.course : ctx_.session.chart.SourceCourse;
	const Document* doc = CourseDocument();
	if (doc == nullptr || doc->courses.empty()) { return course; }
	const bool written = std::any_of(doc->courses.begin(), doc->courses.end(), [course](const ChartLint::Course& item) { return item.course == course; });
	return written ? course : doc->courses.back().course;
}

const ChartLint::Course* ChartEditor::CourseOfLine(const Document& doc, int line) {
	for (const ChartLint::Course& item : doc.courses) {
		if (item.startLine >= 0 && line <= item.endLine) { return &item; }
	}
	return nullptr;
}

bool ChartEditor::CanChangeCourse(const Document* doc) {
	const Localization& lang = ctx_.lang;
	const bool playing = ctx_.config.ChartCreateMode && ctx_.scene.Is(SceneId::Playing);
	if (doc == nullptr || (!playing && !loadError_.active)) {
		SetStatus(lang.Tr("難易度を選び直せるのは、譜面制作モードで譜面を開いているときだけです"), true);
		return false;
	}
	if (TransformHasChanges()) {
		SetStatus(lang.Tr("トランスフォームで変えた値があります。適用するか元に戻してから、難易度を選び直してください"), true);
		return false;
	}
	return true;
}

bool ChartEditor::RequestCourse(int course, bool moveText) {
	const Localization& lang = ctx_.lang;
	Document* doc = CourseDocument();
	if (!CanChangeCourse(doc)) { return false; }
	// 保存していない変更は、保存してから読み直す (F5 と同じ)
	if (ChartDirty() && !Save(*doc)) { return false; }
	(loadError_.active ? retryRequested_ : reloadRequested_) = true;
	courseRequest_ = course;
	mapStale_ = true;
	// トランスフォームで選んでいた音符は、前の難易度のもの
	TransformState& t = transform_;
	t.picks.clear();
	t.draft = TransformDraft();
	t.undo.clear();
	t.redo.clear();
	FinishTransformPicks();
	ClearScrub();
	SetStatus(lang.Format("難易度 {0} を読み込みます", EditorUi::CourseName(course)));
	if (!moveText) { return true; }
	// テキストのカーソルが、その難易度の外なら、#START へ (同じ難易度がいくつかあれば、読み込む一番後ろのもの)
	const ChartLint::Course* target = nullptr;
	for (const ChartLint::Course& item : doc->courses) {
		if (item.course == course && item.startLine >= 0) { target = &item; }
	}
	if (target != nullptr && CourseOfLine(*doc, doc->text->GetCursorPosition().line) != target) { doc->text->SetCursorPosition(gui::TextPos(target->startLine, 0)); }
	return true;
}

int ChartEditor::CourseToCopy(const Document& doc) {
	// (読み込んでいる難易度。取り込むファイルに書いてあって、この文に無ければ、この文の最後のもの)
	const int loaded = LoadedCourse();
	int found = -1;
	for (int i = 0; i < (int)doc.courses.size(); ++i) {
		const ChartLint::Course& item = doc.courses[(size_t)i];
		if (item.startLine >= 0 && (found < 0 || item.course == loaded || doc.courses[(size_t)found].course != loaded)) { found = i; }
	}
	return found;
}

void ChartEditor::AddCourse(int course, CourseWriter::Content content) {
	Document* doc = CourseDocument();
	if (!CanChangeCourse(doc) || std::ranges::find(doc->courses, course, &ChartLint::Course::course) != doc->courses.end()) { return; }
	const std::optional<ChartFormat> format = ChartFormatOf(Encoding::ToPath(doc->path));
	if (!format) { return; }
	const std::vector<std::string> lines = CurrentLines(*doc);
	const ChartLines expanded = ChartLines::Expand(doc->path, CurrentText(*doc), ChartTexts(false));
	const CourseWriter::Added added = CourseWriter::Add(lines, *format, doc->courses, CourseToCopy(*doc), course, content, &expanded);
	std::string text;
	for (const std::string& line : added.lines) { text += line + "\n"; }
	if (added.line < (int)lines.size()) {
		const gui::TextPos at(added.line, 0);
		doc->text->ReplaceRange(at, at, std::move(text));
	}
	else {
		const int last = (std::max)(0, (int)lines.size() - 1);
		const std::string& tail = doc->text->GetLineText(last);
		const gui::TextPos at(last, EditorUi::ColumnOfIndex(tail, tail.size(), doc->text->GetTabSize()));
		doc->text->ReplaceRange(at, at, "\n" + text);
	}
	AfterProgrammaticEdit(*doc);
	doc->text->SetCursorPosition(gui::TextPos(added.course.startLine, 0));
	// (書き方の確かめが終わるまでの、難易度の一覧: 足した行の分をずらす)
	for (ChartLint::Course& item : doc->courses) {
		if (item.startLine < added.line) { continue; }
		item.startLine += (int)added.lines.size();
		item.endLine += (int)added.lines.size();
	}
	doc->courses.insert(std::ranges::find_if(doc->courses, [&](const ChartLint::Course& item) { return item.startLine > added.line; }), added.course);
	if (RequestCourse(course, false)) { SetStatus(ctx_.lang.Format("難易度 {0} を {1} 行目に足して、読み込みます", EditorUi::CourseName(course), added.course.startLine + 1)); }
}

// 書いていない難易度 (メニューの中のメニュー): 作り方を選ぶと、文に足して読み込む
void ChartEditor::DrawAddCourseMenus(const Document& doc) {
	const Localization& lang = ctx_.lang;
	const bool current = doc.lintedVersion == doc.editVersion; // (書き換えた後の難易度を、調べ終えている)
	const int source = CourseToCopy(doc);
	const std::string from = source >= 0 ? EditorUi::CourseName(doc.courses[(size_t)source].course) : "";
	bool separated = false;
	for (int course = 0; course < SongData::kCourseCount; ++course) {
		if (std::ranges::any_of(doc.courses, [course](const ChartLint::Course& item) { return item.course == course; })) { continue; }
		if (!separated) { ui_->Separator(); }
		separated = true;
		if (!ui_->BeginMenu(EditorUi::Label(lang.Format("{0} を足す", EditorUi::CourseName(course)), ("addCourse" + std::to_string(course)).c_str()), current)) { continue; }
		const std::string empty = source >= 0 ? lang.Format("空の譜面 (小節・BPM・ゴーゴーなどは {0} と同じ)", from) : lang.Tr("空の譜面");
		if (ui_->MenuItem(EditorUi::Label(empty, "timing"))) { AddCourse(course, CourseWriter::Content::Timing); }
		if (source >= 0 && ui_->MenuItem(EditorUi::Label(lang.Format("{0} の譜面を写す", from), "copy"))) { AddCourse(course, CourseWriter::Content::Copy); }
		ui_->EndMenu();
	}
}

// 読み込んでいる難易度 (メニューバーに出す)。開くと、文に書いてある難易度から選び直すか、書いていない難易度を足せる
void ChartEditor::DrawCourseMenu() {
	const Localization& lang = ctx_.lang;
	const Document* doc = CourseDocument();
	const int loaded = LoadedCourse();
	std::string label = EditorUi::CourseName(loaded);
	if (doc != nullptr) {
		for (const ChartLint::Course& item : doc->courses) {
			if (item.course == loaded) { label = std::string(EditorUi::CourseName(loaded)) + " ★" + std::to_string(item.level); }
		}
	}
	if (!ui_->BeginMenu(lang.Format("難易度: {0}", label) + "###course", doc != nullptr)) { return; }
	if (doc->courses.empty()) { ui_->TextDisabled(lang.Tr("(難易度を調べています)")); }
	for (int course = 0; course < SongData::kCourseCount; ++course) {
		const ChartLint::Course* found = nullptr;
		for (const ChartLint::Course& item : doc->courses) {
			if (item.course == course) { found = &item; }
		}
		if (found == nullptr) { continue; }
		const std::string name = std::string(EditorUi::CourseName(course)) + " ★" + std::to_string(found->level) + (found->startLine >= 0 ? "  " + lang.Format("({0} 行目)", found->startLine + 1) : std::string());
		if (ui_->MenuItem(EditorUi::Label(name, ("course" + std::to_string(course)).c_str()), "", course == loaded) && course != loaded) { RequestCourse(course, true); }
	}
	DrawAddCourseMenus(*doc);
	ui_->EndMenu();
}

double ChartEditor::SlotTime(int barline, int slot) const {
	const ChartData& cd = ctx_.session.chart;
	const TransformPreview& preview = transform_.preview;
	const ChartSourceMap::Measure* measure = (preview.Active() ? *preview.shown : *loaded_).map.MeasureOfBarline(barline);
	if (measure == nullptr) { return cd.NowTime; }
	double time = measure->start;
	cd.ForEachNoteList([&](const auto& notes) {
		const NoteLocator locator = LiveLocator();
		auto at = [&](int index, double& out) {
			const int note = locator.NoteOf(notes, barline, index);
			if (note >= 0) { out = notes[(size_t)note].AbsTime; }
			return note >= 0;
		};
		int before = slot, after = slot + 1;
		double from = measure->start, to = measure->end;
		while (before > 0 && !at(before, from)) { --before; }
		if (before == 0) { from = measure->start; }
		if (before == slot) {
			time = from;
			return;
		}
		while (after < measure->slots && !at(after, to)) { ++after; }
		if (after >= measure->slots) { to = measure->end; }
		time = from + (to - from) * (slot - before) / (after - before);
	});
	return time;
}

void ChartEditor::SeekToTextCursor() {
	const Localization& lang = ctx_.lang;
	const ChartData& cd = ctx_.session.chart;
	// (選んでいるタブが、取り込むファイルなら、そのカーソル)
	const Document* doc = ActiveDocument() != nullptr && IsChartFile(ActiveDocument()->path) ? ActiveDocument() : ChartDocument();
	if (!CanScrub()) {
		SetStatus(lang.Tr("時刻を送れるのは、譜面制作モードで止めているときだけです"), true);
		return;
	}
	if (doc == nullptr || !loaded_->map.Valid() || mapStale_ || reloadRequested_ || !IsChartFile(doc->path)) {
		SetStatus(lang.Tr("カーソルの位置の時刻が分かりません (譜面のテキストを保存して読み直すと分かります)"), true);
		return;
	}
	const gui::TextPos cursor = doc->text->GetCursorPosition();
	int line = cursor.line;
	size_t column = EditorUi::IndexOfColumn(doc->text->GetLineText(line), cursor.column, doc->text->GetTabSize());
	if (doc->dirty) {
		// 保存していない変更がある: 読み込んだとき (保存した文) の行に直す (変えたところの中なら、変え始めた行)
		const std::vector<std::string> now = doc->text->GetTextLines();
		const std::vector<std::string> loadedLines = ChartLines::SplitText(doc->savedText);
		auto same = [&](size_t a, size_t b) {
			std::string_view loaded = loadedLines[b];
			if (loaded.ends_with('\r')) { loaded.remove_suffix(1); }
			return now[a] == loaded;
		};
		const size_t common = (std::min)(now.size(), loadedLines.size());
		size_t head = 0, tail = 0;
		while (head < common && same(head, head)) { ++head; }
		while (tail < common - head && same(now.size() - 1 - tail, loadedLines.size() - 1 - tail)) { ++tail; }
		if ((size_t)line >= now.size() - tail) { line += (int)loadedLines.size() - (int)now.size(); }
		else if ((size_t)line >= head) {
			line = (int)head;
			column = 0;
		}
	}
	int barline = 0, slot = 0;
	if (!loaded_->map.SlotAt(loaded_->source.lines, loaded_->source.IndexOf(doc->path, line), column, barline, slot)) {
		SetStatus(lang.Tr("カーソルの位置の時刻が分かりません (譜面のテキストを保存して読み直すと分かります)"), true);
		return;
	}
	const double time = SlotTime(barline, slot) - cd.BlankTime;
	ScrubTo(time);
	panelOpen_[(size_t)Panel::Timeline] = true; // (隠していれば出す)
	if (axisWidth_ > 0) { viewStart_ = time - axisWidth_ / pxPerSec_ * followAt_; }
	SetStatus(lang.Format("小節 {0} の {1} 文字目 ({2} 秒) へ移りました", barline, slot + 1, EditorUi::Seconds(time)));
}

void ChartEditor::ReplaceLine(Document& doc, int line, const std::string& text) {
	doc.text->ReplaceRange(gui::TextPos(line, 0), gui::TextPos(line, (std::numeric_limits<int>::max)()), text);
	AfterProgrammaticEdit(doc);
}

bool ChartEditor::InspectorField(const std::string& key, const std::string& original, std::string& value) {
	// (下書きがあれば、それを出す。元の値が変わっていたら捨てる)
	auto it = inspectorDrafts_.find(key);
	if (it != inspectorDrafts_.end() && it->second.original != original) {
		inspectorDrafts_.erase(it);
		it = inspectorDrafts_.end();
	}
	std::string text = it != inspectorDrafts_.end() ? it->second.text : original;
	const bool drafted = it != inspectorDrafts_.end();
	if (drafted) { ui_->PushTextColor(Rgba(255, 217, 89)); }
	ui_->InputText("##field", &text);
	if (drafted) { ui_->PopTextColor(); }
	const bool entered = ui_->IsItemDeactivatedAfterEdit() && (ui_->IsKeyPressed(gui::Key::Enter) || ui_->IsKeyPressed(gui::Key::KeypadEnter));
	ui_->ItemTooltip(drafted ? ctx_.lang.Tr("まだ書き換えていない下書きです (Enter で書き換え、Esc で元の値に戻す)") : ctx_.lang.Tr("Enter で書き換える (テキストの「元に戻す」で戻せます)"));
	// (Esc を押すと、欄が入ったときの文に戻る。元の値と同じなら下書きは消す)
	if (entered || text == original) {
		inspectorDrafts_.erase(key);
	}
	else {
		inspectorDrafts_[key] = InspectorDraft{ original, text };
	}
	if (entered) { value = text; }
	return entered;
}

bool ChartEditor::InspectorSetValue(Document& doc, int line, const std::string& value) {
	CommandLine command;
	if (line < 0 || line >= doc.text->GetTotalLines() || !command.Parse(doc.text->GetLineText(line))) { return false; }
	ReplaceLine(doc, line, command.before + value + command.after);
	SetStatus(ctx_.lang.Format("{0} 行目を書き換えました", line + 1) + KeyHint(EditorKey::Save, TrKey("{0} で保存")));
	return true;
}

void ChartEditor::DrawInspectorPanel() {
	if (!ui_->Begin(EditorUi::PanelWindowName(ctx_.lang, Panel::Inspector), &panelOpen_[(size_t)Panel::Inspector])) {
		ui_->End();
		return;
	}
	const Localization& lang = ctx_.lang;
	Document* doc = ActiveDocument();
	if (doc == nullptr) {
		ui_->TextDisabled(lang.Tr("ファイルを開いていません"));
		ui_->End();
		return;
	}
	const ChartData& cd = ctx_.session.chart;
	const bool isChart = IsChartFile(doc->path);
	if (ui_->RadioButton(EditorUi::Label(lang.Tr("テキストのカーソル"), "byCursor"), !inspectorFollowsTimeline_)) { inspectorFollowsTimeline_ = false; }
	ui_->SameLineIfFits(EditorDraw::CheckWidth(*ui_, lang.Tr("今の小節")), 6);
	if (ui_->RadioButton(EditorUi::Label(lang.Tr("今の小節"), "byBarline"), inspectorFollowsTimeline_)) { inspectorFollowsTimeline_ = true; }

	// 小節と秒を引く譜面: 未保存の変更があれば、その文を裏で読んだもの (ノーツエディターと同じ)。
	// 今の文をまだ読み終えていなくても、行の数が、読めた文と同じなら、その文の時刻を出しておく (1 文字打つたびに消えないように)
	const bool dirty = ChartDirty();
	const ChartSourceMap& map = NotesMap();
	const ChartLines& source = NotesSource();
	const std::pair<std::string, int> shape{ doc->path, doc->text->GetTotalLines() };
	if (MapUsable(*doc) || DraftCurrent()) { inspectorShape_ = shape; }
	const bool usable = isChart && (dirty ? map.Valid() && inspectorShape_ == shape : MapUsable(*doc));

	// 真ん中の行
	int center = doc->text->GetCursorPosition().line;
	if (inspectorFollowsTimeline_ && usable) {
		// (今の小節の行が、このファイルの行なら)
		if (const ChartSourceMap::Measure* m = map.MeasureOfBarline(cd.BarlineIndex); m != nullptr && source.FileIndex(doc->path) == source.files[(size_t)m->firstLine]) { center = source.FileLineOf(m->firstLine); }
	}
	if (isChart && dirty) { // (未保存の間はいつも 1 行出す: 読み直すたびに表が上下に動かないように)
		if (usable) { ui_->TextDisabled(lang.Tr("時刻は、保存していない今の文のものです")); }
		else { EditorDraw::Note(*ui_, lang.Tr("時刻は、今の文を読めると出ます"), Rgba(255, 178, 102)); }
	}
	else if (!usable) {
		EditorDraw::Note(*ui_, isChart ? lang.Tr("時刻は、保存して読み直した後に出ます") : lang.Tr("時刻は、読み込んでいる譜面のファイルだけに出ます"), Rgba(255, 178, 102));
	}

	constexpr int kAround = 80; // 真ん中から前後何行の命令を出すか
	const int first = (std::max)(0, center - kAround), last = (std::min)(doc->text->GetTotalLines() - 1, center + kAround);
	// (出す範囲の行だけを取る。大きな譜面で、毎フレーム全部の行を写すと重い)
	std::vector<std::string> window;
	for (int i = first; i <= last; ++i) { window.push_back(doc->text->GetLineText(i)); }
	auto lineAt = [&](int i) -> const std::string& { return window[(size_t)(i - first)]; };
	const auto textAt = [doc](int i) -> const std::string& { return doc->text->GetLineText(i); };
	std::vector<std::string> curveNames; // (文の #CURVE で作った曲線)
	for (const CompletionItem& item : DefinedNamesOf(*doc)) {
		if (item.curve) { curveNames.push_back(item.label); }
	}
	const bool centerChanged = center != inspectorCenter_;
	inspectorCenter_ = center;
	int nearest = -1; // 真ん中の行の近くの命令の行
	for (int i = first; i <= last; ++i) {
		CommandLine command;
		if (!command.Parse(lineAt(i))) { continue; }
		if (i <= center || nearest < 0) { nearest = i; }
	}

	const int flags = gui::TableLinesV | gui::TableLinesH | gui::TableScroll | gui::TableResize;
	// 同じ小節の命令をまとめて、左に小節を 1 回だけ出す。1 つの命令は右に 3 段で出す:
	//   小節 N   命令文 (命令の行そのもの)
	//            L 行目  S 秒 (クリックでテキストのその行へ)
	//            値 (書き換える欄。引数を取らない命令は出さない)
	if (ui_->BeginTable("##commandsByMeasure", 2, flags)) {
		ui_->TableColumn(lang.Tr("小節"), gui::ColumnFixed, ui_->TextSize(lang.Format("小節 {0}", 99999)).x);
		ui_->TableColumn(lang.Tr("命令"), gui::ColumnStretch);
		ui_->TableHeaders();
		constexpr ColorA commandColor = Rgba(197, 134, 192);
		int groupBarline = std::numeric_limits<int>::min(); // (今のまとまりの小節。分からなければ -1)
		int groups = 0;
		for (int i = first; i <= last; ++i) {
			CommandLine command;
			if (!command.Parse(lineAt(i))) { continue; }
			int barline = 0;
			double time = 0;
			const bool known = usable && map.PositionOfLine(source.lines, source.IndexOf(doc->path, i), barline, time);
			const int key = known ? barline : -1;
			const bool groupStart = key != groupBarline;
			if (groupStart) {
				groupBarline = key;
				++groups;
			}
			ui_->TableNextRow();
			ui_->PushID(i);
			// (まとまりごとに背景を変える。真ん中の行の近くの命令は青く)
			if (groups % 2 == 0) { ui_->TableRowColor(Rgba(255, 255, 255, 8)); }
			if (i == nearest) {
				ui_->TableRowColor(Rgba(0, 122, 204, 70), true);
				if (centerChanged) { ui_->ScrollHere(0.4f); }
			}
			// 左: 小節 (まとまりの初めだけ。クリックでその小節へ移る)
			ui_->TableNextColumn();
			if (groupStart) {
				if (known && dirty) { ui_->Text(lang.Format("小節 {0}", barline)); } // (ゲームが映しているのは、保存した文の譜面)
				else if (known) {
					if (ui_->Selectable(lang.Format("小節 {0}", barline), false)) { barMoveRequest_ = barline; }
					ui_->ItemTooltip(lang.Tr("クリックでその小節へ移る (譜面制作モード)"));
				}
				else { ui_->TextDisabled(lang.Tr("小節 -")); }
			}
			// 右: 1 段目は命令文、2 段目は行と秒、3 段目は値
			ui_->TableNextColumn();
			std::string text = lineAt(i);
			const size_t start = text.find_first_not_of(" \t");
			text = start == std::string::npos ? std::string() : text.substr(start);
			ui_->TextColored(commandColor, text);
			if (ui_->IsItemHovered(gui::HoverDelay) && ui_->TextSize(text).x > ui_->Avail().x) { ui_->SetTooltip(text); }
			const std::string where = known ? lang.Format("{0} 行目   {1} 秒", i + 1, EditorUi::Short(std::round((time - cd.BlankTime) * 1000) / 1000)) : lang.Format("{0} 行目", i + 1);
			ui_->PushTextColor(EditorDraw::DimTextColor);
			const bool jump = ui_->Selectable(where, false);
			ui_->PopTextColor();
			if (jump) { JumpToLine(*doc, i); }
			if (ui_->BeginContextItem("##lineMenu")) {
				if (ui_->MenuItem(EditorUi::Label(lang.Tr("テキストのその行へ"), "jumpLine"))) { JumpToLine(*doc, i); }
				if (ui_->MenuItem(EditorUi::Label(lang.Tr("この命令の小節から再生"), "playLine"), "", false, isChart)) {
					if (ChartDirty()) { SetStatus(lang.Tr("譜面のテキストに未保存の変更があります (保存すると書き換えられます)"), true); }
					else { RequestPlayAtLine(doc->path, i); }
				}
				if (ui_->MenuItem(EditorUi::Label(lang.Tr("命令の行をコピー"), "copyLine"))) { ui_->SetClipboardText(lineAt(i)); }
				ui_->EndPopup();
			}
			ui_->ItemTooltip(lang.Tr("クリックでその行へ (右クリックでメニュー)"));
			// 行をまたぐ命令は、読むだけ (続きの行の値も出す)。この行だけを書き換えると、続きが音符の行になってしまう
			if (const int end = ChartSourceMap::CommandEndLine(doc->text->GetTotalLines(), i, textAt); end > i) {
				for (int next = i + 1; next <= end; ++next) { ui_->TextColored(commandColor, Text::Trim(textAt(next))); }
				ui_->TextDisabled(lang.Tr("行をまたぐ命令は、テキストで書き換えてください"));
				ui_->PopID();
				continue;
			}
			// 引数を取らない命令は、値の欄を出さない
			if (TakesNoArgument(command.name) && Text::Trim(command.value).empty()) {
				ui_->PopID();
				continue;
			}
			// 3 段目: 値 (引数がいくつもある命令は、引数ごとに名前の付いた欄。選ぶものはプルダウン)
			const bool tmgLine = command.before.find('(') != std::string::npos;
			const bool spaced = !tmgLine && (command.name == "#SUDDEN" || command.name == "#JPOSSCROLL");
			std::string separator;
			std::vector<std::string> args = SplitArguments(command.value, spaced, separator);
			const std::vector<ArgumentSpec> specs = ArgumentsOf(command.name, args.size(), args.empty() ? std::string_view() : std::string_view(args[0]), tmgLine, curveNames);
			if (!tmgLine && !spaced && command.name == "#BRANCHSTART") { separator = ","; }
			auto commit = [&](const std::string& value) {
				if (value == command.value) { return; }
				InspectorSetValue(*doc, i, value);
			};
			// (下書きの鍵: 文書・行・何番目の引数)
			const std::string draftKey = doc->path + "#" + std::to_string(i) + "#";
			if (specs.empty() || (specs.size() == 1 && specs[0].choices.empty())) {
				std::string value;
				ui_->NextItemWidth(-FLT_MIN);
				if (InspectorField(draftKey + "value", command.value, value)) { commit(value); }
			}
			else {
				// (足りない引数は空で足す。種類を変えて引数の数が変わったら、次に描くときに欄の数も変わる)
				args.resize((std::max)(args.size(), specs.size()));
				bool changed = false;
				if (ui_->BeginTable("##args", 2)) {
					ui_->TableColumn("##argName", gui::ColumnFixed);
					ui_->TableColumn("##argValue", gui::ColumnStretch);
					for (size_t a = 0; a < args.size(); ++a) {
						ui_->PushID((int)a);
						ui_->TableNextRow();
						ui_->TableNextColumn();
						ui_->AlignText();
						ui_->TextDisabled(a < specs.size() ? lang.Tr(specs[a].label) : lang.Format("引数 {0}", (int)a + 1));
						ui_->TableNextColumn();
						ui_->NextItemWidth(-FLT_MIN);
						// (選ぶもの。#GRADATION の進み方・曲線の並び (In~Out~In) は、文のまま書く)
						if (a < specs.size() && !specs[a].choices.empty() && args[a].find('~') == std::string::npos) {
							if (ui_->BeginCombo("##arg", args[a])) {
								for (const std::string& choice : specs[a].choices) {
									if (ui_->Selectable(choice, args[a] == choice)) {
										args[a] = choice;
										changed = true;
									}
								}
								ui_->EndCombo();
							}
						}
						else if (std::string entered; InspectorField(draftKey + std::to_string(a), args[a], entered)) {
							args[a] = entered;
							changed = true;
						}
						ui_->PopID();
					}
					ui_->EndTable();
				}
				if (changed) {
					// (末尾の空の引数は書かない)
					while (args.size() > 1 && Text::Trim(args.back()).empty()) { args.pop_back(); }
					std::string joined;
					for (size_t a = 0; a < args.size(); ++a) { joined += (a > 0 ? separator : "") + args[a]; }
					commit(joined);
				}
			}
			ui_->PopID();
		}
		ui_->EndTable();
	}
	ui_->End();
}

} // namespace tmg

#endif
