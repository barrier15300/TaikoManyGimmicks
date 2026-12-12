#include "Record/VulkanVideoEncoder.h"
#include "Util/Localization.h"

#if !defined(TMG_VULKAN_VIDEO)

namespace tmg {

class VulkanVideoEncoder::Impl {};

VulkanVideoEncoder::VulkanVideoEncoder(const Localization& lang) : lang_(lang) {}
VulkanVideoEncoder::~VulkanVideoEncoder() = default;

bool VulkanVideoEncoder::Available(std::string* reason) {
	if (reason != nullptr) { *reason = TrKey("Vulkan Video はこのビルドに入っていません (TMG_VULKAN_VIDEO=OFF)"); }
	return false;
}

bool VulkanVideoEncoder::Start(int, int, int, int, int, const std::filesystem::path&, std::string& error, int) {
	Available(&error);
	error = lang_.Tr(error);
	return false;
}

bool VulkanVideoEncoder::WriteFrame(const PixelView&) { return false; }
bool VulkanVideoEncoder::Finish(std::string& error) {
	Available(&error);
	error = lang_.Tr(error);
	return false;
}

} // namespace tmg

#else

#include "Record/shaders/RgbToNv12.h"
#include <condition_variable>
#include <deque>
#include <vulkan/vulkan.hpp>

namespace tmg {

namespace {

// ============================================================
// vulkan.hpp の構造体と、Vulkan の物の持ち主になる小さなラッパー
// (vulkan.hpp の既定の dispatcher (大域変数) は使わず、関数ごとに Context の dispatcher を渡す)
// ============================================================

using Dispatcher = vk::detail::DispatchLoaderDynamic;

// 構造体を C の API に渡す (vulkan.hpp の構造体は C の構造体と同じ並び)
template<class C, class T> const C* C_(const T& value) { return reinterpret_cast<const C*>(&value); }
template<class C, class T> C* C_(T& value) { return reinterpret_cast<C*>(&value); }

// 失敗したら理由を付けて投げる (Start・WriteFrame・Finish が受け取って、lang で訳して Error にする)
//   text は訳す文 (TrKey)。{0}… に args を入れる。what() は日本語のまま
class VulkanFailure : public std::runtime_error {
public:
	explicit VulkanFailure(std::string text, std::vector<std::string> args = {})
		: std::runtime_error(Localization().FormatList(text, args)), text(std::move(text)), args(std::move(args)) {}

	std::string text;
	std::vector<std::string> args;
};
// 例外の説明 (VulkanFailure なら訳す。vulkan.hpp などのほかの例外は what() のまま)
std::string Describe(const std::exception& e, const Localization& lang) {
	if (const auto* failure = dynamic_cast<const VulkanFailure*>(&e)) { return lang.FormatList(failure->text, failure->args); }
	return e.what();
}
// 中のスレッドの失敗を、投げ直せる形にする
VulkanFailure AsFailure(const std::exception& e) {
	if (const auto* failure = dynamic_cast<const VulkanFailure*>(&e)) { return *failure; }
	return VulkanFailure("{0}", { e.what() });
}
void Check(VkResult result, const char* what) {
	if (result != VK_SUCCESS) { throw VulkanFailure(TrKey("{0} に失敗しました ({1})"), { what, vk::to_string((vk::Result)result) }); }
}

// デバイスと関数の表 (ラッパーが後始末に使う)
class Context {
public:
	vk::Device device;
	vk::PhysicalDevice gpu;
	const Dispatcher* d = nullptr;

	uint32_t MemoryType(uint32_t bits, vk::MemoryPropertyFlags wanted) const {
		const vk::PhysicalDeviceMemoryProperties props = gpu.getMemoryProperties(*d);
		for (uint32_t i = 0; i < props.memoryTypeCount; ++i) {
			if ((bits & (1u << i)) != 0 && (props.memoryTypes[i].propertyFlags & wanted) == wanted) { return i; }
		}
		throw VulkanFailure(TrKey("条件に合う種類のメモリーがありません"));
	}
};

// 持ち主のラッパー: 動かせるがコピーできない。壊すときに destroy を呼ぶ
template<class Handle>
class Owned {
public:
	Owned() = default;
	Owned(const Context* context, Handle handle, void (*destroy)(const Context&, Handle)) : context_(context), handle_(handle), destroy_(destroy) {}
	~Owned() { Reset(); }
	Owned(Owned&& other) noexcept { *this = std::move(other); }
	Owned& operator=(Owned&& other) noexcept {
		if (this != &other) {
			Reset();
			context_ = other.context_;
			handle_ = std::exchange(other.handle_, Handle{});
			destroy_ = other.destroy_;
		}
		return *this;
	}
	Owned(const Owned&) = delete;
	Owned& operator=(const Owned&) = delete;
	void Reset() {
		if (handle_ && destroy_ != nullptr && context_ != nullptr) { destroy_(*context_, handle_); }
		handle_ = Handle{};
	}
	Handle get() const { return handle_; }
	operator Handle() const { return handle_; }

private:
	const Context* context_ = nullptr;
	Handle handle_{};
	void (*destroy_)(const Context&, Handle) = nullptr;
};

// メモリー付きのバッファ (host なら持続的に書ける・読める)
class Buffer {
public:
	Owned<vk::Buffer> buffer;
	Owned<vk::DeviceMemory> memory;
	void* mapped = nullptr;
	vk::DeviceSize size = 0;

	// 書ける・読める中身 (host のものだけ。ほかは空)
	std::span<std::uint8_t> Bytes() const { return mapped != nullptr ? std::span(static_cast<std::uint8_t*>(mapped), (std::size_t)size) : std::span<std::uint8_t>(); }

	static Buffer Make(const Context& c, vk::DeviceSize size, vk::BufferUsageFlags usage, vk::MemoryPropertyFlags props, const void* pNext = nullptr) {
		Buffer result;
		vk::BufferCreateInfo info;
		info.pNext = pNext;
		info.size = size;
		info.usage = usage;
		info.sharingMode = vk::SharingMode::eExclusive;
		result.buffer = Owned<vk::Buffer>(&c, c.device.createBuffer(info, nullptr, *c.d), [](const Context& x, vk::Buffer h) { x.device.destroyBuffer(h, nullptr, *x.d); });
		const vk::MemoryRequirements req = c.device.getBufferMemoryRequirements(result.buffer, *c.d);
		vk::MemoryAllocateInfo alloc;
		alloc.allocationSize = req.size;
		alloc.memoryTypeIndex = c.MemoryType(req.memoryTypeBits, props);
		result.memory = Owned<vk::DeviceMemory>(&c, c.device.allocateMemory(alloc, nullptr, *c.d), [](const Context& x, vk::DeviceMemory h) { x.device.freeMemory(h, nullptr, *x.d); });
		c.device.bindBufferMemory(result.buffer, result.memory, 0, *c.d);
		if (props & vk::MemoryPropertyFlagBits::eHostVisible) { result.mapped = c.device.mapMemory(result.memory, 0, VK_WHOLE_SIZE, {}, *c.d); }
		result.size = size;
		return result;
	}
};

// メモリー付きの画像と、その view
class Image {
public:
	Owned<vk::Image> image;
	Owned<vk::DeviceMemory> memory;
	Owned<vk::ImageView> view;

