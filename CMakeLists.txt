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
#     SDL3 と FreeType は初めてのビルドのときにソースを取ってきて一緒にビルドする (インターネット接続が要る)。
#   Linux:
#     sudo apt install build-essential cmake pkg-config libfreetype-dev fonts-noto-cjk
#                      libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxkbcommon-dev
#                      libwayland-dev libdecor-0-dev libasound2-dev libpulse-dev libvulkan-dev
#     cmake --preset linux-release && cmake --build --preset linux-release
#     (SDL3 は取ってきてビルドする。-DTMG_SYSTEM_SDL3=ON ならシステムの SDL3 を使う。FreeType はシステムのものを使う)
#
#   出力: <プロジェクトの直下>/x64/<構成>/TaikoManyGimmicks(.exe) (Skins と Songs を同じフォルダに置いて起動する)
#         (古い版は Legacy/<構成>/TaikoManyGimmicks_Legacy.exe)
#
#   math_expr_jit_cpp・Resource.rc・x64 のあるフォルダ (TMG_ROOT_DIR) を、このファイルのフォルダ (今の並び) か、
#   その 1 つ上 (古い版を Legacy/ に移す前 (tools/MigrateLegacy.ps1) の、refactored/ に置いていた並び) から探す

cmake_minimum_required(VERSION 3.24)
project(TaikoManyGimmicks LANGUAGES C CXX)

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

