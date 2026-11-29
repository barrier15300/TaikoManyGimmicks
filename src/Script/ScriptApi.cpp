#include "Script/ScriptApi.h"
#include "App/GameContext.h"
#include "Script/ScriptResources.h"
#include "Script/SkinElements.h"
#include "Util/Encoding.h"
#include "Util/FileIo.h"
#include "Util/MathEx.h"
#include "Util/NumberParse.h"

// (Lua は C++ としてコンパイルしているので、extern "C" で囲まない。エラーは例外で飛び、ここの関数のデストラクターも動く)
#include <lua.h>
#include <lauxlib.h>

namespace tmg {

namespace {

constexpr const char* kImageType = "tmg.image";
constexpr const char* kFontType = "tmg.font";
constexpr const char* kModules = "tmg.modules"; // require したもの (レジストリ)
constexpr const char* kRandomSeed = "tmg.randomseed"; // math.randomseed (スクリプトに書き換えられる前のもの。レジストリ)
constexpr double kMaxCoordinate = 1e6;          // これより大きい座標は描かない (画面のはるか外)
constexpr int kMaxSheet = 4096;                 // 画像を分ける数の上限 (縦・横それぞれ)
constexpr int kMaxFontSize = 1024;
constexpr size_t kMaxClickAreas = 4096;

SkinElements& Elements(lua_State* L) { return *static_cast<SkinElements*>(ScriptState::Owner(L)); }
const Localization& Lang(lua_State* L) { return Elements(L).Context().lang; }

int Error(lua_State* L, const std::string& message) { return luaL_error(L, "%s", message.c_str()); }

void RequireDrawing(lua_State* L) {
	if (!Elements(L).IsDrawing()) { Error(L, Lang(L).Tr("描く関数は draw の中でだけ使えます")); }
}

// ---- 引数 ----

// 座標など。数でない・無限大・大きすぎる値があれば false (描かない)
bool Finite(std::initializer_list<double> values) {
	return std::all_of(values.begin(), values.end(), [](double v) { return std::isfinite(v) && std::abs(v) <= kMaxCoordinate; });
}
// 整数 (小数は切り捨て。範囲に収める。数でない値 (NaN) は最小)
int ToInt(double value, int low, int high) {
	if (!(value >= low)) { return low; }
	return value >= high ? high : (int)std::floor(value);
}
int ArgInt(lua_State* L, int index, int low, int high) { return ToInt(luaL_checknumber(L, index), low, high); }
int OptInt(lua_State* L, int index, int fallback, int low, int high) { return lua_isnoneornil(L, index) ? fallback : ArgInt(L, index, low, high); }
Color OptColor(lua_State* L, int index, Color fallback) { return (Color)OptInt(L, index, (int)fallback, 0, 0xFFFFFF); }
std::string ArgString(lua_State* L, int index) {
	size_t length = 0;
	const char* text = luaL_tolstring(L, index, &length); // (数などもそのまま文字にする)
	std::string result(text, length);
	lua_pop(L, 1);
	return result;
}

// 描き方をまとめた表 ({ alpha = 128, scale = 2 } など) を読む。知らない名前・数でない値はエラー (書き間違いに気づけるように)
class Options {
public:
	enum class Align { Left, Center, Right };
	int frame = 0;
	int alpha = 255;
	double scaleX = 1, scaleY = 1;
	double angle = 0;              // (度)
	double anchorX = 0.5, anchorY = 0.5; // 画像のどこを (x, y) に置くか (0〜1)
	std::optional<std::array<double, 4>> rect; // 画像の一部 (x, y, 幅, 高さ)
	std::optional<double> step;    // 数字の間隔 (px)
	double stretch = 0;            // 数字を上へ伸ばす量 (高さの何倍か)
	std::optional<Align> align;
	std::optional<Color> color, edge;
	std::optional<Color> barline, branchBarline; // 小節線の色
	bool fill = true;
	double thickness = 1;

