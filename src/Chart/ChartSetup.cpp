#include "Chart/ChartSetup.h"
#include "Config/GameConfig.h"
#include "Skin/Skin.h"
#include "Song/AudioFetcher.h"
#include "Util/Encoding.h"

namespace tmg {

std::string ChartSetup::ReadDisplayText(std::string text, bool& dispFlag) {
	if (text.find("--") == 0) { dispFlag = false; }
	else if (text.find("++") == 0) { dispFlag = true; }
	return text.find("--") == 0 || text.find("++") == 0 ? text.replace(0, 2, "") : text;
}

void ChartSetup::ApplyHeader(ChartData& chart, const ChartInfo& info, const ChartSource& source) {
	// タイトルの "--" / "++" は .tmg のみ、サブタイトルは両方
	chart.Title = source.Format() == ChartFormat::Tmg ? ReadDisplayText(info.title, chart.TitleDispFlag) : info.title;
	chart.SubTitle = ReadDisplayText(info.subtitle, chart.SubTitleDispFlag);
	chart.SoulGainRate = info.total / 100;
}

ChartSetup::SongRequest ChartSetup::BeginSong(const GameConfig& config, ChartData& chart, const ChartInfo& info, const std::string& chartPath) {
	SongRequest request;
	// SONGVOL: が無い (または ChartHeaderSound が false) ときは 100 として扱う
	request.songVolume = config.ChartHeaderSound && info.songVolume ? config.SongVolume255(*info.songVolume) : config.SongVolume255();
	if (config.ChartHeaderSound && info.seVolume) { request.seVolume = *info.seVolume; }
	request.hasWave = !info.wave.empty() || !info.waveUrl.empty();

	// 曲の無い譜面では、前の曲 (譜面制作モードで読み直すときに引き継いだもの) を鳴らさない
	if (!request.hasWave) {
		ReleaseSong(chart);
		return request;
	}

	const std::string localPath = info.wave.empty() ? std::string() : Encoding::SiblingPath(chartPath, info.wave);
	std::error_code error;
	const bool localExists = !localPath.empty() && std::filesystem::is_regular_file(Encoding::ToPath(localPath), error);
	if (localExists || info.waveUrl.empty()) {
		ReuseOrLoadSong(chart, localPath); // (WAVE: のファイルが無いときは今までどおり読み込みに失敗して曲なし)
		return request;
	}
	// WAVE: のファイルが無く WAVEURL: がある: 取得済みならキャッシュを、まだなら取得してから読む
	if (auto cached = AudioFetcher::CachedPathFor(info.waveUrl)) {
		ReuseOrLoadSong(chart, *cached);
	}
	else {
		request.fetchUrl = info.waveUrl;
	}
	return request;
}

// 譜面制作モードで読み直すときは、前回読んだ曲と同じファイルならそのまま使う (読み直すたびに曲を読み込まない)。
// 違うファイル (別の譜面をドロップした・WAVE: を書き換えた) なら読み直す
void ChartSetup::ReuseOrLoadSong(ChartData& chart, const std::string& path) {
	if (chart.ChartCreateMode && !path.empty() && path == chart.SongPath && chart.Song.sound.IsValid()) { return; }
	ReleaseSong(chart);
	LoadSong(chart, path);
}

void ChartSetup::ReleaseSong(ChartData& chart) {
	chart.Song.sound.Reset();
	chart.SongPath.clear();
	chart.Song.frequency = 0;
}

void ChartSetup::LoadSong(ChartData& chart, const std::string& path) {
	if (path.empty()) { return; }
	chart.Song.sound = Sound::LoadAsync(path);
	chart.SongPath = path;
	chart.Song.frequency = 0; // FinishSong で決める
}

void ChartSetup::FinishSong(GameConfig& config, Skin& skin, ChartData& chart, const SongRequest& request) {
	if (chart.Song.sound.LoadFailed()) { // 曲が無い・読めない (同期読み込みで -1 だったときと同じ扱い)
		chart.Song.sound.Reset();
		chart.SongPath.clear();
	}

	chart.PlaySpeed = config.SongPlaySpeed;
	if (request.hasWave) {
		if (chart.Song.frequency == 0 && chart.Song.sound.IsValid()) { chart.Song.frequency = chart.Song.sound.Frequency(); }
		if (chart.Song.frequency > 0 && chart.Song.sound.IsValid()) {
			// 再生速度は周波数で変える。整数に丸めた周波数に合わせて、実際の再生速度 (chart.PlaySpeed) も補正する。
			// (前は設定の SongPlaySpeed を書き換えていて、読むたびに少しずつ小さくなり、その値が保存されていた)
			const int frequency = (std::max)(1, (int)(chart.Song.frequency * config.SongPlaySpeed));
			chart.PlaySpeed = (double)frequency / chart.Song.frequency;
			chart.Song.sound.SetFrequency(frequency);
		}
		skin.ApplySePlaySpeed(config.SePlaySpeed());
	}
	chart.Song.sound.SetVolume255(request.songVolume);
	chart.SongVolume255 = request.songVolume;

	// SEVOL: がない曲では前の曲の効果音音量を引き継がない。
	const double chartSe = request.seVolume.value_or(100.0);
	const double volume = 255 * (chartSe / 100) * (config.SEVolume / 100.);
	skin.SetSeVolume(std::isfinite(volume) ? (int)std::clamp(volume, 0.0, 255.0) :
		config.SeVolume255());
}

} // namespace tmg
