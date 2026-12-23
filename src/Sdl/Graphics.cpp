// SDL3 のラッパー: 描画 (SDL_GPU)
//
// 描画の命令 (三角形の列・塗りつぶし) と頂点をためておき、Present / Capture のときに
// 1 つのコマンドバッファにまとめて GPU に送る:
//   1. コピーパス: 頂点と、画像の中身 (読み込んだ画像・文字の画像) を GPU に送る
//   2. 描画先ごとのレンダーパス: ためた順に描く (描画先が変わる・塗りつぶすところでパスを分ける)
//   3. Present: ゲームの画面をスワップチェーンに拡大して写す (縦横比を保ち、余りは黒)
// シェーダーは Sdl/shaders/Sprite.hlsl を DXC で SPIR-V (Vulkan) と DXIL (Direct3D 12) にしたもの (Sdl/shaders/SpriteShaders.h)。
// シェーダーは色に透明度を掛けた形で返し、ブレンドはその形で重ねる (CreatePipelines)。
//
// レイヤー (BeginLayer・EndLayer): 描いたものを仮の描画先にためておき、EndLayer で描いたものの範囲から画像の大きさを決めて、
// ためた命令の描画先と座標をその画像に付け替える。そこからエフェクトを画像から画像へ順にかけ (Sdl/shaders/Effect.hlsl)、元の描画先に重ねる。
// レイヤーの画像は大きさごとに使い回す (同じフレームの中でも、使い終えた後の命令からは使える。TakeLayerImage)。
//
// キャンバス (gfx::Canvas): 前のフレームの絵を持ち続ける描画先 (1 色 16 ビット)。前の絵を薄めるのは、全体に濃さを掛ける四角形 1 つ (AppendScale)。
// 描いている途中で自分の絵を読むときは、描き始める前に写す命令を後から作り、その写しを読む (SourceImage)。
//
// 3D の場面 (Begin3D) は、マルチサンプルの画像と奥行きを持つレイヤー。メッシュ (DrawMesh) は頂点を GPU で動かす (Sdl/shaders/Mesh.hlsl か、
// スキンの頂点シェーダー) ので、レイヤーの画像に付け替えるときは、座標ではなくクリップ空間の倍率と足す値 (MeshUniforms::clipAdjust) を変える。
// メッシュの頂点と番号は、2D の頂点とは別のバッファで送る。
#include "Sdl/Graphics.h"
#include "Sdl/GpuInternal.h"
#include "Sdl/System.h"
#include "Sdl/shaders/EffectShaders.h"
#include "Sdl/shaders/MeshShaders.h"
#include "Sdl/shaders/SpriteShaders.h"

#include "stb_image.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <limits>
#include <numbers>
#include <optional>
#include <span>

namespace tmg::sdl {
namespace {

constexpr SDL_GPUTextureFormat kImageFormat = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
constexpr int kBlendCount = 11; // gfx::Blend の数
constexpr int kLayerAlign = 32;      // レイヤーの画像の大きさの単位 (px。使い回しやすいように)
constexpr int kMaxLayerSize = 8192;  // レイヤーの画像の大きさの上限 (px)
constexpr int kPoolIdleFrames = 300; // 使い回すレイヤーの画像を、使わないフレームがこれだけ続いたら放す
constexpr size_t kMaxFramesInFlight = 3; // VSync を待たないとき、GPU に積んでおけるフレームの数 (Present)
constexpr std::uint32_t kKeptUploadBytes = 16u << 20; // 毎フレーム使い回す転送の置き場の上限。これより大きく送るときは使い捨て (UploadPending)
constexpr int kSamplerCount = 4; // gfx::Filter の順に、端を伸ばすもの 2 つと、繰り返すもの 2 つ
// 描き方 (パイプライン) の種類の鍵: ブレンド (下 4 ビット)・描かない面・奥行きの扱い・描画先が 3D の場面の画像か・1 色 16 ビットの画像か
constexpr int kKeyBlendMask = 0xF;
constexpr int kKeyCullShift = 4;
constexpr int kKeyDepthTest = 1 << 6;
constexpr int kKeyDepthWrite = 1 << 7;
constexpr int kKeyTarget3D = 1 << 8;
constexpr int kKeyTargetWide = 1 << 9;
static_assert(kBlendCount <= kKeyBlendMask + 1);

// GPU に送る頂点 (シェーダーの入力と同じ並び)
struct GpuVertex {
	float x, y, u, v;
	float r, g, b, a;
	float addR, addG, addB, unused;
};

// シェーダーの uniform (HLSL の cbuffer と同じ並び。16 バイト単位)
struct VertexUniforms {
	float targetWidth, targetHeight, unused0, unused1;
};
struct FragmentUniforms {
	std::int32_t textureAlpha;  // 0: 画像の透明度を無視する (不透明として描く)
	std::int32_t testMode;      // 0: 透明な画素は描かない / 1: すべて描く
	std::int32_t premultiplied; // 1: 画像の色に透明度が掛かっている
	std::int32_t output;        // 0: 色に透明度を掛けて返す / 1: 掛けずに返す (Copy) / 2: 掛けて、透明な分を白にする (Darken)
	bool operator==(const FragmentUniforms&) const = default;
};
// エフェクトのシェーダーの uniform (Effect.hlsl の EffectUniforms・スキンの tmg_effect.hlsli と同じ並び)
struct EffectUniforms {
	float width, height;          // 画像の大きさ (px)
	float texelWidth, texelHeight; // 1 / 大きさ
	float originX, originY;       // 画像の左上の、画面での位置 (px)
	float time;                   // 秒
	float unused;
	std::array<float, gfx::kEffectParams> params; // エフェクトごとの値 (組み込みのものは、初めの 16 個だけを使う)
	// カスタムシェーダーに渡すほかの画像 (gfx::Effect::images) ごとに
	std::array<std::array<float, 4>, gfx::kEffectImages> imageRect; // GPU の画像の中の範囲 (uv の左・上・幅・高さ)
	std::array<std::array<float, 4>, gfx::kEffectImages> imageInfo; // 大きさ (px)・色に透明度が掛かっていれば 1・画像があれば 1
};
static_assert(sizeof(EffectUniforms) == 32 + (gfx::kEffectParams + gfx::kEffectImages * 8) * sizeof(float));
// メッシュの頂点シェーダーの uniform (Mesh.hlsl の MeshUniforms・スキンの tmg_mesh.hlsli の TmgMesh と同じ並び。行列は行ごと)
struct MeshUniforms {
	std::array<float, 16> model, view, projection, modelViewProjection, normalMatrix;
	std::array<float, 4> tint;           // 明るさ (rgb) と濃さ (a)
	std::array<float, 4> add;            // 加える色 (rgb)
	std::array<float, 4> lightDirection; // 光の進む向き (長さ 1) と、光を当てるか (w が 1)
	std::array<float, 4> lightColor;     // 光の色と環境光の割合 (a)
	std::array<float, 4> targetSize;     // 描画先の大きさ (px)・時刻 (秒)・遠近感なしのカメラなら 1
	std::array<float, 4> clipAdjust;     // クリップ空間の x・y の倍率と、w を掛けて足す値 (レイヤーの画像に付け替えたとき。EndLayer)
	std::array<float, gfx::kEffectParams> params;
};
static_assert(sizeof(MeshUniforms) == 5 * 64 + 6 * 16 + gfx::kEffectParams * sizeof(float));

// エフェクトの組み込みのシェーダー (Effect.hlsl の入口)
enum class EffectPass { Blur, Threshold, DistanceH, DistanceV, Matrix, Count };

struct Clip {
	bool full = true;
	int x1 = 0, y1 = 0, x2 = 0, y2 = 0;
	bool operator==(const Clip&) const = default;
};

// ためた描画の命令
struct Command {
	// (Skip: 何もしない。キャンバスの描き始めに置いておき、描く途中でその絵が読まれたら、写す命令にする: SourceImage)
	enum class Type { Draw, Fill, Filter, Mesh, Skip } type = Type::Draw;
	std::shared_ptr<GpuImage> target;
	// Draw・Mesh
	std::shared_ptr<GpuImage> texture;
	int blend = 0;
	int sampler = 0;
	Clip clip;
	FragmentUniforms fragment{};
	std::uint32_t first = 0, count = 0;
	// Fill
	SDL_FColor fill{};
	// Filter (State::filters の番号)
	std::uint32_t filter = 0;
	// Mesh (State::meshes の番号)
	std::uint32_t mesh = 0;
};

// ためたメッシュ 1 つ (Command::mesh)
struct MeshRecord {
	std::shared_ptr<GpuVertexShader> shader;
	int key = 0; // 描き方の種類 (描画先が 3D の場面の画像かは、描くときに足す)
	MeshUniforms uniforms{};
	std::uint32_t firstIndex = 0, indexCount = 0; // State::meshIndices の範囲
	std::int32_t vertexOffset = 0;                // 番号に足す数 (State::meshVertices の、このメッシュの初めの頂点)
	float x1 = 0, y1 = 0, x2 = 0, y2 = 0;         // 描画先で描く範囲 (px。EndLayer で画像の大きさを決める)
};

// 3D の場面 (Begin3D) のカメラと光 (描画先の大きさに合わせて作ったもの)
struct Scene {
	Matrix4 view, projection;
	bool ortho = false;
	std::array<float, 4> lightDirection{}; // MeshUniforms と同じ
	std::array<float, 4> lightColor{};
};

// エフェクトのシェーダーで、画像 source の全体を描画先 (同じ大きさ) に描く
struct FilterPass {
	std::shared_ptr<GpuImage> source;
	SDL_GPUGraphicsPipeline* pipeline = nullptr;
	std::shared_ptr<GpuPipeline> keep; // カスタムシェーダー (GPU に送るまで持っておく。組み込みのものなら nullptr)
	std::array<std::shared_ptr<GpuImage>, gfx::kEffectImages> images; // カスタムシェーダーに渡すほかの画像 (無ければ nullptr)
	int sampler = 0;
	EffectUniforms uniforms{};
};

// 開いているレイヤー (BeginLayer)
struct LayerRecord {
	std::shared_ptr<GpuImage> image;  // 仮の描画先 (GPU の画像は無い。大きさは下の本物の描画先と同じ)
	std::size_t targetDepth = 0;      // BeginLayer のときの targetStack の深さ
	std::size_t firstCommand = 0;     // BeginLayer のときの命令の数
	std::optional<Scene> scene;       // 3D の場面 (画像はマルチサンプル・奥行きを持つ)
	bool smooth = false;              // 縁をなめらかにする (画像は 3D の場面と同じもの)
};

// 描いている途中のキャンバス (gfx::Canvas::BeginDraw)
class CanvasRecord {
public:
	std::shared_ptr<GpuImage> image;
	std::shared_ptr<GpuImage> before; // 描き始める前の絵の写し (読まれるまでは nullptr)
	std::size_t copyCommand = 0;      // 写す命令の番号 (写すまでは Command::Type::Skip)
	std::size_t targetDepth = 0;      // BeginDraw のときの targetStack の深さ
	Clip clip;                        // BeginDraw の前の描く範囲
};

// 使い回すレイヤーの画像
struct PooledImage {
	std::shared_ptr<GpuImage> image;
	bool inUse = false;
	bool used = false;        // このフレームで使った
	std::size_t freeFrom = 0; // この番号の命令から使える (使い終えたときの命令の数。前の命令がまだこの画像を使うので)
	int idleFrames = 0;       // 使わなかったフレームの数
};

// 画像の書き換え (コピーパスで送る)
struct Upload {
	std::shared_ptr<GpuImage> image;
	int x = 0, y = 0, w = 0, h = 0;
	std::vector<std::uint8_t> rgba;
};

struct State {
	SDL_GPUDevice* device = nullptr;
	SDL_GPUShaderFormat shaderFormat = SDL_GPU_SHADERFORMAT_INVALID;
	std::array<SDL_GPUGraphicsPipeline*, kBlendCount> pipelines{};
	SDL_GPUShader* spriteVertexShader = nullptr;   // 2D の描画のシェーダー (3D の場面の画像に描くパイプライン・メッシュのパイプラインを作るときにも使う)
	SDL_GPUShader* spriteFragmentShader = nullptr;
	std::map<int, SDL_GPUGraphicsPipeline*> otherSpritePipelines; // 3D の場面・1 色 16 ビットの画像に 2D の描画をするパイプライン (鍵は kKey…。初めて使うときに作る)
	std::shared_ptr<GpuVertexShader> meshShader;   // メッシュの組み込みの頂点シェーダー (Mesh.hlsl)
	SDL_GPUTextureFormat depthFormat = SDL_GPU_TEXTUREFORMAT_INVALID; // 3D の場面の奥行きの形 (無ければ 3D の場面を描かない)
	SDL_GPUSampleCount sampleCount = SDL_GPU_SAMPLECOUNT_1;           // 3D の場面のマルチサンプルの数
	SDL_GPUTextureFormat wideFormat = SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT; // 1 色 16 ビットの画像 (GpuImage::wide) の形
	SDL_GPUShader* effectVertexShader = nullptr; // エフェクトの頂点シェーダー (カスタムシェーダーのパイプラインを作るときにも使う)
	std::array<SDL_GPUGraphicsPipeline*, (size_t)EffectPass::Count> effectPipelines{};
	SDL_GPUSampler* samplers[kSamplerCount]{}; // gfx::Filter の順 (と、その繰り返すもの)
	std::shared_ptr<GpuImage> white;  // 図形を描くときの 1x1 の白
	std::shared_ptr<GpuImage> screen; // ゲームの画面
	// 作り直す前のゲームの画面と、放すまでのフレームの数 (譜面エディターが同じフレームで使っているかもしれないので、すぐには放さない。GraphicsResizeScreen)
	std::vector<std::pair<std::shared_ptr<GpuImage>, int>> retiredScreens;

	// GPU の頂点バッファとコピー用のバッファ (足りなくなったら大きくする)
	SDL_GPUBuffer* vertexBuffer = nullptr;
	std::uint32_t vertexBufferSize = 0;
	SDL_GPUTransferBuffer* uploadBuffer = nullptr;
	std::uint32_t uploadBufferSize = 0;
	SDL_GPUBuffer* meshVertexBuffer = nullptr; // メッシュの頂点と番号
	std::uint32_t meshVertexBufferSize = 0;
	SDL_GPUBuffer* indexBuffer = nullptr;
	std::uint32_t indexBufferSize = 0;

	// ためた描画
	std::vector<GpuVertex> vertices;
	std::vector<Command> commands;
	std::vector<Upload> uploads;
	std::vector<FilterPass> filters;
	std::vector<gfx::MeshVertex> meshVertices;
	std::vector<std::uint32_t> meshIndices;
	std::vector<MeshRecord> meshes;

	// 描画先 (target が空ならゲームの画面) と、BeginDraw・BeginLayer の入れ子
	std::shared_ptr<GpuImage> target;
	std::vector<std::shared_ptr<GpuImage>> targetStack;
	std::vector<LayerRecord> layers;
	std::vector<CanvasRecord> canvases;
	std::vector<PooledImage> layerPool;

	// 描画の設定
	gfx::Blend blend = gfx::Blend::Normal;
	int blendAlpha = 255;
	int bright[3] = { 255, 255, 255 };
	int add[3] = { 0, 0, 0 };
	gfx::Filter filter = gfx::Filter::Bilinear;
	gfx::AlphaTest alphaTest = gfx::AlphaTest::Default;
	Clip clip;

