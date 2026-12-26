#include "App/ChartSetup.h"
#include "Config/GameConfig.h"
#include "Skin/Skin.h"
#include "Song/AudioFetcher.h"
#include "Song/GenreIni.h"
#include "Util/Encoding.h"

namespace tmg {

ChartReadOptions ChartSetup::ReadOptions(const GameConfig& config, const SkinMetrics& skin, GameEnvironment environment) {
	ChartReadOptions options;
	options.EnvironmentMode = environment;
	options.ConstantSCROLL = config.ConstantSCROLL;
	options.ConstantBPM = config.ConstantBPM;
	options.AddSCROLL = config.AddSCROLL;
	options.RandomRate = config.RandomRate;
	options.SongOffsetSec = config.SongOffsetSec();
	options.SongBlankTimeSec = config.SongBlankTimeSec();
	options.Metrics = skin;
	return options;
}

GameEnvironment ChartSetup::EnvironmentFor(const GameConfig& config, const std::string& path) {
	const std::filesystem::path chart = Encoding::ToPath(path);
	if (ChartFormatOf(chart) != ChartFormat::Tja) { return config.EnvironmentMode; } // (再現環境は .tja だけに効く。フォルダは見なくてよい)
	return GenreIni::EnvironmentOf(chart, config.SongFolderPaths()).value_or(config.EnvironmentMode);
}

ChartSetup::SongRequest ChartSetup::BeginSong(const GameConfig& config, ChartData& chart, const ChartInfo& info, const std::string& chartPath) {
	SongRequest request;
	// SONGVOL: が無い (または ChartHeaderSound が false) ときは 100 として扱う
	request.songVolume = config.ChartHeaderSound && info.songVolume ? config.SongVolume255(*info.songVolume) : config.SongVolume255();
	if (config.ChartHeaderSound && info.seVolume) { request.seVolume = *info.seVolume; }
	request.hasWave = !info.wave.empty() || !info.waveUrl.empty();

	// 曲の無い譜面では、前の曲 (読み直すときに引き継いだもの) を鳴らさない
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
		ReleaseSong(chart); // (取得できなかったときに、譜面制作モードで引き継いだ前の譜面の曲を鳴らさない)
		request.fetchUrl = info.waveUrl;
	}
	return request;
}

// やり直し・譜面制作モードの読み直しでは、前回読んだ曲と同じファイルならそのまま使う (読み直すたびに曲を変換しない)。
// 違うファイル (別の譜面をドロップした・WAVE: を書き換えた) か、中身が変わったファイルなら読み直す
void ChartSetup::ReuseOrLoadSong(ChartData& chart, const std::string& path) {
	if (!path.empty() && path == chart.SongPath && chart.Song.sound.IsValid() && chart.SongStamp && chart.SongStamp == FileIo::StampOf(Encoding::ToPath(path))) { return; }
	ReleaseSong(chart);
	LoadSong(chart, path);
}

void ChartSetup::ReleaseSong(ChartData& chart) {
	chart.Song.sound.Reset();
	chart.SongPath.clear();
	chart.SongStamp.reset();
	chart.Song.frequency = 0;
}

void ChartSetup::LoadSong(ChartData& chart, const std::string& path) {
	if (path.empty()) { return; }
	chart.SongStamp = FileIo::StampOf(Encoding::ToPath(path)); // (読む前に: 読んでいる間に書き換わったら、次は読み直す)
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
	}
	skin.ApplySePlaySpeed(config.SePlaySpeed()); // (曲の無い譜面でも: 演奏データの書き出しでは、演奏したときの設定に変わっている)
	chart.Song.sound.SetVolume255(request.songVolume);
	chart.SongVolume255 = request.songVolume;

	// SEVOL: がない曲では前の曲の効果音音量を引き継がない。
	chart.HeaderSeVolume = request.seVolume.value_or(100.0);
	ApplySeVolume(config, skin, chart.HeaderSeVolume);
}

void ChartSetup::ApplySeVolume(const GameConfig& config, Skin& skin, double percent) {
	const double volume = 255 * (percent / 100) * (config.SEVolume / 100.);
	skin.SetSeVolume(std::isfinite(volume) ? (int)std::clamp(volume, 0.0, 255.0) : config.SeVolume255());
}

} // namespace tmg
