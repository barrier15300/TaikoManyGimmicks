#!/bin/sh
# このフォルダの HLSL (スキンのカスタムシェーダー) を、<名前>.spv (Vulkan) と <名前>.dxil (Direct3D 12) にする (Linux・macOS)
# (tmg_mesh.hlsli を #include したものは頂点シェーダー (vs_6_0)、ほかはエフェクト (ピクセルシェーダー。ps_6_0) として変換する)
#
# DXC (https://github.com/microsoft/DirectXShaderCompiler/releases) を使う。dxc を環境変数 DXC に書く (省くと PATH の dxc)。
# .dxil は、署名できる dxc (libdxil.so・dxil.dll が一緒にあるもの) で作る。別の dxc を使うなら DXC_DXIL に書く。
#   DXC=~/dxc/bin/dxc sh Skins/Default/Shaders/build.sh [名前…]
set -e
cd "$(dirname "$0")"
DXC="${DXC:-dxc}"
DXC_DXIL="${DXC_DXIL:-$DXC}"
if [ $# -gt 0 ]; then NAMES="$*"; else NAMES=$(for f in *.hlsl; do basename "$f" .hlsl; done); fi
for name in $NAMES; do
	if grep -q 'tmg_mesh\.hlsli' "$name.hlsl"; then TARGET=vs_6_0; else TARGET=ps_6_0; fi
	"$DXC" -nologo -T "$TARGET" -E main -spirv -fspv-target-env=vulkan1.0 -Fo "$name.spv" "$name.hlsl"
	"$DXC_DXIL" -nologo -T "$TARGET" -E main -Wno-ignored-attributes -Fo "$name.dxil" "$name.hlsl"
	echo "$name.spv・$name.dxil"
done
