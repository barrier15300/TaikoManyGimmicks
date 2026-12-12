// SDL3 のラッパー: 知らせ・確かめのダイアログ (ゲームの画面の中に描く。OS のメッセージボックスは、画面を作れなかったときだけ)
#include "Sdl/System.h"
#include "Sdl/Font.h"
#include "Sdl/Graphics.h"
#include "Sdl/Input.h"
#include "Sdl/Internal.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <string>
#include <vector>

namespace tmg::sys {

using namespace tmg::sdl;

namespace {

// 文を、フォント font で幅 maxWidth に収まる行に分ける (空白があれば空白で、無ければ文字の間で折る)
std::vector<std::string> WrapText(const Font& font, const std::string& text, int maxWidth) {
	std::vector<std::string> lines;
	std::string line;
	size_t lastSpace = std::string::npos; // line の中の、折れる空白の位置
	const auto flush = [&] {
		lines.push_back(line);
		line.clear();
		lastSpace = std::string::npos;
	};
	for (size_t i = 0; i < text.size();) {
		const size_t start = i;
		const char32_t c = NextCodePoint(text, i);
		if (c == U'\r') { continue; }
		if (c == U'\n') { flush(); continue; }
		const std::string piece = c == U'\t' ? std::string("    ") : text.substr(start, i - start);
		if (!line.empty() && font.Width(line + piece) > maxWidth) {
			if (lastSpace != std::string::npos && lastSpace > 0 && c != U' ') {
				const std::string rest = line.substr(lastSpace + 1);
				line.resize(lastSpace);
				flush();
				line = rest;
			} else {
				flush();
				if (c == U' ') { continue; } // (行の頭の空白は捨てる)
			}
		}
		if (c == U' ') { lastSpace = line.size(); }
		line += piece;
	}
	flush();
	return lines;
}

// ゲームの画面の中のダイアログ。選ぶまで戻らない (その間、ゲームは止まる)。メインスレッドから使う。
//   - Enter・Space: 選んでいるボタン。Esc: 取り消しのボタン。← →・Tab: ボタンを選ぶ。↑ ↓・PageUp・PageDown・ホイール: 長い文を送る
//   - 開いたときに押されていたキー・ボタンは、放すまで効かない。閉じるときも、放すのを待ってから戻る (ゲームの操作にならないように)
//   - 描画先を画像にしている途中 (RenderTarget::BeginDraw の中) からは呼ばないこと
class ModalBox {
public:
	// buttons: ボタンの文字 (左から。最初のものを選んだ状態で開く)。cancel: Esc・ウィンドウを閉じる操作で選ぶボタンの番号
	ModalBox(const std::string& text, const std::string& title, MessageKind kind, std::vector<std::string> buttons, int cancel)
		: title_(title), kind_(kind), buttons_(std::move(buttons)), cancel_(cancel) {
		const int screenW = gfx::ScreenWidth(), screenH = gfx::ScreenHeight();
		unit_ = screenH / 720.0;
		fontSize_ = (std::max)(14, Px(24));
		font_ = Font::Create("", fontSize_, 6, 0);
		lineHeight_ = Px(34);
		pad_ = Px(26);
		const int width = (std::min)(screenW - Px(40), Px(880));
		lines_ = WrapText(font_, text, width - pad_ * 2);
		visibleLines_ = (std::max)(1, (std::min)((int)lines_.size(), (int)(screenH * 0.58) / lineHeight_));
		titleHeight_ = lineHeight_ + Px(18);
		buttonHeight_ = lineHeight_ + Px(14);
		const int height = titleHeight_ + pad_ + visibleLines_ * lineHeight_ + pad_ + buttonHeight_ + pad_;
		left_ = (screenW - width) / 2;
		top_ = (screenH - height) / 2;
		right_ = left_ + width;
		bottom_ = top_ + height;
		// ボタン (右寄せ)
		int x = right_ - pad_;
		buttonLeft_.resize(buttons_.size());
		buttonRight_.resize(buttons_.size());
		for (size_t i = buttons_.size(); i-- > 0;) {
			const int buttonWidth = (std::max)(Px(150), font_.Width(buttons_[i]) + pad_ * 2);
			buttonRight_[i] = x;
			buttonLeft_[i] = x - buttonWidth;
			x = buttonLeft_[i] - Px(16);
		}
	}

	// 描けるか (フォントを作れなければ描けない)
	bool Usable() const { return font_.IsValid() && !buttons_.empty(); }

