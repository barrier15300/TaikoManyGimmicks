#include "Script/ScriptApi.h"
#include "App/GameContext.h"
#include "Script/ScriptResources.h"
#include "Script/SkinDraw.h"
#include "Script/SkinElements.h"
#include "Script/SkinSound.h"
#include "Util/Encoding.h"
#include "Util/FileIo.h"
#include "Util/MathEx.h"
#include "Util/NumberParse.h"

// Lua とのつなぎは sol2 (third_party/sol2。CMake の tmg_sol2 が SOL_USING_CXX_LUA を決める)。
// Lua は C++ としてコンパイルしているので、Lua のエラーは例外で飛び、ここの関数のデストラクターも動く (sol2 はこの例外を受け止めない)。
//
// 気を付けること: Lua のエラーが飛んでいる間に Lua のスタックを減らすと、エラーの文が別の値に入れ替わる。
// sol2 には、デストラクターでスタックを片付けるもの (table::for_each など) があるので、エラーになりうる処理
// (Error・引数の確かめ・スキンの関数の呼び出し) は、その中では動かさない。表の中身は ForEachField で見る。
#include <sol/sol.hpp>

namespace tmg {

namespace {

constexpr const char* kModules = "tmg.modules"; // require したもの (レジストリ)
constexpr const char* kRandomSeed = "tmg.randomseed"; // math.randomseed (スクリプトに書き換えられる前のもの。レジストリ)

SkinElements& Elements(lua_State* L) { return *static_cast<SkinElements*>(ScriptState::Owner(L)); }
const Localization& Lang(lua_State* L) { return Elements(L).Context().lang; }

int Error(lua_State* L, const std::string& message) { return luaL_error(L, "%s", message.c_str()); }

// 引数 index のまちがいのエラー ("bad argument #6 to 'clickable' (…)"。luaL_argerror)
int ArgError(lua_State* L, int index, const std::string& message) { return luaL_argerror(L, index, message.c_str()); }

// 引数 index を省いたか、nil か
bool Absent(lua_State* L, int index) {
	const sol::type type = sol::type_of(L, index);
	return type == sol::type::none || type == sol::type::lua_nil;
}

// 本体の値 (ScriptValues) を Lua のスタックに積む
class LuaOut : public ScriptOut {
public:
	explicit LuaOut(lua_State* L) : L_(L) {}
	void Nil() override { sol::stack::push(L_, sol::lua_nil); }
	void Bool(bool value) override { sol::stack::push(L_, value); }
	void Integer(long long value) override { sol::stack::push(L_, value); }
	void Number(double value) override { sol::stack::push(L_, value); }
	void String(std::string_view value) override { sol::stack::push(L_, value); }
	void Table(const ScriptTable& table) override {
		sol::stack_table out(L_, sol::new_table((int)table.items.size(), (int)table.fields.size()));
		for (size_t i = 0; i < table.items.size(); ++i) {
			std::visit([&](const auto& value) { out.raw_set(i + 1, Lua(value)); }, table.items[i]);
		}
		for (const auto& [name, field] : table.fields) {
			std::visit([&](const auto& value) { out.raw_set(name, Lua(value)); }, field);
		}
	}

private:
	static sol::lua_nil_t Lua(std::monostate) { return sol::lua_nil; }
	template<class T>
	static const T& Lua(const T& value) { return value; }

