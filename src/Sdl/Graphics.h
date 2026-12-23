#pragma once
// SDL3 のラッパー: 描画 (SDL_GPU)
//
// 座標は「ゲームの画面」(sys::WindowSettings の screenWidth × screenHeight) の画素で、左上が (0, 0)。
// 描画はためておき、描画先・画像・ブレンドなどが変わるとき、Present・Capture のときにまとめて GPU に送る。
// 画面はゲームの画面の大きさの画像に描き、Present でウィンドウの大きさに合わせて (縦横比を保って) 出す。
//
// 色は 0xRRGGBB の整数 (Rgb で作る)。

#include "Sdl/Matrix4.h"
#include "Sdl/PixelView.h"

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace tmg {

namespace sdl {
struct GpuImage;
struct GpuPipeline;
struct GpuVertexShader;
}

// 0xRRGGBB
using Color = std::uint32_t;
constexpr Color Rgb(int r, int g, int b) {
	return ((Color)(r & 0xFF) << 16) | ((Color)(g & 0xFF) << 8) | (Color)(b & 0xFF);
}

// 画像 (ファイルから読んだ画像、または描画先にできる画像の一部)。コピーすると同じ画像を指す
class Texture {
public:
	Texture() = default;

	// ファイル (PNG / JPEG / BMP / TGA など) から読む。読めなければ無効な Texture
	static Texture Load(const std::string& path);
	// ファイルの画像の大きさだけを読む。読めなければ false
	static bool ImageSize(const std::string& path, int& width, int& height);
	// メモリ上の画像 (幅 × 高さ × 4 バイトの R, G, B, A) から作る。alpha: 透明度を持つ (false なら不透明として描く)
	static Texture FromPixels(int width, int height, std::span<const std::uint8_t> rgba, bool alpha);

	// この画像の (x, y)-(x + width, y + height) を指す Texture (画像は共有する)
	Texture Sub(int x, int y, int width, int height) const;

	bool IsValid() const { return image_ != nullptr; }
	explicit operator bool() const { return IsValid(); }
	void Reset() { image_.reset(); }
	int Width() const { return w_; }
	int Height() const { return h_; }

	// (x, y) に等倍で描く
	void Draw(float x, float y) const;
	// (x1, y1)-(x2, y2) に引き伸ばして描く
	void DrawExtend(float x1, float y1, float x2, float y2) const;
	// 4 隅 (左上・右上・右下・左下) を指定して描く
	void DrawModify(float x1, float y1, float x2, float y2, float x3, float y3, float x4, float y4) const;
	// (x, y) を中心 (画像の (centerX, centerY)) にして、拡大・回転 (ラジアン) して描く
	void DrawRotate3(float x, float y, float centerX, float centerY, double scaleX, double scaleY, double angle) const;
	// 画像の (srcX, srcY)-(+srcW, +srcH) を (x1, y1)-(x2, y2) に描く
	void DrawRectExtend(float x1, float y1, float x2, float y2, int srcX, int srcY, int srcW, int srcH) const;
	// GPU の画像と、その中のこの画像の範囲 (UV。0〜1)。無効なら false (メッシュに貼る: gfx::DrawMesh)
	bool GpuView(std::shared_ptr<sdl::GpuImage>& image, float& u0, float& v0, float& u1, float& v1) const;
	// ゲームの画面 (最後に描いたフレーム。gfx::ScreenWidth × ScreenHeight) の画像。譜面エディターに、写さずに出すのに使う
	static Texture Screen();

protected:
	std::shared_ptr<sdl::GpuImage> image_;
	int x_ = 0, y_ = 0, w_ = 0, h_ = 0; // 画像の中の範囲
};

// 描画先にできる画像
class RenderTarget : public Texture {
public:
	RenderTarget() = default;
	// alpha: 透明度を持つ (false なら描くときに不透明として扱う)
	static RenderTarget Make(int width, int height, bool alpha);

	// ここに描き始める / 元の描画先に戻す (入れ子にできる)
	void BeginDraw();
	void EndDraw();
	// 全体を (r, g, b, a) で塗りつぶす (ブレンドしない)
	void Fill(int r, int g, int b, int a);
};

// メモリ上の画像 (画面を読み取ったもの)。1 画素 4 バイトで、メモリ上は B, G, R, 255 の順
struct CpuImage {
	int width = 0;
	int height = 0;
	int pitch = 0; // 1 行のバイト数
	std::vector<std::uint8_t> pixels;
};

namespace gfx {

// ゲームの画面の大きさ
int ScreenWidth();
int ScreenHeight();

// ---------------------------------------------------------------------------
// 描画の設定 (以後の描画に効く)
// ---------------------------------------------------------------------------
enum class Blend {
	Normal, // ブレンドしない (ただし透明度を持つ画像は透明度で重ねる)。alpha は使わない
	Alpha,  // alpha (0..255) の濃さで重ねる
	Copy,   // 透明度も含めて、描く画素で上書きする (alpha は使わない)
	// 以下は色だけを変え、描画先の透明度は変えない (alpha (0..255) の濃さで効かせる)
	Add,      // 加算
	Subtract, // 減算 (下の色から引く)
	Multiply, // 乗算
	Screen,   // スクリーン
	Lighten,  // 比較 (明): 明るいほう
	Darken,   // 比較 (暗): 暗いほう
	// 以下は、描くものの濃さ (透明度 × alpha) だけを使い、描画先を色も透明度も薄める (描くものの色は使わない)
	Mask,  // マスク: 濃さを掛ける (濃い所だけを残す)。EndLayer で重ねるときは、何も描いていない所 (濃さ 0) も消す
	Erase, // 消しゴム: 濃い所を消す
};
void SetBlend(Blend blend, int alpha = 255);
Blend GetBlend(int* alpha = nullptr);

// 明るさ (各 0..255。画像・図形・文字の色に掛ける)
void SetBright(int r, int g, int b);
void GetBright(int& r, int& g, int& b);

// 加える色 (各 -255..255。画像・図形・文字の色に足す)
void SetAddColor(int r, int g, int b);

// 拡大・縮小・回転のときの補間
enum class Filter { Nearest, Bilinear };
void SetFilter(Filter filter);
Filter GetFilter();

// 透明な画素を描くかどうか (Default: 完全に透明な画素は描かない / Always: 描く)
enum class AlphaTest { Default, Always };
void SetAlphaTest(AlphaTest test);
AlphaTest GetAlphaTest();

// 描く範囲を (x1, y1)-(x2, y2) に限る / 限らない
void SetClip(int x1, int y1, int x2, int y2);
void ResetClip();

// ---------------------------------------------------------------------------
// レイヤーとエフェクト
// ---------------------------------------------------------------------------
// カスタムシェーダー (エフェクトのピクセルシェーダー。スキンの HLSL を DXC で変換したもの。ShaderCompiler)。コピーすると同じものを指す
//   入力: エフェクトをかける画像 (space2 の 0 番。色に透明度が掛かっている)・ほかの画像 kEffectImages 枚まで (同じく 1 番から。Effect::images) と
//   uniform (space3 の 0 番。Graphics.cpp の EffectUniforms・スキンの tmg_effect.hlsli と同じ形)。
//   出力: 同じ大きさの画像 (色に透明度を掛けて返す)
class EffectShader {
public:
	EffectShader() = default;
	// path: 拡張子を除いたパス。GPU のドライバに合わせて path.spv (Vulkan) か path.dxil (Direct3D 12) を読む。
	// 読めない・作れなければ無効なもの (error に理由)
	static EffectShader Load(const std::string& path, std::string& error);
	// 今の GPU のドライバが読むシェーダーのファイルの拡張子 (".spv" か ".dxil")
	static const char* FileExtension();
	bool IsValid() const { return pipeline_ != nullptr; }
	const std::shared_ptr<sdl::GpuPipeline>& Pipeline() const { return pipeline_; }

private:
	std::shared_ptr<sdl::GpuPipeline> pipeline_;
};

// カスタムシェーダーに渡せる値の数 (スキンの tmg_effect.hlsli の TmgParams と同じ)
constexpr size_t kEffectParams = 64;
// カスタムシェーダーに渡せる、ほかの画像の数 (スキンの tmg_effect.hlsli の Image1〜Image3)
constexpr size_t kEffectImages = 3;

// レイヤーにかけるエフェクト 1 つ (EndLayer)。使う値は種類ごと
class Effect {
public:
	enum class Kind {
		Blur,    // ぼかし: radius
		Glow,    // 発光: strength・radius・threshold・color (光の色。hasColor でなければ元の色)・only (光だけ)
		Shadow,  // 影: x・y (ずれ)・radius (ぼかし)・color・alpha
		Outline, // 縁取り: size (太さ)・radius (ぼかし)・color・alpha
		Matrix,  // 色の行列 (色調補正・単色化): matrix
		Shader,  // カスタムシェーダー: shader・params・images・padding・time
	};
	Kind kind = Kind::Blur;
	float radius = 0;    // ぼかしの半径 (px)
	float strength = 1;  // 発光の強さ (光に掛ける)
	float threshold = 0; // 発光のしきい値 (明るさ 0〜1。これより暗い所は光らない)
	Color color = 0;
	bool hasColor = false;
	bool only = false;
	float x = 0, y = 0;  // 影のずれ (px)
	float size = 0;      // 縁の太さ (px)
	float alpha = 1;     // 影・縁の濃さ (0〜1)
	// 色の行列 (透明度を掛ける前の色に対して): 出す r・g・b の行ごとに、元の r・g・b に掛ける値 3 つと足す値 1 つ
	std::array<float, 12> matrix{ 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0 };
	EffectShader shader;
	std::array<float, kEffectParams> params{}; // シェーダーに渡す値
	std::array<Texture, kEffectImages> images; // シェーダーに渡す、ほかの画像 (無効なら無し)
	float padding = 0;              // シェーダーの絵が、描いたものの範囲から広がる幅 (px)
	float time = 0;                 // シェーダーに渡す時刻 (秒)
};

// 色の行列 (Effect::matrix の形) first の後に second をかけたもの
std::array<float, 12> ComposeColorMatrix(const std::array<float, 12>& first, const std::array<float, 12>& second);

// レイヤー: BeginLayer から EndLayer までに描いたものを、透明な画像にためておき、EndLayer でエフェクトを順にかけてから、
// 今の描画先に blend・alpha (0..255) で重ねる (入れ子にできる。描く範囲 (SetClip) はそのまま効く)。
// 画像の大きさは、描いたものの範囲と、エフェクトが広がる分だけ (描画先の外は、エフェクトが届く分まで)。
// 描いている間の座標は今の描画先のまま。EndLayer を呼ばずに Present すると、エフェクトをかけずに重ねる
void BeginLayer();
void EndLayer(std::span<const Effect> effects, Blend blend, int alpha);
// 縁をなめらかにする (アンチエイリアスする) レイヤー。中で描いた三角形の縁が、マルチサンプルでなめらかになる (使えない環境では、ふつうのレイヤー)。
// 画像の大きさは、いつも描画先と同じ。EndLayer で閉じる
void BeginSmoothLayer();
// 開いているレイヤーの数
int LayerDepth();

// ---------------------------------------------------------------------------
// キャンバス
// ---------------------------------------------------------------------------
// 描いた絵をためておく画像。前のフレームの絵を、残したまま・薄めて使える (残像など)。描く画像としては、ふつうの Texture と同じ。
// 色は 1 色 16 ビット (8 ビットだと、薄め続けても消えきらない跡が残る) で、透明度を掛けた形。
// 描いている間 (BeginDraw から EndDraw まで) に、そのキャンバスを描く画像として使うと、BeginDraw の前の絵になる (少しずつ広げる・ずらすなど)
class Canvas : public Texture {
public:
	Canvas() = default;
	// 透明なキャンバスを作る。画像を作れなければ、描いても何も出ないもの (描いたものがほかの描画先に出ることも無い)
	static Canvas Make(int width, int height);
	// ここに描き始める (入れ子にできる)。keep: 前の絵を残す割合 (0: 消す・1: そのまま)。描く範囲は全体になる
	void BeginDraw(float keep);
	// 描き終える: 中で開いたままのレイヤーを閉じ、描画先と描く範囲を BeginDraw の前に戻す
	void EndDraw();
	// 透明にする
	void Clear();
	// 今の画面 (開いているレイヤー・キャンバスの下の描画先) に描いてある絵を、このキャンバスの大きさに伸び縮みさせて写す
	// (描いている途中のキャンバスには使わない)
	void CopyScreen();
};

// ---------------------------------------------------------------------------
// 3D とメッシュ
// ---------------------------------------------------------------------------
// 座標は画面と同じく x が右・y が下 (画素) で、z は奥行き (画面の向こうが正)。角度はラジアン (Matrix4)。
// 3D の場面 (Begin3D) の中では、カメラから見た形にして、奥行きで前後を決める (縁はマルチサンプルでアンチエイリアスする)。

// 頂点シェーダーのカスタムシェーダー (メッシュの頂点を動かす。スキンの HLSL (tmg_mesh.hlsli を使うもの) を DXC で変換したもの)。コピーすると同じものを指す
//   入力: メッシュの頂点 (MeshVertex の並び) と uniform (space1 の 0 番。Mesh.hlsl の MeshUniforms と同じ形)。
//   出力: 組み込みのもの (Mesh.hlsl) と同じ (位置・uv・色・加える色。ピクセルシェーダーは 2D の描画と同じもの)
class VertexShader {
public:
	VertexShader() = default;
	// path: 拡張子を除いたパス (EffectShader::Load と同じく、path.spv か path.dxil を読む)。読めない・作れなければ無効なもの (error に理由)
	static VertexShader Load(const std::string& path, std::string& error);
	bool IsValid() const { return shader_ != nullptr; }
	const std::shared_ptr<sdl::GpuVertexShader>& Shader() const { return shader_; }

private:
	std::shared_ptr<sdl::GpuVertexShader> shader_;
};

// 3D の場面のカメラ
class Camera {
public:
	// 目の位置と見る点 (省いたものは、目は画面の真ん中の手前 (z = 0 の面が等倍に見える所)、見る点は画面の真ん中の z = 0)
	std::optional<float> x, y, z, lookX, lookY, lookZ;
	float fov = 45;      // 縦の画角 (度)
	float nearZ = 10;    // 目からこれより近いものは描かない
	float farZ = 100000; // 目からこれより遠いものは描かない
	float roll = 0;      // 見る向きを軸にした傾き (度。正で絵が反時計回りに回る)
	bool ortho = false;  // 遠近感なし (大きさは奥行きによらず、z = 0 の面と同じ)
};

// 3D の場面の光 (向きのある光 1 つと、環境光)
class Light {
public:
	bool enabled = false;
	float x = 1, y = 1, z = 2; // 光の進む向き (長さは何でもよい。既定は左上の手前から)
	Color color = 0xFFFFFF;
	float ambient = 0.5f;      // 環境光の割合 (0〜1。光が当たらない面の明るさ)
};

// メッシュの頂点 1 つ (GPU に送る形。Mesh.hlsl の入力と同じ並び)
class MeshVertex {
public:
	float x = 0, y = 0, z = 0;
	float u = 0, v = 0;
	float r = 1, g = 1, b = 1, a = 1;
	float nx = 0, ny = 0, nz = -1; // 法線 (面の表の向き。既定は手前向き)
};

// メッシュの描き方 (DrawMesh)
class Mesh {
public:
	enum class Cull { None, Back, Front };
	std::span<const MeshVertex> vertices;
	std::span<const std::uint32_t> indices; // 三角形ごとに 3 つの頂点の番号 (0 から)。空なら頂点を 3 つずつ
	Texture texture;        // 貼る画像 (無効なら白)
	bool repeat = false;    // uv が 0〜1 の外なら画像を繰り返す (画像の全体を貼るときだけ)
	Matrix4 model;          // 頂点に掛ける行列 (位置・回転・大きさ)
	VertexShader shader;    // 無効なら組み込みのもの
	std::array<float, kEffectParams> params{}; // 頂点シェーダーに渡す値
	float time = 0;         // 頂点シェーダーに渡す時刻 (秒)
	Cull cull = Cull::None; // 描かない面 (表は、画面で反時計回りに頂点が並ぶ面)
	bool depthTest = true;  // 奥行きで前後を決める (でなければ、描いた順に重ねる)
	bool depthWrite = true; // 奥行きを残す (後に描くものを隠す)
	bool lit = true;        // 場面の光を当てる
};

// メッシュを今の描画の設定 (ブレンド・明るさ・加える色・補間・描く範囲) で描く。
// 3D の場面 (Begin3D) の中ではその場面のカメラで、外では遠近感の無いカメラ (x・y がそのまま画素) の場面に 1 つだけ描いて重ねる
void DrawMesh(const Mesh& mesh);

// 3D の場面: Begin3D から EndLayer までに描いたものを、奥行きを持つ画像 (マルチサンプル) にためて、EndLayer で今の描画先に重ねる (レイヤーの 1 つ)。
// 中で開いたレイヤーも 3D の場面になる (同じカメラ。奥行きは別)
void Begin3D(const Camera& camera, const Light& light);
// draw を 3D の場面の中で呼ぶ: 場面の外なら、遠近感の無いカメラ (x・y がそのまま画素) の場面を開いて呼び、今のブレンド・濃さで重ねる
// (メッシュをいくつも描くもの (3D のモデル) を、1 つの場面にまとめて前後を決めるため)
void DrawInScene(const std::function<void()>& draw);

// 描画の設定 (ブレンド・明るさ・加える色・補間・透明の扱い・描く範囲) を覚えておき、破棄時に戻す
class StateScope {
public:
	StateScope();
	~StateScope();
	StateScope(const StateScope&) = delete;
	StateScope& operator=(const StateScope&) = delete;

private:
	struct Saved;
	std::unique_ptr<Saved> saved_;
};

// ---------------------------------------------------------------------------
// 描く
// ---------------------------------------------------------------------------
// 今の描画先を黒 (透明度を持つ画像なら透明) で塗りつぶす
void Clear();
// 四角形 (x1, y1)-(x2, y2) (x2・y2 は含まない)。fill = false なら枠だけ (幅 1)
void DrawBox(int x1, int y1, int x2, int y2, Color color, bool fill = true);
// 線 (アンチエイリアス)
void DrawLine(float x1, float y1, float x2, float y2, Color color, float thickness = 1);
// 円 (アンチエイリアス)。fill = false なら幅 thickness の輪
void DrawCircle(float x, float y, float radius, Color color, bool fill = true, float thickness = 1);
// 既定のフォント (16px・縁なし) の文字 (DrawText は Windows のマクロと重なるので使わない名前)
void DrawString(float x, float y, const std::string& text, Color color);
// 既定のフォントでの文字の幅
int StringWidth(const std::string& text);
// コンソール風の等幅のフォント (16px。Cascadia Mono・Consolas など、日本語は既定のフォント) の文字と、その幅
// (デバッグ表示・コマンドコンソール。等幅のフォントが無ければ既定のフォント。環境変数 TMG_CONSOLE_FONT でファイルを指定できる)
void DrawConsoleString(float x, float y, const std::string& text, Color color);
// コンソール風の文字のフォントを変える。spec: 空なら自動 (等幅のフォント)、フォントの名前 (ファミリー名・フルネーム。どの言語の名前でも)、
// かフォントファイルのパス (.ttf・.otf・.ttc)。見つからない・開けなければ自動のフォントにして false。
// result: 使うことにしたファイル ("パス|番号" は .ttc の何番目か。既定のフォントのままなら空)
bool SetConsoleFont(const std::string& spec, std::string& result);
int ConsoleStringWidth(const std::string& text);

// 描いた画面をウィンドウに出す (垂直同期を待つ設定なら待つ)。描画先はゲームの画面に戻る
void Present();

// 今の描画先の (0, 0)-(width, height) を読み取る (GPU の処理が終わるまで待つ)
bool Capture(int width, int height, CpuImage& out);

// 待たない読み取り (録画用)。Begin で今の描画先の読み取りを GPU に頼んで (待たずに) 戻り、後で Wait で受け取る。
// その間に次のフレームを描いてよい (GPU は頼んだ順に処理するので、読み取りは描き直す前の画面になる)。
// 受け渡しのバッファは使い回す。画素は R, G, B, (A) の順 (ffmpeg の rgb0)
class AsyncCapture {
public:
	AsyncCapture() = default;
	~AsyncCapture();
	AsyncCapture(const AsyncCapture&) = delete;
	AsyncCapture& operator=(const AsyncCapture&) = delete;

	bool Begin(int width, int height);
	bool Pending() const { return fence_ != nullptr; }
	// 読み取りが終わるまで待ち、読み取った画を返す (失敗したら空)。中身は次の Begin か Release まで有効
	PixelView Wait();
	void Release();

private:
	void Unmap();
	void* buffer_ = nullptr;  // SDL_GPUTransferBuffer
	void* fence_ = nullptr;   // SDL_GPUFence
	bool mapped_ = false;
	int width_ = 0;
	int height_ = 0;
	unsigned int size_ = 0;   // バッファの大きさ
};
// GPU のドライバの名前 (direct3d12・vulkan など。デバッグ表示)
const std::string& DriverName();
// 直前の Present で GPU に送った描く命令・頂点の数 (デバッグ表示)
struct FrameCounts {
	std::size_t commands = 0;
	std::size_t vertices = 0;
};
FrameCounts LastFrameCounts();
// 直前の Present の様子 (動作確認の TMG_FRAME_LOG): 画面の裏の画像を取れて画面に出したか・取るのにかかった時間・GPU の終わりを待った時間 (ns)
struct PresentTiming {
	bool shown = false;
	std::int64_t acquireNs = 0;
	std::int64_t waitNs = 0;
};
PresentTiming LastPresentTiming();

// 今の描画先を BMP ファイルに保存する (動作確認用)
bool SaveScreenshot(const std::string& path);

} // namespace gfx
} // namespace tmg
