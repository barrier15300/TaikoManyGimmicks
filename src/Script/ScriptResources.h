#pragma once
#include "Platform.h"
#include "Sdl/Audio.h"
#include "Sdl/Model.h"
#include "Skin/SkinTypes.h"
#include "Util/FileIo.h"

namespace tmg {

// スキンの要素が描いた絵をためておく画像 (キャンバス。描くのは SkinDraw::BeginCanvas)
class ScriptCanvas {
public:
	gfx::Canvas target;
	unsigned screens = 0; // load に書いた画面 (SkinScreen の番号のビット)
	// 前に描いたとき (前の絵を薄める時間を測る)
	class Drawn {
	public:
		SkinScreen screen = SkinScreen::Title;
		double now = 0;   // 画面の時刻 (game.now)
		double clock = 0; // 実時間 (Clock::NowSec)
	};
	std::optional<Drawn> drawn;
	double keep = 1;      // 前の絵に、まだ掛けていない割合 (ごくわずかなうちは、ためておく)

	void Clear() {
		target.Clear();
		drawn.reset();
		keep = 1;
	}
};

// スキンの要素 (Lua) が使う画像
class ScriptImage {
public:
	std::vector<Texture> frames;
	double width = 0, height = 0; // 1 コマを描く大きさ (px)
	std::unique_ptr<ScriptCanvas> canvas; // キャンバスなら、描き込む先 (frames の 0 番が、その絵)。ファイルの画像なら nullptr
	std::optional<FileIo::Stamp> stamp;   // 読んだときのファイル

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
	std::optional<FileIo::Stamp> stamp; // 読んだときのファイル
};

// スキンの要素 (Lua) が load に書いたものを読んで持つ
//
// 同じものは 1 回だけ読み、要素どうしで共有する。Lua には指すものだけを渡す (持つのはここ。Lua より後に捨てること)。
class ScriptResources {
public:
	// previous: 同じスキンを前に読んだもの (無ければ nullptr)。ファイルが変わっていない画像と音は、読み直さずに引き継ぐ
	// (キャンバスの絵は残さない。フォント・シェーダー・モデルは、ほかのファイルも読むことがあるので引き継がない)
	explicit ScriptResources(std::unique_ptr<ScriptResources> previous) : previous_(std::move(previous)) {}
	// 要素を全部読み終えた: 引き継がなかったものを捨てる
	void DropPrevious() { previous_.reset(); }

	// 読めなければ空の画像 (描いても何も出ない) になる。loaded に読めたかどうか
	const ScriptImage& Image(const std::string& path, int dx, int dy, std::optional<double> width, std::optional<double> height, bool& loaded);
	// 名前が name のキャンバス。無ければ、大きさ width × height (px) の透明なものを作る (あれば、大きさが違ってもそれを返す)
	const ScriptImage& Canvas(const std::string& name, int width, int height);
	// 画面 screen に入ったとき: その画面だけが使うキャンバスを消す。ほかの画面でも使うものは、前の画面の絵を引き継げるように残す (shared なら、それも消す)
	void ClearCanvases(SkinScreen screen, bool shared);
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
	std::unique_ptr<ScriptResources> previous_; // 読んでいる間だけ
};

} // namespace tmg
