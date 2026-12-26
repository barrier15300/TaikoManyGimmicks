#include "App/CommandConsole.h"
#include "App/GameContext.h"
#include "App/SettingActions.h"
#include "Config/SettingsFile.h"
#include "Record/RecordContainers.h"
#include "Render/LabelText.h"
#include "Util/Encoding.h"
#include "Util/NumberParse.h"
#include "Util/Text.h"
#include "Chart/ChartTemplate.h"
#include "Util/FileIo.h"

namespace tmg {

namespace {

// items のうち、名前 (nameOf) が入力中の文字列 typed に当てはまるもの (大文字小文字は問わない)
// 名前の頭が一致するものを先に、途中に含むものを後に並べる (それぞれ元の順のまま。typed が空なら全部)
template<class T, class NameOf>
std::vector<T> Matching(const std::vector<T>& items, std::string_view typed, NameOf nameOf) {
	std::vector<T> head, inside;
	for (const T& item : items) {
		const size_t at = Text::FindIgnoreCase(nameOf(item), typed);
		if (at == 0) { head.push_back(item); }
		else if (at != std::string_view::npos) { inside.push_back(item); }
	}
	head.insert(head.end(), inside.begin(), inside.end());
	return head;
}

} // namespace

CommandConsole::CommandConsole(GameContext& ctx) : ctx_(ctx) {
	BuildCommands();
}

// ------------------------------------------------------------
// コマンド一覧 (並び順・名前・使える条件は旧 C# 版と同じ)
// ------------------------------------------------------------

void CommandConsole::BuildCommands() {
	EditorGrid& grid = ctx_.grid;
	using A = Availability;

	// ---- 設定 (config.json の "Config") の全項目 (並びは config.json と同じ) ----
	// 型・範囲・いつ変えられるか・反映の処理は GameConfig::Settings() の表のとおり (設定画面と同じ)
	for (const SettingInfo& info : GameConfig::Settings()) { AddConfigSetting(info.name.c_str(), info); }

	// 旧 C# 版の名前 (別名)
	AddConfigSetting("ConstantSpeedSCROLL", *GameConfig::FindSetting("ConstantSCROLL"));
	AddConfigSetting("ConstantSpeedBPM", *GameConfig::FindSetting("ConstantBPM"));
	AddConfigSetting("TJAHeaderSound", *GameConfig::FindSetting("ChartHeaderSound"));

	// 録画と演奏データ (RecordState)
	//   /Record       … 最後の演奏データを書き出す        /Record 名前 … 名前を付けて残した演奏データを書き出す
	//   /Record auto  … 次の演奏をオート演奏で書き出す    /Record ignore … 次の演奏を、何も叩かずに書き出す (音符は流れていくだけ)
	//   /Record off   … /Record auto・ignore の予約を取り消す
	//   /SaveReplay 名前 … 最後の演奏データに名前を付けて残す (名前を省くと「曲名 日時」)
	AddAction("Record", A::Always, TrKey("[名前 | auto | ignore | off]  録画する (省くと最後の演奏データ、auto は次の演奏をオート演奏で、ignore は次の演奏をノーツを叩かずに、off は予約の取り消し)"),
		[this](const std::string& argument) {
		RecordState& record = ctx_.record;
		const std::string mode = Text::Trim(argument);
		std::string encoderName = ctx_.config.RecordEncoder;
		if (VideoEncoders::IsAuto(encoderName)) {
			// Auto: 調べ終わっていれば選ぶものを出す (録画を始めるときに決める)
			ctx_.encoders.Probe(ctx_.config.FfmpegPath);
			const VideoEncoders::Result probed = ctx_.encoders.Snapshot();
			encoderName = std::string(VideoEncoders::AutoName) + (probed.done ? " → " + std::string(VideoEncoders::AutoPick(probed)) : std::string());
		}
		const std::string encoder = " (" + encoderName + ", " + NumberParse::ToString(ctx_.config.RecordFps) + "fps → " + ctx_.config.RecordFolder + ")";
		if (Text::EqualsIgnoreCase(mode, "auto")) {
			record.Reserve(RecordState::Reservation::Auto);
			return ctx_.lang.Tr("次の演奏をオート演奏で録画します") + encoder;
		}
		if (Text::EqualsIgnoreCase(mode, "ignore")) {
			record.Reserve(RecordState::Reservation::Ignore);
			return ctx_.lang.Tr("次の演奏を、ノーツを叩かずに録画します") + encoder;
		}
		if (Text::EqualsIgnoreCase(mode, "off")) {
			record.Reserve(RecordState::Reservation::None);
			return ctx_.lang.Tr("録画の予約を取り消しました");
		}
		if (ctx_.scene.Is(SceneId::Playing) || ctx_.scene.Is(SceneId::ChartLoad) || ctx_.scene.IsTransitioning()) {
			return ctx_.lang.Tr("演奏中・読み込み中は書き出せません");
		}
		const std::filesystem::path path = mode.empty() ? Replay::LastPath : Replay::PathFor(mode);
		std::string error;
		std::optional<Replay> replay = Replay::Load(path, error, ctx_.lang);
		if (!replay) {
			return mode.empty() ? ctx_.lang.Tr("演奏データがありません (最後まで演奏すると保存されます)") : error;
		}
		const std::string label = replay->title + " (" + replay->date + " / " + replay->result.Describe(ctx_.lang) + ")";
		record.RequestExport(std::move(*replay), ctx_.config);
		ctx_.scene.FadeTo(SceneId::ChartLoad);
		return ctx_.lang.Format("演奏データを書き出します: {0}", label) + encoder;
	});
	// 候補: auto・ignore・off と、名前を付けて残した演奏データ (Replays フォルダの *.tmgreplay。last は除く)
	commands_.back().choiceSource = [] {
		std::vector<std::string> names;
		std::error_code error;
		for (const auto& entry : std::filesystem::directory_iterator(Replay::Folder, error)) {
			const std::filesystem::path& path = entry.path();
			if (!entry.is_regular_file(error) || !Replay::IsReplayPath(path) || path == Replay::LastPath) { continue; }
			names.push_back(Encoding::FromPath(path.stem()));
		}
		std::sort(names.begin(), names.end());
		names.insert(names.begin(), { "auto", "ignore", "off" });
		return names;
	};

	// スキンの設定 (今のスキンの skinconfig.json の "Settings"。設定画面の「スキン」のページと同じ)
	//   /SkinSetting … 一覧   /SkinSetting 名前 … 説明と今の値   /SkinSetting 名前 値 … 変える (すぐ保存して、スキンを読み直す)
	AddAction("SkinSetting", A::Always, TrKey("[名前 [値]]  スキンの設定を変える (省くと一覧。今のスキンの skinconfig.json の Settings にあるもの。変えるとすぐ保存します)"),
		[this](const std::string& argument) {
		const std::string text = Text::Trim(argument);
		const size_t space = text.find(' ');
		const std::string name = text.substr(0, space);
		const std::string value = space == std::string::npos ? std::string() : Text::Trim(text.substr(space + 1));
		const Skin& skin = ctx_.skin;
		if (name.empty()) {
			if (skin.Settings().empty()) { return ctx_.lang.Format("スキン {0} には、スキンの設定がありません", skin.FolderName()); }
			std::string list = ctx_.lang.Format("スキン {0} の設定:", skin.FolderName());
			for (const SkinSetting& setting : skin.Settings()) {
				const SettingInfo info = setting.InLanguage(ctx_.lang.Code());
				list += "\n  " + info.name + " = " + ctx_.config.ValueOf(info) + "   " + info.label;
			}
			return list;
		}
		const SkinSetting* setting = skin.FindSetting(name);
		if (setting == nullptr) { return ctx_.lang.Format("スキン {0} に「{1}」という設定はありません", skin.FolderName(), name); }
		const SettingInfo info = setting->InLanguage(ctx_.lang.Code());
		if (value.empty()) { return SettingActions::Summary(ctx_, info); }
		return SettingActions::Change(ctx_, info, value, true).message;
	});
	// (Tab の候補: 名前と、選べる値のある設定は「名前 値」)
	commands_.back().choiceSource = [this] {
		std::vector<std::string> candidates;
		for (const SkinSetting& setting : ctx_.skin.Settings()) {
			candidates.push_back(setting.info.name);
			for (const std::string& choice : setting.info.Choices()) { candidates.push_back(setting.info.name + " " + choice); }
		}
		return candidates;
	};

	// 自動更新 (App/Updater)
	//   /Update         … 新しい版があればダウンロードする (まだ確かめていなければ確かめる)
	//   /Update check   … 新しい版を確かめ直す
	//   /Update restart … ダウンロードして (済んでいれば今)、ゲームを再起動して入れ替える
	AddAction("Update", A::Always, TrKey("[check | restart]  新しい版に更新する (省くと、新しい版があればダウンロード。check は確かめ直す。restart はダウンロードしたら再起動して入れ替える)"),
		[this](const std::string& argument) {
		Updater& updater = ctx_.updater;
		const Localization& lang = ctx_.lang;
		const std::string mode = Text::ToLower(Text::Trim(argument));
		if (!mode.empty() && mode != "check" && mode != "restart") { return lang.Format("「{0}」は分かりません (check か restart)", mode); }
		if (mode == "check" || updater.CurrentStage() == Updater::Stage::Idle) { updater.Check(); }
		const bool restart = mode == "restart";
		if (restart) { updater.RequestRestart(); } // (確かめている途中なら、見つかったらダウンロードする: SceneDirector::PollUpdater)
		const std::optional<Updater::Release> release = updater.FoundRelease();
		const std::string version = release ? release->version : std::string();
		switch (updater.CurrentStage()) {
		case Updater::Stage::Checking:
			return restart ? lang.Tr("新しい版を確かめています… (あれば、ダウンロードしてから、再起動して入れ替えます)") : lang.Tr("新しい版を確かめています… (あれば知らせます)");
		case Updater::Stage::Found:
			updater.Download();
			[[fallthrough]];
		case Updater::Stage::Downloading:
			return restart ? lang.Format("{0} をダウンロードしています ({1})。終わったら、再起動して入れ替えます", version, release ? release->SizeText() : std::string())
				: lang.Format("{0} をダウンロードしています ({1})。終わったら知らせます", version, release ? release->SizeText() : std::string());
		case Updater::Stage::Ready:
			return restart ? lang.Format("再起動して {0} に入れ替えます", version)
				: lang.Format("{0} の準備ができています。/Update restart で再起動して入れ替えます (終えるときにも入れ替えます)", version);
		default: // (今ちょうど確かめ終わって、新しい版が無かった。結果は別に出る)
			updater.CancelRestart();
			return lang.Tr("新しい版を確かめています… (あれば知らせます)");
		}
	});
	commands_.back().choiceSource = [] { return std::vector<std::string>{ "check", "restart" }; };

	AddAction("SaveReplay", A::Always, TrKey("[名前]  最後の演奏データに名前を付けて残す (省くと「曲名 日時」)"), [this](const std::string& argument) {
		std::string error;
		const std::optional<Replay> replay = Replay::Load(Replay::LastPath, error, ctx_.lang);
		if (!replay) { return ctx_.lang.Tr("保存できる演奏データがありません (最後まで演奏すると保存されます)"); }
		std::string name = Text::Trim(argument);
		if (name.empty()) {
			// 曲名と演奏した日時 (yyyymmdd-hhmmss)
			std::string stamp;
			for (char c : replay->date) {
				if (c >= '0' && c <= '9') { stamp += c; }
				if (stamp.size() == 8 && c == ' ') { stamp += '-'; }
			}
			name = Replay::SafeFileName(replay->title) + " " + stamp;
		}
		// (「名前.tmgreplay」と書いてもよい。名前の / や \ はフォルダの区切りにしない: Replays の外に保存しない)
		while (Replay::IsReplayPath(Encoding::ToPath(name))) { name.resize(name.size() - Encoding::FromPath(Replay::Extension).size()); }
		const std::filesystem::path path = Replay::PathFor(Replay::SafeFileName(name));
		std::error_code fsError;
		if (std::filesystem::exists(path, fsError)) {
			return ctx_.lang.Format("同じ名前の演奏データがあります: {0}", Encoding::FromPath(path.filename()));
		}
		if (path.has_parent_path()) { std::filesystem::create_directories(path.parent_path(), fsError); }
		std::filesystem::copy_file(Replay::LastPath, path, fsError);
		if (fsError) { return ctx_.lang.Format("演奏データを保存できませんでした: {0}", Encoding::FromPath(path)); }
		return ctx_.lang.Format("演奏データを保存しました: {0} (/Record {1} で録画できます)", Encoding::FromPath(path.filename()), Encoding::FromPath(path.stem()));
	});

	AddAction("Editor", A::Always, TrKey("譜面エディター (別のウィンドウ) を開く (譜面制作モードで譜面を読み込んでいるとき)"), [this](const std::string&) {
		const std::string error = ctx_.editor.Open();
		return error.empty() ? ctx_.lang.Tr("譜面エディターを開きました") : error;
	});

	AddAction("MakeChart", A::Always, TrKey("名前 [tmg | tja]  選曲画面で選んでいるジャンルに「名前/名前.tmg」(省くと tmg) の譜面を作り、譜面制作モードで読み込んで譜面エディターを開く (TITLE: は名前。空白を含む名前は \"曲 名\" と囲む)"),
		[this](const std::string& argument) {
			const Localization& lang = ctx_.lang;
			// 引数を分ける: 空白で区切り、"…" で囲んだところは空白を含めて 1 つ (中の \" は "、\\ は \)
			std::vector<std::string> words;
			bool quoted = false, inWord = false;
			std::string word;
			for (size_t i = 0; i < argument.size(); ++i) {
				const char c = argument[i];
				if (quoted) {
					if (c == '\\' && i + 1 < argument.size() && (argument[i + 1] == '"' || argument[i + 1] == '\\')) { word += argument[++i]; }
					else if (c == '"') { quoted = false; }
					else { word += c; }
					continue;
				}
				if (c == '"') {
					quoted = true;
					inWord = true;
				}
				else if (c == ' ' || c == '\t') {
					if (inWord) { words.push_back(word); }
					word.clear();
					inWord = false;
				}
				else {
					word += c;
					inWord = true;
				}
			}
			if (quoted) { return lang.Tr("\" が閉じていません (/MakeChart \"名前\" [tmg | tja])"); }
			if (inWord) { words.push_back(word); }
			// 1 つ目が名前、2 つ目が拡張子 (tmg・tja。省くと tmg)
			if (words.empty() || words.size() > 2 || Text::Trim(words[0]).empty()) { return lang.Tr("/MakeChart 名前 [tmg | tja] と書いてください (空白を含む名前は \"名前\" と囲む)"); }
			const std::string name = Text::Trim(words[0]);
			const std::string extension = words.size() >= 2 ? Text::ToLower(Text::Trim(words[1])) : std::string("tmg");
			if (extension != "tmg" && extension != "tja") { return lang.Format("拡張子は tmg か tja です ({0} は使えません)", words[1]); }
			if (name == "." || name == ".." || name.find_first_of("\\/:*?\"<>|") != std::string::npos) {
				return lang.Tr("名前に使えない文字があります (\\ / : * ? \" < > | は使えません)");
			}
			if (ctx_.scene.Is(SceneId::ChartLoad) || ctx_.scene.Is(SceneId::Playing)) {
				return lang.Tr("譜面を作れるのは、選曲画面などにいるときです (演奏画面・読み込み中は作れません)");
			}
			std::filesystem::path folder = ctx_.selectedGenreFolder;
			if (folder.empty()) {
				const std::vector<std::filesystem::path> roots = ctx_.config.SongFolderPaths();
				folder = roots.empty() ? std::filesystem::path("Songs") : roots.front();
			}
			const std::filesystem::path directory = folder / Encoding::ToPath(name);
			const std::filesystem::path file = directory / Encoding::ToPath(name + "." + extension);
			std::error_code error;
			if (std::filesystem::exists(file, error)) { return lang.Format("{0} はもうあります", Encoding::FromPath(file)); }
			std::filesystem::create_directories(directory, error);
			if (error) { return lang.Format("{0} を作れませんでした", Encoding::FromPath(directory)); }
			std::filesystem::path temp = file;
			temp += ".tmgedit.tmp";
			const ChartFormat format = extension == "tja" ? ChartFormat::Tja : ChartFormat::Tmg;
			if (!FileIo::WriteFileAtomic(file, ChartTemplate::Text(format, name), temp)) { return lang.Format("{0} を作れませんでした", Encoding::FromPath(file)); }
			// 譜面制作モードで読み込み、読み終えたら譜面エディターを開く (起動時の --editor と同じ)。曲の一覧にも入れる
			ctx_.EnterCreateModeForEditor();
			ctx_.editor.OpenWhenLoaded();
			ctx_.editor.RequestLoad(Encoding::FromPath(std::filesystem::absolute(file, error)));
			ctx_.songsReloadRequested = true;
			return lang.Format("{0} を作りました。譜面制作モードで読み込みます", Encoding::FromPath(file));
		});
	AddAction("SaveConfig", A::Always, TrKey("今の設定を config.json に保存する"), [this](const std::string&) {
		std::string notice;
		if (!SettingActions::Save(ctx_, notice)) { return notice; }
		return ctx_.lang.Format("今の設定を {0} に保存しました", SettingsFile::DefaultPath) + (notice.empty() ? std::string() : ctx_.lang.Format("。{0}", notice));
	});
	AddAction("ReloadConfig", A::Always, TrKey("config.json を読み直して、変わった設定を反映する (書き間違いがあれば何も変えない)"), [this](const std::string&) {
		return SettingActions::Reload(ctx_);
	});
	// (終えるのは SceneDirector::PollRestart。演奏中・読み込み中は、終わってから)
	AddAction("Restart", A::Always, TrKey("ゲームを再起動する (今の設定を保存してから。演奏中・読み込み中は、終わってから)"), [this](const std::string&) {
		ctx_.restartRequested = true;
		return ctx_.lang.Tr("今の設定を保存して、ゲームを再起動します");
	});

	// ショートカットキー (config.json の "KeyConfig")。設定画面で変えたときと同じく、すぐ config.json に保存する
	{
		std::vector<std::string> names;
		for (const ShortcutInfo& info : KeyConfig::Shortcuts()) { names.push_back(info.commandName); }
		AddAction("Shortcut", A::Always, TrKey("[名前 [キー]]  ショートカットキーを割り当てる (例: /Shortcut ReloadSongs Shift+F1。none で外す。キーを省くと今の割り当て)"),
			[this](const std::string& argument) {
			const std::string trimmed = Text::Trim(argument);
			// "名前 = 今のキー (既定 キー)  説明"
			auto describe = [this](const ShortcutInfo& info) {
				return std::string(info.commandName) + " = " + KeyConfig::ShortcutText(ctx_.keys.Shortcut(info.id), ctx_.lang) +
					ctx_.lang.Format(" (既定 {0})  ", KeyConfig::ShortcutText(info.defaultKey, ctx_.lang)) + ctx_.lang.Tr(info.description);
			};
			auto listAll = [this, &describe] {
				std::string text = ctx_.lang.Tr("ショートカットキー (/Shortcut 名前 キー で変更):");
				for (const ShortcutInfo& info : KeyConfig::Shortcuts()) { text += "\n  " + describe(info); }
				return text;
			};
			if (trimmed.empty()) { return listAll(); }
			const size_t space = trimmed.find(' ');
			const std::string name = trimmed.substr(0, space);
			const std::string keyText = space == std::string::npos ? "" : Text::Trim(trimmed.substr(space + 1));
			const ShortcutInfo* found = nullptr;
			for (const ShortcutInfo& info : KeyConfig::Shortcuts()) {
				if (Text::EqualsIgnoreCase(info.commandName, name)) { found = &info; }
			}
			if (found == nullptr) { return ctx_.lang.Format("ショートカットの名前が違います: {0}", name) + "\n" + listAll(); }
			if (keyText.empty()) { return describe(*found); }
			const std::optional<ShortcutKey> key = KeyConfig::ParseShortcut(keyText);
			if (!key) {
				return ctx_.lang.Format("キーを読めません: {0} (例: F1、Shift+2、Ctrl+R、none。Esc と「/」は割り当てられません)", keyText);
			}
			if (key->key == 0 && KeyConfig::MustHaveKey(found->id)) {
				return ctx_.lang.Format("{0} の割り当ては外せません (設定画面に入れなくなるため)", found->commandName);
			}
			ctx_.keys.SetShortcut(found->id, *key);
			std::string notice;
			const bool saved = SettingActions::Save(ctx_, notice);
			return ctx_.lang.Format("{0} を {1} にしました", found->commandName, KeyConfig::ShortcutText(*key, ctx_.lang)) +
				(notice.empty() ? std::string() : ctx_.lang.Format("。{0}", notice)) + (saved ? std::string() : ctx_.lang.Tr(" (保存できませんでした)"));
		});
		commands_.back().choices = names;
	}

	// (旧版の SongScoreDataAllRemove は消した: .scoredata を作る仕組みが無く、消すものが無いため)

	// ---- 譜面制作モード ----
	AddAction("barlinecount", A::ChartEditing, TrKey("整数  その小節へ移動する (0〜最後の小節。範囲の外は端の小節)"), [this](const std::string& argument) {
		ChartData& cd = ctx_.session.chart;
		const int last = (int)cd.BarlineDatas.size() - 1;
		int index = 0;
		if (!NumberParse::TryInt(argument, index)) { throw std::invalid_argument("barlinecount"); } // 後ろに数でない文字があれば受け付けない
		if (index > last) { index = last; }
		if (index < 0) { index = 0; }
		cd.BarlineIndex = index;
		return ctx_.lang.Format("{0}の値を{1}にしました", "barlinecount", index);
	});
	commands_.back().current = [this] { return NumberParse::ToString(ctx_.session.chart.BarlineIndex); };

	AddAction("cgridbeat", A::ChartEditingGrid, TrKey("1〜256 の整数  cgridbeatwidth と cgridbeatheight を両方変える"), [this, &grid](const std::string& argument) {
		int value = 0;
		if (!NumberParse::TryInt(argument, value) || value < 1 || value > 256 ||
			value / grid.cgridratewidth > 1024 || value / grid.cgridrateheight > 1024) { throw std::invalid_argument("gridbeat"); }
		grid.cgridbeatwidth = grid.cgridbeatheight = value;
		return ctx_.lang.Format("2 つの{0}の値を{1}にしました", "cgridbeat", grid.cgridbeatwidth);
	});
	commands_.back().current = [&grid] { return NumberParse::ToString(grid.cgridbeatwidth) + ", " + NumberParse::ToString(grid.cgridbeatheight); };
	AddGridSetting<int>("cgridbeatwidth", grid.cgridbeatwidth, 1, 256, [&grid](int v) { return v / grid.cgridratewidth <= 1024; }, TrKey("スクロール枠の幅を何分割するか (横)"));
	AddGridSetting<int>("cgridbeatheight", grid.cgridbeatheight, 1, 256, [&grid](int v) { return v / grid.cgridrateheight <= 1024; }, TrKey("スクロール枠の幅を何分割するか (縦)"));
	AddAction("cgridrate", A::ChartEditingGrid, TrKey("0 より大きい小数  cgridratewidth と cgridrateheight を両方変える"), [this, &grid](const std::string& argument) {
		double value = 0;
		if (!NumberParse::TryDouble(argument, value) || value <= 0 ||
			grid.cgridbeatwidth / value > 1024 || grid.cgridbeatheight / value > 1024) { throw std::invalid_argument("gridrate"); }
		grid.cgridratewidth = grid.cgridrateheight = value;
		return ctx_.lang.Format("2 つの{0}の値を{1}にしました", "cgridrate", NumberParse::ToString(grid.cgridratewidth));
	});
	commands_.back().current = [&grid] { return NumberParse::ToString(grid.cgridratewidth) + ", " + NumberParse::ToString(grid.cgridrateheight); };
	constexpr double inf = std::numeric_limits<double>::infinity();
	AddGridSetting<double>("cgridratewidth", grid.cgridratewidth, 0, inf, [&grid](double v) { return v > 0 && grid.cgridbeatwidth / v <= 1024; }, TrKey("補助線の間隔 (マス単位、横)"));
	AddGridSetting<double>("cgridrateheight", grid.cgridrateheight, 0, inf, [&grid](double v) { return v > 0 && grid.cgridbeatheight / v <= 1024; }, TrKey("補助線の間隔 (マス単位、縦)"));

	AddGridSetting<int>("pgridbeat", grid.pgridbeat, 1, 256, [&grid](int v) { return v / grid.pgridrate <= 1024; }, TrKey("極座標グリッドの半径方向の分割数"));
	AddGridSetting<int>("pgriddivvalue", grid.pgriddivvalue, 1, 256, {}, TrKey("極座標グリッドの角度方向の分割数"));
	AddGridSetting<double>("pgridsita", grid.pgridsita, -inf, inf, [](double v) { return std::abs(v) >= 0.000001; }, TrKey("極座標グリッドで一周を何とするか (0 以外)"));
	AddGridSetting<double>("pgridrate", grid.pgridrate, 0, inf, [&grid](double v) { return v > 0 && grid.pgridbeat / v <= 1024; }, TrKey("極座標グリッドの補助円の間隔"));

	AddGridSetting<int>("gridtype", grid.gridtype, 0, 1, {}, TrKey("0: 直交グリッド / 1: 極座標グリッド"));
	AddGridSetting<int>("gridmode", grid.gridmode, 0, 1, {}, TrKey("0: 目盛りをマス単位で表示 / 1: px 単位で表示"));
}

void CommandConsole::AddConfigSetting(const char* name, const SettingInfo& info) {
	Command command;
	command.name = name;
	command.availability = info.when == SettingWhen::OutsidePlaying ? Availability::OutsidePlaying : Availability::Always;
	command.setting = &info;
	command.choices = info.Choices();
	// エンコーダの一覧の設定: 候補はこの環境で使えるもの (調べ終わっていなければ Auto だけ。コンフィグ画面のプルダウンと同じ)
	if (info.list == SettingList::VideoEncoders) {
		command.choiceSource = [this] {
			ctx_.encoders.Probe(ctx_.config.FfmpegPath);
			const VideoEncoders::Result probed = ctx_.encoders.Snapshot();
			std::vector<std::string> names{ std::string(VideoEncoders::AutoName) };
			names.insert(names.end(), probed.usable.begin(), probed.usable.end());
			return names;
		};
	}
	if (info.list == SettingList::AudioEncoders) {
		command.choiceSource = [this] {
			ctx_.audioEncoders.Probe(ctx_.config.FfmpegPath, ctx_.config.RecordExtension);
			return AudioEncoders::UsableNames(ctx_.audioEncoders.Snapshot());
		};
	}
	if (info.list == SettingList::AudioEncoderArgs) {
		command.choiceSource = [this] {
			const std::string recommended(AudioEncoders::RecommendedArgs(AudioEncoders::NameOf(ctx_.config.RecordAudioEncoder)));
			return recommended.empty() ? std::vector<std::string>{ "\"\"" } : std::vector<std::string>{ recommended };
		};
	}
	if (info.list == SettingList::AudioDrivers || info.list == SettingList::RenderDrivers) {
		const bool audio = info.list == SettingList::AudioDrivers;
		command.choiceSource = [audio] {
			std::vector<std::string> names{ "Auto" };
			for (const std::string& driver : audio ? sys::AudioDrivers() : sys::RenderDrivers()) { names.push_back(driver); }
			return names;
		};
	}
	if (info.list == SettingList::RecordContainers) {
		command.choiceSource = [] {
			std::vector<std::string> names;
			for (const RecordContainers::Candidate& candidate : RecordContainers::Candidates) { names.emplace_back(candidate.extension); }
			return names;
		};
	}
	if (info.list == SettingList::Languages) {
		command.choiceSource = [] {
			std::vector<std::string> codes;
			for (const Localization::Available& language : Localization::List()) { codes.push_back(language.code); }
			return codes;
		};
	}
	if (info.list == SettingList::Skins) { command.choiceSource = [] { return Skin::List(); }; }
	if (info.list == SettingList::VideoEncoderArgs) {
		command.choiceSource = [this] {
			std::vector<std::string> values{ std::string(VideoEncoders::AutoName) };
			// 候補に無いエンコーダなら FallbackArgs (設定画面と同じ)
			const std::string encoder = VideoEncoders::PeekEncoder(ctx_.config, ctx_.encoders.Snapshot());
			if (!encoder.empty()) { values.push_back(std::string(VideoEncoders::RecommendedArgs(encoder))); }
			return values;
		};
	}
	const SettingInfo* setting = &info;
	command.run = [this, setting, commandName = std::string(name)](const std::string& argument) {
		// 引数を省いたら説明 (型・範囲・今の値・既定値) を表示する
		if (argument.empty()) {
			std::string text;
			for (const std::string& line : DetailLines(*FindCommand(commandName))) { text += (text.empty() ? "" : "\n") + line; }
			return text;
		}
		// 全体を "" で囲んだ値は、囲みを外す ("" で空にできる。空白で始まる・終わる値も書ける)
		std::string value = argument;
		if (value.size() >= 2 && value.front() == '"' && value.back() == '"') { value = value.substr(1, value.size() - 2); }
		// 設定画面と同じ検証・反映。保存するのは commandSaves の項目 (EnvironmentMode) だけ (ほかは /SaveConfig で保存する)
		return SettingActions::Change(ctx_, *setting, value, setting->commandSaves).message;
	};
	commands_.push_back(std::move(command));
}

template<class T>
void CommandConsole::AddGridSetting(const char* name, T& field, T min, T max, std::function<bool(T)> check, const char* usage) {
	const std::string label = name;
	auto accepts = [min, max](const Localization& lang) {
		if constexpr (std::is_same_v<T, int>) { return lang.Format("{0}〜{1} の{2}", NumberParse::ToString(min), NumberParse::ToString(max), lang.Tr("整数")); }
		else if (std::isfinite(min)) { return lang.Format("{0} より大きい{1}", NumberParse::ToString(min), lang.Tr("小数")); }
		else { return lang.Tr("小数"); }
	};
	Command command;
	command.name = label;
	command.availability = Availability::ChartEditingGrid;
	command.usage = usage;
	command.accepts = accepts;
	command.current = [&field] { return NumberParse::ToString(field); };
	command.defaultValue = NumberParse::ToString(field); // 作った時点 (EditorGrid の初期値)
	command.run = [this, &field, label, min, max, check, accepts](const std::string& argument) {
		T value{};
		bool ok = false;
		if constexpr (std::is_same_v<T, int>) { ok = NumberParse::TryInt(argument, value) && value >= min && value <= max; }
		else { ok = NumberParse::TryDouble(argument, value) && value >= min && value <= max; }
		if (!ok || (check && !check(value))) {
			const Localization& lang = ctx_.lang;
			return label + ": " + lang.Format("{0}を指定してください", accepts(lang)) + (check ? lang.Tr(" (細かすぎるグリッドも不可)") : std::string()) +
				lang.Format(" (今の値 {0} のまま)", NumberParse::ToString(field));
		}
		field = value;
		return ctx_.lang.Format("{0}の値を{1}にしました", label, NumberParse::ToString(field));
	};
	commands_.push_back(std::move(command));
}

void CommandConsole::AddAction(const char* name, Availability availability, const char* usage, std::function<std::string(const std::string&)> run) {
	Command command;
	command.name = name;
	command.availability = availability;
	command.usage = usage;
	command.run = std::move(run);
	commands_.push_back(std::move(command));
}

bool CommandConsole::IsAvailable(Availability availability) const {
	const bool playing = ctx_.scene.Is(SceneId::Playing);
	const bool editing = playing && ctx_.config.ChartCreateMode && ctx_.session.chart.ChartCreateMode;
	switch (availability) {
	case Availability::Always:           return true;
	case Availability::OutsidePlaying:   return !playing && !ctx_.scene.Is(SceneId::ChartLoad);
	case Availability::ChartEditing:     return editing;
	case Availability::ChartEditingGrid: return editing && ctx_.config.GridScreen;
	}
	return false;
}

const char* CommandConsole::AvailabilityText(Availability availability) {
	switch (availability) {
	case Availability::Always:           return TrKey("いつでも使えます");
	case Availability::OutsidePlaying:   return TrKey("演奏中は使えません");
	case Availability::ChartEditing:     return TrKey("譜面制作モードの停止中に使えます");
	case Availability::ChartEditingGrid: return TrKey("譜面制作モードの停止中、グリッドの表示中に使えます");
	}
	return "";
}

const CommandConsole::Command* CommandConsole::FindCommand(std::string_view name) const {
	for (const auto& command : commands_) {
		if (Text::EqualsIgnoreCase(command.name, name)) { return &command; }
	}
	return nullptr;
}

std::vector<const CommandConsole::Command*> CommandConsole::MatchingCommands(std::string_view typed) const {
	std::vector<const Command*> available;
	for (const auto& command : commands_) {
		if (IsAvailable(command.availability)) { available.push_back(&command); }
	}
	return Matching(available, typed, [](const Command* command) { return std::string_view(command->name); });
}

// ------------------------------------------------------------
// 入力
// ------------------------------------------------------------

bool CommandConsole::Update(bool exporting) {
	exporting_ = exporting;
	if (!input_.IsValid()) {
		// 他の文字入力 (コンフィグの値入力など) の最中は開かない
		if (!ctx_.keys.ShortcutTriggered(ShortcutId::OpenCommand, ctx_.input) || TextInput::AnyActive()) { return false; }
		if (exporting) {
			// 書き出し中に設定を変える・保存すると、演奏データの一時的な設定が残ってしまう (B-14)
			ShowMessage(ctx_.lang.Tr("録画の書き出し中はコマンドを使えません"));
			return false;
		}
		input_ = TextInput::Make(); // 長さの上限は無し
		input_.Activate();
		completion_ = Completion();
		history_.index = history_.lines.size();
		history_.draft.clear();
		return true;
	}

	switch (input_.State()) {
	case TextInput::Status::Editing:
		if (input_.IsComposing()) { return true; } // (IME の変換中のキーは IME が使う)
		if (ctx_.input.Triggered(Key::Tab)) { Complete(ctx_.input.ShiftDown() ? -1 : 1); }
		else if (ctx_.input.Triggered(Key::Up)) { BrowseHistory(-1); }
		else if (ctx_.input.Triggered(Key::Down)) { BrowseHistory(1); }
		return true;
	case TextInput::Status::Accepted: Close(true); break;   // Enter
	default:                          Close(false); break;  // Esc など
	}
	return true;
}

// Tab 補完 (候補は、名前の頭が一致するものを先に、途中に含むものを後に並べる。MatchingCommands)
//   候補が 1 つ   → コマンド名 + " " まで埋める
//   候補が複数    → 名前の頭が一致する候補の共通部分まで埋める。もう埋まっていれば、Tab を押すたびに候補を順に切り替える
//   引数を入力中 → 候補のある設定なら候補 (true / false など) を順に切り替える
// Shift+Tab (step = -1) は逆の順に切り替える (切り替え始めは最後の候補から)
void CommandConsole::Complete(int step) {
	std::string typed = TypedText();

	// Tab を押し続けて候補を切り替えている途中なら、切り替え前の入力を基準にする
	const bool cycling = completion_.active && typed == completion_.lastResult;
	const std::string base = cycling ? completion_.base : typed;

	const size_t space = base.find(' ');
	if (space != std::string::npos) {
		// 引数の補完 (候補のあるコマンドのみ: true / false、演奏環境の名前、ショートカットの名前)
		const std::string name = base.substr(0, space);
		const std::string argument = Text::Trim(base.substr(space + 1));
		for (const auto& command : commands_) {
			if (!Text::EqualsIgnoreCase(command.name, name) || !IsAvailable(command.availability)) { continue; }
			const std::vector<std::string> all = command.choiceSource ? command.choiceSource() : command.choices;
			// 入力中の引数に当てはまる候補だけを順に出す (頭が一致するものを先に、途中に含むものを後に。当てはまる候補が無ければ全部)
			std::vector<std::string> values = Matching(all, argument, [](const std::string& value) { return std::string_view(value); });
			if (values.empty()) { values = all; }
			if (values.empty()) { return; }
			const int count = (int)values.size();
			completion_.index = cycling ? (completion_.index + step + count) % count : (step > 0 ? 0 : count - 1);
			SetCompletion(base, command.name + " " + values[(size_t)completion_.index]);
			return;
		}
		return;
	}

	const std::vector<const Command*> candidates = MatchingCommands(base);
	if (candidates.empty()) { return; }

	if (candidates.size() == 1) {
		SetCompletion(base, candidates[0]->name + " ");
		completion_.active = false;
		return;
	}

	const int count = (int)candidates.size();
	if (cycling) {
		completion_.index = (completion_.index + step + count) % count;
		SetCompletion(base, candidates[(size_t)completion_.index]->name);
		return;
	}

	// 名前の頭が一致する候補 (前に並んでいる) の共通部分 (大文字小文字は無視して比べる。途中に含むものだけなら埋めない)
	std::string common = Text::StartsWithIgnoreCase(candidates[0]->name, base) ? candidates[0]->name : std::string();
	for (const Command* command : candidates) {
		if (!Text::StartsWithIgnoreCase(command->name, base)) { break; }
		size_t length = 0;
		while (length < common.size() && length < command->name.size() &&
			tolower((unsigned char)common[length]) == tolower((unsigned char)command->name[length])) {
			++length;
		}
		common.resize(length);
	}
	if (common.size() > base.size()) {
		input_.SetText(common);
		completion_.active = false;
		return;
	}
	// これ以上埋められないので、候補を順に出す
	completion_.index = step > 0 ? 0 : count - 1;
	SetCompletion(base, candidates[(size_t)completion_.index]->name);
}

void CommandConsole::BrowseHistory(int step) {
	const size_t count = history_.lines.size();
	const size_t index = (std::min)(history_.index, count);
	if (step < 0 ? index == 0 : index >= count) { return; }
	if (index == count) { history_.draft = TypedText(); } // (いちばん新しい行の次まで戻ったら、これを出す)
	history_.index = step < 0 ? index - 1 : index + 1;
	input_.SetText(history_.index == count ? history_.draft : history_.lines[history_.index]);
	completion_ = Completion();
}

void CommandConsole::AddHistory(const std::string& line) {
	const std::string trimmed = Text::Trim(line);
	if (trimmed.empty()) { return; }
	std::erase(history_.lines, trimmed); // (同じ行は新しいものだけ残す)
	history_.lines.push_back(trimmed);
	if (history_.lines.size() > History::MaxLines) { history_.lines.erase(history_.lines.begin()); }
}

void CommandConsole::SetCompletion(const std::string& base, const std::string& result) {
	input_.SetText(result);
	completion_.active = true;
	completion_.base = base;
	completion_.lastResult = result;
}

void CommandConsole::Close(bool execute) {
	const std::string line = TypedText();
	input_.Reset();
	// 確定に使った Enter / Esc が画面側の操作として反応しないように
	ctx_.input.BlockNewPresses();
	ctx_.mouse.BlockNewPresses();
	if (execute) {
		AddHistory(line);
		Execute(line);
	}
}

std::string CommandConsole::TypedText() const {
	std::string text = input_.Text();
	// Tab で入力されたタブ文字は取り除く
	std::erase(text, '	');
	// "/" キーで開いたときに "/" 自体が入力されることがあるので取り除く
	while (!text.empty() && text[0] == '/') { text.erase(0, 1); }
	return text;
}

void CommandConsole::Execute(std::string line) {
	const std::string trimmed = Text::Trim(line);
	if (trimmed.empty()) { return; }
	// 引数はコマンド名より後ろ全部 (SkinFolderName のように空白を含む値のため)
	const size_t space = trimmed.find(' ');
	const std::string name = trimmed.substr(0, space);
	const std::string argument = space == std::string::npos ? "" : Text::Trim(trimmed.substr(space + 1));

	if (exporting_) {
		ShowMessage(ctx_.lang.Tr("録画の書き出し中はコマンドを使えません"));
		return;
	}
	const Command* command = FindCommand(name);
	if (command == nullptr) {
		ShowMessage(ctx_.lang.Format("知らないコマンドです: {0} (入力中に Tab で候補を出せます)", name));
		return;
	}
	if (!IsAvailable(command->availability)) {
		ShowMessage(ctx_.lang.Format("{0} は今は使えません ({1})", command->name, ctx_.lang.Tr(AvailabilityText(command->availability))));
		return;
	}
	// 値を持つコマンド (譜面制作モードのグリッドなど) は、引数を省くと説明 (型・範囲・今の値・既定値) を表示する
	// (設定の項目は run の中で同じことをする)
	if (argument.empty() && command->setting == nullptr && command->current) {
		std::string text;
		for (const std::string& detail : DetailLines(*command)) { text += (text.empty() ? "" : "\n") + detail; }
		ShowMessage(text);
		return;
	}
	try {
		ShowMessage(command->run(argument));
	}
	catch (const std::exception&) {
		// 引数が読めなかった: 受け付ける値を知らせる (値は変えない)
		ShowMessage(command->name + ": " + ctx_.lang.Tr("引数が正しくありません。") + Usage(*command));
	}
}

void CommandConsole::ShowMessage(std::string message) {
	message_ = std::move(message);
	messageTimer_.Start();
}

std::vector<std::string> CommandConsole::MessageLines(int width) const {
	std::vector<std::string> lines;
	size_t start = 0;
	while (start <= message_.size()) {
		const size_t end = message_.find('\n', start);
		const std::string line = message_.substr(start, end == std::string::npos ? std::string::npos : end - start);
		// (画面の幅を超える行は、文字の切れ目で折り返す。続きの行は少し字下げする)
		std::string current;
		for (size_t k = 0; k < line.size();) {
			size_t next = k + 1;
			while (next < line.size() && ((unsigned char)line[next] & 0xC0) == 0x80) { ++next; } // (UTF-8 の 1 文字)
			const std::string piece = line.substr(k, next - k);
			if (!current.empty() && gfx::ConsoleStringWidth(current + piece) > width) {
				lines.push_back(current);
				current = "  ";
			}
			current += piece;
			k = next;
		}
		lines.push_back(current);
		if (end == std::string::npos) { break; }
		start = end + 1;
	}
	return lines;
}

// ------------------------------------------------------------
// 説明
// ------------------------------------------------------------

std::string CommandConsole::ShortInfo(const Command& command) const {
	if (command.setting != nullptr) {
		const SettingInfo& info = *command.setting;
		std::string text = info.Accepts(ctx_.lang); // 型も分かる書き方 ("0 以上の小数" "true / false" "文字列 (空も可)" など)
		if (!info.unit.empty()) { text += " (" + ctx_.lang.Tr(info.unit) + ")"; }
		const std::string value = ctx_.config.ValueOf(info);
		return text + "  = " + (value.empty() ? ctx_.lang.Tr("(空)") : value);
	}
	std::string text = Usage(command);
	if (command.current) { text += "  = " + command.current(); }
	return text;
}

std::string CommandConsole::Usage(const Command& command) const {
	const std::string usage = ctx_.lang.Tr(command.usage);
	return command.accepts ? command.accepts(ctx_.lang) + "  " + usage : usage;
}

std::vector<std::string> CommandConsole::DetailLines(const Command& command) const {
	std::vector<std::string> lines;
	if (command.setting != nullptr) {
		const SettingInfo& info = *command.setting;
		std::string summary = SettingActions::Summary(ctx_, info);
		if (command.name != info.name) { summary = command.name + ctx_.lang.Format(" ({0} の別名)  ", info.name) + summary.substr(std::string(info.name).size() + 2); }
		lines.push_back(summary);
		lines.push_back(std::string("  ") + ctx_.lang.Tr(info.description));
		if (!info.Choices().empty()) {
			lines.push_back(ctx_.lang.Format("  候補 (Tab・Shift+Tab で切り替え): {0}", info.Accepts(ctx_.lang)));
		}
		if (info.type == SettingType::String && info.allowEmpty) {
			lines.push_back(ctx_.lang.Format("  空にするには: /{0} \"\"", command.name));
		}
	}
	else {
		std::string head = command.name + "  " + Usage(command);
		if (command.current) { head += ctx_.lang.Format("  今 {0}", command.current()); }
		if (!command.defaultValue.empty()) { head += ctx_.lang.Format("  既定 {0}", command.defaultValue); }
		lines.push_back(head);
	}
	if (!IsAvailable(command.availability)) { lines.push_back("  (" + ctx_.lang.Tr(AvailabilityText(command.availability)) + ")"); }
	return lines;
}

// ------------------------------------------------------------
// 描画
// ------------------------------------------------------------

void CommandConsole::Draw() const {
	const unsigned int white = Rgb(255, 255, 255);
	const unsigned int gray = Rgb(192, 192, 192);
	const unsigned int dim = Rgb(150, 200, 255);
	const unsigned int back = Rgb(128, 128, 128);
	const int rowHeight = gfx::ConsoleLineHeight();
	const int maxRows = (std::max)(4, ctx_.skin.ScreenY / rowHeight - 2);

	if (input_.IsValid()) {
		const std::string typed = TypedText();
		int row = 1;
		const size_t space = typed.find(' ');
		if (space != std::string::npos) {
			// 引数を入力中: そのコマンドの型・範囲・今の値・既定値・説明
			if (const Command* command = FindCommand(typed.substr(0, space))) {
				for (const std::string& line : DetailLines(*command)) {
					LabelText::Console(0, (float)(rowHeight * row), dim, back, 160, line);
					++row;
				}
			}
		}
		else {
			// 補完候補: 今使えるコマンドのうち、入力中の文字列に当てはまるもの (頭が一致するものを先に、途中に含むものを後に。型と今の値を添える)
			const std::vector<const Command*> matches = MatchingCommands(typed);
			const int total = (int)matches.size();
			for (const Command* command : matches) {
				if (row >= maxRows) { break; }
				const std::string& name = command->name;
				const size_t at = Text::FindIgnoreCase(name, typed);
				const float y = (float)(rowHeight * row);
				LabelText::Console(0, y, gray, back, 160, name);
				gfx::DrawConsoleString((float)gfx::ConsoleStringWidth(name.substr(0, at)), y, name.substr(at, typed.size()), white); // (当てはまったところを白く)
				LabelText::Console((float)(gfx::ConsoleStringWidth(name) + rowHeight * 3 / 4), y, dim, back, 160, ShortInfo(*command));
				++row;
			}
			if (total >= maxRows) {
				LabelText::Console(0, (float)(rowHeight * row), gray, back, 160,
					ctx_.lang.Format("… ほか {0} 件 (続けて入力すると絞り込めます)", total - (maxRows - 1)));
			}
		}
		// 入力欄 (「/」キーで開いたときに「/」自体が入力されていれば、足さない)。カーソルと、変換中の文字も出す
		const std::string shown = input_.ShownText();
		const std::string head = shown.starts_with('/') ? "" : "/";
		LabelText::Console(0, 0, white, back, 160, head + shown);
		input_.DrawConsoleCaret((float)gfx::ConsoleStringWidth(head), 0);
		return;
	}

	if (messageTimer_.IsRunning()) {
		const std::vector<std::string> lines = MessageLines(ctx_.skin.ScreenX - 8);
		const int rows = (std::min)({ (int)lines.size(), MessageRows, maxRows });
		const int extra = (int)lines.size() - rows; // (送って見せる行の数)
		const double elapsed = messageTimer_.Elapsed();
		const double total = extra > 0 ? ScrollDelay + extra * ScrollSeconds + MessageHold : (std::max)(MessageDuration, 2.0 + 0.5 * rows);
		if (elapsed < total) {
			// (行が多ければ、少し待ってから、1 行ずつなめらかに下へ送る)
			const double offset = extra > 0 ? std::clamp((elapsed - ScrollDelay) / ScrollSeconds, 0.0, (double)extra) : 0.0;
			const int first = (int)std::floor(offset);
			const float shift = (float)((offset - first) * rowHeight);
			const gfx::StateScope scope;
			gfx::SetClip(0, 0, ctx_.skin.ScreenX, rowHeight * rows);
			for (int row = 0; row <= rows && first + row < (int)lines.size(); ++row) {
				LabelText::Console(0, (float)(rowHeight * row) - shift, white, back, 160, lines[(size_t)(first + row)]);
			}
		}
	}
}

// ------------------------------------------------------------
// 小物
// ------------------------------------------------------------


} // namespace tmg
