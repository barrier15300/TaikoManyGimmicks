#pragma once
#include "Platform.h"
#include "Chart/ChartData.h"
#include "Chart/ChartInfo.h"

namespace tmg {

class GameConfig;
class Skin;

// ChartInfo (ヘッダ) の内容をゲームに反映する (.tja / .tmg 共通)
//   タイトル・曲の読み込みと再生速度・曲と効果音の音量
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

	// タイトル・サブタイトル
	static void ApplyHeader(ChartData& chart, const ChartInfo& info, const ChartSource& source);

	// 曲 (WAVE:) を読み始める。譜面制作モードで読み直すときは前回の曲をそのまま使う
	//   WAVE: のファイルがあればそれを読む。無くて WAVEURL: があれば、キャッシュがあればそれを読み、
	//   無ければ fetchUrl を返す (取得は ChartLoader が AudioFetcher で行い、終わったら LoadSong を呼ぶ)
	// chartPath: 譜面ファイルのパス (WAVE: はここからの相対パス)
	static SongRequest BeginSong(const GameConfig& config, ChartData& chart, const ChartInfo& info, const std::string& chartPath);
	static bool SongLoading(const ChartData& chart) { return chart.Song.sound.IsLoading(); }
	// path の曲を読み始める (非同期)
	static void LoadSong(ChartData& chart, const std::string& path);
	// 譜面制作モードで読み直すときに、前回と同じ曲のファイルならそのまま使い、違えば読み直す
	static void ReuseOrLoadSong(ChartData& chart, const std::string& path);
	// 曲を外す (前の譜面の曲を鳴らさない)
	static void ReleaseSong(ChartData& chart);
	// 読み終えた曲に再生速度・音量を設定し、効果音の再生速度・音量も合わせる
	static void FinishSong(GameConfig& config, Skin& skin, ChartData& chart, const SongRequest& request);

	// 先頭 "--" で非表示、"++" で表示 (記号は取り除く)
	static std::string ReadDisplayText(std::string text, bool& dispFlag);
};

} // namespace tmg
