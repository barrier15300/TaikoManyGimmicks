#include "Script/SkinElements.h"
#include "App/GameContext.h"
#include "Core/Dialog.h"
#include "Script/SkinDraw.h"
#include "Util/Encoding.h"
#include "Util/FileIo.h"

// (Lua は C++ としてコンパイルしているので、extern "C" で囲まない)
#include <lua.h>
#include <lauxlib.h>

namespace tmg {

namespace {

constexpr const char* kLogName = "Skin.log";
constexpr size_t kMaxLog = 1024 * 1024; // 記録の大きさの上限 (毎フレーム print しても増え続けないように)
constexpr double kMaxDelta = 0.1;       // (秒) 止まっていた後に、動きが飛びすぎないように

SceneId SceneOf(SkinScreen screen) {
	switch (screen) {
	case SkinScreen::Title:      return SceneId::Title;
	case SkinScreen::SongSelect: return SceneId::SongSelect;
	case SkinScreen::Loading:    return SceneId::ChartLoad;
	case SkinScreen::Result:     return SceneId::Result;
	default:                     return SceneId::Playing;
	}
}

// エラーの 1 行目 (どこから呼んだかの前まで)
std::string FirstLine(const std::string& text) { return text.substr(0, text.find('\n')); }

bool IsScript(std::string_view name) { return name.ends_with(".lua"); }
bool IsWasm(std::string_view name) { return name.ends_with(".wasm"); }

} // namespace

SkinElements::SkinElements(GameContext& ctx) : ctx_(ctx) { source_.ctx = &ctx; }
SkinElements::~SkinElements() = default;

void SkinElements::Load(bool quiet, bool rereadAll) {
	for (Screen& screen : screens_) { screen.clear(); }
	noteLook_ = {};
	clickAreas_.clear();
	state_.reset();
	const bool sameSkin = loadedFolder_ == ctx_.skin.FolderName();
	loadedFolder_ = ctx_.skin.FolderName();
	resources_ = std::make_unique<ScriptResources>(sameSkin && !rereadAll ? std::move(resources_) : nullptr);
	screen_.reset();
	overlayShown_ = overlayDrawn_ = false; // (出ている一時停止の画面でも、読み直した要素の start を呼ぶ)
	hiddenFrom_.reset();
	log_.close();
	logStarted_ = false;

	std::vector<std::string> problems;
	for (size_t i = 0; i < screens_.size(); ++i) { LoadScreen((SkinScreen)i, problems); }
	resources_->DropPrevious();
	if (problems.empty()) { return; }
	constexpr size_t kMaxShown = 20;
	std::string text = ctx_.lang.Tr("スキンの要素 (elems) に、読めないところがありました:");
	for (size_t i = 0; i < problems.size(); ++i) {
		WriteLog(problems[i]);
		if (i < kMaxShown) { text += "\n" + FirstLine(problems[i]); }
	}
	if (problems.size() > kMaxShown) { text += ctx_.lang.Format("\nほか {0} 件", problems.size() - kMaxShown); }
	Dialog::Notify(text, "Skin", quiet);
}

void SkinElements::LoadScreen(SkinScreen id, std::vector<std::string>& problems) {
	currentScreen_ = id;
	const auto& names = ctx_.skin.Elems(id);
	if (!names) {
		// (一時停止の画面は書かなくてよい: 本体が描く)
		if (ctx_.skin.IsLoaded() && id != SkinScreen::Pause) { problems.push_back(ctx_.lang.Format("{0} に {1} がありません (この画面には何も描きません)", ctx_.skin.ConfigPath(), std::string(Skin::ScreenName(id)) + ".elems")); }
		return;
	}
	for (const std::string& name : *names) {
		if (!IsScript(name) && !IsWasm(name)) {
			problems.push_back(ctx_.lang.Format("{0} の {1}: 「{2}」は使えません (Lua のファイル (….lua) か WebAssembly (….wasm) を並べてください)", ctx_.skin.ConfigPath(), std::string(Skin::ScreenName(id)) + ".elems", name));
			continue;
		}
		Element element;
		element.name = name;
		if (IsWasm(name) ? LoadWasm(element, problems) : LoadScript(element, problems)) { screens_[(size_t)id].push_back(std::move(element)); }
	}
}

bool SkinElements::LoadScript(Element& element, std::vector<std::string>& problems) {
	const std::optional<std::string> path = ResolvePath(element.name);
	if (!path) {
		problems.push_back(ctx_.lang.Format("「{0}」は使えません (スキンのフォルダの中のパスを / で区切って書いてください)", element.name));
		return false;
	}
	ScriptApi::LoadJob job;
	job.name = element.name;
	if (auto source = FileIo::ReadFileBytes(Encoding::ToPath(*path))) { job.source = std::move(*source); }
	else {
		problems.push_back(ctx_.lang.Format("スキンの「{0}」を読めませんでした", element.name));
		return false;
	}
	std::string error;
	if (state_ == nullptr) {
		state_ = std::make_unique<ScriptState>(this, ctx_.lang.Tr("処理が長すぎるので止めました (終わらないループになっていないか確かめてください)"));
		if (state_->IsValid()) {
			lua_pushcfunction(state_->Get(), &ScriptApi::Open);
			if (!state_->Call(0, 0, ScriptState::LoadBudget, error)) { state_.reset(); }
		}
		else { state_.reset(); }
	}
	if (state_ != nullptr) {
		lua_pushcfunction(state_->Get(), &ScriptApi::Load);
		lua_pushlightuserdata(state_->Get(), &job);
		if (state_->Call(1, 0, ScriptState::LoadBudget, error)) {
			element.functions = job.functions;
			problems.insert(problems.end(), job.problems.begin(), job.problems.end());
			return true;
		}
	}
	// (メモリ不足など、どのファイルか書いていないエラーもある)
	problems.push_back(error.starts_with(element.name) ? error : element.name + ": " + error);
	return false;
}

bool SkinElements::LoadWasm(Element& element, std::vector<std::string>& problems) {
	const std::optional<std::string> path = ResolvePath(element.name);
	if (!path) {
		problems.push_back(ctx_.lang.Format("「{0}」は使えません (スキンのフォルダの中のパスを / で区切って書いてください)", element.name));
		return false;
	}
	std::optional<std::string> bytes = FileIo::ReadFileBytes(Encoding::ToPath(*path));
	if (!bytes) {
		problems.push_back(ctx_.lang.Format("スキンの「{0}」を読めませんでした", element.name));
		return false;
	}
	if (wasm_ == nullptr) { wasm_ = std::make_unique<WasmRuntime>(); }
	if (!wasm_->IsValid()) {
		problems.push_back(element.name + ": " + ctx_.lang.Tr("WebAssembly を動かす準備ができませんでした"));
		return false;
	}
	element.wasm = WasmElement::Load(*wasm_, *this, element.name, std::span(reinterpret_cast<const std::uint8_t*>(bytes->data()), bytes->size()), problems);
	return element.wasm != nullptr;
}

void SkinElements::ReportError(const std::string& where, const std::string& error) {
	WriteLog(where + ": " + error);
	message_ = ctx_.lang.Format("スキンの要素のエラー ({0}): {1}", where, FirstLine(error));
}

void SkinElements::CallStart(Element& element) {
	std::string error;
	if (element.wasm == nullptr) { Call(element, element.functions.start, "start"); }
	else if (!element.wasm->Start(error)) { ReportError(element.name + " start", error); }
}

void SkinElements::CallUpdate(Element& element) {
	std::string error;
	if (element.wasm == nullptr) {
		Call(element, element.functions.update, "update", [&](lua_State* L) {
			lua_pushnumber(L, source_.delta);
			return 1;
		});
	}
	else if (!element.wasm->Update(source_.delta, error)) { ReportError(element.name + " update", error); }
}

void SkinElements::CallHit(Element& element, const HitRecord& hit) {
	std::string error;
	if (element.wasm == nullptr) {
		Call(element, element.functions.hit, "hit", [&](lua_State* L) {
			lua_pushlightuserdata(L, const_cast<HitRecord*>(&hit)); // (読むだけ)
			return 1;
		}, &ScriptApi::CallHit);
	}
	else if (!element.wasm->Hit(hit, error)) { ReportError(element.name + " hit", error); }
}

void SkinElements::CallDraw(Element& element) {
	std::string error;
	if (element.wasm == nullptr) { Call(element, element.functions.draw, "draw"); }
	else if (!element.wasm->Draw(error)) { ReportError(element.name + " draw", error); }
}

bool SkinElements::HasDraw(const Element& element) {
	return element.wasm != nullptr ? element.wasm->Has(WasmElement::Export::Draw) : element.functions.draw.has_value();
}

std::optional<std::string> SkinElements::ResolvePath(std::string_view relative) const {
	// フォルダの外へ出られる書き方 (絶対パス・ドライブ・..) を断る
	if (relative.empty() || relative.find_first_of(std::string_view("\\:\0", 3)) != std::string_view::npos) { return std::nullopt; }
	for (size_t at = 0; at <= relative.size();) {
		const size_t slash = (std::min)(relative.find('/', at), relative.size());
		const std::string_view part = relative.substr(at, slash - at);
		if (part.empty() || part == "." || part == "..") { return std::nullopt; }
		at = slash + 1;
	}
	return ctx_.skin.ResourcePath(std::string(relative));
}

template<class PushMore>
void SkinElements::Call(Element& element, std::optional<int>& function, const char* what, PushMore pushMore, lua_CFunction via) {
	if (!function) { return; }
	// (ここで積むのは、Lua のメモリを使わないもの (番号・数・関数・ポインター) だけ。ScriptState::Call)
	lua_State* L = state_->Get();
	if (via != nullptr) { lua_pushcfunction(L, via); }
	lua_rawgeti(L, LUA_REGISTRYINDEX, *function);
	lua_rawgeti(L, LUA_REGISTRYINDEX, *element.functions.resources);
	const int args = (via != nullptr ? 2 : 1) + pushMore(L);
	std::string error;
	if (state_->Call(args, 0, ScriptState::CallBudget, error)) { return; }
	// エラーになった関数だけを外す (毎フレーム同じエラーを出し続けないように。スキンを読み直すと戻る)
	luaL_unref(L, LUA_REGISTRYINDEX, *function);
	function.reset();
	ReportError(element.name + " " + what, error);
}

void SkinElements::Call(Element& element, std::optional<int>& function, const char* what) {
	Call(element, function, what, [](lua_State*) { return 0; });
}

void SkinElements::CallHits(Screen& screen) {
	// 前のフレームから後に叩いたもの (古いものからなくなるので、残っている分だけ)
	const auto& hits = ctx_.session.hits.Hits();
	const std::uint64_t count = ctx_.session.hits.Count();
	const size_t fresh = (size_t)(std::min)(count - seenHits_, (std::uint64_t)hits.Size());
	seenHits_ = count;
	for (size_t i = hits.Size() - fresh; i < hits.Size(); ++i) {
		for (Element& element : screen) { CallHit(element, hits[i]); }
	}
}

// 演奏画面などを描く前に: 重ねて描く画面を、前のフレームで描かなかったなら、閉じたことにする
void SkinElements::FollowOverlayClosing() {
	if (!overlayDrawn_) { overlayShown_ = false; }
	overlayDrawn_ = false;
}

void SkinElements::BeginFrame(SkinScreen id) {
	Screen& screen = screens_[(size_t)id];
	const double clock = Clock::NowSec();
	if (id == SkinScreen::Pause) {
		// 重ねて描く画面: 前に描いた画面 (screen_) は変えない。時刻は出してからの実時間 (演奏の時計は止まっている)
		const bool shown = !overlayShown_;
		if (shown) {
			overlayShown_ = true;
			overlayStart_ = clock;
			overlayNow_ = 0;
		}
		overlayDrawn_ = true;
		ScriptValues::Source source;
		source.ctx = &ctx_;
		source.scene = SceneId::Playing;
		source.now = clock - overlayStart_;
		source.delta = shown ? 0 : std::clamp(source.now - overlayNow_, 0.0, kMaxDelta);
		overlayNow_ = source.now;
		source_ = source;
		if (shown) {
			resources_->ClearCanvases(id, false);
			ctx_.frameInput.BeginFrame(true); // (この画面を出したキーを、この画面で押したことにしない)
			for (Element& element : screen) { CallStart(element); }
		}
		for (Element& element : screen) { CallUpdate(element); }
		return;
	}
	FollowOverlayClosing();
	const double previous = screenNow_;
	const bool entered = screen_ != id || (id == SkinScreen::Playing && restarted_);
	if (entered) {
		screen_ = id;
		screenStart_ = clock;
	}
	if (id == SkinScreen::Playing) { restarted_ = false; }
	ctx_.frameInput.BeginFrame(entered);
	ScriptValues::Source source;
	source.ctx = &ctx_;
	source.scene = SceneOf(id);
	source.loading = view_->loading;
	source.now = clock - screenStart_;
	if (id == SkinScreen::Playing) {
		// (演奏の時計。録画の書き出しでも同じ時刻になる。まだ始まっていなければ 0)
		const double playing = ctx_.session.anim[Anim::NowTime];
		source.now = std::isfinite(playing) && playing != AnimationTimers::Never ? playing : 0;
	}
	// (画面に入った・時刻が戻ったときは 0)
	source.delta = entered ? 0 : std::clamp(source.now - previous, 0.0, kMaxDelta);
	screenNow_ = source.now;
	source_ = source;

	if (entered) {
		// (録画の書き出しでは、前に何を描いていたかで絵が変わらないように、ほかの画面と共通のキャンバスも消す)
		resources_->ClearCanvases(id, IsExporting());
		// 乱数の並びを譜面の種から決める (同じ演奏データの書き出しで、同じ絵になるように)
		const long long seed = id == SkinScreen::Playing ? (long long)ctx_.session.chart.ParseSeed : sys::NowNs();
		if (state_ != nullptr) {
			lua_State* L = state_->Get();
			std::string ignored;
			lua_pushcfunction(L, &ScriptApi::SeedRandom);
			lua_pushinteger(L, (lua_Integer)seed);
			state_->Call(1, 0, ScriptState::CallBudget, ignored);
		}
		for (Element& element : screen) {
			if (element.wasm != nullptr) { element.wasm->Seed((std::uint64_t)seed); }
		}
		seenHits_ = ctx_.session.hits.Count();
	}
	if (entered) {
		for (Element& element : screen) { CallStart(element); }
	}
	if (id == SkinScreen::Playing) { CallHits(screen); }
	for (Element& element : screen) { CallUpdate(element); }
}

void SkinElements::Draw(SkinScreen id, const ScreenView& view) {
	Screen& screen = screens_[(size_t)id];
	clickAreas_.clear();
	cursorHidden_ = false;
	if (screen.empty()) {
		if (id == SkinScreen::Pause) { overlayShown_ = overlayDrawn_ = true; }
		else {
			FollowOverlayClosing();
			screen_ = id;
		}
		return;
	}
	view_ = &view;
	currentScreen_ = id;
	BeginFrame(id);
	RefreshHidden();
	for (Element& element : screen) {
		if (!HasDraw(element) || element.hidden) { continue; }
		// (次の要素や本体の描き方に影響しないように、描く設定は元に戻す)
		const gfx::StateScope keep;
		SkinDraw::ResetState();
		drawing_ = true;
		CallDraw(element);
		drawing_ = false;
		// (閉じていないレイヤー・キャンバス (end_layer を忘れた・途中でエラーになった) は、ここで閉じる)
		while (SkinDraw::EndLayer(*this)) {}
	}
	view_ = nullptr;
	source_.loading = nullptr; // (読み込み画面の値は、その画面の Draw の間だけ生きている。後で読み直し (load) から読まれないように)
}

void SkinElements::RefreshHidden() {
	const std::string& list = ctx_.config.HiddenSkinElements;
	if (hiddenFrom_ == list) { return; }
	hiddenFrom_ = list;
	for (size_t s = 0; s < screens_.size(); ++s) {
		for (Element& element : screens_[s]) {
			element.hidden = ctx_.config.SkinElementHidden(ctx_.skin.FolderName(), Skin::ScreenName((SkinScreen)s), element.name);
		}
	}
}

void SkinElements::DrawNotes(const NoteLook& look) {
	noteLook_ = look;
	if (view_ == nullptr || !view_->drawNotes) { return; }
	const gfx::StateScope keep;
	SkinDraw::ResetState();
	view_->drawNotes(look);
}

bool SkinElements::IsExporting() const { return ctx_.skin.SeLogOf() != nullptr; }

bool SkinElements::SetMouse(double x, double y) {
	// (録画の書き出し中は、遊ぶ人のマウスを動かさない)
	if (IsExporting() || !input::SetMousePosition(x, y)) { return false; }
	ctx_.mouse.RefreshPosition(); // (この後の game.mouse_x・mouse_y が、動かした位置になるように)
	return true;
}

void SkinElements::HideCursor() {
	const bool editing = currentScreen_ == SkinScreen::Playing && ctx_.session.chart.ChartCreateMode;
	cursorHidden_ = !IsExporting() && !editing;
}

std::optional<int> SkinElements::KeyIndex(std::string_view name) {
	auto found = keyNames_.find(name);
	if (found == keyNames_.end()) { found = keyNames_.emplace(std::string(name), KeyConfig::ParseKeyName(name)).first; }
	return found->second;
}

std::optional<ClickArea> SkinElements::ClickAreaAt(SkinScreen screen, double x, double y) const {
	if (screen == SkinScreen::Pause ? !overlayShown_ : screen_ != screen) { return std::nullopt; }
	const auto area = std::find_if(clickAreas_.rbegin(), clickAreas_.rend(), [&](const ClickArea& a) { return a.Contains(x, y); });
	return area != clickAreas_.rend() ? std::optional(*area) : std::nullopt;
}

void SkinElements::WriteLog(std::string_view line) {
	if (!logStarted_) {
		log_.open(kLogName, std::ios::trunc | std::ios::binary);
		logStarted_ = true;
		logSize_ = 0;
	}
	if (logSize_ > kMaxLog) { return; }
	logSize_ += line.size() + 1;
	log_ << line << "\n";
	if (logSize_ > kMaxLog) { log_ << "(...)\n"; }
	log_.flush();
}

} // namespace tmg
