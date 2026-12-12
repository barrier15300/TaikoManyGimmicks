// GPU の計算シェーダーで行う計算 (Sdl/GpuCompute.h)。シェーダーは shaders/Stft.hlsl (compile_compute.sh で StftShaders.h にしたもの)
#include "Sdl/GpuCompute.h"
#include "Sdl/GpuInternal.h"
#include "Sdl/shaders/StftShaders.h"

#include <algorithm>
#include <cstring>
#include <mutex>
#include <vector>

namespace tmg::sdl {

namespace {

constexpr int kMaxFftSize = 4096;     // (シェーダーの共有メモリの大きさ)
constexpr std::size_t kChunkFrames = 2048; // 1 回に計算する列の数 (読み戻す量 = 列 × 段 × 4 バイト)

// シェーダーに渡す定数 (Stft.hlsl の Params と同じ並び)
struct StftParams {
	Uint32 fftSize;
	Uint32 log2Size;
	Uint32 hop;
	Uint32 frameCount;
	Sint32 firstSample;
	Uint32 sampleCount;
	Uint32 rows;
	Uint32 padding;
};

// 作った計算のパイプライン (初めて使うときに作る。作れなければ、もう作らない)。同時には 1 つずつ計算する
struct ComputeState {
	std::mutex mutex;
	SDL_GPUComputePipeline* stft = nullptr;
	bool failed = false;
	bool shutDown = false;
};

ComputeState& Cs() {
	static ComputeState state;
	return state;
}

SDL_GPUComputePipeline* StftPipeline(SDL_GPUDevice* device) {
	ComputeState& cs = Cs();
	if (cs.stft != nullptr || cs.failed) { return cs.stft; }
	const SDL_GPUShaderFormat formats = SDL_GetGPUShaderFormats(device);
	SDL_GPUComputePipelineCreateInfo info{};
	if (formats & SDL_GPU_SHADERFORMAT_SPIRV) {
		info.code = shaders::kStftSpirv;
		info.code_size = sizeof(shaders::kStftSpirv);
		info.format = SDL_GPU_SHADERFORMAT_SPIRV;
	}
	else if (formats & SDL_GPU_SHADERFORMAT_DXIL) {
		info.code = shaders::kStftDxil;
		info.code_size = sizeof(shaders::kStftDxil);
		info.format = SDL_GPU_SHADERFORMAT_DXIL;
	}
	else {
		cs.failed = true;
		return nullptr;
	}
	info.entrypoint = "main";
	info.num_readonly_storage_buffers = 3;
	info.num_readwrite_storage_buffers = 1;
	info.num_uniform_buffers = 1;
	info.threadcount_x = 256;
	info.threadcount_y = 1;
	info.threadcount_z = 1;
	cs.stft = SDL_CreateGPUComputePipeline(device, &info);
	if (cs.stft == nullptr) {
		Log(std::string("compute pipeline (stft): ") + SDL_GetError());
		cs.failed = true;
	}
	return cs.stft;
}

// GPU の記憶域と、送る・読み戻す転送用の記憶域 (終わったら放す)
class Buffers {
public:
	explicit Buffers(SDL_GPUDevice* device) : device_(device) {}
	~Buffers() {
		for (SDL_GPUBuffer* buffer : buffers_) { SDL_ReleaseGPUBuffer(device_, buffer); }
		for (SDL_GPUTransferBuffer* buffer : transfers_) { SDL_ReleaseGPUTransferBuffer(device_, buffer); }
	}
	Buffers(const Buffers&) = delete;
	Buffers& operator=(const Buffers&) = delete;
	SDL_GPUBuffer* Storage(Uint32 size, SDL_GPUBufferUsageFlags usage) {
		SDL_GPUBufferCreateInfo info{};
		info.usage = usage;
		info.size = (std::max)(size, (Uint32)16);
		SDL_GPUBuffer* buffer = SDL_CreateGPUBuffer(device_, &info);
		if (buffer != nullptr) { buffers_.push_back(buffer); }
		return buffer;
	}
	SDL_GPUTransferBuffer* Transfer(Uint32 size, SDL_GPUTransferBufferUsage usage) {
		SDL_GPUTransferBufferCreateInfo info{};
		info.usage = usage;
		info.size = (std::max)(size, (Uint32)16);
		SDL_GPUTransferBuffer* buffer = SDL_CreateGPUTransferBuffer(device_, &info);
		if (buffer != nullptr) { transfers_.push_back(buffer); }
		return buffer;
	}

private:
	SDL_GPUDevice* device_;
	std::vector<SDL_GPUBuffer*> buffers_;
	std::vector<SDL_GPUTransferBuffer*> transfers_;
};

// 転送用の記憶域 (capacity バイト) に書いて、GPU の記憶域へ送る (コピーのパスの中で)
bool Upload(SDL_GPUDevice* device, SDL_GPUCopyPass* pass, SDL_GPUTransferBuffer* transfer, Uint32 capacity, SDL_GPUBuffer* buffer, std::span<const std::byte> data) {
	MappedTransfer mapped(device, transfer, capacity, true);
	if (!mapped.IsOpen() || !mapped.Write(0, data)) { return false; }
	mapped.Close();
	SDL_GPUTransferBufferLocation from{ transfer, 0 };
	SDL_GPUBufferRegion to{ buffer, 0, (Uint32)data.size() };
	SDL_UploadToGPUBuffer(pass, &from, &to, true);
	return true;
}

} // namespace

// GraphicsShutdown から (デバイスを壊す前に)。計算している途中なら、終わるのを待つ
void ComputeShutdown() {
	ComputeState& cs = Cs();
	const std::lock_guard lock(cs.mutex);
	if (cs.stft != nullptr) {
		if (SDL_GPUDevice* device = GpuDevice()) { SDL_ReleaseGPUComputePipeline(device, cs.stft); }
		cs.stft = nullptr;
	}
	cs.shutDown = true;
}

} // namespace tmg::sdl

