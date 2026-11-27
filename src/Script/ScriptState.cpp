#include "Script/ScriptState.h"

// (Lua は C++ としてコンパイルしているので、extern "C" で囲まない)
#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>

namespace tmg {

ScriptState::ScriptState(void* owner, std::string timeoutMessage) : owner_(owner), timeoutMessage_(std::move(timeoutMessage)) {
	L_ = lua_newstate(&ScriptState::Allocate, this);
	if (L_ == nullptr) { return; }
	// (コルーチンを作ると、この欄も写される)
	*static_cast<ScriptState**>(lua_getextraspace(L_)) = this;
	const luaL_Reg libraries[] = {
		{ LUA_GNAME, luaopen_base }, { LUA_STRLIBNAME, luaopen_string }, { LUA_TABLIBNAME, luaopen_table },
		{ LUA_MATHLIBNAME, luaopen_math }, { LUA_UTF8LIBNAME, luaopen_utf8 }, { LUA_COLIBNAME, luaopen_coroutine },
	};
	for (const luaL_Reg& library : libraries) {
		luaL_requiref(L_, library.name, library.func, 1);
		lua_pop(L_, 1);
	}
	// ファイルを読む・文字列やバイトコードを実行する・GC を触るものを外す
	for (const char* name : { "dofile", "loadfile", "load", "collectgarbage" }) {
		lua_pushnil(L_);
		lua_setglobal(L_, name);
	}
	lua_getglobal(L_, LUA_STRLIBNAME);
	lua_pushnil(L_);
	lua_setfield(L_, -2, "dump");
	lua_pop(L_, 1);
	// (__gc: GC の中では命令を数えられないので、終わらないループになると止められない)
	lua_getglobal(L_, "setmetatable");
	lua_pushcclosure(L_, &ScriptState::SetMetatable, 1);
	lua_setglobal(L_, "setmetatable");
	lua_gc(L_, LUA_GCGEN, 0, 0); // (描くたびに作って捨てる小さな表が多いので、世代別)
	lua_sethook(L_, &ScriptState::Hook, LUA_MASKCOUNT, HookInterval);
}

ScriptState::~ScriptState() {
	if (L_ != nullptr) { lua_close(L_); }
}

ScriptState& ScriptState::Of(lua_State* L) { return **static_cast<ScriptState**>(lua_getextraspace(L)); }
void* ScriptState::Owner(lua_State* L) { return Of(L).owner_; }

void* ScriptState::Allocate(void* self, void* block, size_t oldSize, size_t newSize) {
	ScriptState& state = *static_cast<ScriptState*>(self);
	const size_t before = block != nullptr ? oldSize : 0; // (block が無いときの oldSize は、作るものの種類)
	if (newSize == 0) {
		std::free(block);
		state.memory_ -= before;
		return nullptr;
	}
	// 上限を越える分は断る (Lua のメモリ不足のエラーになる)。小さくするのは断ってはいけない
	if (newSize > before && state.memory_ - before + newSize > MemoryLimit) { return nullptr; }
	void* moved = std::realloc(block, newSize);
	if (moved != nullptr) { state.memory_ = state.memory_ - before + newSize; }
	return moved;
}

void ScriptState::Hook(lua_State* L, lua_Debug*) {
	ScriptState& state = Of(L);
	state.remaining_ -= HookInterval;
	if (state.remaining_ > 0) { return; }
	// この後は 1 命令ごとに止める (スクリプトの pcall で受けられても、その外のループがまたすぐ止まるように。Call で戻す)
	lua_sethook(L, &ScriptState::Hook, LUA_MASKCOUNT, 1);
	luaL_error(L, "%s", state.timeoutMessage_.c_str());
}

// setmetatable: __gc を付けられないもの (付けるときに __gc が無ければ、後から足しても GC で呼ばれない)
int ScriptState::SetMetatable(lua_State* L) {
	if (lua_istable(L, 2)) {
		lua_pushliteral(L, "__gc");
		if (lua_rawget(L, 2) != LUA_TNIL) { return luaL_error(L, "__gc"); }
	}
	lua_settop(L, 2);
	lua_pushvalue(L, lua_upvalueindex(1));
	lua_insert(L, 1);
	lua_call(L, 2, 1);
	return 1;
}

int ScriptState::Traceback(lua_State* L) {
	const char* message = lua_tostring(L, 1);
	if (message == nullptr) { message = luaL_tolstring(L, 1, nullptr); }
	luaL_traceback(L, L, message, 1);
	return 1;
}

bool ScriptState::Call(int args, int results, long long budget, std::string& error) {
	const int function = lua_gettop(L_) - args;
	lua_pushcfunction(L_, &ScriptState::Traceback);
	lua_insert(L_, function);
	remaining_ = budget;
	lua_sethook(L_, &ScriptState::Hook, LUA_MASKCOUNT, HookInterval);
	const int status = lua_pcall(L_, args, results, function);
	lua_remove(L_, function);
	if (status == LUA_OK) { return true; }
	const char* message = lua_tostring(L_, -1);
	error = message != nullptr ? message : "?";
	lua_pop(L_, 1);
	return false;
}

} // namespace tmg
