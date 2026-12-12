#include "Script/ShaderCompiler.h"
#include "Sdl/System.h"
#include "Util/ChildProcess.h"
#include "Util/Encoding.h"
#include "Util/ExternalTools.h"
#include "Util/Text.h"
#include <condition_variable>
#include <fstream>
#include <mutex>
#include <thread>

namespace tmg {

namespace {

// 変換にかける時間の上限 (DXC が返事をしないときに止める)
constexpr auto kCompileTimeout = std::chrono::seconds(30);
// エラーの文に残す DXC の出力の長さ
constexpr size_t kMaxOutput = 4000;
// 変換の仕方 (変えたら、ここの文も変えて、前に変換したものを使わないようにする)
constexpr std::string_view kCompileVersion = "dxc 1.10.2611 ps_6_0 main";

bool ReadFile(const std::filesystem::path& path, std::string& text) {
	std::ifstream file(path, std::ios::binary);
	if (!file) { return false; }
	text.assign(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
	return true;
}

// 64 bit の FNV-1a (キャッシュの名前。どの環境でも同じ値になるように、std::hash は使わない)
std::uint64_t Hash(std::uint64_t hash, std::string_view data) {
	for (const unsigned char c : data) {
		hash ^= c;
		hash *= 1099511628211ull;
	}
	return hash;
}

// 変換したものの名前: 変換の仕方と、HLSL と同じフォルダの .hlsl・.hlsli・.h の名前と中身 (#include するもの) から作る
// (頂点シェーダーは種類も混ぜる。ピクセルシェーダーの名前は、種類を足す前と同じ)
std::string CacheName(const std::filesystem::path& hlsl, std::string_view extension, ShaderCompiler::Stage stage) {
	std::uint64_t hash = 14695981039346656037ull;
	hash = Hash(hash, kCompileVersion);
	hash = Hash(hash, extension);
	if (stage == ShaderCompiler::Stage::Vertex) { hash = Hash(hash, "\n#stage vs_6_0\n"); }
	std::string text;
	if (ReadFile(hlsl, text)) { hash = Hash(Hash(hash, "\n#main\n"), text); }
	std::vector<std::filesystem::path> siblings;
	std::error_code error;
	for (std::filesystem::directory_iterator it(hlsl.parent_path().empty() ? "." : hlsl.parent_path(), error), end; !error && it != end; it.increment(error)) {
		const std::string ext = Text::ToLower(Encoding::FromPath(it->path().extension()));
		if (ext == ".hlsl" || ext == ".hlsli" || ext == ".h") { siblings.push_back(it->path()); }
	}
	std::sort(siblings.begin(), siblings.end());
	for (const std::filesystem::path& sibling : siblings) {
		if (!ReadFile(sibling, text)) { continue; }
		hash = Hash(Hash(Hash(hash, "\n#file "), Encoding::FromPath(sibling.filename())), "\n");
		hash = Hash(hash, text);
	}
	return std::format("{:016x}", hash);
}

// DXC で hlsl を output へ変換する。できなければ false (error に理由)
bool Compile(const std::filesystem::path& hlsl, const std::filesystem::path& output, bool spirv, ShaderCompiler::Stage stage, std::string& error) {
	std::error_code fsError;
	// (ゲームと一緒に配る DXC。ゲームのフォルダの tools/dxc)
	const std::filesystem::path dxc = std::filesystem::absolute(ExternalTools::Dxc(), fsError);
	if (fsError || !std::filesystem::is_regular_file(dxc, fsError)) {
		error = "DXC (" + Encoding::FromPath(ExternalTools::Dxc()) + ") が見つかりません (ゲームと一緒に配っている tools フォルダを、exe の隣に置いてください)";
		return false;
	}
#ifndef _WIN32
	// (Windows で作った zip から展開すると、実行できる印が無い。付けてから起動する)
	namespace fs = std::filesystem;
	if ((fs::status(dxc, fsError).permissions() & fs::perms::owner_exec) == fs::perms::none) {
		fs::permissions(dxc, fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec, fs::perm_options::add, fsError);
	}
#endif
	ChildProcess::Arguments args = { Encoding::FromPath(dxc), "-nologo", "-T", stage == ShaderCompiler::Stage::Vertex ? "vs_6_0" : "ps_6_0", "-E", "main" };
	if (spirv) { args.insert(args.end(), { "-spirv", "-fspv-target-env=vulkan1.0" }); }
	else { args.push_back("-Wno-ignored-attributes"); }
	args.insert(args.end(), { "-Fo", Encoding::FromPath(output), Encoding::FromPath(hlsl) });
	ChildProcess process;
	if (!process.Start(args)) {
		error = "DXC を起動できません: " + Encoding::FromPath(dxc);
		return false;
	}
	// (返事が無ければ止める)
	std::mutex mutex;
	std::condition_variable signal;
	bool finished = false;
	std::thread watchdog([&] {
		std::unique_lock<std::mutex> lock(mutex);
		if (!signal.wait_for(lock, kCompileTimeout, [&] { return finished; })) { process.Terminate(); }
	});
	std::string messages, line;
	while (process.ReadLine(line)) {
		if (messages.size() < kMaxOutput) { messages += line + "\n"; }
	}
	const unsigned long code = process.Wait();
	{
		std::lock_guard<std::mutex> lock(mutex);
		finished = true;
	}
	signal.notify_all();
	watchdog.join();
	if (code != 0 || !std::filesystem::is_regular_file(output, fsError)) {
		std::filesystem::remove(output, fsError);
		error = Text::Trim(messages);
		if (error.empty()) { error = "DXC が失敗しました (終了コード " + std::to_string(code) + ")"; }
		return false;
	}
	return true;
}

} // namespace

std::optional<std::string> ShaderCompiler::Prepare(const std::string& path, std::string& error, Stage stage) {
	const std::string extension = gfx::EffectShader::FileExtension();
	const std::filesystem::path hlsl = Encoding::ToPath(path + ".hlsl");
	const std::filesystem::path prebuilt = Encoding::ToPath(path + extension);
	std::error_code fsError;
	if (!std::filesystem::is_regular_file(hlsl, fsError)) { return path; }
	const bool hasPrebuilt = std::filesystem::is_regular_file(prebuilt, fsError);
	if (hasPrebuilt) {
		const auto builtTime = std::filesystem::last_write_time(prebuilt, fsError);
		const auto sourceTime = std::filesystem::last_write_time(hlsl, fsError);
		if (!fsError && builtTime >= sourceTime) { return path; }
	}
	const std::filesystem::path folder = std::filesystem::path("Cache") / "Shaders";
	const std::filesystem::path cached = folder / Encoding::ToPath(CacheName(hlsl, extension, stage));
	const std::string cachedPath = Encoding::FromPath(cached);
	std::filesystem::path cachedFile = cached;
	cachedFile += Encoding::ToPath(extension);
	if (std::filesystem::is_regular_file(cachedFile, fsError)) { return cachedPath; }
	std::filesystem::create_directories(folder, fsError);
	std::string problem;
	if (Compile(hlsl, cachedFile, extension == ".spv", stage, problem)) {
		sys::Log("shader: " + path + ".hlsl → " + Encoding::FromPath(cachedFile));
		return cachedPath;
	}
	sys::Log("shader: " + path + ".hlsl: " + problem);
	if (hasPrebuilt) { return path; } // (古いが、前もって変換したものを使う)
	error = path + ".hlsl: " + problem;
	return std::nullopt;
}

} // namespace tmg
