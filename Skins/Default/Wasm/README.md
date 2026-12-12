# C++ のスキンの要素をビルドする（WebAssembly）

このフォルダには、Default スキンの要素のうち C++ で書いたもののソースが入っています。ビルドすると、スキンの `Elements` フォルダに `<名前>.wasm` ができます。

| ファイル | 中身 |
|---|---|
| `senotes.cpp`・`hit_back.cpp`・`hit_front.cpp`・`flying_notes.cpp`・`soul_explosion.cpp` | 要素のソース（それぞれ `Elements/<名前>.wasm` になる） |
| `tmg_skin.h` | ゲームの関数を C++ から使うためのヘッダー |
| `hits.h`・`layout.h` | 要素どうしで共通の処理 |
| `build.ps1`（Windows）・`build.sh`（Linux・macOS） | ビルドする台本 |

ビルドしたものは、もう `Elements` に入っています。スキンで遊ぶだけなら、ここは要りません。C++ のソースを書き換えたいときや、自分で要素を足したいときに使います。

- C++ をビルドせずに書き換えたいときは、同じ動きの Lua 版（`Elements/senotes.lua` など）を使えます。`skinconfig.json` の `elems` の `Elements/senotes.wasm` を `Elements/senotes.lua` に戻して、Lua のほうを書き換えてください。
- 関数の一覧と書き方は、ゲームのフォルダの `Docs/SKIN_SCRIPT.md` の 8 章「WebAssembly（C++ など）で書く」にあります。

## 要るもの

- **WASI SDK**：WebAssembly 用の clang++ と、C・C++ の標準ライブラリがひとまとめになったものです。
  - 配っている所：<https://github.com/WebAssembly/wasi-sdk/releases>
  - WASI SDK 34（Linux）と 35（Windows）で確かめています。新しい版でも、そのまま使えるはずです。
  - ダウンロードは 700MB 近く、展開すると 1.5GB ほどになります。
- **Windows**：PowerShell（Windows に入っている Windows PowerShell と、PowerShell 7 のどちらでもかまいません）と、`tar`（Windows 10 以降に入っています）。
- **Linux・macOS**：`sh` と `tar`。

## 1. WASI SDK を入れる

### Windows

