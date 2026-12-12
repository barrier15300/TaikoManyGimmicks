#pragma once
#include "Platform.h"
#include "Config/GameConfig.h"

namespace tmg {

class GameContext;

// 設定 (GameConfig::Settings() の表の項目) を変える・反映する・保存する処理。
// 設定画面 (ConfigScene) と「/」コマンド (CommandConsole) で同じものを使う
class SettingActions {
public:
	SettingActions() = delete;

	class Result {
	public:
		bool ok = false;
		std::string message; // 表示する文
	};

	// 演奏データの書き出しのために設定を一時的に変えている間か (この間は設定を変えない・保存しない)
	static bool SettingsLocked(const GameContext& ctx);
	// 今その項目を変えられないなら理由、変えられるなら空
	static std::string Blocker(const GameContext& ctx, const SettingInfo& info);
	// 項目を value にする。検証 → 反映の処理 (描画範囲の作り直し・判定の幅をそろえるなど) → save なら config.json に保存
	static Result Change(GameContext& ctx, const SettingInfo& info, const std::string& value, bool save);
	// 反映の処理だけを行う。判定の幅をそろえて、ほかの項目も変えたなら、その説明を返す
	static std::string Apply(GameContext& ctx, const SettingInfo& info);
	// config.json を読み直して、今の設定と違う項目 (キー設定・スキンの設定も) を反映する。知らせる文を返す。
	// 読めないところがあれば何も変えない (書き間違いより後ろの項目が既定値に戻らないように)。演奏中は変えられない項目は今の値のまま
	static std::string Reload(GameContext& ctx);
	// 今の設定とキー設定を config.json に保存する。知らせること (失敗・元のファイルの写しを残したなど) があれば message に入れる
	static bool Save(GameContext& ctx, std::string& message);

	// 再起動が要る設定を変えたときの知らせの action (押すと再起動する: SceneDirector::RunNoticeAction)
	static inline constexpr std::string_view RelaunchAction = "relaunch";

	// 項目の説明 1 行: "JudgeGood  [小数] 0 以上の小数 (ms)  今 25  既定 25"
	static std::string Summary(const GameContext& ctx, const SettingInfo& info);
};

} // namespace tmg
