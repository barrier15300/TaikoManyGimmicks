#include "Scenes/SongSelectScene.h"
#include "Core/Clock.h"
#include "Core/FixedText.h"
#include "Song/AudioFetcher.h"
#include "Song/GenreIni.h"
#include "Util/Encoding.h"
#include "Util/Text.h"

namespace tmg {

// ------------------------------------------------------------
// 入退場・並び
// ------------------------------------------------------------

void SongSelectScene::OnEnter() {
	RefreshBoxes();
	OpenRequested();
}

void SongSelectScene::OnExit() {
	StopPreview();
	previewDelay_.Stop();
}

void SongSelectScene::RefreshBoxes() {
	const bool reloaded = libraryGeneration_ != ctx_.songs.Generation();
	const SongBox* keep = reloaded ? nullptr : CurrentBox();
	if (reloaded) {
		// 曲の一覧を読み直した (F1 など): 前の箱はもう無いので、覚えておいた曲 (ジャンル) を探してカーソルを合わせる。
		// 難易度の選択中なら抜ける (選んでいた曲の番号が変わっているかもしれないため)
		ctx_.selection.choosingCourse = false;
		if (!cursorSongPath_.empty()) { ctx_.songs.RevealSong(cursorSongPath_); } // ジャンルの中の曲なら、そのジャンルを開く
	}
	boxes_ = ctx_.songs.VisibleBoxes();
	libraryGeneration_ = ctx_.songs.Generation();

	if (reloaded) {
		// 同じ曲・同じフォルダのジャンルの箱へ。無ければ同じ位置 (範囲に収める) のまま
		for (int i = 0; i < (int)boxes_.size(); ++i) {
			const SongBox& box = *boxes_[i];
			const bool same = box.IsGenre()
				? cursorSongPath_.empty() && !cursorGenreFolder_.empty() && box.genre->folder == cursorGenreFolder_
				: !cursorSongPath_.empty() && ctx_.songs.Songs()[box.songIndex].path == cursorSongPath_;
			if (same) {
				boxIndex_ = i;
				break;
			}
		}
		StopMotion();
		previewDelay_.Stop();
	}
	// 開閉したジャンルの箱などにカーソルを残す
	if (keep != nullptr) {
		for (int i = 0; i < (int)boxes_.size(); ++i) {
			if (boxes_[i] == keep) { boxIndex_ = i; }
		}
	}
	boxIndex_ = boxes_.empty() ? 0 : std::clamp(boxIndex_, 0, (int)boxes_.size() - 1);
	RememberCursor();
}

void SongSelectScene::OpenRequested() {
	const std::string path = std::exchange(ctx_.selection.openPath, {});
	if (path.empty() || !ctx_.songs.RevealSong(path)) { return; } // (ジャンルの中の曲なら、そのジャンルを開く)
	boxes_ = ctx_.songs.VisibleBoxes();
	const auto it = std::find_if(boxes_.begin(), boxes_.end(), [&](const SongBox* box) { return !box->IsGenre() && ctx_.songs.Songs()[(size_t)box->songIndex].path == path; });
	if (it == boxes_.end()) { return; }
	boxIndex_ = (int)(it - boxes_.begin());
	StopMotion();
	previewDelay_.Stop();
	RememberCursor();
	SongSelection& sel = ctx_.selection;
	sel.songIndex = (*it)->songIndex;
	sel.choosingCourse = true;
	sel.course = PreferredCourse(ctx_.songs.Songs()[(size_t)sel.songIndex], -1);
}

void SongSelectScene::RememberCursor() {
	cursorSongPath_.clear();
	cursorGenreFolder_.clear();
	const SongBox* box = CurrentBox();
	if (box == nullptr) { return; }
	if (box->IsGenre()) { cursorGenreFolder_ = box->genre->folder; }
	else if (box->songIndex >= 0 && box->songIndex < (int)ctx_.songs.Songs().size()) { cursorSongPath_ = ctx_.songs.Songs()[box->songIndex].path; }
}

std::filesystem::path SongSelectScene::SelectedFolder() const {
	// (箱そのものは見ない: 曲の一覧を読み直した後、選曲画面へ戻るまでは、前の箱がもう無い)
	if (!cursorGenreFolder_.empty()) { return cursorGenreFolder_; }
	const std::vector<std::filesystem::path> roots = ctx_.config.SongFolderPaths();
	if (!cursorSongPath_.empty()) { return GenreIni::FolderOf(Encoding::ToPath(cursorSongPath_), roots); }
	return roots.empty() ? std::filesystem::path("Songs") : roots.front();
}

const SongBox* SongSelectScene::CurrentBox() const {
	if (boxes_.empty() || boxIndex_ < 0 || boxIndex_ >= (int)boxes_.size()) { return nullptr; }
	return boxes_[boxIndex_];
}

// ------------------------------------------------------------
// ロジック
// ------------------------------------------------------------

void SongSelectScene::Update() {
	if (libraryGeneration_ != ctx_.songs.Generation()) { RefreshBoxes(); }
	if (!ctx_.selection.openPath.empty()) { OpenRequested(); } // (選曲画面にいるときに落とされた)
	AdvanceMotion();

	bool rightClicked = false;
	for (const auto& click : ctx_.mouse.Presses()) {
		if (click.button & Mouse::Right) { rightClicked = true; }
	}
	if (ctx_.input.Triggered(Key::Escape) || rightClicked) {
		Back();
		return;
	}
	// ショートカットキー OpenConfig (既定は Shift + Tab。KeyConfig) でコンフィグへ
	// (テスト: TMG_TEST_CONFIG があれば、初めて来たときに開く。ConfigScene::OnEnter がページと行を選ぶ)
	const bool testConfig = !testConfigDone_ && std::getenv("TMG_TEST_CONFIG") != nullptr;
	testConfigDone_ = true;
	if (testConfig || ctx_.keys.ShortcutTriggered(ShortcutId::OpenConfig, ctx_.input)) {
		StopPreview(); // 遷移を始めた時点で試聴を止める
		ctx_.scene.ChangeTo(SceneId::Config);
		return;
	}
	if (boxes_.empty()) { return; }
	// ショートカットキー OpenEditor (既定 F7): 選んでいる譜面を譜面制作モードで読み込んで、譜面エディターを開く
	// (テスト: TMG_TEST_OPEN_EDITOR があれば、初めて来たときに)
	const bool testEditor = !testEditorDone_ && std::getenv("TMG_TEST_OPEN_EDITOR") != nullptr;
	testEditorDone_ = true;
	if ((testEditor || ctx_.keys.ShortcutTriggered(ShortcutId::OpenEditor, ctx_.input)) && LoadForEditor()) { return; }

	HandleMouse();
	// 画面を出るフェード中は試聴しない
	if (ctx_.scene.IsTransitioning()) { StopPreview(); }
	else { UpdatePreview(); }

	const KeyboardInput& input = ctx_.input;
	KeyConfig& keys = ctx_.keys;
	// 左右のカッを一緒に押す: 今いるジャンルを閉じる (片方を押したまま、もう片方を押したときも)
	const auto padDown = [&](DrumPad pad) {
		const auto& list = keys.Keys(pad);
		return std::any_of(list.begin(), list.end(), [&](int key) { return input.IsDown(key); });
	};
	const bool leftKa = keys.FirstTriggered(ctx_.input, { DrumPad::LeftKa }).has_value();
	const bool rightKa = keys.FirstTriggered(ctx_.input, { DrumPad::RightKa }).has_value();
	if (!ctx_.selection.choosingCourse && ((leftKa && padDown(DrumPad::RightKa)) || (rightKa && padDown(DrumPad::LeftKa)))) {
		// 先のカッで動いたばかりなら、その移動を取り消す (同じフレームで押したときと同じく、動かずに閉じる)
		const bool undo = lastMove_ != 0 && Clock::NowNs() - lastMoveNs_ < (long long)(ChordWindow * 1e9);
		if (undo) { MoveBy(-lastMove_); }
		lastMove_ = 0;
		if (CloseCurrentGenre()) {
			repeat_.Reset();
			RememberCursor();
			return;
		}
		// (閉じられない: 動かずに、押したカッの音だけ鳴らす。先のカッは動いたときに鳴らしてある)
		if (leftKa) { ctx_.skin.PlaySe(SoundID::GAME_SOUND_KA); }
		if (rightKa) { ctx_.skin.PlaySe(SoundID::GAME_SOUND_KA); }
		repeat_.Reset();
		RememberCursor();
		return;
	}
	if (const int direction = RepeatedDirection(); direction != 0) {
		Ka(direction > 0);
		lastMove_ = direction;
		lastMoveNs_ = Clock::NowNs();
	}
	if (!ctx_.selection.choosingCourse) {
		if (input.Triggered(Key::PgUp)) { MoveBy(-PageStep); }
		if (input.Triggered(Key::PgDn)) { MoveBy(PageStep); }
		if (input.Triggered(Key::Home)) { JumpTo(0); }
		if (input.Triggered(Key::End)) { JumpTo((int)boxes_.size() - 1); }
	}
	if (keys.FirstTriggered(ctx_.input, { DrumPad::LeftDon, DrumPad::RightDon }) || input.Triggered(Key::Return) || input.Triggered(Key::NumpadEnter)) {
		Don();
	}
	RememberCursor();
}

void SongSelectScene::Back() {
	if (ctx_.selection.choosingCourse) {
		ctx_.selection.choosingCourse = false;
		return;
	}
	StopPreview(); // フェードが始まる時点で試聴を止める
	ctx_.scene.FadeTo(SceneId::Title);
}

void SongSelectScene::Don() {
	if (ctx_.scene.Current() != SceneId::SongSelect) { return; }
	SongSelection& sel = ctx_.selection;
	ctx_.skin.PlaySe(SoundID::GAME_SOUND_DON);

	SongBox* box = boxes_[boxIndex_];
	if (box->IsGenre()) {
		box->genre->open = !box->genre->open;
		previewDelay_.Stop();
		RefreshBoxes();
		return;
	}
	if (!sel.choosingCourse) {
		sel.songIndex = box->songIndex;
		sel.choosingCourse = true;
		// (前に選んだコースがこの曲に無ければ、おに、それも無ければある中で一番上へ。無いコースのままだと、決定が効かない)
		if (sel.songIndex >= 0 && sel.songIndex < (int)ctx_.songs.Songs().size()) {
			if (const int course = PreferredCourse(ctx_.songs.Songs()[sel.songIndex], sel.course); course >= 0) { sel.course = course; }
		}
		return;
	}
	if (sel.course == -1) {
		sel.choosingCourse = false; // 「Return To SongSelect」
		return;
	}
	if (sel.songIndex < 0 || sel.songIndex >= (int)ctx_.songs.Songs().size() ||
		sel.course < 0 || sel.course >= SongData::kCourseCount) {
		sel.choosingCourse = false;
		return;
	}
	if (ctx_.songs.Songs()[sel.songIndex].course[sel.course]) {
		StopPreview(); // 読み込み画面へ移る時点で試聴を止める
		ctx_.scene.ChangeTo(SceneId::ChartLoad);
	}
}

bool SongSelectScene::LoadForEditor() {
	SongSelection& sel = ctx_.selection;
	const SongBox* box = CurrentBox();
	const int songIndex = sel.choosingCourse ? sel.songIndex : box != nullptr && !box->IsGenre() ? box->songIndex : -1;
	if (songIndex < 0 || songIndex >= (int)ctx_.songs.Songs().size()) { return false; }
	const SongData& song = ctx_.songs.Songs()[songIndex];
	// コース: 選んでいればそれ。無ければ鬼、鬼も無ければある中で一番上
	const int course = PreferredCourse(song, sel.choosingCourse ? sel.course : -1);
	if (course < 0) { return false; }
	sel.songIndex = songIndex;
	sel.course = course;
	ctx_.EnterCreateModeForEditor();
	ctx_.editor.OpenWhenLoaded();
	StopPreview(); // 読み込み画面へ移る時点で試聴を止める
	ctx_.scene.ChangeTo(SceneId::ChartLoad);
	return true;
}

// 曲 song で選ぶコース: current があればそれ。無ければ鬼、鬼も無ければある中で一番上 (1 つも無ければ -1)
int SongSelectScene::PreferredCourse(const SongData& song, int current) {
	if (current >= 0 && current < SongData::kCourseCount && song.course[current]) { return current; }
	constexpr int kOni = 3;
	if (song.course[kOni]) { return kOni; }
	for (int i = SongData::kCourseCount; i-- > 0;) {
		if (song.course[i]) { return i; }
	}
	return -1;
}

void SongSelectScene::Ka(bool forward) {
	ctx_.skin.PlaySe(SoundID::GAME_SOUND_KA);
	SongSelection& sel = ctx_.selection;
	if (!sel.choosingCourse) {
		MoveBy(forward ? +1 : -1);
		return;
	}
	// その曲にあるコースだけを順に選ぶ (-1 は「戻る」。端では動かない)
	const bool known = sel.songIndex >= 0 && sel.songIndex < (int)ctx_.songs.Songs().size();
	for (int next = sel.course + (forward ? 1 : -1); next >= -1 && next < SongData::kCourseCount; next += forward ? 1 : -1) {
		if (next == -1 || !known || ctx_.songs.Songs()[sel.songIndex].course[next]) {
			sel.course = next;
			return;
		}
	}
}

int SongSelectScene::RepeatedDirection() {
	const KeyboardInput& input = ctx_.input;
	const KeyConfig& keys = ctx_.keys;
	const auto padDown = [&](DrumPad pad) {
		const auto& list = keys.Keys(pad);
		return std::any_of(list.begin(), list.end(), [&](int key) { return input.IsDown(key); });
	};
	const auto padTriggered = [&](DrumPad pad) {
		const auto& list = keys.Keys(pad);
		return std::any_of(list.begin(), list.end(), [&](int key) { return input.Triggered(key); });
	};
	const bool backTriggered = padTriggered(DrumPad::LeftKa) || input.Triggered(Key::Up) || input.Triggered(Key::Left);
	const bool nextTriggered = padTriggered(DrumPad::RightKa) || input.Triggered(Key::Down) || input.Triggered(Key::Right);
	if (backTriggered && nextTriggered) {
		repeat_.Reset();
		return 0;
	}
	// 押し続けている: DAS だけ待ってから、ARR ごとにくり返す
	const bool backHeld = padDown(DrumPad::LeftKa) || input.IsDown(Key::Up) || input.IsDown(Key::Left);
	const bool nextHeld = padDown(DrumPad::RightKa) || input.IsDown(Key::Down) || input.IsDown(Key::Right);
	const double delay = ctx_.config.KeyRepeatDelaySeconds();
	const double interval = ctx_.config.KeyRepeatIntervalSeconds();
	if (repeat_.Update(-1, backTriggered, backHeld, delay, interval)) { return -1; }
	if (repeat_.Update(1, nextTriggered, nextHeld, delay, interval)) { return 1; }
	return 0;
}

bool SongSelectScene::CloseCurrentGenre() {
	const SongBox* current = CurrentBox();
	if (current == nullptr) { return false; }
	// カーソルの箱を中に持つ、開いているジャンル (いちばん内側)
	SongBox* parent = nullptr;
	for (SongBox* box : boxes_) {
		if (!box->IsGenre() || !box->genre->open || box->genre->children.empty()) { continue; }
		const auto& children = box->genre->children;
		if (current >= &children.front() && current <= &children.back()) { parent = box; }
	}
	if (parent == nullptr && current->IsGenre() && current->genre->open) { parent = const_cast<SongBox*>(current); }
	if (parent == nullptr) { return false; }
	ctx_.skin.PlaySe(SoundID::GAME_SOUND_KA);
	parent->genre->open = false;
	previewDelay_.Stop();
	RefreshBoxes();
	for (int i = 0; i < (int)boxes_.size(); ++i) {
		if (boxes_[i] == parent) { JumpTo(i); }
	}
	return true;
}

void SongSelectScene::JumpTo(int index) {
	if (boxes_.empty()) { return; }
	boxIndex_ = std::clamp(index, 0, (int)boxes_.size() - 1);
	StopMotion();
	previewDelay_.Stop();
	ctx_.skin.PlaySe(SoundID::GAME_SOUND_KA);
}

void SongSelectScene::MoveBy(int delta) {
	const int count = (int)boxes_.size();
	if (count == 0 || delta == 0) { return; }
	boxIndex_ = ((boxIndex_ + delta) % count + count) % count;
	previewDelay_.Stop(); // 動いたら試聴をやり直す

	// 演出の途中で逆へ動かした: 今見えている位置から、新しい目標へ向かう
	// (残りの段数だけを減らすと、今の段の進みが逆向きに効いて、見た目が飛ぶ)
	if (motionDirection_ != 0 && (motionDirection_ > 0) == (delta > 0)) {
		const double t = StepProgress();
		const double offset = motionDirection_ - (motionDirection_ < 0 ? -t : t) - delta; // (見えている位置 - 新しい目標。箱の数)
		const int steps = (int)std::ceil(std::abs(offset) - 1e-6);
		if (steps == 0) {
			StopMotion();
			return;
		}
		motionDirection_ = offset < 0 ? -steps : steps;
		motionTime_ = MotionTime();
		timeFixed_ = true;
		motionStart_ = steps - std::abs(offset);
		boxMotion_.Start();
		return;
	}
	if (!boxMotion_.IsRunning()) { boxMotion_.Start(); }
	motionDirection_ -= delta;
	if (!timeFixed_) {
		motionTime_ = MotionTime();
		timeFixed_ = true;
	}
}

double SongSelectScene::StepProgress() const {
	return boxMotion_.IsRunning() ? (std::min)(motionStart_ + boxMotion_.Elapsed() / motionTime_, 1.0) : 0.0;
}

void SongSelectScene::StopMotion() {
	motionDirection_ = 0;
	motionStart_ = 0;
	boxMotion_.Stop();
	timeFixed_ = false;
}

// 積み上がった移動量が多いほど 1 段を速く流す
double SongSelectScene::MotionTime() const {
	return 0.1 / std::pow(1.125, std::abs(motionDirection_) - 1);
}

void SongSelectScene::AdvanceMotion() {
	if (!(motionStart_ + boxMotion_.Elapsed() / motionTime_ > 1)) { return; }
	boxMotion_.Stop();
	timeFixed_ = false;
	motionStart_ = 0;
	if (motionDirection_ == 0) { return; }

	motionDirection_ += motionDirection_ < 0 ? 1 : -1; // 1 段ぶん演出が終わった
	if (motionDirection_ != 0) {
		boxMotion_.Start();
		motionTime_ = MotionTime();
		timeFixed_ = true;
	}
}

// ------------------------------------------------------------
// マウス
// ------------------------------------------------------------

void SongSelectScene::HandleMouse() {
	// ホイール: 奥へ回すと前の曲へ
	const int wheel = ctx_.mouse.Wheel();
	if (wheel != 0 && !ctx_.selection.choosingCourse) {
		ctx_.skin.PlaySe(SoundID::GAME_SOUND_KA);
		MoveBy(-wheel);
	}

	for (const auto& click : ctx_.mouse.Presses()) {
		if (click.button & Mouse::Left) { HandleClick(click.x, click.y); }
	}
}

// スキンの要素が、最後に描いた画面でクリックできるようにした範囲 (手前のもの)
void SongSelectScene::HandleClick(int x, int y) {
	const std::optional<ClickArea> area = ctx_.elements.ClickAreaAt(SkinScreen::SongSelect, x, y);
	if (!area) { return; }
	SongSelection& sel = ctx_.selection;
	if (!sel.choosingCourse) {
		if (area->kind != ClickArea::Kind::Box) { return; }
		// クリックした箱へ移動。選択中の箱ならドン
		if (area->value == 0) { Don(); }
		else {
			ctx_.skin.PlaySe(SoundID::GAME_SOUND_KA);
			MoveBy(area->value);
		}
		return;
	}
	// 難易度選択
	if (area->kind == ClickArea::Kind::Back) {
		ctx_.skin.PlaySe(SoundID::GAME_SOUND_DON);
		sel.choosingCourse = false;
		return;
	}
	if (sel.songIndex < 0 || sel.songIndex >= (int)ctx_.songs.Songs().size()) {
		sel.choosingCourse = false;
		return;
	}
	if (area->kind != ClickArea::Kind::Course || !ctx_.songs.Songs()[sel.songIndex].course[area->value]) { return; }
	if (sel.course == area->value) { Don(); } // 選択中の難易度をもう一度クリックで開始
	else {
		ctx_.skin.PlaySe(SoundID::GAME_SOUND_KA);
		sel.course = area->value;
	}
}

// ------------------------------------------------------------
// 試聴 (同じ曲に 1 秒止まったら曲を流す)
// ------------------------------------------------------------

void SongSelectScene::UpdatePreview() {
	constexpr double kDelay = 1.0; // 秒
	if (!previewDelay_.IsRunning()) {
		StopPreview();
		previewDelay_.Start();
		previewTried_ = false;
		return;
	}
	const SongBox* box = CurrentBox();
	if (previewTried_ || previewDelay_.Elapsed() <= kDelay || box == nullptr || box->IsGenre()) { return; }

	previewTried_ = true;
	const SongData& song = ctx_.songs.Songs()[box->songIndex];
	std::string path = song.wavePath;
	if (!song.waveUrl.empty()) {
		// WAVE: のファイルが無ければ、WAVEURL: の音源を取得済み (キャッシュにある) のときだけ試聴する
		std::error_code error;
		if (path.empty() || !std::filesystem::is_regular_file(Encoding::ToPath(path), error)) {
			auto cached = AudioFetcher::CachedPathFor(song.waveUrl);
			if (!cached) { return; }
			path = *cached;
		}
	}
	if (path.empty()) { return; }
	preview_ = Sound::LoadStream(path); // 試聴はストリーミング再生
	preview_.SetVolume255(ctx_.config.SongVolume255(song.songVolume));
	preview_.PlayLoop(song.demoStart); // 譜面の DEMOSTART: から (繰り返しもそこへ戻る)
}

void SongSelectScene::StopPreview() {
	preview_.Reset();
}

// ------------------------------------------------------------
// 描画
// ------------------------------------------------------------

std::optional<ScriptBox> SongSelectScene::BoxAt(int index) const {
	const int size = (int)boxes_.size();
	if (size == 0) { return std::nullopt; }
	// まだ演出していない移動の分だけ手前の箱が、画面の真ん中に来ている
	const int i = boxIndex_ + motionDirection_ + index;
	ScriptBox item;
	item.box = boxes_[(size_t)(((i % size) + size) % size)];
	if (!item.box->IsGenre()) { item.song = &ctx_.songs.Songs()[item.box->songIndex]; }
	item.offset = i - boxIndex_;
	item.position = item.offset;
	if (boxMotion_.IsRunning()) {
		const double t = StepProgress();
		item.position -= (std::abs(motionDirection_) - t) * (motionDirection_ < 0 ? -1 : 1);
	}
	return item;
}

void SongSelectScene::Draw() {
	if (libraryGeneration_ != ctx_.songs.Generation()) { RefreshBoxes(); }
	SongSelection& sel = ctx_.selection;
	const SongBox* box = CurrentBox();
	sel.cursorSong = sel.choosingCourse ? sel.songIndex : box != nullptr && !box->IsGenre() ? box->songIndex : -1;
	ScreenView view;
	view.box = [this](int index) { return BoxAt(index); };
	ctx_.elements.Draw(SkinScreen::SongSelect, view);
}

} // namespace tmg
