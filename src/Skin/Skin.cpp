#include "Skin/Skin.h"
#include "Core/Dialog.h"
#include "Skin/SkinConfigReader.h"
#include "Util/Encoding.h"
#include "Util/Localization.h"

namespace tmg {

namespace {

// skinconfig.json の名前 (SoundID・SkinScreen の順)
constexpr std::array<const char*, (size_t)SoundID::SoundCount> kSoundNames = { "DON", "KA", "BALLOON" };
constexpr std::array<const char*, (size_t)SkinScreen::Count> kScreenNames = { "Title", "SongSelect", "Loading", "Playing", "Result", "Pause" };

constexpr int kMaxScreen = 16384; // 画面の大きさの上限 (px)
constexpr int kMaxBuffers = 64; // buffernum に書ける数の上限 (これより大きいと読めない値として知らせる)
// 効果音の同時に鳴らせる数: buffernum を省いた・0 のときの数と、使う数の上限 (Sound が持てる数と同じ)
constexpr int kDefaultVoices = 1;
constexpr int kMaxVoices = 32;

} // namespace

const char* Skin::ScreenName(SkinScreen screen) { return kScreenNames[(size_t)screen]; }

const SkinSetting* Skin::FindSetting(std::string_view name) const {
	const auto found = std::find_if(settings_.begin(), settings_.end(), [&](const SkinSetting& setting) { return setting.info.name == name; });
	return found != settings_.end() ? &*found : nullptr;
}

std::vector<std::string> Skin::List() {
	std::vector<std::string> names;
	std::error_code error;
	for (std::filesystem::directory_iterator it(Encoding::ToPath("Skins"), error), end; !error && it != end; it.increment(error)) {
		std::error_code ignored;
		if (!it->is_directory(ignored)) { continue; }
		const std::string name = Encoding::FromPath(it->path().filename());
		if (std::filesystem::is_regular_file(Encoding::ToPath(ConfigPathOf(name)), ignored)) { names.push_back(name); }
	}
	std::sort(names.begin(), names.end());
	return names;
}

// ------------------------------------------------------------
// 読み込み
// ------------------------------------------------------------

void Skin::LoadConfig(const std::string& skinFolderName) {
	warnings_.clear();
	const SkinConfigReader reader(lang_, ConfigPathOf(skinFolderName), warnings_);
	const auto root = reader.Parse();
	if (!root) { return; }

	loaded_ = true;
	++generation_;
	folderName_ = skinFolderName;
	static_cast<SkinMetrics&>(*this) = {};
	soundSpecs_ = {};
	elems_ = {};
	settings_.clear();

	SkinConfigReader::Fields sections = {
		{ "Info", reader.Object({ { "name", reader.Text(Name) }, { "rx", reader.Integer(ScreenX, 1, kMaxScreen) }, { "ry", reader.Integer(ScreenY, 1, kMaxScreen) },
			{ "emulate", reader.Object({ { "rx", reader.Integer(EmulateX, 1, kMaxScreen) }, { "ry", reader.Integer(EmulateY, 1, kMaxScreen) } }) } }) },
	};
	SkinConfigReader::Fields sounds;
	for (size_t i = 0; i < kSoundNames.size(); ++i) {
		SoundSpec& spec = soundSpecs_[i];
		sounds.push_back({ kSoundNames[i], reader.ObjectOr("filepath", { { "filepath", reader.Text(spec.file) }, { "buffernum", reader.Integer(spec.bufferNum, 0, kMaxBuffers) } }) });
	}
	sections.push_back({ "Sound", reader.Object(std::move(sounds)) });
	for (size_t i = 0; i < kScreenNames.size(); ++i) {
		SkinConfigReader::Fields screen = { { "elems", reader.Names(elems_[i]) } };
		if ((SkinScreen)i == SkinScreen::Playing) {
			constexpr double kMinSize = 1; // (0 だと、音符が流れない・割れない)
			screen.push_back({ "Lane", reader.Object({
				{ "x", reader.Number(Lane.x) }, { "y", reader.Number(Lane.y) },
				{ "width", reader.Number(Lane.width, kMinSize) }, { "height", reader.Number(Lane.height, kMinSize) }, { "judge", reader.Number(Lane.judge) },
			}) });
			screen.push_back({ "Note", reader.Object({ { "width", reader.Number(Note.width, kMinSize) }, { "height", reader.Number(Note.height, kMinSize) } }) });
			screen.push_back({ "Barline", reader.Object({
				{ "width", reader.Number(Barline.width, 0) }, { "height", reader.Number(Barline.height, kMinSize) }, { "branchwidth", reader.Number(Barline.branchWidth, 0) },
			}) });
		}
		sections.push_back({ kScreenNames[i], reader.Object(std::move(screen)) });
	}
	sections.push_back({ "Settings", [&](const SkinConfigReader::Json& value, const std::string& where) { SkinSetting::ReadAll(reader, value, where, skinFolderName, settings_); } });
	reader.Object(std::move(sections))(*root, "");
}

void Skin::LoadSounds(int seVolume255, bool quiet) {
	for (size_t i = 0; i < sounds_.size(); ++i) { sounds_[i] = LoadSoundData(soundSpecs_[i], seVolume255); }
	ShowWarnings(quiet);
}

void Skin::ShowWarnings(bool quiet) {
	if (warnings_.empty()) { return; }
	constexpr size_t kMaxShown = 20;
	std::string text = lang_.Tr("スキンの設定に、読めないところがありました:");
	for (size_t i = 0; i < warnings_.size() && i < kMaxShown; ++i) { text += "\n" + warnings_[i]; }
	if (warnings_.size() > kMaxShown) { text += lang_.Format("\nほか {0} 件", warnings_.size() - kMaxShown); }
	Dialog::Notify(text, "Skin", quiet);
	warnings_.clear();
}

SoundData Skin::LoadSoundData(const SoundSpec& spec, int seVolume255) const {
	SoundData item;
	if (spec.file.empty()) { return item; }
	const std::string path = ResourcePath(spec.file);
	// (演奏中に鳴らす Sound と録画 (RecordSession) が、同じ数を使う)
	const int voices = std::clamp(spec.bufferNum > 0 ? spec.bufferNum : kDefaultVoices, 1, kMaxVoices);
	item.sound = tmg::Sound::Load(path, voices);
	item.volume255 = seVolume255;
	item.sound.SetVolume255(item.volume255);
	item.frequency = item.sound.Frequency();
	item.path = path;
	item.bufferNum = voices;
	return item;
}

// ------------------------------------------------------------
// 効果音
// ------------------------------------------------------------

void Skin::PlaySe(SoundID id) const {
	// 録画の書き出し中は鳴らさずに記録する (後で動画の音声に混ぜる)
	if (seLog_ != nullptr) {
		seLog_->Add(id, Sound(id).volume255);
		return;
	}
	Sound(id).sound.PlayBack();
}

std::uint64_t Skin::ReserveSe(SoundID id, double atSec, int volume255) const {
	return seLog_ != nullptr ? 0 : Sound(id).sound.Reserve(atSec, volume255);
}

void Skin::CancelSe(SoundID id, std::uint64_t reservation) const { Sound(id).sound.CancelReserved(reservation); }

void Skin::ApplySePlaySpeed(double playSpeed) const {
	for (SoundID id : { SoundID::GAME_SOUND_DON, SoundID::GAME_SOUND_KA, SoundID::GAME_SOUND_BALLOON }) {
		Sound(id).sound.SetFrequency((int)(Sound(id).frequency * playSpeed));
	}
}

void Skin::SetSeVolume(int volume255) {
	for (SoundID id : { SoundID::GAME_SOUND_DON, SoundID::GAME_SOUND_KA, SoundID::GAME_SOUND_BALLOON }) {
		sounds_[(int)id].volume255 = volume255;
		Sound(id).sound.SetVolume255(volume255);
	}
}

} // namespace tmg
