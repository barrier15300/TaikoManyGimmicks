# このフォルダの C++ (WebAssembly のスキンの要素) を ../Elements/<名前>.wasm にする (Windows)
#
# WASI SDK (https://github.com/WebAssembly/wasi-sdk/releases) の clang++ を使う。展開したフォルダを
# 環境変数 WASI_SDK_PATH に書くか、-WasiSdk で渡す。
#   pwsh Skins/Default/Wasm/build.ps1 -WasiSdk C:\wasi-sdk
param([string]$WasiSdk = $env:WASI_SDK_PATH, [string[]]$Names = @("senotes", "hit_back", "flying_notes", "soul_explosion", "hit_front"))
$ErrorActionPreference = "Stop"
if (-not $WasiSdk) { throw "WASI SDK のフォルダを、環境変数 WASI_SDK_PATH に書くか、-WasiSdk で渡してください" }
$clang = Join-Path $WasiSdk "bin\clang++.exe"
if (-not (Test-Path $clang)) { throw "$clang がありません" }
foreach ($name in $Names) {
	$out = Join-Path $PSScriptRoot "..\Elements\$name.wasm"
	# (-mexec-model=reactor: 読むときに本体が _initialize を呼び、C++ のグローバル変数を初期化する。
	#  '-Wl,--strip-all' は引用符で囲む: 囲まないと PowerShell が「,」を配列の区切りと読み、読み込みのエラーになる)
	& $clang --target=wasm32-wasip1 -mexec-model=reactor -std=c++20 -O2 -fno-exceptions -fno-rtti '-Wl,--strip-all' `
		-o $out (Join-Path $PSScriptRoot "$name.cpp")
	if ($LASTEXITCODE -ne 0) { throw "$name.cpp をビルドできませんでした" }
	"$name.wasm ($((Get-Item $out).Length) バイト)"
}
