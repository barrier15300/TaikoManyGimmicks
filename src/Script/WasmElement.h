#pragma once
#include "Platform.h"
#include <chrono>
#include <random>
#include <span>
#include <thread>

namespace tmg {

class HitRecord;
class ScriptFont;
class ScriptImage;
class ScriptShader;
class ScriptVertexShader;
class ScriptModel;
class ScriptSound;
class SkinElements;

// WebAssembly を動かす仕組み (wasmtime) 1 つ分: エンジン (機械語にする設定) と、本体の関数の表 (リンカー。WasmElement.cpp)、
// 終わらないループを止めるための時計 (エポックを kEpochTick ごとに進めるスレッド)。
// SkinElements が 1 つだけ持つ (WasmElement をすべて捨ててから捨てる)
class WasmRuntime {
public:
	static inline constexpr std::chrono::milliseconds kEpochTick{ 5 };

	WasmRuntime();
	~WasmRuntime();
	WasmRuntime(const WasmRuntime&) = delete;
	WasmRuntime& operator=(const WasmRuntime&) = delete;
	bool IsValid() const;

	class Impl;
	Impl& Get() const { return *impl_; }

private:
	std::unique_ptr<Impl> impl_;
	std::jthread ticker_; // (エポックを進める)
};

// スキンの要素 1 つ (WebAssembly のモジュール。Skins/<スキン>/….wasm。書き方は SKIN_SCRIPT.md)
//
// Lua の要素 (ScriptApi) と同じことができる: 読むもの (tmg_load の中で tmg_load_image など)・描く関数・本体の値・
// 叩いたときの知らせ。描く処理の本体は SkinDraw (Lua と共通)。読むときに機械語にして動かす (wasmtime。Cranelift)。
// スキンは人からもらうものなので、次のようにする:
//   - .wasm から呼べるのは、本体が用意した "tmg" の関数と、害の無い最小の WASI (標準出力は Skin.log へ・時計は本体の時計・乱数など) だけ。
//     ファイル・ネットワークなどの OS のものは無い (使っていれば読まない)
//   - メモリは MaxMemory まで、1 回の呼び出しは CallLimit まで (エポックで止める。無限ループで固まらないように)
//   - 間違いがあっても落とさない。エラーになった関数は、その要素のその関数だけを止める (SkinElements が知らせる)
class WasmElement {
public:
	static inline constexpr std::chrono::milliseconds CallLimit{ 200 };   // 1 回の呼び出しの時間の上限 (描く処理など)
	static inline constexpr std::chrono::milliseconds LoadLimit{ 2000 };  // (読み込み)
	static inline constexpr std::int64_t MaxMemory = 128 * 1024 * 1024; // .wasm のメモリの上限 (バイト)

	// name: elems に書いた名前。bytes: ファイルの中身。読めなければ nullptr (problems に理由)
	static std::unique_ptr<WasmElement> Load(WasmRuntime& runtime, SkinElements& elements, const std::string& name, std::span<const std::uint8_t> bytes,
		std::vector<std::string>& problems);
	~WasmElement();
	WasmElement(const WasmElement&) = delete;
	WasmElement& operator=(const WasmElement&) = delete;

	// .wasm が書いた (export した) 関数
	enum class Export { Start, Update, Hit, Draw, Count };
	bool Has(Export which) const;
	// 呼ぶ (書いていなければ何もしない)。失敗したら false (error に理由。その関数は外す: 毎フレーム同じエラーを出し続けないように)
	bool Start(std::string& error);
	bool Update(double delta, std::string& error);
	bool Hit(const HitRecord& hit, std::string& error);
	bool Draw(std::string& error);
	// tmg_random の並びを決める
	void Seed(std::uint64_t seed) { random_.seed(seed); }

	// ---- 本体の関数 (WasmElement.cpp) が使うもの ----
	SkinElements& Elements() const { return elements_; }
	const std::string& Name() const { return name_; }
	bool IsLoading() const { return loading_; }
	// 読み込みの時間の上限 (LoadLimit) の残り。本体の関数の中にいた時間 (画像・シェーダーを読む間など。今戻る関数の分が hostTime) は数えない
	std::chrono::milliseconds LoadTimeLeft(std::chrono::steady_clock::duration hostTime);
	std::vector<std::string>& LoadProblems() { return *problems_; }
	// 読んだもの (画像・フォントなど) の並び。.wasm には番号 (0 から) で渡す
	template<class T>
	class Handles {
	public:
		int Add(const T* item) {
			items_.push_back(item);
			return (int)items_.size() - 1;
		}
		const T* At(int handle) const { return handle >= 0 && handle < (int)items_.size() ? items_[(size_t)handle] : nullptr; }

	private:
		std::vector<const T*> items_;
	};
	Handles<ScriptImage>& Images() { return images_; }
	Handles<ScriptFont>& Fonts() { return fonts_; }
	Handles<ScriptShader>& Shaders() { return shaders_; }
	Handles<ScriptVertexShader>& VertexShaders() { return vertexShaders_; }
	Handles<ScriptModel>& Models() { return models_; }
	Handles<ScriptSound>& Sounds() { return sounds_; }
	// 音符を順に読む (前の形の tmg_notes_begin・tmg_notes_next だけが使う)
	class NoteCursor {
	public:
		std::int32_t next = 0; // 続きを探す番号 (もう無ければ -1)
		double x1 = 0, y1 = 0, x2 = 0, y2 = 0;
	};
	NoteCursor& Notes() { return notes_; }
	double Random() { return std::uniform_real_distribution<double>(0.0, 1.0)(random_); }
	// 標準出力・標準エラーに書いたもの (WASI の fd_write)。行ごとに Skin.log へ書く
	void Output(std::string_view text);
	// 本体の関数で見つけた間違い (呼び出しのエラーの文にする)
	void SetHostError(std::string message) { hostError_ = std::move(message); }
	// .wasm のメモリの [offset, offset + size) (範囲の外なら nullptr)
	std::uint8_t* Memory(std::uint32_t offset, std::uint64_t size) const;

	class Impl;

private:
	WasmElement(WasmRuntime& runtime, SkinElements& elements, std::string name);
	// 読み込みの続き (モジュールを確かめて、作って、tmg_load を呼ぶ)。失敗したら false (problems に理由)
	bool Instantiate(std::span<const std::uint8_t> bytes, std::vector<std::string>& problems);

	WasmRuntime& runtime_;
	SkinElements& elements_;
	std::string name_;
	std::unique_ptr<Impl> impl_; // (wasmtime のもの: ストア・書いた関数・メモリ。呼ぶ処理も Impl)
	bool loading_ = false;
	std::chrono::steady_clock::time_point loadStart_;    // 読み込みの関数を呼んだ時刻
	std::chrono::steady_clock::duration loadHostTime_{}; // そのうち、本体の関数の中にいた時間
	std::vector<std::string>* problems_ = nullptr; // (読み込みの間だけ)
	Handles<ScriptImage> images_;
	Handles<ScriptFont> fonts_;
	Handles<ScriptShader> shaders_;
	Handles<ScriptVertexShader> vertexShaders_;
	Handles<ScriptModel> models_;
	Handles<ScriptSound> sounds_;
	NoteCursor notes_;
	std::mt19937_64 random_;
	std::string hostError_;
	std::string output_; // 標準出力の、まだ改行の来ていない分
};

} // namespace tmg
