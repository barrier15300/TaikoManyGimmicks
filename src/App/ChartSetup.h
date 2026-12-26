#pragma once
#include "Platform.h"
#include "Chart/ChartData.h"
#include "Chart/ChartInfo.h"
#include "Chart/ChartReadOptions.h"

namespace tmg {

class GameConfig;
class Skin;

// ChartInfo (ヘッダ) の内容をゲームに反映する (.tja / .tmg 共通)
//   曲の読み込みと再生速度・曲と効果音の音量 (タイトルなど、譜面のデータに写すものは ChartHeader)。
//   設定とスキンから、譜面の読み方 (ChartReadOptions) も作る
//
// 曲は別のスレッドで読む (Sound::LoadAsync) (読み込み画面を止めないため):
//   BeginSong で読み始め → SongLoading が false になるまで待つ → FinishSong で再生速度と音量を設定する
class ChartSetup {
public:
	ChartSetup() = delete;

	// 曲を読み終えた後に設定する値 (ヘッダから)
	class SongRequest {
	public:
		bool hasWave = false;
		int songVolume = 255;                // 0..255
		std::optional<double> seVolume;      // SEVOL: (ChartHeaderSound のときだけ)
		std::string fetchUrl;                // 空でなければ、yt-dlp で取得してから LoadSong する (WAVEURL:)
	};

	// 譜面の読み方 (設定のうち読み込みが使うものと、スキンの寸法の写し)。environment: 再現環境 (これから読む譜面なら EnvironmentFor、読んである譜面なら ChartData::Environment)
	static ChartReadOptions ReadOptions(const GameConfig& config, const SkinMetrics& skin, GameEnvironment environment);
	// 譜面 path を読むときの再現環境: 譜面のフォルダか上のフォルダの genre.ini に EnvironmentMode があればそれ (一番近いもの)、無ければ設定の EnvironmentMode
	static GameEnvironment EnvironmentFor(const GameConfig& config, const std::string& path);

	// 曲 (WAVE:) を読み始める。譜面制作モードで読み直すときは前回の曲をそのまま使う
	//   WAVE: のファイルがあればそれを読む。無くて WAVEURL: があれば、キャッシュがあればそれを読み、
	//   無ければ fetchUrl を返す (取得は ChartLoader が AudioFetcher で行い、終わったら LoadSong を呼ぶ)
	// chartPath: 譜面ファイルのパス (WAVE: はここからの相対パス)
	static SongRequest BeginSong(const GameConfig& config, ChartData& chart, const ChartInfo& info, const std::string& chartPath);
	static bool SongLoading(const ChartData& chart) { return chart.Song.sound.IsLoading(); }
	// path の曲を読み始める (非同期)
	static void LoadSong(ChartData& chart, const std::string& path);
	// 前に読んだ曲 (ChartLoader が引き継いだもの) と同じファイルで、変わってもいなければそのまま使い、違えば読み直す
	static void ReuseOrLoadSong(ChartData& chart, const std::string& path);
	// 曲を外す (前の譜面の曲を鳴らさない)
	static void ReleaseSong(ChartData& chart);
	// 読み終えた曲に再生速度・音量を設定し、効果音の再生速度・音量も合わせる
	static void FinishSong(GameConfig& config, Skin& skin, ChartData& chart, const SongRequest& request);
	// 効果音 (ドン・カッ・風船) の音量を、譜面の音量 percent (百分率。SEVOL:・#CHANGESEVOL) × 設定の効果音の音量にする
	static void ApplySeVolume(const GameConfig& config, Skin& skin, double percent);
};

} // namespace tmg
