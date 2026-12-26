#include "App/SettingActions.h"
#include "App/GameContext.h"
#include "Config/SettingsFile.h"
#include "Record/RecordContainers.h"

namespace tmg {

namespace {

// 音の出力を、今の設定 (AudioDriver・AudioBufferFrames・LowLatencyAudio) で開き直す。知らせる文を返す
std::string ReopenAudio(GameContext& ctx) {
	const GameConfig& config = ctx.config;
	const bool wasAvailable = audio::Available();
	if (!sys::ReopenAudio(config.AudioDriver, config.AudioBufferFrames, config.LowLatencyAudio)) { return ctx.lang.Tr("音の出力を開けませんでした (音は出ません)"); }
	// (開けていなかった間に読んだ効果音・スキンの音は無効なので、スキンを読み直す)
	if (!wasAvailable) { ctx.skinReloadRequested = true; }
	const std::string driver = sys::CurrentAudioDriver();
	if (!config.AudioDriver.empty() && config.AudioDriver != "Auto" && driver != config.AudioDriver) {
		return ctx.lang.Format("{0} では開けなかったので、{1} で開きました", config.AudioDriver, driver);
	}
	return ctx.lang.Format("音の出力を {0} で開き直しました", driver);
}

} // namespace

bool SettingActions::SettingsLocked(const GameContext& ctx) {
	return ctx.record.OverridesSettings();
}

std::string SettingActions::Blocker(const GameContext& ctx, const SettingInfo& info) {
	if (SettingsLocked(ctx)) { return ctx.lang.Tr("録画の書き出し中は設定を変えられません"); }
	// (読み込み中も: 読み込んでいる譜面は前の値で読んでいるので、演奏データに残る設定と食い違う)
	if (info.when == SettingWhen::OutsidePlaying && (ctx.scene.Is(SceneId::Playing) || ctx.scene.Is(SceneId::ChartLoad))) {
		return ctx.lang.Format("{0} は演奏中は変えられません", info.name);
	}
	return "";
}

SettingActions::Result SettingActions::Change(GameContext& ctx, const SettingInfo& info, const std::string& value, bool save) {
	Result result;
	if (std::string blocker = Blocker(ctx, info); !blocker.empty()) {
		result.message = std::move(blocker);
		return result;
	}
	if (const std::string error = ctx.config.TryAssign(info, value, ctx.lang); !error.empty()) {
		result.message = std::string(info.name) + ": " + error + ctx.lang.Format(" (今の値 {0} のまま)", ctx.config.ValueOf(info));
		return result;
	}
	result.ok = true;
	// (スキンの設定は、設定画面に出している名前で)
	const std::string what = info.IsSkinSetting() ? info.label : info.name;
	const std::string shown = info.IsSkinSetting() ? info.ChoiceLabel(ctx.config.ValueOf(info)) : ctx.config.ValueOf(info);
	result.message = ctx.lang.Format("{0} を {1} にしました", what, shown.empty() ? ctx.lang.Tr("空") : shown);
	if (const std::string note = Apply(ctx, info); !note.empty()) { result.message += " (" + note + ")"; }
	if (save) {
		std::string notice;
		Save(ctx, notice); // (保存できなくても、できても、知らせることがあれば notice に入る)
		if (!notice.empty()) { result.message += ctx.lang.Format("。{0}", notice); }
	}
	return result;
}

std::string SettingActions::Apply(GameContext& ctx, const SettingInfo& info) {
	GameConfig& config = ctx.config;
	if (std::string_view(info.name) == "ChartCreateMode") { ctx.SetCreateMode(config.ChartCreateMode); } // (譜面エディターのためではなく、遊ぶ人が決めた)
	switch (info.effect) {
	case SettingEffect::None:
		break;
	case SettingEffect::VSync:
		// (呼ぶ側が間隔を決めるかを先に: 表示の方式は両方で決まるので、SetVSync で選び直すときに今の値を使うように)
		sys::SetCallerPaces(config.UsesFastInputPacing());
		sys::SetVSync(config.FlipWaitsVSync());
		break;
	case SettingEffect::PressTime:
		input::SetPrecisePressTime(config.JudgeByPressTime);
		break;
	case SettingEffect::WindowSize:
		sys::SetWindowSize(config.WindowSizeWidth, config.WindowSizeHeight);
		break;
	case SettingEffect::Fullscreen:
		sys::SetFullscreen(config.Fullscreen);
		break;
	case SettingEffect::MasterVolume:
		audio::SetMasterVolume255(config.MasterVolume255());
		break;
	case SettingEffect::SePlaySpeed:
		ctx.skin.ApplySePlaySpeed(config.SePlaySpeed());
		break;
	case SettingEffect::SeVolume:
		ctx.skin.SetSeVolume(config.SeVolume255());
		ctx.elements.Resources().SetSoundVolume(config.SeVolume255()); // (スキンの要素が鳴らす音: SkinSound)
		break;
	case SettingEffect::DrawRange:
		ctx.field.Initialize(ctx.skin, config);
		break;
	case SettingEffect::JudgeWindow:
		if (config.NormalizeJudgeWindows(info.name)) {
			return ctx.lang.Format("良 ≦ 可 ≦ 不可 にそろえて、JudgeGood {0} / JudgeOk {1} / JudgeBad {2} にしました",
				config.ValueOf(*GameConfig::FindSetting("JudgeGood")), config.ValueOf(*GameConfig::FindSetting("JudgeOk")),
				config.ValueOf(*GameConfig::FindSetting("JudgeBad")));
		}
		break;
	case SettingEffect::Restart:
		sys::PostNotice(ctx.lang.Format("{0} は、ゲームを再起動すると反映されます。ここを押すと再起動します (/Restart でも)", info.name), "Restart",
			sys::MessageKind::Information, std::string(RelaunchAction));
		return ctx.lang.Tr("再起動後に反映");
	case SettingEffect::Audio:
		return ReopenAudio(ctx);
	case SettingEffect::RecordFormat: {
		// (知らせるだけ: 入れ物を先に選んでから、エンコーダを選び直せるように。映像が Auto で、まだ調べていなければ、映像は見ない)
		const std::string video = VideoEncoders::PeekEncoder(config, ctx.encoders.Snapshot());
		return RecordContainers::Problem(RecordContainers::ExtensionOf(config.RecordExtension), video, AudioEncoders::NameOf(config.RecordAudioEncoder), ctx.lang);
	}
	case SettingEffect::SongFolders:
		ctx.songsReloadRequested = true; // (読み直しは SceneDirector が。読み込み中の表示を出すため)
		break;
	case SettingEffect::Skin:
		ctx.skinReloadRequested = true; // (読み直しは SceneDirector が。譜面の読み込み中は、読み終わってから)
		return ctx.lang.Tr("スキンを読み直します");
	case SettingEffect::ConsoleFont: {
		std::string used;
		if (!gfx::SetConsoleFont(config.ConsoleFont, used)) {
			return ctx.lang.Format("フォント「{0}」が見つからないので、自動で選んだフォントにしました", config.ConsoleFont);
		}
		return used.empty() ? std::string() : ctx.lang.Format("フォント: {0}", used);
	}
	case SettingEffect::Language: {
		std::string error;
		if (!ctx.lang.Load(config.Language, error)) { return error; }
		break;
	}
	}
	return "";
}

std::string SettingActions::Reload(GameContext& ctx) {
	const Localization& lang = ctx.lang;
	if (SettingsLocked(ctx)) { return lang.Tr("録画の書き出し中は設定を読み直せません"); }
	if (ctx.scene.Is(SceneId::Config)) { return lang.Tr("設定画面を閉じてから読み直してください"); }
	GameConfig loaded;
	loaded.Language = ctx.config.Language; // (書いていなければ、今の言語のまま: 初めの値は OS の言語で決めている。Application)
	KeyConfig keys;
	if (std::string problem = ctx.settings.Reload(loaded, keys, lang); !problem.empty()) { return problem; }
	std::string changed, notes;
	const auto addChanged = [&changed](std::string_view name) { changed += (changed.empty() ? "" : ", ") + std::string(name); };
	// (表の順に、変えた項目ごとに反映の処理をする: 設定画面で 1 つずつ変えたのと同じ)
	for (const SettingInfo& info : GameConfig::Settings()) {
		const std::string value = loaded.ValueOf(info);
		if (value == ctx.config.ValueOf(info)) { continue; }
		if (ctx.CreateModeForEditor() && std::string_view(info.name) == "ChartCreateMode") { continue; } // (エディターのために入れている間は、そのまま)
		if (std::string blocker = Blocker(ctx, info); !blocker.empty()) {
			notes += "\n" + blocker;
			continue;
		}
		if (std::string error = ctx.config.TryAssign(info, value, lang); !error.empty()) {
			notes += "\n" + std::string(info.name) + ": " + error;
			continue;
		}
		addChanged(info.name);
		if (const std::string note = Apply(ctx, info); !note.empty()) { notes += "\n" + std::string(info.name) + ": " + note; }
	}
	if (loaded.SkinSettings != ctx.config.SkinSettings) {
		ctx.config.SkinSettings = std::move(loaded.SkinSettings);
		ctx.skinReloadRequested = true; // (スキンの設定は load で読むので、スキンを読み直す)
		addChanged("SkinSettings");
	}
	if (!(keys == ctx.keys)) {
		ctx.keys = std::move(keys);
		addChanged("KeyConfig");
	}
	if (changed.empty()) { return lang.Format("{0} を読み直しました (変わった設定はありません)", SettingsFile::DefaultPath) + notes; }
	return lang.Format("{0} を読み直しました。変わった設定: {1}", SettingsFile::DefaultPath, changed) + notes;
}

bool SettingActions::Save(GameContext& ctx, std::string& message) {
	message.clear();
	if (SettingsLocked(ctx)) {
		// 演奏データの値になっている設定を保存しない (B-14)
		message = ctx.lang.Tr("録画の書き出し中は保存できません");
		return false;
	}
	GameConfig config = ctx.config;
	if (ctx.CreateModeForEditor()) { config.ChartCreateMode = false; } // (譜面エディターを開くために入れただけなので、残さない)
	std::string notice;
	if (ctx.settings.Save(config, ctx.keys, ctx.lang, SettingsFile::DefaultPath, &notice)) {
		message = notice;
		return true;
	}
	message = notice.empty() ? ctx.lang.Format("{0} に保存できませんでした", SettingsFile::DefaultPath) : notice;
	return false;
}

std::string SettingActions::Summary(const GameContext& ctx, const SettingInfo& info) {
	auto shown = [&ctx](const std::string& value) { return value.empty() ? ctx.lang.Tr("(空)") : value; };
	std::string text = std::string(info.name) + "  [" + ctx.lang.Tr(info.TypeName()) + "] " + info.Accepts(ctx.lang);
	if (!info.unit.empty()) { text += " (" + ctx.lang.Tr(info.unit) + ")"; }
	text += ctx.lang.Format("  今 {0}  既定 {1}", shown(ctx.config.ValueOf(info)), shown(info.DefaultValue()));
	if (info.when == SettingWhen::OutsidePlaying) { text += ctx.lang.Tr("  [演奏中は不可]"); }
	return text;
}

} // namespace tmg
