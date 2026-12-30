# TaikoManyGimmicks のビルド (Windows・Linux 共通。DxLib を使う古い版は Legacy/TaikoManyGimmicks.vcxproj)
#
# 描画・入力・音は src/Sdl/ の SDL3 のラッパー (SDL3 + SDL_GPU + FreeType) を使う。
# 設定ファイルは nlohmann::json (third_party/nlohmann)、譜面の数式は math_expr_jit_cpp で読む。
#
#   Windows (Visual Studio 2026):
#     (CMakePresets.json の Windows の構成は VSLANG=1033 で cl のメッセージを英語にそろえる。構成したときとビルドするときで
#      言語が違うと、ninja がヘッダーの依存関係 (/showIncludes) を読めず、ヘッダーを書き換えてもビルドし直さなくなる。
#      前の構成が残っているときは cmake --preset <名前> --fresh で構成し直す)
#     「フォルダーを開く」でプロジェクトの直下を開くと、CMakePresets.json の構成 (windows-debug など) が選べる。
#     コマンドラインからは build_tmg.bat [release|debug] (64 ビットの環境と、Visual Studio の CMake を選んでから、同じ構成でビルドする)。
#     SDL3 と FreeType は初めてのビルドのときにソースを取ってきて一緒にビルドする (インターネット接続が要る)。
#   Linux:
#     sudo apt install build-essential cmake ninja-build pkg-config libfreetype-dev fonts-noto-cjk
#                      libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxkbcommon-dev
#                      libwayland-dev libdecor-0-dev libasound2-dev libpulse-dev libvulkan-dev
#     bash build_tmg.sh [release|debug]
#     (WSL でソースが Windows 側のディスク (/mnt/c) にあるときは、ビルドのフォルダーを WSL の中 (~/.cache/TaikoManyGimmicks) に置く。
#      Windows 側のディスクは WSL から読み書きするのが遅く、構成とリンクに何倍も時間がかかるため)
#     (cmake --preset linux-release && cmake --build --preset linux-release -j$(nproc) でもビルドできる。
#      SDL3 は取ってきてビルドする。-DTMG_SYSTEM_SDL3=ON ならシステムの SDL3 を使う。FreeType はシステムのものを使う)
#
#   出力: <プロジェクトの直下>/x64/<構成>/TaikoManyGimmicks(.exe) (Skins と Songs を同じフォルダに置いて起動する)
#         (古い版は Legacy/<構成>/TaikoManyGimmicks_Legacy.exe)
#
#   math_expr_jit_cpp・Resource.rc・x64 のあるフォルダ (TMG_ROOT_DIR) を、このファイルのフォルダ (今の並び) か、
#   その 1 つ上 (古い版を Legacy/ に移す前 (tools/MigrateLegacy.ps1) の、refactored/ に置いていた並び) から探す

cmake_minimum_required(VERSION 3.24)

# WSL では、PATH に Windows 側のフォルダー (/mnt/c/…) もたくさん並ぶ。CMake は、構成のときに小さなプログラムを何百回もコンパイルして
# (SDL3 が、使える関数を確かめる)、そのたびに PATH を探すが、Windows 側のフォルダーを探すのは遅い (構成が 17 秒で済むところ、60 秒かかる)。
# 使う道具は Linux 側のものだけなので、構成の間は外す
if(DEFINED ENV{WSL_DISTRO_NAME})
	string(REPLACE ":" ";" TMG_PATH "$ENV{PATH}")
	list(FILTER TMG_PATH EXCLUDE REGEX "^/mnt/[a-z](/|$)")
	list(JOIN TMG_PATH ":" TMG_PATH)
	set(ENV{PATH} "${TMG_PATH}")
endif()

project(TaikoManyGimmicks LANGUAGES C CXX)

