#include "Scenes/ChartLoadScene.h"
#include "Util/Localization.h"
#include "Core/FixedText.h"

namespace tmg {

void ChartLoadScene::Draw() {
	drawnSinceEnter_ = true;
	const ChartData& cd = ctx_.session.chart;
	ScriptValues::Loading loading;
	loading.title = cd.NowChartConvert ? "ChartConvert..." : cd.TJAChartFlag ? "TJAChart  NowLoading..." : cd.TMGChartFlag ? "TMGChart  NowLoading..." : "Empty  NowLoading...";
	// 今何をしているか (段階・進み具合・経過時間)
	if (loader_.IsBusy()) {
		FixedText<512> status;
		loader_.StatusText(status, ctx_.lang);
		loading.status = status.c_str();
		loading.rate = loader_.Fraction();
	}
	loading.tip = TipText();
	ScreenView view;
	view.loading = &loading;
	ctx_.elements.Draw(SkinScreen::Loading, view);
}

std::string ChartLoadScene::TipText() const {
	constexpr const char* tips[12]{
		TrKey("離れたところで判定させたい？そんな時はJUDGEDELAYっていう命令文を使おう！"),
		TrKey("歌詞を表示させたい？そんな時はLYRICっていう命令文を使おう！"),
		TrKey("選曲画面で Shift+Tab を押すと、このシミュの設定をいろいろ変えられます"),
		TrKey("ノーツを斜めから飛ばしたりしてみたい？そんな時は複素数スクロールを使ってみよう！(TMG_FORMAT.md に詳しい説明あり)"),
		TrKey("ノーツの出現をやりたい？そんな時はNOTESPAWNっていう命令文を使おう！"),
		TrKey("ダミーノーツを使いたい？そんな時はDUMMYSTARTっていう命令文を使おう！"),
		TrKey("とりあえず手を洗おう！風邪予防大事だからね！"),
		TrKey("とりあえず手を洗おう！風邪予防大事だからね！"),
		TrKey("とりあえず手を洗おう！風邪予防大事だからね！"),
		TrKey("とりあえず手を洗おう！風邪予防大事だからね！"),
		TrKey("これを見ている人はいるのでしょうか？"),
		TrKey("これは豆知識ではない"),
	};
	constexpr const char* fortunes[6]{
		TrKey("今回のおみくじは...大吉！譜面制作がはかどる一日となるでしょう"),
		TrKey("今回のおみくじは...中吉！プレイが少しうまくなる一日となるでしょう"),
		TrKey("今回のおみくじは...吉！良くもないが悪くもない平和な一日となるでしょう"),
		TrKey("今回のおみくじは...小吉！もしかしたらちょっと不幸なことが起こるかもしれない一日となるでしょう"),
		TrKey("今回のおみくじは...凶！少し不幸なことが起こるかもしれない一日となるでしょう"),
		TrKey("今回のおみくじは...大凶！運勢は最悪ですが努力をすれば必ず報われる時が来る一日となるでしょう"),
	};
	return tip_ < 100 ? ctx_.lang.Format("Tips: {0}", ctx_.lang.Tr(tips[tip_ % 12])) : ctx_.lang.Tr(fortunes[tip_ - 100]);
}

} // namespace tmg
