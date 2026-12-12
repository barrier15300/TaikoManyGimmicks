#!/bin/sh
# Sprite.hlsl (2D の描画)・Effect.hlsl (レイヤーのエフェクト)・Mesh.hlsl (メッシュの頂点シェーダー) を DXC で SPIR-V (Vulkan) と
# DXIL (Direct3D 12) にして、SpriteShaders.h・EffectShaders.h・MeshShaders.h (C++ の配列) を作る。
# シェーダーを変えたときだけ実行する (作った .h はリポジトリに入れる。ビルドに DXC は要らない)。
#
#   DXC:      SPIR-V を作れる dxc (Vulkan SDK の Bin/dxc、https://github.com/microsoft/DirectXShaderCompiler/releases の dxc など)
#   DXC_DXIL: 署名した DXIL を作れる dxc (同じフォルダに dxil.dll があるもの。Windows SDK の bin/<版>/x64/dxc.exe など。省くと DXC)
#   使い方: DXC=/path/to/dxc DXC_DXIL=/path/to/dxc.exe ./compile_shaders.sh
set -eu
cd "$(dirname "$0")"
DXC="${DXC:-dxc}"
DXC_DXIL="${DXC_DXIL:-$DXC}"
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

# 1 つのシェーダー: 種類 (vs・ps) 入口 定義 ファイル 出す名前
compile() {
	"$DXC" -nologo -T "$1_6_0" -E "$2" -D "$3" -spirv -fspv-target-env=vulkan1.0 -Fo "$TMP/$5.spv" "$4"
	"$DXC_DXIL" -nologo -T "$1_6_0" -E "$2" -D "$3" -Wno-ignored-attributes -Fo "$TMP/$5.dxil" "$4"
}

array() { # 名前 ファイル
	printf 'inline constexpr std::uint8_t %s[] = {\n' "$1"
	od -An -v -tx1 "$2" | sed -e 's/ *$//' -e 's/^ */\t0x/' -e 's/ /, 0x/g' -e 's/$/,/'
	printf '};\n\n'
}

header() { # 元のファイル 出すファイル (名前 一時ファイルの名前)…
	SOURCE=$1
	OUT=$2
	shift 2
	{
		printf '%s\n' '#pragma once' \
			"// $SOURCE を compile_shaders.sh で変換したもの (手で書き換えない)" \
			'#include <cstdint>' '' 'namespace tmg::sdl::shaders {' ''
		while [ $# -gt 0 ]; do
			array "${1}Spirv" "$TMP/$2.spv"
			array "${1}Dxil" "$TMP/$2.dxil"
			shift 2
		done
		printf '%s\n' '} // namespace tmg::sdl::shaders'
	} > "$OUT"
	echo "wrote $OUT"
}

compile vs main VERTEX Sprite.hlsl sprite_vert
compile ps main FRAGMENT Sprite.hlsl sprite_frag
header Sprite.hlsl SpriteShaders.h kSpriteVertex sprite_vert kSpriteFragment sprite_frag

compile vs main VERTEX Effect.hlsl effect_vert
for entry in Blur Threshold DistanceH DistanceV Matrix; do
	compile ps "${entry}Main" FRAGMENT Effect.hlsl "effect_$entry"
done
header Effect.hlsl EffectShaders.h kEffectVertex effect_vert kEffectBlur effect_Blur kEffectThreshold effect_Threshold \
	kEffectDistanceH effect_DistanceH kEffectDistanceV effect_DistanceV kEffectMatrix effect_Matrix

compile vs main VERTEX Mesh.hlsl mesh_vert
header Mesh.hlsl MeshShaders.h kMeshVertex mesh_vert