	static Image Make(const Context& c, const vk::ImageCreateInfo& info) {
		Image result;
		result.image = Owned<vk::Image>(&c, c.device.createImage(info, nullptr, *c.d), [](const Context& x, vk::Image h) { x.device.destroyImage(h, nullptr, *x.d); });
		const vk::MemoryRequirements req = c.device.getImageMemoryRequirements(result.image, *c.d);
		vk::MemoryAllocateInfo alloc;
		alloc.allocationSize = req.size;
		alloc.memoryTypeIndex = c.MemoryType(req.memoryTypeBits, vk::MemoryPropertyFlagBits::eDeviceLocal);
		result.memory = Owned<vk::DeviceMemory>(&c, c.device.allocateMemory(alloc, nullptr, *c.d), [](const Context& x, vk::DeviceMemory h) { x.device.freeMemory(h, nullptr, *x.d); });
		c.device.bindImageMemory(result.image, result.memory, 0, *c.d);
		vk::ImageViewCreateInfo viewInfo;
		viewInfo.image = result.image;
		viewInfo.viewType = vk::ImageViewType::e2D;
		viewInfo.format = info.format;
		viewInfo.subresourceRange = vk::ImageSubresourceRange(vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1);
		result.view = Owned<vk::ImageView>(&c, c.device.createImageView(viewInfo, nullptr, *c.d), [](const Context& x, vk::ImageView h) { x.device.destroyImageView(h, nullptr, *x.d); });
		return result;
	}
};

uint32_t AlignUp(uint32_t value, uint32_t alignment) { return alignment == 0 ? value : (value + alignment - 1) / alignment * alignment; }
vk::DeviceSize AlignUp(vk::DeviceSize value, vk::DeviceSize alignment) { return alignment == 0 ? value : (value + alignment - 1) / alignment * alignment; }

// 録画に使うデバイスを選ぶ: H.264 のエンコードができるキューを持つもの
class DeviceChoice {
public:
	vk::PhysicalDevice gpu;
	uint32_t encodeFamily = 0;
	uint32_t computeFamily = 0;
	std::string name;
};

std::optional<DeviceChoice> ChooseDevice(vk::Instance instance, const Dispatcher& d, std::string& reason) {
	const std::vector<vk::PhysicalDevice> gpus = instance.enumeratePhysicalDevices(d);
	for (vk::PhysicalDevice gpu : gpus) {
		const vk::PhysicalDeviceProperties props = gpu.getProperties(d);
		if (props.apiVersion < VK_API_VERSION_1_3) { continue; }
		std::set<std::string> extensions;
		for (const auto& e : gpu.enumerateDeviceExtensionProperties(nullptr, d)) { extensions.insert(e.extensionName.data()); }
		if (!extensions.contains(VK_KHR_VIDEO_QUEUE_EXTENSION_NAME) || !extensions.contains(VK_KHR_VIDEO_ENCODE_QUEUE_EXTENSION_NAME) ||
			!extensions.contains(VK_KHR_VIDEO_ENCODE_H264_EXTENSION_NAME)) { continue; }
		uint32_t count = 0;
		d.vkGetPhysicalDeviceQueueFamilyProperties2(gpu, &count, nullptr);
		std::vector<vk::QueueFamilyProperties2> families(count);
		std::vector<vk::QueueFamilyVideoPropertiesKHR> video(count);
		for (uint32_t i = 0; i < count; ++i) { families[i].pNext = &video[i]; }
		d.vkGetPhysicalDeviceQueueFamilyProperties2(gpu, &count, C_<VkQueueFamilyProperties2>(families[0]));
		std::optional<uint32_t> encode, compute;
		for (uint32_t i = 0; i < count; ++i) {
			const vk::QueueFlags flags = families[i].queueFamilyProperties.queueFlags;
			if (!encode && (flags & vk::QueueFlagBits::eVideoEncodeKHR) && (video[i].videoCodecOperations & vk::VideoCodecOperationFlagBitsKHR::eEncodeH264)) { encode = i; }
			if (!compute && (flags & vk::QueueFlagBits::eCompute)) { compute = i; }
		}
		if (!encode || !compute) { continue; }
		DeviceChoice choice;
		choice.gpu = gpu;
		choice.encodeFamily = *encode;
		choice.computeFamily = *compute;
		choice.name = props.deviceName.data();
		return choice;
	}
	reason = TrKey("H.264 の Vulkan Video エンコードができる GPU がありません");
	return std::nullopt;
}

// Vulkan を読み込んでインスタンスを作る (ローダーが無ければ例外)
class Loader {
public:
	vk::detail::DynamicLoader library;
	Dispatcher d;
	vk::Instance instance;

	Loader() {
		d.init(library.getProcAddress<PFN_vkGetInstanceProcAddr>("vkGetInstanceProcAddr"));
		vk::ApplicationInfo app;
		app.pApplicationName = "TaikoManyGimmicks";
		app.apiVersion = VK_API_VERSION_1_3;
		vk::InstanceCreateInfo info;
		info.pApplicationInfo = &app;
		instance = vk::createInstance(info, nullptr, d);
		d.init(instance);
	}
	~Loader() {
		if (instance) { instance.destroy(nullptr, d); }
	}
	Loader(const Loader&) = delete;
	Loader& operator=(const Loader&) = delete;
};

constexpr uint8_t kNoReference = STD_VIDEO_H264_NO_REFERENCE_PICTURE;

} // namespace

// ============================================================
// 本体
// ============================================================

class VulkanVideoEncoder::Impl {
public:
	static constexpr int kInFlight = 4; // 重ねて GPU に送るフレームの数
	static constexpr int kDpbSlots = 2; // 参照に使う画像の数 (今のフレームと、直前のフレーム)

	// 1 フレーム分の作業場所
	class Slot {
	public:
		Buffer upload;       // 読み取った画 (CPU が書く。CPU 側のメモリ)
		Buffer staging;      // 読み取った画を GPU のメモリに写したもの (変換シェーダーが読む)
		Buffer luma;         // NV12 の Y (コンピュートシェーダーが書く)
		Buffer chroma;       // NV12 の UV
		Buffer bitstream;    // エンコードした結果 (CPU が読む)
		Image source;        // エンコードする NV12 の画像
		vk::CommandBuffer computeCommands;
		vk::CommandBuffer encodeCommands;
		Owned<vk::Semaphore> converted; // 変換とコピーが終わった (エンコードが待つ)
		Owned<vk::Fence> done;          // エンコードが終わった
		vk::DescriptorSet descriptors;
		bool pending = false;   // GPU に送ってまだ結果を書いていない (collectMutex で守る)
		bool idr = false;       // このフレームは IDR (前に SPS・PPS を書く)
	};

	Loader loader;
	Context context;
	Owned<vk::Device> device;
	DeviceChoice choice;
	vk::Queue encodeQueue;
	vk::Queue computeQueue;

	// プロファイル (High, 4:2:0, 8bit)
	vk::VideoEncodeH264ProfileInfoKHR h264Profile;
	vk::VideoProfileInfoKHR profile;
	vk::VideoProfileListInfoKHR profileList;

	Owned<vk::VideoSessionKHR> session;
	std::vector<Owned<vk::DeviceMemory>> sessionMemory;
	Owned<vk::VideoSessionParametersKHR> parameters;
	std::vector<uint8_t> headers; // SPS・PPS (Annex-B)

	std::array<Image, kDpbSlots> dpb;
	std::array<Slot, kInFlight> slots;
	Owned<vk::QueryPool> feedback;

	Owned<vk::CommandPool> computePool;
	Owned<vk::CommandPool> encodePool;
	Owned<vk::DescriptorSetLayout> setLayout;
	Owned<vk::PipelineLayout> pipelineLayout;
	Owned<vk::ShaderModule> shader;
	Owned<vk::Pipeline> pipeline;
	Owned<vk::DescriptorPool> descriptorPool;

	int width = 0, height = 0;          // 読み取った画の大きさ
	uint32_t codedWidth = 0, codedHeight = 0; // エンコードする大きさ (16 の倍数)
	int qp = 28;
	int gopFrames = 120;
	uint32_t qualityLevel = 0;
	bool useConstantQp = true;
	vk::DeviceSize bitstreamSize = 0;

	long long frameIndex = 0;   // 送ったフレームの数
	int framesSinceIdr = 0;
	uint32_t frameNum = 0;      // H.264 の frame_num (IDR で 0)
	uint16_t idrPicId = 0;
	int lastSlot = -1;          // 直前のフレームを書いた DPB の位置
	uint32_t lastFrameNum = 0;
	int32_t lastPoc = 0;
	bool dpbReady = false;      // DPB の画像の並びを使える形にした (最初のエンコードの前)
	bool sessionReset = false;  // 最初のエンコードの前に、セッションを始めに戻す

