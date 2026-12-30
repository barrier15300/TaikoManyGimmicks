// 動作確認用の入力: 環境変数 TMG_TEST_INPUT に書いた操作を、決まった時刻に、キーボードやマウスで行ったことにする
//
// 見えないデスクトップや、画面の無い Linux では、外から文字やマウスを送れない (送っても、マウスは本物の位置に戻される) ので、
// ゲームの中から入れる。書き方は "秒:操作=値;秒:操作=値;…" (秒は、初めてイベントを見てから)
//   text=文字            文字の入力
//   ime=文字             IME の変換中の文字 (空なら変換を終える)
//   key=名前[,秒]        キーを押す (SDL のキーの名前。Ctrl+A のように + でつなげる。秒を書くと、その間押したままにする)
//   move=x,y             マウスを動かす (ゲームの画面の座標)
//   click=x,y・rclick=x,y  マウスを動かして、左・右のボタンを押して離す
//   press=x,y・release=x,y 左のボタンを押す・離す (間に move を書くとドラッグ)
//   wheel=x,y,回数       マウスを動かして、ホイールを回す (奥へ回すのが正)
//   drop=パス            ゲームのウィンドウにファイルを落とす
//   shot=名前            次に出す画面を撮る (環境変数 TMG_CAPTURE の値に _名前.bmp を付けたファイル)
// 譜面エディターのウィンドウで行うなら、操作の前に editor. を付ける (editor.click=100,40 など。座標はウィンドウの中の px)
//   editor.close=1       ウィンドウの × を押したことにする
#include "Sdl/Internal.h"
#include "Sdl/Input.h"

#include <algorithm>
#include <cstdlib>
#include <functional>
#include <optional>

namespace tmg::sdl {

namespace {

class Script {
public:
	Script() {
		const char* list = std::getenv("TMG_TEST_INPUT");
		for (std::string_view rest = list != nullptr ? list : ""; !rest.empty();) {
			const std::string_view step = rest.substr(0, rest.find(';'));
			rest.remove_prefix(std::min(step.size() + 1, rest.size()));
			const std::size_t colon = step.find(':'), equals = step.find('=', colon == std::string_view::npos ? 0 : colon);
			if (colon == std::string_view::npos || equals == std::string_view::npos) { continue; }
			Add(std::atof(std::string(step.substr(0, colon)).c_str()), step.substr(colon + 1, equals - colon - 1), std::string(step.substr(equals + 1)));
		}
		std::ranges::stable_sort(actions_, {}, &Action::at);
		if (!actions_.empty()) { UsePrivateClipboard(); }
	}

	// 時刻になった操作を行う
	void Run() {
		if (next_ >= actions_.size()) { return; }
		if (start_ == 0) { start_ = NowNs(); }
		for (; next_ < actions_.size() && (double)(NowNs() - start_) * 1e-9 >= actions_[next_].at; ++next_) {
			acting_ = actions_[next_].at;
			actions_[next_].run();
		}
	}

	TestInput state;

private:
	class Action {
	public:
		double at = 0;
		std::function<void()> run;
	};

	static constexpr double kPress = 0.06; // 押してから離すまで (秒)
	static constexpr SDL_KeyboardID kTestKeyboard = 1000; // (0 でない: 時刻の正確なキーボードとして扱う)