	lua_State* L_;
};

// ---- 引数 (sol2 が読む型) ----
//
// Lua から呼ばれる関数は、引数を次の型で受け取る。読み方とエラーの文は Lua の luaL_check* と同じ
// (スキンの作者に見える文を変えないように。"bad argument #2 to 'draw' (number expected, got nil)" など)。
// sol2 は引数を全部確かめてから、左から順に読む。確かめはいつも通して、読むときに確かめる (左の引数から順に確かめて、初めのまちがいを知らせる)。
// 型は、スタックをいくつ使うか (Slots) と、読む関数 (Read) を持つ。引数の並びが決まっていない関数は、Read をインデックスで呼ぶ。

template<class T>
concept LuaArg = requires(lua_State* L, int index) {
	{ T::Slots } -> std::convertible_to<int>;
	{ T::Read(L, index) } -> std::same_as<T>;
};
template<LuaArg T, class Handler>
bool sol_lua_check(sol::types<T>, lua_State*, int, Handler&&, sol::stack::record& tracking) {
	tracking.use(T::Slots);
	return true;
}
template<LuaArg T>
T sol_lua_get(sol::types<T>, lua_State* L, int index, sol::stack::record& tracking) {
	tracking.use(T::Slots);
	return T::Read(L, index);
}

// 描く関数の初めに置く (スタックは使わない): draw の中でなければエラー
class Drawing {
public:
	static inline constexpr int Slots = 0;
	lua_State* L = nullptr;
	SkinElements* elements = nullptr;
	static Drawing Read(lua_State* L, int) {
		SkinElements& elements = Elements(L);
		if (!elements.IsDrawing()) { Error(L, Lang(L).Tr("描く関数は draw の中でだけ使えます")); }
		return { L, &elements };
	}
};

// 数 (luaL_checknumber: 数に読める文字列もよい)
class Number {
public:
	static inline constexpr int Slots = 1;
	double value = 0;
	static Number Read(lua_State* L, int index) { return { luaL_checknumber(L, index) }; }
	operator double() const { return value; }
};

// 省ける数 (省くか nil なら無し。ほかは Number と同じ)
class OptNumber {
public:
	static inline constexpr int Slots = 1;
	std::optional<double> value;
	static OptNumber Read(lua_State* L, int index) { return { Absent(L, index) ? std::nullopt : std::optional(Number::Read(L, index).value) }; }
};

// どの値も文字にしたもの (luaL_tolstring: 数は「1.0」、nil は「nil」など。__tostring も使う)
class Text {
public:
	static inline constexpr int Slots = 1;
	std::string value;
	static Text Read(lua_State* L, int index) {
		luaL_tolstring(L, index, nullptr);
		return { sol::stack::pop<std::string>(L) };
	}
};

// 文字列 (luaL_checkstring: 数もよい (その場で文字列にする))。
// value は Lua のスタックの文字列を指す (写さない。引数はスタックに残るので、呼ばれている間は使える)
class Name {
public:
	static inline constexpr int Slots = 1;
	std::string_view value;
	static Name Read(lua_State* L, int index) {
		size_t size = 0;
		const char* text = luaL_checklstring(L, index, &size);
		return { std::string_view(text, size) };
	}
};

// 表 (luaL_checktype)
class Table {
public:
	static inline constexpr int Slots = 1;
	lua_State* L = nullptr;
	int index = 0; // (スタックの位置。1 から)
	static Table Read(lua_State* L, int index) {
		luaL_checktype(L, index, LUA_TTABLE);
		return { L, lua_absindex(L, index) };
	}
};

// 省ける表 (省くか nil なら無し。ほかは Table と同じ)
class OptTable {
public:
	static inline constexpr int Slots = 1;
	std::optional<Table> table;
	static OptTable Read(lua_State* L, int index) { return { Absent(L, index) ? std::nullopt : std::optional(Table::Read(L, index)) }; }
};

// 種類 (画像など) の名前 (userdata の metatable の名前。エラーの文に出る: "tmg.image expected, got nil")
template<class T> constexpr const char* kTypeName = nullptr;
template<> constexpr const char* kTypeName<ScriptImage> = "tmg.image";
template<> constexpr const char* kTypeName<ScriptFont> = "tmg.font";
template<> constexpr const char* kTypeName<ScriptShader> = "tmg.shader";
template<> constexpr const char* kTypeName<ScriptVertexShader> = "tmg.vertex_shader";
template<> constexpr const char* kTypeName<ScriptModel> = "tmg.model";
template<> constexpr const char* kTypeName<ScriptSound> = "tmg.sound";

// load で読んだもの (画像など) を Lua に渡す userdata。中身は SkinElements が持つものを指すだけ (Lua が消しても、本体のものは消えない)
template<class T>
class Handle {
public:
	static_assert(kTypeName<T> != nullptr);
	static inline constexpr int Slots = 1;
	const T* object = nullptr;
	// 引数 (luaL_checkudata。種類が違えばエラー)
	static Handle Read(lua_State* L, int index) { return { *static_cast<const T**>(luaL_checkudata(L, index, kTypeName<T>)) }; }
	// 値 (表の中のものなど)。種類が違えば nullptr (luaL_testudata)
	static const T* Test(const sol::stack_object& value) {
		const auto* slot = static_cast<const T**>(luaL_testudata(value.lua_state(), value.stack_index(), kTypeName<T>));
		return slot != nullptr ? *slot : nullptr;
	}
	const T& operator*() const { return *object; }
	const T* operator->() const { return object; }
};
template<class T>
int sol_lua_push(sol::types<Handle<T>>, lua_State* L, const Handle<T>& handle) {
	*static_cast<const T**>(lua_newuserdatauv(L, sizeof(const T*), 0)) = handle.object;
	luaL_setmetatable(L, kTypeName<T>);
	return 1;
}

// 引数 index の名前が names の何番目か (省くと fallback (nullptr なら省けない)。無い名前はエラー。luaL_checkoption と同じ)
int CheckOption(lua_State* L, int index, const char* fallback, std::span<const char* const> names) {
	const std::string_view name = fallback != nullptr && Absent(L, index) ? std::string_view(fallback) : Name::Read(L, index).value;
	for (size_t i = 0; i < names.size(); ++i) {
		if (name == names[i]) { return (int)i; }
	}
	return ArgError(L, index, "invalid option '" + std::string(name) + "'");
}

// ---- 表の値 ----

bool Finite(std::initializer_list<double> values) { return SkinDraw::Finite(values); }
int ToInt(double value, int low, int high) { return SkinDraw::ToInt(value, low, high); }

// 表 (スタックの table) の中身を順に fn(名前, 値) に渡す (lua_next の順)。fn が積んだものは、1 つごとに片付ける
// (fn はエラーにしてよい。ここではデストラクターでスタックを動かさない)
template<class F>
void ForEachField(lua_State* L, int table, F&& fn) {
	table = lua_absindex(L, table);
	lua_pushnil(L);
	while (lua_next(L, table) != 0) {
		const int top = lua_gettop(L);
		fn(sol::stack_object(L, top - 1), sol::stack_object(L, top));
		lua_settop(L, top - 1);
	}
}

// 表の名前 (キー) の文字 (文字列でなければ "?"。数などを文字列に直すと lua_next が狂うので、直さない)
std::string_view KeyName(const sol::stack_object& key) { return key.get_type() == sol::type::string ? key.as<std::string_view>() : "?"; }

// 表 (スタックの table) の name の値を積む (lua_getfield と同じく、metatable の __index も見る)
sol::stack_object PushField(lua_State* L, int table, const char* name) {
	lua_getfield(L, table, name);
	return sol::stack_object(L, -1);
}

// 表の長さ (luaL_len: __len も使う)
lua_Integer Length(const sol::stack_object& table) { return luaL_len(table.lua_state(), table.stack_index()); }

// 並び (表) の i 番目の数 (数でなければ無し / NaN)
std::optional<double> OptNumberAt(const sol::stack_object& table, lua_Integer i) {
	const sol::optional<double> number = sol::stack_table(table.lua_state(), table.stack_index()).raw_get<sol::optional<double>>(i);
	return number ? std::optional(*number) : std::nullopt;
}
double NumberAt(const sol::stack_object& table, lua_Integer i) { return OptNumberAt(table, i).value_or(std::numeric_limits<double>::quiet_NaN()); }

// 値の真偽 (Lua の決まりどおり、nil と false のほかは真。sol2 の as<bool> は Debug ビルドで型を確かめてしまうので使わない)
bool Truthy(const sol::stack_object& value) { return lua_toboolean(value.lua_state(), value.stack_index()) != 0; }

// 値の文字列 (文字列でなければ空)
std::string StringOf(const sol::stack_object& value) { return value.get_type() == sol::type::string ? value.as<std::string>() : std::string(); }

// key が allowed (空白区切りの名前) にあるか
bool Allowed(std::string_view allowed, std::string_view key) {
	for (size_t at = allowed.find(key); at != std::string_view::npos; at = allowed.find(key, at + 1)) {
		const size_t end = at + key.size();
		if ((at == 0 || allowed[at - 1] == ' ') && (end == allowed.size() || allowed[end] == ' ')) { return true; }
	}
	return false;
}

// 値 (名前 key の値) を数として読む (数でなければエラー)
double NumberOf(const sol::stack_object& value, std::string_view key) {
	lua_State* L = value.lua_state();
	if (value.get_type() != sol::type::number) { Error(L, Lang(L).Format("「{0}」には数を書いてください", std::string(key))); }
	return value.as<double>();
}
// 値 (名前 key の値) を色 (0xRRGGBB) として読む
Color ColorOf(const sol::stack_object& value, std::string_view key) { return (Color)ToInt(NumberOf(value, key), 0, 0xFFFFFF); }
// 省ける色の引数
Color ColorOr(const OptNumber& color, Color fallback) { return color.value ? (Color)ToInt(*color.value, 0, 0xFFFFFF) : fallback; }

// 名前の並びを「a・b・c」にする (エラーの知らせ用)
std::string JoinNames(std::span<const char* const> names) {
	std::string text;
	for (const char* name : names) { text += (text.empty() ? "" : "・") + std::string(name); }
	return text;
}

// 重ね方の名前
gfx::Blend BlendOf(const sol::stack_object& value) {
	lua_State* L = value.lua_state();
	const std::string name = StringOf(value);
	const auto names = SkinDraw::BlendNames();
	for (size_t i = 0; i < names.size(); ++i) {
		if (name == names[i]) { return SkinDraw::BlendAt((int)i); }
	}
	Error(L, Lang(L).Format("blend には {0} のどれかを書いてください", JoinNames(names)));
	return gfx::Blend::Normal;
}

// エフェクトの値の名前と、SkinEffect の数の欄
constexpr std::pair<std::string_view, std::optional<double> SkinEffect::*> kEffectNumbers[] = {
	{ "radius", &SkinEffect::radius }, { "strength", &SkinEffect::strength }, { "threshold", &SkinEffect::threshold },
	{ "x", &SkinEffect::x }, { "y", &SkinEffect::y }, { "size", &SkinEffect::size }, { "alpha", &SkinEffect::alpha },
	{ "brightness", &SkinEffect::brightness }, { "contrast", &SkinEffect::contrast }, { "saturation", &SkinEffect::saturation },
	{ "hue", &SkinEffect::hue }, { "padding", &SkinEffect::padding },
};

// params = { 1, 2, … }: シェーダーに渡す値
void ReadParams(const sol::stack_object& value, std::array<float, gfx::kEffectParams>& params) {
	lua_State* L = value.lua_state();
	const bool isTable = value.get_type() == sol::type::table;
	const lua_Integer count = isTable ? Length(value) : 0;
	if (!isTable || count > (lua_Integer)params.size()) {
		Error(L, Lang(L).Format("params には {0} 個までの数を {{ 1, 2, … }} のように並べてください", (int)params.size()));
	}
	for (lua_Integer i = 1; i <= count; ++i) {
		const double number = NumberAt(value, i);
		if (!Finite({ number })) { Error(L, Lang(L).Format("params の {0} 番目には数を書いてください", (int)i)); }
		params[(size_t)i - 1] = (float)number;
	}
}

// images = { res.a, … }: シェーダーに渡す、ほかの画像
void ReadImages(const sol::stack_object& value, std::array<const ScriptImage*, gfx::kEffectImages>& images) {
	lua_State* L = value.lua_state();
	const lua_Integer count = value.get_type() == sol::type::table ? Length(value) : -1;
	bool valid = count >= 0 && count <= (lua_Integer)images.size();
	for (lua_Integer i = 1; valid && i <= count; ++i) {
		sol::stack::raw_get_field(L, i, value.stack_index());
		images[(size_t)i - 1] = Handle<ScriptImage>::Test(sol::stack_object(L, -1));
		lua_pop(L, 1);
		valid = images[(size_t)i - 1] != nullptr;
	}
	if (!valid) { Error(L, Lang(L).Format("images には、load で読んだ画像かキャンバスを {{ res.a, res.b }} のように {0} 枚まで並べてください", (int)images.size())); }
}

// エフェクト 1 つの値 (名前は key)
void SetEffectValue(SkinEffect& effect, std::string_view key, const sol::stack_object& value) {
	lua_State* L = value.lua_state();
	for (const auto& [name, field] : kEffectNumbers) {
		if (key == name) {
			effect.*field = NumberOf(value, key);
			return;
		}
	}
	if (key == "color") { effect.color = ColorOf(value, key); }
	else if (key == "only") { effect.only = Truthy(value); }
	else if (key == "shader") {
		effect.shader = Handle<ScriptShader>::Test(value);
		if (effect.shader == nullptr) { Error(L, Lang(L).Tr("shader には、load に { shader = \"…\" } と書いて読んだものを渡してください")); }
	}
	else if (key == "params") { ReadParams(value, effect.params); }
	else if (key == "images") { ReadImages(value, effect.images); }
}

// effects = { { "glow", strength = 2 }, { "shadow" }, … } を読む
std::vector<gfx::Effect> ReadEffects(const sol::stack_object& value) {
	lua_State* L = value.lua_state();
	const auto names = SkinDraw::EffectNames();
	const lua_Integer count = value.get_type() == sol::type::table ? Length(value) : -1;
	if (count < 0 || count > (lua_Integer)SkinDraw::kMaxEffects) {
		Error(L, Lang(L).Format("effects には、{{ \"glow\", strength = 2 }} のようなエフェクトを {0} 個まで並べてください", (int)SkinDraw::kMaxEffects));
	}
	std::vector<gfx::Effect> effects;
	for (lua_Integer i = 1; i <= count; ++i) {
		sol::stack::raw_get_field(L, i, value.stack_index());
		const sol::stack_object item(L, -1);
		const std::string name = item.get_type() == sol::type::table ? sol::stack_table(L, item.stack_index()).raw_get<sol::optional<std::string>>(1).value_or("") : "";
		const auto found = std::find(names.begin(), names.end(), name);
		if (found == names.end() && !name.empty()) {
			Error(L, Lang(L).Format("「{0}」というエフェクトはありません (使えるのは {1})", name, JoinNames(names)));
		}
		if (found == names.end()) {
			Error(L, Lang(L).Format("effects の {0} 番目には、初めにエフェクトの名前 ({1}) を書いてください", (int)i, JoinNames(names)));
		}
		SkinEffect effect;
		effect.kind = (SkinEffect::Kind)(found - names.begin());
		const std::string_view keys = SkinDraw::EffectKeys(effect.kind);
		ForEachField(L, item.stack_index(), [&](const sol::stack_object& key, const sol::stack_object& field) {
			if (key.get_type() == sol::type::number && key.as<double>() == 1) { return; } // (名前)
			const std::string_view keyName = KeyName(key);
			if (!Allowed(keys, keyName)) { Error(L, Lang(L).Format("{0}: 「{1}」という指定はありません (使えるのは {2})", name, std::string(keyName), std::string(keys))); }
			SetEffectValue(effect, keyName, field);
		});
		effects.push_back(SkinDraw::ToEffect(effect, Elements(L).Source().now));
		lua_pop(L, 1);
	}
	return effects;
}

// 描き方をまとめた表 ({ alpha = 128, scale = 2 } など) を読む。知らない名前・数でない値はエラー (書き間違いに気づけるように)
class Options : public SkinDrawOptions {
public:
	// 描き方のほかの値も書く表のために、先に値を読ませる関数 (読んだら true)
	using Extra = std::function<bool(std::string_view, const sol::stack_object&)>;