	std::ofstream out;
	double statsCollect = 0, statsCopy = 0; // 開発用 (TMG_RECORD_STATS): 空きを待つ・写すのにかかった秒

	// 結果を書くスレッド: 送った順に、エンコードが終わるのを待ってファイルに書く (送る側は GPU を待たない)
	std::thread collector;
	std::mutex collectMutex;
	std::condition_variable collectCv;
	std::deque<int> submitted;  // 送った作業場所 (送った順)
	bool closing = false;       // もう送らない (残りを書いたら終わる)
	std::optional<VulkanFailure> collectError; // 結果を書くスレッドの失敗 (無ければ nullopt)

	Impl() {
		context.d = &loader.d;
	}

	~Impl() {
		StopCollector();
		if (device.get()) {
			try { device.get().waitIdle(loader.d); }
			catch (...) {}
		}
		// (Owned が並びの逆の順に後始末する。device は最後)
	}

	void CreateDevice(std::string& reason) {
		auto chosen = ChooseDevice(loader.instance, loader.d, reason);
		if (!chosen) { throw VulkanFailure(reason); }
		choice = *chosen;
		const float priority = 1;
		std::vector<vk::DeviceQueueCreateInfo> queues;
		for (uint32_t family : { choice.encodeFamily, choice.computeFamily }) {
			if (!queues.empty() && queues.front().queueFamilyIndex == family) { continue; }
			vk::DeviceQueueCreateInfo q;
			q.queueFamilyIndex = family;
			q.queueCount = 1;
			q.pQueuePriorities = &priority;
			queues.push_back(q);
		}
		const std::array<const char*, 3> extensions = { VK_KHR_VIDEO_QUEUE_EXTENSION_NAME, VK_KHR_VIDEO_ENCODE_QUEUE_EXTENSION_NAME, VK_KHR_VIDEO_ENCODE_H264_EXTENSION_NAME };
		vk::PhysicalDeviceVulkan13Features features13;
		features13.synchronization2 = VK_TRUE;
		vk::DeviceCreateInfo info;
		info.pNext = &features13;
		info.queueCreateInfoCount = (uint32_t)queues.size();
		info.pQueueCreateInfos = queues.data();
		info.enabledExtensionCount = (uint32_t)extensions.size();
		info.ppEnabledExtensionNames = extensions.data();
		const vk::Device created = choice.gpu.createDevice(info, nullptr, loader.d);
		loader.d.init(created);
		context.device = created;
		context.gpu = choice.gpu;
		device = Owned<vk::Device>(&context, created, [](const Context& x, vk::Device h) { h.destroy(nullptr, *x.d); });
		encodeQueue = created.getQueue(choice.encodeFamily, 0, loader.d);
		computeQueue = created.getQueue(choice.computeFamily, 0, loader.d);
	}

	void SetUpProfile() {
		h264Profile.stdProfileIdc = STD_VIDEO_H264_PROFILE_IDC_HIGH;
		profile.pNext = &h264Profile;
		profile.videoCodecOperation = vk::VideoCodecOperationFlagBitsKHR::eEncodeH264;
		profile.chromaSubsampling = vk::VideoChromaSubsamplingFlagBitsKHR::e420;
		profile.lumaBitDepth = vk::VideoComponentBitDepthFlagBitsKHR::e8;
		profile.chromaBitDepth = vk::VideoComponentBitDepthFlagBitsKHR::e8;
		profileList.profileCount = 1;
		profileList.pProfiles = &profile;
	}

	// NV12 の形式が、エンコードの元・DPB の両方に使えるか
	vk::VideoFormatPropertiesKHR FormatFor(vk::ImageUsageFlags usage) {
		vk::PhysicalDeviceVideoFormatInfoKHR info;
		info.pNext = &profileList;
		info.imageUsage = usage;
		uint32_t count = 0;
		Check(loader.d.vkGetPhysicalDeviceVideoFormatPropertiesKHR(choice.gpu, C_<VkPhysicalDeviceVideoFormatInfoKHR>(info), &count, nullptr), "vkGetPhysicalDeviceVideoFormatPropertiesKHR");
		std::vector<vk::VideoFormatPropertiesKHR> formats(count);
		Check(loader.d.vkGetPhysicalDeviceVideoFormatPropertiesKHR(choice.gpu, C_<VkPhysicalDeviceVideoFormatInfoKHR>(info), &count, C_<VkVideoFormatPropertiesKHR>(formats[0])), "vkGetPhysicalDeviceVideoFormatPropertiesKHR");
		for (const auto& f : formats) {
			if (f.format == vk::Format::eG8B8R82Plane420Unorm) { return f; }
		}
		throw VulkanFailure(TrKey("NV12 の画像をエンコードに使えません"));
	}