	// 選んだボタンの番号
	int Run() {
		// ほかのウィンドウ (譜面エディター) を触っているときは、ゲームのウィンドウを前に出す。
		// ほかのソフトを使っているときは、前に出さずにタスクバーで知らせる
		if (SDL_Window* focus = SDL_GetKeyboardFocus(); focus == nullptr) { SDL_FlashWindow(Window(), SDL_FLASH_UNTIL_FOCUSED); }
		else if (focus != Window()) { SDL_RaiseWindow(Window()); }

		const gfx::StateScope scope;
		std::array<char, Key::Count> previousKeys{};
		input::KeyboardState(previousKeys);
		int previousButtons = input::MouseButtons();
		int previousX = 0, previousY = 0;
		input::MousePosition(previousX, previousY);
		input::MouseWheel(); // (開く前に回した分は捨てる)
		int chosen = -1;
		while (chosen < 0) {
			if (!PumpEvents()) { return cancel_; } // (ウィンドウを閉じた: メインループも終わる)
			std::array<char, Key::Count> keys{};
			input::KeyboardState(keys);
			const auto pressed = [&](int key) { return keys[(size_t)key] != 0 && previousKeys[(size_t)key] == 0; };
			const int buttonCount = (int)buttons_.size();
			if (pressed(Key::Left)) { selected_ = (selected_ + buttonCount - 1) % buttonCount; }
			if (pressed(Key::Right) || pressed(Key::Tab)) { selected_ = (selected_ + 1) % buttonCount; }
			if (pressed(Key::Return) || pressed(Key::NumpadEnter) || pressed(Key::Space)) { chosen = selected_; }
			if (pressed(Key::Escape)) { chosen = cancel_; }
			Scroll((pressed(Key::Down) ? 1 : 0) - (pressed(Key::Up) ? 1 : 0) + ((pressed(Key::PgDn) ? 1 : 0) - (pressed(Key::PgUp) ? 1 : 0)) * visibleLines_
				- input::MouseWheel() * 3);
			// マウス: 動かしたときだけ、乗っているボタンを選ぶ (キーで選んだものを、止まっているマウスで戻さない)
			int mouseX = 0, mouseY = 0;
			input::MousePosition(mouseX, mouseY);
			const int buttons = input::MouseButtons();
			const int hovered = ButtonAt(mouseX, mouseY);
			if (hovered >= 0 && (mouseX != previousX || mouseY != previousY)) { selected_ = hovered; }
			if (hovered >= 0 && (buttons & Mouse::Left) != 0 && (previousButtons & Mouse::Left) == 0) { chosen = hovered; }
			previousKeys = keys;
			previousButtons = buttons;
			previousX = mouseX;
			previousY = mouseY;
			Draw();
			gfx::Present();
			SDL_Delay(4); // (VSync を待たない設定・最小化している間も、CPU を使い切らない)
		}
		WaitForRelease();
		return chosen;
	}

private:
	int Px(double value) const { return (int)std::lround(value * unit_); }

	void Scroll(int delta) {
		scroll_ = std::clamp(scroll_ + delta, 0, (std::max)(0, (int)lines_.size() - visibleLines_));
	}

	int ButtonTop() const { return bottom_ - pad_ - buttonHeight_; }

	int ButtonAt(int x, int y) const {
		if (y < ButtonTop() || y >= ButtonTop() + buttonHeight_) { return -1; }
		for (size_t i = 0; i < buttons_.size(); ++i) {
			if (x >= buttonLeft_[i] && x < buttonRight_[i]) { return (int)i; }
		}
		return -1;
	}

