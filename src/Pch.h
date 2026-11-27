#pragma once
// プリコンパイルヘッダー (CMakeLists.txt の target_precompile_headers)。
// どのソースも Platform.h を通して標準ライブラリを多く読むので、標準ライブラリのヘッダーだけを 1 回コンパイルして使い回す。
// ゲームのヘッダー・windows.h・SDL はここに入れない (書き換えるたびに全部を作り直すことになる。windows.h はマクロが多い)。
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