	void Start(int w, int h, int fps, int quality, int gop, const std::filesystem::path& output, int requestedQuality) {
		std::string reason;
		CreateDevice(reason);
		SetUpProfile();
		width = w;
		height = h;
		qp = quality;
		gopFrames = (std::max)(1, gop);

		// ---- できること ----
		vk::VideoEncodeH264CapabilitiesKHR h264Caps;
		vk::VideoEncodeCapabilitiesKHR encodeCaps;
		encodeCaps.pNext = &h264Caps;
		vk::VideoCapabilitiesKHR caps;
		caps.pNext = &encodeCaps;
		Check(loader.d.vkGetPhysicalDeviceVideoCapabilitiesKHR(choice.gpu, C_<VkVideoProfileInfoKHR>(profile), C_<VkVideoCapabilitiesKHR>(caps)), "vkGetPhysicalDeviceVideoCapabilitiesKHR");
		const uint32_t granW = (std::max)(16u, caps.pictureAccessGranularity.width);
		const uint32_t granH = (std::max)(16u, caps.pictureAccessGranularity.height);
		codedWidth = AlignUp((uint32_t)w, granW);
		codedHeight = AlignUp((uint32_t)h, granH);
		if (codedWidth > caps.maxCodedExtent.width || codedHeight > caps.maxCodedExtent.height || codedWidth < caps.minCodedExtent.width || codedHeight < caps.minCodedExtent.height) {
			throw VulkanFailure(TrKey("この大きさ ({0}×{1}) はエンコードできません"), { std::to_string(w), std::to_string(h) });
		}
		if (caps.maxDpbSlots < (uint32_t)kDpbSlots || caps.maxActiveReferencePictures < 1) { throw VulkanFailure(TrKey("参照に使える画像が足りません")); }
		useConstantQp = (bool)(encodeCaps.rateControlModes & vk::VideoEncodeRateControlModeFlagBitsKHR::eDisabled);
		qp = std::clamp(qp, h264Caps.minQp, h264Caps.maxQp);
		qualityLevel = (uint32_t)std::clamp(requestedQuality, 0, (int)(std::max)(1u, encodeCaps.maxQualityLevels) - 1);
		const StdVideoH264LevelIdc level = h264Caps.maxLevelIdc < STD_VIDEO_H264_LEVEL_IDC_5_1 ? h264Caps.maxLevelIdc : STD_VIDEO_H264_LEVEL_IDC_5_1;

		const vk::VideoFormatPropertiesKHR srcFormat = FormatFor(vk::ImageUsageFlagBits::eVideoEncodeSrcKHR | vk::ImageUsageFlagBits::eTransferDst);
		const vk::VideoFormatPropertiesKHR dpbFormat = FormatFor(vk::ImageUsageFlagBits::eVideoEncodeDpbKHR);

		// ---- セッション ----
		vk::VideoSessionCreateInfoKHR sessionInfo;
		sessionInfo.queueFamilyIndex = choice.encodeFamily;
		sessionInfo.pVideoProfile = &profile;
		sessionInfo.pictureFormat = vk::Format::eG8B8R82Plane420Unorm;
		sessionInfo.maxCodedExtent = vk::Extent2D(codedWidth, codedHeight);
		sessionInfo.referencePictureFormat = vk::Format::eG8B8R82Plane420Unorm;
		sessionInfo.maxDpbSlots = kDpbSlots;
		sessionInfo.maxActiveReferencePictures = 1;
		sessionInfo.pStdHeaderVersion = &caps.stdHeaderVersion;
		VkVideoSessionKHR rawSession = VK_NULL_HANDLE;
		Check(loader.d.vkCreateVideoSessionKHR(context.device, C_<VkVideoSessionCreateInfoKHR>(sessionInfo), nullptr, &rawSession), "vkCreateVideoSessionKHR");
		session = Owned<vk::VideoSessionKHR>(&context, vk::VideoSessionKHR(rawSession), [](const Context& x, vk::VideoSessionKHR s) { x.d->vkDestroyVideoSessionKHR(x.device, s, nullptr); });
		BindSessionMemory();

		// ---- SPS・PPS ----
		StdVideoH264SequenceParameterSet sps{};
		sps.flags.direct_8x8_inference_flag = 1;
		sps.flags.frame_mbs_only_flag = 1;
		sps.profile_idc = STD_VIDEO_H264_PROFILE_IDC_HIGH;
		sps.level_idc = level;
		sps.chroma_format_idc = STD_VIDEO_H264_CHROMA_FORMAT_IDC_420;
		sps.seq_parameter_set_id = 0;
		sps.log2_max_frame_num_minus4 = 4;          // frame_num は 0〜255
		sps.pic_order_cnt_type = STD_VIDEO_H264_POC_TYPE_2; // 表示の順 = デコードの順 (B フレームは使わない)
		sps.max_num_ref_frames = 1;
		sps.pic_width_in_mbs_minus1 = codedWidth / 16 - 1;
		sps.pic_height_in_map_units_minus1 = codedHeight / 16 - 1;
		if (codedWidth != (uint32_t)w || codedHeight != (uint32_t)h) {
			sps.flags.frame_cropping_flag = 1;
			sps.frame_crop_right_offset = (codedWidth - (uint32_t)w) / 2;   // 4:2:0 は 2 画素単位
			sps.frame_crop_bottom_offset = (codedHeight - (uint32_t)h) / 2;
		}
		StdVideoH264PictureParameterSet pps{};
		pps.flags.entropy_coding_mode_flag = 1; // CABAC
		pps.flags.deblocking_filter_control_present_flag = 1;
		pps.flags.transform_8x8_mode_flag = (h264Caps.stdSyntaxFlags & vk::VideoEncodeH264StdFlagBitsKHR::eTransform8X8ModeFlagSet) ? 1 : 0;
		pps.seq_parameter_set_id = 0;
		pps.pic_parameter_set_id = 0;
		pps.num_ref_idx_l0_default_active_minus1 = 0;
		pps.weighted_bipred_idc = STD_VIDEO_H264_WEIGHTED_BIPRED_IDC_DEFAULT;

		vk::VideoEncodeH264SessionParametersAddInfoKHR add;
		add.stdSPSCount = 1;
		add.pStdSPSs = &sps;
		add.stdPPSCount = 1;
		add.pStdPPSs = &pps;
		vk::VideoEncodeH264SessionParametersCreateInfoKHR h264Params;
		h264Params.maxStdSPSCount = 1;
		h264Params.maxStdPPSCount = 1;
		h264Params.pParametersAddInfo = &add;
		vk::VideoEncodeQualityLevelInfoKHR paramsQuality;
		paramsQuality.qualityLevel = qualityLevel;
		h264Params.pNext = &paramsQuality;
		vk::VideoSessionParametersCreateInfoKHR paramsInfo;
		paramsInfo.pNext = &h264Params;
		paramsInfo.videoSession = session;
		VkVideoSessionParametersKHR rawParams = VK_NULL_HANDLE;
		Check(loader.d.vkCreateVideoSessionParametersKHR(context.device, C_<VkVideoSessionParametersCreateInfoKHR>(paramsInfo), nullptr, &rawParams), "vkCreateVideoSessionParametersKHR");
		parameters = Owned<vk::VideoSessionParametersKHR>(&context, vk::VideoSessionParametersKHR(rawParams),
			[](const Context& x, vk::VideoSessionParametersKHR p) { x.d->vkDestroyVideoSessionParametersKHR(x.device, p, nullptr); });

		// 実際の SPS・PPS のバイト列 (実装が値を変えることがあるので、自分では書かない)
		vk::VideoEncodeH264SessionParametersGetInfoKHR getH264;
		getH264.writeStdSPS = VK_TRUE;
		getH264.writeStdPPS = VK_TRUE;
		vk::VideoEncodeSessionParametersGetInfoKHR getInfo;
		getInfo.pNext = &getH264;
		getInfo.videoSessionParameters = parameters;
		size_t headerSize = 0;
		Check(loader.d.vkGetEncodedVideoSessionParametersKHR(context.device, C_<VkVideoEncodeSessionParametersGetInfoKHR>(getInfo), nullptr, &headerSize, nullptr), "vkGetEncodedVideoSessionParametersKHR");
		headers.resize(headerSize);
		Check(loader.d.vkGetEncodedVideoSessionParametersKHR(context.device, C_<VkVideoEncodeSessionParametersGetInfoKHR>(getInfo), nullptr, &headerSize, headers.data()), "vkGetEncodedVideoSessionParametersKHR");
		headers.resize(headerSize);

		// ---- 画像・バッファ ----
		const std::array<uint32_t, 2> families = { choice.computeFamily, choice.encodeFamily };
		const bool shared = choice.computeFamily != choice.encodeFamily;
		auto imageInfo = [&](const vk::VideoFormatPropertiesKHR& format, vk::ImageUsageFlags usage, bool concurrent) {
			vk::ImageCreateInfo info;
			info.pNext = &profileList;
			info.flags = format.imageCreateFlags;
			info.imageType = format.imageType;
			info.format = format.format;
			info.extent = vk::Extent3D(codedWidth, codedHeight, 1);
			info.mipLevels = 1;
			info.arrayLayers = 1;
			info.samples = vk::SampleCountFlagBits::e1;
			info.tiling = format.imageTiling;
			info.usage = usage;
			info.sharingMode = concurrent ? vk::SharingMode::eConcurrent : vk::SharingMode::eExclusive;
			info.queueFamilyIndexCount = concurrent ? (uint32_t)families.size() : 0;
			info.pQueueFamilyIndices = concurrent ? families.data() : nullptr;
			info.initialLayout = vk::ImageLayout::eUndefined;
			return info;
		};
		for (Image& image : dpb) { image = Image::Make(context, imageInfo(dpbFormat, vk::ImageUsageFlagBits::eVideoEncodeDpbKHR, false)); }

		bitstreamSize = AlignUp((vk::DeviceSize)codedWidth * codedHeight * 3 / 2 + 4096, caps.minBitstreamBufferSizeAlignment);
		const vk::DeviceSize lumaSize = (vk::DeviceSize)codedWidth * codedHeight;
		const auto hostWrite = vk::MemoryPropertyFlagBits::eHostVisible | vk::MemoryPropertyFlagBits::eHostCoherent;
		for (Slot& slot : slots) {
			// シェーダーが CPU 側のメモリを直接読むと PCIe が詰まり、同時に動く NVENC まで遅くなる (エンコード 1 枚 0.77ms → 1ms 超、IDR は 6ms)。
			// コピー (DMA) で GPU のメモリに移してから読む
			slot.upload = Buffer::Make(context, (vk::DeviceSize)w * h * 4, vk::BufferUsageFlagBits::eTransferSrc, hostWrite);
			slot.staging = Buffer::Make(context, (vk::DeviceSize)w * h * 4, vk::BufferUsageFlagBits::eStorageBuffer | vk::BufferUsageFlagBits::eTransferDst, vk::MemoryPropertyFlagBits::eDeviceLocal);
			slot.luma = Buffer::Make(context, lumaSize, vk::BufferUsageFlagBits::eStorageBuffer | vk::BufferUsageFlagBits::eTransferSrc, vk::MemoryPropertyFlagBits::eDeviceLocal);
			slot.chroma = Buffer::Make(context, lumaSize / 2, vk::BufferUsageFlagBits::eStorageBuffer | vk::BufferUsageFlagBits::eTransferSrc, vk::MemoryPropertyFlagBits::eDeviceLocal);
			slot.bitstream = Buffer::Make(context, bitstreamSize, vk::BufferUsageFlagBits::eVideoEncodeDstKHR, hostWrite, &profileList);
			slot.source = Image::Make(context, imageInfo(srcFormat, vk::ImageUsageFlagBits::eVideoEncodeSrcKHR | vk::ImageUsageFlagBits::eTransferDst, shared));
			slot.converted = Owned<vk::Semaphore>(&context, context.device.createSemaphore({}, nullptr, loader.d), [](const Context& x, vk::Semaphore s) { x.device.destroySemaphore(s, nullptr, *x.d); });
			vk::FenceCreateInfo fenceInfo;
			slot.done = Owned<vk::Fence>(&context, context.device.createFence(fenceInfo, nullptr, loader.d), [](const Context& x, vk::Fence f) { x.device.destroyFence(f, nullptr, *x.d); });
		}

		// エンコードした大きさを受け取る
		vk::QueryPoolVideoEncodeFeedbackCreateInfoKHR feedbackInfo;
		feedbackInfo.pNext = &profile;
		feedbackInfo.encodeFeedbackFlags = vk::VideoEncodeFeedbackFlagBitsKHR::eBitstreamBufferOffset | vk::VideoEncodeFeedbackFlagBitsKHR::eBitstreamBytesWritten;
		vk::QueryPoolCreateInfo queryInfo;
		queryInfo.pNext = &feedbackInfo;
		queryInfo.queryType = vk::QueryType::eVideoEncodeFeedbackKHR;
		queryInfo.queryCount = kInFlight;
		feedback = Owned<vk::QueryPool>(&context, context.device.createQueryPool(queryInfo, nullptr, loader.d), [](const Context& x, vk::QueryPool q) { x.device.destroyQueryPool(q, nullptr, *x.d); });

		CreateCompute();
		CreateCommands();

		out.open(output, std::ios::binary);
		if (!out) { throw VulkanFailure(TrKey("出力ファイルを作れませんでした")); }
	}