# 譜面エディター (別のウィンドウ。Sdl/EditorWindow・EditorUi/ChartEditor) に使う Dear ImGui と ImGuiColorTextEdit。
# OFF ならどちらも取ってこず、エディターを開こうとすると「このビルドには入っていない」と知らせる
option(TMG_EDITOR "譜面エディター (Dear ImGui・ImGuiColorTextEdit) を入れる" ON)
if(TMG_EDITOR)
	# Dear ImGui 1.92.5 の docking ブランチ (MIT。ウィンドウを VS Code のようにドッキングして並べ替えるため。
	# バックエンドは imgui_impl_sdl3 と imgui_impl_sdlgpu3 を使う。マルチビューポートは使わない)
	FetchContent_Declare(imgui
		URL https://github.com/ocornut/imgui/archive/refs/tags/v1.92.5-docking.tar.gz
		URL_HASH SHA256=c816c20e8c75f3e15ae867350e79925502d1a6a85938bb1a73b8927e5f31f9cb
		# (取り出したファイルの時刻を今にする: 版を変えたときに、前に作ったオブジェクトより新しくなって作り直される)
		DOWNLOAD_EXTRACT_TIMESTAMP OFF)
	# ImGuiColorTextEdit (MIT。BalazsJako の元のもの。Dear ImGui 1.92 に合わせた修正 (#166) を入れたコミット)
	FetchContent_Declare(imguicolortextedit
		URL https://github.com/BalazsJako/ImGuiColorTextEdit/archive/ca2f9f1462e3b60e56351bc466acda448c5ea50d.tar.gz
		URL_HASH SHA256=ebfef53e45a6f58ab54060b056b3b3f59ff7b5c8305b5c50f79ade94d4c4efbd
		DOWNLOAD_EXTRACT_TIMESTAMP OFF
		# 色分けを行単位で自分で行うための入り口を足す (cmake/PatchTextEditor.cmake。何度当てても同じ)
		PATCH_COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/PatchTextEditor.cmake")
	FetchContent_MakeAvailable(imgui imguicolortextedit) # (どちらも CMakeLists.txt が無いので、取ってくるだけ)
	# パッチは取ってきたときにしか当たらないので、前に取ってきたソースにも当てる (何度当てても同じ。足した分だけ当たる)
	set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/cmake/PatchTextEditor.cmake") # (パッチを直したら構成し直す)
	execute_process(COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/PatchTextEditor.cmake"
		WORKING_DIRECTORY "${imguicolortextedit_SOURCE_DIR}" RESULT_VARIABLE TMG_PATCH_RESULT)
	if(NOT TMG_PATCH_RESULT EQUAL 0)
		message(FATAL_ERROR "cmake/PatchTextEditor.cmake failed")
	endif()
	add_library(tmg_imgui STATIC
		"${imgui_SOURCE_DIR}/imgui.cpp"
		"${imgui_SOURCE_DIR}/imgui_demo.cpp"
		"${imgui_SOURCE_DIR}/imgui_draw.cpp"
		"${imgui_SOURCE_DIR}/imgui_tables.cpp"
		"${imgui_SOURCE_DIR}/imgui_widgets.cpp"
		"${imgui_SOURCE_DIR}/backends/imgui_impl_sdl3.cpp"
		"${imgui_SOURCE_DIR}/backends/imgui_impl_sdlgpu3.cpp"
		"${imgui_SOURCE_DIR}/misc/cpp/imgui_stdlib.cpp"
		"${imguicolortextedit_SOURCE_DIR}/TextEditor.cpp")
	target_include_directories(tmg_imgui PUBLIC
		"${imgui_SOURCE_DIR}"
		"${imgui_SOURCE_DIR}/backends"
		"${imguicolortextedit_SOURCE_DIR}")
	# デモのウィンドウは使わない (imgui.ini も書かない。Sdl/EditorWindow で IniFilename = nullptr。
	# 並べ方は EditorUi/ChartEditor が editor_layout.ini に読み書きする)
	target_compile_definitions(tmg_imgui PUBLIC IMGUI_DISABLE_DEMO_WINDOWS)
	target_include_directories(tmg_imgui PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/cmake") # (TextEditor.h・.cpp に足した矩形選択: cmake/TextEditorBoxMembers.inl・TextEditorBox.inl)
	target_link_libraries(tmg_imgui PUBLIC ${TMG_SDL3})
	if(MSVC)
		target_compile_options(tmg_imgui PRIVATE /utf-8)
	endif()
endif()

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
#                   文の色分け・キー・波形・スペクトログラム・BPM 推定)。tmg_chart を使う。
#                   エディターの画面 (ChartEditor) は、ゲームの状態 (GameContext) を触るので exe に置く
#   tmg_chart:      譜面の読み込み (src/Chart/。.tja・.tmg の解析・ヘッダ・書き方の確かめ・.tja から .tmg への変換)。tmg_core を使う。
#                   設定とスキンは、読み方 (ChartReadOptions) として値で受け取る
#   tmg_core:       時計・キー入力・フェード・ダイアログなど、画面の土台 (src/Core/)。tmg_util と tmg_sdl を使う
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
file(GLOB_RECURSE GAME_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h")
list(REMOVE_ITEM GAME_SOURCES ${TMG_THIRDPARTY_SOURCES} ${TMG_UTIL_SOURCES} ${TMG_SDL_SOURCES} ${TMG_CORE_SOURCES} ${TMG_CHART_SOURCES} ${TMG_EDITOR_LIB_SOURCES})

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
	# Release でも PDB を作る (/Zi。リンクの設定は exe のところ)。/FS: Ninja で並べてコンパイルしても、同じ PDB に書ける
	target_compile_options(tmg_common INTERFACE /utf-8 /MP $<$<CONFIG:Release>:/Zi /FS>)
else()
	target_compile_options(tmg_common INTERFACE -finput-charset=UTF-8 -fexec-charset=UTF-8)
endif()

# プリコンパイルヘッダー: 標準ライブラリのヘッダー (src/Pch.h) を、ライブラリ・exe ごとに 1 回だけコンパイルして、そのソース全部で使い回す。
# -DTMG_PCH=OFF で使わない (ヘッダーの #include 漏れを確かめるとき)
option(TMG_PCH "標準ライブラリのヘッダーをプリコンパイルする" ON)

# ゲームのライブラリ・exe に共通の設定を付ける
function(tmg_use_common target)
	target_link_libraries(${target} PRIVATE tmg_common)
	if(TMG_PCH)
		target_precompile_headers(${target} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/Pch.h")
	endif()
endfunction()

add_library(tmg_thirdparty STATIC ${TMG_THIRDPARTY_SOURCES})
tmg_use_common(tmg_thirdparty)

add_library(tmg_util STATIC ${TMG_UTIL_SOURCES})
tmg_use_common(tmg_util)
target_link_libraries(tmg_util PRIVATE tmg_thirdparty math_expr)

add_library(tmg_sdl STATIC ${TMG_SDL_SOURCES})
tmg_use_common(tmg_sdl)
target_link_libraries(tmg_sdl PRIVATE tmg_thirdparty ${TMG_SDL3} ${TMG_FREETYPE} tmg_ufbx)
if(TMG_EDITOR)
	target_link_libraries(tmg_sdl PRIVATE tmg_imgui)
endif()
if(WIN32)
	target_link_libraries(tmg_sdl PRIVATE dwmapi)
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
	target_link_libraries(tmg_editor PUBLIC tmg_imgui) # (文の色分け・キーは ImGuiColorTextEdit・Dear ImGui の型を使う)
endif()

add_executable(TaikoManyGimmicks WIN32 ${GAME_SOURCES})
tmg_use_common(TaikoManyGimmicks)
target_link_libraries(TaikoManyGimmicks PRIVATE tmg_editor tmg_chart tmg_core tmg_sol2 tmg_wasmtime)
if(TMG_VULKAN_VIDEO)
	target_link_libraries(TaikoManyGimmicks PRIVATE Vulkan::Headers)
	target_compile_definitions(TaikoManyGimmicks PRIVATE TMG_VULKAN_VIDEO=1 VULKAN_HPP_DISPATCH_LOADER_DYNAMIC=1)
endif()
if(TMG_EDITOR)
	target_link_libraries(TaikoManyGimmicks PRIVATE tmg_imgui)
endif()

source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES
	${TMG_THIRDPARTY_SOURCES} ${TMG_UTIL_SOURCES} ${TMG_SDL_SOURCES} ${TMG_CORE_SOURCES} ${TMG_CHART_SOURCES} ${TMG_EDITOR_LIB_SOURCES} ${GAME_SOURCES})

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
	# Release でも PDB (x64/Release/TaikoManyGimmicks.pdb) を作る (落ちたときに、関数の名前と行で調べられるように。コンパイルの /Zi は tmg_common)。
	# 最適化はそのまま。/DEBUG を付けると外れる /OPT:REF・/OPT:ICF (使わない関数を除く・同じ中身の関数をまとめる) を付け直す。
	target_link_options(TaikoManyGimmicks PRIVATE $<$<CONFIG:Release>:/DEBUG /OPT:REF /OPT:ICF /INCREMENTAL:NO>)
else()
	# 使わない関数・データを除く (wasmtime の静的ライブラリは、使わない機能 (WASI・コンポーネントなど) も入っていて、除かないと exe が 3 倍になる)
	target_link_options(TaikoManyGimmicks PRIVATE -Wl,--gc-sections)
endif()

# x64/<構成>/ に出す
set(TMG_OUTPUT_DIR "${TMG_ROOT_DIR}/x64/$<CONFIG>")
set_target_properties(TaikoManyGimmicks PROPERTIES
	RUNTIME_OUTPUT_DIRECTORY "${TMG_OUTPUT_DIR}"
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

# exe と一緒に配る説明書 (遊ぶ人・譜面やスキンを作る人向け。dist/README.txt・TMG_FORMAT.md・EDITOR.md・SKIN_SCRIPT.md) と変更履歴 (CHANGELOG.md) を、exe の隣の Docs フォルダに写す。
# ビルドのたびに、変わったものだけ写す (説明書だけを直したときも写るように、exe のリンクとは別の小さなターゲットにする)
set(TMG_BUNDLED_DOCS
	"${CMAKE_CURRENT_SOURCE_DIR}/dist/README.txt"
	"${CMAKE_CURRENT_SOURCE_DIR}/TMG_FORMAT.md"
	"${CMAKE_CURRENT_SOURCE_DIR}/EDITOR.md"
	"${CMAKE_CURRENT_SOURCE_DIR}/SKIN_SCRIPT.md"
	"${CMAKE_CURRENT_SOURCE_DIR}/CHANGELOG.md")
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

# 画面に出す言葉の訳 (Languages/*.json。Util/Localization) を exe の隣に写す (ビルドのたびに。tools/UpdateLanguageKeys.py で鍵をそろえる)
if(EXISTS "${TMG_ROOT_DIR}/Languages")
	add_custom_command(TARGET TaikoManyGimmicks POST_BUILD
		COMMAND ${CMAKE_COMMAND} -E copy_directory "${TMG_ROOT_DIR}/Languages" "${TMG_OUTPUT_DIR}/Languages"
		VERBATIM)
endif()
