#pragma once
#include "Platform.h"
#include "Core/SceneState.h"
#include <span>
#include <variant>

namespace tmg {

class GameContext;
class SongData;

// 本体の値 1 つ (無い・真偽・整数・数・文字)
using ScriptScalar = std::variant<std::monostate, bool, long long, double, std::string>;

// 本体の値の表 (game.pause_items の並び・コースごとの★など)
class ScriptTable {
public:
	std::vector<ScriptScalar> items;                          // 並び (Lua では 1 から)
	std::vector<std::pair<std::string, ScriptScalar>> fields; // 名前の付いた値
};

// 本体の値を書く先 (Lua のスタック・WebAssembly に渡す値)。値 1 つにつき、どれか 1 つを 1 回だけ呼ぶ
class ScriptOut {
public:
	virtual ~ScriptOut() = default;
	virtual void Nil() = 0;
	virtual void Bool(bool value) = 0;
	virtual void Integer(long long value) = 0;
	virtual void Number(double value) = 0;
	virtual void String(std::string_view value) = 0;
	virtual void Table(const ScriptTable& table) = 0;
	void Scalar(const ScriptScalar& value);
};

// スキンの要素 (Lua・WebAssembly) から読める本体の値 (game.combo など。読むだけ)
//
// 値を増やすときは、ScriptValues.cpp の表に 1 行足すだけでよい (説明は SKIN_SCRIPT.md にも足す)。
// 読んだときに、その値だけを作って渡す (毎フレーム全部は作らない)。
class ScriptValues {
public:
	ScriptValues() = delete;

	// 読み込み画面に出すもの
	class Loading {
	public:
		std::string title;  // 譜面の種類
		std::string status; // 今何をしているか (読み込みが終わっていれば空)
		std::optional<double> rate; // 進み具合 (0〜1。分かる段階のときだけ)
		std::string tip;
	};

	// 値のもと (描くフレームごとに作る)
	class Source {
	public:
		const GameContext* ctx = nullptr;
		SceneId scene = SceneId::Title;
		double now = 0;   // 画面の時刻 (秒。演奏画面は演奏の時計、ほかはその画面に入ってから)
		double delta = 0; // 前のフレームから (秒)
		const Loading* loading = nullptr; // 読み込み画面だけ

		// 今の小節 (演奏画面で、このフレームに初めて読まれたときに数える)
		class Bar {
		public:
			int index = 0;       // 0 は最初の小節より前
			double progress = 0; // 次の小節線までの割合 (0〜1)
		};
		const Bar& CurrentBar() const;

	private:
		mutable std::optional<Bar> bar_;
	};

	// どの画面で読めるか (読めない画面では nil になる)
	enum class Where {
		Anywhere,
		Chart,      // 演奏画面・結果画面 (読み込み画面では、読み込みのスレッドが書いている途中なので読めない)
		SongSelect, // 選曲画面で、曲の箱を選んでいるとき
		Loading,    // 読み込み画面
	};
	class Value {
	public:
		const char* name;
		Where where;
		void (*write)(ScriptOut& out, const Source& source); // 値を 1 つ書く
	};
	static std::span<const Value> All();
	// source の画面で読めるか
	static bool Readable(const Value& value, const Source& source);

	// コースの名前 ("easy" など。Easy・Normal・Hard・Oni・Edit の順)
	static std::span<const char* const> CourseNames();
	// コース → ★の数の表 ({ easy = 3, oni = 8 } のような表。無いコースは入れない)
	static ScriptTable Levels(const SongData& song);
	// スキンの設定 (skinconfig.json の "Settings") の今の値を書く (オン・オフは真偽値、整数・数は数、選ぶ項目・文字は文字)。無い名前なら false
	static bool Setting(const GameContext& ctx, std::string_view name, ScriptOut& out);
	// 画面の名前 (game.scene)
	static const char* SceneName(SceneId id);
};

} // namespace tmg
