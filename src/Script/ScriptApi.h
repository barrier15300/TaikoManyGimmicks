#pragma once
#include "Platform.h"

struct lua_State;

namespace tmg {

class HitRecord;
class SkinElements;

// スキンの要素 (Lua) から使える関数 (書き方は SKIN_SCRIPT.md)
//
// Lua の値を作るものは、Lua から呼ばれた関数の中 (ScriptState::Call の中) でだけ使う。
class ScriptApi {
public:
	ScriptApi() = delete;

	// 要素の関数 (レジストリの番号。無ければ nullopt)
	class Functions {
	public:
		std::optional<int> resources; // load で読んだもの (表)
		std::optional<int> start;
		std::optional<int> update;
		std::optional<int> hit;
		std::optional<int> draw;
	};
	// 要素のファイル 1 つを読むのに使うもの (Load に渡す)
	class LoadJob {
	public:
		SkinElements* elements = nullptr;
		std::string name;   // elems に書いた名前 ("background.lua")
		std::string source; // ファイルの中身 (UTF-8)
		Functions functions;                // 結果
		std::vector<std::string> problems;  // 読めなかった画像など (要素は動かす)
	};

	// L に関数と game (本体の値) を入れる (引数なし)
	static int Open(lua_State* L);
	// 要素のファイルを動かし、返した表を調べて、load に書いたものを読む (引数: LoadJob*)
	static int Load(lua_State* L);
	// 要素の hit を呼ぶ (引数: 関数, 読んだもの, HitRecord*)
	static int CallHit(lua_State* L);
	// math.random の並びを決める (引数: 整数)
	static int SeedRandom(lua_State* L);
	// 描く設定 (濃さ・明るさ・加える色・補間・描く範囲) を初めの状態にする
	static void ResetDrawState();
};

} // namespace tmg