	bool vsync = true;
	std::deque<SDL_GPUFence*> inFlight; // VSync を待たないとき、GPU が描き終えていないフレーム (Present)
	Uint64 lastShownNs = 0;             // VSync を待たないとき、最後に画面に出した時刻 (SDL_GetTicksNS)
	bool commandBufferFailing = false;  // Present でコマンドバッファを取れない状態が続いているか (知らせるのは 1 回だけ)
	std::string driver;                 // GPU のドライバの名前 (デバッグ表示)
	std::size_t lastCommands = 0, lastVertices = 0; // 直前の Present で送った描く命令・頂点の数 (デバッグ表示)
	gfx::PresentTiming lastPresent;     // 直前の Present の様子 (TMG_FRAME_LOG)
	std::array<int, 4> swapMismatch{};  // 画面に出す画像の大きさが窓と合わなかったので、作り直させたときの大きさ (FixSwapchainSize)
	// 開発用: TMG_GPU_STATS=1 で、60 回の Present ごとに 1 フレームの描く命令・頂点・画像の送り出しの数をログに出す
	bool gpuStats = false;
	long long statsFrame = 0;
	std::size_t statsCommands = 0, statsVertices = 0, statsUploads = 0, statsUploadBytes = 0;
	// 動作確認用: TMG_CAPTURE=保存先の頭 (例 /tmp/shot) と TMG_CAPTURE_FRAMES=60,300 で、その番目の Present の直前の画面を BMP に保存する
	std::string capturePrefix;
	std::string captureFrames;
	long long presentCount = 0;
};

State& G() {
	static State state;
	return state;
}

const std::shared_ptr<GpuImage>& CurrentTarget() {
	State& g = G();
	return g.target ? g.target : g.screen;
}

// シェーダーを作る (code: 今の GPU のドライバの形 (SPIR-V か DXIL) のもの)
SDL_GPUShader* CreateShader(SDL_GPUShaderStage stage, std::span<const std::uint8_t> code, const char* entry, int samplers, int uniformBuffers) {
	State& g = G();
	SDL_GPUShaderCreateInfo info{};
	info.code = code.data();
	info.code_size = code.size();
	info.entrypoint = entry;
	info.format = g.shaderFormat;
	info.stage = stage;
	info.num_samplers = (Uint32)samplers;
	info.num_uniform_buffers = (Uint32)uniformBuffers;
	return SDL_CreateGPUShader(g.device, &info);
}
// 組み込みのシェーダー (SPIR-V と DXIL の、今の GPU のドライバのほう)
SDL_GPUShader* CreateShader(SDL_GPUShaderStage stage, std::span<const std::uint8_t> spirv, std::span<const std::uint8_t> dxil, const char* entry, int samplers, int uniformBuffers) {
	return CreateShader(stage, G().shaderFormat == SDL_GPU_SHADERFORMAT_SPIRV ? spirv : dxil, entry, samplers, uniformBuffers);
}

// ブレンドの設定 (シェーダーは色に透明度を掛けて返す (Copy は画像のまま)。Darken は透明な分を白にして返す)
SDL_GPUColorTargetBlendState BlendState(gfx::Blend blend) {
	SDL_GPUColorTargetBlendState state{};
	// keepAlpha: 描画先の透明度を変えない (色だけを変えるもの)。そうでなければ「1 - (1 - 下)(1 - 上)」で重ねる
	auto set = [&state](SDL_GPUBlendFactor source, SDL_GPUBlendFactor destination, SDL_GPUBlendOp op, bool keepAlpha) {
		state.enable_blend = true;
		state.src_color_blendfactor = source;
		state.dst_color_blendfactor = destination;
		state.color_blend_op = op;
		state.src_alpha_blendfactor = keepAlpha ? SDL_GPU_BLENDFACTOR_ZERO : SDL_GPU_BLENDFACTOR_ONE;
		state.dst_alpha_blendfactor = keepAlpha ? SDL_GPU_BLENDFACTOR_ONE : SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
		state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
	};
	switch (blend) {
	case gfx::Blend::Normal:
	case gfx::Blend::Alpha:    set(SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_GPU_BLENDOP_ADD, false); break;
	case gfx::Blend::Copy:     break; // (ブレンドしない)
	case gfx::Blend::Add:      set(SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDOP_ADD, true); break;
	case gfx::Blend::Subtract: set(SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDOP_REVERSE_SUBTRACT, true); break;
	// 下 × (上 × 濃さ + (1 - 濃さ))
	case gfx::Blend::Multiply: set(SDL_GPU_BLENDFACTOR_DST_COLOR, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_GPU_BLENDOP_ADD, true); break;
	// 上 + 下 × (1 - 上)
	case gfx::Blend::Screen:   set(SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_COLOR, SDL_GPU_BLENDOP_ADD, true); break;
	// (MAX・MIN は掛ける値を使わない)
	case gfx::Blend::Lighten:  set(SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDOP_MAX, true); break;
	case gfx::Blend::Darken:   set(SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDFACTOR_ONE, SDL_GPU_BLENDOP_MIN, true); break;
	// 下の色と透明度に、上の濃さ (か、1 - 濃さ) を掛ける
	case gfx::Blend::Mask:
	case gfx::Blend::Erase:
		set(SDL_GPU_BLENDFACTOR_ZERO, blend == gfx::Blend::Mask ? SDL_GPU_BLENDFACTOR_SRC_ALPHA : SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA, SDL_GPU_BLENDOP_ADD, false);
		state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ZERO;
		state.dst_alpha_blendfactor = state.dst_color_blendfactor;
		break;
	}
	return state;
}

// エフェクトのパイプライン (画面全体の三角形 1 つ。頂点の入力なし・ブレンドなし)
SDL_GPUGraphicsPipeline* CreateEffectPipeline(SDL_GPUShader* fragment) {
	State& g = G();
	SDL_GPUColorTargetDescription target{};
	target.format = kImageFormat;
	SDL_GPUGraphicsPipelineCreateInfo info{};
	info.vertex_shader = g.effectVertexShader;
	info.fragment_shader = fragment;
	info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
	info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
	info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
	info.target_info.color_target_descriptions = &target;
	info.target_info.num_color_targets = 1;
	return SDL_CreateGPUGraphicsPipeline(g.device, &info);
}

bool CreateEffectPipelines() {
	State& g = G();
	g.effectVertexShader = CreateShader(SDL_GPU_SHADERSTAGE_VERTEX, shaders::kEffectVertexSpirv, shaders::kEffectVertexDxil, "main", 0, 0);
	if (g.effectVertexShader == nullptr) {
		Log(std::string("effect shader creation failed: ") + SDL_GetError());
		return false;
	}
	class Entry {
	public:
		std::span<const std::uint8_t> spirv, dxil;
		const char* name;
	};
	const Entry entries[] = {
		{ shaders::kEffectBlurSpirv, shaders::kEffectBlurDxil, "BlurMain" },
		{ shaders::kEffectThresholdSpirv, shaders::kEffectThresholdDxil, "ThresholdMain" },
		{ shaders::kEffectDistanceHSpirv, shaders::kEffectDistanceHDxil, "DistanceHMain" },
		{ shaders::kEffectDistanceVSpirv, shaders::kEffectDistanceVDxil, "DistanceVMain" },
		{ shaders::kEffectMatrixSpirv, shaders::kEffectMatrixDxil, "MatrixMain" },
	};
	static_assert(std::size(entries) == (size_t)EffectPass::Count);
	bool ok = true;
	for (size_t i = 0; i < std::size(entries); ++i) {
		SDL_GPUShader* fs = CreateShader(SDL_GPU_SHADERSTAGE_FRAGMENT, entries[i].spirv, entries[i].dxil, entries[i].name, 1, 1);
		g.effectPipelines[i] = fs != nullptr ? CreateEffectPipeline(fs) : nullptr;
		if (fs != nullptr) { SDL_ReleaseGPUShader(g.device, fs); }
		if (g.effectPipelines[i] == nullptr) {
			Log(std::string("effect pipeline creation failed (") + entries[i].name + "): " + SDL_GetError());
			ok = false;
		}
	}
	return ok;
}

// 三角形を描くパイプラインを作る (ピクセルシェーダーは 2D の描画のもの)。mesh: 頂点はメッシュの形 (gfx::MeshVertex。でなければ GpuVertex)。
// key: 種類 (kKey…。3D の場面の画像に描くなら、マルチサンプルと奥行きを使う)
SDL_GPUGraphicsPipeline* CreateDrawPipeline(SDL_GPUShader* vertexShader, bool mesh, int key) {
	State& g = G();
	const SDL_GPUVertexBufferDescription spriteBuffer{ 0, sizeof(GpuVertex), SDL_GPU_VERTEXINPUTRATE_VERTEX, 0 };
	const SDL_GPUVertexAttribute spriteAttributes[] = {
		{ 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, (Uint32)offsetof(GpuVertex, x) },
		{ 1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, (Uint32)offsetof(GpuVertex, u) },
		{ 2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, (Uint32)offsetof(GpuVertex, r) },
		{ 3, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, (Uint32)offsetof(GpuVertex, addR) },
	};
	const SDL_GPUVertexBufferDescription meshBuffer{ 0, sizeof(gfx::MeshVertex), SDL_GPU_VERTEXINPUTRATE_VERTEX, 0 };
	const SDL_GPUVertexAttribute meshAttributes[] = {
		{ 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, (Uint32)offsetof(gfx::MeshVertex, x) },
		{ 1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, (Uint32)offsetof(gfx::MeshVertex, u) },
		{ 2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, (Uint32)offsetof(gfx::MeshVertex, r) },
		{ 3, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, (Uint32)offsetof(gfx::MeshVertex, nx) },
	};
	static_assert(sizeof(gfx::MeshVertex) == 12 * sizeof(float));
	SDL_GPUColorTargetDescription target{};
	target.format = (key & kKeyTargetWide) != 0 ? g.wideFormat : kImageFormat;
	target.blend_state = BlendState((gfx::Blend)(key & kKeyBlendMask));
	SDL_GPUGraphicsPipelineCreateInfo info{};
	info.vertex_shader = vertexShader;
	info.fragment_shader = g.spriteFragmentShader;
	info.vertex_input_state.vertex_buffer_descriptions = mesh ? &meshBuffer : &spriteBuffer;
	info.vertex_input_state.num_vertex_buffers = 1;
	info.vertex_input_state.vertex_attributes = mesh ? meshAttributes : spriteAttributes;
	info.vertex_input_state.num_vertex_attributes = (Uint32)(mesh ? std::size(meshAttributes) : std::size(spriteAttributes));
	info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
	info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
	const auto cull = (gfx::Mesh::Cull)((key >> kKeyCullShift) & 3);
	info.rasterizer_state.cull_mode = cull == gfx::Mesh::Cull::Back ? SDL_GPU_CULLMODE_BACK : cull == gfx::Mesh::Cull::Front ? SDL_GPU_CULLMODE_FRONT : SDL_GPU_CULLMODE_NONE;
	info.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
	if ((key & kKeyTarget3D) != 0) {
		info.multisample_state.sample_count = g.sampleCount;
		info.target_info.has_depth_stencil_target = true;
		info.target_info.depth_stencil_format = g.depthFormat;
		info.depth_stencil_state.enable_depth_test = (key & kKeyDepthTest) != 0;
		info.depth_stencil_state.enable_depth_write = (key & kKeyDepthTest) != 0 && (key & kKeyDepthWrite) != 0;
		info.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL; // (同じ奥行きなら後に描いたものが前。平らなメッシュは描いた順)
	}
	info.target_info.color_target_descriptions = &target;
	info.target_info.num_color_targets = 1;
	return SDL_CreateGPUGraphicsPipeline(g.device, &info);
}

// 描画先 target に 2D の描画をするパイプライン (3D の場面の画像に描くものは、奥行きを使わない)
SDL_GPUGraphicsPipeline* SpritePipeline(int blend, const GpuImage& target) {
	State& g = G();
	const int key = blend | (target.depth != nullptr ? kKeyTarget3D : 0) | (target.wide ? kKeyTargetWide : 0);
	if (key == blend) { return g.pipelines[(size_t)blend]; }
	const auto found = g.otherSpritePipelines.find(key);
	if (found != g.otherSpritePipelines.end()) { return found->second; }
	SDL_GPUGraphicsPipeline* pipeline = CreateDrawPipeline(g.spriteVertexShader, false, key);
	if (pipeline == nullptr) { Log(std::string("pipeline creation failed (3D or canvas): ") + SDL_GetError()); }
	g.otherSpritePipelines[key] = pipeline; // (作れなくても覚えておき、毎回は作り直さない)
	return pipeline;
}

// メッシュのパイプライン (頂点シェーダー shader・種類 key。初めて使うときに作る)
SDL_GPUGraphicsPipeline* MeshPipeline(GpuVertexShader& shader, int key) {
	const auto found = shader.pipelines.find(key);
	if (found != shader.pipelines.end()) { return found->second; }
	SDL_GPUGraphicsPipeline* pipeline = CreateDrawPipeline(shader.shader, true, key);
	if (pipeline == nullptr) { Log(std::string("mesh pipeline creation failed: ") + SDL_GetError()); }
	shader.pipelines[key] = pipeline;
	return pipeline;
}

bool CreatePipelines() {
	State& g = G();
	g.spriteVertexShader = CreateShader(SDL_GPU_SHADERSTAGE_VERTEX, shaders::kSpriteVertexSpirv, shaders::kSpriteVertexDxil, "main", 0, 1);
	g.spriteFragmentShader = CreateShader(SDL_GPU_SHADERSTAGE_FRAGMENT, shaders::kSpriteFragmentSpirv, shaders::kSpriteFragmentDxil, "main", 1, 1);
	if (g.spriteVertexShader == nullptr || g.spriteFragmentShader == nullptr) {
		Log(std::string("shader creation failed: ") + SDL_GetError());
		return false;
	}
	bool ok = true;
	for (int blend = 0; blend < kBlendCount; ++blend) {
		g.pipelines[(size_t)blend] = CreateDrawPipeline(g.spriteVertexShader, false, blend);
		if (g.pipelines[(size_t)blend] == nullptr) {
			Log(std::string("pipeline creation failed: ") + SDL_GetError());
			ok = false;
		}
	}
	// メッシュ (作れなくても、メッシュを描かないだけ)
	auto mesh = std::make_shared<GpuVertexShader>();
	mesh->shader = CreateShader(SDL_GPU_SHADERSTAGE_VERTEX, shaders::kMeshVertexSpirv, shaders::kMeshVertexDxil, "main", 0, 1);
	if (mesh->shader != nullptr) { g.meshShader = std::move(mesh); }
	else { Log(std::string("mesh shader creation failed: ") + SDL_GetError()); }
	return ok;
}

// 3D の場面に使う奥行きの形とマルチサンプルの数を決める
void ChooseSceneFormats() {
	State& g = G();
	g.depthFormat = SDL_GPU_TEXTUREFORMAT_INVALID;
	for (const SDL_GPUTextureFormat format : { SDL_GPU_TEXTUREFORMAT_D32_FLOAT, SDL_GPU_TEXTUREFORMAT_D24_UNORM, SDL_GPU_TEXTUREFORMAT_D16_UNORM }) {
		if (SDL_GPUTextureSupportsFormat(g.device, format, SDL_GPU_TEXTURETYPE_2D, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET)) {
			g.depthFormat = format;
			break;
		}
	}
	g.sampleCount = SDL_GPU_SAMPLECOUNT_1;
	if (g.depthFormat != SDL_GPU_TEXTUREFORMAT_INVALID && SDL_GPUTextureSupportsSampleCount(g.device, kImageFormat, SDL_GPU_SAMPLECOUNT_4) &&
		SDL_GPUTextureSupportsSampleCount(g.device, g.depthFormat, SDL_GPU_SAMPLECOUNT_4)) {
		g.sampleCount = SDL_GPU_SAMPLECOUNT_4;
	}
	Log("3D: depth " + std::string(g.depthFormat == SDL_GPU_TEXTUREFORMAT_INVALID ? "none" : g.depthFormat == SDL_GPU_TEXTUREFORMAT_D32_FLOAT ? "D32" :
		g.depthFormat == SDL_GPU_TEXTUREFORMAT_D24_UNORM ? "D24" : "D16") + ", samples " + (g.sampleCount == SDL_GPU_SAMPLECOUNT_4 ? "4" : "1"));
}

// 1 色 16 ビットの画像 (キャンバス) の形を決める: 整数のもの (画面と同じく、色が 0〜1 に収まる)。使えなければ小数のもの (どの GPU でも使える)
void ChooseWideFormat() {
	State& g = G();
	const bool integer = SDL_GPUTextureSupportsFormat(g.device, SDL_GPU_TEXTUREFORMAT_R16G16B16A16_UNORM, SDL_GPU_TEXTURETYPE_2D,
		SDL_GPU_TEXTUREUSAGE_SAMPLER | SDL_GPU_TEXTUREUSAGE_COLOR_TARGET);
	g.wideFormat = integer ? SDL_GPU_TEXTUREFORMAT_R16G16B16A16_UNORM : SDL_GPU_TEXTUREFORMAT_R16G16B16A16_FLOAT;
	Log(std::string("canvas: ") + (integer ? "RGBA16" : "RGBA16F"));
}

SDL_GPUSampler* CreateSampler(SDL_GPUFilter filter, SDL_GPUSamplerAddressMode address) {
	SDL_GPUSamplerCreateInfo info{};
	info.min_filter = filter;
	info.mag_filter = filter;
	info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
	info.address_mode_u = address;
	info.address_mode_v = address;
	info.address_mode_w = address;
	return SDL_CreateGPUSampler(G().device, &info);
}

SDL_GPUPresentMode ChoosePresentModeFor(bool vsync);

// 表示の方式を選び、どれにしたかをログに残す (ティアリングを調べるとき用)
SDL_GPUPresentMode ChoosePresentMode(bool vsync) {
	const SDL_GPUPresentMode mode = ChoosePresentModeFor(vsync);
	Log(std::string("present mode: ") + (mode == SDL_GPU_PRESENTMODE_MAILBOX ? "MAILBOX" : mode == SDL_GPU_PRESENTMODE_IMMEDIATE ? "IMMEDIATE" : "VSYNC"));
	return mode;
}

SDL_GPUPresentMode ChoosePresentModeFor(bool vsync) {
	State& g = G();
	SDL_Window* window = Window();
	// Vulkan で FastInput (呼ぶ側が画面の更新 1 回に 1 回、決まった時刻に出す) のときは VSYNC (FIFO)。
	// Vulkan の MAILBOX は、ウィンドウ表示ではドライバーが画面に出す時刻を決めるので (NVIDIA など)、出す時刻がそれと近いと
	// 1 枚を 2 回出したり飛ばしたりしてカクつく。FIFO なら出した順に 1 枚ずつ画面の更新に載る。画面の画像は今までどおり待たずに取る
	// (g.vsync は false のまま。更新 1 回に 1 回しか出さないので、取るときに待たされない)
	if (!vsync && ::tmg::sys::CallerPaces() && g.driver == "vulkan") { return SDL_GPU_PRESENTMODE_VSYNC; }
	if (!vsync) {
		// 垂直同期を待たない: MAILBOX (無ければ IMMEDIATE)。
		// MAILBOX は待たずに描いた最新の画面を、画面の更新に合わせて出すので、ティアリングが出ない。
		// IMMEDIATE は画面の更新の途中で切り替わるので、ウィンドウ表示でもティアリングが出る
		// (DxLib のウィンドウ表示は Windows の画面の合成を通っていたので、待たなくても出なかった)
		if (SDL_WindowSupportsGPUPresentMode(g.device, window, SDL_GPU_PRESENTMODE_MAILBOX)) { return SDL_GPU_PRESENTMODE_MAILBOX; }
		if (SDL_WindowSupportsGPUPresentMode(g.device, window, SDL_GPU_PRESENTMODE_IMMEDIATE)) { return SDL_GPU_PRESENTMODE_IMMEDIATE; }
	}
	return SDL_GPU_PRESENTMODE_VSYNC; // どの環境でも使える
}

// 画像 texture を blend で描くときの、ピクセルシェーダーの設定
FragmentUniforms MakeFragment(const GpuImage& texture, gfx::Blend blend, bool drawTransparent) {
	FragmentUniforms fragment{};
	fragment.textureAlpha = texture.alpha ? 1 : 0;
	fragment.testMode = drawTransparent || blend == gfx::Blend::Mask ? 1 : 0; // (マスクは、透明な所を消すので描く)
	fragment.premultiplied = texture.premultiplied ? 1 : 0;
	// (Copy は画像の形のまま写す: 透明度の掛かっていない画像なら掛けずに返す)
	fragment.output = blend == gfx::Blend::Copy ? (texture.premultiplied ? 0 : 1) : blend == gfx::Blend::Darken ? 2 : 0;
	return fragment;
}

// 描く命令を足す (直前の命令と同じ設定なら、その命令の頂点を増やす)
void AppendDraw(const std::shared_ptr<GpuImage>& texture, std::uint32_t first, std::uint32_t count) {
	State& g = G();
	Command command;
	command.type = Command::Type::Draw;
	command.target = CurrentTarget();
	command.texture = texture;
	command.blend = (int)g.blend;
	command.sampler = (int)g.filter;
	command.clip = g.clip;
	command.fragment = MakeFragment(*texture, g.blend, g.alphaTest == gfx::AlphaTest::Always);
	command.first = first;
	command.count = count;
	if (!g.commands.empty()) {
		Command& last = g.commands.back();
		if (last.type == Command::Type::Draw && last.target == command.target && last.texture == command.texture &&
			last.blend == command.blend && last.sampler == command.sampler && last.clip == command.clip &&
			last.fragment == command.fragment && last.first + last.count == first) {
			last.count += count;
			return;
		}
	}
	g.commands.push_back(std::move(command));
}

// 画像 texture の全体を、target の (x, y) から大きさ w × h に、blend・濃さ alpha (1 より大きくてもよい) で描く命令を作る (頂点だけをためる)
Command MakeImageCommand(const std::shared_ptr<GpuImage>& target, const std::shared_ptr<GpuImage>& texture, float x, float y, float w, float h,
	gfx::Blend blend, float alpha, const Clip& clip, bool drawTransparent) {
	State& g = G();
	const GpuVertex corners[4] = {
		{ x, y, 0, 0, 1, 1, 1, alpha, 0, 0, 0, 0 }, { x + w, y, 1, 0, 1, 1, 1, alpha, 0, 0, 0, 0 },
		{ x + w, y + h, 1, 1, 1, 1, 1, alpha, 0, 0, 0, 0 }, { x, y + h, 0, 1, 1, 1, 1, alpha, 0, 0, 0, 0 },
	};
	Command command;
	command.type = Command::Type::Draw;
	command.target = target;
	command.texture = texture;
	command.blend = (int)blend;
	command.sampler = (int)gfx::Filter::Bilinear;
	command.clip = clip;
	command.fragment = MakeFragment(*texture, blend, drawTransparent);
	command.first = (std::uint32_t)g.vertices.size();
	command.count = 6;
	for (const int i : { 0, 1, 2, 0, 2, 3 }) { g.vertices.push_back(corners[i]); }
	return command;
}

// 画像 texture の全体を、target の (x, y) から等倍で描く命令を足す (レイヤー・エフェクト)
void AppendImage(const std::shared_ptr<GpuImage>& target, const std::shared_ptr<GpuImage>& texture, float x, float y, gfx::Blend blend, float alpha, const Clip& clip) {
	G().commands.push_back(MakeImageCommand(target, texture, x, y, (float)texture->width, (float)texture->height, blend, alpha, clip, false));
}

// 画像 source の全体を、target の全体に写す命令を作る (大きさが違えば伸び縮みさせる。透明な所も、そのまま写す)
Command MakeCopyCommand(const std::shared_ptr<GpuImage>& target, const std::shared_ptr<GpuImage>& source) {
	return MakeImageCommand(target, source, 0, 0, (float)target->width, (float)target->height, gfx::Blend::Copy, 1, Clip{}, true);
}

// 描画先の中の四角形 (左上と右下)
class Box {
public:
	float x1 = 0, y1 = 0, x2 = 0, y2 = 0;
};
// target の boxes の中の絵を、色も透明度も keep 倍 (0〜1。0 なら消す) にする命令を足す (キャンバスの前の絵を薄める・マスクの外を消す)
void AppendScale(const std::shared_ptr<GpuImage>& target, std::span<const Box> boxes, float keep, const Clip& clip) {
	State& g = G();
	Command command;
	command.type = Command::Type::Draw;
	command.target = target;
	command.texture = g.white;
	command.blend = (int)gfx::Blend::Mask;
	command.sampler = (int)gfx::Filter::Nearest;
	command.clip = clip;
	command.fragment = MakeFragment(*g.white, gfx::Blend::Mask, true);
	command.first = (std::uint32_t)g.vertices.size();
	auto vertex = [&](float x, float y) { g.vertices.push_back(GpuVertex{ x, y, 0.5f, 0.5f, 1, 1, 1, keep, 0, 0, 0, 0 }); };
	for (const Box& box : boxes) {
		if (!(box.x1 < box.x2 && box.y1 < box.y2)) { continue; }
		vertex(box.x1, box.y1);
		vertex(box.x2, box.y1);
		vertex(box.x2, box.y2);
		vertex(box.x1, box.y1);
		vertex(box.x2, box.y2);
		vertex(box.x1, box.y2);
	}
	command.count = (std::uint32_t)g.vertices.size() - command.first;
	if (command.count > 0) { g.commands.push_back(std::move(command)); }
}

// マスクで重ねるとき: target の、マスクの絵がある範囲 (x1, y1)-(x2, y2) の外を消す (何も描いていない所は、濃さ 0 を掛けたことにする)
void AppendMaskOutside(const std::shared_ptr<GpuImage>& target, float x1, float y1, float x2, float y2, const Clip& clip) {
	constexpr float kReach = 4096; // (描画先がレイヤーなら、画面の外もエフェクトが届く分だけ使う)
	const float left = -kReach, top = -kReach, right = (float)target->width + kReach, bottom = (float)target->height + kReach;
	const Box around[] = { { left, top, right, y1 }, { left, y2, right, bottom }, { left, y1, x1, y2 }, { x2, y1, right, y2 } };
	AppendScale(target, around, 0, clip);
}

// エフェクトのシェーダー pipeline で、画像 source の全体を target (同じ大きさ) に描く命令を足す
void AppendFilter(const std::shared_ptr<GpuImage>& target, const std::shared_ptr<GpuImage>& source, SDL_GPUGraphicsPipeline* pipeline,
	std::shared_ptr<GpuPipeline> keep, gfx::Filter sampler, const std::array<float, gfx::kEffectParams>& params, float originX, float originY, float time) {
	State& g = G();
	FilterPass pass;
	pass.source = source;
	pass.pipeline = pipeline;
	pass.keep = std::move(keep);
	pass.sampler = (int)sampler;
	pass.uniforms = EffectUniforms{ (float)source->width, (float)source->height, 1.f / (float)source->width, 1.f / (float)source->height,
		originX, originY, time, 0, params, {}, {} };
	Command command;
	command.type = Command::Type::Filter;
	command.target = target;
	command.filter = (std::uint32_t)g.filters.size();
	g.filters.push_back(std::move(pass));
	g.commands.push_back(std::move(command));
}

void AppendFill(const std::shared_ptr<GpuImage>& target, float r, float gr, float b, float a) {
	Command command;
	command.type = Command::Type::Fill;
	command.target = target;
	command.fill = SDL_FColor{ r, gr, b, target->alpha ? a : 1.f };
	G().commands.push_back(std::move(command));
}

// 今の明るさ・加える色・濃さを頂点にする
GpuVertex MakeVertex(const Vertex& v) {
	State& g = G();
	const bool usesAlpha = g.blend != gfx::Blend::Normal && g.blend != gfx::Blend::Copy;
	const float alpha = usesAlpha ? std::clamp(g.blendAlpha, 0, 255) / 255.f : 1.f;
	return GpuVertex{
		v.x, v.y, v.u, v.v,
		v.r * g.bright[0] / 255.f, v.g * g.bright[1] / 255.f, v.b * g.bright[2] / 255.f, v.a * alpha,
		g.add[0] / 255.f, g.add[1] / 255.f, g.add[2] / 255.f, 0.f,
	};
}

// GPU のバッファ (頂点・番号) を need バイト以上にする (足りなければ作り直す)
bool EnsureBuffer(SDL_GPUBuffer*& buffer, std::uint32_t& size, std::uint32_t need, SDL_GPUBufferUsageFlags usage) {
	State& g = G();
	if (need <= size) { return true; }
	if (buffer != nullptr) { SDL_ReleaseGPUBuffer(g.device, buffer); }
	size = std::max<std::uint32_t>(need, std::max<std::uint32_t>(size * 2, 1u << 20));
	SDL_GPUBufferCreateInfo info{};
	info.usage = usage;
	info.size = size;
	buffer = SDL_CreateGPUBuffer(g.device, &info);
	if (buffer == nullptr) {
		size = 0;
		Log(std::string("buffer creation failed: ") + SDL_GetError());
		return false;
	}
	return true;
}

// 送る頂点・番号の 1 つ (GPU のバッファと、元のメモリ)
class GeometryPart {
public:
	SDL_GPUBuffer* buffer = nullptr;
	std::span<const std::byte> data;
	std::uint32_t offset = 0; // 転送の置き場の中の位置