	void Add(double at, std::string_view kind, const std::string& value) {
		constexpr std::string_view prefix = "editor.";
		const bool editor = kind.starts_with(prefix);
		if (editor) { kind.remove_prefix(prefix.size()); }
		std::vector<double> numbers;
		for (const char* p = value.c_str(); *p != '\0';) {
			char* end = nullptr;
			const double number = std::strtod(p, &end);
			if (end == p) { break; }
			numbers.push_back(number);
			p = *end == ',' ? end + 1 : end;
		}
		numbers.resize(3);
		const auto move = [this, editor, numbers] { Move(editor, (float)numbers[0], (float)numbers[1]); };
		const auto button = [this, editor](int bit, bool down) { return [this, editor, bit, down] { Press(editor, bit, down); }; };
		if (kind == "text" || kind == "ime") { Then(at, [this, editor, kind = std::string(kind), value] { Text(editor, kind == "ime", value); }); }
		else if (kind == "key") { AddKey(at, editor, value); }
		else if (kind == "shot") { Then(at, [this, editor, value] { (editor ? state.editorShot : state.shot) = value; }); }
		else if (kind == "drop") { Then(at, [this, value] { Drop(value); }); }
		else if (kind == "close" && editor) { Then(at, [] { CloseEditor(); }); }
		else {
			Then(at, move);
			const int bit = kind == "rclick" ? Mouse::Right : Mouse::Left;
			const bool click = kind == "click" || kind == "rclick";
			if (click || kind == "press") { Then(at + kPress, button(bit, true)); }
			if (click || kind == "release") { Then(at + kPress * 2, button(bit, false)); }
			if (kind == "wheel") { Then(at + kPress, [this, editor, numbers] { Wheel(editor, (float)numbers[2]); }); }
		}
	}
	void AddKey(double at, bool editor, const std::string& value) {
		const std::size_t comma = value.rfind(',');
		const bool held = comma != std::string::npos && comma > 0;
		const double seconds = held ? std::atof(value.c_str() + comma + 1) : kPress;
		std::string rest = held ? value.substr(0, comma) : value;
		std::vector<SDL_Scancode> keys;
		while (!rest.empty()) {
			const std::size_t plus = std::min(rest.find('+', 1), rest.size());
			const std::string name = rest.substr(0, plus);
			rest.erase(0, plus + 1);
			keys.push_back(name == "Ctrl" ? SDL_SCANCODE_LCTRL : name == "Shift" ? SDL_SCANCODE_LSHIFT : name == "Alt" ? SDL_SCANCODE_LALT : SDL_GetScancodeFromName(name.c_str()));
			if (keys.back() == SDL_SCANCODE_UNKNOWN) { Log("TMG_TEST_INPUT: unknown key " + name); }
		}
		for (const SDL_Scancode key : keys) { Then(at, [this, editor, key] { Key(editor, key, true); }); }
		for (const SDL_Scancode key : keys) { Then(at + seconds, [this, editor, key] { Key(editor, key, false); }); }
	}
	void Then(double at, std::function<void()> run) { actions_.push_back({ at, std::move(run) }); }