	// allowed: 使ってよい名前 (空白区切り)
	void Read(lua_State* L, int index, std::string_view allowed) {
		if (lua_isnoneornil(L, index)) { return; }
		luaL_checktype(L, index, LUA_TTABLE);
		lua_pushnil(L);
		while (lua_next(L, index) != 0) {
			// (名前が文字列でないときは、文字列に直さない (lua_next が狂う))
			const std::string_view key = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : "?";
			if (!Allowed(allowed, key)) { Error(L, Lang(L).Format("「{0}」という指定はありません (使えるのは {1})", std::string(key), std::string(allowed))); }
			Set(L, key);
			lua_pop(L, 1);
		}
	}

private:
	static bool Allowed(std::string_view allowed, std::string_view key) {
		for (size_t at = allowed.find(key); at != std::string_view::npos; at = allowed.find(key, at + 1)) {
			const size_t end = at + key.size();
			if ((at == 0 || allowed[at - 1] == ' ') && (end == allowed.size() || allowed[end] == ' ')) { return true; }
		}
		return false;
	}
	static double Number(lua_State* L, std::string_view key) {
		if (lua_type(L, -1) != LUA_TNUMBER) { Error(L, Lang(L).Format("「{0}」には数を書いてください", std::string(key))); }
		return lua_tonumber(L, -1);
	}
	void Set(lua_State* L, std::string_view key) {
		if (key == "frame") { frame = ToInt(Number(L, key), -1, INT_MAX); }
		else if (key == "alpha") { alpha = ToInt(Number(L, key), 0, 255); }
		else if (key == "scale") { scaleX *= Number(L, key), scaleY *= lua_tonumber(L, -1); }
		else if (key == "scale_x") { scaleX *= Number(L, key); }
		else if (key == "scale_y") { scaleY *= Number(L, key); }
		else if (key == "angle") { angle = Number(L, key); }
		else if (key == "anchor_x") { anchorX = Number(L, key); }
		else if (key == "anchor_y") { anchorY = Number(L, key); }
		else if (key == "step") { step = Number(L, key); }
		else if (key == "stretch") { stretch = Number(L, key); }
		else if (key == "thickness") { thickness = Number(L, key); }
		else if (key == "color") { color = (Color)ToInt(Number(L, key), 0, 0xFFFFFF); }
		else if (key == "edge") { edge = (Color)ToInt(Number(L, key), 0, 0xFFFFFF); }
		else if (key == "barline") { barline = (Color)ToInt(Number(L, key), 0, 0xFFFFFF); }
		else if (key == "branch_barline") { branchBarline = (Color)ToInt(Number(L, key), 0, 0xFFFFFF); }
		else if (key == "fill") { fill = lua_toboolean(L, -1) != 0; }
		else if (key == "align") {
			const std::string_view text = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "";
			if (text == "left") { align = Align::Left; }
			else if (text == "center") { align = Align::Center; }
			else if (text == "right") { align = Align::Right; }
			else { Error(L, Lang(L).Tr("align には \"left\"・\"center\"・\"right\" のどれかを書いてください")); }
		}
		else if (key == "rect") {
			std::array<double, 4> values{};
			const bool isTable = lua_istable(L, -1);
			for (int i = 0; i < 4; ++i) {
				if (!isTable || lua_rawgeti(L, -1, i + 1) != LUA_TNUMBER) { Error(L, Lang(L).Tr("rect には { x, y, 幅, 高さ } の 4 つの数を書いてください")); }
				values[(size_t)i] = lua_tonumber(L, -1);
				lua_pop(L, 1);
			}
			rect = values;
		}
	}
};

// 濃さ (0〜255) で描く間だけ、重ね方を変える。255 なら画像・図形をそのまま描く
class AlphaScope {
public:
	explicit AlphaScope(int alpha) : changed_(alpha < 255) {
		if (changed_) { gfx::SetBlend(gfx::Blend::Alpha, alpha); }
	}
	~AlphaScope() {
		if (changed_) { gfx::SetBlend(gfx::Blend::Normal); }
	}
	AlphaScope(const AlphaScope&) = delete;
	AlphaScope& operator=(const AlphaScope&) = delete;

private:
	bool changed_;
};

// ---- 画像 ----

const ScriptImage& ArgImage(lua_State* L) { return **static_cast<const ScriptImage**>(luaL_checkudata(L, 1, kImageType)); }
const ScriptFont& ArgFont(lua_State* L) { return **static_cast<const ScriptFont**>(luaL_checkudata(L, 1, kFontType)); }

// 画像:draw(x, y [, コマか、描き方の表])
int LImageDraw(lua_State* L) {
	RequireDrawing(L);
	const ScriptImage& image = ArgImage(L);
	const double x = luaL_checknumber(L, 2), y = luaL_checknumber(L, 3);
	Options o;
	if (lua_type(L, 4) == LUA_TNUMBER) { o.frame = ArgInt(L, 4, -1, INT_MAX); }
	else { o.Read(L, 4, "frame alpha scale scale_x scale_y angle anchor_x anchor_y rect"); }
	const Texture* frame = image.Frame(o.frame);
	if (frame == nullptr || o.alpha == 0) { return 0; }
	Texture part;
	double width = image.width * o.scaleX, height = image.height * o.scaleY;
	if (o.rect) {
		// (元の範囲は、コマの中に収める)
		const auto& r = *o.rect;
		const int sx = ToInt(r[0], 0, frame->Width()), sy = ToInt(r[1], 0, frame->Height());
		const int sw = ToInt(r[2], 0, frame->Width() - sx), sh = ToInt(r[3], 0, frame->Height() - sy);
		if (sw <= 0 || sh <= 0) { return 0; }
		part = frame->Sub(sx, sy, sw, sh);
		frame = &part;
		width = sw * o.scaleX;
		height = sh * o.scaleY;
	}
	if (!Finite({ x, y, width, height, o.angle, o.anchorX, o.anchorY }) || frame->Width() <= 0 || frame->Height() <= 0) { return 0; }
	const AlphaScope blend(o.alpha);
	if (o.angle == 0 && width > 0 && height > 0) {
		const double left = x - width * o.anchorX, top = y - height * o.anchorY;
		frame->DrawExtend((float)left, (float)top, (float)(left + width), (float)(top + height));
		return 0;
	}
	frame->DrawRotate3((float)x, (float)y, (float)(frame->Width() * o.anchorX), (float)(frame->Height() * o.anchorY),
		width / frame->Width(), height / frame->Height(), o.angle * std::numbers::pi / 180);
	return 0;
}

// 画像:number(値, x, y [, 描き方の表])  0〜9 のコマの画像で数を描く
int LImageNumber(lua_State* L) {
	RequireDrawing(L);
	const ScriptImage& image = ArgImage(L);
	const double value = luaL_checknumber(L, 2), x = luaL_checknumber(L, 3), y = luaL_checknumber(L, 4);
	Options o;
	o.Read(L, 5, "step align alpha scale scale_x scale_y stretch");
	const double width = image.width * o.scaleX, height = image.height * o.scaleY;
	const double step = o.step.value_or(image.width) * o.scaleX;
	if (o.alpha == 0 || image.frames.size() < 10 || !std::isfinite(value) || !Finite({ x, y, step, width, height, o.stretch * height })) { return 0; }
	// (符号は描かない。大きすぎる数は収める)
	const std::string digits = std::to_string((long long)(std::min)(std::floor(std::abs(value)), 9e15));
	// x は、左そろえなら左端の数字・右そろえなら右端の数字・中央そろえなら全体の、真ん中
	const double span = step * (double)(digits.size() - 1);
	const Options::Align align = o.align.value_or(Options::Align::Right);
	const double first = align == Options::Align::Left ? x : align == Options::Align::Center ? x - span / 2 : x - span;
	const AlphaScope blend(o.alpha);
	// 1 の位から順に描く (左の数字ほど手前)
	for (size_t i = digits.size(); i-- > 0;) {
		const Texture* texture = image.Frame(digits[i] - '0');
		const double center = first + step * (double)i;
		if (texture != nullptr) {
			texture->DrawExtend((float)(center - width / 2), (float)(y - height / 2 - height * o.stretch), (float)(center + width / 2), (float)(y + height / 2));
		}
	}
	return 0;
}

// 画像.width・height・frames
int LImageIndex(lua_State* L) {
	const ScriptImage& image = ArgImage(L);
	const std::string_view key = luaL_checkstring(L, 2);
	if (key == "width") { lua_pushnumber(L, image.width); }
	else if (key == "height") { lua_pushnumber(L, image.height); }
	else if (key == "frames") { lua_pushinteger(L, (lua_Integer)image.frames.size()); }
	else {
		lua_pushvalue(L, 2);
		lua_rawget(L, lua_upvalueindex(1)); // (関数の表)
	}
	return 1;
}

// ---- 文字 ----

// フォント:draw(文, x, y [, 描き方の表])  x, y は左上 (そろえが center・right なら、上の真ん中・右上)
int LFontDraw(lua_State* L) {
	RequireDrawing(L);
	const ScriptFont& font = ArgFont(L);
	const std::string text = ArgString(L, 2);
	double x = luaL_checknumber(L, 3);
	const double y = luaL_checknumber(L, 4);
	Options o;
	o.Read(L, 5, "color edge align alpha");
	if (!font.font.IsValid() || o.alpha == 0 || !Finite({ x, y })) { return 0; }
	if (o.align && *o.align != Options::Align::Left) { x -= font.font.Width(text) * (*o.align == Options::Align::Center ? 0.5 : 1.0); }
	const AlphaScope blend(o.alpha);
	font.font.Draw((float)x, (float)y, text, o.color.value_or(Rgb(255, 255, 255)), o.edge.value_or(Rgb(0, 0, 0)));
	return 0;
}

int LFontWidth(lua_State* L) {
	const ScriptFont& font = ArgFont(L);
	lua_pushinteger(L, font.font.IsValid() ? font.font.Width(ArgString(L, 2)) : 0);
	return 1;
}

int LFontIndex(lua_State* L) {
	const ScriptFont& font = ArgFont(L);
	const std::string_view key = luaL_checkstring(L, 2);
	if (key == "size") { lua_pushinteger(L, font.size); }
	else {
		lua_pushvalue(L, 2);
		lua_rawget(L, lua_upvalueindex(1));
	}
	return 1;
}

// ---- gfx (図形・設定) ----

int LRgb(lua_State* L) {
	lua_pushinteger(L, (lua_Integer)Rgb(ArgInt(L, 1, 0, 255), ArgInt(L, 2, 0, 255), ArgInt(L, 3, 0, 255)));
	return 1;
}

// gfx.text(文, x, y [, 色, 濃さ]): 既定のフォント (16px)
int LText(lua_State* L) {
	RequireDrawing(L);
	const std::string text = ArgString(L, 1);
	const double x = luaL_checknumber(L, 2), y = luaL_checknumber(L, 3);
	const Color color = OptColor(L, 4, Rgb(255, 255, 255));
	const int alpha = OptInt(L, 5, 255, 0, 255);
	if (alpha == 0 || !Finite({ x, y })) { return 0; }
	const AlphaScope blend(alpha);
	gfx::DrawString((float)x, (float)y, text, color);
	return 0;
}

// gfx.rect(x1, y1, x2, y2, 色 [, 描き方の表])
int LRect(lua_State* L) {
	RequireDrawing(L);
	const double x1 = luaL_checknumber(L, 1), y1 = luaL_checknumber(L, 2), x2 = luaL_checknumber(L, 3), y2 = luaL_checknumber(L, 4);
	const Color color = OptColor(L, 5, Rgb(255, 255, 255));
	Options o;
	o.Read(L, 6, "alpha fill");
	if (o.alpha == 0 || !Finite({ x1, y1, x2, y2 })) { return 0; }
	const AlphaScope blend(o.alpha);
	gfx::DrawBox((int)std::floor(x1), (int)std::floor(y1), (int)std::floor(x2), (int)std::floor(y2), color, o.fill);
	return 0;
}

// gfx.line(x1, y1, x2, y2, 色 [, 描き方の表])
int LLine(lua_State* L) {
	RequireDrawing(L);
	const double x1 = luaL_checknumber(L, 1), y1 = luaL_checknumber(L, 2), x2 = luaL_checknumber(L, 3), y2 = luaL_checknumber(L, 4);
	const Color color = OptColor(L, 5, Rgb(255, 255, 255));
	Options o;
	o.Read(L, 6, "alpha thickness");
	if (o.alpha == 0 || !Finite({ x1, y1, x2, y2, o.thickness }) || o.thickness <= 0) { return 0; }
	const AlphaScope blend(o.alpha);
	gfx::DrawLine((float)x1, (float)y1, (float)x2, (float)y2, color, (float)o.thickness);
	return 0;
}

// gfx.circle(x, y, 半径, 色 [, 描き方の表])
int LCircle(lua_State* L) {
	RequireDrawing(L);
	const double x = luaL_checknumber(L, 1), y = luaL_checknumber(L, 2), radius = luaL_checknumber(L, 3);
	const Color color = OptColor(L, 4, Rgb(255, 255, 255));
	Options o;
	o.Read(L, 5, "alpha fill thickness");
	if (o.alpha == 0 || !Finite({ x, y, radius, o.thickness }) || radius <= 0) { return 0; }
	const AlphaScope blend(o.alpha);
	gfx::DrawCircle((float)x, (float)y, (float)radius, color, o.fill, (float)o.thickness);
	return 0;
}

int LBright(lua_State* L) {
	RequireDrawing(L);
	gfx::SetBright(ArgInt(L, 1, 0, 255), ArgInt(L, 2, 0, 255), ArgInt(L, 3, 0, 255));
	return 0;
}
int LAddColor(lua_State* L) {
	RequireDrawing(L);
	gfx::SetAddColor(ArgInt(L, 1, -255, 255), ArgInt(L, 2, -255, 255), ArgInt(L, 3, -255, 255));
	return 0;
}
// gfx.clip([x1, y1, x2, y2]): 描く範囲。省くと限らない
int LClip(lua_State* L) {
	RequireDrawing(L);
	if (lua_isnoneornil(L, 1)) {
		gfx::ResetClip();
		return 0;
	}
	const int limit = (int)kMaxCoordinate;
	gfx::SetClip(ArgInt(L, 1, -limit, limit), ArgInt(L, 2, -limit, limit), ArgInt(L, 3, -limit, limit), ArgInt(L, 4, -limit, limit));
	return 0;
}

// ---- 音符 ----

// notes([x1, y1, x2, y2]): このフレームに描く音符を奥から順に返す (for type, x, y, size, name, end_x, end_y in notes() do … end。小節線だけのものを除く)
//   name: 音符の名前 (SeNotes の番号。無ければ nil)。end_x・end_y: 連打 (5・6) の終わりの位置 (ほかは nil)
//   範囲を渡すと、位置がその中にある音符だけ (連打は、頭から終わりまでのどこかが x の範囲に入るもの)。音符が多い譜面でも Lua で全部を見ないように
int LNotesNext(lua_State* L) {
	if (Elements(L).View() == nullptr) { return 0; }
	const ScreenView& view = *Elements(L).View();
	const double x1 = lua_tonumber(L, lua_upvalueindex(2)), y1 = lua_tonumber(L, lua_upvalueindex(3));
	const double x2 = lua_tonumber(L, lua_upvalueindex(4)), y2 = lua_tonumber(L, lua_upvalueindex(5));
	auto inside = [&](const NoteSprite& sprite) {
		const double x = view.originX + sprite.x, y = view.originY + sprite.y;
		if (!(y >= y1 && y <= y2)) { return false; }
		if (sprite.type == '5' || sprite.type == '6') {
			const double end = view.originX + sprite.rollEndX;
			return (std::min)(x, end) <= x2 && (std::max)(x, end) >= x1;
		}
		return x >= x1 && x <= x2;
	};
	size_t i = (size_t)lua_tointeger(L, lua_upvalueindex(1));
	while (i < view.notes.size() && (!view.notes[i].IsNote() || !inside(view.notes[i]))) { ++i; }
	lua_pushinteger(L, (lua_Integer)(i + 1));
	lua_replace(L, lua_upvalueindex(1));
	if (i >= view.notes.size()) { return 0; }
	const NoteSprite& sprite = view.notes[i];
	lua_pushlstring(L, &sprite.type, 1);
	lua_pushnumber(L, view.originX + sprite.x);
	lua_pushnumber(L, view.originY + sprite.y);
	lua_pushnumber(L, sprite.size);
	const std::vector<std::int8_t>& names = Elements(L).Context().session.seNotes;
	if (sprite.index >= 0 && sprite.index < (int)names.size() && names[(size_t)sprite.index] >= 0) { lua_pushinteger(L, names[(size_t)sprite.index]); }
	else { lua_pushnil(L); }
	if (sprite.type == '5' || sprite.type == '6') {
		lua_pushnumber(L, view.originX + sprite.rollEndX);
		lua_pushnumber(L, view.originY + sprite.rollEndY);
	}
	else {
		lua_pushnil(L);
		lua_pushnil(L);
	}
	return 7;
}
int LNotes(lua_State* L) {
	constexpr double kAll = std::numeric_limits<double>::infinity();
	const bool ranged = !lua_isnoneornil(L, 1);
	lua_pushinteger(L, 0);
	lua_pushnumber(L, ranged ? luaL_checknumber(L, 1) : -kAll);
	lua_pushnumber(L, ranged ? luaL_checknumber(L, 2) : -kAll);
	lua_pushnumber(L, ranged ? luaL_checknumber(L, 3) : kAll);
	lua_pushnumber(L, ranged ? luaL_checknumber(L, 4) : kAll);
	lua_pushcclosure(L, LNotesNext, 5);
	return 1;
}

// gfx.notes(音符の画像 [, 描き方の表]): このフレームの音符・小節線を全部描く (本体が速く描く)
int LGfxNotes(lua_State* L) {
	RequireDrawing(L);
	NoteLook look;
	look.frames = ArgImage(L).frames;
	Options o;
	o.Read(L, 2, "barline branch_barline");
	if (o.barline) { look.barline = *o.barline; }
	if (o.branchBarline) { look.branchBarline = *o.branchBarline; }
	Elements(L).DrawNotes(look);
	return 0;
}

// ---- 選曲画面の箱 ----

constexpr int kMaxBoxes = 201; // 一度に並べる箱の数の上限

// boxes([数]): 選曲画面の箱を、上 (前の曲) から順に返す (for box in boxes() do … end)
int LBoxesNext(lua_State* L) {
	const ScreenView* view = Elements(L).View();
	const int index = (int)lua_tointeger(L, lua_upvalueindex(1));
	if (view == nullptr || !view->box || index > lua_tointeger(L, lua_upvalueindex(2))) { return 0; }
	const std::optional<ScriptBox> item = view->box(index);
	if (!item) { return 0; }
	lua_pushinteger(L, index + 1);
	lua_replace(L, lua_upvalueindex(1));
	lua_createtable(L, 0, 10);
	const auto text = [L](const char* name, const std::string& value) {
		lua_pushlstring(L, value.data(), value.size());
		lua_setfield(L, -2, name);
	};
	const auto integer = [L](const char* name, int value) {
		lua_pushinteger(L, value);
		lua_setfield(L, -2, name);
	};
	const auto flag = [L](const char* name, bool value) {
		lua_pushboolean(L, value);
		lua_setfield(L, -2, name);
	};
	integer("offset", item->offset);
	lua_pushnumber(L, item->position);
	lua_setfield(L, -2, "position");
	integer("r", item->box->addR);
	integer("g", item->box->addG);
	integer("b", item->box->addB);
	flag("genre", item->box->IsGenre());
	if (item->box->IsGenre()) {
		text("title", item->box->genre->name);
		text("caption", item->box->genre->caption);
		flag("open", item->box->genre->open);
	}
	else if (item->song != nullptr) {
		text("title", item->song->title);
		text("subtitle", item->song->subtitle);
		lua_pushnumber(L, item->song->bpm);
		lua_setfield(L, -2, "bpm");
		ScriptValues::PushLevels(L, *item->song);
		lua_setfield(L, -2, "levels");
	}
	return 1;
}
int LBoxes(lua_State* L) {
	const int count = OptInt(L, 1, 13, 1, kMaxBoxes);
	lua_pushinteger(L, -(count / 2));
	lua_pushinteger(L, -(count / 2) + count - 1);
	lua_pushcclosure(L, LBoxesNext, 2);
	return 1;
}

// clickable(x1, y1, x2, y2, "box", 選んでいる箱からの数) / (…, "course", コースの名前) / (…, "back"): 選曲画面で、その範囲をクリックできるようにする。
// (…, "pause", 項目の番号 (1 から)): 一時停止の画面で、その項目を選べるようにする
int LClickable(lua_State* L) {
	RequireDrawing(L);
	ClickArea area;
	area.x1 = luaL_checknumber(L, 1);
	area.y1 = luaL_checknumber(L, 2);
	area.x2 = luaL_checknumber(L, 3);
	area.y2 = luaL_checknumber(L, 4);
	constexpr const char* kinds[] = { "box", "course", "back", "pause", nullptr };
	area.kind = (ClickArea::Kind)luaL_checkoption(L, 5, nullptr, kinds);
	if (area.kind == ClickArea::Kind::Box) { area.value = ArgInt(L, 6, -kMaxBoxes, kMaxBoxes); }
	if (area.kind == ClickArea::Kind::Pause) { area.value = ArgInt(L, 6, 1, PlaySession::PauseMenu::ItemCount) - 1; }
	if (area.kind == ClickArea::Kind::Course) {
		const auto names = ScriptValues::CourseNames();
		const auto name = std::find(names.begin(), names.end(), std::string_view(luaL_checkstring(L, 6)));
		if (name == names.end()) { return luaL_argerror(L, 6, lua_tostring(L, 6)); }
		area.value = (int)(name - names.begin());
	}
	if (Finite({ area.x1, area.y1, area.x2, area.y2 }) && Elements(L).ClickAreaCount() < kMaxClickAreas) { Elements(L).AddClickArea(area); }
	return 0;
}

// ---- ほか ----

// UTF-8 の文 (BOM は飛ばす) を読んで、関数にして積む (コンパイル済みのもの (バイトコード) は読まない)。失敗したらエラー
void LoadChunk(lua_State* L, std::string_view source, const std::string& name) {
	if (source.starts_with("\xEF\xBB\xBF")) { source.remove_prefix(3); }
	const std::string chunk = "@" + name;
	if (luaL_loadbufferx(L, source.data(), source.size(), chunk.c_str(), "t") != LUA_OK) { lua_error(L); }
}

// require(名前): スキンのフォルダの 名前.lua を読んで動かす (2 回目からは、前の結果)
int LRequire(lua_State* L) {
	const std::string name = luaL_checkstring(L, 1);
	lua_settop(L, 1);
	lua_getfield(L, LUA_REGISTRYINDEX, kModules);
	lua_pushvalue(L, 1);
	if (lua_rawget(L, 2) != LUA_TNIL) { return 1; }
	lua_pop(L, 1);
	const std::string file = name + ".lua";
	const auto path = Elements(L).ResolvePath(file);
	const auto source = path ? FileIo::ReadFileBytes(Encoding::ToPath(*path)) : std::nullopt;
	if (!source) { return Error(L, Lang(L).Format("スキンの「{0}」を読めませんでした", file)); }
	LoadChunk(L, *source, file);
	lua_call(L, 0, 1);
	if (lua_isnil(L, -1)) { // (何も返さないファイルも、2 回目は読まない)
		lua_pop(L, 1);
		lua_pushboolean(L, 1);
	}
	lua_pushvalue(L, 1);
	lua_pushvalue(L, -2);
	lua_rawset(L, 2);
	return 1;
}

// ease(割合 [, "in"・"out"・"inout"・"outin", 曲線]): 動きの緩急 (0〜1 を 0〜1 に)
int LEase(lua_State* L) {
	const double rate = luaL_checknumber(L, 1);
	constexpr const char* modes[] = { "in", "out", "inout", "outin", nullptr };
	constexpr const char* curves[] = { "linear", "sine", "quad", "cubic", "quart", "quint", "expo", "circ", "back", "elastic", "bounce", nullptr };
	constexpr EaseMode modeValues[] = { EaseMode::In, EaseMode::Out, EaseMode::InOut, EaseMode::OutIn };
	constexpr EaseCurve curveValues[] = { EaseCurve::Linear, EaseCurve::Sine, EaseCurve::Quad, EaseCurve::Cubic, EaseCurve::Quart, EaseCurve::Quint,
		EaseCurve::Expo, EaseCurve::Circ, EaseCurve::Back, EaseCurve::Elastic, EaseCurve::Bounce };
	const int mode = luaL_checkoption(L, 2, "out", modes);
	const int curve = luaL_checkoption(L, 3, "quad", curves);
	lua_pushnumber(L, Easing::Rate(rate, modeValues[mode], curveValues[curve]));
	return 1;
}

// print(…): 記録 (Skin.log) に書く
int LPrint(lua_State* L) {
	std::string line;
	for (int i = 1, count = lua_gettop(L); i <= count; ++i) { line += (i > 1 ? "\t" : "") + ArgString(L, i); }
	Elements(L).WriteLog(line);
	return 0;
}

// game.名前 (上の値 1 は、名前 → 表の番号)
int LGameIndex(lua_State* L) {
	lua_pushvalue(L, 2);
	if (lua_rawget(L, lua_upvalueindex(1)) != LUA_TNUMBER) { return Error(L, Lang(L).Format("game に「{0}」はありません", ArgString(L, 2))); }
	const ScriptValues::Value& value = ScriptValues::All()[(size_t)lua_tointeger(L, -1)];
	const ScriptValues::Source& source = Elements(L).Source();
	if (ScriptValues::Readable(value, source)) { value.push(L, source); }
	else { lua_pushnil(L); }
	return 1;
}
int LGameNewIndex(lua_State* L) { return Error(L, Lang(L).Tr("game の値は読むだけです (書き換えられません)")); }

// settings.<名前>: スキンの設定 (skinconfig.json の "Settings") の今の値 (オン・オフは真偽値、数は数、選ぶ項目は値の文字列)
int LSettingsIndex(lua_State* L) {
	const GameContext& ctx = Elements(L).Context();
	const std::string name = ArgString(L, 2);
	const SkinSetting* setting = ctx.skin.FindSetting(name);
	if (setting == nullptr) { return Error(L, Lang(L).Format("settings に「{0}」はありません (skinconfig.json の Settings に書いてください)", name)); }
	const std::string value = ctx.config.ValueOf(setting->info);
	switch (setting->info.type) {
	case SettingType::Bool:
		lua_pushboolean(L, value == "true");
		break;
	case SettingType::Int:
	case SettingType::Double: {
		double number = 0;
		NumberParse::TryDouble(value, number);
		if (setting->info.type == SettingType::Int) { lua_pushinteger(L, (lua_Integer)number); }
		else { lua_pushnumber(L, number); }
		break;
	}
	case SettingType::Choice:
	case SettingType::String:
		lua_pushlstring(L, value.data(), value.size());
		break;
	}
	return 1;
}
int LSettingsNewIndex(lua_State* L) { return Error(L, Lang(L).Tr("settings の値は読むだけです (遊ぶ人が設定画面の「スキン」のページで変えます)")); }

// 読むだけの表 (中身は空で、metatable の __index が値を返す) を、グローバルの name にする。
// __index には、スタックの一番上の関数を使う (取り除く)。書こうとしたら newIndex を呼ぶ
void SetReadOnlyGlobal(lua_State* L, const char* name, lua_CFunction newIndex) {
	lua_newtable(L);
	lua_insert(L, -2);
	lua_setfield(L, -2, "__index");
	lua_pushcfunction(L, newIndex);
	lua_setfield(L, -2, "__newindex");
	lua_pushboolean(L, 0);
	lua_setfield(L, -2, "__metatable"); // (スクリプトから metatable を触れないように)
	lua_newtable(L);
	lua_insert(L, -2);
	lua_setmetatable(L, -2);
	lua_setglobal(L, name);
}

// value_names(): game で読める名前の並び
int LValueNames(lua_State* L) {
	const auto values = ScriptValues::All();
	lua_createtable(L, (int)values.size(), 0);
	for (size_t i = 0; i < values.size(); ++i) {
		lua_pushstring(L, values[i].name);
		lua_rawseti(L, -2, (lua_Integer)(i + 1));
	}
	return 1;
}

// 種類 (画像・フォント) の metatable を作る。methods: 関数の表、index: 欄の値を返す関数
void OpenType(lua_State* L, const char* type, const luaL_Reg* methods, lua_CFunction index) {
	luaL_newmetatable(L, type);
	lua_pushboolean(L, 0);
	lua_setfield(L, -2, "__metatable"); // (スクリプトから触れないように)
	lua_newtable(L);
	luaL_setfuncs(L, methods, 0);
	lua_pushcclosure(L, index, 1);
	lua_setfield(L, -2, "__index");
	lua_pop(L, 1);
}

// ---- load (読むものの一覧) ----

// 積んである「読むもの」の指定 1 つ (文字列か表)
class ResourceSpec {
public:
	ResourceSpec(lua_State* L, int index, ScriptApi::LoadJob& job, std::string key) : L_(L), index_(index), job_(job), key_(std::move(key)) {}

