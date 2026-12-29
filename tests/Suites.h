#pragma once
#include "Test.h"

namespace tmg::tests {

// 試験の組 (足したら、Main.cpp の一覧にも足す)

// 数・文字列・文字コード・数式など (src/Util)
class UtilTests {
public:
	static void Run(TestRun& run);
};

// 譜面の読み込み (src/Chart)
class ChartTests {
public:
	static void Run(TestRun& run);
};

// .tja から .tmg への変換 (src/Chart の PlainTjaConverter・TjaToTmgConverter)
class ConvertTests {
public:
	static void Run(TestRun& run);
};

// 時刻を過ぎると効く命令 (src/Play の EffectList)
class PlayTests {
public:
	static void Run(TestRun& run);
};

// 譜面エディターの、文の書き換え (src/Editor)
class EditorTests {
public:
	static void Run(TestRun& run);
};

} // namespace tmg::tests
