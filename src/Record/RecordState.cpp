#include "Record/RecordState.h"
#include "Config/GameConfig.h"
#include "Util/Encoding.h"
#include "Util/Localization.h"

namespace tmg {

void RecordState::FinishCapture(const Replay::Result& result, const Localization& lang) {
	if (!capturing_) { return; }
	capturing_ = false;
	capture_.result = result;
	if (!capture_.HasPlayerInput()) { return; } // 最初から最後までオート演奏 (/Record auto で書き出せる)
	capture_.chartHash = Replay::HashOf(capture_.chartPath);
	std::string error;
	if (capture_.Save(Replay::LastPath, error, lang)) {
		lastResult = lang.Tr("演奏データを保存しました (/Record で録画、/SaveReplay 名前 で残せます)");
		resultNote = lang.Tr("演奏データを保存しました   /Record: 録画   /SaveReplay 名前: 名前を付けて残す");
	}
	else {
		lastResult = error;
		resultNote = error;
	}
}

void RecordState::RequestExport(Replay replay, GameConfig& config) {
	RestoreSettings(config); // 前の書き出しで変えたままのものがあれば先に戻す
	auto change = [&](const std::string& name, const std::string& value) {
		const std::optional<std::string> old = config.ValueOf(name);
		if (!old || !config.Assign(name, value)) { return; }
		savedSettings_.emplace_back(name, *old);
	};
	// 演奏データが変えられるのは、譜面の解析と判定に効く設定 (Replay::SettingNames) だけ。
	// ほかの設定 (FfmpegPath・録画の保存先など) がファイルに書いてあっても使わない
	// (人からもらった演奏データで、起動するプログラムや書き出す場所を変えられないように)
	// (判定の幅は、演奏データに一部しか無くても、下の NormalizeJudgeWindows でほかのものも変わることがあるので、全部覚えておく)
	for (const std::string name : { "JudgeGood", "JudgeOk", "JudgeBad" }) {
		if (const std::optional<std::string> old = config.ValueOf(name)) { savedSettings_.emplace_back(name, *old); }
	}
	for (const auto& [name, value] : replay.settings) {
		if (Replay::IsSettingName(name)) { change(name, value); }
	}
	change("ChartCreateMode", "false"); // 書き出しは譜面制作モードにしない
	config.NormalizeJudgeWindows();

	reload_ = Reload{ replay.chartPath, replay.fromDrag, replay.course, replay.seed };
	exportReplay_ = std::move(replay);
}

std::optional<Replay> RecordState::TakeExport(const std::string& chartPath, unsigned int seed) {
	std::optional<Replay> replay = std::exchange(exportReplay_, std::nullopt);
	if (replay && (replay->chartPath != chartPath || replay->seed != seed)) { return std::nullopt; }
	return replay;
}

bool RecordState::RestoreSettings(GameConfig& config) {
	if (savedSettings_.empty()) { return false; }
	// 変えた順の逆に戻す
	for (auto it = savedSettings_.rbegin(); it != savedSettings_.rend(); ++it) { config.Assign(it->first, it->second); }
	savedSettings_.clear();
	exportReplay_.reset();
	reload_.reset();
	return true;
}

} // namespace tmg