	// 読んで、Lua に渡すものを積む
	void Push() {
		// 文字列だけなら、画像のファイル
		if (lua_type(L_, index_) == LUA_TSTRING) {
			PushImage(lua_tostring(L_, index_), {}, {}, 1, 1);
			return;
		}
		if (!lua_istable(L_, index_)) { Fail(Lang(L_).Tr("画像のパスか { … } で書いてください")); }
		if (Has("image")) {
			CheckKeys("image dx dy width height");
			PushImage(String("image"), OptNumber("width"), OptNumber("height"), (int)Number("dx", 1, 1, kMaxSheet), (int)Number("dy", 1, 1, kMaxSheet));
		}
		else if (Has("font") || Has("name")) {
			CheckKeys("font name size thick edge space");
			const std::string file = Has("font") ? Resolve(String("font")) : std::string();
			// (thick は半分にして使う。12 が標準)
			bool loaded = false;
			const ScriptFont& font = Elements(L_).Resources().Font(file, Has("name") ? String("name") : std::string(), (int)Number("size", 16, 1, kMaxFontSize),
				(int)(Number("thick", 12, 0, 128) / 2), (int)Number("edge", 0, 0, 64), (int)Number("space", 0, -256, 256), loaded);
			// (フォントのファイルは、一緒に配れないことも多い。既定のフォントで描けるので、ダイアログでは知らせない)
			if (!loaded) { Elements(L_).WriteLog(job_.name + ": load." + key_ + ": " + Lang(L_).Format("フォント「{0}」を読めませんでした (既定のフォントで描きます)", file)); }
			PushPointer(kFontType, &font);
		}
		else { Fail(Lang(L_).Tr("image・font・name のどれかが要ります")); }
	}

private:
	[[noreturn]] void Fail(const std::string& message) {
		Error(L_, "load." + key_ + ": " + message);
		std::abort(); // (luaL_error は戻らない)
	}
	void Problem(const std::string& message) { job_.problems.push_back(job_.name + ": load." + key_ + ": " + message); }

