#include "Config/GameConfig.h"
#include "Config/ConfigCommon.h"
#include "Util/NumberParse.h"
#include "Util/Encoding.h"
#include "Util/Text.h"
#include "Util/Localization.h"
#include <nlohmann/json.hpp>

namespace tmg {

namespace {

// 表の 1 行を組み立てる小物 (Def(…).Range(…).Unit(…) のように続けて書く)
class Def {
public:
	Def(const char* name, SettingInfo::Field field, SettingCategory category, const char* label, const char* description) {
		info_.name = name;
		info_.field = field;
		info_.category = category;
		info_.label = label;
		info_.description = description;
		switch (field.index()) {
		case 0: info_.type = SettingType::Bool; break;
		case 1: info_.type = SettingType::Int; break;
		case 2: info_.type = SettingType::Double; break;
		case 3: info_.type = SettingType::String; break;
		default:
			info_.type = SettingType::Choice;
			for (GameEnvironment environment : GameConfig::Environments) { info_.choices.push_back(GameConfig::EnvironmentName(environment)); }
			break;
		}
	}
	Def& Range(double min, double max) { info_.min = min; info_.max = max; return *this; }
	Def& Min(double min) { info_.min = min; return *this; }
	Def& AboveZero() { info_.min = 0; info_.minExclusive = true; return *this; }
	Def& Step(double step) { info_.step = step; return *this; }
	Def& Unit(const char* unit) { info_.unit = unit; return *this; }
	Def& OutsidePlaying() { info_.when = SettingWhen::OutsidePlaying; return *this; }
	Def& Effect(SettingEffect effect) { info_.effect = effect; return *this; }
	Def& AllowEmpty() { info_.allowEmpty = true; return *this; }
	Def& CommandSaves() { info_.commandSaves = true; return *this; }
	Def& Presets(std::initializer_list<double> values) { info_.presets = values; return *this; }
	Def& List(SettingList list) { info_.list = list; return *this; }
	operator SettingInfo() const { return info_; }

private:
	SettingInfo info_;
};

// 範囲の数を表示用の文字列にする (無限は空)
std::string Bound(double value) {
	return std::isfinite(value) ? NumberParse::ToString(value) : std::string();
}

} // namespace

// ------------------------------------------------------------
// 設定の表
// ------------------------------------------------------------

const std::vector<SettingInfo>& GameConfig::Settings() {
	using C = SettingCategory;
	using E = SettingEffect;
	using G = GameConfig;
	// 並びは config.json に書き出す順 (旧 Entries と同じ)。設定画面では分類ごとにこの順で並ぶ
	static const std::vector<SettingInfo> settings{
		Def("AutoPlayFlag", &G::AutoPlayFlag, C::Game, "オート演奏", "オート演奏にするかどうか"),
		Def("SkinFolderName", &G::SkinFolderName, C::Skin, "スキン", "使うスキンのフォルダ名 (Skins フォルダの中)。変えるとスキンを読み直す (画面の大きさ (skinconfig.json の rx・ry) も変わる)").Effect(E::Skin).List(SettingList::Skins),
		Def("UseChartSkin", &G::UseChartSkin, C::Skin, "譜面が決めたスキンを使う", "譜面に SKIN: (Skins の中のフォルダ名か、譜面に同梱したスキンのフォルダ) が書いてあれば、その譜面の読み込み・演奏・結果の間だけ、そのスキンに切り替えます (選曲画面に戻ると、設定 SkinFolderName のスキンに戻します)"),
		Def("HiddenSkinElements", &G::HiddenSkinElements, C::Skin, "隠すスキンの要素", "隠すスキンの要素 (設定画面では、今のスキンの要素を画面ごとに選んで、表示・非表示を切り替える。スキンごとに覚える。書き方は スキンのフォルダ|画面|要素 を ; で区切る)").AllowEmpty().List(SettingList::SkinElements),
		Def("SongFolders", &G::SongFolders, C::Game, "譜面のフォルダ", "譜面を読み込むフォルダ。; で区切って複数書けます (例: Songs;D:\\Charts)。相対パスはゲームのフォルダから。変えると、設定画面を閉じるときに曲の一覧を読み直します").OutsidePlaying().Effect(E::SongFolders).List(SettingList::Folders),
		Def("WaitVSyncFlag", &G::WaitVSyncFlag, C::Display, "VSync を待つ", "画面の更新 (垂直同期) に合わせて描くかどうか").Effect(E::VSync),
		Def("FastInput", &G::FastInput, C::Display, "高速入力", "WaitVSyncFlag が true のとき、画面の更新を待たずに、押したらすぐに入力と判定を処理し、描画だけを画面の更新に合わせる (Windows では既定で入。打音が早く鳴る)").Effect(E::VSync),
		Def("FastDrawRate", &G::FastDrawRate, C::Display, "描画のタイミング", "高速入力のとき、VSync の合図から何フレーム分遅らせて描くか (0〜1)").Range(0, 1).Step(0.05),
		Def("FrameCountTimer", &G::FrameCountTimer, C::Display, "フレーム数で時刻を決める", "描画の時刻を、描いたフレームの数から決めるかどうか (true で VSync のずれの分のガタつきが無くなります。旧 StableVSyncFlag)"),
		Def("WindowSizeWidth", &G::WindowSizeWidth, C::Display, "ウィンドウの幅", "ウィンドウの幅 (px)").Range(320, 16384).Step(10).Unit("px").Effect(E::WindowSize),
		Def("WindowSizeHeight", &G::WindowSizeHeight, C::Display, "ウィンドウの高さ", "ウィンドウの高さ (px)").Range(180, 16384).Step(10).Unit("px").Effect(E::WindowSize),
		Def("RenderDriver", &G::RenderDriver, C::Display, "描画エンジン", "絵を描く仕組み (SDL_GPU のドライバ。Windows なら direct3d12・vulkan、Linux なら vulkan)。Auto なら SDL が選ぶ (Windows では direct3d12)。再起動後に反映 (知らせを押すか /Restart で、ゲームを再起動します)。作れなければ Auto と同じにします").List(SettingList::RenderDrivers).Effect(E::Restart),
		Def("Fullscreen", &G::Fullscreen, C::Display, "フルスクリーン", "画面いっぱいに映す (画面の解像度は変えません。ゲームの画面は縦横比を保ち、余りは黒)。ショートカット ToggleFullscreen (既定 F11) でも切り替えられます。やめると、ウィンドウの大きさ (WindowSizeWidth・WindowSizeHeight) に戻ります").Effect(E::Fullscreen),
		Def("ConfigGuiScale", &G::ConfigGuiScale, C::Display, "設定画面の大きさ", "設定画面の文字や枠の大きさ (倍)。0 なら自動 (ウィンドウの高さ 720 px で 1 倍、1080 px で 1.5 倍)。設定画面は、スキンの解像度ではなく、ウィンドウの大きさの解像度で出ます。ウィンドウに収まらないほど大きくはしません (0.5 倍から、配置が 960 × 540 に収まるところまで)").Range(0, 4).Step(0.1).Unit("倍").Presets({ 0, 1, 1.5, 2 }),
		Def("ConsoleFont", &G::ConsoleFont, C::Display, "コンソールのフォント", "デバッグ表示とコマンドコンソールのフォント。フォントの名前 (Consolas・BIZ UDゴシック など) か、フォントファイルのパス。空なら等幅のフォントを自動で選びます (Cascadia Mono・Consolas など)。日本語の無いフォントでも、日本語は今までのフォントで出ます").AllowEmpty().Effect(E::ConsoleFont),
		Def("EditorFont", &G::EditorFont, C::Editor, "譜面エディターのフォント", "譜面エディターの文字のフォント。フォントの名前 (Consolas・BIZ UDゴシック など) か、フォントファイルのパス。空なら既定のフォント (日本語の出るもの)。指定したフォントに無い文字 (日本語など) は既定のフォントで出ます。エディターを開いていれば、すぐ反映します").AllowEmpty(),
		Def("EditorFontSize", &G::EditorFontSize, C::Editor, "譜面エディターの文字の大きさ", "譜面エディターの文字の大きさ (px)。エディターを開いていれば、すぐ反映します").Range(8, 48).Step(1).Unit("px"),
		Def("EditorTextFontSize", &G::EditorTextFontSize, C::Editor, "譜面エディターのテキストの文字の大きさ", "譜面エディターのテキスト (譜面の文) の文字の大きさ (px)。0 なら EditorFontSize と同じ").Range(0, 64).Step(1).Unit("px"),
		Def("Language", &G::Language, C::Display, "言語", "画面に出す言葉 (Languages フォルダにあるもの。ja は日本語、en は英語。訳が無い文は日本語で出ます)").List(SettingList::Languages).Effect(E::Language).CommandSaves(),
		Def("ScrollFieldExtension", &G::ScrollFieldExtension, C::Display, "レーンの外にも描く", "ノーツ・小節線をスクロール枠 (レーン) の外にも描くかどうか (false ならスクロール枠で切ります)"),
		Def("ConstantSCROLL", &G::ConstantSCROLL, C::Game, "固定スクロール", "譜面の固定スクロール倍率 (0 以外にすると譜面の #SCROLL は無視されます)").Step(0.1).OutsidePlaying(),
		Def("ConstantBPM", &G::ConstantBPM, C::Game, "固定 BPM", "流れる速さに使う BPM を、この値に固定します (0 なら固定しない)。音符の時刻は変わりません").Step(1).OutsidePlaying(),
		Def("AddSCROLL", &G::AddSCROLL, C::Game, "スクロールの倍率", "譜面のスクロールに掛ける倍率").Step(0.1).OutsidePlaying(),
		Def("JudgeGood", &G::JudgeGood, C::Judge, "良の判定幅", "良の判定の幅 (±ms)。常に 良 ≦ 可 ≦ 不可 にそろえます。演奏中は変えられません").Min(0).Unit("ms").OutsidePlaying().Effect(E::JudgeWindow),
		Def("JudgeOk", &G::JudgeOk, C::Judge, "可の判定幅", "可の判定の幅 (±ms)。常に 良 ≦ 可 ≦ 不可 にそろえます。演奏中は変えられません").Min(0).Unit("ms").OutsidePlaying().Effect(E::JudgeWindow),
		Def("JudgeBad", &G::JudgeBad, C::Judge, "不可の判定幅", "不可の判定の幅 (±ms)。常に 良 ≦ 可 ≦ 不可 にそろえます。演奏中は変えられません").Min(0).Unit("ms").OutsidePlaying().Effect(E::JudgeWindow),
		Def("JudgeByPressTime", &G::JudgeByPressTime, C::Judge, "押した時刻で判定", "太鼓のキーを、押した瞬間の時刻で判定するかどうか。切ると、押したことにゲームが気づいた時刻で判定します (画面の更新や描く処理を待つ分、遅くなります)").Effect(E::PressTime),
		Def("JudgeOffset", &G::JudgeOffset, C::Judge, "ノーツの表示のずれ", "ノーツの表示のずれ (ms)。正の値なら、ノーツがその分だけ早く判定枠に着くように表示します (判定の時刻は変わりません)").Unit("ms"),
		Def("SongPlaySpeed", &G::SongPlaySpeed, C::Game, "再生速度", "曲を再生する速度の倍率 (0 より大きい値)").AboveZero().Step(0.1).Unit("倍").OutsidePlaying().Effect(E::SePlaySpeed),
		Def("SongBlankTime", &G::SongBlankTime, C::Sound, "曲の前の空白", "曲を再生する前の空白の時間 (ms)").Step(10).Unit("ms").OutsidePlaying(),
		Def("SongOffset", &G::SongOffset, C::Sound, "曲のタイミング", "曲と譜面のずれの調整 (ms)。正の値にすると、音符と判定の時刻が、曲に対して遅くなります。録画した動画には入りません").Step(1).Unit("ms").OutsidePlaying(),
		Def("MasterVolume", &G::MasterVolume, C::Sound, "マスター音量", "ゲームの音ぜんぶの音量 (0〜100)。曲の音量と効果音の音量に、さらに掛けます。演奏中も変えられます。録画した動画の音の大きさは変わりません").Range(0, 100).Step(5).Unit("%").Effect(E::MasterVolume),
		Def("SongVolume", &G::SongVolume, C::Sound, "曲の音量", "曲の音量 (0〜100)").Range(0, 100).Step(5).Unit("%").OutsidePlaying(),
		Def("SEVolume", &G::SEVolume, C::Sound, "効果音の音量", "効果音の音量 (0〜100)").Range(0, 100).Step(5).Unit("%").OutsidePlaying().Effect(E::SeVolume),
		Def("AudioDriver", &G::AudioDriver, C::Sound, "音を出す仕組み", "音を出す仕組み (SDL のオーディオドライバ。Windows なら wasapi・directsound)。Auto なら SDL の既定 (Windows では wasapi)。変えるとすぐ、音の出力を開き直します (鳴っている音はそのまま)。開けなければ既定に戻します (ASIO は使えません)").List(SettingList::AudioDrivers).Effect(E::Audio),
		Def("AudioBufferFrames", &G::AudioBufferFrames, C::Sound, "音のバッファの大きさ", "先に用意しておく音の長さ (フレーム数。48kHz なら 480 で 10 ms)。小さいほど音の遅れが小さく、大きいほど音が途切れにくい (音がプツプツ途切れるときは大きくする)。0 なら自動 (512。WSL では 2048)。変えるとすぐ、音の出力を開き直します。音の仕組み (wasapi など) によっては、書いた大きさにならないことがあります (本当の大きさは TaikoManyGimmicks.log に出ます)").Range(0, 16384).Step(256).Presets({ 0, 512, 1024, 2048 }).Effect(E::Audio),
		Def("LowLatencyAudio", &G::LowLatencyAudio, C::Sound, "音の遅れを減らす", "叩いてから打音が鳴るまでの遅れを減らします (装置の周波数のままで、音を細かく渡します)。曲も早く鳴るようになるので、変えたら曲のタイミング (SongOffset) を合わせ直してください。音がプツプツ途切れるなら、切るか、音のバッファの大きさ (AudioBufferFrames) を大きくします。変えるとすぐ、音の出力を開き直します (音を出す仕組みが directsound のときは効きません)").Effect(E::Audio),
		Def("SongSyncThreshold", &G::SongSyncThreshold, C::Sound, "曲の位置合わせ", "曲の再生位置と演奏の時計がこの値 (ms) 以上ずれたら、曲の再生位置を合わせる (0 以下で合わせない)").Step(10).Unit("ms"),
		Def("SEFollowPlaySpeed", &G::SEFollowPlaySpeed, C::Sound, "効果音も再生速度に", "効果音 (ドン・カッ・風船) も再生速度 (SongPlaySpeed) に合わせて速く・高くするかどうか").Effect(E::SePlaySpeed),
		Def("ChartHeaderSound", &G::ChartHeaderSound, C::Sound, "譜面の音量指定", ".tja・.tmg ファイルのヘッダーにある音量の指定 (SONGVOL・SEVOL) と、.tmg の #CHANGESEVOL を使うかどうか").OutsidePlaying(),
		Def("EnvironmentMode", &G::EnvironmentMode, C::Game, "再現する環境", "再現する演奏環境 (.tja だけに効く。Default: 再現しない / Taikojiro: 太鼓さん次郎 / Taikodaijiro: 太鼓さん大次郎 / TJAPlayer: TJAPlayer3 / OpenTaiko: OpenTaiko)。譜面のフォルダの genre.ini に EnvironmentMode が書いてあれば、そちらを使います。「/」コマンドで変えてもすぐ保存します").OutsidePlaying().CommandSaves(),
		Def("DrawRangeWidth", &G::DrawRangeWidth, C::Display, "描画範囲 (横)", "動くものを描くとき、画面の中心から左右この範囲 (±px) だけを描く。px はスキンのエミュレート解像度 (ふつうは 1280 × 720) のもので、画面の大きいスキンでは、その割合で広がる (旧 DrawingOperationRangeWidth)").Min(0).Step(100).Unit("px").Effect(E::DrawRange),
		Def("DrawRangeHeight", &G::DrawRangeHeight, C::Display, "描画範囲 (縦)", "動くものを描くとき、画面の中心から上下この範囲 (±px) だけを描く。px はスキンのエミュレート解像度 (ふつうは 1280 × 720) のもので、画面の大きいスキンでは、その割合で広がる (旧 DrawingOperationRangeHeight)").Min(0).Step(100).Unit("px").Effect(E::DrawRange),
		Def("RandomRate", &G::RandomRate, C::Game, "ランダム", "譜面のドンとカッを入れ替える確率 (0〜100%)").Range(0, 100).Step(5).Unit("%").Presets({ 0, 25, 50, 100 }).OutsidePlaying(),
		Def("RollSpeed", &G::RollSpeed, C::Game, "オートの連打の速さ", "オート演奏で連打を叩く速さ (打/秒)。演奏中は変えられません").Min(0).Step(1).Unit("打/秒").OutsidePlaying(), // (途中で変えると、演奏データから書き出した動画の打数と食い違う)
		Def("KeyRepeatDelay", &G::KeyRepeatDelay, C::Game, "長押しのくり返しまで (DAS)", "選曲画面・設定画面でキーを押し続けたとき、くり返して動き始めるまでの時間 (ms)").Range(0, 2000).Step(10).Unit("ms"),
		Def("KeyRepeatInterval", &G::KeyRepeatInterval, C::Game, "長押しのくり返しの間隔 (ARR)", "選曲画面・設定画面でキーを押し続けたとき、くり返して動く間隔 (ms)。0 なら毎フレーム動きます").Range(0, 1000).Step(5).Unit("ms"),
		Def("ChartCreateMode", &G::ChartCreateMode, C::Game, "譜面制作モード", "譜面を作るためのモード。入れると、譜面が止まった状態で開きます。成績と演奏データは残りません").OutsidePlaying(),
		Def("GridScreen", &G::GridScreen, C::Other, "グリッド", "譜面制作モードのときにグリッドを表示するかどうか"),
		Def("DebugScreen", &G::DebugScreen, C::Other, "デバッグ表示", "デバッグ情報を表示するかどうか"),
		Def("DebugBound", &G::DebugBound, C::Other, "当たり枠の表示", "ノーツ・小節線の当たり枠 (Bound) を表示するかどうか"),
		Def("DebugCullCheck", &G::DebugCullCheck, C::Other, "カリングの確認", "カリングの自己確認 (描かれるのに描画候補から漏れたノーツを数えて CullCheck.log に書く。重い)"),
		Def("YtDlpPath", &G::YtDlpPath, C::Other, "yt-dlp の場所", "WAVEURL: の音源を取得する yt-dlp (exe のパス。名前だけ・空なら、ゲームのフォルダの tools にあるもの、無ければ PATH から探す)").AllowEmpty(),
		Def("CheckUpdates", &G::CheckUpdates, C::Other, "新しい版を確かめる", "起動したときに、新しい版が出ていないかを GitHub で確かめます。出ていれば画面の下に知らせ、押すと (/Update でも) ダウンロードして、ゲームを終えるときに入れ替えます (Songs・config.json・自分で入れたスキンはそのままです。前の版は Update/Previous に残します)"),
		Def("FfmpegPath", &G::FfmpegPath, C::Record, "ffmpeg の場所", "録画と yt-dlp が使う ffmpeg (exe かそのフォルダ。空なら、ゲームのフォルダの tools にあるもの。無ければ、録画は PATH の ffmpeg を使い、yt-dlp は自分で探す)").AllowEmpty(),
		Def("RecordFolder", &G::RecordFolder, C::Record, "録画の保存先", "録画の保存先フォルダ (空なら Recordings)").AllowEmpty(),
		Def("RecordFps", &G::RecordFps, C::Record, "録画のフレームレート", "録画のフレームレート (1〜240)").Range(1, 240).Step(1).Unit("fps"),
		Def("RecordPreview", &G::RecordPreview, C::Record, "録画中のプレビュー", "録画の書き出し中に画面に出す映像。0: 出さない (進み具合だけ) / 1: 控えめ (更新を 1 秒に 2 回にし、暗くして、前の画とゆっくり混ぜる。激しい点滅を防ぐ) / 2: 普通 (描いたフレームをそのまま。書き出しは速いので、色の変化が激しい譜面では強く点滅します)。録画される動画は変わりません").Range(0, 2),
		Def("RecordEncoder", &G::RecordEncoder, C::Record, "映像のエンコーダ", "録画の映像のエンコーダ (ffmpeg の -c:v。Auto (か空) なら、この環境で使えるもののうち速いもの (GPU の H.264、無ければ libx264)。▼ でこの環境で使えるものから選べます)").AllowEmpty().List(SettingList::VideoEncoders).Effect(E::RecordFormat),
		Def("RecordEncoderArgs", &G::RecordEncoderArgs, C::Record, "映像のエンコーダの引数", "録画の映像のエンコーダに渡す引数 (Auto (か空) ならエンコーダごとのおすすめ。エンコーダを ▼ で選ぶと Auto に戻します)").AllowEmpty().List(SettingList::VideoEncoderArgs),
		Def("RecordAudioEncoder", &G::RecordAudioEncoder, C::Record, "音声のエンコーダ", "録画の音声のエンコーダ (ffmpeg の -c:a。空なら aac)。▼ で、この環境の ffmpeg と録画の拡張子で使えるものから選べます (選ぶと、引数をそのエンコーダのおすすめにします)").AllowEmpty().List(SettingList::AudioEncoders).Effect(E::RecordFormat),
		Def("RecordAudioArgs", &G::RecordAudioArgs, C::Record, "音声のエンコーダの引数", "録画の音声のエンコーダに渡す引数 (空なら渡さない)。▼ で、今のエンコーダのおすすめを選べます").AllowEmpty().List(SettingList::AudioEncoderArgs),
		Def("RecordExtension", &G::RecordExtension, C::Record, "録画の拡張子", "録画の入れ物の形 (拡張子)。▼ で mp4・mkv・mov・webm から選べます (ほかの拡張子も書けます。空なら mp4)。今の映像・音声のエンコーダを入れられないと分かっているものには、そのことを出します").AllowEmpty().List(SettingList::RecordContainers).Effect(E::RecordFormat),
	};
	return settings;
}

const SettingInfo* GameConfig::FindSetting(std::string_view name) {
	for (const SettingInfo& info : Settings()) {
		if (name == info.name) { return &info; }
	}
	// 名前を変えた項目は、前の名前でも読み書きできる (前の config.json・config.ini・演奏データ・/ コマンド)
	for (const auto& [oldName, newName] : RenamedSettings) {
		if (name == oldName) { return FindSetting(newName); }
	}
	return nullptr;
}

std::vector<std::filesystem::path> GameConfig::SongFolderPaths() const {
	std::vector<std::filesystem::path> folders;
	size_t start = 0;
	while (start <= SongFolders.size()) {
		const size_t end = SongFolders.find(';', start);
		const std::string item(Text::TrimView(std::string_view(SongFolders).substr(start, end == std::string::npos ? std::string::npos : end - start)));
		if (!item.empty()) {
			const std::filesystem::path path = Encoding::ToPath(item);
			if (std::find(folders.begin(), folders.end(), path) == folders.end()) { folders.push_back(path); }
		}
		if (end == std::string::npos) { break; }
		start = end + 1;
	}
	return folders;
}

namespace {

// HiddenSkinElements の 1 つ ("スキンのフォルダ|画面|要素")
std::string SkinElementEntry(std::string_view skin, std::string_view screen, std::string_view element) {
	return std::string(skin) + "|" + std::string(screen) + "|" + std::string(element);
}

// HiddenSkinElements を ; で区切ったもの (前後の空白と空の項目は除く)
std::vector<std::string> SkinElementEntries(std::string_view list) {
	std::vector<std::string> entries;
	size_t start = 0;
	while (start <= list.size()) {
		const size_t end = list.find(';', start);
		const std::string_view item = Text::TrimView(list.substr(start, end == std::string_view::npos ? std::string_view::npos : end - start));
		if (!item.empty()) { entries.emplace_back(item); }
		if (end == std::string_view::npos) { break; }
		start = end + 1;
	}
	return entries;
}

// 項目の要素の名前から、拡張子 (.lua・.wasm) を除いたもの (スキンが要素を Lua と WebAssembly で入れ替えても、隠したままにするため)
std::string_view WithoutElementExtension(std::string_view entry) {
	for (const std::string_view extension : { std::string_view(".lua"), std::string_view(".wasm") }) {
		if (entry.ends_with(extension)) { return entry.substr(0, entry.size() - extension.size()); }
	}
	return entry;
}

// entries の中の、entry と同じ要素の項目 (拡張子は見ない)
std::vector<std::string>::const_iterator FindSkinElementEntry(const std::vector<std::string>& entries, std::string_view entry) {
	return std::find_if(entries.begin(), entries.end(), [&](const std::string& item) { return WithoutElementExtension(item) == WithoutElementExtension(entry); });
}

std::string JoinSkinElementEntries(const std::vector<std::string>& entries) {
	std::string joined;
	for (const std::string& entry : entries) { joined += (joined.empty() ? "" : ";") + entry; }
	return joined;
}

} // namespace

bool GameConfig::SkinElementHidden(std::string_view skin, std::string_view screen, std::string_view element) const {
	const std::vector<std::string> entries = SkinElementEntries(HiddenSkinElements);
	return FindSkinElementEntry(entries, SkinElementEntry(skin, screen, element)) != entries.end();
}

std::string GameConfig::SkinElementToggled(std::string_view skin, std::string_view screen, std::string_view element) const {
	std::vector<std::string> entries = SkinElementEntries(HiddenSkinElements);
	const std::string entry = SkinElementEntry(skin, screen, element);
	const auto found = FindSkinElementEntry(entries, entry);
	if (found != entries.end()) { entries.erase(found); }
	// (項目は ; で区切って覚えるので、名前に ; があるものは覚えられない: 足すと、消せない壊れた項目が増えていく)
	else if (entry.find(';') == std::string::npos) { entries.push_back(entry); }
	return JoinSkinElementEntries(entries);
}

std::string GameConfig::SkinElementsShown(std::string_view skin) const {
	std::vector<std::string> entries = SkinElementEntries(HiddenSkinElements);
	const std::string prefix = std::string(skin) + "|";
	std::erase_if(entries, [&](const std::string& entry) { return entry.starts_with(prefix); });
	return JoinSkinElementEntries(entries);
}

int GameConfig::HiddenSkinElementCount(std::string_view skin) const {
	const std::string prefix = std::string(skin) + "|";
	const std::vector<std::string> entries = SkinElementEntries(HiddenSkinElements);
	return (int)std::count_if(entries.begin(), entries.end(), [&](const std::string& entry) { return entry.starts_with(prefix); });
}

void GameConfig::SkinSettingsFromJson(const nlohmann::ordered_json& object, const Localization& lang, std::vector<std::string>* problems) {
	auto report = [&](const std::string& text) { if (problems != nullptr) { problems->push_back(text); } };
	if (!object.is_object()) {
		report(lang.Tr("\"SkinSettings\" がオブジェクト ({ … }) ではありません"));
		return;
	}
	// (項目の型はスキンを読むまで分からないので、ここでは文字列にして覚えるだけ。使えない値は ValueOf が既定値にする)
	for (const auto& [skin, values] : object.items()) {
		if (!values.is_object()) {
			report(lang.Format("{0}: スキンごとに {{ \"名前\": 値, … }} で書いてください", "SkinSettings." + skin));
			continue;
		}
		for (const auto& [name, value] : values.items()) {
			std::string text;
			if (value.is_string()) { text = value.get<std::string>(); }
			else if (value.is_boolean()) { text = value.get<bool>() ? "true" : "false"; }
			else if (value.is_number_integer()) { text = value.is_number_unsigned() ? NumberParse::ToString(value.get<std::uint64_t>()) : NumberParse::ToString(value.get<std::int64_t>()); }
			else if (value.is_number_float()) { text = NumberParse::ToString(value.get<double>()); }
			else {
				report(lang.Format("{0}: 値 {1} は使えません (文字列・真偽値・数で書いてください)", "SkinSettings." + skin + "." + name, ConfigCommon::ShownJson(value)));
				continue;
			}
			SkinSettings[skin][name] = text;
		}
	}
}

nlohmann::ordered_json GameConfig::SkinSettingsToJson() const {
	nlohmann::ordered_json object = nlohmann::ordered_json::object();
	for (const auto& [skin, values] : SkinSettings) {
		for (const auto& [name, value] : values) { object[skin][name] = value; }
	}
	return object;
}

// ------------------------------------------------------------
// SettingInfo
// ------------------------------------------------------------

const char* SettingInfo::TypeName() const {
	switch (type) {
	case SettingType::Bool:   return TrKey("真偽");
	case SettingType::Int:    return TrKey("整数");
	case SettingType::Double: return TrKey("小数");
	case SettingType::Choice: return TrKey("選択");
	case SettingType::String: return TrKey("文字列");
	}
	return "";
}

std::string SettingInfo::Accepts(const Localization& lang) const {
	switch (type) {
	case SettingType::Bool:
		return "true / false";
	case SettingType::Choice: {
		std::string text;
		for (const auto& choice : Choices()) { text += (text.empty() ? "" : " / ") + choice; }
		return text;
	}
	case SettingType::String:
		return lang.Tr(allowEmpty ? "文字列 (空も可)" : "文字列 (空は不可)");
	case SettingType::Int:
	case SettingType::Double: {
		const std::string kind = lang.Tr(type == SettingType::Int ? "整数" : "小数");
		const std::string low = Bound(min);
		const std::string high = Bound(max);
		if (!low.empty() && !high.empty()) { return lang.Format("{0}〜{1} の{2}", low, high, kind); }
		if (!low.empty()) { return lang.Format(minExclusive ? "{0} より大きい{1}" : "{0} 以上の{1}", low, kind); }
		if (!high.empty()) { return lang.Format("{0} 以下の{1}", high, kind); }
		return kind;
	}
	}
	return "";
}

std::vector<std::string> SettingInfo::Choices() const {
	if (type == SettingType::Bool) { return { "true", "false" }; }
	if (type == SettingType::Choice) { return choices; }
	return {};
}

std::string SettingInfo::ChoiceLabel(const std::string& value) const {
	const auto found = std::find(choices.begin(), choices.end(), value);
	const size_t index = (size_t)(found - choices.begin());
	return found != choices.end() && index < choiceLabels.size() && !choiceLabels[index].empty() ? choiceLabels[index] : value;
}

std::optional<std::string> SettingInfo::Normalize(std::string_view value) const {
	switch (type) {
	case SettingType::Bool:
		if (const auto parsed = Text::ParseBool(Text::TrimView(value), true, true)) { return std::string(*parsed ? "true" : "false"); }
		return std::nullopt;
	case SettingType::Int: {
		int parsed = 0;
		if (NumberParse::TryInt(value, parsed) && InRange(parsed)) { return NumberParse::ToString(parsed); }
		return std::nullopt;
	}
	case SettingType::Double: {
		double parsed = 0;
		if (NumberParse::TryDouble(value, parsed) && InRange(parsed)) { return NumberParse::ToString(parsed); } // 元の値に戻せる最短の形
		return std::nullopt;
	}
	case SettingType::Choice: {
		// (同じものが無ければ、大文字小文字を区別せずに探す。書く形は choices のとおり)
		const std::string_view trimmed = Text::TrimView(value);
		for (const std::string& choice : choices) {
			if (trimmed == choice) { return choice; }
		}
		for (const std::string& choice : choices) {
			if (Text::EqualsIgnoreCase(trimmed, choice)) { return choice; }
		}
		return std::nullopt;
	}
	case SettingType::String:
		if (value.empty() && !allowEmpty) { return std::nullopt; }
		return std::string(value);
	}
	return std::nullopt;
}

std::string SettingInfo::RejectReason(const Localization& lang) const {
	switch (type) {
	case SettingType::Bool:   return lang.Tr("true か false を指定してください");
	case SettingType::Int:
	case SettingType::Double: return lang.Format("{0}を指定してください", Accepts(lang));
	case SettingType::Choice: return lang.Format("{0} のどれかを指定してください", Accepts(lang));
	case SettingType::String: return lang.Tr("空にはできません");
	}
	return "";
}

std::string SettingInfo::DefaultValue() const {
	static const GameConfig defaults;
	return defaults.ValueOf(*this);
}

bool SettingInfo::InRange(double value) const {
	if (!std::isfinite(value)) { return false; }
	if (minExclusive ? value <= min : value < min) { return false; }
	return value <= max;
}

// ------------------------------------------------------------
// 読み書き
// ------------------------------------------------------------

std::string GameConfig::TryAssign(const SettingInfo& info, std::string_view value, const Localization& lang) {
	// 不正な値を受け取っても、元の値を変えない (読み込み・/ コマンド・設定画面・リプレイに共通)。
	return std::visit([&](const auto& member) -> std::string {
		using M = std::remove_cvref_t<decltype(member)>;
		if constexpr (std::is_same_v<M, SkinSettingField>) {
			const std::optional<std::string> text = info.Normalize(value);
			if (!text) { return info.RejectReason(lang); }
			SkinSettings[member.skin][info.name] = *text;
		}
		else {
			using T = std::remove_reference_t<decltype(this->*member)>;
			T& field = this->*member;
			if constexpr (std::is_same_v<T, GameEnvironment>) {
				// (前の名前 None も読む)
				const auto parsed = ParseEnvironment(Text::Trim(std::string(value)));
				if (!parsed) { return info.RejectReason(lang); }
				field = *parsed;
			}
			else {
				const std::optional<std::string> text = info.Normalize(value);
				if (!text) { return info.RejectReason(lang); }
				// (Normalize の形は、元の値に戻せる)
				if constexpr (std::is_same_v<T, bool>) { field = *text == "true"; }
				else if constexpr (std::is_same_v<T, int>) { NumberParse::TryInt(*text, field); }
				else if constexpr (std::is_same_v<T, double>) { NumberParse::TryDouble(*text, field); }
				else { field = *text; }
			}
		}
		return "";
	}, info.field);
}

bool GameConfig::Assign(const std::string& name, const std::string& value) {
	const SettingInfo* info = FindSetting(name);
	static const Localization japanese; // (理由の文は使わないので、訳さない。読むだけ)
	return info != nullptr && TryAssign(*info, value, japanese).empty();
}

std::string GameConfig::ValueOf(const SettingInfo& info) const {
	return std::visit([&](const auto& member) -> std::string {
		using M = std::remove_cvref_t<decltype(member)>;
		if constexpr (std::is_same_v<M, SkinSettingField>) {
			// (書いてある値が、今のスキンの型・選択肢・範囲で使えなければ既定値)
			if (const auto skin = SkinSettings.find(member.skin); skin != SkinSettings.end()) {
				if (const auto found = skin->second.find(info.name); found != skin->second.end()) {
					if (std::optional<std::string> text = info.Normalize(found->second)) { return *text; }
				}
			}
			return member.defaultValue;
		}
		else {
			using T = std::remove_cvref_t<decltype(this->*member)>;
			const T& field = this->*member;
			if constexpr (std::is_same_v<T, bool>) { return field ? "true" : "false"; }
			else if constexpr (std::is_same_v<T, GameEnvironment>) { return EnvironmentName(field); }
			else if constexpr (std::is_same_v<T, std::string>) { return field; }
			else { return NumberParse::ToString(field); } // 元の値に戻せる最短の形
		}
	}, info.field);
}

std::optional<std::string> GameConfig::ValueOf(const std::string& name) const {
	const SettingInfo* info = FindSetting(name);
	if (info == nullptr) { return std::nullopt; }
	return ValueOf(*info);
}

void GameConfig::FromJson(const nlohmann::ordered_json& object, const Localization& lang, std::vector<std::string>* problems) {
	auto report = [&](const std::string& text) { if (problems != nullptr) { problems->push_back(text); } };
	if (!object.is_object()) {
		report(lang.Tr("\"Config\" がオブジェクト ({ … }) ではありません"));
		return;
	}
	for (const auto& [name, value] : object.items()) {
		if (std::find(RemovedSettings.begin(), RemovedSettings.end(), name) != RemovedSettings.end()) { continue; }
		const SettingInfo* info = FindSetting(name);
		if (info == nullptr) {
			report(lang.Format("{0}: 知らない名前です", "Config." + name));
			continue;
		}
		// JSON の値を Assign と同じ文字列にして、同じ検証を通す。
		// 数の項目は数の文字列 ("30") も、真偽値の項目は 0 / 1 も受け付ける。文字列・選択の項目は文字列だけ
		std::string text;
		bool typeOk = false;
		switch (info->type) {
		case SettingType::Bool:
			if (value.is_boolean()) { text = value.get<bool>() ? "true" : "false"; typeOk = true; }
			else if (value.is_number_integer()) { text = value.dump(); typeOk = true; }
			else if (value.is_string()) { text = value.get<std::string>(); typeOk = true; }
			break;
		case SettingType::Int:
		case SettingType::Double:
			if (value.is_number_integer()) {
				text = value.is_number_unsigned() ? NumberParse::ToString(value.get<std::uint64_t>()) : NumberParse::ToString(value.get<std::int64_t>());
				typeOk = true;
			}
			else if (value.is_number_float()) { text = NumberParse::ToString(value.get<double>()); typeOk = true; }
			else if (value.is_string()) { text = value.get<std::string>(); typeOk = true; }
			break;
		case SettingType::Choice:
		case SettingType::String:
			if (value.is_string()) { text = value.get<std::string>(); typeOk = true; }
			break;
		}
		const std::string shown = ConfigCommon::ShownJson(value);
		const std::string fallback = lang.Format(" (既定値 {0} を使います)", info->DefaultValue());
		if (!typeOk) {
			report(lang.Format("{0}: 値 {1} の型が違います。{2}を書いてください", "Config." + name, shown, info->Accepts(lang)) + fallback);
			continue;
		}
		const std::string error = TryAssign(*info, text, lang);
		if (!error.empty()) { report(lang.Format("{0}: 値 {1} は使えません。{2}", "Config." + name, shown, error) + fallback); }
	}
	UpgradeRecordDefaults();
}

void GameConfig::UpgradeRecordDefaults() {
	if (RecordEncoder == "libx264" && RecordEncoderArgs == "-preset veryfast -crf 18 -pix_fmt yuv420p") {
		RecordEncoder = "Auto";
		RecordEncoderArgs = "Auto";
	}
}

nlohmann::ordered_json GameConfig::ToJson() const {
	nlohmann::ordered_json object = nlohmann::ordered_json::object();
	for (const SettingInfo& info : Settings()) {
		std::visit([&](const auto& member) {
			using M = std::remove_cvref_t<decltype(member)>;
			if constexpr (!std::is_same_v<M, SkinSettingField>) { // (スキンの設定は表に無い。SkinSettingsToJson)
				using T = std::remove_cvref_t<decltype(this->*member)>;
				if constexpr (std::is_same_v<T, GameEnvironment>) { object[info.name] = EnvironmentName(this->*member); }
				else { object[info.name] = this->*member; }
			}
		}, info.field);
	}
	return object;
}

bool GameConfig::LoadLegacyIni(const std::string& path) {
	const bool loaded = ConfigCommon::ForEachLegacyIniLine(path, [this](const std::string& name, const std::string& value) {
		if (name == "TaikojiroEnvironmentFlag") {
			// 旧名: true (1) なら Taikojiro、false (0) なら None。それ以外の値は無効 (今の値のまま)
			if (const auto flag = Text::ParseBool(value, true, true)) { EnvironmentMode = *flag ? GameEnvironment::Taikojiro : GameEnvironment::None; }
			return;
		}
		Assign(name, value);
	});
	if (!loaded) { return false; }
	UpgradeRecordDefaults();
	return true;
}

const char* GameConfig::EnvironmentName(GameEnvironment environment) {
	switch (environment) {
	case GameEnvironment::None:         return "Default";
	case GameEnvironment::Taikojiro:    return "Taikojiro";
	case GameEnvironment::Taikodaijiro: return "Taikodaijiro";
	case GameEnvironment::TJAPlayer:    return "TJAPlayer";
	case GameEnvironment::OpenTaiko:    return "OpenTaiko";
	}
	return "Default";
}

std::optional<GameEnvironment> GameConfig::ParseEnvironment(std::string_view name) {
	for (GameEnvironment environment : Environments) {
		if (Text::EqualsIgnoreCase(name, EnvironmentName(environment))) { return environment; }
	}
	if (Text::EqualsIgnoreCase(name, "None")) { return GameEnvironment::None; } // 前の名前
	return std::nullopt;
}

bool GameConfig::NormalizeJudgeWindows(std::string_view changed) {
	const double good = JudgeGood, ok = JudgeOk, bad = JudgeBad;
	if (changed == "JudgeOk") {
		JudgeGood = (std::min)(JudgeGood, JudgeOk);
		JudgeBad = (std::max)(JudgeBad, JudgeOk);
	}
	else if (changed == "JudgeBad") {
		JudgeOk = (std::min)(JudgeOk, JudgeBad);
		JudgeGood = (std::min)(JudgeGood, JudgeOk);
	}
	else {
		JudgeOk = (std::max)(JudgeOk, JudgeGood);
		JudgeBad = (std::max)(JudgeBad, JudgeOk);
	}
	return good != JudgeGood || ok != JudgeOk || bad != JudgeBad;
}

} // namespace tmg