	// allowed: 使ってよい名前 (空白区切り)
	void Read(const OptTable& options, std::string_view allowed, const Extra& extra = nullptr) {
		if (options.table) { Read(*options.table, allowed, extra); }
	}
	void Read(const Table& table, std::string_view allowed, const Extra& extra = nullptr) {
		lua_State* L = table.L;
		ForEachField(L, table.index, [&](const sol::stack_object& key, const sol::stack_object& value) {
			const std::string_view name = KeyName(key);
			if (!Allowed(allowed, name)) { Error(L, Lang(L).Format("「{0}」という指定はありません (使えるのは {1})", std::string(name), std::string(allowed))); }
			if (!extra || !extra(name, value)) { Set(name, value); }
		});
	}

private:
	void Set(std::string_view key, const sol::stack_object& value) {
		lua_State* L = value.lua_state();
		const auto number = [&] { return NumberOf(value, key); };
		if (key == "frame") { frame = ToInt(number(), -1, INT_MAX); }
		else if (key == "alpha") { alpha = ToInt(number(), 0, 255); }
		else if (key == "scale") {
			const double scale = number();
			scaleX *= scale;
			scaleY *= scale;
		}
		else if (key == "scale_x") { scaleX *= number(); }
		else if (key == "scale_y") { scaleY *= number(); }
		else if (key == "angle") { angle = number(); }
		else if (key == "anchor_x") { anchorX = number(); }
		else if (key == "anchor_y") { anchorY = number(); }
		else if (key == "step") { step = number(); }
		else if (key == "stretch") { stretch = number(); }
		else if (key == "thickness") { thickness = number(); }
		else if (key == "color") { color = ColorOf(value, key); }
		else if (key == "edge") { edge = ColorOf(value, key); }
		else if (key == "barline") { barline = ColorOf(value, key); }
		else if (key == "branch_barline") { branchBarline = ColorOf(value, key); }
		else if (key == "fill") { fill = Truthy(value); }
		else if (key == "align") {
			const std::string text = StringOf(value);
			if (text == "left") { align = Align::Left; }
			else if (text == "center") { align = Align::Center; }
			else if (text == "right") { align = Align::Right; }
			else { Error(L, Lang(L).Tr("align には \"left\"・\"center\"・\"right\" のどれかを書いてください")); }
		}
		else if (key == "rect") {
			std::array<double, 4> values{};
			const bool isTable = value.get_type() == sol::type::table;
			for (int i = 0; i < 4; ++i) {
				const std::optional<double> number = isTable ? OptNumberAt(value, i + 1) : std::nullopt;
				if (!number) { Error(L, Lang(L).Tr("rect には { x, y, 幅, 高さ } の 4 つの数を書いてください")); }
				values[(size_t)i] = *number;
			}
			rect = values;
		}
		else if (key == "blend") { blend = BlendOf(value); }
		else if (key == "effects") { effects = ReadEffects(value); }
	}
};

// ---- 画像 ----

// 画像:draw(x, y [, コマか、描き方の表])
void ImageDraw(Drawing, Handle<ScriptImage> image, Number x, Number y, sol::stack_object frameOrOptions) {
	Options o;
	if (frameOrOptions.get_type() == sol::type::number) { o.frame = ToInt(frameOrOptions.as<double>(), -1, INT_MAX); }
	else { o.Read(OptTable::Read(frameOrOptions.lua_state(), frameOrOptions.stack_index()), "frame alpha scale scale_x scale_y angle anchor_x anchor_y rect blend effects"); }
	SkinDraw::Image(*image, x, y, o);
}

// 画像:number(値, x, y [, 描き方の表])  0〜9 のコマの画像で数を描く
void ImageNumber(Drawing, Handle<ScriptImage> image, Number value, Number x, Number y, OptTable options) {
	Options o;
	o.Read(options, "step align alpha scale scale_x scale_y stretch blend effects");
	SkinDraw::Number(*image, value, x, y, o);
}

// 種類 (画像など) の欄: 名前 key の値を積んで、積んだ数を返す (無い名前なら 0。種類の関数の表から引く)

// 画像.width・height・frames
int ImageFields(lua_State* L, std::string_view key, const ScriptImage& image) {
	if (key == "width") { return sol::stack::push(L, image.width); }
	if (key == "height") { return sol::stack::push(L, image.height); }
	if (key == "frames") { return sol::stack::push(L, (long long)image.frames.size()); }
	return 0;
}

// ---- 文字 ----

// フォント:draw(文, x, y [, 描き方の表])  x, y は左上 (そろえが center・right なら、上の真ん中・右上)
void FontDraw(Drawing, Handle<ScriptFont> font, Text text, Number x, Number y, OptTable options) {
	Options o;
	o.Read(options, "color edge align alpha blend effects");
	SkinDraw::Text(*font, text.value, x, y, o);
}

// フォント:width(文)
long long FontWidth(Handle<ScriptFont> font, Text text) { return SkinDraw::TextWidth(*font, text.value); }

// フォント.size
int FontFields(lua_State* L, std::string_view key, const ScriptFont& font) { return key == "size" ? sol::stack::push(L, (long long)font.size) : 0; }

// シェーダー.valid: 読めたかどうか
int ShaderFields(lua_State* L, std::string_view key, const ScriptShader& shader) { return key == "valid" ? sol::stack::push(L, shader.shader.IsValid()) : 0; }
// 頂点シェーダー.valid
int VertexShaderFields(lua_State* L, std::string_view key, const ScriptVertexShader& shader) { return key == "valid" ? sol::stack::push(L, shader.shader.IsValid()) : 0; }

// ---- gfx (図形・設定) ----

long long GfxRgb(Number r, Number g, Number b) { return (long long)Rgb(ToInt(r, 0, 255), ToInt(g, 0, 255), ToInt(b, 0, 255)); }

// gfx.text(文, x, y [, 色, 濃さ]): 既定のフォント (16px)
void GfxText(Drawing, Text text, Number x, Number y, OptNumber color, OptNumber alpha) {
	SkinDraw::DefaultText(text.value, x, y, ColorOr(color, Rgb(255, 255, 255)), alpha.value ? ToInt(*alpha.value, 0, 255) : 255);
}

// gfx.rect(x1, y1, x2, y2, 色 [, 描き方の表])
void GfxRect(Drawing, Number x1, Number y1, Number x2, Number y2, OptNumber color, OptTable options) {
	Options o;
	o.Read(options, "alpha fill blend effects");
	SkinDraw::Rect(x1, y1, x2, y2, ColorOr(color, Rgb(255, 255, 255)), o);
}

// gfx.line(x1, y1, x2, y2, 色 [, 描き方の表])
void GfxLine(Drawing, Number x1, Number y1, Number x2, Number y2, OptNumber color, OptTable options) {
	Options o;
	o.Read(options, "alpha thickness blend effects");
	SkinDraw::Line(x1, y1, x2, y2, ColorOr(color, Rgb(255, 255, 255)), o);
}

// gfx.circle(x, y, 半径, 色 [, 描き方の表])
void GfxCircle(Drawing, Number x, Number y, Number radius, OptNumber color, OptTable options) {
	Options o;
	o.Read(options, "alpha fill thickness blend effects");
	SkinDraw::Circle(x, y, radius, ColorOr(color, Rgb(255, 255, 255)), o);
}

void GfxBright(Drawing, Number r, Number g, Number b) { SkinDraw::Bright(ToInt(r, 0, 255), ToInt(g, 0, 255), ToInt(b, 0, 255)); }
void GfxAddColor(Drawing, Number r, Number g, Number b) { SkinDraw::AddColor(ToInt(r, -255, 255), ToInt(g, -255, 255), ToInt(b, -255, 255)); }

// gfx.clip([x1, y1, x2, y2]): 描く範囲。省くと限らない
void GfxClip(Drawing d, sol::stack_object first) {
	if (Absent(d.L, first.stack_index())) {
		SkinDraw::ResetClip();
		return;
	}
	const double x1 = Number::Read(d.L, 1), y1 = Number::Read(d.L, 2), x2 = Number::Read(d.L, 3), y2 = Number::Read(d.L, 4);
	SkinDraw::Clip(x1, y1, x2, y2);
}

// ---- 重ね方・レイヤー ----

// gfx.blend(重ね方): 以後の重ね方 (SkinDraw::BlendNames)
void GfxBlend(Drawing, sol::stack_object name) { SkinDraw::SetBlend(BlendOf(name)); }

// レイヤーを開く (描き方の表は省いてよい)
void BeginLayer(const Drawing& d, const OptTable& options) {
	Options o;
	o.Read(options, "effects blend alpha");
	if (!SkinDraw::BeginLayer(*d.elements, std::move(o))) { Error(d.L, Lang(d.L).Format("レイヤーの入れ子は {0} までです", SkinDraw::kMaxLayers)); }
}

// gfx.begin_layer([{ effects = { … }, blend = "add", alpha = 128 }]) … gfx.end_layer(): 間に描いたものにエフェクトをかけてから重ねる
void GfxBeginLayer(Drawing d, OptTable options) { BeginLayer(d, options); }
void GfxEndLayer(Drawing d) {
	if (!SkinDraw::EndLayer(*d.elements, SkinLayer::Kind::Layer)) { Error(d.L, Lang(d.L).Tr("閉じるレイヤーがありません (gfx.begin_layer と対にしてください)")); }
}

// gfx.layer([描き方の表,] 関数)・gfx.scene_3d([開き方の表,] 関数)・gfx.canvas(キャンバス, [開き方の表,] 関数): 開いて関数を呼び、閉じる
// (begin・end で挟むのと同じ)。first: 表か関数の、引数の番号。begin: 表 (無ければ無し) で開く関数
template<class Begin>
void WithLayer(const Drawing& d, int first, Begin&& begin) {
	const bool hasOptions = sol::type_of(d.L, first) != sol::type::function;
	const int function = hasOptions ? first + 1 : first;
	luaL_checktype(d.L, function, LUA_TFUNCTION);
	const size_t depth = d.elements->Layers().size();
	begin(hasOptions ? OptTable::Read(d.L, first) : OptTable{});
	sol::stack_unsafe_function(d.L, function).call<void>();
	// (関数の中で閉じ忘れたレイヤーも閉じる。関数がエラーになったときは、要素の draw の後に閉じる)
	while (d.elements->Layers().size() > depth && SkinDraw::EndLayer(*d.elements)) {}
}
void GfxLayer(Drawing d) {
	WithLayer(d, 1, [&](const OptTable& options) { BeginLayer(d, options); });
}

// ---- キャンバス ----

// キャンバスに描き始める (開き方の表は省いてよい)
void BeginCanvas(const Drawing& d, const ScriptImage& canvas, const OptTable& options) {
	SkinCanvasMode mode;
	Options o;
	o.Read(options, "keep fade", [&](std::string_view key, const sol::stack_object& value) {
		if (key == "keep") { mode.keep = Truthy(value); }
		else { mode.fade = NumberOf(value, key); }
		return true;
	});
	if (const std::optional<std::string> problem = SkinDraw::BeginCanvas(*d.elements, canvas, mode)) { Error(d.L, *problem); }
}

// gfx.begin_canvas(キャンバス [, { keep = true, fade = 秒 }]) … gfx.end_canvas(): 間に描いたものを、画面の代わりにキャンバスに描く
void GfxBeginCanvas(Drawing d, Handle<ScriptImage> canvas, OptTable options) { BeginCanvas(d, *canvas, options); }
void GfxEndCanvas(Drawing d) {
	if (!SkinDraw::EndLayer(*d.elements, SkinLayer::Kind::Canvas)) { Error(d.L, Lang(d.L).Tr("閉じるキャンバスがありません (gfx.begin_canvas と対にしてください)")); }
}

// gfx.canvas(キャンバス, [開き方の表,] 関数): 関数の中で描いたものをキャンバスに描く (begin_canvas・end_canvas で挟むのと同じ)
void GfxCanvas(Drawing d, Handle<ScriptImage> canvas) {
	WithLayer(d, 2, [&](const OptTable& options) { BeginCanvas(d, *canvas, options); });
}

// gfx.copy_screen(キャンバス): 今までに画面に描いたものを、キャンバスに写す
void GfxCopyScreen(Drawing d, Handle<ScriptImage> canvas) {
	if (const std::optional<std::string> problem = SkinDraw::CopyScreen(*d.elements, *canvas)) { Error(d.L, *problem); }
}

// ---- 3D・メッシュ・モデル ----

// 数の並び ({ 1, 2, … }。名前は key) を読む。maxCount より多い・数でないものはエラー
std::vector<double> NumbersOf(const sol::stack_object& value, std::string_view key, size_t maxCount) {
	lua_State* L = value.lua_state();
	if (value.get_type() != sol::type::table) { Error(L, Lang(L).Format("「{0}」には数を {{ 1, 2, … }} のように並べてください", std::string(key))); }
	const lua_Integer count = Length(value);
	if (count < 0 || (size_t)count > maxCount) { Error(L, Lang(L).Format("「{0}」に並べられる数は {1} 個までです", std::string(key), (long long)maxCount)); }
	std::vector<double> values((size_t)count);
	for (lua_Integer i = 1; i <= count; ++i) {
		const double number = NumberAt(value, i);
		if (!std::isfinite(number)) { Error(L, Lang(L).Format("「{0}」の {1} 番目には数を書いてください", std::string(key), (int)i)); }
		values[(size_t)i - 1] = number;
	}
	return values;
}

// 3D の置き方の値 (名前は key)。置き方の名前でなければ false
bool SetTransform(std::string_view key, const sol::stack_object& value, SkinTransform& t) {
	const auto number = [&] { return NumberOf(value, key); };
	if (key == "x") { t.x = number(); }
	else if (key == "y") { t.y = number(); }
	else if (key == "z") { t.z = number(); }
	else if (key == "rx") { t.rx = number(); }
	else if (key == "ry") { t.ry = number(); }
	else if (key == "rz") { t.rz = number(); }
	else if (key == "scale") {
		const double scale = number();
		t.scaleX *= scale;
		t.scaleY *= scale;
		t.scaleZ *= scale;
	}
	else if (key == "scale_x") { t.scaleX *= number(); }
	else if (key == "scale_y") { t.scaleY *= number(); }
	else if (key == "scale_z") { t.scaleZ *= number(); }
	else { return false; }
	return true;
}

// shader = 読んだ頂点シェーダー
const ScriptVertexShader* VertexShaderOf(const sol::stack_object& value) {
	lua_State* L = value.lua_state();
	const ScriptVertexShader* shader = Handle<ScriptVertexShader>::Test(value);
	if (shader == nullptr) { Error(L, Lang(L).Tr("shader には、load に { vertex_shader = \"…\" } と書いて読んだものを渡してください")); }
	return shader;
}

// cull = "none"・"back"・"front"
gfx::Mesh::Cull CullOf(const sol::stack_object& value) {
	lua_State* L = value.lua_state();
	const std::string text = StringOf(value);
	if (text == "none") { return gfx::Mesh::Cull::None; }
	if (text == "back") { return gfx::Mesh::Cull::Back; }
	if (text == "front") { return gfx::Mesh::Cull::Front; }
	Error(L, Lang(L).Tr("cull には \"none\"・\"back\"・\"front\" のどれかを書いてください"));
	return gfx::Mesh::Cull::None;
}

// gfx.mesh{ … } に書けるもの
constexpr std::string_view kMeshKeys = "xy xyz uv normals colors alphas color indices image frame repeat x y z rx ry rz scale scale_x scale_y scale_z "
	"shader params cull depth depth_write lit alpha blend effects";

// gfx.mesh{ xy = { x1, y1, x2, y2, … } か xyz = { … }, indices = { 1, 2, 3, … }, uv, colors, image, … }: メッシュ (三角形の集まり) を描く
void GfxMesh(Drawing d, Table table) {
	lua_State* L = d.L;
	constexpr size_t kMax = SkinDraw::kMaxMeshVertices;
	SkinMesh mesh;
	std::vector<double> positions, uvs, normals, colors, alphas, indices;
	int dimensions = 0;
	std::optional<Color> color;
	Options o;
	o.Read(table, kMeshKeys, [&](std::string_view key, const sol::stack_object& value) {
		if (key == "xy" || key == "xyz") {
			if (dimensions != 0) { Error(L, Lang(L).Tr("xy と xyz は、どちらか 1 つだけを書いてください")); }
			dimensions = key == "xy" ? 2 : 3;
			positions = NumbersOf(value, key, kMax * (size_t)dimensions);
		}
		else if (key == "uv") { uvs = NumbersOf(value, key, kMax * 2); }
		else if (key == "normals") { normals = NumbersOf(value, key, kMax * 3); }
		else if (key == "colors") { colors = NumbersOf(value, key, kMax); }
		else if (key == "alphas") { alphas = NumbersOf(value, key, kMax); }
		else if (key == "color") { color = ColorOf(value, key); }
		else if (key == "indices") { indices = NumbersOf(value, key, SkinDraw::kMaxMeshIndices); }
		else if (key == "image") {
			mesh.image = Handle<ScriptImage>::Test(value);
			if (mesh.image == nullptr) { Error(L, Lang(L).Tr("image には、load で読んだ画像を渡してください")); }
		}
		else if (key == "frame") { mesh.frame = ToInt(NumberOf(value, key), -1, INT_MAX); }
		else if (key == "repeat") { mesh.repeat = Truthy(value); }
		else if (key == "shader") { mesh.shader = VertexShaderOf(value); }
		else if (key == "params") { ReadParams(value, mesh.params); }
		else if (key == "cull") { mesh.cull = CullOf(value); }
		else if (key == "depth") { mesh.depth = Truthy(value); }
		else if (key == "depth_write") { mesh.depthWrite = Truthy(value); }
		else if (key == "lit") { mesh.lit = Truthy(value); }
		else { return SetTransform(key, value, mesh.transform); }
		return true;
	});
	if (dimensions == 0) { Error(L, Lang(L).Tr("gfx.mesh には、頂点の位置を xy = { x1, y1, x2, y2, … } か xyz = { x1, y1, z1, … } で書いてください")); }
	const size_t count = positions.size() / (size_t)dimensions;
	if (positions.size() % (size_t)dimensions != 0) {
		Error(L, Lang(L).Format("{0} には、頂点ごとに {1} つずつ数を並べてください", dimensions == 2 ? "xy" : "xyz", dimensions));
	}
	// (頂点ごとの値は、頂点の数に合わせる)
	const std::pair<const std::vector<double>*, std::pair<const char*, int>> perVertex[] = {
		{ &uvs, { "uv", 2 } }, { &normals, { "normals", 3 } }, { &colors, { "colors", 1 } }, { &alphas, { "alphas", 1 } } };
	for (const auto& [list, info] : perVertex) {
		if (!list->empty() && list->size() != count * (size_t)info.second) {
			Error(L, Lang(L).Format("「{0}」の数は、頂点の数 ({1}) の {2} 倍にしてください", info.first, (long long)count, info.second));
		}
	}
	if (indices.size() % 3 != 0) { Error(L, Lang(L).Tr("indices には、三角形ごとに 3 つずつ頂点の番号を並べてください")); }
	mesh.indices.reserve(indices.size());
	for (size_t i = 0; i < indices.size(); ++i) {
		const double index = indices[i];
		if (!(index >= 1 && index <= (double)count) || index != std::floor(index)) {
			Error(L, Lang(L).Format("indices の {0} 番目は、1〜{1} の頂点の番号にしてください", (long long)(i + 1), (long long)count));
		}
		mesh.indices.push_back((std::uint32_t)index - 1);
	}
	mesh.SetVertices(dimensions, positions, uvs, normals, colors, alphas, color.value_or(Rgb(255, 255, 255)));
	// (画面のはるか外の位置があれば描かない。ほかの描く関数と同じ)
	if (!std::all_of(positions.begin(), positions.end(), [](double v) { return SkinDraw::Finite({ v }); })) { return; }
	SkinDraw::Mesh(*d.elements, mesh, o);
}

// light = true か { x, y, z, color, ambient } を読む
void ReadLight(const sol::stack_object& value, gfx::Light& light) {
	lua_State* L = value.lua_state();
	if (value.get_type() == sol::type::boolean) {
		light.enabled = Truthy(value);
		return;
	}
	if (value.get_type() != sol::type::table) { Error(L, Lang(L).Tr("light には true か、{ x = 1, y = 1, z = 2, color = 0xFFFFFF, ambient = 0.5 } のような表を書いてください")); }
	light.enabled = true;
	constexpr std::string_view allowed = "x y z color ambient";
	ForEachField(L, value.stack_index(), [&](const sol::stack_object& key, const sol::stack_object& field) {
		const std::string_view name = KeyName(key);
		if (!Allowed(allowed, name)) { Error(L, Lang(L).Format("light: 「{0}」という指定はありません (使えるのは {1})", std::string(name), std::string(allowed))); }
		if (name == "x") { light.x = (float)NumberOf(field, name); }
		else if (name == "y") { light.y = (float)NumberOf(field, name); }
		else if (name == "z") { light.z = (float)NumberOf(field, name); }
		else if (name == "color") { light.color = ColorOf(field, name); }
		else { light.ambient = (float)NumberOf(field, name); }
	});
}

// 3D の場面を開く (開き方の表は省いてよい)
void Begin3D(const Drawing& d, const OptTable& options) {
	gfx::Camera camera;
	gfx::Light light;
	Options o;
	o.Read(options, "x y z look_x look_y look_z fov near far roll ortho light effects blend alpha", [&](std::string_view key, const sol::stack_object& value) {
		const auto number = [&] { return (float)NumberOf(value, key); };
		if (key == "x") { camera.x = number(); }
		else if (key == "y") { camera.y = number(); }
		else if (key == "z") { camera.z = number(); }
		else if (key == "look_x") { camera.lookX = number(); }
		else if (key == "look_y") { camera.lookY = number(); }
		else if (key == "look_z") { camera.lookZ = number(); }
		else if (key == "fov") { camera.fov = number(); }
		else if (key == "near") { camera.nearZ = number(); }
		else if (key == "far") { camera.farZ = number(); }
		else if (key == "roll") { camera.roll = number(); }
		else if (key == "ortho") { camera.ortho = Truthy(value); }
		else if (key == "light") { ReadLight(value, light); }
		else { return false; }
		return true;
	});
	if (!SkinDraw::Begin3D(*d.elements, camera, light, std::move(o))) { Error(d.L, Lang(d.L).Format("レイヤーの入れ子は {0} までです", SkinDraw::kMaxLayers)); }
}

// gfx.begin_3d([{ x, y, z, look_x, look_y, look_z, fov, near, far, roll, ortho, light, effects, blend, alpha }]) … gfx.end_3d(): 間に描いたものを 3D の場面にする
void GfxBegin3D(Drawing d, OptTable options) { Begin3D(d, options); }
void GfxEnd3D(Drawing d) {
	if (!SkinDraw::EndLayer(*d.elements, SkinLayer::Kind::Scene3D)) { Error(d.L, Lang(d.L).Tr("閉じる 3D の場面がありません (gfx.begin_3d と対にしてください)")); }
}

// gfx.scene_3d([開き方の表,] 関数): 関数の中で描いたものを 3D の場面にする (begin_3d・end_3d で挟むのと同じ)
void GfxScene3D(Drawing d) {
	WithLayer(d, 1, [&](const OptTable& options) { Begin3D(d, options); });
}

// animation = 名前か番号 (1 から) を、アニメーションの番号 (0 から) にする
int AnimationOf(const sol::stack_object& value, const ScriptModel& model) {
	lua_State* L = value.lua_state();
	if (!model.model) { return -1; } // (読めていないモデル。描かない)
	const std::vector<std::string>& names = model.model->Animations();
	if (value.get_type() == sol::type::number) {
		const double number = value.as<double>();
		if (!(number >= 1 && number <= (double)names.size()) || number != std::floor(number)) {
			Error(L, Lang(L).Format("animation には 1〜{0} の番号か、アニメーションの名前を書いてください", (long long)names.size()));
		}
		return (int)number - 1;
	}
	const std::string name = StringOf(value);
	const int index = model.model->FindAnimation(name);
	if (index < 0) {
		std::vector<const char*> list;
		for (const std::string& n : names) { list.push_back(n.c_str()); }
		Error(L, Lang(L).Format("「{0}」というアニメーションはありません (あるのは {1})", name, JoinNames(list)));
	}
	return index;
}

// pose = { ボーンの名前 = { rx, ry, rz, x, y, z, scale }, … } を読む (角度は度)
std::vector<std::pair<int, Model::Pose>> ReadPoses(const sol::stack_object& value, const ScriptModel& model) {
	lua_State* L = value.lua_state();
	if (value.get_type() != sol::type::table) { Error(L, Lang(L).Tr("pose には { ボーンの名前 = { rx = 10 }, … } のような表を書いてください")); }
	std::vector<std::pair<int, Model::Pose>> poses;
	constexpr std::string_view allowed = "rx ry rz x y z scale";
	constexpr double kDegree = std::numbers::pi / 180;
	ForEachField(L, value.stack_index(), [&](const sol::stack_object& key, const sol::stack_object& bone) {
		const std::string name(KeyName(key));
		const int node = model.model ? model.model->FindNode(name) : -1;
		if (model.model && node < 0) { Error(L, Lang(L).Format("pose: 「{0}」というボーン (ノード) はありません", name)); }
		if (bone.get_type() != sol::type::table) { Error(L, Lang(L).Format("pose の「{0}」には {{ rx = 10 }} のような表を書いてください", name)); }
		Model::Pose pose;
		ForEachField(L, bone.stack_index(), [&](const sol::stack_object& field, const sol::stack_object& number) {
			const std::string_view fieldName = KeyName(field);
			if (!Allowed(allowed, fieldName)) { Error(L, Lang(L).Format("pose: 「{0}」という指定はありません (使えるのは {1})", std::string(fieldName), std::string(allowed))); }
			const double v = NumberOf(number, fieldName);
			if (!Finite({ v })) { Error(L, Lang(L).Format("「{0}」には数を書いてください", std::string(fieldName))); }
			if (fieldName == "rx") { pose.rx = (float)(v * kDegree); }
			else if (fieldName == "ry") { pose.ry = (float)(v * kDegree); }
			else if (fieldName == "rz") { pose.rz = (float)(v * kDegree); }
			else if (fieldName == "x") { pose.x = (float)v; }
			else if (fieldName == "y") { pose.y = (float)v; }
			else if (fieldName == "z") { pose.z = (float)v; }
			else { pose.scale = (float)v; }
		});
		if (node >= 0) { poses.emplace_back(node, pose); }
	});
	return poses;
}

// モデル:draw(x, y [, 描き方の表])
void ModelDraw(Drawing d, Handle<ScriptModel> model, Number x, Number y, OptTable options) {
	SkinModelDraw draw;
	draw.transform.x = x;
	draw.transform.y = y;
	Options o;
	o.Read(options, "z rx ry rz scale scale_x scale_y scale_z animation time loop pose shader params lit alpha blend effects", [&](std::string_view key, const sol::stack_object& value) {
		if (key == "animation") { draw.animation = AnimationOf(value, *model); }
		else if (key == "time") { draw.time = NumberOf(value, key); }
		else if (key == "loop") { draw.loop = Truthy(value); }
		else if (key == "pose") { draw.poses = ReadPoses(value, *model); }
		else if (key == "shader") { draw.shader = VertexShaderOf(value); }
		else if (key == "params") { ReadParams(value, draw.params); }
		else if (key == "lit") { draw.lit = Truthy(value); }
		else { return SetTransform(key, value, draw.transform); }
		return true;
	});
	SkinDraw::DrawModel(*d.elements, *model, draw, o);
}

// モデル:length([アニメーション]): アニメーションの長さ (秒。省くと 1 つ目。無ければ 0)
double ModelLength(Handle<ScriptModel> model, sol::stack_object animation) {
	const int index = Absent(animation.lua_state(), animation.stack_index()) ? 0 : AnimationOf(animation, *model);
	return model->model ? model->model->AnimationLength(index) : 0;
}

// モデル.valid・animations (名前の並び)・bones (ボーンの名前の並び)
int ModelFields(lua_State* L, std::string_view key, const ScriptModel& model) {
	if (key == "valid") { return sol::stack::push(L, model.model != nullptr); }
	if (key == "animations") { return sol::stack::push(L, sol::as_table(model.model ? model.model->Animations() : std::vector<std::string>{})); }
	if (key == "bones") { return sol::stack::push(L, sol::as_table(model.model ? model.model->Bones() : std::vector<std::string>{})); }
	return 0;
}

// ---- 音 (SkinSound) ----

// 音:play([{ volume = 0〜1, speed = 倍率, loop = true }])
void SoundPlay(sol::this_state L, Handle<ScriptSound> sound, OptTable options) {
	double volume = 1, speed = 1;
	bool loop = false;
	Options o;
	o.Read(options, "volume speed loop", [&](std::string_view key, const sol::stack_object& value) {
		if (key == "volume") { volume = NumberOf(value, key); }
		else if (key == "speed") { speed = NumberOf(value, key); }
		else { loop = Truthy(value); }
		return true;
	});
	SkinSound::Play(Elements(L), *sound, volume, speed, loop);
}

// 音:stop()
void SoundStop(sol::this_state L, Handle<ScriptSound> sound) { SkinSound::Stop(Elements(L), *sound); }

// 音.valid・playing・length
int SoundFields(lua_State* L, std::string_view key, const ScriptSound& sound) {
	if (key == "valid") { return sol::stack::push(L, sound.loaded); }
	if (key == "playing") { return sol::stack::push(L, SkinSound::Playing(Elements(L), sound)); }
	if (key == "length") { return sol::stack::push(L, sound.seconds); }
	return 0;
}

// ---- 音符 ----

// notes([x1, y1, x2, y2]): このフレームに描く音符を奥から順に返す (for type, x, y, size, name, end_x, end_y in notes() do … end。小節線だけのものを除く)
//   name: 音符の名前 (SeNotes の番号。無ければ nil)。end_x・end_y: 連打 (5・6) の終わりの位置 (ほかは nil)
//   範囲を渡すと、位置がその中にある音符だけ (連打は、頭から終わりまでのどこかが x の範囲に入るもの)。音符が多い譜面でも Lua で全部を見ないように
auto Notes(sol::this_state L, sol::stack_object first) {
	constexpr double kAll = std::numeric_limits<double>::infinity();
	const bool ranged = !Absent(L, first.stack_index());
	const double x1 = ranged ? Number::Read(L, 1).value : -kAll;
	const double y1 = ranged ? Number::Read(L, 2).value : -kAll;
	const double x2 = ranged ? Number::Read(L, 3).value : kAll;
	const double y2 = ranged ? Number::Read(L, 4).value : kAll;
	return sol::as_function([next = size_t(0), x1, y1, x2, y2](sol::this_state L) mutable -> sol::stack_count {
		const std::optional<ScriptNote> note = SkinDraw::NextNote(Elements(L), next, x1, y1, x2, y2);
		if (!note) { return 0; }
		// (無いものは nil。sol2 は const の std::optional を積めないので、その場で作って渡す)
		return sol::stack::multi_push(L, std::string(1, note->type), (double)note->x, (double)note->y, (double)note->size,
			note->name ? std::optional<long long>(*note->name) : std::nullopt,
			note->endX ? std::optional<double>(*note->endX) : std::nullopt, note->endX ? std::optional<double>(*note->endY) : std::nullopt);
	});
}

// gfx.notes(音符の画像 [, 描き方の表]): このフレームの音符・小節線を全部描く (本体が速く描く)
void GfxNotes(Drawing d, sol::stack_object, OptTable options) {
	Options o;
	o.Read(options, "barline branch_barline");
	SkinDraw::Notes(*d.elements, *Handle<ScriptImage>::Read(d.L, 1), o);
}

// ---- 選曲画面の箱 ----

constexpr int kMaxBoxes = SkinDraw::kMaxBoxes;

// boxes([数]): 選曲画面の箱を、上 (前の曲) から順に返す (for box in boxes() do … end)
auto Boxes(OptNumber count) {
	const int boxes = count.value ? ToInt(*count.value, 1, kMaxBoxes) : 13;
	return sol::as_function([index = -(boxes / 2), last = -(boxes / 2) + boxes - 1](sol::this_state L) mutable -> sol::stack_count {
		const ScreenView* view = Elements(L).View();
		if (view == nullptr || !view->box || index > last) { return 0; }
		const std::optional<ScriptBox> item = view->box(index);
		if (!item) { return 0; }
		++index;
		sol::stack_table box(L, sol::new_table(0, 10));
		box.raw_set("offset", (long long)item->offset, "position", (double)item->position,
			"r", (long long)item->box->addR, "g", (long long)item->box->addG, "b", (long long)item->box->addB, "genre", item->box->IsGenre());
		if (item->box->IsGenre()) {
			box.raw_set("title", item->box->genre->name, "caption", item->box->genre->caption, "open", (bool)item->box->genre->open);
		}
		else if (item->song != nullptr) {
			box.raw_set("title", item->song->title, "subtitle", item->song->subtitle, "bpm", (double)item->song->bpm);
			LuaOut(L).Table(ScriptValues::Levels(*item->song));
			box.raw_set("levels", sol::stack_object(L, -1));
			lua_pop(L, 1);
		}
		return 1;
	});
}

// clickable(x1, y1, x2, y2, "box", 選んでいる箱からの数) / (…, "course", コースの名前) / (…, "back"): 選曲画面で、その範囲をクリックできるようにする。
// (…, "pause", 項目の番号 (1 から)): 一時停止の画面で、その項目を選べるようにする
void Clickable(Drawing d, Number x1, Number y1, Number x2, Number y2) {
	lua_State* L = d.L;
	ClickArea area;
	area.x1 = x1;
	area.y1 = y1;
	area.x2 = x2;
	area.y2 = y2;
	constexpr const char* kinds[] = { "box", "course", "back", "pause" };
	area.kind = (ClickArea::Kind)CheckOption(L, 5, nullptr, kinds);
	if (area.kind == ClickArea::Kind::Box) { area.value = ToInt(Number::Read(L, 6), -kMaxBoxes, kMaxBoxes); }
	if (area.kind == ClickArea::Kind::Pause) { area.value = ToInt(Number::Read(L, 6), 1, PlaySession::PauseMenu::ItemCount) - 1; }
	if (area.kind == ClickArea::Kind::Course) {
		const std::string course(Name::Read(L, 6).value);
		const auto names = ScriptValues::CourseNames();
		const auto name = std::find(names.begin(), names.end(), std::string_view(course));
		if (name == names.end()) { ArgError(L, 6, course); }
		area.value = (int)(name - names.begin());
	}
	SkinDraw::AddClickArea(*d.elements, area);
}

// ---- ほか ----

// UTF-8 の文 (BOM は飛ばす) を読んで、関数にする (コンパイル済みのもの (バイトコード) は読まない)。失敗したらエラー
sol::unsafe_function LoadChunk(lua_State* L, std::string_view source, const std::string& name) {
	if (source.starts_with("\xEF\xBB\xBF")) { source.remove_prefix(3); }
	std::optional<std::string> error;
	sol::unsafe_function chunk;
	{
		const sol::load_result loaded = sol::state_view(L).load(source, "@" + name, sol::load_mode::text);
		if (loaded.valid()) { chunk = loaded.get<sol::unsafe_function>(); }
		else { error = loaded.get<sol::error>().what(); }
	}
	if (error) { Error(L, *error); } // (読み込みのエラーの文のまま)
	return chunk;
}

// require(名前): スキンのフォルダの 名前.lua を読んで動かす (2 回目からは、前の結果)
sol::object Require(sol::this_state L, Name name) {
	sol::table modules = sol::state_view(L).registry()[kModules];
	if (sol::object done = modules.raw_get<sol::object>(name.value); done.valid()) { return done; }
	const std::string file = std::string(name.value) + ".lua";
	const auto path = Elements(L).ResolvePath(file);
	const auto source = path ? FileIo::ReadFileBytes(Encoding::ToPath(*path)) : std::nullopt;
	if (!source) { Error(L, Lang(L).Format("スキンの「{0}」を読めませんでした", file)); }
	sol::object result = LoadChunk(L, *source, file).call<sol::object>();
	if (!result.valid()) { result = sol::make_object(L, true); } // (何も返さないファイルも、2 回目は読まない)
	modules.raw_set(name.value, result);
	return result;
}

// ease(割合 [, "in"・"out"・"inout"・"outin", 曲線]): 動きの緩急 (0〜1 を 0〜1 に)
double Ease(sol::this_state L, Number rate) {
	const int mode = CheckOption(L, 2, "out", SkinDraw::EaseModeNames());
	const int curve = CheckOption(L, 3, "quad", SkinDraw::EaseCurveNames());
	return SkinDraw::Ease(rate, mode, curve);
}

// set_mouse(x, y): マウスを動かす (ゲームのウィンドウが前に無い・録画の書き出し中は動かさない)。動かしたか
bool SetMouse(sol::this_state L, Number x, Number y) { return Elements(L).SetMouse(x, y); }

// hide_cursor(): このフレームの間、マウスのカーソルを隠す (draw の中だけ: 設定で隠した要素が、代わりの絵を描かずにカーソルだけ消さないように)
void HideCursor(Drawing d) { d.elements->HideCursor(); }

// key_down(名前)・key_pressed(名前)・key_released(名前): キーを押しているか・このフレームで押したか・離したか (名前は設定画面と同じ)
template<FrameInput::Query Query>
bool KeyIs(sol::this_state L, Name name) {
	SkinElements& elements = Elements(L);
	const std::optional<int> key = elements.KeyIndex(name.value);
	if (!key) { ArgError(L, 1, Lang(L).Format("「{0}」というキーはありません (設定画面と同じ名前で書いてください)", std::string(name.value))); }
	return elements.Context().frameInput.Is(*key, Query);
}

// mouse_down(ボタン)・mouse_pressed(ボタン)・mouse_released(ボタン): マウスのボタン ("left"・"right"・"middle") について、同じもの
template<FrameInput::Query Query>
bool MouseIs(sol::this_state L) {
	constexpr const char* buttons[] = { "left", "right", "middle" }; // (FrameInput::MouseLeft から順に)
	return Elements(L).Context().frameInput.Is(FrameInput::MouseLeft + CheckOption(L, 1, nullptr, buttons), Query);
}

// print(…): 記録 (Skin.log) に書く
void Print(sol::this_state L, sol::variadic_args args) {
	std::string line;
	for (int i = 0; i < (int)args.size(); ++i) { line += (i > 0 ? "\t" : "") + Text::Read(L, args.stack_index() + i).value; }
	Elements(L).WriteLog(line);
}

// value_names(): game で読める名前の並び
auto ValueNames() {
	std::vector<std::string_view> names;
	for (const ScriptValues::Value& value : ScriptValues::All()) { names.push_back(value.name); }
	return sol::as_table(std::move(names));
}

// 読むだけの表 (中身は空で、metatable の __index が値を返す) を、グローバルの name にする。書こうとしたら newIndex を呼ぶ
template<class Index, class NewIndex>
void SetReadOnlyGlobal(sol::state_view& lua, const char* name, Index&& index, NewIndex&& newIndex) {
	sol::table metatable = lua.create_table();
	metatable.set_function("__index", std::forward<Index>(index));
	metatable.set_function("__newindex", std::forward<NewIndex>(newIndex));
	metatable["__metatable"] = false; // (スクリプトから metatable を触れないように)
	sol::table proxy = lua.create_table();
	proxy[sol::metatable_key] = metatable;
	lua[name] = proxy;
}

// 種類 (画像・フォントなど) の metatable を作る。methods: 関数の表、fields: 欄の値を積む関数 (ImageFields など)
template<class T>
void OpenType(sol::state_view& lua, const sol::table& methods, int (*fields)(lua_State*, std::string_view, const T&)) {
	// (luaL_newmetatable と同じ。__name は tostring とエラーの文に出る。__metatable: スクリプトから触れないように)
	sol::table metatable = lua.create_table_with("__name", kTypeName<T>, "__metatable", false);
	metatable.set_function("__index", [methods, fields](sol::this_state L, Handle<T> self, Name key) -> sol::stack_count {
		if (const int count = fields(L, key.value, *self); count > 0) { return count; }
		sol::stack::push(L, methods);
		sol::stack::raw_get_field(L, key.value, lua_absindex(L, -1));
		return 1;
	});
	lua.registry()[kTypeName<T>] = metatable;
}

// ---- load (読むものの一覧) ----

// 「読むもの」の指定 1 つ (文字列か表)
class ResourceSpec {
public:
	ResourceSpec(const sol::stack_object& spec, ScriptApi::LoadJob& job, std::string key) : L_(spec.lua_state()), spec_(spec), job_(job), key_(std::move(key)) {}