1. 配っている所の「Assets」から、`wasi-sdk-<版>-x86_64-windows.tar.gz` を落とします（ARM の PC なら `arm64-windows`）。
2. PowerShell で展開します。次の例では `C:\` に展開します：

   ```
   tar -xf $HOME\Downloads\wasi-sdk-35.0-x86_64-windows.tar.gz -C C:\
   ```

   `C:\wasi-sdk-35.0-x86_64-windows` ができて、その中に `bin\clang++.exe` があれば入りました。このフォルダを、この先「WASI SDK のフォルダ」と呼びます。
3. （してもしなくてもよい）毎回フォルダを書かずに済むように、環境変数 `WASI_SDK_PATH` に覚えさせます。書いたら、PowerShell を開き直してください：

   ```
   [Environment]::SetEnvironmentVariable("WASI_SDK_PATH", "C:\wasi-sdk-35.0-x86_64-windows", "User")
   ```

### Linux・macOS

1. `wasi-sdk-<版>-x86_64-linux.tar.gz` を落とします（ARM なら `arm64-linux`。macOS は `arm64-macos`（Apple シリコン）か `x86_64-macos`）。
2. 展開します：

   ```
   tar -xf wasi-sdk-35.0-x86_64-linux.tar.gz -C ~
   ```

   `~/wasi-sdk-35.0-x86_64-linux/bin/clang++` があれば入りました。
3. `build.sh` は、環境変数 `WASI_SDK_PATH` の WASI SDK のフォルダを使います（書かなければ `/opt/wasi-sdk`）。いつも使うなら `~/.bashrc` などに書いておきます：

   ```
   export WASI_SDK_PATH=~/wasi-sdk-35.0-x86_64-linux
   ```

## 2. ビルドする

ゲームのフォルダ（`Skins` があるフォルダ）で動かします。

### Windows（PowerShell）

```
Set-ExecutionPolicy -Scope Process Bypass
.\Skins\Default\Wasm\build.ps1 -WasiSdk C:\wasi-sdk-35.0-x86_64-windows
```

- 1 行目は、この PowerShell の窓の中だけ、台本を動かせるようにするものです（窓を閉じると元に戻ります）。インターネットから落とした zip から出したファイルは、そのままだと動かせないことがあるためです。
- `WASI_SDK_PATH` を書いてあれば、`-WasiSdk …` は省けます。

### Linux・macOS

```
WASI_SDK_PATH=~/wasi-sdk-35.0-x86_64-linux sh Skins/Default/Wasm/build.sh
```

### できたもの

うまくいくと、次のように出て、`Skins/Default/Elements` の `.wasm` が新しくなります：

```
senotes.wasm (1535 バイト)
hit_back.wasm (2634 バイト)
flying_notes.wasm (12231 バイト)
soul_explosion.wasm (2416 バイト)
hit_front.wasm (2280 バイト)
```

- 何も指定しないと、上の 5 つをビルドします。一部だけビルドするときは、名前を並べます。Windows は `-Names senotes, hit_back`、Linux・macOS は `sh Skins/Default/Wasm/build.sh senotes hit_back` です。
- ソースを書き換えていなければ、できる `.wasm` は入っていたものと同じです。

## 3. ゲームで確かめる

- ゲームを起動したまま、F6 でスキンを読み直すと、新しい `.wasm` が使われます。
- 読めなかったときや、動いている間のエラーは、画面の下に出ます。`printf` や `std::cout` で書いたものと一緒に、exe の隣の `Skin.log` にも残ります。

## 自分の要素を足す

1. このフォルダに `<名前>.cpp` を作り、`#include "tmg_skin.h"` を書きます。書き方の見本は、`SKIN_SCRIPT.md` の 8 章（`judge_count` の例）にあります。
2. その名前を指定してビルドします：

   ```
   .\Skins\Default\Wasm\build.ps1 -Names judge_count
   ```

   `WASI_SDK_PATH` を書いていなければ、`-WasiSdk …` も付けます。Linux・macOS では `sh Skins/Default/Wasm/build.sh judge_count` です。
3. `skinconfig.json` で、その画面の `elems` に `"Elements/judge_count.wasm"` を足します。

自分のスキンを作るときは、`Skins/Default` をフォルダごと写して名前を変えます。中の `Wasm/build.ps1`・`build.sh` は、写した先のスキンの `Elements` に書き出します。

## うまくいかないとき

| 出たもの | 直し方 |
|---|---|
| 「このシステムではスクリプトの実行が無効になっている」など | 先に `Set-ExecutionPolicy -Scope Process Bypass` を打ってください。 |
| 「WASI SDK のフォルダを、環境変数 WASI_SDK_PATH に書くか、-WasiSdk で渡してください」 | `-WasiSdk` に WASI SDK のフォルダを書くか、`WASI_SDK_PATH` を書いてください。 |
| 「…\bin\clang++.exe がありません」 | `bin` の 1 つ上のフォルダ（`C:\wasi-sdk-35.0-x86_64-windows`）を書いてください。`bin` そのものや、展開した先（`C:\`）ではありません。 |
| `…/bin/clang++: not found`（Linux・macOS） | `WASI_SDK_PATH` が WASI SDK のフォルダを指しているか確かめてください。 |
| macOS で「開発元を検証できません」 | 展開したフォルダで `xattr -dr com.apple.quarantine .` を打ってから、もう一度ビルドしてください。 |
| `throw`・`try`・`dynamic_cast`・`typeid` のところでエラー | 例外と RTTI は使えません（`-fno-exceptions -fno-rtti` でビルドします）。失敗は戻り値で返してください。 |
| 自分で clang++ を呼んでビルドしたら、ゲームが読めない | `-mexec-model=reactor` を付けてください。ゲームは、読むときに `_initialize` を呼んで C++ のグローバル変数を初期化します。ほかの引数は `build.sh` と同じにしてください。 |

自分で clang++ を呼ぶときの引数は、次のとおりです：

```
clang++ --target=wasm32-wasip1 -mexec-model=reactor -std=c++20 -O2 -fno-exceptions -fno-rtti -Wl,--strip-all -o judge_count.wasm judge_count.cpp
```
