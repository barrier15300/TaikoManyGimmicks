#pragma once
// プリコンパイルヘッダー (CMakeLists.txt の target_precompile_headers)。
// どのソースも Platform.h を通して標準ライブラリと windows.h を読むので、それを 1 回コンパイルして使い回す。
// ゲームのヘッダー・SDL はここに入れない (書き換えるたびに全部を作り直すことになる)。
// ここに書いたヘッダーは、各ソースの #include より前に読まれる。各ソースは今までどおり、使うヘッダーを自分で #include しておく。

#include <algorithm>
#include <array>
#include <atomic>
#include <cfloat>
#include <chrono>
#include <climits>
#include <cmath>
#include <complex>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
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
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

// windows.h は、前に決めておくマクロ (NOMINMAX) を、ほかのソースと同じにするために、PlatformBase.h から読む
#ifdef _WIN32
#include "PlatformBase.h"
#endif
