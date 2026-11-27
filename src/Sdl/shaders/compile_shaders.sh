#!/bin/sh
# Sprite.hlsl を DXC で SPIR-V (Vulkan) と DXIL (Direct3D 12) にして、SpriteShaders.h (C++ の配列) を作る。
# シェーダーを変えたときだけ実行する (作った SpriteShaders.h はリポジトリに入れる。ビルドに DXC は要らない)。
#
#   DXC: https://github.com/microsoft/DirectXShaderCompiler/releases (Linux 版または Windows 版の dxc)
#   使い方: DXC=/path/to/dxc ./compile_shaders.sh   (DXC を省くと PATH の dxc)
set -eu
cd "$(dirname "$0")"
DXC="${DXC:-dxc}"
OUT=SpriteShaders.h
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

"$DXC" -nologo -T vs_6_0 -E main -D VERTEX -spirv -fspv-target-env=vulkan1.0 -Fo "$TMP/vert.spv" Sprite.hlsl
"$DXC" -nologo -T ps_6_0 -E main -D FRAGMENT -spirv -fspv-target-env=vulkan1.0 -Fo "$TMP/frag.spv" Sprite.hlsl
"$DXC" -nologo -T vs_6_0 -E main -D VERTEX -Wno-ignored-attributes -Fo "$TMP/vert.dxil" Sprite.hlsl
"$DXC" -nologo -T ps_6_0 -E main -D FRAGMENT -Wno-ignored-attributes -Fo "$TMP/frag.dxil" Sprite.hlsl

array() { # 名前 ファイル
	printf 'inline constexpr std::uint8_t %s[] = {\n' "$1"
	od -An -v -tx1 "$2" | sed -e 's/ *$//' -e 's/^ */\t0x/' -e 's/ /, 0x/g' -e 's/$/,/'
	printf '};\n\n'
}

{
	printf '%s\n' '#pragma once' \
		'// Sprite.hlsl を compile_shaders.sh で変換したもの (手で書き換えない)' \
		'#include <cstdint>' '' 'namespace tmg::sdl::shaders {' ''
	array kSpriteVertexSpirv "$TMP/vert.spv"
	array kSpriteFragmentSpirv "$TMP/frag.spv"
	array kSpriteVertexDxil "$TMP/vert.dxil"
	array kSpriteFragmentDxil "$TMP/frag.dxil"
	printf '%s\n' '} // namespace tmg::sdl::shaders'
} > "$OUT"
echo "wrote $OUT"