namespace tmg::gfx {

GpuResult ComputeStftDb(std::span<const float> samples, int fftSize, int hop, std::size_t frames, std::span<const float> window,
	std::span<const StftBand> bands, const std::function<bool(std::size_t firstFrame, std::size_t count, std::span<const float> db)>& consume) {
	using namespace tmg::sdl;
	ComputeState& cs = Cs();
	const std::lock_guard lock(cs.mutex);
	SDL_GPUDevice* device = GpuDevice();
	if (cs.shutDown || device == nullptr || fftSize < 2 || fftSize > kMaxFftSize || (fftSize & (fftSize - 1)) != 0 || hop <= 0
		|| window.size() != (std::size_t)fftSize || bands.empty() || frames == 0) {
		return GpuResult::Unavailable;
	}
	SDL_GPUComputePipeline* pipeline = StftPipeline(device);
	if (pipeline == nullptr) { return GpuResult::Unavailable; }
	Uint32 log2Size = 0;
	while ((1 << log2Size) < fftSize) { ++log2Size; }

	// 記憶域: 窓と段 (はじめに 1 回送る)・サンプル (まとまりごとに、使う範囲だけ送る)・結果 (まとまりごとに読み戻す)
	const auto rows = (Uint32)bands.size();
	std::vector<float> bandData;
	bandData.reserve(bands.size() * 4);
	for (const StftBand& band : bands) { bandData.insert(bandData.end(), { band.first, band.last, band.position, 0.0f }); }
	const std::size_t maxSamples = kChunkFrames * (std::size_t)hop + (std::size_t)fftSize;
	const auto sampleBytes = (Uint32)(maxSamples * sizeof(float));
	const auto outputBytes = (Uint32)(kChunkFrames * rows * sizeof(float));
	const auto windowBytes = (Uint32)(window.size() * sizeof(float));
	const auto bandBytes = (Uint32)(bandData.size() * sizeof(float));
	Buffers buffers(device);
	constexpr SDL_GPUBufferUsageFlags kRead = SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_READ;
	SDL_GPUBuffer* sampleBuffer = buffers.Storage(sampleBytes, kRead);
	SDL_GPUBuffer* windowBuffer = buffers.Storage(windowBytes, kRead);
	SDL_GPUBuffer* bandBuffer = buffers.Storage(bandBytes, kRead);
	SDL_GPUBuffer* outputBuffer = buffers.Storage(outputBytes, SDL_GPU_BUFFERUSAGE_COMPUTE_STORAGE_WRITE);
	const Uint32 uploadBytes = (std::max)({ sampleBytes, windowBytes, bandBytes });
	SDL_GPUTransferBuffer* upload = buffers.Transfer(uploadBytes, SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD);
	SDL_GPUTransferBuffer* download = buffers.Transfer(outputBytes, SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD);
	if (sampleBuffer == nullptr || windowBuffer == nullptr || bandBuffer == nullptr || outputBuffer == nullptr || upload == nullptr || download == nullptr) {
		Log(std::string("compute buffers (stft): ") + SDL_GetError());
		return GpuResult::Unavailable;
	}

	std::vector<float> chunk;
	for (std::size_t first = 0; first < frames; first += kChunkFrames) {
		const std::size_t count = (std::min)(kChunkFrames, frames - first);
		// このまとまりが使うサンプルの範囲 [begin, begin + length)
		const std::ptrdiff_t begin = (std::ptrdiff_t)(first * (std::size_t)hop) - fftSize / 2;
		const std::ptrdiff_t clippedBegin = (std::max)(begin, (std::ptrdiff_t)0);
		const std::ptrdiff_t end = (std::min)((std::ptrdiff_t)samples.size(), begin + (std::ptrdiff_t)((count - 1) * (std::size_t)hop) + fftSize);
		const std::size_t length = end > clippedBegin ? (std::size_t)(end - clippedBegin) : 0;

		SDL_GPUCommandBuffer* commands = SDL_AcquireGPUCommandBuffer(device);
		if (commands == nullptr) { return GpuResult::Unavailable; }
		// 送る (はじめのまとまりでは、窓と段も)
		SDL_GPUCopyPass* copy = SDL_BeginGPUCopyPass(commands);
		bool ok = true;
		if (first == 0) {
			ok = Upload(device, copy, upload, uploadBytes, windowBuffer, std::as_bytes(window)) &&
				Upload(device, copy, upload, uploadBytes, bandBuffer, std::as_bytes(std::span(bandData)));
		}
		if (ok && length > 0) { ok = Upload(device, copy, upload, uploadBytes, sampleBuffer, std::as_bytes(samples.subspan((std::size_t)clippedBegin, length))); }
		SDL_EndGPUCopyPass(copy);
		// 計算する
		SDL_GPUStorageBufferReadWriteBinding output{};
		output.buffer = outputBuffer;
		output.cycle = false;
		SDL_GPUComputePass* compute = SDL_BeginGPUComputePass(commands, nullptr, 0, &output, 1);
		SDL_BindGPUComputePipeline(compute, pipeline);
		SDL_GPUBuffer* inputs[] = { sampleBuffer, windowBuffer, bandBuffer };
		SDL_BindGPUComputeStorageBuffers(compute, 0, inputs, 3);
		StftParams params{};
		params.fftSize = (Uint32)fftSize;
		params.log2Size = log2Size;
		params.hop = (Uint32)hop;
		params.frameCount = (Uint32)count;
		params.firstSample = (Sint32)(begin - clippedBegin);
		params.sampleCount = (Uint32)length;
		params.rows = rows;
		SDL_PushGPUComputeUniformData(commands, 0, &params, sizeof(params));
		SDL_DispatchGPUCompute(compute, (Uint32)count, 1, 1);
		SDL_EndGPUComputePass(compute);
		// 読み戻す
		SDL_GPUCopyPass* back = SDL_BeginGPUCopyPass(commands);
		SDL_GPUBufferRegion from{ outputBuffer, 0, (Uint32)(count * rows * sizeof(float)) };
		SDL_GPUTransferBufferLocation to{ download, 0 };
		SDL_DownloadFromGPUBuffer(back, &from, &to);
		SDL_EndGPUCopyPass(back);
		SDL_GPUFence* fence = SDL_SubmitGPUCommandBufferAndAcquireFence(commands);
		if (fence == nullptr || !ok) {
			if (fence != nullptr) { SDL_ReleaseGPUFence(device, fence); }
			return GpuResult::Unavailable;
		}
		const bool waited = SDL_WaitForGPUFences(device, true, &fence, 1);
		SDL_ReleaseGPUFence(device, fence);
		if (!waited) { return GpuResult::Unavailable; }
		{
			MappedTransfer mapped(device, download, outputBytes, false);
			chunk.resize(count * rows);
			if (!mapped.IsOpen() || !mapped.Read(0, std::as_writable_bytes(std::span(chunk)))) { return GpuResult::Unavailable; }
		}
		if (!consume(first, count, chunk)) { return GpuResult::Cancelled; }
	}
	return GpuResult::Done;
}

} // namespace tmg::gfx