	void BindSessionMemory() {
		uint32_t count = 0;
		Check(loader.d.vkGetVideoSessionMemoryRequirementsKHR(context.device, session.get(), &count, nullptr), "vkGetVideoSessionMemoryRequirementsKHR");
		std::vector<vk::VideoSessionMemoryRequirementsKHR> reqs(count);
		Check(loader.d.vkGetVideoSessionMemoryRequirementsKHR(context.device, session.get(), &count, C_<VkVideoSessionMemoryRequirementsKHR>(reqs[0])), "vkGetVideoSessionMemoryRequirementsKHR");
		std::vector<vk::BindVideoSessionMemoryInfoKHR> binds;
		for (const auto& req : reqs) {
			vk::MemoryAllocateInfo alloc;
			alloc.allocationSize = req.memoryRequirements.size;
			uint32_t type = 0;
			try { type = context.MemoryType(req.memoryRequirements.memoryTypeBits, vk::MemoryPropertyFlagBits::eDeviceLocal); }
			catch (const VulkanFailure&) { type = context.MemoryType(req.memoryRequirements.memoryTypeBits, {}); }
			alloc.memoryTypeIndex = type;
			sessionMemory.emplace_back(&context, context.device.allocateMemory(alloc, nullptr, loader.d), [](const Context& x, vk::DeviceMemory m) { x.device.freeMemory(m, nullptr, *x.d); });
			vk::BindVideoSessionMemoryInfoKHR bind;
			bind.memoryBindIndex = req.memoryBindIndex;
			bind.memory = sessionMemory.back();
			bind.memoryOffset = 0;
			bind.memorySize = req.memoryRequirements.size;
			binds.push_back(bind);
		}
		Check(loader.d.vkBindVideoSessionMemoryKHR(context.device, session.get(), (uint32_t)binds.size(), C_<VkBindVideoSessionMemoryInfoKHR>(binds[0])), "vkBindVideoSessionMemoryKHR");
	}

	void CreateCompute() {
		std::array<vk::DescriptorSetLayoutBinding, 3> bindings;
		for (uint32_t i = 0; i < bindings.size(); ++i) {
			bindings[i].binding = i;
			bindings[i].descriptorType = vk::DescriptorType::eStorageBuffer;
			bindings[i].descriptorCount = 1;
			bindings[i].stageFlags = vk::ShaderStageFlagBits::eCompute;
		}
		vk::DescriptorSetLayoutCreateInfo layoutInfo;
		layoutInfo.bindingCount = (uint32_t)bindings.size();
		layoutInfo.pBindings = bindings.data();
		setLayout = Owned<vk::DescriptorSetLayout>(&context, context.device.createDescriptorSetLayout(layoutInfo, nullptr, loader.d),
			[](const Context& x, vk::DescriptorSetLayout h) { x.device.destroyDescriptorSetLayout(h, nullptr, *x.d); });
		vk::PushConstantRange push;
		push.stageFlags = vk::ShaderStageFlagBits::eCompute;
		push.size = sizeof(uint32_t) * 4;
		const vk::DescriptorSetLayout layouts[] = { setLayout };
		vk::PipelineLayoutCreateInfo pipelineLayoutInfo;
		pipelineLayoutInfo.setLayoutCount = 1;
		pipelineLayoutInfo.pSetLayouts = layouts;
		pipelineLayoutInfo.pushConstantRangeCount = 1;
		pipelineLayoutInfo.pPushConstantRanges = &push;
		pipelineLayout = Owned<vk::PipelineLayout>(&context, context.device.createPipelineLayout(pipelineLayoutInfo, nullptr, loader.d),
			[](const Context& x, vk::PipelineLayout h) { x.device.destroyPipelineLayout(h, nullptr, *x.d); });
		vk::ShaderModuleCreateInfo shaderInfo;
		shaderInfo.codeSize = sizeof(shaders::RgbToNv12);
		shaderInfo.pCode = shaders::RgbToNv12;
		shader = Owned<vk::ShaderModule>(&context, context.device.createShaderModule(shaderInfo, nullptr, loader.d),
			[](const Context& x, vk::ShaderModule h) { x.device.destroyShaderModule(h, nullptr, *x.d); });
		vk::ComputePipelineCreateInfo pipelineInfo;
		pipelineInfo.stage.stage = vk::ShaderStageFlagBits::eCompute;
		pipelineInfo.stage.module = shader;
		pipelineInfo.stage.pName = "main";
		pipelineInfo.layout = pipelineLayout;
		VkPipeline rawPipeline = VK_NULL_HANDLE;
		Check(loader.d.vkCreateComputePipelines(context.device, VK_NULL_HANDLE, 1, C_<VkComputePipelineCreateInfo>(pipelineInfo), nullptr, &rawPipeline), "vkCreateComputePipelines");
		pipeline = Owned<vk::Pipeline>(&context, vk::Pipeline(rawPipeline), [](const Context& x, vk::Pipeline h) { x.device.destroyPipeline(h, nullptr, *x.d); });

		vk::DescriptorPoolSize poolSize(vk::DescriptorType::eStorageBuffer, 3 * kInFlight);
		vk::DescriptorPoolCreateInfo poolInfo;
		poolInfo.maxSets = kInFlight;
		poolInfo.poolSizeCount = 1;
		poolInfo.pPoolSizes = &poolSize;
		descriptorPool = Owned<vk::DescriptorPool>(&context, context.device.createDescriptorPool(poolInfo, nullptr, loader.d),
			[](const Context& x, vk::DescriptorPool h) { x.device.destroyDescriptorPool(h, nullptr, *x.d); });
		for (Slot& slot : slots) {
			vk::DescriptorSetAllocateInfo alloc;
			alloc.descriptorPool = descriptorPool;
			alloc.descriptorSetCount = 1;
			alloc.pSetLayouts = layouts;
			slot.descriptors = context.device.allocateDescriptorSets(alloc, loader.d).front();
			const std::array<vk::DescriptorBufferInfo, 3> infos = {
				vk::DescriptorBufferInfo(slot.staging.buffer, 0, VK_WHOLE_SIZE),
				vk::DescriptorBufferInfo(slot.luma.buffer, 0, VK_WHOLE_SIZE),
				vk::DescriptorBufferInfo(slot.chroma.buffer, 0, VK_WHOLE_SIZE),
			};
			std::array<vk::WriteDescriptorSet, 3> writes;
			for (uint32_t i = 0; i < writes.size(); ++i) {
				writes[i].dstSet = slot.descriptors;
				writes[i].dstBinding = i;
				writes[i].descriptorCount = 1;
				writes[i].descriptorType = vk::DescriptorType::eStorageBuffer;
				writes[i].pBufferInfo = &infos[i];
			}
			context.device.updateDescriptorSets(writes, {}, loader.d);
		}
	}

