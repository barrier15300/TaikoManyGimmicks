#pragma once
#include "Platform.h"
#include "Chart/GameEnvironment.h"
#include <nlohmann/json_fwd.hpp>

namespace tmg {

class SettingInfo;
class Localization;

// 設定 (config.json の "Config"。旧 config.ini。旧 FileLoad の config.ini 部分)
// メンバ名は設定の名前と同じにしてある。ファイルの読み書きは SettingsFile
// 各項目の型・範囲・説明・既定値・反映の処理は Settings() の表 (SettingInfo) にまとめてある。
// 設定画面 (ConfigScene) と「/」コマンド (CommandConsole) は、どちらもこの表を使う
class GameConfig {
public:
	// ---- ゲーム内コンフィグ画面からも変更できる項目 ----
	bool AutoPlayFlag = false;
	double ConstantSCROLL = 0;
	double ConstantBPM = 0;
	double AddSCROLL = 1;
	bool FrameCountTimer = false; // 描画の時刻をフレーム数から求める (旧 StableVSyncFlag)
	double JudgeGood = 25;
	double JudgeOk = 75;
	double JudgeBad = 100;
	bool JudgeByPressTime = true; // 太鼓の打面を、押した時刻で判定する (false なら、押したことに気づいたゲーム処理の時刻。PlayingScene::StepPlay)
	double JudgeOffset = 0;     // ノーツの表示のずれ (ms。正の値でノーツが早く判定枠に着くように描く。判定は変えない。PlayingRenderer::NoteClock)
	double SongPlaySpeed = 1;
	double SongBlankTime = 0;
	double SongOffset = 0;
	int MasterVolume = 100; // 鳴らす音ぜんぶに掛ける音量 (曲・効果音の音量に、さらに掛ける。録画した動画の音には掛けない)
	int SongVolume = 100;
	int SEVolume = 100;
	// 全体の音量 (0..255。audio::SetMasterVolume255 に渡す値)
	int MasterVolume255() const { return (int)(255 * (MasterVolume / 100.)); }
	// 効果音の音量 (0..255。Skin::SetSeVolume に渡す値)。chartPercent: 譜面が決めた音量 (SEVOL・#CHANGESEVOL。百分率)
	int SeVolume255(double chartPercent = 100) const {
		const double volume = 255 * (chartPercent / 100) * (SEVolume / 100.);
		return (int)(std::isfinite(volume) ? std::clamp(volume, 0.0, 255.0) : 255 * (SEVolume / 100.));
	}
	// SongFolders を ; で区切ったフォルダ (前後の空白と空の項目は除く。書いた順、同じものは 1 つに)
	std::vector<std::filesystem::path> SongFolderPaths() const;
	std::string AudioDriver = "Auto"; // 音を出す仕組み (SDL のオーディオドライバ。Auto なら SDL の既定。変えたら音の出力を開き直す)
	int AudioBufferFrames = 0;        // 音のバッファの大きさ (48kHz でのフレーム数。0 なら自動: 512 (LowLatencyAudio なら 144)、WSL では 2048。変えたら音の出力を開き直す)
	bool LowLatencyAudio = false;     // 音の遅れを減らす (sys::WindowSettings::lowLatencyAudio。変えたら音の出力を開き直す)
	double SongSyncThreshold = 10; // 曲の再生位置と演奏の時計がこれ (実時間 ms) 以上ずれたら曲の位置を合わせる (0 以下で合わせない)
	bool ChartHeaderSound = true;
	bool SEFollowPlaySpeed = true; // 効果音 (ドン・カッ・風船) も SongPlaySpeed の速さ (音の高さ) で鳴らす
	// 再現する演奏環境 (旧 TaikojiroEnvironmentFlag。true は Taikojiro、false は Default (再現しない) にあたる)
	//   Taikojiro: .tja で BPMCHANGE による判定位置のズレ・秒数 (OFFSET・DELAY・時刻) は小数点以下 3 桁 (1ms) まで (TjaChartParser)
	// 譜面のフォルダ (か上のフォルダ) の genre.ini に EnvironmentMode があれば、そちらを使う (ChartSetup::EnvironmentFor。読んだ譜面のものは ChartData::Environment)
	GameEnvironment EnvironmentMode = GameEnvironment::None;
	double DrawRangeWidth = 800;   // 動くものを描く範囲 (画面の中心から左右 ±px。スキンのエミュレート解像度の px (Skin::ChartScale 倍して使う)。旧 DrawingOperationRangeWidth)
	double DrawRangeHeight = 800;  // 同じく上下 (旧 DrawingOperationRangeHeight)
	double RandomRate = 0;         // ドンとカを入れ替える確率 (0〜100%)
	double RollSpeed = 20;
	// メニュー (選曲画面・設定画面) でキーを押し続けたときのくり返し (ms): 押してからくり返し始めるまで (DAS) と、くり返す間隔 (ARR)
	double KeyRepeatDelay = 350;
	double KeyRepeatInterval = 60;
	double KeyRepeatDelaySeconds() const { return KeyRepeatDelay / 1000; }
	double KeyRepeatIntervalSeconds() const { return KeyRepeatInterval / 1000; }
	bool ChartCreateMode = false;
	bool GridScreen = false;
	bool DebugScreen = false;
	bool DebugBound = false;   // ノーツ・小節線の当たり枠 (Bound) を描く (DebugScreen とは別に切り替える)
	bool DebugCullCheck = false; // カリングの自己確認 (候補から漏れたのに描かれるノーツを数えて CullCheck.log に書く。重い)