	// 読んで、Lua に渡すものを積む
	void Push() {
		// 文字列だけなら、画像のファイル
		if (spec_.get_type() == sol::type::string) {
			PushImage(spec_.as<std::string>(), {}, {}, 1, 1);
			return;
		}
		if (spec_.get_type() != sol::type::table) { Fail(Lang(L_).Tr("画像のパスか { … } で書いてください")); }
		if (Has("image")) {
			CheckKeys("image dx dy width height");
			PushImage(String("image"), OptNumber("width"), OptNumber("height"), (int)Number("dx", 1), (int)Number("dy", 1));
		}
		else if (Has("canvas")) {
			CheckKeys("canvas width height");
			std::string error;
			const ScriptImage* canvas = SkinDraw::LoadCanvas(Elements(L_), String("canvas"), OptNumber("width"), OptNumber("height"), error);
			if (canvas == nullptr) { Fail(error); }
			sol::stack::push(L_, Handle<ScriptImage>{ canvas });
		}
		else if (Has("font") || Has("name")) {
			CheckKeys("font name size thick edge space");
			const std::string file = Has("font") ? String("font") : std::string();
			bool loaded = false;
			const ScriptFont* font = SkinDraw::LoadFont(Elements(L_), file, Has("name") ? String("name") : std::string(), Number("size", 16), Number("thick", 12),
				Number("edge", 0), Number("space", 0), loaded);
			if (font == nullptr) { Fail(Lang(L_).Format("「{0}」は使えません (スキンのフォルダの中のパスを / で区切って書いてください)", file)); }
			// (フォントのファイルは、一緒に配れないことも多い。既定のフォントで描けるので、ダイアログでは知らせない)
			if (!loaded) { Elements(L_).WriteLog(job_.name + ": load." + key_ + ": " + Lang(L_).Format("フォント「{0}」を読めませんでした (既定のフォントで描きます)", file)); }
			sol::stack::push(L_, Handle<ScriptFont>{ font });
		}
		else if (Has("shader")) {
			CheckKeys("shader");
			const std::string file = String("shader");
			std::string error;
			const ScriptShader* shader = SkinDraw::LoadShader(Elements(L_), file, error);
			if (shader == nullptr) { Fail(Lang(L_).Format("「{0}」は使えません (スキンのフォルダの中のパスを / で区切って書いてください)", file)); }
			if (!error.empty()) { Problem(Lang(L_).Format("シェーダー「{0}」を読めませんでした ({1})", file, error)); }
			sol::stack::push(L_, Handle<ScriptShader>{ shader });
		}
		else if (Has("vertex_shader")) {
			CheckKeys("vertex_shader");
			const std::string file = String("vertex_shader");
			std::string error;
			const ScriptVertexShader* shader = SkinDraw::LoadVertexShader(Elements(L_), file, error);
			if (shader == nullptr) { Fail(Lang(L_).Format("「{0}」は使えません (スキンのフォルダの中のパスを / で区切って書いてください)", file)); }
			if (!error.empty()) { Problem(Lang(L_).Format("頂点シェーダー「{0}」を読めませんでした ({1})", file, error)); }
			sol::stack::push(L_, Handle<ScriptVertexShader>{ shader });
		}
		else if (Has("model")) {
			CheckKeys("model");
			const std::string file = String("model");
			const ScriptModel* model = SkinDraw::LoadModel(Elements(L_), file);
			if (model == nullptr) { Fail(Lang(L_).Format("「{0}」は使えません (スキンのフォルダの中のパスを / で区切って書いてください)", file)); }
			if (!model->model) { Problem(Lang(L_).Format("モデル「{0}」を読めませんでした ({1})", file, model->error)); }
			sol::stack::push(L_, Handle<ScriptModel>{ model });
		}
		else if (Has("sound")) {
			CheckKeys("sound voices");
			const std::string file = String("sound");
			const ScriptSound* sound = SkinSound::Load(Elements(L_), file, (int)Number("voices", 1));
			if (sound == nullptr) { Fail(Lang(L_).Format("「{0}」は使えません (スキンのフォルダの中のパスを / で区切って書いてください)", file)); }
			if (!sound->loaded) { Problem(Lang(L_).Format("音「{0}」を読めませんでした", file)); }
			sol::stack::push(L_, Handle<ScriptSound>{ sound });
		}
		else { Fail(Lang(L_).Tr("image・canvas・font・name・shader・vertex_shader・model・sound のどれかが要ります")); }
	}

private:
	[[noreturn]] void Fail(const std::string& message) {
		Error(L_, "load." + key_ + ": " + message);
		std::abort(); // (luaL_error は戻らない)
	}
	void Problem(const std::string& message) { job_.problems.push_back(job_.name + ": load." + key_ + ": " + message); }