	std::uint32_t Bytes() const { return (std::uint32_t)data.size(); }
};

// 転送の置き場に並べるときの区切り (バイト)
constexpr std::uint64_t AlignUpload(std::uint64_t bytes) { return (bytes + 15) / 16 * 16; }

// このフレームの頂点・番号 (2D の頂点・メッシュの頂点・メッシュの番号) と、合わせて送るバイト数
std::array<GeometryPart, 3> GeometryParts(std::uint64_t& total) {
	State& g = G();
	std::array<GeometryPart, 3> parts{};
	parts[0] = GeometryPart{ g.vertexBuffer, std::as_bytes(std::span(g.vertices)), 0 };
	parts[1] = GeometryPart{ g.meshVertexBuffer, std::as_bytes(std::span(g.meshVertices)), 0 };
	parts[2] = GeometryPart{ g.indexBuffer, std::as_bytes(std::span(g.meshIndices)), 0 };
	total = 0;
	for (GeometryPart& part : parts) {
		part.offset = (std::uint32_t)total;
		total += AlignUpload(part.Bytes());
	}
	return parts;
}

// コピーパスで、頂点・番号 (geometryBytes が 0 でなければ。GeometryParts の合計) と g.uploads[begin, end) の画像の中身を送る (total: その合計のバイト数)
bool UploadBatch(SDL_GPUCommandBuffer* commandBuffer, std::uint32_t geometryBytes, std::size_t begin, std::size_t end, std::uint32_t total) {
	State& g = G();
	if (total == 0) { return true; }

	std::array<GeometryPart, 3> parts{};
	if (geometryBytes > 0) {
		std::uint64_t unused = 0;
		if (!EnsureBuffer(g.vertexBuffer, g.vertexBufferSize, (std::uint32_t)(g.vertices.size() * sizeof(GpuVertex)), SDL_GPU_BUFFERUSAGE_VERTEX) ||
			!EnsureBuffer(g.meshVertexBuffer, g.meshVertexBufferSize, (std::uint32_t)(g.meshVertices.size() * sizeof(gfx::MeshVertex)), SDL_GPU_BUFFERUSAGE_VERTEX) ||
			!EnsureBuffer(g.indexBuffer, g.indexBufferSize, (std::uint32_t)(g.meshIndices.size() * sizeof(std::uint32_t)), SDL_GPU_BUFFERUSAGE_INDEX)) {
			return false;
		}
		parts = GeometryParts(unused); // (作り直したバッファを指す)
	}
	// 一度に大きく送るとき (起動・スキンの読み込みで画像を全部送るなど) は、使い捨ての置き場で送ってすぐ手放す。
	// 毎フレームの置き場をその大きさまで広げると、スキン全体 (数百 MB) の置き場をずっと持ち続けてしまう
	// (SDL_ReleaseGPUTransferBuffer は、GPU が使い終えてから解放する)
	SDL_GPUTransferBuffer* transfer = g.uploadBuffer;
	bool oneShot = false;
	if (total > kKeptUploadBytes) {
		SDL_GPUTransferBufferCreateInfo info{};
		info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
		info.size = total;
		transfer = SDL_CreateGPUTransferBuffer(g.device, &info);
		if (transfer == nullptr) {
			Log(std::string("transfer buffer creation failed: ") + SDL_GetError());
			return false;
		}
		oneShot = true;
	}
	else if (total > g.uploadBufferSize) {
		if (g.uploadBuffer != nullptr) { SDL_ReleaseGPUTransferBuffer(g.device, g.uploadBuffer); }
		g.uploadBufferSize = std::min<std::uint32_t>(kKeptUploadBytes, std::max<std::uint32_t>(total, std::max<std::uint32_t>(g.uploadBufferSize * 2, 1u << 20)));
		SDL_GPUTransferBufferCreateInfo info{};
		info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
		info.size = g.uploadBufferSize;
		g.uploadBuffer = SDL_CreateGPUTransferBuffer(g.device, &info);
		if (g.uploadBuffer == nullptr) {
			g.uploadBufferSize = 0;
			Log(std::string("transfer buffer creation failed: ") + SDL_GetError());
			return false;
		}
		transfer = g.uploadBuffer;
	}

	// (cycle = true: 前のフレームの GPU の処理がまだこのバッファを読んでいても、別のバッファに書く)
	MappedTransfer mapped(g.device, transfer, total, !oneShot);
	if (!mapped.IsOpen()) {
		Log(std::string("transfer buffer map failed: ") + SDL_GetError());
		if (oneShot) { SDL_ReleaseGPUTransferBuffer(g.device, transfer); }
		return false;
	}
	bool written = true;
	for (const GeometryPart& part : parts) { written = mapped.Write(part.offset, part.data) && written; }
	std::uint32_t offset = geometryBytes;
	for (std::size_t i = begin; i < end; ++i) {
		const Upload& upload = g.uploads[i];
		written = mapped.Write(offset, std::as_bytes(std::span(upload.rgba))) && written;
		offset += (std::uint32_t)upload.rgba.size();
	}
	mapped.Close();
	if (!written) { // (並べ方の計算が合っていれば起きない)
		Log("transfer buffer overflow");
		if (oneShot) { SDL_ReleaseGPUTransferBuffer(g.device, transfer); }
		return false;
	}

	SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(commandBuffer);
	for (const GeometryPart& part : parts) {
		if (part.Bytes() == 0) { continue; }
		const SDL_GPUTransferBufferLocation source{ transfer, part.offset };
		const SDL_GPUBufferRegion destination{ part.buffer, 0, part.Bytes() };
		SDL_UploadToGPUBuffer(copy, &source, &destination, true);
	}
	offset = geometryBytes;
	for (std::size_t i = begin; i < end; ++i) {
		const Upload& upload = g.uploads[i];
		SDL_GPUTextureTransferInfo source{};
		source.transfer_buffer = transfer;
		source.offset = offset;
		source.pixels_per_row = (Uint32)upload.w;
		source.rows_per_layer = (Uint32)upload.h;
		SDL_GPUTextureRegion destination{};
		destination.texture = upload.image->texture;
		destination.x = (Uint32)upload.x;
		destination.y = (Uint32)upload.y;
		destination.w = (Uint32)upload.w;
		destination.h = (Uint32)upload.h;
		destination.d = 1;
		// (cycle = false: 画像のほかの部分を残す)
		SDL_UploadToGPUTexture(copy, &source, &destination, false);
		offset += (std::uint32_t)upload.rgba.size();
	}
	SDL_EndGPUCopyPass(copy);
	if (oneShot) { SDL_ReleaseGPUTransferBuffer(g.device, transfer); }
	return true;
}

// コピーパスで頂点と画像の中身を送る。一度に送るのは kMaxUploadBatch まで (転送の置き場の大きさは 32 ビット。合わせて 4GB を超えると数えられない)。
// それより多ければ、いくつかに分けて送る (1 つで超える画像は送らない: GPU の画像の大きさの上限を超えているので、作れていない)
bool UploadPending(SDL_GPUCommandBuffer* commandBuffer) {
	State& g = G();
	constexpr std::uint64_t kMaxUploadBatch = 1ull << 30;
	std::uint64_t vertexBytes = 0;
	GeometryParts(vertexBytes);
	if (vertexBytes > kMaxUploadBatch) {
		Log("too many vertices to upload");
		return false;
	}
	std::size_t next = 0;
	bool first = true;
	while (first || next < g.uploads.size()) {
		std::uint64_t total = first ? vertexBytes : 0;
		std::size_t end = next;
		while (end < g.uploads.size() && total + g.uploads[end].rgba.size() <= kMaxUploadBatch) { total += g.uploads[end++].rgba.size(); }
		if (end == next && end < g.uploads.size() && !(first && vertexBytes > 0)) {
			Log("image too large to upload");
			++next; // (送らずに飛ばす)
			continue;
		}
		if (!UploadBatch(commandBuffer, first ? (std::uint32_t)vertexBytes : 0, next, end, (std::uint32_t)total)) { return false; }
		next = end;
		first = false;
	}
	return true;
}

// ためた描画をコマンドバッファに積む (送るのは呼び出し側)
void Record(SDL_GPUCommandBuffer* commandBuffer) {
	State& g = G();
	const bool uploaded = UploadPending(commandBuffer);

	SDL_GPURenderPass* pass = nullptr;
	GpuImage* passTarget = nullptr;
	int boundBlend = -1;
	bool spriteBound = false; // 2D の頂点のバッファと uniform を渡してあるか (メッシュを描くと渡し直す)
	auto endPass = [&] {
		if (pass != nullptr) { SDL_EndGPURenderPass(pass); }
		pass = nullptr;
		passTarget = nullptr;
		boundBlend = -1;
	};
	// (3D の場面の画像は、マルチサンプルの画像に描いて texture に解決する。続きを描けるように、マルチサンプルの画像と奥行きも残す)
	auto beginPass = [&](GpuImage& target, const SDL_FColor* fill) {
		endPass();
		SDL_GPUColorTargetInfo info{};
		info.texture = target.msaa != nullptr ? target.msaa : target.texture;
		info.load_op = fill != nullptr ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
		info.store_op = SDL_GPU_STOREOP_STORE;
		if (target.msaa != nullptr) {
			info.resolve_texture = target.texture;
			info.store_op = SDL_GPU_STOREOP_RESOLVE_AND_STORE;
		}
		if (fill != nullptr) { info.clear_color = *fill; }
		SDL_GPUDepthStencilTargetInfo depth{};
		depth.texture = target.depth;
		depth.clear_depth = 1;
		depth.load_op = fill != nullptr ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
		depth.store_op = SDL_GPU_STOREOP_STORE;
		depth.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
		depth.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;
		pass = SDL_BeginGPURenderPass(commandBuffer, &info, 1, target.depth != nullptr ? &depth : nullptr);
		passTarget = &target;
		spriteBound = false;
		if (pass == nullptr) { return; }
		const SDL_GPUViewport viewport{ 0, 0, (float)target.width, (float)target.height, 0, 1 };
		SDL_SetGPUViewport(pass, &viewport);
	};
	auto bindSprite = [&](const GpuImage& target) {
		if (spriteBound) { return; }
		const SDL_GPUBufferBinding binding{ g.vertexBuffer, 0 };
		if (g.vertexBuffer != nullptr) { SDL_BindGPUVertexBuffers(pass, 0, &binding, 1); }
		const VertexUniforms uniforms{ (float)target.width, (float)target.height, 0, 0 };
		SDL_PushGPUVertexUniformData(commandBuffer, 0, &uniforms, sizeof(uniforms));
		spriteBound = true;
	};
	// 命令の描く範囲 (描画先の中に収めたもの)
	auto scissorOf = [](const Command& command, const GpuImage& target) {
		if (command.clip.full) { return SDL_Rect{ 0, 0, target.width, target.height }; }
		const int x1 = std::clamp(command.clip.x1, 0, target.width), y1 = std::clamp(command.clip.y1, 0, target.height);
		const int x2 = std::clamp(command.clip.x2, 0, target.width), y2 = std::clamp(command.clip.y2, 0, target.height);
		return SDL_Rect{ x1, y1, std::max(0, x2 - x1), std::max(0, y2 - y1) };
	};

	for (const Command& command : g.commands) {
		GpuImage& target = *command.target;
		if (target.texture == nullptr || command.type == Command::Type::Skip) { continue; } // (閉じていないレイヤーの仮の描画先・作れなかったキャンバスなど)
		if (command.type == Command::Type::Fill) {
			// 塗りつぶし = 新しいパスを塗りつぶしで始める
			beginPass(target, &command.fill);
			continue;
		}
		if (command.type == Command::Type::Filter) {
			const FilterPass& filter = g.filters[command.filter];
			if (!uploaded || filter.pipeline == nullptr || filter.source->texture == nullptr) { continue; }
			if (pass == nullptr || passTarget != &target) { beginPass(target, nullptr); }
			if (pass == nullptr) { continue; }
			SDL_BindGPUGraphicsPipeline(pass, filter.pipeline);
			boundBlend = -1;
			const SDL_Rect scissor{ 0, 0, target.width, target.height };
			SDL_SetGPUScissor(pass, &scissor);
			// (カスタムシェーダーは、ほかの画像も読む。無いところは白)
			std::array<SDL_GPUTextureSamplerBinding, 1 + gfx::kEffectImages> samplers{};
			samplers[0] = { filter.source->texture, g.samplers[filter.sampler] };
			for (size_t i = 0; i < filter.images.size(); ++i) {
				samplers[i + 1] = { (filter.images[i] ? filter.images[i] : g.white)->texture, g.samplers[(int)gfx::Filter::Bilinear] };
			}
			SDL_BindGPUFragmentSamplers(pass, 0, samplers.data(), filter.keep ? (Uint32)samplers.size() : 1);
			SDL_PushGPUFragmentUniformData(commandBuffer, 0, &filter.uniforms, sizeof(filter.uniforms));
			SDL_DrawGPUPrimitives(pass, 3, 1, 0, 0);
			continue;
		}
		if (command.type == Command::Type::Mesh) {
			const MeshRecord& mesh = g.meshes[command.mesh];
			if (!uploaded || command.texture->texture == nullptr || g.meshVertexBuffer == nullptr || g.indexBuffer == nullptr) { continue; }
			const SDL_Rect scissor = scissorOf(command, target);
			if (scissor.w == 0 || scissor.h == 0) { continue; }
			if (pass == nullptr || passTarget != &target) { beginPass(target, nullptr); }
			if (pass == nullptr) { continue; }
			SDL_GPUGraphicsPipeline* pipeline = MeshPipeline(*mesh.shader, mesh.key | (target.depth != nullptr ? kKeyTarget3D : 0));
			if (pipeline == nullptr) { continue; }
			SDL_BindGPUGraphicsPipeline(pass, pipeline);
			boundBlend = -1;
			const SDL_GPUBufferBinding vertices{ g.meshVertexBuffer, 0 };
			SDL_BindGPUVertexBuffers(pass, 0, &vertices, 1);
			const SDL_GPUBufferBinding indices{ g.indexBuffer, 0 };
			SDL_BindGPUIndexBuffer(pass, &indices, SDL_GPU_INDEXELEMENTSIZE_32BIT);
			SDL_PushGPUVertexUniformData(commandBuffer, 0, &mesh.uniforms, sizeof(mesh.uniforms));
			spriteBound = false;
			SDL_SetGPUScissor(pass, &scissor);
			const SDL_GPUTextureSamplerBinding sampler{ command.texture->texture, g.samplers[command.sampler] };
			SDL_BindGPUFragmentSamplers(pass, 0, &sampler, 1);
			SDL_PushGPUFragmentUniformData(commandBuffer, 0, &command.fragment, sizeof(command.fragment));
			SDL_DrawGPUIndexedPrimitives(pass, mesh.indexCount, 1, mesh.firstIndex, mesh.vertexOffset, 0);
			continue;
		}
		if (!uploaded || command.count == 0 || command.texture->texture == nullptr) { continue; }
		if (pass == nullptr || passTarget != &target) { beginPass(target, nullptr); }
		if (pass == nullptr) { continue; }
		bindSprite(target);
		if (boundBlend != command.blend) {
			SDL_GPUGraphicsPipeline* pipeline = SpritePipeline(command.blend, target);
			if (pipeline == nullptr) { continue; }
			SDL_BindGPUGraphicsPipeline(pass, pipeline);
			boundBlend = command.blend;
		}
		const SDL_Rect scissor = scissorOf(command, target);
		if (scissor.w == 0 || scissor.h == 0) { continue; }
		SDL_SetGPUScissor(pass, &scissor);
		const SDL_GPUTextureSamplerBinding sampler{ command.texture->texture, g.samplers[command.sampler] };
		SDL_BindGPUFragmentSamplers(pass, 0, &sampler, 1);
		SDL_PushGPUFragmentUniformData(commandBuffer, 0, &command.fragment, sizeof(command.fragment));
		SDL_DrawGPUPrimitives(pass, command.count, 1, command.first, 0);
	}
	endPass();

	g.vertices.clear();
	g.commands.clear();
	g.filters.clear();
	g.meshVertices.clear();
	g.meshIndices.clear();
	g.meshes.clear();
	// 画像の中身を送れなかったときは、次のフレームで送り直す (捨てると、その画像はずっと空のままになる)
	if (uploaded) { g.uploads.clear(); }
	// (ためた命令は送ったので、使っていないレイヤーの画像は、次の命令からどれでも使える)
	for (PooledImage& pooled : g.layerPool) {
		if (!pooled.inUse) { pooled.freeFrom = 0; }
	}
}

// コマンドバッファを取れなかったフレームの後始末: ためた描画を捨て、描画先をゲームの画面に戻す
// (デバイスロストなどで取れない状態が続いても、ためた描画が増え続けないように。画像の中身は送れるまで残す)
void DiscardFrame() {
	State& g = G();
	g.vertices.clear();
	g.commands.clear();
	g.filters.clear();
	g.meshVertices.clear();
	g.meshIndices.clear();
	g.meshes.clear();
	g.target.reset();
	g.targetStack.clear();
	g.layers.clear();
	g.canvases.clear();
	g.clip = Clip{};
	for (PooledImage& pooled : g.layerPool) {
		pooled.inUse = false;
		pooled.freeFrom = 0;
	}
}

// 描画先の (0, 0)-(width, height) を GPU から読み取る
bool ReadPixels(GpuImage& source, int width, int height, CpuImage& out) {
	State& g = G();
	width = std::min(width, source.width);
	height = std::min(height, source.height);
	if (width <= 0 || height <= 0) { return false; }
	SDL_GPUCommandBuffer* commandBuffer = SDL_AcquireGPUCommandBuffer(g.device);
	if (commandBuffer == nullptr) {
		Log(std::string("command buffer: ") + SDL_GetError());
		return false; // (ためた描画は、このフレームの Present で送るか捨てる)
	}
	Record(commandBuffer);

	SDL_GPUTransferBufferCreateInfo info{};
	info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
	info.size = (Uint32)width * (Uint32)height * 4;
	SDL_GPUTransferBuffer* download = SDL_CreateGPUTransferBuffer(g.device, &info);
	if (download == nullptr) {
		SDL_SubmitGPUCommandBuffer(commandBuffer);
		return false;
	}
	SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(commandBuffer);
	SDL_GPUTextureRegion region{};
	region.texture = source.texture;
	region.w = (Uint32)width;
	region.h = (Uint32)height;
	region.d = 1;
	SDL_GPUTextureTransferInfo destination{};
	destination.transfer_buffer = download;
	destination.pixels_per_row = (Uint32)width;
	destination.rows_per_layer = (Uint32)height;
	SDL_DownloadFromGPUTexture(copy, &region, &destination);
	SDL_EndGPUCopyPass(copy);

	SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(commandBuffer);
	bool ok = false;
	if (fence != nullptr) {
		SDL_WaitForGPUFences(g.device, true, &fence, 1);
		SDL_ReleaseGPUFence(g.device, fence);
		MappedTransfer mapped(g.device, download, info.size, false);
		if (mapped.IsOpen()) {
			const std::span<const std::uint8_t> pixels = mapped.Bytes();
			out.width = width;
			out.height = height;
			out.pitch = width * 4;
			out.pixels.resize((size_t)out.pitch * height);
			// RGBA → B, G, R, 255
			for (size_t i = 0; i < (size_t)width * height; ++i) {
				out.pixels[i * 4 + 0] = pixels[i * 4 + 2];
				out.pixels[i * 4 + 1] = pixels[i * 4 + 1];
				out.pixels[i * 4 + 2] = pixels[i * 4 + 0];
				out.pixels[i * 4 + 3] = 255;
			}
			mapped.Close();
			ok = true;
		}
	}
	SDL_ReleaseGPUTransferBuffer(g.device, download);
	return ok;
}

bool SaveBmp(const CpuImage& image, const std::string& path) {
	SDL_Surface* surface = SDL_CreateSurfaceFrom(image.width, image.height, SDL_PIXELFORMAT_BGRA32,
		const_cast<std::uint8_t*>(image.pixels.data()), image.pitch);
	if (surface == nullptr) { return false; }
	const bool ok = SDL_SaveBMP(surface, path.c_str());
	SDL_DestroySurface(surface);
	return ok;
}

// 描いたものを、TMG_CAPTURE の値に _名前.bmp を付けたファイルに書く (動作確認用)
void SaveShot(GpuImage& source, const std::string& name) {
	CpuImage image;
	const std::string& prefix = G().capturePrefix;
	if (!prefix.empty() && ReadPixels(source, source.width, source.height, image)) { SaveBmp(image, prefix + "_" + name + ".bmp"); }
}

void CaptureIfRequested() {
	State& g = G();
	++g.presentCount;
	if (g.capturePrefix.empty()) { return; }
	const std::string list = "," + g.captureFrames + ",";
	std::string name = std::exchange(TestInputState().shot, ""); // (TMG_TEST_INPUT の shot)
	if (name.empty()) {
		name = std::to_string(g.presentCount);
		if (list.find("," + name + ",") == std::string::npos) { return; }
	}
	SaveShot(*g.screen, name);
}

// 単色の三角形 (白い 1x1 の画像を貼る)
void PushSolidTriangles(std::span<const float> xy, Color color) {
	const float r = ((color >> 16) & 0xFF) / 255.f, gr = ((color >> 8) & 0xFF) / 255.f, b = (color & 0xFF) / 255.f;
	std::vector<Vertex> vertices;
	vertices.reserve(xy.size() / 2);
	for (size_t i = 0; i + 1 < xy.size(); i += 2) { vertices.push_back(Vertex{ xy[i], xy[i + 1], 0.5f, 0.5f, r, gr, b, 1.f }); }
	DrawTriangles(G().white, vertices);
}

void PushSolidQuad(float x1, float y1, float x2, float y2, float x3, float y3, float x4, float y4, Color color) {
	const float xy[] = { x1, y1, x2, y2, x3, y3, x1, y1, x3, y3, x4, y4 };
	PushSolidTriangles(xy, color);
}

// GPU のテクスチャを作る (中身は決まっていない。作れなければ nullptr)
SDL_GPUTexture* NewTexture(SDL_GPUTextureFormat format, SDL_GPUTextureUsageFlags usage, int width, int height, SDL_GPUSampleCount samples) {
	SDL_GPUTextureCreateInfo info{};
	info.type = SDL_GPU_TEXTURETYPE_2D;
	info.format = format;
	info.usage = usage;
	info.width = (Uint32)width;
	info.height = (Uint32)height;
	info.layer_count_or_depth = 1;
	info.num_levels = 1;
	info.sample_count = samples;
	SDL_GPUTexture* texture = SDL_CreateGPUTexture(G().device, &info);
	if (texture == nullptr) { Log(std::string("texture creation failed: ") + SDL_GetError()); }
	return texture;
}

// GPU の画像を作る (中身は決まっていない。wide: 1 色 16 ビット)
std::shared_ptr<GpuImage> NewImage(int width, int height, bool alpha, bool renderTarget, bool wide = false) {
	State& g = G();
	if (g.device == nullptr || width <= 0 || height <= 0) { return nullptr; }
	SDL_GPUTexture* texture = NewTexture(wide ? g.wideFormat : kImageFormat, SDL_GPU_TEXTUREUSAGE_SAMPLER | (renderTarget ? SDL_GPU_TEXTUREUSAGE_COLOR_TARGET : 0),
		width, height, SDL_GPU_SAMPLECOUNT_1);
	if (texture == nullptr) { return nullptr; }
	auto image = std::make_shared<GpuImage>();
	image->texture = texture;
	image->width = width;
	image->height = height;
	image->alpha = alpha;
	image->renderTarget = renderTarget;
	image->wide = wide;
	return image;
}

// 3D の場面の画像 (マルチサンプルの画像と奥行きを持つ。色に透明度を掛けた形)。作れなければ nullptr
std::shared_ptr<GpuImage> NewSceneImage(int width, int height) {
	State& g = G();
	if (g.depthFormat == SDL_GPU_TEXTUREFORMAT_INVALID) { return nullptr; }
	auto image = NewImage(width, height, true, true);
	if (!image) { return nullptr; }
	if (g.sampleCount != SDL_GPU_SAMPLECOUNT_1) {
		image->msaa = NewTexture(kImageFormat, SDL_GPU_TEXTUREUSAGE_COLOR_TARGET, width, height, g.sampleCount);
		if (image->msaa == nullptr) { return nullptr; }
	}
	image->depth = NewTexture(g.depthFormat, SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET, width, height, g.sampleCount);
	if (image->depth == nullptr) { return nullptr; }
	return image;
}

// ---- レイヤー ----

// レイヤー・エフェクトの画像 (width × height。色に透明度を掛けた形。scene なら 3D の場面の画像、wide なら 1 色 16 ビット) を借りる。
// firstUse: 初めてこの画像を使う命令の番号
// (同じフレームの中では、それより前に使い終えたものだけを使い回す。それより後の命令がまだ前の中身を使うので)
std::shared_ptr<GpuImage> TakeLayerImage(int width, int height, std::size_t firstUse, bool scene = false, bool wide = false) {
	State& g = G();
	for (PooledImage& pooled : g.layerPool) {
		if (!pooled.inUse && pooled.freeFrom <= firstUse && pooled.image->width == width && pooled.image->height == height &&
			(pooled.image->depth != nullptr) == scene && pooled.image->wide == wide) {
			pooled.inUse = pooled.used = true;
			return pooled.image;
		}
	}
	auto image = scene ? NewSceneImage(width, height) : NewImage(width, height, true, true, wide);
	if (!image) { return nullptr; }
	image->premultiplied = true;
	PooledImage pooled;
	pooled.image = image;
	pooled.inUse = pooled.used = true;
	g.layerPool.push_back(std::move(pooled));
	return image;
}

// 借りた画像を返す (今までに足した命令の後から、ほかで使える)
void ReturnLayerImage(const std::shared_ptr<GpuImage>& image) {
	State& g = G();
	for (PooledImage& pooled : g.layerPool) {
		if (pooled.image == image) {
			pooled.inUse = false;
			pooled.freeFrom = g.commands.size();
			return;
		}
	}
}

// 描く画像 image の、GPU で読むもの。描いている途中のキャンバスなら、描き始める前の絵の写し (描画先を読みながら描くことはできないので)。
// 読めなければ nullptr (今の描画先そのもの・写しを作れない)
std::shared_ptr<GpuImage> SourceImage(const std::shared_ptr<GpuImage>& image) {
	State& g = G();
	const auto open = std::find_if(g.canvases.begin(), g.canvases.end(), [&](const CanvasRecord& canvas) { return canvas.image == image; });
	if (open == g.canvases.end()) { return image == CurrentTarget() ? nullptr : image; }
	if (!open->before && image->texture != nullptr && open->copyCommand < g.commands.size()) {
		// (初めて読むとき: 描き始めに置いておいた命令を、写す命令にする)
		open->before = TakeLayerImage(image->width, image->height, open->copyCommand, false, image->wide);
		if (open->before) { g.commands[open->copyCommand] = MakeCopyCommand(open->before, image); }
	}
	return open->before;
}

// エフェクトの絵が、描いたものの範囲から広がる幅 (px)
float LayerPadding(std::span<const gfx::Effect> effects) {
	float padding = 0;
	for (const gfx::Effect& effect : effects) {
		switch (effect.kind) {
		case gfx::Effect::Kind::Blur:
		case gfx::Effect::Kind::Glow:    padding += effect.radius; break;
		case gfx::Effect::Kind::Shadow:  padding += std::max(std::abs(effect.x), std::abs(effect.y)) + effect.radius; break;
		case gfx::Effect::Kind::Outline: padding += effect.size + effect.radius + 1; break;
		case gfx::Effect::Kind::Matrix:  break;
		case gfx::Effect::Kind::Shader:  padding += effect.padding; break;
		}
	}
	return std::clamp(padding, 0.f, 2048.f);
}

// カスタムシェーダーに渡すほかの画像 (gfx::Effect::images) を pass に入れる
void SetFilterImages(FilterPass& pass, std::span<const Texture, gfx::kEffectImages> images) {
	for (size_t i = 0; i < images.size(); ++i) {
		std::shared_ptr<GpuImage> image;
		float u0 = 0, v0 = 0, u1 = 0, v1 = 0;
		if (images[i].GpuView(image, u0, v0, u1, v1)) { image = SourceImage(image); }
		if (!image || image->texture == nullptr) { continue; }
		pass.uniforms.imageRect[i] = { u0, v0, u1 - u0, v1 - v0 };
		pass.uniforms.imageInfo[i] = { (float)images[i].Width(), (float)images[i].Height(), image->premultiplied ? 1.f : 0.f, 1.f };
		pass.images[i] = std::move(image);
	}
}

// レイヤーの画像 layer (左上は画面の (originX, originY)) にエフェクトを順にかけた画像を返す。使った画像は temporaries に入れる (呼ぶ側が返す)
std::shared_ptr<GpuImage> ApplyEffects(std::shared_ptr<GpuImage> layer, std::span<const gfx::Effect> effects, float originX, float originY,
	std::vector<std::shared_ptr<GpuImage>>& temporaries) {
	State& g = G();
	const int width = layer->width, height = layer->height;
	auto temporary = [&]() {
		auto image = TakeLayerImage(width, height, g.commands.size());
		if (image) { temporaries.push_back(image); }
		return image;
	};
	auto builtin = [&](EffectPass pass) { return g.effectPipelines[(size_t)pass]; };
	// ぼかし (横と縦の 2 回)。silhouette: 透明度だけを使って、その色 (rgb) と濃さ (a) の影にする
	auto blur = [&](const std::shared_ptr<GpuImage>& source, float radius, const std::array<float, 4>* silhouette) -> std::shared_ptr<GpuImage> {
		radius = std::clamp(radius, 0.f, 256.f);
		if (radius <= 0 && silhouette == nullptr) { return source; }
		std::array<float, gfx::kEffectParams> params{ radius, 1, 0, 0 };
		if (silhouette != nullptr) { std::copy(silhouette->begin(), silhouette->end(), params.begin() + 4); }
		auto horizontal = temporary();
		if (!horizontal) { return source; }
		AppendFilter(horizontal, source, builtin(EffectPass::Blur), nullptr, gfx::Filter::Bilinear, params, originX, originY, 0);
		if (radius <= 0) { return horizontal; }
		auto vertical = temporary();
		if (!vertical) { return horizontal; }
		AppendFilter(vertical, horizontal, builtin(EffectPass::Blur), nullptr, gfx::Filter::Bilinear, { radius, 0, 1, 0 }, originX, originY, 0);
		return vertical;
	};
	auto rgba = [](Color color, float alpha) {
		return std::array<float, 4>{ ((color >> 16) & 0xFF) / 255.f, ((color >> 8) & 0xFF) / 255.f, (color & 0xFF) / 255.f, std::clamp(alpha, 0.f, 1.f) };
	};
	// 画像 under の上に layer を重ねた画像 (under は (dx, dy) ずらす)
	auto stack = [&](const std::shared_ptr<GpuImage>& under, float dx, float dy, const std::shared_ptr<GpuImage>& over, gfx::Blend overBlend, float overAlpha) {
		auto out = temporary();
		if (!out) { return over; }
		AppendFill(out, 0, 0, 0, 0);
		if (under) { AppendImage(out, under, dx, dy, gfx::Blend::Normal, 1, Clip{}); }
		AppendImage(out, over, 0, 0, overBlend, overAlpha, Clip{});
		return out;
	};

	std::optional<std::array<float, 12>> matrix; // まだかけていない色の行列 (続けてかけるものはまとめる)
	auto flushMatrix = [&]() {
		if (!matrix) { return; }
		std::array<float, gfx::kEffectParams> params{};
		std::copy(matrix->begin(), matrix->end(), params.begin());
		matrix.reset();
		if (auto out = temporary()) {
			AppendFilter(out, layer, builtin(EffectPass::Matrix), nullptr, gfx::Filter::Nearest, params, originX, originY, 0);
			layer = out;
		}
	};
	for (const gfx::Effect& effect : effects) {
		if (effect.kind == gfx::Effect::Kind::Matrix) {
			matrix = matrix ? gfx::ComposeColorMatrix(*matrix, effect.matrix) : effect.matrix;
			continue;
		}
		flushMatrix();
		switch (effect.kind) {
		case gfx::Effect::Kind::Blur:
			layer = blur(layer, effect.radius, nullptr);
			break;
		case gfx::Effect::Kind::Glow: {
			// 明るい所を取り出してぼかし、元の画像に強さを掛けて加算する
			auto bright = temporary();
			if (!bright) { break; }
			const auto color = rgba(effect.color, 1);
			AppendFilter(bright, layer, builtin(EffectPass::Threshold), nullptr, gfx::Filter::Nearest,
				{ std::clamp(effect.threshold, 0.f, 1.f), effect.hasColor ? 1.f : 0.f, 0, 0, color[0], color[1], color[2], 0 }, originX, originY, 0);
			auto light = blur(bright, std::max(effect.radius, 1.f), nullptr);
			layer = stack(effect.only ? nullptr : layer, 0, 0, light, gfx::Blend::Add, std::clamp(effect.strength, 0.f, 16.f));
			break;
		}
		case gfx::Effect::Kind::Shadow: {
			const auto color = rgba(effect.color, effect.alpha);
			auto shadow = blur(layer, effect.radius, &color);
			layer = stack(shadow, std::clamp(effect.x, -1024.f, 1024.f), std::clamp(effect.y, -1024.f, 1024.f), layer, gfx::Blend::Normal, 1);
			break;
		}
		case gfx::Effect::Kind::Outline: {
			// 形のふちからの距離を横・縦の 2 回で出し、太さの中を塗る
			const float size = std::clamp(effect.size, 0.f, 128.f);
			auto distance = temporary();
			auto edge = temporary();
			if (!distance || !edge) { break; }
			const auto color = rgba(effect.color, effect.alpha);
			AppendFilter(distance, layer, builtin(EffectPass::DistanceH), nullptr, gfx::Filter::Nearest, { size }, originX, originY, 0);
			AppendFilter(edge, distance, builtin(EffectPass::DistanceV), nullptr, gfx::Filter::Nearest,
				{ size, 0, 0, 0, color[0], color[1], color[2], color[3] }, originX, originY, 0);
			layer = stack(blur(edge, effect.radius, nullptr), 0, 0, layer, gfx::Blend::Normal, 1);
			break;
		}
		case gfx::Effect::Kind::Shader: {
			const auto& pipeline = effect.shader.Pipeline();
			auto out = pipeline ? temporary() : nullptr;
			if (!out) { break; }
			AppendFilter(out, layer, pipeline->pipeline, pipeline, gfx::Filter::Bilinear, effect.params, originX, originY, effect.time);
			SetFilterImages(g.filters.back(), effect.images);
			layer = out;
			break;
		}
		case gfx::Effect::Kind::Matrix:
			break;
		}
	}
	flushMatrix();
	return layer;
}

// 描画先を、入れ子の深さが depth だったとき (BeginLayer・BeginDraw の前) に戻す
void RestoreTarget(std::size_t depth) {
	State& g = G();
	if (g.targetStack.size() <= depth) { return; }
	g.target = std::move(g.targetStack[depth]);
	g.targetStack.resize(depth);
}

// 一番後に開いたキャンバスを閉じる
void CloseCanvas() {
	State& g = G();
	const CanvasRecord canvas = std::move(g.canvases.back());
	g.canvases.pop_back();
	RestoreTarget(canvas.targetDepth);
	g.clip = canvas.clip;
	if (canvas.before) { ReturnLayerImage(canvas.before); }
}

// 今の画面: 開いているレイヤー・キャンバスの下の、本物の描画先
const std::shared_ptr<GpuImage>& BaseTarget() {
	State& g = G();
	auto temporary = [&](const std::shared_ptr<GpuImage>& image) {
		return image && (image->texture == nullptr || std::any_of(g.canvases.begin(), g.canvases.end(), [&](const CanvasRecord& canvas) { return canvas.image == image; }));
	};
	const std::shared_ptr<GpuImage>* base = &g.target;
	for (std::size_t i = g.targetStack.size(); i > 0 && temporary(*base); --i) { base = &g.targetStack[i - 1]; }
	return *base ? *base : g.screen;
}

// レイヤーを開く (scene があれば 3D の場面。smooth なら縁をなめらかにする)
void OpenLayer(std::optional<Scene> scene, bool smooth = false) {
	State& g = G();
	// 仮の描画先 (EndLayer で、描いたものの範囲の大きさの画像に付け替える)。大きさは下の本物の描画先と同じ (エフェクトが届く範囲を限るのに使う)
	const std::shared_ptr<GpuImage>& current = CurrentTarget();
	auto image = std::make_shared<GpuImage>();
	image->width = current ? current->width : 0;
	image->height = current ? current->height : 0;
	image->renderTarget = true;
	image->premultiplied = true;
	LayerRecord layer;
	layer.image = image;
	layer.targetDepth = g.targetStack.size();
	layer.firstCommand = g.commands.size();
	layer.scene = std::move(scene);
	layer.smooth = smooth;
	g.targetStack.push_back(g.target);
	g.target = image;
	AppendFill(image, 0, 0, 0, 0);
	g.layers.push_back(std::move(layer));
}

// 今の描画先が 3D の場面なら、その場面 (無ければ nullptr)
const Scene* CurrentScene() {
	const State& g = G();
	if (g.layers.empty() || !g.layers.back().scene || g.target != g.layers.back().image) { return nullptr; }
	return &*g.layers.back().scene;
}

// カメラと光を、大きさ width × height の描画先に合わせた場面にする
Scene MakeScene(const gfx::Camera& camera, const gfx::Light& light, float width, float height) {
	constexpr float kDegree = std::numbers::pi_v<float> / 180;
	auto finite = [](float value, float fallback) { return std::isfinite(value) ? value : fallback; };
	const float fov = std::clamp(finite(camera.fov, 45), 1.f, 179.f) * kDegree;
	const float tangent = std::tan(fov / 2);
	const float distance = height / 2 / tangent; // (z = 0 の面が等倍に見える距離)
	const float nearZ = std::max(finite(camera.nearZ, 10), 0.001f);
	const float farZ = std::max(finite(camera.farZ, 100000), nearZ * 1.001f);
	const float eye[3] = { camera.x.value_or(width / 2), camera.y.value_or(height / 2), camera.z.value_or(-distance) };
	const float target[3] = { camera.lookX.value_or(width / 2), camera.lookY.value_or(height / 2), camera.lookZ.value_or(0) };
	auto normalize = [](std::array<float, 3> v, std::array<float, 3> fallback) {
		const float length = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
		if (!(length > 1e-6f) || !std::isfinite(length)) { return fallback; }
		return std::array<float, 3>{ v[0] / length, v[1] / length, v[2] / length };
	};
	auto cross = [](const std::array<float, 3>& a, const std::array<float, 3>& b) {
		return std::array<float, 3>{ a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0] };
	};
	// カメラから見た空間の軸: 右 (x)・下 (y)・見る向き (z)
	const std::array<float, 3> forward = normalize({ target[0] - eye[0], target[1] - eye[1], target[2] - eye[2] }, { 0, 0, 1 });
	const std::array<float, 3> down = std::abs(forward[1]) > 0.999f ? std::array<float, 3>{ 0, 0, forward[1] > 0 ? -1.f : 1.f } : std::array<float, 3>{ 0, 1, 0 };
	std::array<float, 3> right = normalize(cross(down, forward), { 1, 0, 0 });
	std::array<float, 3> below = cross(forward, right);
	const float roll = finite(camera.roll, 0) * kDegree;
	if (roll != 0) {
		const float c = std::cos(roll), s = std::sin(roll);
		const std::array<float, 3> r = right, d = below;
		for (size_t i = 0; i < 3; ++i) {
			right[i] = r[i] * c + d[i] * s;
			below[i] = d[i] * c - r[i] * s;
		}
	}
	Scene scene;
	const std::array<float, 3> axes[3] = { right, below, forward };
	for (size_t row = 0; row < 3; ++row) {
		for (size_t column = 0; column < 3; ++column) { scene.view.m[row * 4 + column] = axes[row][column]; }
		scene.view.m[row * 4 + 3] = -(axes[row][0] * eye[0] + axes[row][1] * eye[1] + axes[row][2] * eye[2]);
	}
	scene.ortho = camera.ortho;
	auto& p = scene.projection.m;
	p = {};
	if (camera.ortho) {
		// (z = 0 の面と同じく、1 が 1 画素。奥行きは near〜far を 0〜1 に)
		p[0] = 2 / width;
		p[5] = -2 / height;
		p[10] = 1 / (farZ - nearZ);
		p[11] = -nearZ / (farZ - nearZ);
		p[15] = 1;
	}
	else {
		p[0] = 1 / (tangent * width / height);
		p[5] = -1 / tangent; // (カメラから見た空間の y は下向き、クリップ空間の y は上向き)
		p[10] = farZ / (farZ - nearZ);
		p[11] = -nearZ * farZ / (farZ - nearZ);
		p[14] = 1;
	}
	const std::array<float, 3> direction = normalize({ finite(light.x, 1), finite(light.y, 1), finite(light.z, 2) }, { 0, 0, 1 });
	scene.lightDirection = { direction[0], direction[1], direction[2], light.enabled ? 1.f : 0.f };
	scene.lightColor = { ((light.color >> 16) & 0xFF) / 255.f, ((light.color >> 8) & 0xFF) / 255.f, (light.color & 0xFF) / 255.f,
		std::clamp(finite(light.ambient, 0.5f), 0.f, 1.f) };
	return scene;
}

} // namespace

