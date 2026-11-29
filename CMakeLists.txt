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

# 譜面エディター (別のウィンドウ。Sdl/EditorWindow・Editor/ChartEditor) に使う Dear ImGui と ImGuiColorTextEdit。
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
	# 並べ方は Editor/ChartEditor が editor_layout.ini に読み書きする)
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

# 譜面の数式 (math_expr。デモの exe は作らない)
add_subdirectory("${TMG_ROOT_DIR}/math_expr_jit_cpp" "${CMAKE_CURRENT_BINARY_DIR}/math_expr_jit_cpp" EXCLUDE_FROM_ALL)

# ---------------------------------------------------------------------------
# ゲーム
# ---------------------------------------------------------------------------
# (src/Sdl/ は SDL3 のラッパー。src/Sdl/shaders/SpriteShaders.h はシェーダーを変換したもの: compile_shaders.sh)
file(GLOB_RECURSE GAME_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp" "${CMAKE_CURRENT_SOURCE_DIR}/src/*.h")

add_executable(TaikoManyGimmicks WIN32 ${GAME_SOURCES})
source_group(TREE "${CMAKE_CURRENT_SOURCE_DIR}" FILES ${GAME_SOURCES})

target_include_directories(TaikoManyGimmicks PRIVATE
	"${CMAKE_CURRENT_SOURCE_DIR}/third_party"    # nlohmann/json.hpp, stb_image.h など
	"${CMAKE_CURRENT_SOURCE_DIR}/src"
	"${TMG_ROOT_DIR}")                           # resource.h

target_link_libraries(TaikoManyGimmicks PRIVATE ${TMG_SDL3} ${TMG_FREETYPE} math_expr tmg_lua Threads::Threads)
if(TMG_VULKAN_VIDEO)
	target_link_libraries(TaikoManyGimmicks PRIVATE Vulkan::Headers)
	target_compile_definitions(TaikoManyGimmicks PRIVATE TMG_VULKAN_VIDEO=1 VULKAN_HPP_DISPATCH_LOADER_DYNAMIC=1)
endif()
if(TMG_EDITOR)
	target_link_libraries(TaikoManyGimmicks PRIVATE tmg_imgui)
	target_compile_definitions(TaikoManyGimmicks PRIVATE TMG_EDITOR=1)
endif()

# プリコンパイルヘッダー: 標準ライブラリのヘッダー (src/Pch.h) を 1 回だけコンパイルして、全部のソースで使い回す。
# -DTMG_PCH=OFF で使わない (ヘッダーの #include 漏れを確かめるとき)
option(TMG_PCH "標準ライブラリのヘッダーをプリコンパイルする" ON)
if(TMG_PCH)
	target_precompile_headers(TaikoManyGimmicks PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/src/Pch.h")
endif()

if(WIN32)
	# 文字セットは元の vcxproj と同じくマルチバイト (UNICODE は定義しない。Win32 API は W 版を明示して呼ぶ)。
	# min / max のマクロは使わない
	target_compile_definitions(TaikoManyGimmicks PRIVATE NOMINMAX _CRT_SECURE_NO_WARNINGS)
	target_link_libraries(TaikoManyGimmicks PRIVATE dwmapi)
	if(MSVC)
		# アイコン (Resource.rc) と、プロセスのコードページを UTF-8 にするマニフェスト
		# (Resource.rc はビルドのフォルダに写して使う。ソースのフォルダの外のファイルは、作るファイルの名前がフルパス
		#  (C_/Users/…/Resource.rc.res) になり、パスに日本語 (デスクトップなど) があるとリンカーが開けない。
		#  写したものが読む resource.h・TaikoManyGimmicks.ico は、インクルードの場所 (TMG_ROOT_DIR) から探す)
		configure_file("${TMG_ROOT_DIR}/Resource.rc" "${CMAKE_CURRENT_BINARY_DIR}/Resource.rc" COPYONLY)
		target_sources(TaikoManyGimmicks PRIVATE
			"${CMAKE_CURRENT_BINARY_DIR}/Resource.rc"
			"${CMAKE_CURRENT_SOURCE_DIR}/manifest/ActiveCodePageUTF8.manifest")
	else()
		# MinGW: Resource.rc (UTF-16・winres.h) は読めないので、同じ内容の .rc を作る
		file(TO_CMAKE_PATH "${TMG_ROOT_DIR}" TMG_ROOT)
		file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/tmg_mingw.rc"
			"#include \"${TMG_ROOT}/resource.h\"\n"
			"IDI_ICON1 ICON \"${TMG_ROOT}/TaikoManyGimmicks.ico\"\n"
			"1 24 \"${CMAKE_CURRENT_SOURCE_DIR}/manifest/ActiveCodePageUTF8.manifest\"\n")
		target_sources(TaikoManyGimmicks PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/tmg_mingw.rc")
		target_link_options(TaikoManyGimmicks PRIVATE -static)
	endif()
endif()

if(MSVC)
	# ソースは UTF-8 (BOM の無いファイルもある)。実行時の文字列も UTF-8
	target_compile_options(TaikoManyGimmicks PRIVATE /utf-8 /MP)
	# Release でも PDB (x64/Release/TaikoManyGimmicks.pdb) を作る (落ちたときに、関数の名前と行で調べられるように)。
	# 最適化はそのまま。/DEBUG を付けると外れる /OPT:REF・/OPT:ICF (使わない関数を除く・同じ中身の関数をまとめる) を付け直す。
	# /FS: Ninja で並べてコンパイルしても、同じ PDB に書ける
	target_compile_options(TaikoManyGimmicks PRIVATE $<$<CONFIG:Release>:/Zi /FS>)
	target_link_options(TaikoManyGimmicks PRIVATE $<$<CONFIG:Release>:/DEBUG /OPT:REF /OPT:ICF /INCREMENTAL:NO>)
else()
	target_compile_options(TaikoManyGimmicks PRIVATE -finput-charset=UTF-8 -fexec-charset=UTF-8)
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

# exe と一緒に配る説明書 (遊ぶ人・譜面やスキンを作る人向け。dist/README.txt・TMG_FORMAT.md・EDITOR.md・SKIN_SCRIPT.md) を、exe の隣の Docs フォルダに写す。
# ビルドのたびに、変わったものだけ写す (説明書だけを直したときも写るように、exe のリンクとは別の小さなターゲットにする)
set(TMG_BUNDLED_DOCS
	"${CMAKE_CURRENT_SOURCE_DIR}/dist/README.txt"
	"${CMAKE_CURRENT_SOURCE_DIR}/TMG_FORMAT.md"
	"${CMAKE_CURRENT_SOURCE_DIR}/EDITOR.md"
	"${CMAKE_CURRENT_SOURCE_DIR}/SKIN_SCRIPT.md")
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
