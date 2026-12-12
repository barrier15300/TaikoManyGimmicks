#!/bin/sh
# このフォルダの C++ (WebAssembly のスキンの要素) を ../Elements/<名前>.wasm にする (Linux・macOS)
#
# WASI SDK (https://github.com/WebAssembly/wasi-sdk/releases) の clang++ を使う。展開したフォルダを
# 環境変数 WASI_SDK_PATH に書く (省くと /opt/wasi-sdk)。
#   WASI_SDK_PATH=~/wasi-sdk sh Skins/Default/Wasm/build.sh [名前…]
set -e
cd "$(dirname "$0")"
SDK="${WASI_SDK_PATH:-/opt/wasi-sdk}"
NAMES="${*:-senotes hit_back flying_notes soul_explosion hit_front}"
for name in $NAMES; do
	# (-mexec-model=reactor: 読むときに本体が _initialize を呼び、C++ のグローバル変数を初期化する)
	"$SDK/bin/clang++" --target=wasm32-wasip1 -mexec-model=reactor -std=c++20 -O2 -fno-exceptions -fno-rtti -Wl,--strip-all \
		-o "../Elements/$name.wasm" "$name.cpp"
	echo "$name.wasm ($(wc -c < "../Elements/$name.wasm") バイト)"
done
