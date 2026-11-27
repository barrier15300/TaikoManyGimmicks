#pragma once
#include <chrono>
#include <cstdio>
#include <cstdlib>

namespace tmg {

// 1 回ごとの重さを測る (TMG_EDITOR_PROFILE=ファイル のときだけ。この中にいた時間を "once 名前=ミリ秒" で書き足す)
class ProfileScope {
public:
	explicit ProfileScope(const char* name) : name_(name), path_(std::getenv("TMG_EDITOR_PROFILE")), start_(std::chrono::steady_clock::now()) {}
	~ProfileScope() {
		if (path_ == nullptr) { return; }
		if (FILE* file = std::fopen(path_, "a")) {
			std::fprintf(file, "once %s=%.3f\n", name_, std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start_).count());
			std::fclose(file);
		}
	}
	ProfileScope(const ProfileScope&) = delete;
	ProfileScope& operator=(const ProfileScope&) = delete;

private:
	const char* name_;
	const char* path_;
	std::chrono::steady_clock::time_point start_;
};

} // namespace tmg
