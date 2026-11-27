#pragma once
// プロジェクト全体で使う外部ヘッダをまとめたもの。
// 旧 System/include.h に相当するが、`using namespace std;` はしない。

#ifdef _WIN32
// Windows の min / max のマクロは使わない
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

// SDL3 のラッパー (描画・文字・入力・音・ウィンドウ)
#include "Sdl/Audio.h"
#include "Sdl/Font.h"
#include "Sdl/Graphics.h"
#include "Sdl/Input.h"
#include "Sdl/System.h"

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
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>