// ============================================================================
// 内部の関数
// ============================================================================

GpuImage::~GpuImage() {
	SDL_GPUDevice* device = G().device;
	if (device == nullptr) { return; }
	for (SDL_GPUTexture* t : { texture, msaa, depth }) {
		if (t != nullptr) { SDL_ReleaseGPUTexture(device, t); }
	}
}

GpuVertexShader::~GpuVertexShader() {
	SDL_GPUDevice* device = G().device;
	if (device == nullptr) { return; }
	for (const auto& [key, pipeline] : pipelines) {
		if (pipeline != nullptr) { SDL_ReleaseGPUGraphicsPipeline(device, pipeline); }
	}
	if (shader != nullptr) { SDL_ReleaseGPUShader(device, shader); }
}

GpuPipeline::~GpuPipeline() {
	if (pipeline != nullptr && G().device != nullptr) { SDL_ReleaseGPUGraphicsPipeline(G().device, pipeline); }
}

std::shared_ptr<GpuImage> CreateImage(int width, int height, bool alpha, bool renderTarget, std::span<const std::uint8_t> rgba) {
	auto image = NewImage(width, height, alpha, renderTarget);
	if (!image) { return nullptr; }
	if (!rgba.empty()) {
		if (rgba.size() < (size_t)width * height * 4) { return nullptr; } // (中身が足りない)
		UpdateImage(image, 0, 0, width, height, rgba);
	}
	else if (renderTarget) { AppendFill(image, 0, 0, 0, 0); } // GPU の画像の中身は決まっていないので塗っておく
	else {
		const std::vector<std::uint8_t> clear((size_t)width * height * 4, 0);
		UpdateImage(image, 0, 0, width, height, clear);
	}
	return image;
}