	// ---- config.json でのみ変更できる項目 ----
	std::string SkinFolderName = "Default";
	// 隠すスキンの要素 ("スキンのフォルダ|画面|要素" を ; で区切る。例: "Default|Playing|Elements/score.lua")。
	// スキンごとに覚える。設定画面では、要素ごとに選んで切り替える
	std::string HiddenSkinElements;
	// 譜面を読み込むフォルダ (; で区切って複数。相対パスは作業フォルダから。SongFolderPaths)
	std::string SongFolders = "Songs";
	std::string YtDlpPath = "yt-dlp";   // WAVEURL: の音源を取得する yt-dlp ("yt-dlp" なら PATH から探す)
	std::string FfmpegPath = "";        // 録画と yt-dlp が使う ffmpeg (exe かそのフォルダ。空なら録画は PATH の ffmpeg、yt-dlp は自分で探す)
	bool CheckUpdates = true;           // 起動したときに、新しい版が出ていないかを確かめる (App/Updater)
	// ---- 録画 (/ Record。RecordSession 参照) ----
	std::string RecordFolder = "Recordings";                            // 保存先 (作業フォルダからの相対パスでよい)
	int RecordFps = 60;                                                 // 動画のフレームレート
	std::string RecordEncoder = "Auto";                                 // 映像のエンコーダ (ffmpeg の -c:v。Auto ならこの環境で使える速いもの。Record/VideoEncoders)
	std::string RecordEncoderArgs = "Auto";                             // 映像のエンコーダに渡す引数 (Auto ならエンコーダのおすすめ)
	std::string RecordAudioEncoder = "aac";                             // 音声のエンコーダ (ffmpeg の -c:a)
	std::string RecordAudioArgs = "-b:a 192k";                          // 音声のエンコーダに渡す引数
	std::string RecordExtension = "mp4";                                // 動画の拡張子 (コンテナ)
	// 録画中の画面のプレビュー: 0 出さない (進み具合だけ) / 1 控えめ (更新を減らし、暗くして、前の画とゆっくり混ぜる。点滅を抑える) / 2 普通 (描いたフレームをそのまま)
	// (書き出しは実時間より速いので、そのまま出すと色の変化が詰まって激しく点滅する。録画される動画は変わらない)
	int RecordPreview = 1;
	bool WaitVSyncFlag = true;
	// 高速入力 (WaitVSyncFlag と併用):
	//   true なら VSync 待ちをせずに、キーなどが来るたび (来なければ約 2ms ごと) にロジックを回し、描画だけを 1 フレームに 1 回挟む
	//   (描く時刻は、画面の垂直同期の時刻を測って決める。測れるのは Windows だけなので、ほかの OS では既定で切にする)
#ifdef _WIN32
	bool FastInput = true;
#else
	bool FastInput = false;
#endif
	// VSync の合図から何フレーム分 (0..1) 遅らせて描画するか
	double FastDrawRate = 0.5;
	int WindowSizeWidth = 1280;
	int WindowSizeHeight = 720;
	std::string RenderDriver = "Auto"; // 描画エンジン (SDL_GPU のドライバ。Auto なら SDL が選ぶ。再起動後に反映)
	bool Fullscreen = false;                                            // フルスクリーン (画面の解像度のまま、画面いっぱいに映す。ショートカット ToggleFullscreen (F11) でも切り替える)
	bool UseChartSkin = true;                                           // 譜面が決めたスキン (SKIN:) を、その譜面の演奏の間だけ使う
	double ConfigGuiScale = 0;                                          // 設定画面の大きさ (倍。0 なら自動: ウィンドウの高さ 720 px で 1 倍)
	// デバッグ表示・コマンドコンソールのフォント (空なら自動で等幅のフォント。フォントの名前か、ファイルのパス。gfx::SetConsoleFont)
	std::string ConsoleFont = "";
	// 譜面エディターの文字のフォント (空なら既定のフォント。フォントの名前か、ファイルのパス。ui::SetEditorFont) と大きさ (px)
	std::string EditorFont = "";
	int EditorFontSize = 16;
	int EditorTextFontSize = 0; // 譜面エディターのテキストの文字の大きさ (px。0 なら EditorFontSize と同じ)
	// 画面に出す言葉 (Languages/<この名前>.json。ja は日本語で、ファイルが無くてもよい)
	std::string Language = "en"; // (初めて起動したときは、OS の言語から決める: Application::Initialize)
	// ノーツをスクロール枠 (レーン) の外にも描くか (false ならスクロール枠で切る)
	bool ScrollFieldExtension = true;