	void Draw() const {
		constexpr Color kBackdrop = Rgb(16, 16, 20), kPanel = Rgb(43, 45, 49), kTitleBar = Rgb(30, 31, 34), kBorder = Rgb(78, 80, 88);
		constexpr Color kText = Rgb(232, 232, 236), kDim = Rgb(150, 152, 160), kButton = Rgb(64, 66, 73), kSelected = Rgb(61, 110, 201);
		const Color accent = kind_ == MessageKind::Error ? Rgb(229, 72, 77) : kind_ == MessageKind::Warning ? Rgb(242, 176, 30) : Rgb(61, 139, 253);
		gfx::ResetClip();
		gfx::SetBlend(gfx::Blend::Normal);
		gfx::SetBright(255, 255, 255);
		gfx::SetAddColor(0, 0, 0);
		gfx::Clear();
		gfx::DrawBox(0, 0, gfx::ScreenWidth(), gfx::ScreenHeight(), kBackdrop);
		// 枠・題名
		gfx::DrawBox(left_ - 1, top_ - 1, right_ + 1, bottom_ + 1, kBorder);
		gfx::DrawBox(left_, top_, right_, bottom_, kPanel);
		gfx::DrawBox(left_, top_, right_, top_ + titleHeight_, kTitleBar);
		gfx::DrawBox(left_, top_, left_ + Px(8), top_ + titleHeight_, accent);
		font_.Draw((float)(left_ + pad_), (float)(top_ + (titleHeight_ - fontSize_) / 2), title_, accent);
		// 文 (長ければ送れる。右に、今見ている所の目印)
		const int textTop = top_ + titleHeight_ + pad_;
		for (int i = 0; i < visibleLines_ && scroll_ + i < (int)lines_.size(); ++i) {
			font_.Draw((float)(left_ + pad_), (float)(textTop + i * lineHeight_ + (lineHeight_ - fontSize_) / 2), lines_[(size_t)(scroll_ + i)], kText);
		}
		if ((int)lines_.size() > visibleLines_) {
			const int trackTop = textTop, trackHeight = visibleLines_ * lineHeight_;
			const int barHeight = (std::max)(Px(20), trackHeight * visibleLines_ / (int)lines_.size());
			const int barTop = trackTop + (trackHeight - barHeight) * scroll_ / ((int)lines_.size() - visibleLines_);
			gfx::DrawBox(right_ - Px(12), trackTop, right_ - Px(6), trackTop + trackHeight, kTitleBar);
			gfx::DrawBox(right_ - Px(12), barTop, right_ - Px(6), barTop + barHeight, kDim);
		}
		// ボタン
		for (size_t i = 0; i < buttons_.size(); ++i) {
			const bool selected = (int)i == selected_;
			gfx::DrawBox(buttonLeft_[i], ButtonTop(), buttonRight_[i], ButtonTop() + buttonHeight_, selected ? kSelected : kButton);
			if (selected) { gfx::DrawBox(buttonLeft_[i], ButtonTop(), buttonRight_[i], ButtonTop() + buttonHeight_, kText, false); }
			const int width = font_.Width(buttons_[i]);
			font_.Draw((float)((buttonLeft_[i] + buttonRight_[i] - width) / 2), (float)(ButtonTop() + (buttonHeight_ - fontSize_) / 2), buttons_[i], kText);
		}
	}

	// 選ぶのに使ったキー・ボタンを放すまで待つ (長くても 1 秒)
	static void WaitForRelease() {
		const std::int64_t limit = NowNs() + 1'000'000'000;
		while (NowNs() < limit) {
			if (!PumpEvents()) { return; }
			std::array<char, Key::Count> keys{};
			input::KeyboardState(keys);
			const bool held = keys[Key::Return] != 0 || keys[Key::NumpadEnter] != 0 || keys[Key::Space] != 0 || keys[Key::Escape] != 0
				|| (input::MouseButtons() & Mouse::Left) != 0;
			if (!held) { break; }
			SDL_Delay(4);
		}
		input::MouseWheel(); // (開いている間に回した分は捨てる)
	}