	void CreateCommands() {
		auto pool = [&](uint32_t family) {
			vk::CommandPoolCreateInfo info;
			info.flags = vk::CommandPoolCreateFlagBits::eResetCommandBuffer;
			info.queueFamilyIndex = family;
			return Owned<vk::CommandPool>(&context, context.device.createCommandPool(info, nullptr, loader.d),
				[](const Context& x, vk::CommandPool h) { x.device.destroyCommandPool(h, nullptr, *x.d); });
		};
		computePool = pool(choice.computeFamily);
		encodePool = pool(choice.encodeFamily);
		for (Slot& slot : slots) {
			vk::CommandBufferAllocateInfo info;
			info.level = vk::CommandBufferLevel::ePrimary;
			info.commandBufferCount = 1;
			info.commandPool = computePool;
			slot.computeCommands = context.device.allocateCommandBuffers(info, loader.d).front();
			info.commandPool = encodePool;
			slot.encodeCommands = context.device.allocateCommandBuffers(info, loader.d).front();
		}
	}

	// ---- 1 フレーム ----

	void Encode(const PixelView& frame) {
		if (frame.Width() != width || frame.Height() != height) { throw VulkanFailure(TrKey("読み取った画の大きさが、録画の大きさと違います")); }
		const int index = (int)(frameIndex % kInFlight);
		Slot& slot = slots[(size_t)index];
		const auto t0 = std::chrono::steady_clock::now();
		{
			std::unique_lock<std::mutex> lock(collectMutex);
			collectCv.wait(lock, [&] { return !slot.pending || collectError.has_value(); });
			if (collectError) { throw *collectError; }
		}
		const auto t1 = std::chrono::steady_clock::now();

		// 読み取った画を書き込む (1 行の余りは詰める)
		if (!frame.CopyPacked(slot.upload.Bytes())) { throw VulkanFailure(TrKey("読み取った画の大きさが、録画の大きさと違います")); }
		const auto t2 = std::chrono::steady_clock::now();
		statsCollect += std::chrono::duration<double>(t1 - t0).count();
		statsCopy += std::chrono::duration<double>(t2 - t1).count();

		RecordConvert(slot);
		const bool idr = framesSinceIdr == 0;
		RecordEncode(slot, index, idr);
		slot.idr = idr;

		// 送る: 変換 → (セマフォ) → エンコード
		vk::CommandBufferSubmitInfo convertCb(slot.computeCommands);
		vk::SemaphoreSubmitInfo signal(slot.converted, 0, vk::PipelineStageFlagBits2::eAllCommands);
		vk::SubmitInfo2 convertSubmit;
		convertSubmit.commandBufferInfoCount = 1;
		convertSubmit.pCommandBufferInfos = &convertCb;
		convertSubmit.signalSemaphoreInfoCount = 1;
		convertSubmit.pSignalSemaphoreInfos = &signal;
		computeQueue.submit2(convertSubmit, nullptr, loader.d);

		vk::CommandBufferSubmitInfo encodeCb(slot.encodeCommands);
		vk::SemaphoreSubmitInfo wait(slot.converted, 0, vk::PipelineStageFlagBits2::eAllCommands);
		vk::SubmitInfo2 encodeSubmit;
		encodeSubmit.waitSemaphoreInfoCount = 1;
		encodeSubmit.pWaitSemaphoreInfos = &wait;
		encodeSubmit.commandBufferInfoCount = 1;
		encodeSubmit.pCommandBufferInfos = &encodeCb;
		context.device.resetFences(slot.done.get(), loader.d);
		encodeQueue.submit2(encodeSubmit, slot.done, loader.d);
		{
			std::lock_guard<std::mutex> lock(collectMutex);
			slot.pending = true;
			submitted.push_back(index);
		}
		collectCv.notify_all();

		++frameIndex;
		framesSinceIdr = (framesSinceIdr + 1) % gopFrames;
	}

	void RecordConvert(Slot& slot) {
		vk::CommandBuffer cb = slot.computeCommands;
		cb.reset({}, loader.d);
		vk::CommandBufferBeginInfo begin;
		begin.flags = vk::CommandBufferUsageFlagBits::eOneTimeSubmit;
		cb.begin(begin, loader.d);
		// CPU 側 → GPU のメモリ
		const vk::BufferCopy whole(0, 0, (vk::DeviceSize)width * height * 4);
		cb.copyBuffer(slot.upload.buffer, slot.staging.buffer, whole, loader.d);
		vk::MemoryBarrier2 uploaded;
		uploaded.srcStageMask = vk::PipelineStageFlagBits2::eCopy;
		uploaded.srcAccessMask = vk::AccessFlagBits2::eTransferWrite;
		uploaded.dstStageMask = vk::PipelineStageFlagBits2::eComputeShader;
		uploaded.dstAccessMask = vk::AccessFlagBits2::eShaderStorageRead;
		vk::DependencyInfo uploadDep;
		uploadDep.memoryBarrierCount = 1;
		uploadDep.pMemoryBarriers = &uploaded;
		cb.pipelineBarrier2(uploadDep, loader.d);

		cb.bindPipeline(vk::PipelineBindPoint::eCompute, pipeline, loader.d);
		cb.bindDescriptorSets(vk::PipelineBindPoint::eCompute, pipelineLayout, 0, slot.descriptors, {}, loader.d);
		const uint32_t sizes[4] = { (uint32_t)width, (uint32_t)height, codedWidth, codedHeight };
		loader.d.vkCmdPushConstants(cb, pipelineLayout.get(), VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(sizes), sizes);
		cb.dispatch((codedWidth / 4 + 7) / 8, (codedHeight / 2 + 7) / 8, 1, loader.d);

		// シェーダーの書き込み → コピー、画像は「書き込み先」に
		vk::MemoryBarrier2 written;
		written.srcStageMask = vk::PipelineStageFlagBits2::eComputeShader;
		written.srcAccessMask = vk::AccessFlagBits2::eShaderStorageWrite;
		written.dstStageMask = vk::PipelineStageFlagBits2::eCopy;
		written.dstAccessMask = vk::AccessFlagBits2::eTransferRead;
		vk::ImageMemoryBarrier2 toCopy;
		toCopy.srcStageMask = vk::PipelineStageFlagBits2::eNone;
		toCopy.dstStageMask = vk::PipelineStageFlagBits2::eCopy;
		toCopy.dstAccessMask = vk::AccessFlagBits2::eTransferWrite;
		toCopy.oldLayout = vk::ImageLayout::eUndefined;
		toCopy.newLayout = vk::ImageLayout::eTransferDstOptimal;
		toCopy.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		toCopy.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		toCopy.image = slot.source.image;
		toCopy.subresourceRange = vk::ImageSubresourceRange(vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1);
		vk::DependencyInfo dep;
		dep.memoryBarrierCount = 1;
		dep.pMemoryBarriers = &written;
		dep.imageMemoryBarrierCount = 1;
		dep.pImageMemoryBarriers = &toCopy;
		cb.pipelineBarrier2(dep, loader.d);

		std::array<vk::BufferImageCopy, 1> lumaCopy{};
		lumaCopy[0].bufferRowLength = codedWidth;
		lumaCopy[0].bufferImageHeight = codedHeight;
		lumaCopy[0].imageSubresource = vk::ImageSubresourceLayers(vk::ImageAspectFlagBits::ePlane0, 0, 0, 1);
		lumaCopy[0].imageExtent = vk::Extent3D(codedWidth, codedHeight, 1);
		cb.copyBufferToImage(slot.luma.buffer, slot.source.image, vk::ImageLayout::eTransferDstOptimal, lumaCopy, loader.d);
		std::array<vk::BufferImageCopy, 1> chromaCopy{};
		chromaCopy[0].bufferRowLength = codedWidth / 2;
		chromaCopy[0].bufferImageHeight = codedHeight / 2;
		chromaCopy[0].imageSubresource = vk::ImageSubresourceLayers(vk::ImageAspectFlagBits::ePlane1, 0, 0, 1);
		chromaCopy[0].imageExtent = vk::Extent3D(codedWidth / 2, codedHeight / 2, 1);
		cb.copyBufferToImage(slot.chroma.buffer, slot.source.image, vk::ImageLayout::eTransferDstOptimal, chromaCopy, loader.d);
		cb.end(loader.d);
	}