void UpdateImage(const std::shared_ptr<GpuImage>& image, int x, int y, int width, int height, std::span<const std::uint8_t> rgba) {
	if (!image || width <= 0 || height <= 0) { return; }
	const size_t bytes = (size_t)width * height * 4;
	if (rgba.size() < bytes) { return; }
	Upload upload;
	upload.image = image;
	upload.x = x;
	upload.y = y;
	upload.w = width;
	upload.h = height;
	upload.rgba.assign(rgba.begin(), rgba.begin() + (std::ptrdiff_t)bytes);
	G().uploads.push_back(std::move(upload));
}

void DrawTriangles(const std::shared_ptr<GpuImage>& image, std::span<const Vertex> vertices, float dx, float dy) {
	State& g = G();
	if (!image || vertices.empty() || g.device == nullptr) { return; }
	const std::shared_ptr<GpuImage> source = SourceImage(image);
	if (!source) { return; } // (自分自身には描けない)
	const std::size_t first = g.vertices.size();
	const GpuVertex tint = MakeVertex({ 0, 0, 0, 0, 1, 1, 1, 1 }); // (明るさ・加える色・濃さは、どの頂点も同じ)
	g.vertices.resize(first + vertices.size());
	GpuVertex* out = g.vertices.data() + first;
	for (const Vertex& v : vertices) {
		*out++ = GpuVertex{ v.x + dx, v.y + dy, v.u, v.v, v.r * tint.r, v.g * tint.g, v.b * tint.b, v.a * tint.a, tint.addR, tint.addG, tint.addB, 0 };
	}
	AppendDraw(source, (std::uint32_t)first, (std::uint32_t)vertices.size());
}

std::shared_ptr<GpuImage> CreateSmoothTarget(int width, int height) {
	auto image = NewSceneImage(width, height);
	if (!image) { image = NewImage(width, height, true, true); }
	if (image) { image->premultiplied = true; }
	return image;
}

void BeginTarget(const std::shared_ptr<GpuImage>& image, float r, float g, float b) {
	State& state = G();
	state.targetStack.push_back(state.target);
	state.target = image;
	state.clip = Clip{};
	AppendFill(image, r, g, b, 1);
}

void EndTarget() {
	State& g = G();
	if (g.targetStack.empty()) { return; }
	g.target = std::move(g.targetStack.back());
	g.targetStack.pop_back();
	g.clip = Clip{};
}

bool TargetIsSmooth() {
	const std::shared_ptr<GpuImage>& target = CurrentTarget();
	return target && target->msaa != nullptr;
}

void PresentTo(SDL_Window* window, GpuImage& image) {
	State& g = G();
	if (g.device == nullptr) { return; }
	if (const std::string name = std::exchange(TestInputState().editorShot, ""); !name.empty()) { SaveShot(image, name); }
	SDL_GPUCommandBuffer* commandBuffer = SDL_AcquireGPUCommandBuffer(g.device);
	if (commandBuffer == nullptr) {
		DiscardFrame();
		return;
	}
	Record(commandBuffer);
	SDL_GPUTexture* swapchain = nullptr;
	Uint32 width = 0, height = 0;
	if (SDL_AcquireGPUSwapchainTexture(commandBuffer, window, &swapchain, &width, &height) && swapchain != nullptr) {
		SDL_GPUBlitInfo blit{};
		blit.source.texture = image.texture;
		blit.source.w = blit.destination.w = std::min(width, (Uint32)image.width);
		blit.source.h = blit.destination.h = std::min(height, (Uint32)image.height);
		blit.destination.texture = swapchain;
		blit.load_op = SDL_GPU_LOADOP_CLEAR; // (大きさを変えている間の余りは黒)
		blit.clear_color = SDL_FColor{ 0, 0, 0, 1 };
		blit.filter = SDL_GPU_FILTER_NEAREST;
		SDL_BlitGPUTexture(commandBuffer, &blit);
	}
	SDL_SubmitGPUCommandBuffer(commandBuffer);
}

