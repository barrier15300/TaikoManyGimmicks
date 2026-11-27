// SDL3 のラッパー: 本体のログ (ファイルと標準エラー) と、落ちたときの記録
#include "Sdl/System.h"
#include "Sdl/Internal.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <share.h>
#endif

#include <cstdio>
#include <ctime>
#include <exception>
#include <format>
#include <iostream>
#include <mutex>

namespace tmg::sdl {
namespace {

// これより多くの行は書かない (同じ知らせが毎フレーム出ても、ファイルが大きくなり続けないように)
constexpr int kMaxLines = 20000;
// 落ちたときに書く、呼び出し元の数
constexpr int kMaxFrames = 24;

// ログの書き先 (1 つだけ。どのスレッドからでも書ける)
class LogState {
public:
	std::mutex mutex;
	std::FILE* file = nullptr;
	int lines = 0;
};

LogState& State() {
	static LogState state;
	return state;
}

// 今の時刻 ("2026-11-27 12:34:56.789")
std::string Stamp() {
	const auto now = std::chrono::system_clock::now();
	const std::time_t seconds = std::chrono::system_clock::to_time_t(now);
	const int ms = (int)(std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count() % 1000);
	std::tm local{};
#ifdef _WIN32
	localtime_s(&local, &seconds);
#else
	localtime_r(&seconds, &local);
#endif
	return std::format("{:04}-{:02}-{:02} {:02}:{:02}:{:02}.{:03}", local.tm_year + 1900, local.tm_mon + 1, local.tm_mday, local.tm_hour, local.tm_min, local.tm_sec, ms);
}

// ファイルに 1 つの知らせを書く (2 行目からは字下げする)。state.mutex を持っているときに呼ぶ
void WriteToFile(LogState& state, std::string_view message) {
	if (state.file == nullptr || state.lines > kMaxLines) { return; }
	std::string text = Stamp() + "  ";
	for (const char c : message) {
		if (c == '\r') { continue; }
		text += c;
		if (c == '\n') { text += "    "; }
	}
	text += '\n';
	state.lines += 1 + (int)std::count(message.begin(), message.end(), '\n');
	if (state.lines > kMaxLines) { text += "(...)\n"; }
	std::fwrite(text.data(), 1, text.size(), state.file);
	std::fflush(state.file); // (落ちても残るように、1 つずつ書き出す)
}

#ifdef _WIN32
// アドレスを "モジュール名+0x位置" にする (実行ファイルと .map・.pdb から、どの関数かを調べられる)
std::string DescribeAddress(const void* address) {
	HMODULE module = nullptr;
	wchar_t path[MAX_PATH] = L"";
	if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, (LPCWSTR)address, &module) && module != nullptr
		&& GetModuleFileNameW(module, path, MAX_PATH) > 0) {
		const std::filesystem::path name = std::filesystem::path(path).filename();
		return std::format("{}+0x{:X}", Utf8FromPath(name), (std::uintptr_t)address - (std::uintptr_t)module);
	}
	return std::format("0x{:X}", (std::uintptr_t)address);
}

// 処理されなかった例外 (アクセス違反など): 例外の番号・場所・呼び出し元をログに書いてから、いつもどおり落とす
LONG WINAPI OnUnhandledException(EXCEPTION_POINTERS* info) {
	LogState& state = State();
	// (ログを書いている途中で落ちたのなら、待たずにあきらめる)
	const std::unique_lock<std::mutex> lock(state.mutex, std::try_to_lock);
	if (lock.owns_lock() && info != nullptr && info->ExceptionRecord != nullptr) {
		const EXCEPTION_RECORD& record = *info->ExceptionRecord;
		std::string text = std::format("crash: exception 0x{:08X} at {}", (unsigned)record.ExceptionCode, DescribeAddress(record.ExceptionAddress));
		if (record.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && record.NumberParameters >= 2) {
			text += std::format(" ({} address 0x{:X})", record.ExceptionInformation[0] == 0 ? "reading" : "writing", (std::uintptr_t)record.ExceptionInformation[1]);
		}
		void* frames[kMaxFrames]{};
		const USHORT count = CaptureStackBackTrace(0, kMaxFrames, frames, nullptr);
		for (USHORT i = 0; i < count; ++i) { text += "\nfrom " + DescribeAddress(frames[i]); }
		std::cerr << "[TMG] " << text << '\n';
		WriteToFile(state, text);
	}
	return EXCEPTION_CONTINUE_SEARCH;
}
#endif

// 受け取られなかった C++ の例外: 中身をログに書いてから終わる
[[noreturn]] void OnTerminate() {
	std::string text = "terminate";
	if (const std::exception_ptr error = std::current_exception()) {
		try { std::rethrow_exception(error); }
		catch (const std::exception& e) { text += std::string(": ") + e.what(); }
		catch (...) { text += ": unknown exception"; }
	}
	Log(text);
	std::abort();
}

} // namespace

void Log(std::string_view message) {
	LogState& state = State();
	const std::lock_guard<std::mutex> lock(state.mutex);
	std::cerr << "[TMG] " << message << '\n';
	WriteToFile(state, message);
}

} // namespace tmg::sdl

namespace tmg::sys {

using namespace tmg::sdl;

void OpenLog(const std::string& path) {
	LogState& state = State();
	{
		const std::lock_guard<std::mutex> lock(state.mutex);
		if (state.file != nullptr) { return; }
		// 前の回のログを 1 つだけ残す (落ちた後に起動し直しても、落ちたときのログを見られる)
		const std::filesystem::path file = PathFromUtf8(path);
		std::filesystem::path previous = file;
		previous.replace_extension(L".prev" + file.extension().wstring());
		std::error_code error;
		std::filesystem::rename(file, previous, error);
#ifdef _WIN32
		state.file = _wfsopen(file.c_str(), L"wb", _SH_DENYWR); // (動かしている間も、ほかのソフトで読める)
#else
		state.file = std::fopen(file.c_str(), "wb");
#endif
		state.lines = 0;
	}
#ifdef _WIN32
	SetUnhandledExceptionFilter(OnUnhandledException);
#endif
	std::set_terminate(OnTerminate);
}

void CloseLog() {
	LogState& state = State();
	const std::lock_guard<std::mutex> lock(state.mutex);
	if (state.file != nullptr) { std::fclose(state.file); }
	state.file = nullptr;
}

void Log(std::string_view message) { sdl::Log(message); }

} // namespace tmg::sys