	bool Has(const char* name) {
		const bool has = PushField(L_, spec_.stack_index(), name).get_type() != sol::type::lua_nil;
		lua_pop(L_, 1);
		return has;
	}
	std::string String(const char* name) {
		const sol::stack_object value = PushField(L_, spec_.stack_index(), name);
		if (value.get_type() != sol::type::string) { Fail(Lang(L_).Format("「{0}」には文字列を書いてください", name)); }
		std::string text = value.as<std::string>();
		lua_pop(L_, 1);
		return text;
	}
	std::optional<double> OptNumber(const char* name) {
		const sol::stack_object value = PushField(L_, spec_.stack_index(), name);
		const sol::type type = value.get_type();
		const double number = type == sol::type::number ? value.as<double>() : 0;
		if (type != sol::type::lua_nil && (type != sol::type::number || !Finite({ number }))) { Fail(Lang(L_).Format("「{0}」には数を書いてください", name)); }
		lua_pop(L_, 1);
		return type == sol::type::lua_nil ? std::nullopt : std::optional(number);
	}
	double Number(const char* name, double fallback) { return OptNumber(name).value_or(fallback); } // (範囲は SkinDraw が収める)
	void CheckKeys(std::string_view allowed) {
		ForEachField(L_, spec_.stack_index(), [&](const sol::stack_object& key, const sol::stack_object&) {
			const std::string name(KeyName(key));
			if (!Allowed(allowed, name)) { Fail(Lang(L_).Format("「{0}」という指定はありません (使えるのは {1})", name, std::string(allowed))); }
		});
	}
	void PushImage(const std::string& relative, std::optional<double> width, std::optional<double> height, int dx, int dy) {
		bool loaded = false;
		const ScriptImage* image = SkinDraw::LoadImage(Elements(L_), relative, dx, dy, width, height, loaded);
		if (image == nullptr) { Fail(Lang(L_).Format("「{0}」は使えません (スキンのフォルダの中のパスを / で区切って書いてください)", relative)); }
		if (!loaded) { Problem(Lang(L_).Format("画像「{0}」を読めませんでした", *Elements(L_).ResolvePath(relative))); }
		sol::stack::push(L_, Handle<ScriptImage>{ image });
	}