SDL_GPUDevice* GpuDevice() { return G().device; }

bool GraphicsInit(bool vsync, const std::string& driver) {
	State& g = G();
	const bool debug = std::getenv("TMG_GPU_DEBUG") != nullptr;
	constexpr SDL_GPUShaderFormat shaderFormats = SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL;
	// 描画エンジンを決めていれば、それで作る (作れなければ SDL が選ぶもので作り直す)
	const bool chosen = !driver.empty() && driver != "Auto";
	g.device = SDL_CreateGPUDevice(shaderFormats, debug, chosen ? driver.c_str() : nullptr);
	if (g.device == nullptr && chosen) {
		Log("GPU driver '" + driver + "' failed (" + SDL_GetError() + "), using the default");
		g.device = SDL_CreateGPUDevice(shaderFormats, debug, nullptr);
	}
	if (g.device == nullptr) { return false; }
	const SDL_GPUShaderFormat formats = SDL_GetGPUShaderFormats(g.device);
	g.shaderFormat = (formats & SDL_GPU_SHADERFORMAT_SPIRV) != 0 ? SDL_GPU_SHADERFORMAT_SPIRV : SDL_GPU_SHADERFORMAT_DXIL;
	g.driver = SDL_GetGPUDeviceDriver(g.device);
	Log("GPU driver: " + g.driver);
	if (!SDL_ClaimWindowForGPUDevice(g.device, Window())) {
		GraphicsShutdown();
		return false;
	}
	g.vsync = vsync;
	SDL_SetGPUSwapchainParameters(g.device, Window(), SDL_GPU_SWAPCHAINCOMPOSITION_SDR, ChoosePresentMode(vsync));
	ChooseSceneFormats();
	ChooseWideFormat();
	if (!CreatePipelines() || !CreateEffectPipelines()) {
		GraphicsShutdown();
		return false;
	}
	for (int repeat = 0; repeat < 2; ++repeat) {
		const SDL_GPUSamplerAddressMode address = repeat != 0 ? SDL_GPU_SAMPLERADDRESSMODE_REPEAT : SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
		g.samplers[repeat * 2 + (int)gfx::Filter::Nearest] = CreateSampler(SDL_GPU_FILTER_NEAREST, address);
		g.samplers[repeat * 2 + (int)gfx::Filter::Bilinear] = CreateSampler(SDL_GPU_FILTER_LINEAR, address);
	}
	const std::uint8_t whitePixel[4] = { 255, 255, 255, 255 };
	g.white = CreateImage(1, 1, true, false, whitePixel);
	g.screen = CreateImage(ScreenWidth(), ScreenHeight(), false, true, {});
	if (std::count(std::begin(g.samplers), std::end(g.samplers), nullptr) > 0 || !g.white || !g.screen) {
		GraphicsShutdown();
		return false;
	}
	g.gpuStats = std::getenv("TMG_GPU_STATS") != nullptr;
	if (const char* capture = std::getenv("TMG_CAPTURE")) {
		g.capturePrefix = capture;
		const char* frames = std::getenv("TMG_CAPTURE_FRAMES");
		g.captureFrames = frames != nullptr ? frames : "60";
	}
	return true;
}

// ゲームの画面を、今の大きさ (ScreenWidth × ScreenHeight) で作り直す (sys::SetScreenSize)。前のものは何フレームか後に放す
bool GraphicsResizeScreen() {
	State& g = G();
	if (g.device == nullptr) { return true; }
	auto screen = CreateImage(ScreenWidth(), ScreenHeight(), false, true, {});
	if (!screen) { return false; }
	constexpr int kRetireFrames = 4;
	if (g.screen) { g.retiredScreens.emplace_back(std::move(g.screen), kRetireFrames); }
	g.screen = std::move(screen);
	return true;
}

void GraphicsShutdown() {
	State& g = G();
	if (g.device == nullptr) { return; }
	ComputeShutdown();
	SDL_WaitForGPUIdle(g.device);
	for (SDL_GPUFence* fence : g.inFlight) { SDL_ReleaseGPUFence(g.device, fence); }
	g.inFlight.clear();
	g.vertices.clear();
	g.commands.clear();
	g.uploads.clear();
	g.filters.clear();
	g.meshVertices.clear();
	g.meshIndices.clear();
	g.meshes.clear();
	g.targetStack.clear();
	g.layers.clear();
	g.canvases.clear();
	g.layerPool.clear();
	g.target.reset();
	g.screen.reset();
	g.retiredScreens.clear();
	g.white.reset();
	g.meshShader.reset();
	for (auto*& pipeline : g.pipelines) {
		if (pipeline != nullptr) { SDL_ReleaseGPUGraphicsPipeline(g.device, pipeline); }
		pipeline = nullptr;
	}
	for (const auto& [key, pipeline] : g.otherSpritePipelines) {
		if (pipeline != nullptr) { SDL_ReleaseGPUGraphicsPipeline(g.device, pipeline); }
	}
	g.otherSpritePipelines.clear();
	for (SDL_GPUShader** shader : { &g.spriteVertexShader, &g.spriteFragmentShader }) {
		if (*shader != nullptr) { SDL_ReleaseGPUShader(g.device, *shader); }
		*shader = nullptr;
	}
	for (auto*& pipeline : g.effectPipelines) {
		if (pipeline != nullptr) { SDL_ReleaseGPUGraphicsPipeline(g.device, pipeline); }
		pipeline = nullptr;
	}
	if (g.effectVertexShader != nullptr) { SDL_ReleaseGPUShader(g.device, g.effectVertexShader); }
	g.effectVertexShader = nullptr;
	for (auto*& sampler : g.samplers) {
		if (sampler != nullptr) { SDL_ReleaseGPUSampler(g.device, sampler); }
		sampler = nullptr;
	}
	for (SDL_GPUBuffer** buffer : { &g.vertexBuffer, &g.meshVertexBuffer, &g.indexBuffer }) {
		if (*buffer != nullptr) { SDL_ReleaseGPUBuffer(g.device, *buffer); }
		*buffer = nullptr;
	}
	if (g.uploadBuffer != nullptr) { SDL_ReleaseGPUTransferBuffer(g.device, g.uploadBuffer); }
	g.uploadBuffer = nullptr;
	g.vertexBufferSize = g.meshVertexBufferSize = g.indexBufferSize = g.uploadBufferSize = 0;
	if (Window() != nullptr) { SDL_ReleaseWindowFromGPUDevice(g.device, Window()); }
	SDL_DestroyGPUDevice(g.device);
	g.device = nullptr;
	// (この後に残っている GpuImage は、device が無いので解放しない。SDL_DestroyGPUDevice で解放済み)
}

void GraphicsSetVSync(bool vsync) {
	State& g = G();
	g.vsync = vsync;
	if (g.device != nullptr) {
		SDL_SetGPUSwapchainParameters(g.device, Window(), SDL_GPU_SWAPCHAINCOMPOSITION_SDR, ChoosePresentMode(vsync));
	}
}

} // namespace tmg::sdl

// ============================================================================
// Texture / RenderTarget
// ============================================================================

