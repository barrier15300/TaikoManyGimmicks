// SDL3 のラッパー: 描画 (SDL_GPU)
//
// 描画の命令 (三角形の列・塗りつぶし) と頂点をためておき、Present / Capture のときに
// 1 つのコマンドバッファにまとめて GPU に送る:
//   1. コピーパス: 頂点と、画像の中身 (読み込んだ画像・文字の画像) を GPU に送る
//   2. 描画先ごとのレンダーパス: ためた順に描く (描画先が変わる・塗りつぶすところでパスを分ける)
//   3. Present: ゲームの画面をスワップチェーンに拡大して写す (縦横比を保ち、余りは黒)
// シェーダーは Sdl/shaders/Sprite.hlsl を DXC で SPIR-V (Vulkan) と DXIL (Direct3D 12) にしたもの (Sdl/shaders/SpriteShaders.h)。
#include "Sdl/Graphics.h"
#include "Sdl/GpuInternal.h"
#include "Sdl/System.h"
#include "Sdl/shaders/SpriteShaders.h"

#include "stb_image.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <numbers>
#include <span>

namespace tmg::sdl {
namespace {

constexpr SDL_GPUTextureFormat kImageFormat = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
constexpr int kBlendCount = 3; // gfx::Blend の数
constexpr size_t kMaxFramesInFlight = 3; // VSync を待たないとき、GPU に積んでおけるフレームの数 (Present)
constexpr std::uint32_t kKeptUploadBytes = 16u << 20; // 毎フレーム使い回す転送の置き場の上限。これより大きく送るときは使い捨て (UploadPending)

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
	std::int32_t textureAlpha; // 0: 画像の透明度を無視する (不透明として描く)
	std::int32_t testMode;     // 0: 透明な画素は描かない / 1: すべて描く
	std::int32_t unused0, unused1;
};

struct Clip {
	bool full = true;
	int x1 = 0, y1 = 0, x2 = 0, y2 = 0;
	bool operator==(const Clip&) const = default;
};

// ためた描画の命令
struct Command {
	enum class Type { Draw, Fill } type = Type::Draw;
	std::shared_ptr<GpuImage> target;
	// Draw
	std::shared_ptr<GpuImage> texture;
	int blend = 0;
	int sampler = 0;
	Clip clip;
	FragmentUniforms fragment{};
	std::uint32_t first = 0, count = 0;
	// Fill
	SDL_FColor fill{};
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
	SDL_GPUSampler* samplers[2]{}; // gfx::Filter の順
	std::shared_ptr<GpuImage> white;  // 図形を描くときの 1x1 の白
	std::shared_ptr<GpuImage> screen; // ゲームの画面

	// GPU の頂点バッファとコピー用のバッファ (足りなくなったら大きくする)
	SDL_GPUBuffer* vertexBuffer = nullptr;
	std::uint32_t vertexBufferSize = 0;
	SDL_GPUTransferBuffer* uploadBuffer = nullptr;
	std::uint32_t uploadBufferSize = 0;

	// ためた描画
	std::vector<GpuVertex> vertices;
	std::vector<Command> commands;
	std::vector<Upload> uploads;