	// 設定の表 (並びは config.json に書き出す順)
	static const std::vector<SettingInfo>& Settings();
	// 名前 (大文字小文字は区別する) で表の項目を探す。無ければ nullptr
	static const SettingInfo* FindSetting(std::string_view name);

	// config.json の "Config" を読む。知らない名前・型の違う値・無効な値は読まない (その項目は今の値のまま)。
	// problems があれば、読まなかった項目ごとに理由を足す
	// (lang: problems の文の訳)
	void FromJson(const nlohmann::ordered_json& object, const Localization& lang, std::vector<std::string>* problems = nullptr);
	// 今の値を config.json の "Config" の形にする (並びは Settings() の順)
	nlohmann::ordered_json ToJson() const;
	// 旧 config.ini (名前:値 の行) を読む。ファイルが無ければ false (config.json が無いときの移行に使う)
	bool LoadLegacyIni(const std::string& path);
	// 録画のエンコーダと引数が前の既定値 (libx264 と "-preset veryfast -crf 18 -pix_fmt yuv420p") のままなら、
	// 今の既定値の Auto にする (この環境で速いものを選ぶ)。FromJson・LoadLegacyIni の最後に呼ぶ
	void UpgradeRecordDefaults();

	// 名前で 1 項目を設定する。未知の名前・無効な値は false (既存値は維持する)
	bool Assign(const std::string& name, const std::string& value);
	// Assign と同じ。設定できなかったときは理由 (表示用。lang で訳す)、設定できたら空を返す
	std::string TryAssign(const SettingInfo& info, std::string_view value, const Localization& lang);
	// 判定の幅・曲の前の空白・曲のずれ (設定は ms。内部の時刻は秒なので秒にして返す)
	double JudgeGoodSec() const { return JudgeGood / 1000; }
	double JudgeOkSec() const { return JudgeOk / 1000; }
	double JudgeBadSec() const { return JudgeBad / 1000; }
	double JudgeOffsetSec() const { return JudgeOffset / 1000; }
	double SongBlankTimeSec() const { return SongBlankTime / 1000; }
	// 効果音を鳴らす速さの倍率 (SEFollowPlaySpeed が false なら 1)
	double SePlaySpeed() const { return SEFollowPlaySpeed ? SongPlaySpeed : 1; }
	double SongOffsetSec() const { return SongOffset / 1000; }
	// 項目の今の値 (Assign に渡せる文字列の形。真偽値は true/false、EnvironmentMode は名前、数は元に戻せる最短の形)。
	// 無い項目なら nullopt
	std::optional<std::string> ValueOf(const std::string& name) const;
	std::string ValueOf(const SettingInfo& info) const;