namespace tmg {

using namespace tmg::sdl;

Texture Texture::Load(const std::string& fileName) {
	std::vector<unsigned char> bytes;
	const std::string path = ResolvePath(fileName);
	if (!ReadWholeFile(path, bytes) || bytes.empty()) {
		Log("image not found: " + fileName);
		return Texture();
	}
	int w = 0, h = 0, components = 0;
	const std::unique_ptr<unsigned char, void (*)(void*)> pixels(stbi_load_from_memory(bytes.data(), (int)bytes.size(), &w, &h, &components, 4), &stbi_image_free);
	if (pixels == nullptr) {
		Log("image decode failed: " + path + " (" + stbi_failure_reason() + ")");
		return Texture();
	}
	const std::span<std::uint8_t> rgba(pixels.get(), (size_t)w * h * 4);
	// 透明度の無い画像は、黒 (0, 0, 0) を透明にする (DxLib の既定の透過色と同じ)
	if (components == 3 || components == 1) {
		for (size_t i = 0; i < rgba.size(); i += 4) {
			if (rgba[i] == 0 && rgba[i + 1] == 0 && rgba[i + 2] == 0) { rgba[i + 3] = 0; }
		}
	}
	Texture texture;
	texture.image_ = CreateImage(w, h, true, false, rgba);
	if (!texture.image_) { return Texture(); }
	texture.w_ = w;
	texture.h_ = h;
	return texture;
}

Texture Texture::FromPixels(int width, int height, std::span<const std::uint8_t> rgba, bool alpha) {
	Texture texture;
	if (width <= 0 || height <= 0 || rgba.size() < (size_t)width * height * 4) { return texture; }
	texture.image_ = CreateImage(width, height, alpha, false, rgba);
	if (!texture.image_) { return Texture(); }
	texture.w_ = width;
	texture.h_ = height;
	return texture;
}

bool Texture::ImageSize(const std::string& fileName, int& width, int& height) {
	std::vector<unsigned char> bytes;
	if (!ReadWholeFile(ResolvePath(fileName), bytes) || bytes.empty()) { return false; }
	int components = 0;
	return stbi_info_from_memory(bytes.data(), (int)bytes.size(), &width, &height, &components) != 0;
}

bool Texture::GpuView(std::shared_ptr<sdl::GpuImage>& image, float& u0, float& v0, float& u1, float& v1) const {
	if (!image_ || image_->width <= 0 || image_->height <= 0) { return false; }
	image = image_;
	u0 = (float)x_ / (float)image_->width;
	v0 = (float)y_ / (float)image_->height;
	u1 = (float)(x_ + w_) / (float)image_->width;
	v1 = (float)(y_ + h_) / (float)image_->height;
	return true;
}

Texture Texture::Screen() {
	Texture texture;
	texture.image_ = ::tmg::sdl::G().screen;
	if (!texture.image_) { return texture; }
	texture.w_ = texture.image_->width;
	texture.h_ = texture.image_->height;
	return texture;
}

Texture Texture::Sub(int x, int y, int width, int height) const {
	Texture sub;
	if (!image_ || width <= 0 || height <= 0) { return sub; }
	sub.image_ = image_;
	sub.x_ = x_ + x;
	sub.y_ = y_ + y;
	sub.w_ = width;
	sub.h_ = height;
	return sub;
}

namespace {

// 画像の範囲を 4 隅 (左上・右上・右下・左下) に描く
void DrawQuad(const std::shared_ptr<GpuImage>& image, const float px[4], const float py[4], float srcX, float srcY, float srcW, float srcH) {
	if (!image) { return; }
	const float u0 = srcX / image->width, v0 = srcY / image->height;
	const float u1 = (srcX + srcW) / image->width, v1 = (srcY + srcH) / image->height;
	const Vertex quad[6] = {
		{ px[0], py[0], u0, v0, 1, 1, 1, 1 }, { px[1], py[1], u1, v0, 1, 1, 1, 1 }, { px[2], py[2], u1, v1, 1, 1, 1, 1 },
		{ px[0], py[0], u0, v0, 1, 1, 1, 1 }, { px[2], py[2], u1, v1, 1, 1, 1, 1 }, { px[3], py[3], u0, v1, 1, 1, 1, 1 },
	};
	DrawTriangles(image, quad);
}

} // namespace

void Texture::Draw(float x, float y) const { DrawExtend(x, y, x + (float)w_, y + (float)h_); }

void Texture::DrawExtend(float x1, float y1, float x2, float y2) const {
	const float px[4] = { x1, x2, x2, x1 };
	const float py[4] = { y1, y1, y2, y2 };
	DrawQuad(image_, px, py, (float)x_, (float)y_, (float)w_, (float)h_);
}

void Texture::DrawModify(float x1, float y1, float x2, float y2, float x3, float y3, float x4, float y4) const {
	const float px[4] = { x1, x2, x3, x4 };
	const float py[4] = { y1, y2, y3, y4 };
	DrawQuad(image_, px, py, (float)x_, (float)y_, (float)w_, (float)h_);
}

void Texture::DrawRotate3(float x, float y, float centerX, float centerY, double scaleX, double scaleY, double angle) const {
	// 画像の (centerX, centerY) を (x, y) に置き、拡大してから回す (画面の座標で時計回りが正)
	const double c = std::cos(angle), s = std::sin(angle);
	const double lx[4] = { -centerX, w_ - centerX, w_ - centerX, -centerX };
	const double ly[4] = { -centerY, -centerY, h_ - centerY, h_ - centerY };
	float px[4], py[4];
	for (int i = 0; i < 4; ++i) {
		const double sx = lx[i] * scaleX;
		const double sy = ly[i] * scaleY;
		px[i] = (float)(x + sx * c - sy * s);
		py[i] = (float)(y + sx * s + sy * c);
	}
	DrawQuad(image_, px, py, (float)x_, (float)y_, (float)w_, (float)h_);
}

void Texture::DrawRectExtend(float x1, float y1, float x2, float y2, int srcX, int srcY, int srcW, int srcH) const {
	const float px[4] = { x1, x2, x2, x1 };
	const float py[4] = { y1, y1, y2, y2 };
	DrawQuad(image_, px, py, (float)(x_ + srcX), (float)(y_ + srcY), (float)srcW, (float)srcH);
}

RenderTarget RenderTarget::Make(int width, int height, bool alpha) {
	RenderTarget target;
	target.image_ = CreateImage(width, height, alpha, true, {});
	if (!target.image_) { return RenderTarget(); }
	target.w_ = width;
	target.h_ = height;
	return target;
}

void RenderTarget::BeginDraw() {
	State& g = G();
	if (!image_) { return; }
	g.targetStack.push_back(g.target);
	g.target = image_;
	g.clip = Clip{}; // 描画先を変えると、描く範囲は全体に戻る
}

void RenderTarget::EndDraw() {
	State& g = G();
	if (g.targetStack.empty()) { return; }
	g.target = std::move(g.targetStack.back());
	g.targetStack.pop_back();
	g.clip = Clip{};
}

void RenderTarget::Fill(int r, int g, int b, int a) {
	if (!image_) { return; }
	AppendFill(image_, r / 255.f, g / 255.f, b / 255.f, a / 255.f);
}

// ============================================================================
// gfx
// ============================================================================

namespace gfx {

int ScreenWidth() { return sdl::ScreenWidth(); }
int ScreenHeight() { return sdl::ScreenHeight(); }

void SetBlend(Blend blend, int alpha) {
	G().blend = blend;
	G().blendAlpha = alpha;
}

Blend GetBlend(int* alpha) {
	if (alpha != nullptr) { *alpha = G().blendAlpha; }
	return G().blend;
}

void SetBright(int r, int g, int b) {
	State& s = G();
	s.bright[0] = std::clamp(r, 0, 255);
	s.bright[1] = std::clamp(g, 0, 255);
	s.bright[2] = std::clamp(b, 0, 255);
}

void GetBright(int& r, int& g, int& b) {
	r = G().bright[0];
	g = G().bright[1];
	b = G().bright[2];
}

void SetAddColor(int r, int g, int b) {
	State& s = G();
	s.add[0] = std::clamp(r, -255, 255);
	s.add[1] = std::clamp(g, -255, 255);
	s.add[2] = std::clamp(b, -255, 255);
}

void SetFilter(Filter filter) { G().filter = filter; }
Filter GetFilter() { return G().filter; }
void SetAlphaTest(AlphaTest test) { G().alphaTest = test; }
AlphaTest GetAlphaTest() { return G().alphaTest; }

void SetClip(int x1, int y1, int x2, int y2) {
	Clip clip;
	clip.full = false;
	clip.x1 = std::min(x1, x2);
	clip.y1 = std::min(y1, y2);
	clip.x2 = std::max(x1, x2);
	clip.y2 = std::max(y1, y2);
	G().clip = clip;
}

void ResetClip() { G().clip = Clip{}; }

// ---- レイヤー・エフェクト ----

std::array<float, 12> ComposeColorMatrix(const std::array<float, 12>& first, const std::array<float, 12>& second) {
	std::array<float, 12> m{};
	for (size_t row = 0; row < 3; ++row) {
		for (size_t column = 0; column < 4; ++column) {
			float sum = column == 3 ? second[row * 4 + 3] : 0.f;
			for (size_t k = 0; k < 3; ++k) { sum += second[row * 4 + k] * first[k * 4 + column]; }
			m[row * 4 + column] = sum;
		}
	}
	return m;
}

const char* EffectShader::FileExtension() {
	return G().shaderFormat == SDL_GPU_SHADERFORMAT_SPIRV ? ".spv" : ".dxil";
}

namespace {

// スキンのシェーダーのファイル (path + 今の GPU のドライバの拡張子) を読む。読めない・形が違えば false (error に理由)
bool ReadShaderCode(const std::string& path, std::vector<unsigned char>& code, std::string& file, std::string& error) {
	State& g = G();
	if (g.device == nullptr) {
		error = "no GPU device";
		return false;
	}
	const bool spirv = g.shaderFormat == SDL_GPU_SHADERFORMAT_SPIRV;
	file = path + EffectShader::FileExtension();
	if (!ReadWholeFile(ResolvePath(file), code) || code.empty()) {
		error = "cannot read " + file;
		return false;
	}
	// (形だけ確かめる: SPIR-V は 0x07230203 で始まり 4 バイトずつ、DXIL は "DXBC" で始まる。ほかのものをドライバに渡さないように)
	const bool valid = spirv ? code.size() >= 20 && code.size() % 4 == 0 && code[0] == 0x03 && code[1] == 0x02 && code[2] == 0x23 && code[3] == 0x07
		: code.size() >= 32 && code[0] == 'D' && code[1] == 'X' && code[2] == 'B' && code[3] == 'C';
	if (!valid) {
		error = file + (spirv ? ": not a SPIR-V file" : ": not a DXIL file");
		return false;
	}
	return true;
}

} // namespace

EffectShader EffectShader::Load(const std::string& path, std::string& error) {
	State& g = G();
	EffectShader shader;
	std::vector<unsigned char> code;
	std::string file;
	if (!ReadShaderCode(path, code, file, error)) { return shader; }
	SDL_GPUShader* fragment = CreateShader(SDL_GPU_SHADERSTAGE_FRAGMENT, std::span<const std::uint8_t>(code.data(), code.size()), "main", 1 + (int)kEffectImages, 1);
	SDL_GPUGraphicsPipeline* pipeline = fragment != nullptr ? CreateEffectPipeline(fragment) : nullptr;
	if (fragment != nullptr) { SDL_ReleaseGPUShader(g.device, fragment); }
	if (pipeline == nullptr) {
		error = file + ": " + SDL_GetError();
		return shader;
	}
	shader.pipeline_ = std::make_shared<GpuPipeline>();
	shader.pipeline_->pipeline = pipeline;
	return shader;
}

VertexShader VertexShader::Load(const std::string& path, std::string& error) {
	State& g = G();
	VertexShader result;
	std::vector<unsigned char> code;
	std::string file;
	if (!ReadShaderCode(path, code, file, error)) { return result; }
	auto shader = std::make_shared<GpuVertexShader>();
	shader->shader = CreateShader(SDL_GPU_SHADERSTAGE_VERTEX, std::span<const std::uint8_t>(code.data(), code.size()), "main", 0, 1);
	if (shader->shader == nullptr) {
		error = file + ": " + SDL_GetError();
		return result;
	}
	// (よく使う描き方を作ってみて確かめる: 入力・出力がメッシュの形と合わなければ作れない)
	const int key = g.depthFormat != SDL_GPU_TEXTUREFORMAT_INVALID ? kKeyTarget3D | kKeyDepthTest | kKeyDepthWrite : 0;
	if (MeshPipeline(*shader, key) == nullptr) {
		error = file + ": " + SDL_GetError();
		return result;
	}
	result.shader_ = std::move(shader);
	return result;
}

void BeginLayer() {
	// (3D の場面の中では、レイヤーも同じカメラの 3D の場面にする)
	const Scene* scene = CurrentScene();
	OpenLayer(scene != nullptr ? std::optional<Scene>(*scene) : std::nullopt);
}

void BeginSmoothLayer() { OpenLayer(std::nullopt, true); }

void Begin3D(const Camera& camera, const Light& light) {
	const std::shared_ptr<GpuImage>& current = CurrentTarget();
	const float width = current ? (float)std::max(current->width, 1) : 1.f, height = current ? (float)std::max(current->height, 1) : 1.f;
	OpenLayer(MakeScene(camera, light, width, height));
}

void DrawInScene(const std::function<void()>& draw) {
	State& g = G();
	if (CurrentScene() != nullptr) {
		draw();
		return;
	}
	const Blend blend = g.blend;
	const int alpha = blend == Blend::Normal || blend == Blend::Copy ? 255 : g.blendAlpha;
	Camera camera;
	camera.ortho = true;
	Begin3D(camera, Light{});
	g.blend = Blend::Normal;
	if (CurrentScene() != nullptr) { draw(); }
	g.blend = blend;
	EndLayer({}, blend, alpha);
}

void DrawMesh(const Mesh& mesh) {
	State& g = G();
	if (g.device == nullptr || mesh.vertices.empty() || !g.meshShader) { return; }
	const Scene* scene = CurrentScene();
	if (scene == nullptr) {
		// (3D の場面の外: 縁をアンチエイリアスするため、場面に描いて重ねる)
		DrawInScene([&] { DrawMesh(mesh); });
		return;
	}
	const LayerRecord& layer = g.layers.back();
	const float width = (float)layer.image->width, height = (float)layer.image->height;
	std::shared_ptr<GpuImage> texture;
	float u0 = 0, v0 = 0, u1 = 1, v1 = 1;
	if (mesh.texture.GpuView(texture, u0, v0, u1, v1)) { texture = SourceImage(texture); }
	else { texture = g.white; }
	if (!texture) { return; }

	MeshRecord record;
	const std::uint32_t count = (std::uint32_t)mesh.vertices.size();
	record.vertexOffset = (std::int32_t)g.meshVertices.size();
	record.firstIndex = (std::uint32_t)g.meshIndices.size();
	// 三角形 (頂点の番号が範囲の外のものは除く)
	if (mesh.indices.empty()) {
		for (std::uint32_t i = 0; i < count / 3 * 3; ++i) { g.meshIndices.push_back(i); }
	}
	else {
		for (size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
			const std::uint32_t a = mesh.indices[i], b = mesh.indices[i + 1], c = mesh.indices[i + 2];
			if (a < count && b < count && c < count) { g.meshIndices.insert(g.meshIndices.end(), { a, b, c }); }
		}
	}
	record.indexCount = (std::uint32_t)g.meshIndices.size() - record.firstIndex;
	if (record.indexCount == 0) {
		g.meshIndices.resize(record.firstIndex);
		return;
	}
	// 頂点 (uv は、画像の中のこの画像の範囲にする)
	g.meshVertices.reserve(g.meshVertices.size() + count);
	for (const MeshVertex& v : mesh.vertices) {
		MeshVertex out = v;
		out.u = u0 + v.u * (u1 - u0);
		out.v = v0 + v.v * (v1 - v0);
		g.meshVertices.push_back(out);
	}

	MeshUniforms& u = record.uniforms;
	const Matrix4 modelViewProjection = scene->projection * scene->view * mesh.model;
	u.model = mesh.model.m;
	u.view = scene->view.m;
	u.projection = scene->projection.m;
	u.modelViewProjection = modelViewProjection.m;
	u.normalMatrix = mesh.model.Inverse().Transposed().m;
	const bool usesAlpha = g.blend != Blend::Normal && g.blend != Blend::Copy;
	u.tint = { g.bright[0] / 255.f, g.bright[1] / 255.f, g.bright[2] / 255.f, usesAlpha ? std::clamp(g.blendAlpha, 0, 255) / 255.f : 1.f };
	u.add = { g.add[0] / 255.f, g.add[1] / 255.f, g.add[2] / 255.f, 0 };
	u.lightDirection = scene->lightDirection;
	if (!mesh.lit) { u.lightDirection[3] = 0; }
	u.lightColor = scene->lightColor;
	u.targetSize = { width, height, std::isfinite(mesh.time) ? mesh.time : 0.f, scene->ortho ? 1.f : 0.f };
	u.clipAdjust = { 1, 1, 0, 0 };
	u.params = mesh.params;

	// 描く範囲 (頂点を画面に写したもの。頂点シェーダーが動かすもの・カメラの後ろに回る頂点があるものは、描画先の全体)
	bool whole = mesh.shader.IsValid();
	record.x1 = record.y1 = std::numeric_limits<float>::infinity();
	record.x2 = record.y2 = -std::numeric_limits<float>::infinity();
	for (std::uint32_t i = 0; i < count && !whole; ++i) {
		const MeshVertex& v = mesh.vertices[i];
		const std::array<float, 4> p = modelViewProjection.Apply(v.x, v.y, v.z);
		if (!(p[3] > 1e-6f) || !std::isfinite(p[0]) || !std::isfinite(p[1])) {
			whole = true;
			break;
		}
		const float x = (p[0] / p[3] + 1) * 0.5f * width, y = (1 - p[1] / p[3]) * 0.5f * height;
		record.x1 = std::min(record.x1, x);
		record.y1 = std::min(record.y1, y);
		record.x2 = std::max(record.x2, x);
		record.y2 = std::max(record.y2, y);
	}
	if (whole) {
		record.x1 = record.y1 = 0;
		record.x2 = width;
		record.y2 = height;
	}

	record.shader = mesh.shader.IsValid() ? mesh.shader.Shader() : g.meshShader;
	record.key = (int)g.blend | ((int)mesh.cull << kKeyCullShift) | (mesh.depthTest ? kKeyDepthTest : 0) | (mesh.depthWrite ? kKeyDepthWrite : 0);
	Command command;
	command.type = Command::Type::Mesh;
	command.target = layer.image;
	command.texture = texture;
	command.blend = (int)g.blend;
	command.sampler = (int)g.filter + (mesh.repeat ? 2 : 0);
	command.clip = g.clip;
	command.fragment = MakeFragment(*texture, g.blend, g.alphaTest == AlphaTest::Always);
	command.mesh = (std::uint32_t)g.meshes.size();
	g.meshes.push_back(std::move(record));
	g.commands.push_back(std::move(command));
}

void EndLayer(std::span<const Effect> effects, Blend blend, int alpha) {
	State& g = G();
	if (g.layers.empty()) { return; }
	const LayerRecord layer = std::move(g.layers.back());
	g.layers.pop_back();
	// 描画先を BeginLayer の前に戻す (中で閉じていないキャンバス・BeginDraw も閉じる)
	while (!g.canvases.empty() && g.canvases.back().targetDepth > layer.targetDepth) { CloseCanvas(); }
	RestoreTarget(layer.targetDepth);
	const auto first = g.commands.begin() + (std::ptrdiff_t)layer.firstCommand;
	auto discard = [&] { g.commands.erase(std::remove_if(first, g.commands.end(), [&](const Command& c) { return c.target == layer.image; }), g.commands.end()); };

	// 描いたものの範囲 (今の描画先の座標。描く範囲 (clip) の外は除く)
	constexpr float kNone = std::numeric_limits<float>::infinity();
	float x1 = kNone, y1 = kNone, x2 = -kNone, y2 = -kNone;
	for (auto c = first; c != g.commands.end(); ++c) {
		if (c->target != layer.image || (c->type == Command::Type::Draw ? c->count == 0 : c->type != Command::Type::Mesh)) { continue; }
		if (c->blend == (int)Blend::Mask || c->blend == (int)Blend::Erase) { continue; } // (薄めるだけなので、範囲は広がらない)
		float cx1 = kNone, cy1 = kNone, cx2 = -kNone, cy2 = -kNone;
		if (c->type == Command::Type::Mesh) {
			const MeshRecord& mesh = g.meshes[c->mesh];
			cx1 = mesh.x1;
			cy1 = mesh.y1;
			cx2 = mesh.x2;
			cy2 = mesh.y2;
		}
		for (std::uint32_t i = c->first; c->type == Command::Type::Draw && i < c->first + c->count; ++i) {
			const GpuVertex& v = g.vertices[i];
			cx1 = std::min(cx1, v.x);
			cy1 = std::min(cy1, v.y);
			cx2 = std::max(cx2, v.x);
			cy2 = std::max(cy2, v.y);
		}
		if (!c->clip.full) {
			cx1 = std::max(cx1, (float)c->clip.x1);
			cy1 = std::max(cy1, (float)c->clip.y1);
			cx2 = std::min(cx2, (float)c->clip.x2);
			cy2 = std::min(cy2, (float)c->clip.y2);
		}
		if (cx1 < cx2 && cy1 < cy2) {
			x1 = std::min(x1, cx1);
			y1 = std::min(y1, cy1);
			x2 = std::max(x2, cx2);
			y2 = std::max(y2, cy2);
		}
	}
	// 画像の範囲: 描いたものと、エフェクトが広がる分 (下の描画先の外は、エフェクトが届く分まで)
	const float padding = LayerPadding(effects);
	const int reach = (int)std::ceil(padding);
	int left = std::max((int)std::floor(x1 - padding), -reach), top = std::max((int)std::floor(y1 - padding), -reach);
	int right = std::min((int)std::ceil(x2 + padding), layer.image->width + reach), bottom = std::min((int)std::ceil(y2 + padding), layer.image->height + reach);
	if (layer.smooth && right > left && bottom > top) {
		// (マルチサンプルの画像は大きいので、描いたものの範囲に合わせて作り直さない)
		left = top = -reach;
		right = layer.image->width + reach;
		bottom = layer.image->height + reach;
	}
	if (!(x1 < x2 && y1 < y2) || right <= left || bottom <= top) {
		discard(); // (何も描いていない)
		if (blend == Blend::Mask) { AppendMaskOutside(CurrentTarget(), 0, 0, 0, 0, g.clip); }
		return;
	}
	// (使い回しやすいように、大きさは切り上げる。シェーダーにほかの画像を渡すときは、同じ uv で描いたものと重なるように、範囲ちょうどにする)
	const bool exact = std::any_of(effects.begin(), effects.end(), [](const Effect& effect) {
		return std::any_of(effect.images.begin(), effect.images.end(), [](const Texture& texture) { return texture.IsValid(); });
	});
	auto align = [&](int size) { return std::min(exact ? size : (size + kLayerAlign - 1) / kLayerAlign * kLayerAlign, kMaxLayerSize); };
	std::shared_ptr<GpuImage> image = TakeLayerImage(align(right - left), align(bottom - top), layer.firstCommand, layer.scene.has_value() || layer.smooth);
	if (!image && layer.smooth) { image = TakeLayerImage(align(right - left), align(bottom - top), layer.firstCommand); }
	if (!image) {
		discard();
		return;
	}
	// ためた命令の描画先を画像に付け替え、座標を画像の左上からにする
	// (メッシュの頂点は GPU で動かすので、仮の描画先のクリップ空間から画像のクリップ空間への倍率と足す値にする)
	const float baseWidth = (float)layer.image->width, baseHeight = (float)layer.image->height;
	const float imageWidth = (float)image->width, imageHeight = (float)image->height;
	for (auto c = first; c != g.commands.end(); ++c) {
		if (c->target != layer.image) { continue; }
		c->target = image;
		if (c->type == Command::Type::Mesh) {
			g.meshes[c->mesh].uniforms.clipAdjust = { baseWidth / imageWidth, baseHeight / imageHeight,
				baseWidth / imageWidth - 1 - 2 * (float)left / imageWidth, 1 - baseHeight / imageHeight + 2 * (float)top / imageHeight };
		}
		if (c->type != Command::Type::Draw && c->type != Command::Type::Mesh) { continue; }
		for (std::uint32_t i = c->first; c->type == Command::Type::Draw && i < c->first + c->count; ++i) {
			g.vertices[i].x -= (float)left;
			g.vertices[i].y -= (float)top;
		}
		if (!c->clip.full) {
			c->clip.x1 -= left;
			c->clip.y1 -= top;
			c->clip.x2 -= left;
			c->clip.y2 -= top;
		}
	}
	std::vector<std::shared_ptr<GpuImage>> temporaries;
	const std::shared_ptr<GpuImage> result = ApplyEffects(image, effects, (float)left, (float)top, temporaries);
	// 元の描画先に重ねる (濃さは、どのブレンドでも頂点の透明度にする)
	const float strength = blend == Blend::Copy ? 1.f : std::clamp(alpha, 0, 255) / 255.f;
	if (strength > 0 || blend == Blend::Mask) { AppendImage(CurrentTarget(), result, (float)left, (float)top, blend == Blend::Alpha ? Blend::Normal : blend, strength, g.clip); }
	if (blend == Blend::Mask) { AppendMaskOutside(CurrentTarget(), (float)left, (float)top, (float)(left + result->width), (float)(top + result->height), g.clip); }
	ReturnLayerImage(image);
	for (const auto& temporary : temporaries) { ReturnLayerImage(temporary); }
}

int LayerDepth() { return (int)G().layers.size(); }

// ---- キャンバス ----

Canvas Canvas::Make(int width, int height) {
	Canvas canvas;
	canvas.image_ = NewImage(width, height, true, true, true);
	if (!canvas.image_) {
		// (GPU の画像の無い描画先: 描く命令は GPU に送らない)
		canvas.image_ = std::make_shared<GpuImage>();
		canvas.image_->width = width;
		canvas.image_->height = height;
		canvas.image_->renderTarget = true;
	}
	canvas.image_->premultiplied = true;
	canvas.w_ = width;
	canvas.h_ = height;
	canvas.Clear();
	return canvas;
}

void Canvas::BeginDraw(float keep) {
	State& g = G();
	if (!image_) { return; }
	g.canvases.push_back(CanvasRecord{ image_, nullptr, g.commands.size(), g.targetStack.size(), g.clip });
	Command copy; // (描く途中でこの絵が読まれたら、写す命令にする: SourceImage)
	copy.type = Command::Type::Skip;
	copy.target = image_;
	g.commands.push_back(std::move(copy));
	g.targetStack.push_back(g.target);
	g.target = image_;
	g.clip = Clip{};
	if (!(keep > 0)) { Clear(); }
	else if (keep < 1) {
		const Box whole{ 0, 0, (float)image_->width, (float)image_->height };
		AppendScale(image_, std::span(&whole, 1), keep, g.clip);
	}
}

void Canvas::EndDraw() {
	State& g = G();
	if (g.canvases.empty() || g.canvases.back().image != image_) { return; }
	while (!g.layers.empty() && g.layers.back().targetDepth > g.canvases.back().targetDepth) { EndLayer({}, Blend::Normal, 255); }
	CloseCanvas();
}

void Canvas::Clear() {
	if (image_) { AppendFill(image_, 0, 0, 0, 0); }
}

void Canvas::CopyScreen() {
	const std::shared_ptr<GpuImage>& screen = BaseTarget();
	if (image_ && screen && screen != image_) { G().commands.push_back(MakeCopyCommand(image_, screen)); }
}

struct StateScope::Saved {
	Blend blend;
	int blendAlpha;
	int bright[3];
	int add[3];
	Filter filter;
	AlphaTest alphaTest;
	Clip clip;
};

StateScope::StateScope() : saved_(std::make_unique<Saved>()) {
	const State& g = G();
	saved_->blend = g.blend;
	saved_->blendAlpha = g.blendAlpha;
	std::copy(std::begin(g.bright), std::end(g.bright), saved_->bright);
	std::copy(std::begin(g.add), std::end(g.add), saved_->add);
	saved_->filter = g.filter;
	saved_->alphaTest = g.alphaTest;
	saved_->clip = g.clip;
}

StateScope::~StateScope() {
	State& g = G();
	g.blend = saved_->blend;
	g.blendAlpha = saved_->blendAlpha;
	std::copy(std::begin(saved_->bright), std::end(saved_->bright), g.bright);
	std::copy(std::begin(saved_->add), std::end(saved_->add), g.add);
	g.filter = saved_->filter;
	g.alphaTest = saved_->alphaTest;
	g.clip = saved_->clip;
}

void Clear() {
	const auto& target = CurrentTarget();
	if (target) { AppendFill(target, 0, 0, 0, 0); }
}

void DrawBox(int x1, int y1, int x2, int y2, Color color, bool fill) {
	if (x1 > x2) { std::swap(x1, x2); }
	if (y1 > y2) { std::swap(y1, y2); }
	const float l = (float)x1, t = (float)y1, r = (float)x2, b = (float)y2;
	if (fill) {
		PushSolidQuad(l, t, r, t, r, b, l, b, color);
		return;
	}
	PushSolidQuad(l, t, r, t, r, t + 1, l, t + 1, color);
	PushSolidQuad(l, b - 1, r, b - 1, r, b, l, b, color);
	PushSolidQuad(l, t + 1, l + 1, t + 1, l + 1, b - 1, l, b - 1, color);
	PushSolidQuad(r - 1, t + 1, r, t + 1, r, b - 1, r - 1, b - 1, color);
}

// 線 (アンチエイリアス): 線の縁の 1px (内側 0.5px・外側 0.5px) を、内側の不透明から外側の透明へ透明度を変えて描く。
// 細い線 (太さ 1 未満) は太さ 1 の線を太さの分だけ薄くして描く
void DrawLine(float x1, float y1, float x2, float y2, Color color, float thickness) {
	const float dx = x2 - x1, dy = y2 - y1;
	const float length = std::sqrt(dx * dx + dy * dy);
	if (length <= 0 || !(thickness > 0)) { return; }
	const float coverage = std::min(thickness, 1.0f);
	const float half = std::max(thickness, 1.0f) * 0.5f;
	const float ux = dx / length, uy = dy / length; // 線の向き
	const float nx = -uy, ny = ux;                  // 線に垂直な向き
	const float inner = half - 0.5f, outer = half + 0.5f;
	const float r = ((color >> 16) & 0xFF) / 255.f, gr = ((color >> 8) & 0xFF) / 255.f, b = (color & 0xFF) / 255.f;
	// 4 隅 (始点側の +n, 終点側の +n, 終点側の -n, 始点側の -n)。内側は端も 0.5px 縮め、外側は 0.5px 伸ばす
	auto corners = [&](float side, float along, float alpha, Vertex* out) {
		const float sx = x1 - ux * along, sy = y1 - uy * along;
		const float ex = x2 + ux * along, ey = y2 + uy * along;
		out[0] = Vertex{ sx + nx * side, sy + ny * side, 0.5f, 0.5f, r, gr, b, alpha };
		out[1] = Vertex{ ex + nx * side, ey + ny * side, 0.5f, 0.5f, r, gr, b, alpha };
		out[2] = Vertex{ ex - nx * side, ey - ny * side, 0.5f, 0.5f, r, gr, b, alpha };
		out[3] = Vertex{ sx - nx * side, sy - ny * side, 0.5f, 0.5f, r, gr, b, alpha };
	};
	Vertex in[4], out[4];
	corners(inner, -0.5f, coverage, in);
	corners(outer, 0.5f, 0.f, out);
	Vertex v[30];
	size_t n = 0;
	auto quad = [&](const Vertex& a, const Vertex& c, const Vertex& d, const Vertex& e) {
		v[n++] = a; v[n++] = c; v[n++] = d;
		v[n++] = a; v[n++] = d; v[n++] = e;
	};
	quad(in[0], in[1], in[2], in[3]); // 内側 (不透明)
	for (int i = 0; i < 4; ++i) {      // 縁 (内側から外側へ透明になる)
		const int j = (i + 1) % 4;
		quad(in[i], out[i], out[j], in[j]);
	}
	DrawTriangles(G().white, std::span(v).first(n));
}

void DrawCircle(float x, float y, float radius, Color color, bool fill, float thickness) {
	if (radius <= 0 || (!fill && !(thickness > 0))) { return; }
	const int segments = std::clamp((int)(radius * 1.5f), 24, 512);
	const double step = 2 * std::numbers::pi / segments;
	const float r = ((color >> 16) & 0xFF) / 255.f, gr = ((color >> 8) & 0xFF) / 255.f, b = (color & 0xFF) / 255.f;
	// 真ん中からの距離ごとの濃さ (距離, 濃さ) の並び。縁は 1px かけて透明にする (DrawLine と同じく、ジャギーを出さない)
	float profile[4][2];
	int points = 0;
	auto add = [&](float distance, float alpha) {
		profile[points][0] = std::max(0.f, distance);
		profile[points][1] = alpha;
		++points;
	};
	if (fill) {
		if (radius > 0.5f) { add(0, 1); add(radius - 0.5f, 1); add(radius + 0.5f, 0); }
		else { add(0, radius * 2); add(radius + 0.5f, 0); } // (とても小さい円は、薄く)
	}
	else {
		const float half = std::max(thickness, 1.0f) * 0.5f;
		const float coverage = std::min(thickness, 1.0f); // (1px より細い輪は、薄く)
		const float outer = radius + half, inner = radius - half;
		if (inner <= 0.5f) { add(0, coverage); add(outer - 0.5f, coverage); add(outer + 0.5f, 0); } // (真ん中まで埋まる輪)
		else { add(inner - 0.5f, 0); add(inner + 0.5f, coverage); add(outer - 0.5f, coverage); add(outer + 0.5f, 0); }
	}
	std::vector<Vertex> vertices;
	vertices.reserve((size_t)segments * (size_t)(points - 1) * 6);
	for (int i = 0; i < segments; ++i) {
		const double a0 = step * i, a1 = step * (i + 1);
		const float c0 = (float)std::cos(a0), s0 = (float)std::sin(a0), c1 = (float)std::cos(a1), s1 = (float)std::sin(a1);
		for (int k = 0; k + 1 < points; ++k) {
			const float d0 = profile[k][0], al0 = profile[k][1], d1 = profile[k + 1][0], al1 = profile[k + 1][1];
			if (d1 <= d0) { continue; }
			const Vertex p0{ x + c0 * d0, y + s0 * d0, 0.5f, 0.5f, r, gr, b, al0 }, p1{ x + c1 * d0, y + s1 * d0, 0.5f, 0.5f, r, gr, b, al0 };
			const Vertex q0{ x + c0 * d1, y + s0 * d1, 0.5f, 0.5f, r, gr, b, al1 }, q1{ x + c1 * d1, y + s1 * d1, 0.5f, 0.5f, r, gr, b, al1 };
			if (d0 > 0) { vertices.insert(vertices.end(), { p0, q0, q1, p0, q1, p1 }); }
			else { vertices.insert(vertices.end(), { p0, q0, q1 }); } // (真ん中からの扇)
		}
	}
	DrawTriangles(G().white, vertices);
}

// 画面に出す画像の大きさが窓と合わなければ作り直す (swapW・swapH: このフレームで取った画像の大きさ。GPU に送った後に呼ぶ)。
// 最小化のまま起動すると、画像が極小 (8x8) で作られ、窓を元に戻しても (SDL から見た窓の大きさは変わっていないので) 作り直されず、画面が真っ黒になるため
// (同じ合わなさには 1 回だけ。作り直しは GPU を待つので、合わないままの環境で毎フレーム繰り返さないように)
void FixSwapchainSize(int swapW, int swapH) {
	auto& g = ::tmg::sdl::G();
	SDL_Window* window = ::tmg::sdl::Window();
	int pixelW = 0, pixelH = 0;
	if ((SDL_GetWindowFlags(window) & SDL_WINDOW_MINIMIZED) != 0 || !SDL_GetWindowSizeInPixels(window, &pixelW, &pixelH)) { return; }
	const std::array<int, 4> sizes{ swapW, swapH, pixelW, pixelH };
	if ((swapW == pixelW && swapH == pixelH) || g.swapMismatch == sizes) { return; }
	g.swapMismatch = sizes;
	SDL_ReleaseWindowFromGPUDevice(g.device, window);
	if (!SDL_ClaimWindowForGPUDevice(g.device, window)) { Log(std::string("swapchain: ") + SDL_GetError()); }
	::tmg::sdl::GraphicsSetVSync(g.vsync);
}

void Present() {
	State& g = G();
	if (g.device == nullptr) { return; }
	// (閉じていないレイヤーは、エフェクトをかけずに重ねる)
	while (!g.layers.empty()) { EndLayer({}, Blend::Normal, 255); }
	CaptureIfRequested();
	if (g.gpuStats) {
		g.statsCommands += g.commands.size();
		g.statsVertices += g.vertices.size();
		g.statsUploads += g.uploads.size();
		for (const Upload& upload : g.uploads) { g.statsUploadBytes += upload.rgba.size(); }
		if (++g.statsFrame % 60 == 0) {
			Log("gpu stats frame " + std::to_string(g.statsFrame) + ": commands " + std::to_string(g.statsCommands / 60) + " vertices " + std::to_string(g.statsVertices / 60) +
				" uploads " + std::to_string(g.statsUploads) + " (" + std::to_string(g.statsUploadBytes / 1024) + " KB) per 60 frames");
			g.statsCommands = g.statsVertices = g.statsUploads = g.statsUploadBytes = 0;
		}
	}
	SDL_GPUCommandBuffer* commandBuffer = SDL_AcquireGPUCommandBuffer(g.device);
	if (commandBuffer == nullptr) {
		// 続けて失敗している間は、最初の 1 回だけ知らせる
		if (!g.commandBufferFailing) { Log(std::string("command buffer: ") + SDL_GetError()); }
		g.commandBufferFailing = true;
		DiscardFrame();
		CountFrame();
		return;
	}
	g.commandBufferFailing = false;
	g.lastCommands = g.commands.size();
	g.lastVertices = g.vertices.size();
	Record(commandBuffer);

	SDL_GPUTexture* swapchain = nullptr;
	Uint32 swapW = 0, swapH = 0;
	// VSync を待たないときは、画面の裏の画像が空くのを待たない (空いていなければ、このフレームは画面に出さずに次へ進む)。
	// Direct3D 12 の MAILBOX は待つ方の取り方だと画面の更新に合わせて待たされ、FPS が更新の回数に張り付くため
	// (IMMEDIATE にするとウィンドウ表示でもティアリングが出るので使わない)
	// さらに、画面に出すのは画面の更新 1 回分の間に 1 回まで (それより多く出しても MAILBOX で捨てられるうえ、
	// 画面の裏の画像を使う GPU の作業が画面の更新を待つので、描くのが更新の 2 倍ほどの速さに抑えられてしまう)。
	// ただし FastInput (sys::CallerPaces) は呼ぶ側が更新ごとに 1 回描くので間引かない (間引くと、描く時刻のわずかなずれで 1 回おきに出せなくなる)。
	// (Vulkan の FastInput は表示の方式が VSYNC (ChoosePresentModeFor) だが、取り方はここで待たない方)
	bool acquired = false;
	const Uint64 acquireStart = SDL_GetTicksNS();
	if (g.vsync) { acquired = SDL_WaitAndAcquireGPUSwapchainTexture(commandBuffer, Window(), &swapchain, &swapW, &swapH); }
	else {
		const Uint64 now = SDL_GetTicksNS();
		const int refresh = ::tmg::sys::RefreshRate();
		const Uint64 period = refresh > 0 ? 1000000000ull / (Uint64)refresh : 0;
		if (::tmg::sys::CallerPaces() || now - g.lastShownNs >= period) {
			acquired = SDL_AcquireGPUSwapchainTexture(commandBuffer, Window(), &swapchain, &swapW, &swapH);
			if (acquired && swapchain != nullptr) { g.lastShownNs = now; }
		}
	}
	g.lastPresent.shown = acquired && swapchain != nullptr;
	g.lastPresent.acquireNs = (std::int64_t)(SDL_GetTicksNS() - acquireStart);
	if (acquired && swapchain != nullptr) {
		const Viewport vp = PresentViewport((int)swapW, (int)swapH);
		SDL_GPUBlitInfo blit{};
		blit.source.texture = g.screen->texture;
		blit.source.w = (Uint32)g.screen->width;
		blit.source.h = (Uint32)g.screen->height;
		blit.destination.texture = swapchain;
		blit.destination.x = (Uint32)vp.x;
		blit.destination.y = (Uint32)vp.y;
		blit.destination.w = (Uint32)vp.w;
		blit.destination.h = (Uint32)vp.h;
		blit.load_op = SDL_GPU_LOADOP_CLEAR; // 余りは黒
		blit.clear_color = SDL_FColor{ 0, 0, 0, 1 };
		const bool exact = vp.w == g.screen->width && vp.h == g.screen->height;
		blit.filter = exact ? SDL_GPU_FILTER_NEAREST : SDL_GPU_FILTER_LINEAR;
		SDL_BlitGPUTexture(commandBuffer, &blit);
	}
	if (g.vsync) {
		SDL_SubmitGPUCommandBuffer(commandBuffer); // (画面の画像を待って取るので、GPU に積むフレームは増えすぎない)
	}
	else {
		// 画面の画像を待たないときは、GPU が描き終えていないフレームを kMaxFramesInFlight まで (古いものの終わりを待つ)。
		// 待たないと GPU に積むフレームが際限なく増え、その分の資源 (記述子ヒープなど) が尽きて落ちる (速く描ける譜面で 20 秒ほど)
		if (SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(commandBuffer)) { g.inFlight.push_back(fence); }
		const Uint64 waitStart = SDL_GetTicksNS();
		while (g.inFlight.size() > kMaxFramesInFlight) {
			SDL_WaitForGPUFences(g.device, true, &g.inFlight.front(), 1);
			SDL_ReleaseGPUFence(g.device, g.inFlight.front());
			g.inFlight.pop_front();
		}
		g.lastPresent.waitNs = (std::int64_t)(SDL_GetTicksNS() - waitStart);
	}

	if (acquired && swapchain != nullptr) { FixSwapchainSize((int)swapW, (int)swapH); }

	// 描画先はゲームの画面に戻す
	g.target.reset();
	g.targetStack.clear();
	g.canvases.clear();
	g.clip = Clip{};
	// 作り直す前のゲームの画面を、何フレームか後に放す
	std::erase_if(g.retiredScreens, [](auto& retired) { return --retired.second <= 0; });
	// しばらく使っていないレイヤーの画像を放す
	for (PooledImage& pooled : g.layerPool) {
		pooled.idleFrames = pooled.used ? 0 : pooled.idleFrames + 1;
		pooled.used = false;
		pooled.inUse = false;
		pooled.freeFrom = 0;
	}
	std::erase_if(g.layerPool, [](const PooledImage& pooled) { return pooled.idleFrames > kPoolIdleFrames; });
	CountFrame();
}

bool Capture(int width, int height, CpuImage& out) {
	const auto& target = CurrentTarget();
	return target && ReadPixels(*target, width, height, out);
}

AsyncCapture::~AsyncCapture() { Release(); }

void AsyncCapture::Unmap() {
	if (mapped_) {
		SDL_UnmapGPUTransferBuffer(G().device, (SDL_GPUTransferBuffer*)buffer_);
		mapped_ = false;
	}
}

void AsyncCapture::Release() {
	State& g = G();
	if (g.device == nullptr) { return; }
	if (fence_ != nullptr) {
		SDL_GPUFence* fence = (SDL_GPUFence*)fence_;
		SDL_WaitForGPUFences(g.device, true, &fence, 1);
		SDL_ReleaseGPUFence(g.device, fence);
		fence_ = nullptr;
	}
	Unmap();
	if (buffer_ != nullptr) {
		SDL_ReleaseGPUTransferBuffer(g.device, (SDL_GPUTransferBuffer*)buffer_);
		buffer_ = nullptr;
		size_ = 0;
	}
}

bool AsyncCapture::Begin(int width, int height) {
	State& g = G();
	const auto& target = CurrentTarget();
	if (!target) { return false; }
	width = std::min(width, target->width);
	height = std::min(height, target->height);
	if (width <= 0 || height <= 0) { return false; }
	if (fence_ != nullptr) { Wait(); } // 前の読み取りを片付ける
	Unmap();
	const Uint32 size = (Uint32)width * (Uint32)height * 4;
	if (buffer_ == nullptr || size_ != size) {
		if (buffer_ != nullptr) { SDL_ReleaseGPUTransferBuffer(g.device, (SDL_GPUTransferBuffer*)buffer_); }
		SDL_GPUTransferBufferCreateInfo info{};
		info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
		info.size = size;
		buffer_ = SDL_CreateGPUTransferBuffer(g.device, &info);
		size_ = buffer_ != nullptr ? size : 0;
		if (buffer_ == nullptr) { return false; }
	}
	SDL_GPUCommandBuffer* commandBuffer = SDL_AcquireGPUCommandBuffer(g.device);
	if (commandBuffer == nullptr) {
		Log(std::string("command buffer: ") + SDL_GetError());
		return false;
	}
	Record(commandBuffer); // ためた描画を先に送る
	SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(commandBuffer);
	SDL_GPUTextureRegion region{};
	region.texture = target->texture;
	region.w = (Uint32)width;
	region.h = (Uint32)height;
	region.d = 1;
	SDL_GPUTextureTransferInfo destination{};
	destination.transfer_buffer = (SDL_GPUTransferBuffer*)buffer_;
	destination.pixels_per_row = (Uint32)width;
	destination.rows_per_layer = (Uint32)height;
	SDL_DownloadFromGPUTexture(copy, &region, &destination);
	SDL_EndGPUCopyPass(copy);
	fence_ = SDL_SubmitGPUCommandBufferAndAcquireFence(commandBuffer);
	width_ = width;
	height_ = height;
	return fence_ != nullptr;
}

PixelView AsyncCapture::Wait() {
	State& g = G();
	if (fence_ == nullptr) { return PixelView(); }
	SDL_GPUFence* fence = (SDL_GPUFence*)fence_;
	SDL_WaitForGPUFences(g.device, true, &fence, 1);
	SDL_ReleaseGPUFence(g.device, fence);
	fence_ = nullptr;
	const auto* pixels = static_cast<const std::uint8_t*>(SDL_MapGPUTransferBuffer(g.device, (SDL_GPUTransferBuffer*)buffer_, false));
	if (pixels == nullptr) { return PixelView(); }
	mapped_ = true;
	return PixelView(std::span(pixels, size_), width_, height_, width_ * 4);
}

const std::string& DriverName() { return ::tmg::sdl::G().driver; }

FrameCounts LastFrameCounts() {
	const auto& g = ::tmg::sdl::G();
	return FrameCounts{ g.lastCommands, g.lastVertices };
}

PresentTiming LastPresentTiming() { return ::tmg::sdl::G().lastPresent; }

bool SaveScreenshot(const std::string& path) {
	const auto& target = CurrentTarget();
	CpuImage image;
	return target && ReadPixels(*target, target->width, target->height, image) && SaveBmp(image, path);
}

} // namespace gfx
} // namespace tmg
