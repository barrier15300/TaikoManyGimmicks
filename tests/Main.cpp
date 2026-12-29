#include "Suites.h"
#if _WIN32
#include <windows.h>
#endif

// 部品の試験 (画面・音・譜面のフォルダを使わない)。全部同じなら 0、違うものがあれば 1 で終わる。
// 引数に組の名前を渡すと、その組だけを動かす (tmg_tests Chart)
namespace {

using namespace tmg::tests;

class Suite {
public:
	std::string_view name;
	void (*run)(TestRun&);
};
constexpr Suite kSuites[] = {
	{ "Util", &UtilTests::Run },
	{ "Chart", &ChartTests::Run },
	{ "Convert", &ConvertTests::Run },
	{ "Play", &PlayTests::Run },
	{ "Editor", &EditorTests::Run },
};

// 結果の文 (UTF-8) が読めるように、動いている間だけコンソールの文字コードを UTF-8 にする
class Utf8Console {
public:
#if _WIN32
	Utf8Console() : before_(GetConsoleOutputCP()) { SetConsoleOutputCP(CP_UTF8); }
	~Utf8Console() { SetConsoleOutputCP(before_); }

private:
	unsigned int before_;
#else
	Utf8Console() {}
#endif
};

} // namespace

int main(int argc, char** argv) {
	const Utf8Console console;
	int failures = 0, ran = 0;
	for (const Suite& suite : kSuites) {
		if (argc > 1 && std::none_of(argv + 1, argv + argc, [&](const char* name) { return suite.name == name; })) { continue; }
		TestRun run;
		suite.run(run);
		std::printf("%-8s %d 件を確かめて、違うもの %d 件\n", std::string(suite.name).c_str(), run.Checks(), run.Failures());
		failures += run.Failures();
		++ran;
	}
	if (ran == 0) { std::printf("その名前の組はありません\n"); }
	return failures == 0 && ran > 0 ? 0 : 1;
}