	// 隠すスキンの要素 (HiddenSkinElements): スキン skin (フォルダ名) の画面 screen (skinconfig.json の区分の名前) の element を隠すか
	bool SkinElementHidden(std::string_view skin, std::string_view screen, std::string_view element) const;
	// その要素の表示・非表示を入れ替えた HiddenSkinElements
	std::string SkinElementToggled(std::string_view skin, std::string_view screen, std::string_view element) const;
	// スキン skin の要素を全部出す HiddenSkinElements
	std::string SkinElementsShown(std::string_view skin) const;
	// スキン skin で隠している要素の数
	int HiddenSkinElementCount(std::string_view skin) const;

	// スキンの設定の値 (スキンのフォルダ名 → (項目の名前 → 値 (ValueOf の形)))。config.json の "SkinSettings"。
	// 項目はスキンが skinconfig.json の "Settings" に書く (Skin::Settings)。読み書きは、ほかの設定と同じく
	// その項目の SettingInfo (field が SkinSettingField) で ValueOf・TryAssign を使う (使えない値は既定値にする)。
	// 今は使っていないスキンの値も残す (スキンを戻したときのため)
	std::map<std::string, std::map<std::string, std::string>> SkinSettings;
	// config.json の "SkinSettings" を読む (値は文字列・真偽値・数。読めないものは problems に理由を足して読まない)
	void SkinSettingsFromJson(const nlohmann::ordered_json& object, const Localization& lang, std::vector<std::string>* problems = nullptr);
	nlohmann::ordered_json SkinSettingsToJson() const;

	// 演奏環境の名前 (設定に書く形) と、名前からの変換 (大文字小文字は区別しない。再現しない環境は旧名の None も読む)
	static const char* EnvironmentName(GameEnvironment environment);
	static std::optional<GameEnvironment> ParseEnvironment(std::string_view name);
	// 名前を変えた項目 (前の名前, 今の名前)。FindSetting は前の名前でも見つける
	static inline constexpr std::array<std::pair<std::string_view, std::string_view>, 3> RenamedSettings = { {
		{ "StableVSyncFlag", "FrameCountTimer" },
		{ "DrawingOperationRangeWidth", "DrawRangeWidth" },
		{ "DrawingOperationRangeHeight", "DrawRangeHeight" },
	} };
	// やめた項目 (config.json に書いてあっても、知らせずに読み飛ばす)
	//   SkinColor: スキンの設定 (Default の「色」) に移した
	//   HitNoteDisplay: 叩いたノーツを飛ばして見せるかは、スキンの要素 (flying_notes など) を隠して決める (設定 HiddenSkinElements)
	//   HitNoteLimit: スキンの設定 (同梱のスキンの「飛ばすノーツの数」) に移した
	static inline constexpr std::array<std::string_view, 3> RemovedSettings = { "SkinColor", "HitNoteDisplay", "HitNoteLimit" };
	// 選べる演奏環境 (設定の画面・/ コマンドの補完の並び)
	static inline constexpr std::array<GameEnvironment, 5> Environments = {
		GameEnvironment::None, GameEnvironment::Taikojiro, GameEnvironment::Taikodaijiro, GameEnvironment::TJAPlayer, GameEnvironment::OpenTaiko };

	// 曲の音量 (0..255)。chartVolume は譜面ヘッダの SONGVOL: (省略時 100)
	int SongVolume255(double chartVolume = 100) const {
		return (int)(255 * (chartVolume / 100) * (SongVolume / 100.));
	}

	// 処理を回し続け、描画だけを画面更新に合わせて挟むか
	bool UsesFastInputPacing() const { return WaitVSyncFlag && FastInput; }
	// ScreenFlip で VSync を待つか (高速入力では待たない)
	bool FlipWaitsVSync() const { return WaitVSyncFlag && !FastInput; }

