#pragma once
#include "Platform.h"
#include <cstdio>
#include <source_location>

namespace tmg::tests {

// 部品の試験の土台: 確かめた数と、違ったものを数えて、違ったところを標準出力に書く
class TestRun {
public:
	// 試験の名前 (違ったときに、どの試験かを書く)
	void Begin(std::string_view name) { name_ = name; }

	bool Check(bool ok, std::string_view what, std::source_location at = std::source_location::current()) {
		++checks_;
		if (!ok) { Fail(what, at); }
		return ok;
	}
	// 値が同じか (違えば、両方の値を書く)
	template<class A, class B>
	bool Equal(const A& got, const B& want, std::string_view what, std::source_location at = std::source_location::current()) {
		++checks_;
		if (got == want) { return true; }
		Fail(std::format("{}: {} のはずが {}", what, want, got), at);
		return false;
	}
	bool Near(double got, double want, std::string_view what, double tolerance = 1e-9, std::source_location at = std::source_location::current()) {
		++checks_;
		if (std::abs(got - want) <= tolerance) { return true; }
		Fail(std::format("{}: {} のはずが {}", what, want, got), at);
		return false;
	}
	// f が例外 E を投げるか
	template<class E, class F>
	bool Throws(F&& f, std::string_view what, std::source_location at = std::source_location::current()) {
		++checks_;
		try { f(); }
		catch (const E&) { return true; }
		Fail(std::format("{}: 例外を投げるはず", what), at);
		return false;
	}

	int Checks() const { return checks_; }
	int Failures() const { return failures_; }

private:
	void Fail(std::string_view what, const std::source_location& at) {
		++failures_;
		const std::string_view file = at.file_name();
		std::printf("%s(%u): [%s] %s\n", std::string(file.substr(file.find_last_of("/\\") + 1)).c_str(), (unsigned int)at.line(), name_.c_str(), std::string(what).c_str());
	}

	std::string name_;
	int checks_ = 0;
	int failures_ = 0;
};

} // namespace tmg::tests