	// 描画先 (target が空ならゲームの画面) と、BeginDraw の入れ子
	std::shared_ptr<GpuImage> target;
	std::vector<std::shared_ptr<GpuImage>> targetStack;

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

SDL_GPUShader* CreateShader(SDL_GPUShaderStage stage, int samplers, int uniformBuffers) {
	State& g = G();
	const bool vertex = stage == SDL_GPU_SHADERSTAGE_VERTEX;
	std::span<const std::uint8_t> code;
	if (g.shaderFormat == SDL_GPU_SHADERFORMAT_SPIRV) {
		code = vertex ? std::span<const std::uint8_t>(shaders::kSpriteVertexSpirv) : std::span<const std::uint8_t>(shaders::kSpriteFragmentSpirv);
	}
	else {
		code = vertex ? std::span<const std::uint8_t>(shaders::kSpriteVertexDxil) : std::span<const std::uint8_t>(shaders::kSpriteFragmentDxil);
	}
	SDL_GPUShaderCreateInfo info{};
	info.code = code.data();
	info.code_size = code.size();
	info.entrypoint = "main";
	info.format = g.shaderFormat;
	info.stage = stage;
	info.num_samplers = (Uint32)samplers;
	info.num_uniform_buffers = (Uint32)uniformBuffers;
	return SDL_CreateGPUShader(g.device, &info);
}

bool CreatePipelines() {
	State& g = G();
	SDL_GPUShader* vs = CreateShader(SDL_GPU_SHADERSTAGE_VERTEX, 0, 1);
	SDL_GPUShader* fs = CreateShader(SDL_GPU_SHADERSTAGE_FRAGMENT, 1, 1);
	if (vs == nullptr || fs == nullptr) {
		Log(std::string("shader creation failed: ") + SDL_GetError());
		if (vs != nullptr) { SDL_ReleaseGPUShader(g.device, vs); }
		if (fs != nullptr) { SDL_ReleaseGPUShader(g.device, fs); }
		return false;
	}

	const SDL_GPUVertexBufferDescription bufferDesc{ 0, sizeof(GpuVertex), SDL_GPU_VERTEXINPUTRATE_VERTEX, 0 };
	const SDL_GPUVertexAttribute attributes[] = {
		{ 0, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, (Uint32)offsetof(GpuVertex, x) },
		{ 1, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, (Uint32)offsetof(GpuVertex, u) },
		{ 2, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, (Uint32)offsetof(GpuVertex, r) },
		{ 3, 0, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4, (Uint32)offsetof(GpuVertex, addR) },
	};

	bool ok = true;
	for (int blend = 0; blend < kBlendCount; ++blend) {
		SDL_GPUColorTargetDescription target{};
		target.format = kImageFormat;
		if ((gfx::Blend)blend != gfx::Blend::Copy) {
			// 色は透明度で重ね、透明度は「1 - (1 - 下)(1 - 上)」で重ねる (描画先が透明度を持つ画像のとき)
			target.blend_state.enable_blend = true;
			target.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
			target.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
			target.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
			target.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
			target.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
			target.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
		}
		SDL_GPUGraphicsPipelineCreateInfo info{};
		info.vertex_shader = vs;
		info.fragment_shader = fs;
		info.vertex_input_state.vertex_buffer_descriptions = &bufferDesc;
		info.vertex_input_state.num_vertex_buffers = 1;
		info.vertex_input_state.vertex_attributes = attributes;
		info.vertex_input_state.num_vertex_attributes = (Uint32)std::size(attributes);
		info.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
		info.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
		info.rasterizer_state.cull_mode = SDL_GPU_CULLMODE_NONE;
		info.target_info.color_target_descriptions = &target;
		info.target_info.num_color_targets = 1;
		g.pipelines[(size_t)blend] = SDL_CreateGPUGraphicsPipeline(g.device, &info);
		if (g.pipelines[(size_t)blend] == nullptr) {
			Log(std::string("pipeline creation failed: ") + SDL_GetError());
			ok = false;
		}
	}
	SDL_ReleaseGPUShader(g.device, vs);
	SDL_ReleaseGPUShader(g.device, fs);
	return ok;
}

SDL_GPUSampler* CreateSampler(SDL_GPUFilter filter) {
	SDL_GPUSamplerCreateInfo info{};
	info.min_filter = filter;
	info.mag_filter = filter;
	info.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_NEAREST;
	info.address_mode_u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
	info.address_mode_v = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
	info.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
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
	command.fragment.textureAlpha = texture->alpha ? 1 : 0;
	command.fragment.testMode = g.alphaTest == gfx::AlphaTest::Always ? 1 : 0;
	command.first = first;
	command.count = count;
	if (!g.commands.empty()) {
		Command& last = g.commands.back();
		if (last.type == Command::Type::Draw && last.target == command.target && last.texture == command.texture &&
			last.blend == command.blend && last.sampler == command.sampler && last.clip == command.clip &&
			last.fragment.textureAlpha == command.fragment.textureAlpha && last.fragment.testMode == command.fragment.testMode &&
			last.first + last.count == first) {
			last.count += count;
			return;
		}
	}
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
	const bool usesAlpha = g.blend == gfx::Blend::Alpha;
	const float alpha = usesAlpha ? std::clamp(g.blendAlpha, 0, 255) / 255.f : 1.f;
	return GpuVertex{
		v.x, v.y, v.u, v.v,
		v.r * g.bright[0] / 255.f, v.g * g.bright[1] / 255.f, v.b * g.bright[2] / 255.f, v.a * alpha,
		g.add[0] / 255.f, g.add[1] / 255.f, g.add[2] / 255.f, 0.f,
	};
}

// コピーパスで、頂点 (vertexBytes が 0 でなければ) と g.uploads[begin, end) の画像の中身を送る (total: その合計のバイト数)
bool UploadBatch(SDL_GPUCommandBuffer* commandBuffer, std::uint32_t vertexBytes, std::size_t begin, std::size_t end, std::uint32_t total) {
	State& g = G();
	if (total == 0) { return true; }

	if (vertexBytes > g.vertexBufferSize) {
		if (g.vertexBuffer != nullptr) { SDL_ReleaseGPUBuffer(g.device, g.vertexBuffer); }
		g.vertexBufferSize = std::max<std::uint32_t>(vertexBytes, std::max<std::uint32_t>(g.vertexBufferSize * 2, 1u << 20));
		SDL_GPUBufferCreateInfo info{};
		info.usage = SDL_GPU_BUFFERUSAGE_VERTEX;
		info.size = g.vertexBufferSize;
		g.vertexBuffer = SDL_CreateGPUBuffer(g.device, &info);
		if (g.vertexBuffer == nullptr) {
			g.vertexBufferSize = 0;
			Log(std::string("vertex buffer creation failed: ") + SDL_GetError());
			return false;
		}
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
	auto* mapped = static_cast<std::uint8_t*>(SDL_MapGPUTransferBuffer(g.device, transfer, !oneShot));
	if (mapped == nullptr) {
		Log(std::string("transfer buffer map failed: ") + SDL_GetError());
		if (oneShot) { SDL_ReleaseGPUTransferBuffer(g.device, transfer); }
		return false;
	}
	if (vertexBytes > 0) { std::memcpy(mapped, g.vertices.data(), vertexBytes); }
	std::uint32_t offset = vertexBytes;
	for (std::size_t i = begin; i < end; ++i) {
		const Upload& upload = g.uploads[i];
		std::memcpy(mapped + offset, upload.rgba.data(), upload.rgba.size());
		offset += (std::uint32_t)upload.rgba.size();
	}
	SDL_UnmapGPUTransferBuffer(g.device, transfer);

	SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(commandBuffer);
	if (vertexBytes > 0) {
		const SDL_GPUTransferBufferLocation source{ transfer, 0 };
		const SDL_GPUBufferRegion destination{ g.vertexBuffer, 0, vertexBytes };
		SDL_UploadToGPUBuffer(copy, &source, &destination, true);
	}
	offset = vertexBytes;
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
	const std::uint64_t vertexBytes = (std::uint64_t)g.vertices.size() * sizeof(GpuVertex);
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
	auto endPass = [&] {
		if (pass != nullptr) { SDL_EndGPURenderPass(pass); }
		pass = nullptr;
		passTarget = nullptr;
		boundBlend = -1;
	};
	auto beginPass = [&](GpuImage& target, const SDL_FColor* fill) {
		endPass();
		SDL_GPUColorTargetInfo info{};
		info.texture = target.texture;
		info.load_op = fill != nullptr ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
		info.store_op = SDL_GPU_STOREOP_STORE;
		if (fill != nullptr) { info.clear_color = *fill; }
		pass = SDL_BeginGPURenderPass(commandBuffer, &info, 1, nullptr);
		passTarget = &target;
		if (pass == nullptr) { return; }
		const SDL_GPUViewport viewport{ 0, 0, (float)target.width, (float)target.height, 0, 1 };
		SDL_SetGPUViewport(pass, &viewport);
		const SDL_GPUBufferBinding binding{ g.vertexBuffer, 0 };
		if (g.vertexBuffer != nullptr) { SDL_BindGPUVertexBuffers(pass, 0, &binding, 1); }
		const VertexUniforms uniforms{ (float)target.width, (float)target.height, 0, 0 };
		SDL_PushGPUVertexUniformData(commandBuffer, 0, &uniforms, sizeof(uniforms));
	};

	for (const Command& command : g.commands) {
		GpuImage& target = *command.target;
		if (command.type == Command::Type::Fill) {
			// 塗りつぶし = 新しいパスを塗りつぶしで始める
			beginPass(target, &command.fill);
			continue;
		}
		if (!uploaded || command.count == 0) { continue; }
		if (pass == nullptr || passTarget != &target) { beginPass(target, nullptr); }
		if (pass == nullptr) { continue; }
		if (boundBlend != command.blend) {
			SDL_BindGPUGraphicsPipeline(pass, g.pipelines[(size_t)command.blend]);
			boundBlend = command.blend;
		}
		SDL_Rect scissor{ 0, 0, target.width, target.height };
		if (!command.clip.full) {
			const int x1 = std::clamp(command.clip.x1, 0, target.width), y1 = std::clamp(command.clip.y1, 0, target.height);
			const int x2 = std::clamp(command.clip.x2, 0, target.width), y2 = std::clamp(command.clip.y2, 0, target.height);
			scissor = SDL_Rect{ x1, y1, std::max(0, x2 - x1), std::max(0, y2 - y1) };
		}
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
	// 画像の中身を送れなかったときは、次のフレームで送り直す (捨てると、その画像はずっと空のままになる)
	if (uploaded) { g.uploads.clear(); }
}

// コマンドバッファを取れなかったフレームの後始末: ためた描画を捨て、描画先をゲームの画面に戻す
// (デバイスロストなどで取れない状態が続いても、ためた描画が増え続けないように。画像の中身は送れるまで残す)
void DiscardFrame() {
	State& g = G();
	g.vertices.clear();
	g.commands.clear();
	g.target.reset();
	g.targetStack.clear();
	g.clip = Clip{};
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
		const auto* pixels = static_cast<const std::uint8_t*>(SDL_MapGPUTransferBuffer(g.device, download, false));
		if (pixels != nullptr) {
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
			SDL_UnmapGPUTransferBuffer(g.device, download);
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

void CaptureIfRequested() {
	State& g = G();
	++g.presentCount;
	if (g.capturePrefix.empty()) { return; }
	const std::string list = "," + g.captureFrames + ",";
	const std::string number = std::to_string(g.presentCount);
	if (list.find("," + number + ",") == std::string::npos) { return; }
	CpuImage image;
	if (ReadPixels(*g.screen, g.screen->width, g.screen->height, image)) { SaveBmp(image, g.capturePrefix + "_" + number + ".bmp"); }
}

// 単色の三角形 (白い 1x1 の画像を貼る)
void PushSolidTriangles(std::span<const float> xy, Color color) {
	const float r = ((color >> 16) & 0xFF) / 255.f, gr = ((color >> 8) & 0xFF) / 255.f, b = (color & 0xFF) / 255.f;
	std::vector<Vertex> vertices;
	vertices.reserve(xy.size() / 2);
	for (size_t i = 0; i + 1 < xy.size(); i += 2) { vertices.push_back(Vertex{ xy[i], xy[i + 1], 0.5f, 0.5f, r, gr, b, 1.f }); }
	DrawTriangles(G().white, vertices.data(), vertices.size());
}

void PushSolidQuad(float x1, float y1, float x2, float y2, float x3, float y3, float x4, float y4, Color color) {
	const float xy[] = { x1, y1, x2, y2, x3, y3, x1, y1, x3, y3, x4, y4 };
	PushSolidTriangles(xy, color);
}

} // namespace

// ============================================================================
// 内部の関数
// ============================================================================

GpuImage::~GpuImage() {
	if (texture != nullptr && G().device != nullptr) { SDL_ReleaseGPUTexture(G().device, texture); }
}

std::shared_ptr<GpuImage> CreateImage(int width, int height, bool alpha, bool renderTarget, const std::uint8_t* rgba) {
	State& g = G();
	if (g.device == nullptr || width <= 0 || height <= 0) { return nullptr; }
	SDL_GPUTextureCreateInfo info{};
	info.type = SDL_GPU_TEXTURETYPE_2D;
	info.format = kImageFormat;
	info.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | (renderTarget ? SDL_GPU_TEXTUREUSAGE_COLOR_TARGET : 0);
	info.width = (Uint32)width;
	info.height = (Uint32)height;
	info.layer_count_or_depth = 1;
	info.num_levels = 1;
	info.sample_count = SDL_GPU_SAMPLECOUNT_1;
	SDL_GPUTexture* texture = SDL_CreateGPUTexture(g.device, &info);
	if (texture == nullptr) {
		Log(std::string("texture creation failed: ") + SDL_GetError());
		return nullptr;
	}
	auto image = std::make_shared<GpuImage>();
	image->texture = texture;
	image->width = width;
	image->height = height;
	image->alpha = alpha;
	image->renderTarget = renderTarget;
	if (rgba != nullptr) { UpdateImage(image, 0, 0, width, height, rgba); }
	else if (renderTarget) { AppendFill(image, 0, 0, 0, 0); } // GPU の画像の中身は決まっていないので塗っておく
	else {
		const std::vector<std::uint8_t> clear((size_t)width * height * 4, 0);
		UpdateImage(image, 0, 0, width, height, clear.data());
	}
	return image;
}

void UpdateImage(const std::shared_ptr<GpuImage>& image, int x, int y, int width, int height, const std::uint8_t* rgba) {
	if (!image || width <= 0 || height <= 0 || rgba == nullptr) { return; }
	Upload upload;
	upload.image = image;
	upload.x = x;
	upload.y = y;
	upload.w = width;
	upload.h = height;
	upload.rgba.assign(rgba, rgba + (size_t)width * height * 4);
	G().uploads.push_back(std::move(upload));
}

void DrawTriangles(const std::shared_ptr<GpuImage>& image, const Vertex* vertices, size_t count) {
	State& g = G();
	if (!image || count == 0 || g.device == nullptr) { return; }
	if (image == CurrentTarget()) { return; } // 自分自身には描けない
	const std::uint32_t first = (std::uint32_t)g.vertices.size();
	for (size_t i = 0; i < count; ++i) { g.vertices.push_back(MakeVertex(vertices[i])); }
	AppendDraw(image, first, (std::uint32_t)count);
}

SDL_GPUDevice* GpuDevice() { return G().device; }

bool GraphicsInit(bool vsync) {
	State& g = G();
	const bool debug = std::getenv("TMG_GPU_DEBUG") != nullptr;
	g.device = SDL_CreateGPUDevice(SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL, debug, nullptr);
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
	if (!CreatePipelines()) {
		GraphicsShutdown();
		return false;
	}
	g.samplers[(int)gfx::Filter::Nearest] = CreateSampler(SDL_GPU_FILTER_NEAREST);
	g.samplers[(int)gfx::Filter::Bilinear] = CreateSampler(SDL_GPU_FILTER_LINEAR);
	const std::uint8_t whitePixel[4] = { 255, 255, 255, 255 };
	g.white = CreateImage(1, 1, true, false, whitePixel);
	g.screen = CreateImage(ScreenWidth(), ScreenHeight(), false, true, nullptr);
	if (g.samplers[0] == nullptr || g.samplers[1] == nullptr || !g.white || !g.screen) {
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
	g.targetStack.clear();
	g.target.reset();
	g.screen.reset();
	g.white.reset();
	for (auto*& pipeline : g.pipelines) {
		if (pipeline != nullptr) { SDL_ReleaseGPUGraphicsPipeline(g.device, pipeline); }
		pipeline = nullptr;
	}
	for (auto*& sampler : g.samplers) {
		if (sampler != nullptr) { SDL_ReleaseGPUSampler(g.device, sampler); }
		sampler = nullptr;
	}
	if (g.vertexBuffer != nullptr) { SDL_ReleaseGPUBuffer(g.device, g.vertexBuffer); }
	if (g.uploadBuffer != nullptr) { SDL_ReleaseGPUTransferBuffer(g.device, g.uploadBuffer); }
	g.vertexBuffer = nullptr;
	g.uploadBuffer = nullptr;
	g.vertexBufferSize = g.uploadBufferSize = 0;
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
	unsigned char* pixels = stbi_load_from_memory(bytes.data(), (int)bytes.size(), &w, &h, &components, 4);
	if (pixels == nullptr) {
		Log("image decode failed: " + path + " (" + stbi_failure_reason() + ")");
		return Texture();
	}
	// 透明度の無い画像は、黒 (0, 0, 0) を透明にする (DxLib の既定の透過色と同じ)
	if (components == 3 || components == 1) {
		for (size_t i = 0; i < (size_t)w * h; ++i) {
			unsigned char* p = pixels + i * 4;
			if (p[0] == 0 && p[1] == 0 && p[2] == 0) { p[3] = 0; }
		}
	}
	Texture texture;
	texture.image_ = CreateImage(w, h, true, false, pixels);
	stbi_image_free(pixels);
	if (!texture.image_) { return Texture(); }
	texture.w_ = w;
	texture.h_ = h;
	return texture;
}

bool Texture::ImageSize(const std::string& fileName, int& width, int& height) {
	std::vector<unsigned char> bytes;
	if (!ReadWholeFile(ResolvePath(fileName), bytes) || bytes.empty()) { return false; }
	int components = 0;
	return stbi_info_from_memory(bytes.data(), (int)bytes.size(), &width, &height, &components) != 0;
}

bool Texture::EditorView(std::uint64_t& texture, float& u0, float& v0, float& u1, float& v1) const {
	if (!image_ || image_->texture == nullptr || image_->width <= 0 || image_->height <= 0) { return false; }
	texture = (std::uint64_t)(std::uintptr_t)image_->texture;
	u0 = (float)x_ / (float)image_->width;
	v0 = (float)y_ / (float)image_->height;
	u1 = (float)(x_ + w_) / (float)image_->width;
	v1 = (float)(y_ + h_) / (float)image_->height;
	return true;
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
	DrawTriangles(image, quad, 6);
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
	target.image_ = CreateImage(width, height, alpha, true, nullptr);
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
	DrawTriangles(G().white, v, n);
}

void DrawCircle(float x, float y, float radius, Color color, bool fill, float thickness) {
	if (radius <= 0) { return; }
	const int segments = std::clamp((int)(radius * 1.5f), 24, 512);
	const double step = 2 * std::numbers::pi / segments;
	const float half = std::max(thickness, 1.0f) * 0.5f;
	std::vector<float> xy;
	xy.reserve((size_t)segments * 12);
	for (int i = 0; i < segments; ++i) {
		const double a0 = step * i, a1 = step * (i + 1);
		const float c0 = (float)std::cos(a0), s0 = (float)std::sin(a0), c1 = (float)std::cos(a1), s1 = (float)std::sin(a1);
		if (fill) {
			xy.insert(xy.end(), { x, y, x + c0 * radius, y + s0 * radius, x + c1 * radius, y + s1 * radius });
		}
		else {
			// 線の太さの分だけ内側と外側に広げた輪
			const float outer = radius + half, inner = std::max(0.f, radius - half);
			const float ox0 = x + c0 * outer, oy0 = y + s0 * outer, ox1 = x + c1 * outer, oy1 = y + s1 * outer;
			const float ix0 = x + c0 * inner, iy0 = y + s0 * inner, ix1 = x + c1 * inner, iy1 = y + s1 * inner;
			xy.insert(xy.end(), { ox0, oy0, ox1, oy1, ix1, iy1, ox0, oy0, ix1, iy1, ix0, iy0 });
		}
	}
	PushSolidTriangles(xy, color);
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
	// ただし FastInput (sys::CallerPaces) は呼ぶ側が更新ごとに 1 回描くので間引かない (間引くと、描く時刻のわずかなずれで 1 回おきに出せなくなる)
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
	g.clip = Clip{};
	CountFrame();
}

bool ScreenEditorView(std::uint64_t& texture) {
	const auto& g = ::tmg::sdl::G();
	if (!g.screen || g.screen->texture == nullptr) { return false; }
	texture = (std::uint64_t)(std::uintptr_t)g.screen->texture;
	return true;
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
	if (fence_ != nullptr) {
		int pitch = 0;
		Wait(pitch); // 前の読み取りを片付ける
	}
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

const std::uint8_t* AsyncCapture::Wait(int& pitch) {
	State& g = G();
	if (fence_ == nullptr) { return nullptr; }
	SDL_GPUFence* fence = (SDL_GPUFence*)fence_;
	SDL_WaitForGPUFences(g.device, true, &fence, 1);
	SDL_ReleaseGPUFence(g.device, fence);
	fence_ = nullptr;
	const auto* pixels = static_cast<const std::uint8_t*>(SDL_MapGPUTransferBuffer(g.device, (SDL_GPUTransferBuffer*)buffer_, false));
	if (pixels == nullptr) { return nullptr; }
	mapped_ = true;
	pitch = width_ * 4;
	return pixels;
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