	std::string title_;
	MessageKind kind_;
	std::vector<std::string> buttons_;
	int cancel_ = 0;
	Font font_;
	std::vector<std::string> lines_;
	double unit_ = 1;      // 画面の高さ 720 のときの 1px が、何 px か
	int fontSize_ = 24, lineHeight_ = 34, pad_ = 26;
	int visibleLines_ = 1; // 一度に見せる行の数
	int titleHeight_ = 0, buttonHeight_ = 0;
	int left_ = 0, top_ = 0, right_ = 0, bottom_ = 0;
	std::vector<int> buttonLeft_, buttonRight_;
	int selected_ = 0;
	int scroll_ = 0;
};

// OS のメッセージボックス (画面が無いとき)。出せなければ false
bool ShowNativeBox(const std::string& text, const std::string& title, SDL_MessageBoxFlags flags, const std::vector<std::string>& buttons, int cancel, int& chosen) {
	std::vector<SDL_MessageBoxButtonData> data(buttons.size());
	for (size_t i = 0; i < buttons.size(); ++i) {
		data[i].flags = (i == 0 ? SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT : 0) | ((int)i == cancel ? SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT : 0);
		data[i].buttonID = (int)i;
		data[i].text = buttons[i].c_str();
	}
	SDL_MessageBoxData box{};
	box.flags = flags;
	box.window = Window();
	box.title = title.c_str();
	box.message = text.c_str();
	box.numbuttons = (int)data.size();
	box.buttons = data.data();
	return SDL_ShowMessageBox(&box, &chosen);
}

// ダイアログを出して、選んだボタンの番号を返す (ゲームの画面の中に描く。画面を作る前・作れなかったとき・
// メインスレッドでないときだけ、OS のメッセージボックス)。中身と選んだものは、ログにも書く。
// 動作確認用: 環境変数 TMG_TEST_NODIALOG があれば、出さずに cancel を選んだことにする
int Ask(const std::string& text, const std::string& title, MessageKind kind, const std::vector<std::string>& buttons, int cancel) {
	Log("dialog [" + title + "] " + text);
	if (std::getenv("TMG_TEST_NODIALOG") != nullptr) { return cancel; }
	int chosen = cancel;
	bool shown = false;
	// (ウィンドウを動かしている間に進めているフレームの中では、イベントを取り出せないので、OS のメッセージボックス)
	if (SystemReady() && !InModalFrame()) {
		ModalBox box(text, title, kind, buttons, cancel);
		if (box.Usable()) {
			chosen = box.Run();
			shown = true;
		}
	}
	if (!shown) {
		const SDL_MessageBoxFlags flags = kind == MessageKind::Error ? SDL_MESSAGEBOX_ERROR
			: kind == MessageKind::Warning ? SDL_MESSAGEBOX_WARNING : SDL_MESSAGEBOX_INFORMATION;
		if (!ShowNativeBox(text, title, flags, buttons, cancel, chosen)) { chosen = cancel; }
	}
	if (buttons.size() > 1 && chosen >= 0 && chosen < (int)buttons.size()) { Log("dialog answer: " + buttons[(size_t)chosen]); }
	return chosen;
}

// 知らせ (画面の下に出し、時間がたつと消える。止めない)。メインスレッドから使う
class Notice {
public:
	std::string title;
	std::vector<std::string> lines; // 折り返す前の文 (描くときに折り返す)
	std::string text;
	MessageKind kind = MessageKind::Information;
	std::int64_t shownNs = 0; // 最初に描いた時刻 (まだなら 0)
	double seconds = 6;       // 出しておく秒
	std::string action;       // 押したときにすること (DismissNoticeAt が返す。空なら閉じるだけ)
	// 最後に描いた範囲 (クリックで閉じる当たり。まだ描いていなければ空) と、右上の × の当たり (x が closeX 以上、y が closeBottom より上)
	int x1 = 0, y1 = 0, x2 = 0, y2 = 0;
	int closeX = 0, closeBottom = 0;
	bool Contains(int x, int y) const { return x >= x1 && x < x2 && y >= y1 && y < y2; }
};

class NoticeBoard {
public:
	static inline constexpr size_t MaxShown = 3;    // 一度に出す数 (多ければ古いものから消す)
	static inline constexpr int MaxLines = 6;       // 1 つの知らせに出す行の数 (それより長ければ、続きはログ)
	static inline constexpr double FadeSeconds = 0.5;
	static inline constexpr double ActionSeconds = 30; // 押すと何かするもの (action) を出しておく秒

