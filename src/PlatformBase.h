#pragma once
// プロジェクト全体で使う、標準ライブラリと OS のヘッダをまとめたもの (SDL のラッパーは入れない)。
// SDL を使わないライブラリ (src/Util。CMake の tmg_util) はこれを読む。ほかのところは Platform.h (これと SDL のラッパー) を読む。

#ifdef _WIN32
// Windows の min / max のマクロは使わない
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <cfloat>
#include <climits>
#include <cmath>
#include <complex>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>
#include <functional>
#include <iomanip>
#include <limits>
#include <map>
#include <memory>
#include <mutex>
#include <numbers>
#include <optional>
#include <random>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>
