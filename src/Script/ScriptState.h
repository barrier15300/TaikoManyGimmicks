#pragma once
#include "Platform.h"

struct lua_State;
struct lua_Debug;

namespace tmg {

// 安全に閉じた Lua (5.4) 1 つ分
//
// スキンは人からもらうものなので、次のようにする:
//   - 使えるライブラリ: 基本 (ファイルを読む・文字列を実行するものを除く)・string・table・math・utf8・coroutine。
//     ファイル・OS・外のライブラリ・デバッグのもの (io・os・package・debug) は、ビルドにも入れていない (CMakeLists.txt)
//   - 読めるのは文 (テキスト) だけ (コンパイル済みのもの (バイトコード) は、作りが壊れていると Lua ごと壊せるので読まない)
//   - メモリは MemoryLimit まで、1 回の呼び出しで実行する命令は決めた数まで (無限ループで固まらないように)
// Lua は C++ としてコンパイルしているので、エラーは例外で飛ぶ (Lua から呼ばれる C++ の関数のデストラクターも動く)。
class ScriptState {
public:
	static inline constexpr size_t MemoryLimit = 256 * 1024 * 1024;
	// 1 回の呼び出しで実行してよい命令の数 (描く処理 / 読み込み)。5000 万命令で 0.1 秒ほど (PC による)
	static inline constexpr long long CallBudget = 50'000'000;
	static inline constexpr long long LoadBudget = 1'000'000'000;

	// owner: Lua から呼ばれる関数が Owner で取り出すもの。timeoutMessage: 命令の数を使い切って止めたときのエラーの文
	ScriptState(void* owner, std::string timeoutMessage);
	~ScriptState();
	ScriptState(const ScriptState&) = delete;
	ScriptState& operator=(const ScriptState&) = delete;

	lua_State* Get() const { return L_; }
	bool IsValid() const { return L_ != nullptr; }

	// 積んである関数と args 個の引数で呼ぶ。失敗したら false (error に理由と、どこから呼んだか。何も積まない)。
	// Lua の値を作るもの (表・文字列・関数など) は、メモリが足りないとエラーになるので、必ずこの中 (か Lua から呼ばれた関数の中) で作る
	// (外でエラーになると、受け止める所が無くてゲームごと終わる)
	bool Call(int args, int results, long long budget, std::string& error);

	static void* Owner(lua_State* L);

private:
	static inline constexpr int HookInterval = 10000; // 何命令ごとに数えるか

	static void* Allocate(void* self, void* block, size_t oldSize, size_t newSize);
	static void Hook(lua_State* L, lua_Debug*);
	static int Traceback(lua_State* L);
	static int SetMetatable(lua_State* L);
	static ScriptState& Of(lua_State* L);

	lua_State* L_ = nullptr;
	void* owner_ = nullptr;
	std::string timeoutMessage_;
	size_t memory_ = 0;
	long long remaining_ = 0; // この呼び出しで実行してよい残りの命令の数
};

} // namespace tmg