	// 判定幅を Good <= Ok <= Bad に揃える。
	//   changed が空 (起動時・演奏データの書き出し): 旧 ProcessThread 冒頭の処理と同じく、Good・Ok を優先して後ろを広げる
	//   changed が JudgeGood / JudgeOk / JudgeBad: 変えた項目の値を優先して、ほかの 2 つを合わせる
	//     (例: Bad を 10 にしたら、Ok と Good も 10 以下にする)
	// ほかの項目を変えたら true
	bool NormalizeJudgeWindows(std::string_view changed = {});
};

// 設定の型
enum class SettingType {
	Bool,   // 真偽値 (true / false)
	Int,    // 整数
	Double, // 小数
	Choice, // 選択肢から選ぶ (EnvironmentMode)
	String, // 文字列
};

// 文字列の項目で、設定画面のプルダウンに出す候補
enum class SettingList {
	None,
	VideoEncoders,    // 録画の映像のエンコーダ (この環境で使えるもの。VideoEncoders)
	VideoEncoderArgs, // 録画の映像のエンコーダの引数 (Auto と、今のエンコーダのおすすめ)
	AudioEncoders,    // 録画の音声のエンコーダ (この環境の ffmpeg と、録画の拡張子で使えるもの。AudioEncoders)
	AudioEncoderArgs, // 録画の音声のエンコーダの引数 (今のエンコーダのおすすめ)
	Languages,        // 言語 (Languages フォルダにあるもの。Localization::List)
	Folders,          // フォルダの一覧 (; で区切る。SongFolders: 外す・フォルダを選んで足す・曲の一覧を読み直す)
	AudioDrivers,     // 音を出す仕組み (Auto と、この環境で選べるもの。sys::AudioDrivers)
	RenderDrivers,    // 描画エンジン (Auto と、この環境で選べるもの。sys::RenderDrivers)
	RecordContainers, // 録画の入れ物 (拡張子。RecordContainers::Candidates。今のエンコーダが入らないと分かっていれば、そのことも出す)
	Skins,            // スキン (Skins フォルダの中の、skinconfig.json のあるフォルダ。Skin::List)
	SkinElements,    // 隠すスキンの要素 (今のスキンの画面ごとの要素。選ぶと表示・非表示を入れ替える)
};

// 設定画面のページ (分類)
enum class SettingCategory {
	Game,    // ゲーム
	Judge,   // 判定
	Sound,   // 音
	Display, // 表示
	Skin,    // スキン (スキンの選び方・隠す要素と、今のスキンが skinconfig.json に書いた設定)
	Record,  // 録画
	Other,   // その他 (デバッグ・外部のツール)
	Editor,  // 譜面エディター (設定画面には出さない。エディターのプリファレンスで変える。「/」コマンドでは変えられる)
};

// いつ変えられるか
enum class SettingWhen {
	Always,         // いつでも
	OutsidePlaying, // 演奏画面以外 (演奏中に変えると譜面の読み込み結果・判定と食い違う項目)
};

// 値を変えたあとに必要な反映の処理 (App/SettingActions が行う)
enum class SettingEffect {
	None,        // 次に使うときにそのまま使われる
	VSync,       // VSync 待ちの設定をし直す
	PressTime,   // 押した時刻を正確に取るかを決め直す (input::SetPrecisePressTime)
	WindowSize,  // ウィンドウの大きさを変える
	Fullscreen,  // フルスクリーンにする・やめる
	MasterVolume, // 全体の音量を合わせる
	SePlaySpeed, // 効果音の再生速度を合わせる
	SeVolume,    // 効果音の音量を合わせる
	DrawRange,   // 描画範囲を作り直す
	JudgeWindow, // 判定の幅を Good ≦ Ok ≦ Bad にそろえる
	Restart,     // 再起動後に反映 (知らせを出し、押すとゲームを再起動する: SceneDirector)
	Audio,       // 音の出力を、今の設定 (AudioDriver・AudioBufferFrames・LowLatencyAudio) で開き直す (鳴っている音はそのまま)
	RecordFormat, // 録画の入れ物 (拡張子) に、映像・音声のエンコーダが入らないと分かっていれば知らせる (変えはしない)
	Language,    // 画面に出す言葉を読み直す (Localization)
	ConsoleFont, // デバッグ表示・コマンドコンソールのフォントを変える (gfx::SetConsoleFont)
	SongFolders, // 曲の一覧を読み直す (SceneDirector が次のゲーム処理で)
	Skin,        // スキンを読み直す (SceneDirector が次のゲーム処理で。画面の大きさも変える)
};

// スキンの設定の値の入れ先 (GameConfig::SkinSettings[skin][項目の名前])
class SkinSettingField {
public:
	std::string skin;         // スキンのフォルダ名
	std::string defaultValue; // 既定値 (ValueOf の形)
};

// 設定 1 項目の定義 (GameConfig::Settings() の表の 1 行。スキンの設定 (Skin::Settings) も同じ形にして、設定画面に出す)
class SettingInfo {
public:
	using Field = std::variant<bool GameConfig::*, int GameConfig::*, double GameConfig::*, std::string GameConfig::*, GameEnvironment GameConfig::*, SkinSettingField>;

