# このフォルダの HLSL (スキンのカスタムシェーダー) を、<名前>.spv (Vulkan) と <名前>.dxil (Direct3D 12) にする (Windows)
# (tmg_mesh.hlsli を #include したものは頂点シェーダー (vs_6_0)、ほかはエフェクト (ピクセルシェーダー。ps_6_0) として変換する)
#
# DXC (https://github.com/microsoft/DirectXShaderCompiler/releases) を使う。展開したフォルダの bin\x64\dxc.exe を
# 環境変数 DXC に書くか、-Dxc で渡す (省くと PATH の dxc)。.dxil は、同じフォルダに dxil.dll がある dxc で作る
# (無いと署名されず、Direct3D 12 で使えない。SPIR-V を作れない dxc (Windows SDK のもの) なら、.dxil だけを -DxcDxil に渡す)。
#   pwsh Skins/Default/Shaders/build.ps1 [-Dxc C:\dxc\bin\x64\dxc.exe] [-Names wave]
param([string]$Dxc = $(if ($env:DXC) { $env:DXC } else { "dxc" }), [string]$DxcDxil = $(if ($env:DXC_DXIL) { $env:DXC_DXIL } else { "" }), [string[]]$Names = @())
$ErrorActionPreference = "Stop"
if (-not $DxcDxil) { $DxcDxil = $Dxc }
if ($Names.Count -eq 0) { $Names = Get-ChildItem $PSScriptRoot -Filter *.hlsl | ForEach-Object { $_.BaseName } }
foreach ($name in $Names) {
	$source = Join-Path $PSScriptRoot "$name.hlsl"
	$target = if (Select-String -Path $source -Pattern 'tmg_mesh\.hlsli' -Quiet) { "vs_6_0" } else { "ps_6_0" }
	& $Dxc -nologo -T $target -E main -spirv '-fspv-target-env=vulkan1.0' -Fo (Join-Path $PSScriptRoot "$name.spv") $source
	if ($LASTEXITCODE -ne 0) { throw "$name.hlsl を SPIR-V にできませんでした" }
	& $DxcDxil -nologo -T $target -E main -Wno-ignored-attributes -Fo (Join-Path $PSScriptRoot "$name.dxil") $source
	if ($LASTEXITCODE -ne 0) { throw "$name.hlsl を DXIL にできませんでした" }
	"$name.spv・$name.dxil"
}
