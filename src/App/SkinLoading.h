#pragma once
#include "Platform.h"

namespace tmg {

class GameContext;

// スキンを読み込む処理 (設定 SkinFolderName を変えたとき・読み直すショートカット・譜面が決めたスキン (SKIN:) に切り替えるとき)。
//
// 譜面が決めたスキン: 譜面の SKIN: に、Skins の中のフォルダ名か、譜面のフォルダからのパス (譜面に同梱したスキン) を書く。
// 読み込み画面に入るとき (ChartLoader::LaunchParse。読み込みのスレッドがスキンの寸法を読む前) にそのスキンへ切り替え、
// 演奏・結果の画面から出るとき (SceneDirector::EnterCurrentScene) に、設定 SkinFolderName のスキンへ戻す。
class SkinLoading {
public:
	SkinLoading() = delete;

	// スキン folder (Skins の中のフォルダ名か、フォルダのパス。Skin::FolderPathOf) を読み込む。読み込み中は画面が止まるので、先にメッセージだけ出す。
	// 画面の大きさ (skinconfig.json の rx・ry) が変わったら、ゲームの画面を作り直す (ウィンドウの大きさはそのまま。縦横比を保って映す)。
	// keepScreenSize なら画面の大きさは変えない (動画を書き出している間。書き出す動画の大きさが変わらないように)。
	// rereadAll: 変わっていないように見える画像と音も読み直す (SkinElements::Load)
	static void Load(GameContext& ctx, const std::string& folder, bool keepScreenSize, bool rereadAll = false);
	// 今読むスキン (演奏している譜面が決めたものがあればそれ、無ければ設定 SkinFolderName)
	static const std::string& Wanted(const GameContext& ctx);
	// 譜面 chartPath が決めたスキン (SKIN:)。譜面のフォルダからのパスで、skinconfig.json のあるフォルダがあればそのパス (絶対パス)、
	// 無ければ Skins の中のフォルダ名。書いていない・設定 UseChartSkin が false なら空。
	// 見つからなければ空で、problem に理由 (譜面そのものが読めないときは空のまま。読み込みのスレッドが知らせる)
	static std::string OfChart(const GameContext& ctx, const std::string& chartPath, std::string& problem);
};

} // namespace tmg