	std::string name;        // config.json・「/」コマンドでの名前 (スキンの設定は、Lua の settings.<名前>)
	std::string label;       // 設定画面に出す短い名前 (表の項目は訳す前の文。スキンの設定は訳した文)
	std::string description; // 説明 (label と同じ)
	Field field;
	SettingType type = SettingType::Bool;
	SettingCategory category = SettingCategory::Other;
	SettingWhen when = SettingWhen::Always;
	SettingEffect effect = SettingEffect::None;
	// 数の範囲 (min・max を含む。minExclusive なら min ちょうどは含まない)
	double min = -std::numeric_limits<double>::infinity();
	double max = std::numeric_limits<double>::infinity();
	bool minExclusive = false;
	double step = 1;             // 設定画面の ←→ 1 回で変える量 (Shift で ×10、Ctrl で ×0.1 (小数のみ))
	std::string unit;            // 単位 ("ms" など。表示用)
	bool allowEmpty = false;     // 文字列: 空を受け付けるか (空のときの意味は description に書く)
	bool commandSaves = false;   // 「/」コマンドで変えたときも、すぐ config.json に保存する (設定画面では常に保存する)
	std::vector<double> presets; // 数: 設定画面のボタンですぐ設定できる値
	SettingList list = SettingList::None; // 文字列: 設定画面のプルダウンの候補 (入力欄に書くこともできる)
	std::vector<std::string> choices;      // 選択: 選べる値 (設定に書く形)
	std::vector<std::string> choiceLabels; // 選択: 選べる値の、設定画面に出す名前 (choices と同じ順。空なら値をそのまま出す)

	// スキンの設定 (Skin::Settings) か
	bool IsSkinSetting() const { return std::holds_alternative<SkinSettingField>(field); }
	// 型の名前 ("整数" など)
	const char* TypeName() const;
	// 受け付ける値の説明 ("0〜100 の整数" "true / false" "None / Taikojiro / …" "文字列 (空も可)")
	// (lang: 画面に出す言葉。型の名前 TypeName は日本語の鍵を返すので、出すときに lang.Tr を通す)
	std::string Accepts(const Localization& lang) const;
	// 選択肢 (真偽値は true / false、Choice は choices。ほかは空)
	std::vector<std::string> Choices() const;
	// 選択の値 value の、設定画面に出す名前 (choiceLabels。無ければ value)
	std::string ChoiceLabel(const std::string& value) const;
	// value を確かめて、ValueOf の形にする (真偽値は true / false、数は元に戻せる最短の形、選択は choices のどれか)。
	// 使えない値なら nullopt
	std::optional<std::string> Normalize(std::string_view value) const;
	// Normalize で使えなかったときの理由 (表示用)
	std::string RejectReason(const Localization& lang) const;
	// 既定値 (ValueOf の形)
	std::string DefaultValue() const;
	// 数が範囲内か
	bool InRange(double value) const;
};

} // namespace tmg
