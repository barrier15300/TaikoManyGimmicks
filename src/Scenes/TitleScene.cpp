#include "Scenes/TitleScene.h"
#include <cstdlib>
#include "Render/LabelText.h"
#include "Util/Text.h"

namespace tmg {

// ------------------------------------------------------------
// タイトル
// ------------------------------------------------------------

void TitleScene::Update() {
	if (ctx_.input.Triggered(Key::Escape)) {
		// (譜面エディターに保存していない変更があれば、終わる前に確かめる)
		if (ctx_.editor.ConfirmQuit()) { ctx_.scene.FadeTo(SceneId::End); }
		else { ctx_.input.BlockNewPresses(); }
		return;
	}
	// (テスト: TMG_TEST_CONFIG・TMG_TEST_COMMAND・TMG_TEST_OPEN_EDITOR があれば選曲画面へ。選曲画面が設定画面・エディターを開く)
	if (std::getenv("TMG_TEST_CONFIG") != nullptr || std::getenv("TMG_TEST_COMMAND") != nullptr || std::getenv("TMG_TEST_OPEN_EDITOR") != nullptr || ctx_.keys.FirstTriggered(ctx_.input, { DrumPad::LeftDon, DrumPad::RightDon })
		|| ctx_.input.Triggered(Key::Return) || ctx_.input.Triggered(Key::NumpadEnter)) {
		ctx_.skin.PlaySe(SoundID::GAME_SOUND_DON);
		ctx_.scene.FadeTo(SceneId::SongSelect);
	}
}

void TitleScene::Draw() { ctx_.elements.Draw(SkinScreen::Title); }

// ------------------------------------------------------------
// リザルト
// ------------------------------------------------------------

void ResultScene::Update() {
	if (ctx_.input.Triggered(Key::Escape)) {
		ctx_.scene.FadeTo(SceneId::SongSelect);
		return;
	}
	if (ctx_.keys.FirstTriggered(ctx_.input, { DrumPad::LeftDon, DrumPad::RightDon }) || ctx_.input.Triggered(Key::Return) || ctx_.input.Triggered(Key::NumpadEnter)) {
		ctx_.skin.PlaySe(SoundID::GAME_SOUND_DON);
		ctx_.scene.FadeTo(SceneId::SongSelect);
	}
}

void ResultScene::Draw() {
	ctx_.elements.Draw(SkinScreen::Result);

	// 演奏データを保存した・録画を書き出した (下の端に 1 行)
	if (!ctx_.record.resultNote.empty()) {
		LabelText::Draw(4, (float)(ctx_.skin.ScreenY - 20), Rgb(255, 255, 255), Rgb(0, 0, 0), 160, ctx_.record.resultNote);
	}
}

} // namespace tmg