	lua_State* L_;
	sol::stack_object spec_;
	ScriptApi::LoadJob& job_;
	std::string key_;
};

// レジストリに入れて、番号を返す (SkinElements が lua_rawgeti で取り出す)
int RegistryRef(const sol::stack_reference& value) {
	value.push();
	return luaL_ref(value.lua_state(), LUA_REGISTRYINDEX);
}

} // namespace

int ScriptApi::Open(lua_State* L) {
	sol::state_view lua(L);
	lua.registry()[kModules] = lua.create_table();
	lua.registry()[kRandomSeed] = lua["math"]["randomseed"].get<sol::object>();

	OpenType<ScriptImage>(lua, lua.create_table_with("draw", &ImageDraw, "number", &ImageNumber), &ImageFields);
	OpenType<ScriptFont>(lua, lua.create_table_with("draw", &FontDraw, "width", &FontWidth), &FontFields);
	OpenType<ScriptShader>(lua, lua.create_table(), &ShaderFields);
	OpenType<ScriptVertexShader>(lua, lua.create_table(), &VertexShaderFields);
	OpenType<ScriptModel>(lua, lua.create_table_with("draw", &ModelDraw, "length", &ModelLength), &ModelFields);
	OpenType<ScriptSound>(lua, lua.create_table_with("play", &SoundPlay, "stop", &SoundStop), &SoundFields);

	lua.create_named_table("gfx",
		"rgb", &GfxRgb, "text", &GfxText, "rect", &GfxRect, "line", &GfxLine, "circle", &GfxCircle,
		"bright", &GfxBright, "add_color", &GfxAddColor, "clip", &GfxClip, "notes", &GfxNotes,
		"blend", &GfxBlend, "begin_layer", &GfxBeginLayer, "end_layer", &GfxEndLayer, "layer", &GfxLayer,
		"canvas", &GfxCanvas, "begin_canvas", &GfxBeginCanvas, "end_canvas", &GfxEndCanvas, "copy_screen", &GfxCopyScreen,
		"mesh", &GfxMesh, "begin_3d", &GfxBegin3D, "end_3d", &GfxEnd3D, "scene_3d", &GfxScene3D);

	lua.set_function("require", &Require);
	lua.set_function("print", &Print);
	lua.set_function("ease", &Ease);
	lua.set_function("notes", &Notes);
	lua.set_function("boxes", &Boxes);
	lua.set_function("clickable", &Clickable);
	lua.set_function("value_names", &ValueNames);
	lua.set_function("set_mouse", &SetMouse);
	lua.set_function("hide_cursor", &HideCursor);
	using Query = FrameInput::Query;
	lua.set_function("key_down", &KeyIs<Query::Down>);
	lua.set_function("key_pressed", &KeyIs<Query::Pressed>);
	lua.set_function("key_released", &KeyIs<Query::Released>);
	lua.set_function("mouse_down", &MouseIs<Query::Down>);
	lua.set_function("mouse_pressed", &MouseIs<Query::Pressed>);
	lua.set_function("mouse_released", &MouseIs<Query::Released>);

	// game: 本体の値 (ScriptValues)。名前から表の番号を引く
	const auto values = ScriptValues::All();
	sol::table numbers = lua.create_table(0, (int)values.size());
	for (size_t i = 0; i < values.size(); ++i) { numbers.raw_set(values[i].name, (long long)i); }
	SetReadOnlyGlobal(lua, "game", [numbers](sol::this_state L, sol::stack_object, sol::stack_object key) -> sol::stack_count {
		const sol::optional<long long> number = numbers.raw_get<sol::optional<long long>>(key);
		if (!number) { Error(L, Lang(L).Format("game に「{0}」はありません", Text::Read(L, key.stack_index()).value)); }
		const ScriptValues::Value& value = ScriptValues::All()[(size_t)*number];
		const ScriptValues::Source& source = Elements(L).Source();
		LuaOut out(L);
		if (ScriptValues::Readable(value, source)) { value.write(out, source); }
		else { out.Nil(); }
		return 1;
	}, [](sol::this_state L) { Error(L, Lang(L).Tr("game の値は読むだけです (書き換えられません)")); });
	// settings.<名前>: スキンの設定 (skinconfig.json の "Settings") の今の値 (オン・オフは真偽値、数は数、選ぶ項目は値の文字列)
	SetReadOnlyGlobal(lua, "settings", [](sol::this_state L, sol::stack_object, Text name) -> sol::stack_count {
		LuaOut out(L);
		if (!ScriptValues::Setting(Elements(L).Context(), name.value, out)) {
			Error(L, Lang(L).Format("settings に「{0}」はありません (skinconfig.json の Settings に書いてください)", name.value));
		}
		return 1;
	}, [](sol::this_state L) { Error(L, Lang(L).Tr("settings の値は読むだけです (遊ぶ人が設定画面の「スキン」のページで変えます)")); });
	return 0;
}

int ScriptApi::Load(lua_State* L) {
	LoadJob& job = *static_cast<LoadJob*>(sol::stack::get<void*>(L, 1));
	// 要素ごとの環境で動かす (ほかの要素と、グローバルの名前がぶつからないように。無い名前は共通のグローバルを見る)
	const sol::unsafe_function chunk = LoadChunk(L, job.source, job.name);
	sol::set_environment(sol::environment(L, sol::create, sol::state_view(L).globals()), chunk);
	const sol::object returned = chunk.call<sol::object>();
	if (returned.get_type() != sol::type::table) { return Error(L, Lang(L).Format("{0}: 最後に return { … } で、draw などを入れた表を返してください", job.name)); }
	returned.push();
	const sol::stack_object module(L, -1);

	// 返した表の中身 (書き間違いに気づけるように、知らない名前はエラー)
	ForEachField(L, module.stack_index(), [&](const sol::stack_object& key, const sol::stack_object& value) {
		const std::string name(KeyName(key));
		std::optional<int>* slot = name == "start" ? &job.functions.start : name == "update" ? &job.functions.update : name == "hit" ? &job.functions.hit : name == "draw" ? &job.functions.draw : nullptr;
		if (slot == nullptr && name != "load") {
			Error(L, Lang(L).Format("{0}: 返した表に「{1}」があります (使えるのは load・start・update・hit・draw)", job.name, name));
		}
		if (slot != nullptr) {
			if (value.get_type() != sol::type::function) { Error(L, Lang(L).Format("{0}: {1} には関数を書いてください", job.name, name)); }
			*slot = RegistryRef(value);
		}
	});

	// 読むもの (load: 表か、表を返す関数)
	sol::stack_table resources(L, sol::new_table());
	sol::stack_object list = PushField(L, module.stack_index(), "load");
	if (list.get_type() == sol::type::function) {
		const sol::object loaded = sol::stack_unsafe_function(L, list.stack_index()).call<sol::object>();
		loaded.push();
		list = sol::stack_object(L, -1);
	}
	if (list.get_type() != sol::type::lua_nil && list.get_type() != sol::type::table) { return Error(L, Lang(L).Format("{0}: load には、読むものの表 (か、それを返す関数) を書いてください", job.name)); }
	if (list.get_type() == sol::type::table) {
		ForEachField(L, list.stack_index(), [&](const sol::stack_object& key, const sol::stack_object& value) {
			ResourceSpec(value, job, Text::Read(L, key.stack_index()).value).Push();
			resources.raw_set(key, sol::stack_object(L, -1));
		});
	}
	job.functions.resources = RegistryRef(resources);
	return 0;
}

int ScriptApi::CallHit(lua_State* L) {
	const HitRecord& hit = *static_cast<const HitRecord*>(sol::stack::get<void*>(L, 3));
	const char* judge = "roll";
	switch (hit.kind) {
	case HitKind::Good: judge = "good"; break;
	case HitKind::Ok:   judge = "ok"; break;
	case HitKind::Bad:  judge = "bad"; break;
	case HitKind::Roll: break;
	}
	sol::stack_table info(L, sol::new_table(0, 4));
	info.raw_set("judge", judge, "type", std::string(1, hit.noteType), "score", (long long)hit.score, "time", (double)hit.time);
	sol::stack_unsafe_function(L, 1).call<void>(sol::stack_object(L, 2), info);
	return 0;
}

int ScriptApi::SeedRandom(lua_State* L) {
	const sol::unsafe_function seed = sol::state_view(L).registry()[kRandomSeed];
	seed.call<void>(sol::stack_object(L, 1));
	return 0;
}


} // namespace tmg