	std::vector<Notice> notices;
	Font font;
	int fontSize = 0;
};

NoticeBoard& Board() {
	static NoticeBoard board;
	return board;
}

} // namespace

void NoticeShutdown() {
	NoticeBoard& board = Board();
	board.notices.clear();
	board.font = Font();
	board.fontSize = 0;
}

void PostNotice(const std::string& text, const std::string& title, MessageKind kind, const std::string& action) {
	Log("notice [" + title + "] " + text);
	NoticeBoard& board = Board();
	Notice notice;
	notice.title = title;
	notice.text = text;
	notice.kind = kind;
	// (長い文ほど長く出す。読む速さを 1 秒に 15 文字ほどとして、6〜20 秒)
	size_t characters = 0;
	for (size_t i = 0; i < text.size();) { NextCodePoint(text, i); ++characters; }
	notice.seconds = std::clamp(4.0 + characters / 15.0, 6.0, 20.0);
	if (!action.empty()) {
		notice.seconds = (std::max)(notice.seconds, NoticeBoard::ActionSeconds);
		notice.action = action;
		std::erase_if(board.notices, [&](const Notice& n) { return n.action == action; });
	}
	board.notices.push_back(std::move(notice));
	while (board.notices.size() > NoticeBoard::MaxShown) { board.notices.erase(board.notices.begin()); }
}

std::optional<std::string> DismissNoticeAt(int x, int y) {
	NoticeBoard& board = Board();
	const auto hit = std::find_if(board.notices.begin(), board.notices.end(), [&](const Notice& n) { return n.Contains(x, y); });
	if (hit == board.notices.end()) { return std::nullopt; }
	const bool onClose = x >= hit->closeX && y < hit->closeBottom;
	std::string action = onClose ? std::string() : std::move(hit->action);
	board.notices.erase(hit);
	return action;
}

void DrawNotices() {
	NoticeBoard& board = Board();
	if (board.notices.empty() || !SystemReady()) { return; }
	const std::int64_t now = NowNs();
	int mouseX = 0, mouseY = 0;
	input::MousePosition(mouseX, mouseY);
	std::erase_if(board.notices, [&](const Notice& n) { return n.shownNs != 0 && (now - n.shownNs) / 1e9 >= n.seconds; });
	if (board.notices.empty()) { return; }
	const int screenW = gfx::ScreenWidth(), screenH = gfx::ScreenHeight();
	const double unit = screenH / 720.0;
	const int size = (std::max)(12, (int)std::lround(18 * unit));
	if (!board.font || board.fontSize != size) {
		board.font = Font::Create("", size, 6, 0);
		board.fontSize = size;
	}
	if (!board.font) { return; }
	const int pad = (int)std::lround(10 * unit), lineHeight = (int)std::lround(24 * unit);
	const int width = (std::min)(screenW - pad * 4, (int)std::lround(900 * unit));
	const int left = (screenW - width) / 2;
	const gfx::StateScope scope;
	gfx::ResetClip();
	gfx::SetBright(255, 255, 255);
	gfx::SetAddColor(0, 0, 0);
	// 下から上へ積む (新しいものが下)
	int bottom = screenH - pad * 2;
	for (auto it = board.notices.rbegin(); it != board.notices.rend(); ++it) {
		Notice& notice = *it;
		if (notice.shownNs == 0) { notice.shownNs = now; }
		// (マウスを乗せている間は消さない: 消え始める少し前で止める)
		const bool hovered = notice.Contains(mouseX, mouseY);
		if (hovered && (now - notice.shownNs) / 1e9 > notice.seconds - 1.0) { notice.shownNs = now - (std::int64_t)((notice.seconds - 1.0) * 1e9); }
		const double age = (now - notice.shownNs) / 1e9;
		const double fade = std::clamp((notice.seconds - age) / NoticeBoard::FadeSeconds, 0.0, 1.0);
		std::vector<std::string> lines = WrapText(board.font, notice.text, width - pad * 2);
		if ((int)lines.size() > NoticeBoard::MaxLines) {
			lines.resize((size_t)NoticeBoard::MaxLines);
			lines.back() = "… (TaikoManyGimmicks.log)";
		}
		const int height = pad * 2 + lineHeight * (int)(lines.size() + 1);
		const int top = bottom - height;
		const Color accent = notice.kind == MessageKind::Error ? Rgb(229, 72, 77) : notice.kind == MessageKind::Warning ? Rgb(242, 176, 30) : Rgb(61, 139, 253);
		gfx::SetBlend(gfx::Blend::Alpha, (int)(225 * fade));
		gfx::DrawBox(left, top, left + width, bottom, Rgb(30, 31, 36));
		gfx::DrawBox(left, top, left + (int)std::lround(5 * unit), bottom, accent);
		gfx::SetBlend(gfx::Blend::Alpha, (int)(255 * fade));
		board.font.Draw((float)(left + pad * 2), (float)(top + pad), notice.title, accent);
		// 右上の × (クリックすると閉じる。知らせのどこを押しても閉じる。押すと何かするもの (action) は、× なら閉じるだけ)
		const std::string close = "×";
		const int closeLeft = left + width - pad * 2 - board.font.Width(close);
		board.font.Draw((float)closeLeft, (float)(top + pad), close, hovered ? Rgb(255, 255, 255) : Rgb(150, 150, 158));
		notice.closeX = closeLeft - pad;
		notice.closeBottom = top + pad * 2 + lineHeight;
		notice.x1 = left;
		notice.y1 = top;
		notice.x2 = left + width;
		notice.y2 = bottom;
		for (size_t i = 0; i < lines.size(); ++i) {
			board.font.Draw((float)(left + pad * 2), (float)(top + pad + lineHeight * (int)(i + 1)), lines[i], Rgb(232, 232, 236));
		}
		bottom = top - pad;
	}
}

void ShowMessage(const std::string& text, const std::string& title, MessageKind kind) {
	Ask(text, title, kind, { "OK" }, 0);
}

bool Confirm(const std::string& text, const std::string& title, const std::string& cancel) {
	return Ask(text, title, MessageKind::Information, { "OK", cancel }, 1) == 0;
}

bool AskRetry(const std::string& text, const std::string& title, const std::string& retry, const std::string& back) {
	return Ask(text, title, MessageKind::Error, { retry, back }, 1) == 0;
}

} // namespace tmg::sys