	void Drop(const std::string& path) {
		dropped_ = path; // (イベントが指す。すぐ後の PumpEvents が読む)
		SDL_Event event{};
		event.type = SDL_EVENT_DROP_FILE;
		event.drop.data = dropped_.c_str();
		SDL_PushEvent(&event);
	}
	// (ゲームのウィンドウのマウスは、イベントではなく、今の位置と押しているボタンを見る)
	void Move(bool editor, float x, float y) {
		if (!editor) {
			state.pointer = true;
			state.x = (int)x;
			state.y = (int)y;
			return;
		}
		state.editorPointer = true;
		const float density = std::max(SDL_GetWindowPixelDensity(EditorWindow()), 0.01f);
		editorX_ = x / density;
		editorY_ = y / density;
		SDL_Event event{};
		event.type = SDL_EVENT_MOUSE_MOTION;
		event.motion.windowID = SDL_GetWindowID(EditorWindow());
		event.motion.which = kTestMouse;
		event.motion.x = editorX_;
		event.motion.y = editorY_;
		SDL_PushEvent(&event);
	}
	void Press(bool editor, int bit, bool down) {
		if (!editor) {
			state.buttons = down ? state.buttons | bit : state.buttons & ~bit;
			return;
		}
		SDL_Event event{};
		event.type = down ? SDL_EVENT_MOUSE_BUTTON_DOWN : SDL_EVENT_MOUSE_BUTTON_UP;
		event.button.windowID = SDL_GetWindowID(EditorWindow());
		event.button.which = kTestMouse;
		event.button.button = bit == Mouse::Right ? SDL_BUTTON_RIGHT : SDL_BUTTON_LEFT;
		event.button.down = down;
		event.button.x = editorX_;
		event.button.y = editorY_;
		SDL_PushEvent(&event);
	}
	void Key(bool editor, SDL_Scancode key, bool down) {
		auto& keys = editor ? editorKeys_ : state.keys;
		keys[(size_t)key] = down;
		const auto held = [&keys](SDL_Scancode left, SDL_Scancode right, SDL_Keymod mod) { return keys[(size_t)left] || keys[(size_t)right] ? mod : SDL_KMOD_NONE; };
		SDL_Event event{};
		event.type = down ? SDL_EVENT_KEY_DOWN : SDL_EVENT_KEY_UP;
		event.key.windowID = Target(editor);
		event.key.scancode = key;
		event.key.mod = (SDL_Keymod)(held(SDL_SCANCODE_LCTRL, SDL_SCANCODE_RCTRL, SDL_KMOD_LCTRL) | held(SDL_SCANCODE_LSHIFT, SDL_SCANCODE_RSHIFT, SDL_KMOD_LSHIFT)
			| held(SDL_SCANCODE_LALT, SDL_SCANCODE_RALT, SDL_KMOD_LALT));
		event.key.key = SDL_GetKeyFromScancode(key, SDL_KMOD_NONE, true);
		event.key.down = down;
		// (押した時刻は、書いてある時刻ちょうど。気づくのは、それより後のゲーム処理になる: input::SetPrecisePressTime)
		event.key.which = kTestKeyboard;
		event.key.timestamp = SDL_GetTicksNS() - (Uint64)std::max<std::int64_t>(0, NowNs() - start_ - (std::int64_t)(acting_ * 1e9));
		SDL_SetModState(event.key.mod);
		SDL_PushEvent(&event);
	}
	void Wheel(bool editor, float amount) {
		SDL_Event event{};
		event.type = SDL_EVENT_MOUSE_WHEEL;
		event.wheel.windowID = Target(editor);
		event.wheel.which = kTestMouse;
		event.wheel.y = amount;
		SDL_PushEvent(&event);
	}
	// (イベントは文字を指すだけなので、文字は終わりまで残すこちらのものを渡す)
	void Text(bool editor, bool composing, const std::string& text) {
		SDL_Event event{};
		event.text.windowID = Target(editor); // (TEXT_EDITING も同じ場所)
		if (composing) {
			event.type = SDL_EVENT_TEXT_EDITING;
			event.edit.text = text.c_str();
			event.edit.start = event.edit.length = -1;
		}
		else {
			event.type = SDL_EVENT_TEXT_INPUT;
			event.text.text = text.c_str();
		}
		SDL_PushEvent(&event);
	}

	static void CloseEditor() {
		SDL_Event event{};
		event.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
		event.window.windowID = Target(true);
		SDL_PushEvent(&event);
	}

	static SDL_WindowID Target(bool editor) { return editor ? SDL_GetWindowID(EditorWindow()) : 0; }

	std::vector<Action> actions_;
	std::size_t next_ = 0;
	std::int64_t start_ = 0;
	double acting_ = 0; // 今行っている操作の時刻 (秒)
	std::array<bool, SDL_SCANCODE_COUNT> editorKeys_{}; // エディターのウィンドウで押しているキー
	float editorX_ = 0, editorY_ = 0;
	std::string dropped_; // 落としたことにしたファイル
};

Script& Steps() {
	static Script script;
	return script;
}

// OS の代わりに使うクリップボード (使わなければ空)
std::optional<std::string>& Private() {
	static std::optional<std::string> text;
	return text;
}

} // namespace

void RunTestInput() { Steps().Run(); }

TestInput& TestInputState() { return Steps().state; }

std::string ClipboardText() {
	if (Private()) { return *Private(); }
	char* clip = SDL_GetClipboardText();
	std::string text = clip != nullptr ? clip : "";
	SDL_free(clip);
	return text;
}

void SetClipboardText(const std::string& text) {
	if (Private()) { *Private() = text; }
	else { SDL_SetClipboardText(text.c_str()); }
}

void UsePrivateClipboard() {
	if (!Private()) { Private().emplace(); }
}

bool Rehearsal(const std::string& what) {
	if (!Private()) { return false; }
	Log("[TMG] test: skipped " + what);
	return true;
}

} // namespace tmg::sdl
