#!/bin/sh
# Stft.hlsl (譜面エディターのスペクトログラムの計算シェーダー) を SPIR-V (Vulkan) と DXIL (Direct3D 12) にして、StftShaders.h (C++ の配列) を作る。
# シェーダーを変えたときだけ実行する (作った StftShaders.h はリポジトリに入れる。ビルドに DXC は要らない)。
#
#   DXC:      SPIR-V を作れる dxc (Vulkan SDK の Bin/dxc など)
#   DXC_DXIL: 署名した DXIL を作れる dxc (Windows SDK の bin/<版>/x64/dxc.exe など。同じフォルダに dxil.dll があるもの。省くと DXC)
#   使い方: DXC=/path/to/dxc DXC_DXIL=/path/to/dxc.exe ./compile_compute.sh
set -eu
cd "$(dirname "$0")"
DXC="${DXC:-dxc}"
DXC_DXIL="${DXC_DXIL:-$DXC}"
OUT=StftShaders.h
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

"$DXC" -nologo -T cs_6_0 -E main -spirv -fspv-target-env=vulkan1.0 -Fo "$TMP/stft.spv" Stft.hlsl
"$DXC_DXIL" -nologo -T cs_6_0 -E main -Fo "$TMP/stft.dxil" Stft.hlsl

array() { # 名前 ファイル
	printf 'inline constexpr std::uint8_t %s[] = {\n' "$1"
	od -An -v -tx1 "$2" | sed -e 's/ *$//' -e 's/^ */\t0x/' -e 's/ /, 0x/g' -e 's/$/,/'
	printf '};\n\n'
}

{
	printf '%s\n' '#pragma once' \
		'// Stft.hlsl を compile_compute.sh で変換したもの (手で書き換えない)' \
		'#include <cstdint>' '' 'namespace tmg::sdl::shaders {' ''
	array kStftSpirv "$TMP/stft.spv"
	array kStftDxil "$TMP/stft.dxil"
	printf '%s\n' '} // namespace tmg::sdl::shaders'
} > "$OUT"
echo "wrote $OUT"
