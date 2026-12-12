#pragma once
#include "Platform.h"
#include "Sdl/Audio.h"
#include "Sdl/Model.h"

namespace tmg {

// スキンの要素 (Lua) が使う画像
class ScriptImage {
public:
	Texture atlas;
	std::vector<Texture> frames;
	double width = 0, height = 0; // 1 コマを描く大きさ (px)

	// コマ (0 から。無い・読めていないコマなら nullptr)
	const Texture* Frame(int index) const {
		return index >= 0 && index < (int)frames.size() && frames[(size_t)index].IsValid() ? &frames[(size_t)index] : nullptr;
	}
};

// スキンの要素 (Lua) が使うフォント
class ScriptFont {
public:
	Font font;
	int size = 0;
};

// スキンの要素が使うカスタムシェーダー (エフェクト)
class ScriptShader {
public:
	gfx::EffectShader shader; // 読めなければ無効 (エフェクトをかけない)
	std::string error;        // 読めなかった理由
};

// スキンの要素が使う頂点シェーダー (メッシュ・3D のモデル)
class ScriptVertexShader {
public:
	gfx::VertexShader shader; // 読めなければ無効 (組み込みのもので描く)
	std::string error;
};

// スキンの要素が使う 3D のモデル
class ScriptModel {
public:
	std::shared_ptr<Model> model; // 読めなければ nullptr
	std::string error;
};

// スキンの要素が鳴らす音 (SkinSound)
class ScriptSound {
public:
	tmg::Sound sound;    // 鳴らす Sound (音の出力を開けない・読めなければ無効)
	std::string path;    // ファイル (録画の音声に使う)
	int voices = 1;      // 同時に鳴らせる数
	double seconds = 0;  // 長さ (秒。読めなければ 0)
	bool loaded = false; // 読めたか (音の出力を開けないときは、ファイルを変換できたか)
};

// スキンの要素 (Lua) が load に書いたものを読んで持つ
//
// 同じものは 1 回だけ読み、要素どうしで共有する。Lua には指すものだけを渡す (持つのはここ。Lua より後に捨てること)。
class ScriptResources {
public:
	// 読めなければ空の画像 (描いても何も出ない) になる。loaded に読めたかどうか
	const ScriptImage& Image(const std::string& path, int dx, int dy, std::optional<double> width, std::optional<double> height, bool& loaded);
	// file: フォントのファイル (空なら、もう登録したもの)。name が見つからなければ既定のフォントになる
	const ScriptFont& Font(const std::string& file, const std::string& name, int size, int thick, int edge, int space, bool& loaded);
	// path: 拡張子を除いたパス (GPU のドライバに合わせて .spv か .dxil を読む。.hlsl のほうが新しければ変換して読む: ShaderCompiler)。
	// 読めなければ無効なもの (error に理由)
	const ScriptShader& Shader(const std::string& path);
	// 頂点シェーダー (path は Shader と同じ)
	const ScriptVertexShader& VertexShader(const std::string& path);
	// 3D のモデル (path: ファイルのパス)
	const ScriptModel& Model(const std::string& path);
	// 音 (path: ファイルのパス。voices: 同時に鳴らせる数。volume255: 設定の効果音の音量)
	const ScriptSound& Sound(const std::string& path, int voices, int volume255);
	// 音の音量を変える (設定の効果音の音量が変わったとき)
	void SetSoundVolume(int volume255);

private:
	std::map<std::string, std::unique_ptr<ScriptImage>> images_;
	std::map<std::string, std::unique_ptr<ScriptFont>> fonts_;
	std::map<std::string, std::unique_ptr<ScriptShader>> shaders_;
	std::map<std::string, std::unique_ptr<ScriptVertexShader>> vertexShaders_;
	std::map<std::string, std::unique_ptr<ScriptModel>> models_;
	std::map<std::string, std::unique_ptr<ScriptSound>> sounds_;
	std::set<std::string> fontFiles_; // 登録したフォントのファイル
};

} // namespace tmg