	vk::VideoPictureResourceInfoKHR Picture(vk::ImageView view) const {
		vk::VideoPictureResourceInfoKHR picture;
		picture.codedOffset = vk::Offset2D(0, 0);
		picture.codedExtent = vk::Extent2D(codedWidth, codedHeight);
		picture.baseArrayLayer = 0;
		picture.imageViewBinding = view;
		return picture;
	}

	void RecordEncode(Slot& slot, int index, bool idr) {
		vk::CommandBuffer cb = slot.encodeCommands;
		cb.reset({}, loader.d);
		vk::CommandBufferBeginInfo begin;
		begin.flags = vk::CommandBufferUsageFlagBits::eOneTimeSubmit;
		cb.begin(begin, loader.d);
		cb.resetQueryPool(feedback, (uint32_t)index, 1, loader.d);

		// 元の画像を「エンコードの元」に。DPB は最初だけ並びを決め、あとは前のエンコードの書き込みを待つ
		std::vector<vk::ImageMemoryBarrier2> barriers;
		vk::ImageMemoryBarrier2 toSource;
		toSource.srcStageMask = vk::PipelineStageFlagBits2::eNone;
		toSource.dstStageMask = vk::PipelineStageFlagBits2::eVideoEncodeKHR;
		toSource.dstAccessMask = vk::AccessFlagBits2::eVideoEncodeReadKHR;
		toSource.oldLayout = vk::ImageLayout::eTransferDstOptimal;
		toSource.newLayout = vk::ImageLayout::eVideoEncodeSrcKHR;
		toSource.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		toSource.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
		toSource.image = slot.source.image;
		toSource.subresourceRange = vk::ImageSubresourceRange(vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1);
		barriers.push_back(toSource);
		for (Image& image : dpb) {
			vk::ImageMemoryBarrier2 b;
			b.srcStageMask = dpbReady ? vk::PipelineStageFlagBits2::eVideoEncodeKHR : vk::PipelineStageFlagBits2::eNone;
			b.srcAccessMask = dpbReady ? vk::AccessFlagBits2::eVideoEncodeWriteKHR : vk::AccessFlagBits2::eNone;
			b.dstStageMask = vk::PipelineStageFlagBits2::eVideoEncodeKHR;
			b.dstAccessMask = vk::AccessFlagBits2::eVideoEncodeReadKHR | vk::AccessFlagBits2::eVideoEncodeWriteKHR;
			b.oldLayout = dpbReady ? vk::ImageLayout::eVideoEncodeDpbKHR : vk::ImageLayout::eUndefined;
			b.newLayout = vk::ImageLayout::eVideoEncodeDpbKHR;
			b.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
			b.image = image.image;
			b.subresourceRange = vk::ImageSubresourceRange(vk::ImageAspectFlagBits::eColor, 0, 1, 0, 1);
			barriers.push_back(b);
		}
		dpbReady = true;
		vk::DependencyInfo dep;
		dep.imageMemoryBarrierCount = (uint32_t)barriers.size();
		dep.pImageMemoryBarriers = barriers.data();
		cb.pipelineBarrier2(dep, loader.d);

		// ---- この絵の H.264 の値 ----
		if (idr) {
			frameNum = 0;
			++idrPicId;
		}
		const int setup = lastSlot < 0 ? 0 : 1 - lastSlot; // 書く DPB の位置 (直前と違う方)
		const int32_t poc = (int32_t)(2 * frameNum);

		StdVideoEncodeH264ReferenceListsInfo refLists{};
		refLists.num_ref_idx_l0_active_minus1 = 0;
		std::fill(std::begin(refLists.RefPicList0), std::end(refLists.RefPicList0), kNoReference);
		std::fill(std::begin(refLists.RefPicList1), std::end(refLists.RefPicList1), kNoReference);
		if (!idr) { refLists.RefPicList0[0] = (uint8_t)lastSlot; }

		StdVideoEncodeH264PictureInfo pictureStd{};
		pictureStd.flags.IdrPicFlag = idr ? 1 : 0;
		pictureStd.flags.is_reference = 1;
		pictureStd.seq_parameter_set_id = 0;
		pictureStd.pic_parameter_set_id = 0;
		pictureStd.idr_pic_id = idrPicId;
		pictureStd.primary_pic_type = idr ? STD_VIDEO_H264_PICTURE_TYPE_IDR : STD_VIDEO_H264_PICTURE_TYPE_P;
		pictureStd.frame_num = frameNum;
		pictureStd.PicOrderCnt = poc;
		pictureStd.pRefLists = &refLists;

		StdVideoEncodeH264SliceHeader sliceStd{};
		sliceStd.slice_type = idr ? STD_VIDEO_H264_SLICE_TYPE_I : STD_VIDEO_H264_SLICE_TYPE_P;
		sliceStd.cabac_init_idc = STD_VIDEO_H264_CABAC_INIT_IDC_0;
		sliceStd.disable_deblocking_filter_idc = STD_VIDEO_H264_DISABLE_DEBLOCKING_FILTER_IDC_DISABLED; // (0: デブロッキングを使う)
		vk::VideoEncodeH264NaluSliceInfoKHR slice;
		slice.constantQp = useConstantQp ? qp : 0;
		slice.pStdSliceHeader = &sliceStd;
		vk::VideoEncodeH264PictureInfoKHR pictureInfo;
		pictureInfo.naluSliceEntryCount = 1;
		pictureInfo.pNaluSliceEntries = &slice;
		pictureInfo.pStdPictureInfo = &pictureStd;

		// 参照の情報 (書く絵と、参照する直前の絵)
		StdVideoEncodeH264ReferenceInfo setupRefStd{};
		setupRefStd.primary_pic_type = pictureStd.primary_pic_type;
		setupRefStd.FrameNum = frameNum;
		setupRefStd.PicOrderCnt = poc;
		StdVideoEncodeH264ReferenceInfo lastRefStd{};
		lastRefStd.primary_pic_type = STD_VIDEO_H264_PICTURE_TYPE_P;
		lastRefStd.FrameNum = lastFrameNum;
		lastRefStd.PicOrderCnt = lastPoc;
		vk::VideoEncodeH264DpbSlotInfoKHR setupDpb;
		setupDpb.pStdReferenceInfo = &setupRefStd;
		vk::VideoEncodeH264DpbSlotInfoKHR lastDpb;
		lastDpb.pStdReferenceInfo = &lastRefStd;

		const vk::VideoPictureResourceInfoKHR setupPicture = Picture(dpb[(size_t)setup].view);
		const vk::VideoPictureResourceInfoKHR lastPicture = Picture(dpb[(size_t)(lastSlot < 0 ? 0 : lastSlot)].view);
		const vk::VideoPictureResourceInfoKHR sourcePicture = Picture(slot.source.view);

		vk::VideoReferenceSlotInfoKHR setupSlot;
		setupSlot.pNext = &setupDpb;
		setupSlot.slotIndex = setup;
		setupSlot.pPictureResource = &setupPicture;
		vk::VideoReferenceSlotInfoKHR lastRef;
		lastRef.pNext = &lastDpb;
		lastRef.slotIndex = lastSlot;
		lastRef.pPictureResource = &lastPicture;

		// 始める: 使う DPB を並べる (書く方はまだ有効でないので -1)
		std::vector<vk::VideoReferenceSlotInfoKHR> bound;
		if (!idr) { bound.push_back(lastRef); }
		vk::VideoReferenceSlotInfoKHR setupBound = setupSlot;
		setupBound.slotIndex = -1;
		bound.push_back(setupBound);
		// レート制御: QP 一定 (できなければ実装の既定)。最初のエンコードで設定し、その後は始めるたびに同じものを渡す
		vk::VideoEncodeRateControlInfoKHR rate;
		rate.rateControlMode = useConstantQp ? vk::VideoEncodeRateControlModeFlagBitsKHR::eDisabled : vk::VideoEncodeRateControlModeFlagBitsKHR::eDefault;
		vk::VideoBeginCodingInfoKHR beginCoding;
		beginCoding.pNext = sessionReset ? &rate : nullptr;
		beginCoding.videoSession = session;
		beginCoding.videoSessionParameters = parameters;
		beginCoding.referenceSlotCount = (uint32_t)bound.size();
		beginCoding.pReferenceSlots = bound.data();
		loader.d.vkCmdBeginVideoCodingKHR(cb, C_<VkVideoBeginCodingInfoKHR>(beginCoding));

		if (!sessionReset) {
			// 最初だけ: セッションを始めに戻し、レート制御を設定する
			vk::VideoCodingControlInfoKHR control;
			control.pNext = &rate;
			vk::VideoEncodeQualityLevelInfoKHR controlQuality;
			controlQuality.qualityLevel = qualityLevel;
			rate.pNext = &controlQuality;
			control.flags = vk::VideoCodingControlFlagBitsKHR::eReset | vk::VideoCodingControlFlagBitsKHR::eEncodeRateControl | vk::VideoCodingControlFlagBitsKHR::eEncodeQualityLevel;
			loader.d.vkCmdControlVideoCodingKHR(cb, C_<VkVideoCodingControlInfoKHR>(control));
			sessionReset = true;
		}

		cb.beginQuery(feedback, (uint32_t)index, {}, loader.d);
		vk::VideoEncodeInfoKHR encode;
		encode.pNext = &pictureInfo;
		encode.dstBuffer = slot.bitstream.buffer;
		encode.dstBufferOffset = 0;
		encode.dstBufferRange = bitstreamSize;
		encode.srcPictureResource = sourcePicture;
		encode.pSetupReferenceSlot = &setupSlot;
		encode.referenceSlotCount = idr ? 0 : 1;
		encode.pReferenceSlots = idr ? nullptr : &lastRef;
		loader.d.vkCmdEncodeVideoKHR(cb, C_<VkVideoEncodeInfoKHR>(encode));
		cb.endQuery(feedback, (uint32_t)index, loader.d);

		vk::VideoEndCodingInfoKHR endCoding;
		loader.d.vkCmdEndVideoCodingKHR(cb, C_<VkVideoEndCodingInfoKHR>(endCoding));
		cb.end(loader.d);

		lastSlot = setup;
		lastFrameNum = frameNum;
		lastPoc = poc;
		frameNum = (frameNum + 1) % 256;
	}

