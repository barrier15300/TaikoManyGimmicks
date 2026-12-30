#!/bin/bash
# Builds the game on Linux, including WSL.
#
#   bash build_tmg.sh [release|debug] [options for cmake]
#
#   bash build_tmg.sh                          x64/Release/TaikoManyGimmicks
#   bash build_tmg.sh debug                    x64/Debug/TaikoManyGimmicks
#   bash build_tmg.sh release -DTMG_TESTS=ON   with an option of CMakeLists.txt
#
# The build folder is out/build/linux-release (or linux-debug), the same as the CMake presets.
# On WSL, when the source is on a Windows disk (/mnt/c/...), it is in ~/.cache/TaikoManyGimmicks instead:
# WSL reads and writes Windows disks slowly, which makes configuring and linking take several times longer.
set -e
cd "$(dirname "${BASH_SOURCE[0]}")"
ROOT=$PWD

TYPE=Release
case "${1:-}" in
	release) shift ;;
	debug) TYPE=Debug; shift ;;
esac

BUILD="$ROOT/out/build/linux-${TYPE,,}"
if [[ -n "${WSL_DISTRO_NAME:-}" && "$ROOT" == /mnt/[a-z]/* ]]; then
	# (one folder for each copy of the source)
	BUILD="${XDG_CACHE_HOME:-$HOME/.cache}/TaikoManyGimmicks/$(printf %s "$ROOT" | sha1sum | cut -c1-8)/linux-${TYPE,,}"
fi
echo "Build folder: $BUILD"

# Ninja keeps more compilers busy than make. (CMake cannot change the generator of a folder that is already configured)
GENERATOR=()
if [[ ! -f "$BUILD/CMakeCache.txt" ]] && command -v ninja > /dev/null; then
	GENERATOR=(-G Ninja)
fi

cmake -S "$ROOT" -B "$BUILD" -DCMAKE_BUILD_TYPE="$TYPE" "${GENERATOR[@]}" "$@"
cmake --build "$BUILD" -j "$(nproc)"
echo
echo "Built x64/$TYPE/TaikoManyGimmicks"
