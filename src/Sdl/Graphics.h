#pragma once
// SDL3 のラッパー: 描画 (SDL_GPU)
//
// 座標は「ゲームの画面」(sys::WindowSettings の screenWidth × screenHeight) の画素で、左上が (0, 0)。
// 描画はためておき、描画先・画像・ブレンドなどが変わるとき、Present・Capture のときにまとめて GPU に送る。
// 画面はゲームの画面の大きさの画像に描き、Present でウィンドウの大きさに合わせて (縦横比を保って) 出す。
//
// 色は 0xRRGGBB の整数 (Rgb で作る)。

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace tmg {

namespace sdl { struct GpuImage; }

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
	// 譜面エディター (Dear ImGui。同じ GPU のデバイスで描く) に渡す: GPU のテクスチャ (ImTextureID) と、その中のこの画像の範囲 (UV。0〜1)。
	// 無効なら false。ゲームの画像をそのまま (写さずに) エディターの画面に描くのに使う
	bool EditorView(std::uint64_t& texture, float& u0, float& v0, float& u1, float& v1) const;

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
// 譜面エディター (同じ GPU のデバイスで描く) に渡す: ゲームの画面 (最後に描いたフレーム。ScreenWidth × ScreenHeight) の GPU のテクスチャ。無ければ false
bool ScreenEditorView(std::uint64_t& texture);

// ---------------------------------------------------------------------------
// 描画の設定 (以後の描画に効く)
// ---------------------------------------------------------------------------
enum class Blend {
	Normal, // ブレンドしない (ただし透明度を持つ画像は透明度で重ねる)。alpha は使わない
	Alpha,  // alpha (0..255) の濃さで重ねる
	Copy,   // 透明度も含めて、描く画素で上書きする (alpha は使わない)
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
	// 読み取りが終わるまで待ち、画素を返す (失敗したら nullptr)。次の Begin か Release まで有効
	const std::uint8_t* Wait(int& pitch);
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