	// 作業場所 index のエンコードが終わるのを待って、結果をファイルに書く (結果を書くスレッド)
	void Collect(int index) {
		Slot& slot = slots[(size_t)index];
		if (context.device.waitForFences(slot.done.get(), VK_TRUE, UINT64_MAX, loader.d) != vk::Result::eSuccess) { throw VulkanFailure(TrKey("エンコードを待てませんでした")); }
		uint32_t result[2] = {};
		Check(loader.d.vkGetQueryPoolResults(context.device, feedback.get(), (uint32_t)index, 1, sizeof(result), result, sizeof(result), VK_QUERY_RESULT_WAIT_BIT),
			"vkGetQueryPoolResults");
		if (slot.idr) { out.write(reinterpret_cast<const char*>(headers.data()), (std::streamsize)headers.size()); }
		const auto* bytes = static_cast<const char*>(slot.bitstream.mapped);
		out.write(bytes + result[0], result[1]);
		if (!out) { throw VulkanFailure(TrKey("出力ファイルに書けませんでした")); }
	}

	void CollectWork() {
		for (;;) {
			int index = 0;
			{
				std::unique_lock<std::mutex> lock(collectMutex);
				collectCv.wait(lock, [&] { return !submitted.empty() || closing; });
				if (submitted.empty()) { return; }
				index = submitted.front();
			}
			try { Collect(index); }
			catch (const std::exception& e) {
				{
					std::lock_guard<std::mutex> lock(collectMutex);
					collectError = AsFailure(e);
					submitted.clear();
				}
				collectCv.notify_all();
				return;
			}
			{
				std::lock_guard<std::mutex> lock(collectMutex);
				submitted.pop_front();
				slots[(size_t)index].pending = false;
			}
			collectCv.notify_all();
		}
	}

	void StartCollector() {
		collector = std::thread([this] { CollectWork(); });
	}

	// 送ったものを全部書き終えるまで待って、結果を書くスレッドを終わらせる
	void StopCollector() {
		if (!collector.joinable()) { return; }
		{
			std::lock_guard<std::mutex> lock(collectMutex);
			closing = true;
		}
		collectCv.notify_all();
		collector.join();
	}
};

// ============================================================

VulkanVideoEncoder::VulkanVideoEncoder(const Localization& lang) : lang_(lang) {}
VulkanVideoEncoder::~VulkanVideoEncoder() = default;

bool VulkanVideoEncoder::Available(std::string* reason) {
	try {
		Loader loader;
		std::string why;
		if (!ChooseDevice(loader.instance, loader.d, why)) {
			if (reason != nullptr) { *reason = why; }
			return false;
		}
		return true;
	}
	catch (const std::exception& e) {
		if (reason != nullptr) { *reason = std::string("Vulkan を使えません (") + e.what() + ")"; }
		return false;
	}
}

bool VulkanVideoEncoder::Start(int width, int height, int fps, int qp, int gopFrames, const std::filesystem::path& output, std::string& error, int qualityLevel) {
	(void)fps;
	try {
		impl_ = std::make_unique<Impl>();
		impl_->Start(width, height, fps, qp, gopFrames, output, qualityLevel);
		impl_->StartCollector();
		return true;
	}
	catch (const std::exception& e) {
		impl_.reset();
		error = lang_.Format("Vulkan Video のエンコードを始められませんでした: {0}", Describe(e, lang_));
		error_ = error;
		return false;
	}
}

bool VulkanVideoEncoder::WriteFrame(const PixelView& frame) {
	if (!impl_) { return false; }
	try {
		impl_->Encode(frame);
		return true;
	}
	catch (const std::exception& e) {
		error_ = lang_.Format("Vulkan Video のエンコードに失敗しました: {0}", Describe(e, lang_));
		return false;
	}
}

bool VulkanVideoEncoder::Finish(std::string& error) {
	if (!impl_) {
		error = error_.empty() ? lang_.Tr("Vulkan Video のエンコードを始めていません") : error_;
		return false;
	}
	try {
		impl_->StopCollector();
		if (impl_->collectError) { throw *impl_->collectError; }
		if (std::getenv("TMG_RECORD_STATS") != nullptr && impl_->frameIndex > 0) {
			std::fprintf(stderr, "[vulkan stats] us/frame: wait free slot %.1f, copy to upload %.1f\n", impl_->statsCollect * 1e6 / impl_->frameIndex, impl_->statsCopy * 1e6 / impl_->frameIndex);
		}
		impl_->out.close();
		impl_.reset();
		return true;
	}
	catch (const std::exception& e) {
		impl_.reset();
		error = lang_.Format("Vulkan Video のエンコードを終えられませんでした: {0}", Describe(e, lang_));
		return false;
	}
}

} // namespace tmg

#endif