	bool Has(const char* name) {
		const bool has = lua_getfield(L_, index_, name) != LUA_TNIL;
		lua_pop(L_, 1);
		return has;
	}
	std::string String(const char* name) {
		if (lua_getfield(L_, index_, name) != LUA_TSTRING) { Fail(Lang(L_).Format("「{0}」には文字列を書いてください", name)); }
		std::string text = lua_tostring(L_, -1);
		lua_pop(L_, 1);
		return text;
	}
	std::optional<double> OptNumber(const char* name) {
		const int type = lua_getfield(L_, index_, name);
		const double value = lua_tonumber(L_, -1);
		if (type != LUA_TNIL && (type != LUA_TNUMBER || !Finite({ value }))) { Fail(Lang(L_).Format("「{0}」には数を書いてください", name)); }
		lua_pop(L_, 1);
		return type == LUA_TNIL ? std::nullopt : std::optional(value);
	}
	double Number(const char* name, double fallback, double low, double high) { return std::clamp(OptNumber(name).value_or(fallback), low, high); }
	void CheckKeys(std::string_view allowed) {
		lua_pushnil(L_);
		while (lua_next(L_, index_) != 0) {
			const std::string key = lua_type(L_, -2) == LUA_TSTRING ? lua_tostring(L_, -2) : "?";
			if ((" " + std::string(allowed) + " ").find(" " + key + " ") == std::string::npos) {
				Fail(Lang(L_).Format("「{0}」という指定はありません (使えるのは {1})", key, std::string(allowed)));
			}
			lua_pop(L_, 1);
		}
	}
	std::string Resolve(const std::string& relative) {
		const auto path = Elements(L_).ResolvePath(relative);
		if (!path) { Fail(Lang(L_).Format("「{0}」は使えません (スキンのフォルダの中のパスを / で区切って書いてください)", relative)); }
		return *path;
	}
	void PushImage(const std::string& relative, std::optional<double> width, std::optional<double> height, int dx, int dy) {
		const std::string path = Resolve(relative);
		bool loaded = false;
		const ScriptImage& image = Elements(L_).Resources().Image(path, dx, dy, width, height, loaded);
		if (!loaded) { Problem(Lang(L_).Format("画像「{0}」を読めませんでした", path)); }
		PushPointer(kImageType, &image);
	}
	template<class T>
	void PushPointer(const char* type, const T* object) {
		*static_cast<const T**>(lua_newuserdatauv(L_, sizeof(const T*), 0)) = object;
		luaL_setmetatable(L_, type);
	}