# 64 ビットだけに対応する (Vulkan の型の比べ方・WebAssembly の実行部などが 64 ビット用)。
# Visual Studio の「Developer Command Prompt」は、初めの設定が 32 ビットなので、そこで構成すると、後で分かりにくいエラー
# (vulkan_structs.hpp の「binary '==': no operator found」など) になる。ここで止めて、直し方を出す
if(NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
	message(FATAL_ERROR
		"32 ビットのコンパイラーが選ばれています (${CMAKE_CXX_COMPILER})。このゲームは 64 ビットだけに対応しています。\n"
		"Windows では build_tmg.bat を使うか、「x64 Native Tools Command Prompt for VS」で、前の構成を消して (cmake --preset windows-release --fresh) やり直してください。\n"
		"This game is 64-bit only, but a 32-bit compiler was found. On Windows, run build_tmg.bat, or use the \"x64 Native Tools Command Prompt for VS\" and configure again with --fresh.")
endif()

# プロジェクトの直下 (math_expr_jit_cpp・Resource.rc・TaikoManyGimmicks.ico・x64 のあるフォルダ)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/math_expr_jit_cpp/CMakeLists.txt")
	set(TMG_ROOT_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
else()
	get_filename_component(TMG_ROOT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.." ABSOLUTE)
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# cl (MSVC) と Ninja: ヘッダーの依存関係を、どの環境で構成・ビルドしても記録する。
# Ninja は cl の /showIncludes の行 (接頭辞 CMAKE_CL_SHOWINCLUDES_PREFIX) からヘッダーの依存関係を読むが、cl の言葉は環境 (VSLANG) で変わる。
# Visual Studio の日本語の環境では、構成のときに日本語 (Shift-JIS) の接頭辞を覚え、ビルドのときの cl の出力と合わず、
# ヘッダーの依存関係が 1 つも記録されなかった (CMakePresets.json の VSLANG は Visual Studio からの構成・ビルドでは効かなかった)。
# そのため、ヘッダーを書き換えても、それを読むソースがコンパイルし直されず、古いオブジェクトと混ざって (クラスの形が合わず) 落ちていた。
# そこで、cl はいつも VSLANG=1033 (英語) で動かし (cmake -E env を挟む)、接頭辞も英語に決める
if(MSVC AND CMAKE_GENERATOR MATCHES "Ninja")
	set(CMAKE_CL_SHOWINCLUDES_PREFIX "Note: including file: ")
	set(CMAKE_C_COMPILER_LAUNCHER "${CMAKE_COMMAND}" -E env VSLANG=1033)
	set(CMAKE_CXX_COMPILER_LAUNCHER "${CMAKE_COMMAND}" -E env VSLANG=1033)
endif()

# cl (MSVC) のデバッグ情報は、別の .pdb ではなく、それぞれのオブジェクトに入れる (/Z7)。
# .pdb に書く形 (/Zi) だと、並べて動いているコンパイルが 1 つの .pdb へ順番に書くので、待ち時間ができる。
# exe の .pdb は、どちらでもリンクのときに同じように作られる。ここでは Debug の既定のオプションを替える (Release は tmg_common)
if(MSVC)
	foreach(flags CMAKE_C_FLAGS_DEBUG CMAKE_CXX_FLAGS_DEBUG)
		string(REPLACE "/Zi" "/Z7" ${flags} "${${flags}}")
	endforeach()
endif()

# 構成を 1 つだけ作るジェネレーター (Ninja・Makefile) で指定が無ければ Release
get_property(TMG_MULTI_CONFIG GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
if(NOT TMG_MULTI_CONFIG AND NOT CMAKE_BUILD_TYPE)
	set(CMAKE_BUILD_TYPE Release CACHE STRING "Build type" FORCE)
endif()

if(WIN32)
	set(TMG_FETCH_FREETYPE_DEFAULT ON)
else()
	set(TMG_FETCH_FREETYPE_DEFAULT OFF)
endif()
option(TMG_SYSTEM_SDL3 "システムの SDL3 を使う (OFF なら SDL3 のソースを取ってきて一緒にビルドする)" OFF)
option(TMG_FETCH_FREETYPE "FreeType のソースを取ってきて一緒にビルドする (OFF ならシステムのものを使う)" ${TMG_FETCH_FREETYPE_DEFAULT})

# ---------------------------------------------------------------------------
# 依存ライブラリ
# ---------------------------------------------------------------------------
include(FetchContent)

if(TMG_SYSTEM_SDL3)
	find_package(SDL3 REQUIRED CONFIG)
	set(TMG_SDL3 SDL3::SDL3)
else()
	# SDL3 (静的ライブラリにして exe に入れる。main / WinMain はゲーム側にある)
	set(SDL_SHARED OFF CACHE BOOL "" FORCE)
	set(SDL_STATIC ON CACHE BOOL "" FORCE)
	set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
	set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
	set(SDL_X11_XTEST OFF CACHE BOOL "" FORCE)  # 使わない (無い環境でも構成できるように)
	FetchContent_Declare(SDL3
		URL https://github.com/libsdl-org/SDL/releases/download/release-3.4.20/SDL3-3.4.20.tar.gz
		URL_HASH SHA256=f3bb06f55bed9557227a700af2ea62e49497ebdf58037732a731a5fb3ef8581f
		DOWNLOAD_EXTRACT_TIMESTAMP ON)
	FetchContent_MakeAvailable(SDL3)
	set(TMG_SDL3 SDL3::SDL3-static)
endif()

if(TMG_FETCH_FREETYPE)
	# FreeType (zlib・PNG・HarfBuzz などは使わない)
	set(FT_DISABLE_ZLIB ON CACHE BOOL "" FORCE)
	set(FT_DISABLE_BZIP2 ON CACHE BOOL "" FORCE)
	set(FT_DISABLE_PNG ON CACHE BOOL "" FORCE)
	set(FT_DISABLE_HARFBUZZ ON CACHE BOOL "" FORCE)
	set(FT_DISABLE_BROTLI ON CACHE BOOL "" FORCE)
	FetchContent_Declare(freetype
		URL https://download.savannah.gnu.org/releases/freetype/freetype-2.13.3.tar.xz
		    https://downloads.sourceforge.net/project/freetype/freetype2/2.13.3/freetype-2.13.3.tar.xz
		URL_HASH SHA256=0550350666d427c74daeb85d5ac7bb353acba5f76956395995311a9c6f063289
		DOWNLOAD_EXTRACT_TIMESTAMP ON)
	FetchContent_MakeAvailable(freetype)
	set(TMG_FREETYPE freetype)
else()
	find_package(PkgConfig REQUIRED)
	pkg_check_modules(FREETYPE REQUIRED IMPORTED_TARGET freetype2)
	set(TMG_FREETYPE PkgConfig::FREETYPE)
endif()
find_package(Threads REQUIRED)

# RML・RCSS (HTML・CSS に近い書き方) の文書で作る UI (コンフィグ画面：src/Ui・Sdl/UiView。譜面エディター：src/Gui) の RmlUi 6.3 (MIT)。
#   - 描画・文字・入力は Sdl/ のものにつなぐ (Sdl/RmlRender・RmlFont・UiView) ので、付属のバックエンドとフォントのエンジンは使わない
#   - Lua・SVG・Lottie のプラグインと見本は入れない
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE) # (RmlUi は、決めておかないと共有ライブラリになる)
set(RMLUI_FONT_ENGINE "none" CACHE STRING "" FORCE)
set(RMLUI_SAMPLES OFF CACHE BOOL "" FORCE)
set(RMLUI_LUA_BINDINGS OFF CACHE BOOL "" FORCE)
set(RMLUI_LOTTIE_PLUGIN OFF CACHE BOOL "" FORCE)
set(RMLUI_SVG_PLUGIN OFF CACHE BOOL "" FORCE)
set(RMLUI_INSTALL_RUNTIME_DEPENDENCIES OFF CACHE BOOL "" FORCE)
FetchContent_Declare(rmlui
	URL https://github.com/mikke89/RmlUi/archive/refs/tags/6.3.tar.gz
	URL_HASH SHA256=d977298bb6147610e5984d5db85ddf284020d655a8713913f6982074f1dbdede
	DOWNLOAD_EXTRACT_TIMESTAMP OFF)
FetchContent_MakeAvailable(rmlui)
set_target_properties(rmlui_debugger PROPERTIES EXCLUDE_FROM_ALL ON) # (使わない)
if(MSVC)
	# (プリコンパイルヘッダーには、RmlUi を置いた場所の絶対パスが UTF-8 で書かれる。これが無いと Shift-JIS として読まれて、
	#  日本語の入ったフォルダ (「デスクトップ」など) の中ではコンパイルできない (C1083))
	target_compile_options(rmlui_core PRIVATE /utf-8)
else()
	target_compile_options(rmlui_core PRIVATE -w) # (GCC 13 が、中の std::string の使い方に間違った警告を出す)
endif()

# Vulkan のヘッダー (vulkan.hpp と動画の vk_video/。録画の Vulkan Video。Record/VulkanVideoEncoder)。
# ヘッダーだけ使い、vulkan-1.dll (libvulkan.so.1) は起動してから読む (vulkan.hpp の動的な読み込み) ので、
# Vulkan SDK が無くてもビルドでき、Vulkan の無い環境でも起動できる (そのときは録画で Vulkan Video を選べない)
option(TMG_VULKAN_VIDEO "録画に Vulkan Video のエンコーダを入れる" ON)
if(TMG_VULKAN_VIDEO)
	FetchContent_Declare(VulkanHeaders
		URL https://github.com/KhronosGroup/Vulkan-Headers/archive/refs/tags/v1.4.309.tar.gz
		URL_HASH SHA256=437925ada160d86ed763d29dcb9318c1bb0d024d7deaf77bc7c170b8eb6b6f10
		DOWNLOAD_EXTRACT_TIMESTAMP ON)
	FetchContent_MakeAvailable(VulkanHeaders)
endif()

# 譜面エディター (別のウィンドウ。Sdl/EditorWindow・Gui・EditorUi/ChartEditor)。
# OFF なら入れず、エディターを開こうとすると「このビルドには入っていない」と知らせる
option(TMG_EDITOR "譜面エディターを入れる" ON)

# スキンの要素 (Skins/<スキン>/*.lua。Script/SkinElements) の Lua 5.4 (MIT)。
#   - C++ としてコンパイルする: Lua のエラーが longjmp ではなく例外で飛ぶので、C++ の関数 (Lua から呼ばれるもの) のデストラクターが必ず動く
#   - スキンは人からもらうものなので、ファイルを開く・OS を触るもの (io・os・package・debug) は入れない
#     (使わせないだけでなく、コンパイルもしない。linit.c (全部を開く) も入れない)
FetchContent_Declare(lua
	URL https://www.lua.org/ftp/lua-5.4.9.tar.gz
	URL_HASH SHA256=2335b6c582a52654f94612bf10d2f4672805d05329aa6568b1d8cd9e5c6fb8e6
	DOWNLOAD_EXTRACT_TIMESTAMP OFF)
FetchContent_MakeAvailable(lua) # (CMakeLists.txt が無いので、取ってくるだけ)
set(TMG_LUA_SOURCES)
foreach(name lapi lcode lctype ldebug ldo ldump lfunc lgc llex lmem lobject lopcodes lparser lstate lstring ltable ltm lundump lvm lzio
		lauxlib lbaselib lcorolib lmathlib lstrlib ltablib lutf8lib)
	list(APPEND TMG_LUA_SOURCES "${lua_SOURCE_DIR}/src/${name}.c")
endforeach()
set_source_files_properties(${TMG_LUA_SOURCES} PROPERTIES LANGUAGE CXX)
add_library(tmg_lua STATIC ${TMG_LUA_SOURCES})
target_include_directories(tmg_lua PUBLIC "${lua_SOURCE_DIR}/src")

# Lua とのつなぎ (Script/ScriptApi.cpp) の sol2 v3.5.0 (third_party/sol2。ヘッダーだけ。MIT)。
#   - Lua を C++ としてコンパイルしているので SOL_USING_CXX_LUA (Lua のヘッダーを extern "C" で囲まない。Lua のエラーの例外を sol2 が受け止めない)
#   - sol2 のヘッダーの中の警告は出さない (SYSTEM)
#   - Debug ビルドでも Release と同じに動かす (SOL_IN_DEBUG_DETECTED=0。sol2 は Debug だと型の確かめを足し、エラーの文が変わる)
add_library(tmg_sol2 INTERFACE)
target_include_directories(tmg_sol2 SYSTEM INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/third_party/sol2")
target_compile_definitions(tmg_sol2 INTERFACE SOL_USING_CXX_LUA=1 SOL_IN_DEBUG_DETECTED=0)
target_link_libraries(tmg_sol2 INTERFACE tmg_lua)

# スキンの 3D のモデルの .fbx を読む (third_party/ufbx。C のソース 1 つ。MIT またはパブリックドメイン)。
# 使わない機能 (細分化・NURBS・頂点のキャッシュ・スキンの計算・.obj・ファイルを開くこと) は外す (ファイルはゲームが読んで渡す)
add_library(tmg_ufbx STATIC "${CMAKE_CURRENT_SOURCE_DIR}/third_party/ufbx/ufbx.c")
target_compile_definitions(tmg_ufbx PRIVATE
	UFBX_NO_SUBDIVISION UFBX_NO_TESSELLATION UFBX_NO_GEOMETRY_CACHE UFBX_NO_SKINNING_EVALUATION UFBX_NO_FORMAT_OBJ UFBX_NO_STDIO)

# スキンの要素 (Skins/<スキン>/*.wasm。Script/WasmElement) の WebAssembly の実行 (wasmtime 51.0.0。C API を包んだ C++ の API (wasmtime.hh) で使う。Apache-2.0 WITH LLVM-exception)。
#   - ビルド済みの静的ライブラリを取ってくる (Windows・Linux の x64。Rust でビルドし直さない)
#   - .wasm を読むときに機械語にする (Cranelift)。終わらないループは「エポック」で止める (WasmRuntime の時計のスレッド)
if(WIN32)
	FetchContent_Declare(wasmtime
		URL https://github.com/bytecodealliance/wasmtime/releases/download/v51.0.0/wasmtime-v51.0.0-x86_64-windows-c-api.zip
		URL_HASH SHA256=223aa083396c4501783e0013237620bc62afb37e0c695f7deea727123d649e2c
		DOWNLOAD_EXTRACT_TIMESTAMP OFF)
	set(TMG_WASMTIME_LIBRARY "lib/wasmtime.lib")
else()
	FetchContent_Declare(wasmtime
		URL https://github.com/bytecodealliance/wasmtime/releases/download/v51.0.0/wasmtime-v51.0.0-x86_64-linux-c-api.tar.xz
		URL_HASH SHA256=515694e57d8b376f536280a7343a69b976e83d1ce6fb57bdb87c658b18b356d3
		DOWNLOAD_EXTRACT_TIMESTAMP OFF)
	set(TMG_WASMTIME_LIBRARY "lib/libwasmtime.a")
endif()
FetchContent_MakeAvailable(wasmtime) # (CMakeLists.txt が無いので、取ってくるだけ)
add_library(tmg_wasmtime STATIC IMPORTED)
set_target_properties(tmg_wasmtime PROPERTIES
	IMPORTED_LOCATION "${wasmtime_SOURCE_DIR}/${TMG_WASMTIME_LIBRARY}"
	INTERFACE_INCLUDE_DIRECTORIES "${wasmtime_SOURCE_DIR}/include"
	# (静的ライブラリなので、API に dllimport を付けない)
	INTERFACE_COMPILE_DEFINITIONS "LIBWASM_STATIC;WASI_API_EXTERN=")
if(WIN32)
	set_property(TARGET tmg_wasmtime PROPERTY INTERFACE_LINK_LIBRARIES ws2_32 advapi32 userenv ntdll bcrypt ole32 shell32)
else()
	set_property(TARGET tmg_wasmtime PROPERTY INTERFACE_LINK_LIBRARIES pthread dl m)
endif()

# 譜面の数式 (math_expr。デモの exe は作らない)
add_subdirectory("${TMG_ROOT_DIR}/math_expr_jit_cpp" "${CMAKE_CURRENT_BINARY_DIR}/math_expr_jit_cpp" EXCLUDE_FROM_ALL)

# ---------------------------------------------------------------------------
# ゲーム
# ---------------------------------------------------------------------------
# (src/Sdl/ は SDL3 のラッパー。src/Sdl/shaders/SpriteShaders.h はシェーダーを変換したもの: compile_shaders.sh)
#
# ゲームのソースは、次の静的ライブラリと exe に分ける。上のものは下のものだけを使う (下のものから上のものは呼ばない)。
#   TaikoManyGimmicks (exe): 残り全部 (スキン・画面・演奏・録画・譜面エディターの画面 (src/EditorUi/) など)
#   tmg_editor:     譜面エディターの、ゲームに頼らない処理 (src/Editor/。文の行と時刻の対応・音符の書き換え・トランスフォームの値・
#                   文の色分け・キー・波形・スペクトログラム・BPM 推定)。tmg_chart と tmg_gui を使う。
#                   エディターの画面 (ChartEditor) は、ゲームの状態 (GameContext) を触るので exe に置く
#   tmg_chart:      譜面の読み込み (src/Chart/。.tja・.tmg の解析・ヘッダ・書き方の確かめ・.tja から .tmg への変換)。tmg_core を使う。
#                   設定とスキンは、読み方 (ChartReadOptions) として値で受け取る
#   tmg_core:       時計・キー入力・フェード・ダイアログなど、画面の土台 (src/Core/)。tmg_util と tmg_sdl を使う
#   tmg_gui:        譜面エディターの画面の部品 (src/Gui/。ボタン・入力欄・表・ドッキング・テキスト欄。見た目は RmlUi)。tmg_util と tmg_sdl を使う
#   tmg_sdl:        SDL3 のラッパー (src/Sdl/。描画・文字・入力・音・ウィンドウ・3D のモデル)。ゲームのほかのところは使わない
#   tmg_util:       文字列・数・文字コード・ファイル・zip・外部のプログラム・数式など (src/Util/)。SDL を使わない (PlatformBase.h を読む)
#   tmg_thirdparty: 1 ファイルで完結するライブラリ (third_party/ の stb_image・stb_vorbis・dr_libs・cgltf) の実装 (src/ThirdParty/)
# どれも同じ設定 (インクルードの場所・マクロ・コンパイラーのオプション。tmg_common) でコンパイルする
file(GLOB_RECURSE TMG_THIRDPARTY_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/ThirdParty/*.cpp")
file(GLOB_RECURSE TMG_UTIL_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/Util/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/src/Util/*.h")
file(GLOB_RECURSE TMG_SDL_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/Sdl/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/src/Sdl/*.h")
file(GLOB_RECURSE TMG_CORE_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/Core/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/src/Core/*.h")
file(GLOB_RECURSE TMG_CHART_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/Chart/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/src/Chart/*.h")
file(GLOB_RECURSE TMG_EDITOR_LIB_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/Editor/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/src/Editor/*.h")
file(GLOB_RECURSE TMG_GUI_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/Gui/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/src/Gui/*.h")
file(GLOB_RECURSE GAME_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h")
list(REMOVE_ITEM GAME_SOURCES ${TMG_THIRDPARTY_SOURCES} ${TMG_UTIL_SOURCES} ${TMG_SDL_SOURCES} ${TMG_GUI_SOURCES} ${TMG_CORE_SOURCES} ${TMG_CHART_SOURCES} ${TMG_EDITOR_LIB_SOURCES})

# 共通の設定
add_library(tmg_common INTERFACE)
target_include_directories(tmg_common INTERFACE
	"${CMAKE_CURRENT_SOURCE_DIR}/third_party"    # nlohmann/json.hpp, stb_image.h など
	"${CMAKE_CURRENT_SOURCE_DIR}/src"
	"${TMG_ROOT_DIR}")                           # resource.h
target_link_libraries(tmg_common INTERFACE Threads::Threads)
if(TMG_EDITOR)
	target_compile_definitions(tmg_common INTERFACE TMG_EDITOR=1)
endif()
if(WIN32)
	# 文字セットは元の vcxproj と同じくマルチバイト (UNICODE は定義しない。Win32 API は W 版を明示して呼ぶ)。
	# min / max のマクロは使わない
	target_compile_definitions(tmg_common INTERFACE NOMINMAX _CRT_SECURE_NO_WARNINGS)
endif()
if(MSVC)
	# ソースは UTF-8 (BOM の無いファイルもある)。実行時の文字列も UTF-8。
	# Release でも PDB を作る (/Z7。リンクの設定は exe のところ)
	target_compile_options(tmg_common INTERFACE /utf-8 /MP $<$<CONFIG:Release>:/Z7>)
else()
	target_compile_options(tmg_common INTERFACE -finput-charset=UTF-8 -fexec-charset=UTF-8)
endif()

# プリコンパイルヘッダー: 標準ライブラリと windows.h (src/Pch.h) を、ライブラリ・exe ごとに 1 回だけコンパイルして、そのソース全部で使い回す。
# -DTMG_PCH=OFF で使わない (ヘッダーの #include 漏れを確かめるとき)
option(TMG_PCH "標準ライブラリと windows.h をプリコンパイルする" ON)

# コンパイラーが新しくなったら、プリコンパイルヘッダーも作り直す (Visual Studio を更新すると、前の版で作ったものは読めずに、エラー C1853 で止まるため)
function(tmg_refresh_pch target)
	if(MSVC)
		get_target_property(folder ${target} BINARY_DIR)
		set_source_files_properties("${folder}/CMakeFiles/${target}.dir/cmake_pch.c" "${folder}/CMakeFiles/${target}.dir/cmake_pch.cxx"
			TARGET_DIRECTORY ${target} PROPERTIES OBJECT_DEPENDS "${CMAKE_CXX_COMPILER}")
	endif()
endfunction()
foreach(library SDL3-static rmlui_core) # (自分のプリコンパイルヘッダーを使うライブラリ)
	if(TARGET ${library})
		tmg_refresh_pch(${library})
	endif()
endforeach()

# ゲームのライブラリ・exe に共通の設定を付ける
function(tmg_use_common target)
	target_link_libraries(${target} PRIVATE tmg_common)
	if(TMG_PCH)
		target_precompile_headers(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/Pch.h")
		tmg_refresh_pch(${target})
	endif()
endfunction()

add_library(tmg_thirdparty STATIC ${TMG_THIRDPARTY_SOURCES})
tmg_use_common(tmg_thirdparty)

add_library(tmg_util STATIC ${TMG_UTIL_SOURCES})
tmg_use_common(tmg_util)
target_link_libraries(tmg_util PRIVATE tmg_thirdparty math_expr)

add_library(tmg_sdl STATIC ${TMG_SDL_SOURCES})
tmg_use_common(tmg_sdl)
target_link_libraries(tmg_sdl PRIVATE tmg_thirdparty ${TMG_SDL3} ${TMG_FREETYPE} tmg_ufbx rmlui_core)
if(WIN32)
	target_link_libraries(tmg_sdl PRIVATE dwmapi)
endif()

if(TMG_EDITOR)
	add_library(tmg_gui STATIC ${TMG_GUI_SOURCES})
	tmg_use_common(tmg_gui)
	target_link_libraries(tmg_gui PUBLIC tmg_util tmg_sdl PRIVATE ${TMG_SDL3} rmlui_core)
endif()

add_library(tmg_core STATIC ${TMG_CORE_SOURCES})
tmg_use_common(tmg_core)
target_link_libraries(tmg_core PUBLIC tmg_util tmg_sdl)

add_library(tmg_chart STATIC ${TMG_CHART_SOURCES})
tmg_use_common(tmg_chart)
target_link_libraries(tmg_chart PUBLIC tmg_core)

add_library(tmg_editor STATIC ${TMG_EDITOR_LIB_SOURCES})
tmg_use_common(tmg_editor)
target_link_libraries(tmg_editor PUBLIC tmg_chart)
if(TMG_EDITOR)
	target_link_libraries(tmg_editor PUBLIC tmg_gui) # (文の色分け・キー)
endif()

# UI の文書 (src/Ui の .rml・.rcss。Sdl/UiView が読む) を C++ のソースにして、exe に埋め込む (書き換えると作り直す)
file(GLOB TMG_UI_FILES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/Ui/*.rml" "${CMAKE_CURRENT_SOURCE_DIR}/src/Ui/*.rcss")
set(TMG_UI_SOURCE "${CMAKE_CURRENT_BINARY_DIR}/UiFiles.cpp")
add_custom_command(OUTPUT "${TMG_UI_SOURCE}"
	COMMAND ${CMAKE_COMMAND} "-DFOLDER=${CMAKE_CURRENT_SOURCE_DIR}/src/Ui" "-DOUTPUT=${TMG_UI_SOURCE}" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedUiFiles.cmake"
	DEPENDS ${TMG_UI_FILES} "${CMAKE_CURRENT_SOURCE_DIR}/cmake/EmbedUiFiles.cmake"
	COMMENT "UI の文書を C++ のソースにする"
	VERBATIM)
# (exe のソースに直接入れない。CMake は、add_custom_command の手順を、そのターゲットがリンクするライブラリを全部作ってから動かす。
#  exe に入れると、exe のソースのコンパイルも、ライブラリが全部できるまで始まらない)
add_library(tmg_ui_files OBJECT "${TMG_UI_SOURCE}")
target_link_libraries(tmg_ui_files PRIVATE tmg_common)

# コンパイルに時間のかかるソースを、並びの先頭に置く (Ninja は並びの順に始めるので、最後に 1 つだけ残って待つことがなくなる)
set(TMG_SLOW_SOURCES
	"${CMAKE_CURRENT_SOURCE_DIR}/src/Script/ScriptApi.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/Script/WasmElement.cpp"
	"${CMAKE_CURRENT_SOURCE_DIR}/src/Record/VulkanVideoEncoder.cpp")
list(REMOVE_ITEM GAME_SOURCES ${TMG_SLOW_SOURCES})
list(PREPEND GAME_SOURCES ${TMG_SLOW_SOURCES})

add_executable(TaikoManyGimmicks WIN32 ${GAME_SOURCES})
tmg_use_common(TaikoManyGimmicks)
target_link_libraries(TaikoManyGimmicks PRIVATE tmg_ui_files tmg_editor tmg_chart tmg_core tmg_sol2 tmg_wasmtime rmlui_core)
if(TMG_VULKAN_VIDEO)
	target_link_libraries(TaikoManyGimmicks PRIVATE Vulkan::Headers)
	target_compile_definitions(TaikoManyGimmicks PRIVATE TMG_VULKAN_VIDEO=1 VULKAN_HPP_DISPATCH_LOADER_DYNAMIC=1)
endif()

# 部品の試験 (tests/。画面・音・譜面のフォルダを使わない)。-DTMG_TESTS=ON で構成して、tmg_tests をビルドし、ctest で動かす
option(TMG_TESTS "部品の試験 (tests/) を作る" OFF)
if(TMG_TESTS)
	file(GLOB TMG_TEST_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/tests/*.h")
	# (演奏の部品 (src/Play) はゲーム本体にあるので、試すものだけを一緒にコンパイルする)
	list(APPEND TMG_TEST_SOURCES "${CMAKE_CURRENT_SOURCE_DIR}/src/Play/EffectList.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/src/Play/NoteIndex.cpp")
	add_executable(tmg_tests ${TMG_TEST_SOURCES})
	tmg_use_common(tmg_tests)
	target_link_libraries(tmg_tests PRIVATE tmg_editor tmg_chart)
	enable_testing()
	add_test(NAME tmg_tests COMMAND tmg_tests)
endif()

source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
	${TMG_THIRDPARTY_SOURCES} ${TMG_UTIL_SOURCES} ${TMG_SDL_SOURCES} ${TMG_GUI_SOURCES} ${TMG_CORE_SOURCES} ${TMG_CHART_SOURCES} ${TMG_EDITOR_LIB_SOURCES} ${GAME_SOURCES})

if(WIN32)
	# マニフェストの版 (a.b.c.d) は、src/App/Application.h の Version (ver1.1 など) から作る。版を上げるときに直すのを Application.h だけにするため
	set(TMG_APP_HEADER "${CMAKE_CURRENT_SOURCE_DIR}/src/App/Application.h")
	set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${TMG_APP_HEADER}")
	file(STRINGS "${TMG_APP_HEADER}" TMG_VERSION_LINE REGEX "std::string_view Version = " ENCODING UTF-8)
	if(NOT TMG_VERSION_LINE MATCHES "Version = \"[^0-9\"]*([0-9]+(\\.[0-9]+)*)\"")
		message(FATAL_ERROR "src/App/Application.h の Version から版の数を読めません: ${TMG_VERSION_LINE}")
	endif()
	string(REPLACE "." ";" TMG_VERSION_PARTS "${CMAKE_MATCH_1}")
	list(APPEND TMG_VERSION_PARTS 0 0 0)
	list(SUBLIST TMG_VERSION_PARTS 0 4 TMG_VERSION_PARTS)
	list(JOIN TMG_VERSION_PARTS "." TMG_MANIFEST_VERSION)
	set(TMG_MANIFEST "${CMAKE_CURRENT_BINARY_DIR}/ActiveCodePageUTF8.manifest")
	configure_file("${CMAKE_CURRENT_SOURCE_DIR}/manifest/ActiveCodePageUTF8.manifest.in" "${TMG_MANIFEST}" @ONLY)
	if(MSVC)
		# アイコン (Resource.rc) と、プロセスのコードページを UTF-8 にするマニフェスト
		# (Resource.rc はビルドのフォルダに写して使う。ソースのフォルダの外のファイルは、作るファイルの名前がフルパス
		#  (C_/Users/…/Resource.rc.res) になり、パスに日本語 (デスクトップなど) があるとリンカーが開けない。
		#  写したものが読む resource.h・TaikoManyGimmicks.ico は、インクルードの場所 (TMG_ROOT_DIR) から探す)
		configure_file("${TMG_ROOT_DIR}/Resource.rc" "${CMAKE_CURRENT_BINARY_DIR}/Resource.rc" COPYONLY)
		target_sources(TaikoManyGimmicks PRIVATE
			"${CMAKE_CURRENT_BINARY_DIR}/Resource.rc"
			"${TMG_MANIFEST}")
	else()
		# MinGW: Resource.rc (UTF-16・winres.h) は読めないので、同じ内容の .rc を作る
		file(TO_CMAKE_PATH "${TMG_ROOT_DIR}" TMG_ROOT)
		file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/tmg_mingw.rc"
			"#include \"${TMG_ROOT}/resource.h\"\n"
			"IDI_ICON1 ICON \"${TMG_ROOT}/TaikoManyGimmicks.ico\"\n"
			"1 24 \"${TMG_MANIFEST}\"\n")
		target_sources(TaikoManyGimmicks PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/tmg_mingw.rc")
		target_link_options(TaikoManyGimmicks PRIVATE -static)
	endif()
endif()

if(MSVC)
	# Release でも PDB (x64/Release/TaikoManyGimmicks.pdb) を作る (落ちたときに、関数の名前と行で調べられるように。コンパイルの /Z7 は tmg_common)。
	# 最適化はそのまま。/DEBUG を付けると外れる /OPT:REF・/OPT:ICF (使わない関数を除く・同じ中身の関数をまとめる) を付け直す。
	target_link_options(TaikoManyGimmicks PRIVATE $<$<CONFIG:Release>:/DEBUG /OPT:REF /OPT:ICF /INCREMENTAL:NO>)
else()
	# 使わない関数・データを除く (wasmtime の静的ライブラリは、使わない機能 (WASI・コンポーネントなど) も入っていて、除かないと exe が 3 倍になる)
	target_link_options(TaikoManyGimmicks PRIVATE -Wl,--gc-sections)
endif()

# x64/<構成>/ に出す
set(TMG_OUTPUT_DIR "${TMG_ROOT_DIR}/x64/$<CONFIG>")
set(TMG_LINK_DIR "${TMG_OUTPUT_DIR}")
if(DEFINED ENV{WSL_DISTRO_NAME} AND TMG_ROOT_DIR MATCHES "^/mnt/[a-z]/" AND NOT CMAKE_CURRENT_BINARY_DIR MATCHES "^/mnt/[a-z]/")
	# WSL で、ソースが Windows 側のディスクにあって、ビルドのフォルダーが WSL の中にあるとき (build_tmg.sh)。
	# リンカーが Windows 側のディスクへ少しずつ書くと、とても遅い (1 秒が 13 秒になる) ので、WSL の中でリンクしてから写す
	set(TMG_LINK_DIR "${CMAKE_CURRENT_BINARY_DIR}/bin")
	add_custom_target(tmg_copy_exe ALL
		COMMAND ${CMAKE_COMMAND} -E make_directory "${TMG_OUTPUT_DIR}"
		COMMAND ${CMAKE_COMMAND} -E copy_if_different "$<TARGET_FILE:TaikoManyGimmicks>" "${TMG_OUTPUT_DIR}"
		COMMENT "exe を x64 に写す"
		VERBATIM)
	add_dependencies(tmg_copy_exe TaikoManyGimmicks)
endif()
set_target_properties(TaikoManyGimmicks PROPERTIES
	RUNTIME_OUTPUT_DIRECTORY "${TMG_LINK_DIR}"
	VS_DEBUGGER_WORKING_DIRECTORY "${TMG_OUTPUT_DIR}")

# exe の名前は TaikoManyGimmicks(.exe)。refactored/ に置いていた並び (同じフォルダに古い版の TaikoManyGimmicks.exe が出る) のときだけ、_Refactored を付ける
if(NOT TMG_ROOT_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
	set_target_properties(TaikoManyGimmicks PROPERTIES OUTPUT_NAME "TaikoManyGimmicks_Refactored")
endif()

# スキンのカスタムシェーダー (Skins/<スキン>/….hlsl) を、ゲームが読むときに変換する DXC (DirectX Shader Compiler v1.10.2611。Script/ShaderCompiler)。
#   - ビルド済みのものを取ってきて、exe の隣の tools/dxc フォルダに写す (ライセンスの文も一緒に。dxc は LLVM (NCSA)、dxil.dll は Microsoft のライセンスで、
#     アプリと一緒に配ってよい)
#   - Windows: dxc.exe・dxcompiler.dll・dxil.dll (dxil.dll は Direct3D 12 用の DXIL の署名に要る)
#   - Linux:   bin/dxc・lib/libdxcompiler.so (dxc の RPATH が $ORIGIN/../lib。Linux は Vulkan (SPIR-V) だけなので libdxil.so は要らない)
if(WIN32)
	FetchContent_Declare(dxc
		URL https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.10.2611/dxc_2026_11_26.zip
		URL_HASH SHA256=c3a3a2ae487b80907671eb2b141749a875fe316f50de228d1bf20eb96374f113
		DOWNLOAD_EXTRACT_TIMESTAMP OFF)
else()
	FetchContent_Declare(dxc
		URL https://github.com/microsoft/DirectXShaderCompiler/releases/download/v1.10.2611/linux_dxc_2026_11_25.x86_x64.tar.gz
		URL_HASH SHA256=71ee050836a94a9086dd8dfae37c7aa82e7bec55743f4601c3c38d6fb648f005
		DOWNLOAD_EXTRACT_TIMESTAMP OFF)
endif()
FetchContent_MakeAvailable(dxc) # (CMakeLists.txt が無いので、取ってくるだけ)
if(WIN32)
	add_custom_target(tmg_dxc ALL
		COMMAND ${CMAKE_COMMAND} -E make_directory "${TMG_OUTPUT_DIR}/tools/dxc"
		COMMAND ${CMAKE_COMMAND} -E copy_if_different "${dxc_SOURCE_DIR}/bin/x64/dxc.exe" "${dxc_SOURCE_DIR}/bin/x64/dxcompiler.dll" "${dxc_SOURCE_DIR}/bin/x64/dxil.dll"
			"${dxc_SOURCE_DIR}/LICENSE-LLVM.txt" "${dxc_SOURCE_DIR}/LICENSE-MS.txt" "${dxc_SOURCE_DIR}/LICENCE-MIT.txt" "${TMG_OUTPUT_DIR}/tools/dxc"
		COMMENT "DXC を exe の隣の tools に写す"
		VERBATIM)
else()
	add_custom_target(tmg_dxc ALL
		COMMAND ${CMAKE_COMMAND} -E make_directory "${TMG_OUTPUT_DIR}/tools/dxc/bin" "${TMG_OUTPUT_DIR}/tools/dxc/lib"
		COMMAND ${CMAKE_COMMAND} -E copy_if_different "${dxc_SOURCE_DIR}/bin/dxc" "${TMG_OUTPUT_DIR}/tools/dxc/bin"
		COMMAND ${CMAKE_COMMAND} -E copy_if_different "${dxc_SOURCE_DIR}/lib/libdxcompiler.so" "${TMG_OUTPUT_DIR}/tools/dxc/lib"
		COMMAND ${CMAKE_COMMAND} -E copy_if_different "${dxc_SOURCE_DIR}/LICENSE-LLVM.txt" "${dxc_SOURCE_DIR}/LICENSE-MS.txt" "${TMG_OUTPUT_DIR}/tools/dxc"
		COMMENT "DXC を exe の隣の tools に写す"
		VERBATIM)
endif()
add_dependencies(TaikoManyGimmicks tmg_dxc)

# exe と一緒に配る説明書 (遊ぶ人・譜面やスキンを作る人向け。dist/README.txt・TMG_FORMAT.md・EDITOR.md・SKIN_SCRIPT.md) と変更履歴 (要約の CHANGELOG.md・くわしい CHANGELOG_DETAIL.md) を、exe の隣の Docs フォルダに写す。
# ビルドのたびに、変わったものだけ写す (説明書だけを直したときも写るように、exe のリンクとは別の小さなターゲットにする)
set(TMG_BUNDLED_DOCS
	"${CMAKE_CURRENT_SOURCE_DIR}/dist/README.txt"
	"${CMAKE_CURRENT_SOURCE_DIR}/TMG_FORMAT.md"
	"${CMAKE_CURRENT_SOURCE_DIR}/EDITOR.md"
	"${CMAKE_CURRENT_SOURCE_DIR}/SKIN_SCRIPT.md"
	"${CMAKE_CURRENT_SOURCE_DIR}/CHANGELOG.md"
	"${CMAKE_CURRENT_SOURCE_DIR}/CHANGELOG_DETAIL.md")
add_custom_target(tmg_bundled_docs ALL
	COMMAND ${CMAKE_COMMAND} -E make_directory "${TMG_OUTPUT_DIR}/Docs"
	COMMAND ${CMAKE_COMMAND} -E copy_if_different ${TMG_BUNDLED_DOCS} "${TMG_OUTPUT_DIR}/Docs"
	COMMENT "説明書を Docs に写す"
	VERBATIM)
add_dependencies(TaikoManyGimmicks tmg_bundled_docs)

# スキン (Skins。画面に描くものはすべてスキンの Lua が描くので、無いと何も出ない) を exe の隣に写す。
# ビルドのたびに、無いものと、元のほうが新しいものだけを写す (exe の隣のスキンを書き換えて試しているものは、そのまま残す)
if(EXISTS "${TMG_ROOT_DIR}/Skins")
	add_custom_target(tmg_skins ALL
		COMMAND ${CMAKE_COMMAND} "-DSOURCE=${TMG_ROOT_DIR}/Skins" "-DDEST=${TMG_OUTPUT_DIR}/Skins" "-DEXCLUDE=[.]aup2$" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CopyNewer.cmake"
		COMMENT "スキンを exe の隣に写す"
		VERBATIM)
	add_dependencies(TaikoManyGimmicks tmg_skins)
endif()

# 画面に出す言葉の訳 (Languages/*.json。Util/Localization。tools/UpdateLanguageKeys.py で鍵をそろえる) を exe の隣に写す。
# ビルドのたびに、元のほうが新しいものを写す (訳だけを直したときも写るように、exe のリンクとは別のターゲットにする)
if(EXISTS "${TMG_ROOT_DIR}/Languages")
	add_custom_target(tmg_languages ALL
		COMMAND ${CMAKE_COMMAND} "-DSOURCE=${TMG_ROOT_DIR}/Languages" "-DDEST=${TMG_OUTPUT_DIR}/Languages" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CopyNewer.cmake"
		COMMENT "言葉の訳を exe の隣に写す"
		VERBATIM)
	add_dependencies(TaikoManyGimmicks tmg_languages)
endif()
