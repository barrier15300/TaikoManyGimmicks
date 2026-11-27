#pragma once
#include "Platform.h"
#include "Util/Localization.h"
#include "Core/FixedText.h"

namespace tmg {

// 譜面の読み込みの進み具合 (読み込み画面に表示する)
//
// 読み込み用のスレッド (ChartSource・パーサー) が書き、ゲームのスレッド (読み込み画面) が読むので、値はすべて atomic。
// パーサーは数千行ごとにしか書かないので、解析の速さにはほとんど影響しない。
class LoadProgress {
public:
	enum class Stage {
		Idle,
		ReadingFiles,    // 譜面ファイルを読んで #INCLUDE を展開している
		ReadingHeader,   // ヘッダとコースの範囲を読んでいる
		Parsing,         // 選んだコースのノーツを解析している
		Finishing,       // 解析の後処理 (風船の打数の割り当てなど)
		ConvertingChart, // .tja を .tmg に変換している
		FetchingAudio,   // WAVEURL: の音源を取得している (AudioFetcher が詳しい表示をする)
		LoadingAudio,    // 曲を読み込んでいる (Sound::LoadAsync)
	};

	void Begin(Stage stage) {
		done_ = 0;
		total_ = 0;
		stage_ = stage;
	}
	void Reset() {
		Begin(Stage::Idle);
		files_ = 0;
		lines_ = 0;
		notes_ = 0;
		cancel_ = false;
	}

	// 解析を途中で止めてほしい (ゲームのスレッドが立てる。パーサーは進み具合を書くときに見て、止まる)
	void RequestCancel() { cancel_ = true; }
	bool Canceled() const { return cancel_; }

	// ---- 書く側 ----
	void ReportFiles(int files, long long lines) {
		files_ = files;
		lines_ = lines;
	}
	void ReportParse(long long doneLines, long long totalLines, long long notes) {
		done_ = doneLines;
		total_ = totalLines;
		notes_ = notes;
	}

	// ---- 読む側 ----
	Stage GetStage() const { return stage_; }
	// 0..1 (割合が分かる段階のときだけ)
	std::optional<double> Fraction() const {
		const long long total = total_;
		if (stage_ != Stage::Parsing || total <= 0) { return std::nullopt; }
		return std::clamp((double)done_ / (double)total, 0.0, 1.0);
	}

	// 「譜面を解析中... 45% (731000 / 1623593 行, ノーツ 172000)」のような 1 行 (lang: 画面に出す言葉)
	template<size_t N>
	void Describe(FixedText<N>& text, const Localization& lang) const {
		std::string line;
		switch (stage_.load()) {
		case Stage::ReadingFiles:
			line = lang.Format("譜面ファイルを読み込み中... ({0} ファイル, {1} 行)", files_.load(), lines_.load());
			break;
		case Stage::ReadingHeader:
			line = lang.Format("ヘッダーとコースを読み取り中... ({0} ファイル, {1} 行)", files_.load(), lines_.load());
			break;
		case Stage::Parsing: {
			const long long total = total_;
			const double percent = total > 0 ? 100.0 * (double)done_ / (double)total : 0.0;
			line = lang.Format("譜面を解析中... {0}% ({1} / {2} 行, ノーツ {3})", std::format("{:.0f}", percent), done_.load(), total, notes_.load());
			break;
		}
		case Stage::Finishing:
			line = lang.Format("譜面の後処理中... (ノーツ {0})", notes_.load());
			break;
		case Stage::ConvertingChart:
			line = lang.Tr(".tja を .tmg に変換中...");
			break;
		case Stage::FetchingAudio:
			line = lang.Tr("音源を取得中 (yt-dlp)...");
			break;
		case Stage::LoadingAudio:
			line = lang.Tr("曲を読み込み中...");
			break;
		default:
			break;
		}
		text.Format("%s", line.c_str());
	}

private:
	std::atomic<Stage> stage_ = Stage::Idle;
	std::atomic<long long> done_ = 0;
	std::atomic<long long> total_ = 0;
	std::atomic<int> files_ = 0;
	std::atomic<long long> lines_ = 0;
	std::atomic<long long> notes_ = 0;
	std::atomic<bool> cancel_ = false;
};

} // namespace tmg