	lua_State* L_;
	int index_;
	ScriptApi::LoadJob& job_;
	std::string key_;
};

} // namespace

int ScriptApi::Open(lua_State* L) {
	lua_newtable(L);
	lua_setfield(L, LUA_REGISTRYINDEX, kModules);
	lua_getglobal(L, "math");
	lua_getfield(L, -1, "randomseed");
	lua_setfield(L, LUA_REGISTRYINDEX, kRandomSeed);
	lua_pop(L, 1);

	const luaL_Reg image[] = { { "draw", LImageDraw }, { "number", LImageNumber }, { nullptr, nullptr } };
	OpenType(L, kImageType, image, LImageIndex);
	const luaL_Reg font[] = { { "draw", LFontDraw }, { "width", LFontWidth }, { nullptr, nullptr } };
	OpenType(L, kFontType, font, LFontIndex);

	const luaL_Reg drawing[] = {
		{ "rgb", LRgb }, { "text", LText }, { "rect", LRect }, { "line", LLine }, { "circle", LCircle },
		{ "bright", LBright }, { "add_color", LAddColor }, { "clip", LClip }, { "notes", LGfxNotes }, { nullptr, nullptr },
	};
	lua_newtable(L);
	luaL_setfuncs(L, drawing, 0);
	lua_setglobal(L, "gfx");

	for (const luaL_Reg& function : { luaL_Reg{ "require", LRequire }, luaL_Reg{ "print", LPrint }, luaL_Reg{ "ease", LEase }, luaL_Reg{ "notes", LNotes },
		luaL_Reg{ "boxes", LBoxes }, luaL_Reg{ "clickable", LClickable }, luaL_Reg{ "value_names", LValueNames } }) {
		lua_register(L, function.name, function.func);
	}

	// game: 本体の値 (ScriptValues)。名前から表の番号を引く表を __index に持たせる
	const auto values = ScriptValues::All();
	lua_createtable(L, 0, (int)values.size());
	for (size_t i = 0; i < values.size(); ++i) {
		lua_pushinteger(L, (lua_Integer)i);
		lua_setfield(L, -2, values[i].name);
	}
	lua_pushcclosure(L, LGameIndex, 1);
	SetReadOnlyGlobal(L, "game", LGameNewIndex);
	// settings: スキンの設定
	lua_pushcfunction(L, LSettingsIndex);
	SetReadOnlyGlobal(L, "settings", LSettingsNewIndex);
	return 0;
}

int ScriptApi::Load(lua_State* L) {
	LoadJob& job = *static_cast<LoadJob*>(lua_touserdata(L, 1));
	// 要素ごとの環境で動かす (ほかの要素と、グローバルの名前がぶつからないように。無い名前は共通のグローバルを見る)
	LoadChunk(L, job.source, job.name);
	lua_newtable(L);
	lua_newtable(L);
	lua_pushglobaltable(L);
	lua_setfield(L, -2, "__index");
	lua_setmetatable(L, -2);
	lua_setupvalue(L, -2, 1); // (_ENV)
	lua_call(L, 0, 1);
	if (!lua_istable(L, -1)) { return Error(L, Lang(L).Format("{0}: 最後に return { … } で、draw などを入れた表を返してください", job.name)); }
	const int module = lua_gettop(L);

	// 返した表の中身 (書き間違いに気づけるように、知らない名前はエラー)
	lua_pushnil(L);
	while (lua_next(L, module) != 0) {
		const std::string key = lua_type(L, -2) == LUA_TSTRING ? lua_tostring(L, -2) : "?";
		std::optional<int>* slot = key == "start" ? &job.functions.start : key == "update" ? &job.functions.update : key == "hit" ? &job.functions.hit : key == "draw" ? &job.functions.draw : nullptr;
		if (slot == nullptr && key != "load") {
			return Error(L, Lang(L).Format("{0}: 返した表に「{1}」があります (使えるのは load・start・update・hit・draw)", job.name, key));
		}
		if (slot != nullptr) {
			if (!lua_isfunction(L, -1)) { return Error(L, Lang(L).Format("{0}: {1} には関数を書いてください", job.name, key)); }
			*slot = luaL_ref(L, LUA_REGISTRYINDEX);
		}
		else { lua_pop(L, 1); }
	}

	// 読むもの (load: 表か、表を返す関数)
	lua_newtable(L);
	const int resources = lua_gettop(L);
	int type = lua_getfield(L, module, "load");
	if (type == LUA_TFUNCTION) {
		lua_call(L, 0, 1);
		type = lua_type(L, -1);
	}
	if (type != LUA_TNIL && type != LUA_TTABLE) { return Error(L, Lang(L).Format("{0}: load には、読むものの表 (か、それを返す関数) を書いてください", job.name)); }
	if (type == LUA_TTABLE) {
		const int list = lua_gettop(L);
		lua_pushnil(L);
		while (lua_next(L, list) != 0) {
			const int value = lua_gettop(L);
			lua_pushvalue(L, value - 1); // (名前)
			ResourceSpec(L, value, job, ArgString(L, value - 1)).Push();
			lua_rawset(L, resources);
			lua_settop(L, value - 1);
		}
	}
	lua_pushvalue(L, resources);
	job.functions.resources = luaL_ref(L, LUA_REGISTRYINDEX);
	return 0;
}

int ScriptApi::CallHit(lua_State* L) {
	const HitRecord& hit = *static_cast<const HitRecord*>(lua_touserdata(L, 3));
	lua_settop(L, 2);
	lua_createtable(L, 0, 4);
	const char* judge = "roll";
	switch (hit.kind) {
	case HitKind::Good: judge = "good"; break;
	case HitKind::Ok:   judge = "ok"; break;
	case HitKind::Bad:  judge = "bad"; break;
	case HitKind::Roll: break;
	}
	lua_pushstring(L, judge);
	lua_setfield(L, -2, "judge");
	lua_pushlstring(L, &hit.noteType, 1);
	lua_setfield(L, -2, "type");
	lua_pushinteger(L, hit.score);
	lua_setfield(L, -2, "score");
	lua_pushnumber(L, hit.time);
	lua_setfield(L, -2, "time");
	lua_call(L, 2, 0);
	return 0;
}

int ScriptApi::SeedRandom(lua_State* L) {
	lua_getfield(L, LUA_REGISTRYINDEX, kRandomSeed);
	lua_pushvalue(L, 1);
	lua_call(L, 1, 0);
	return 0;
}

void ScriptApi::ResetDrawState() {
	gfx::SetBlend(gfx::Blend::Normal);
	gfx::SetBright(255, 255, 255);
	gfx::SetAddColor(0, 0, 0);
	gfx::SetFilter(gfx::Filter::Bilinear);
	gfx::ResetClip();
}

} // namespace tmg
