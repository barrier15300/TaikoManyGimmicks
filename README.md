# TaikoManyGimmicks
<img width="320" height="320" alt="941_20221022134323" src="https://github.com/user-attachments/assets/448347e2-5ba0-46d5-af91-8c2ea1d376b4" />

A taiko rhythm game simulator with a large number of chart gimmicks.

## Projects
The repository contains two versions of the game:

| Version | Sources | Build | Executable |
|---|---|---|---|
| Current | `src/` | `CMakeLists.txt` | `x64/<Configuration>/TaikoManyGimmicks.exe` |
| Legacy | `Legacy/src/` | `Legacy/TaikoManyGimmicks.vcxproj` (in `TaikoManyGimmicks.slnx`) | `Legacy/<Configuration>/TaikoManyGimmicks_Legacy.exe` |

The current version is a rewrite of the legacy code with a clearer structure (C++20), with fixes and new features added. It runs on Windows and Linux. Its design notes are in [REFACTORED.md](REFACTORED.md) (in Japanese). The main changes in each release are in [CHANGELOG.md](CHANGELOG.md), and the full list is in [CHANGELOG_DETAIL.md](CHANGELOG_DETAIL.md) (both in Japanese). Until 2026-11-26 the current version was in the `refactored/` folder and the legacy version was at the top level.

## How to Build
### Requirements
- Windows: Visual Studio 2026 with the "Desktop development with C++" workload (it includes CMake)
- Linux (current version only): GCC 13 or later, CMake 3.24 or later, FreeType, the development packages that SDL3 needs, and a Vulkan driver
- A good knowledge of C++ (not recommended for beginners)

### Clone the Repository
Clone the repository from the command line:
```cli
git clone https://github.com/barrier15300/TaikoManyGimmicks
```
You can also clone it from Visual Studio 2026.

### Build the Current Version (Windows)
1. In Visual Studio 2026, choose **File > Open > Folder** and open the repository folder.
2. Choose the `Windows Debug` or `Windows Release` configuration in the toolbar.
3. Select `TaikoManyGimmicks.exe` as the startup item, then press F5 to build and run.

To build without opening Visual Studio, run `build_tmg.bat` in the repository folder. It works in a plain Command Prompt or PowerShell:
```cli
.\build_tmg.bat
.\build_tmg.bat debug
```
It uses the compiler and the CMake of Visual Studio, and the same build folders as Visual Studio (`out/build/windows-release` and `out/build/windows-debug`). Options after `release` or `debug` go to `cmake --preset`, for example `.\build_tmg.bat release -DTMG_TESTS=ON`.

To run CMake yourself, use the "x64 Native Tools Command Prompt for VS". The game is 64-bit only, and the "Developer Command Prompt for VS" compiles for 32-bit by default. If you configured with a 32-bit compiler once, add `--fresh` to configure again:
```cli
cmake --preset windows-release --fresh
cmake --build --preset windows-release
```

The first build downloads the sources of SDL3, FreeType, RmlUi and other libraries and builds them into the executable, so it needs an internet connection. The executable is written to `x64/<Configuration>/` (for example, `x64/Debug/`). The build also copies the `Skins` and `Languages` folders next to it.

### Build the Current Version (Linux)
Install the requirements (Ubuntu / Debian):
```sh
sudo apt install build-essential cmake ninja-build pkg-config libfreetype-dev fonts-noto-cjk \
  libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxkbcommon-dev \
  libwayland-dev libdecor-0-dev libasound2-dev libpulse-dev libvulkan-dev
```

Build (in the repository folder):
```sh
bash build_tmg.sh
bash build_tmg.sh debug
```
It builds with Ninja if it is installed, or with make. Options after `release` or `debug` go to `cmake`. The build folder is `out/build/linux-release` (or `linux-debug`).

On WSL, when the repository is on a Windows disk (`/mnt/c/...`), the script puts the build folder in `~/.cache/TaikoManyGimmicks` instead. WSL reads and writes Windows disks slowly, which makes configuring and linking take several times longer. You can delete that folder at any time.

You can also run CMake yourself:
```sh
cmake --preset linux-release
cmake --build --preset linux-release -j$(nproc)
```

The first build downloads the sources of SDL3, RmlUi and other libraries and builds them into the executable. The executable is written to `x64/Release/TaikoManyGimmicks`. To draw Japanese text, the game needs a Japanese font: it uses one that fontconfig finds (such as `fonts-noto-cjk`), or the font file named by the `TMG_FONT` environment variable.

### Run the Tests
The `tests/` folder has component tests for chart parsing, conversion, and text helpers. They need no window, sound device, or chart files. They are off by default. In the "x64 Native Tools Command Prompt for VS" (or a shell on Linux, with `linux-release`):
```sh
cmake --preset windows-release -DTMG_TESTS=ON
cmake --build --preset windows-release --target tmg_tests
ctest --test-dir out/build/windows-release --output-on-failure
```

### Build the Legacy Version (Windows)
1. Open `TaikoManyGimmicks.slnx` in Visual Studio 2026.
2. Press F5, or click the green triangle button on the toolbar, to build and run.

The executable is written to `Legacy/<Configuration>/` (for example, `Legacy/Debug/`).

## Run and Debug
The game loads its skin from the `Skins` folder in the working directory, which is the folder that contains the executable by default. Put charts (`.tja` / `.tmg`) in a `Songs` folder in the same place.

The build of the current version copies `Skins` next to the executable. The legacy build does not: copy the `Skins` folder into `Legacy/<Configuration>/` yourself, or the legacy version throws an "out of range" exception at startup.

The current version keeps its settings and key bindings in `config.json` in the working directory. If `config.json` does not exist, it reads the `config.ini` and `keyconfig.ini` files of earlier versions (if they exist) and creates `config.json` from them.

## Modding
If you want to modify the game, start from the current version in `src/`. The legacy code in `Legacy/src/` is hard to extend.

## Dependencies
The legacy version uses DxLib (NuGet package `DxLib.vc`). NuGet sets it up automatically when you build.

The current version does not use DxLib. On both Windows and Linux, it uses its own thin wrapper around SDL3 in `src/Sdl/`, built on these libraries:

- SDL3 (window, input, audio, and drawing through SDL_GPU: Direct3D 12 or Vulkan on Windows, Vulkan on Linux). CMake downloads and builds it.
- FreeType (text). On Windows, CMake downloads and builds it. On Linux, the system package is used.
- RmlUi (look and text input of the settings screen and the chart editor). CMake downloads and builds it.
- nlohmann::json (settings file), stb_image, stb_vorbis, dr_wav, dr_mp3, dr_flac, cgltf and ufbx (3D models for skins). These single-file libraries are included in `third_party/`.
- math_expr (chart formulas) in `math_expr_jit_cpp/`.
