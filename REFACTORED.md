# TaikoManyGimmicks リファクタリング版

古い版（今は `Legacy/src/`。DxLib を使う）の処理を構造から書き直したものです。古い版のソースは変更していません。
2026-11-26 に、古い版を `Legacy/` に移し、この版をプロジェクトの直下に移しました（「Legacy 移行」。それより前の記録の `refactored/…` は、今の直下の `…` です）。
第 2 段階として、FreedomBarrierStyle の疑似マルチスレッドと、旧 C# 版の `/` コマンドを取り込みました（後述）。
第 4 段階で、DxLib ハンドルのラッパー、譜面パーサーの作り直し（BaseTaikoProject 方式）、UTF-8 マニフェストなどを入れました（「第 4 段階の変更」）。
第 6 段階で、DxLib を SDL2 の互換レイヤーに置き換えて Windows と Linux で同じ作りにし、設定を config.json に、太鼓さん次郎の再現を EnvironmentMode に、譜面の数式を math_expr にしました（「第 6 段階で変えた点」）。
第 7 段階で、DxLib の互換レイヤーをやめて SDL3（描画は SDL_GPU）を直接包んだ `src/Sdl/` に移し、`bug.md` の不具合を直し、設定画面を作り直しました（「第 7 段階で変えた点」）。

- ビルド: 直下の `CMakeLists.txt`（Windows・Linux 共通）。古い版（`Legacy/TaikoManyGimmicks.vcxproj` と `Legacy/src/`。`TaikoManyGimmicks.slnx` で開く）とはフォルダを分けています。この版は `TaikoManyGimmicks.slnx` には入っていません
- 出力: `x64/<構成>/TaikoManyGimmicks.exe`（Linux は拡張子なし）。中間ファイルは `out/build/<構成名>/`。古い版は `Legacy/<構成>/TaikoManyGimmicks_Legacy.exe` に出ます（`Skins`・`Songs` は、それぞれの exe のフォルダに置く）
- ソースの分け方（CMake のターゲット。141〜143 回目）: 次の 7 つを静的ライブラリにし、残り（スキン・画面・演奏・録画・譜面エディターの画面など）を exe にしています。上のものは下のものだけを使います（下のライブラリから上のもの・exe の関数は呼べない。リンクで分かる）
  - `tmg_editor`（`src/Editor/`）: 譜面エディターの、ゲームに頼らない処理（文の行と時刻の対応・音符の書き換え・トランスフォームの値・文の色分け・キー・波形・スペクトログラム・BPM 推定）。`tmg_chart` と `tmg_gui`（キーと、文の色分けの型）を使う。エディターの画面（`src/EditorUi/` の `ChartEditor`）は、ゲームの状態（`GameContext`）を触るので exe に置く
  - `tmg_chart`（`src/Chart/`）: 譜面の読み込み（.tja・.tmg の解析、ヘッダ、書き方の確かめ `ChartLint`、.tja から .tmg への変換）。`tmg_core` を使う。設定とスキンは、読み方 `ChartReadOptions`（`EnvironmentMode`・`ConstantSCROLL` など設定の 7 つと、スキンの寸法 `SkinMetrics` の写し）として値で受け取る。ゲームでは `App/ChartSetup::ReadOptions` が設定とスキンから作る。読み込みの流れ（読み込み画面・スキンの切り替え・曲）は exe の `App/ChartLoader`
  - `tmg_core`（`src/Core/`）: 時計・キー入力・フェード・ダイアログ・スキンの寸法（`SkinMetrics`）・読み込んだ音（`SoundData`）など、画面の土台。`tmg_util` と `tmg_sdl` を使う
  - `tmg_gui`（`src/Gui/`）: 譜面エディターの画面の部品（ボタン・入力欄・表・ドッキング・テキスト欄。下の「画面の部品」）。`tmg_util` と `tmg_sdl` を使う。`-DTMG_EDITOR=OFF` なら作らない
  - `tmg_sdl`（`src/Sdl/`）: SDL3 のラッパー（下の「ビルドと SDL3 のラッパー」）。ゲームのほかのところは使わない
  - `tmg_util`（`src/Util/`）: 文字列・数・文字コード・ファイル・zip・SHA-256・外部のプログラム・数式など。SDL を使わない（`Platform.h` ではなく、標準ライブラリと OS のヘッダだけの `PlatformBase.h` を読む）
  - `tmg_thirdparty`（`src/ThirdParty/ThirdParty.cpp`）: 1 ファイルで完結するライブラリ（stb_image・stb_vorbis・dr_libs・cgltf）の本体
  - 部品の試験（`tests/`。179 回目）：上のライブラリだけをつないだ exe `tmg_tests`。画面・音・ファイルの譜面を使わず、文字列から読んだ譜面で、数・文字コード・数式、時刻と段の決まり、.tja から .tmg への変換、演奏中の命令の効く順（`EffectList`）、譜面エディターの文の書き換えを確かめる。`-DTMG_TESTS=ON` で構成したときだけ作る（README.md の「Run the Tests」）。組を足したら `tests/Main.cpp` の一覧にも足す（可変の静的変数を使わないので、自動では登録しない）
  - どれも同じ設定（インクルードの場所・マクロ・コンパイラーのオプション）でコンパイルします（INTERFACE のターゲット `tmg_common`）。プリコンパイルヘッダー（`src/Pch.h`。標準ライブラリと `windows.h`）は、ライブラリ・exe ごとに作ります
  - 取ってくるライブラリのうち、自分のプリコンパイルヘッダーを使うもの（SDL3・RmlUi）は、MSVC では `/utf-8` を付けてコンパイルします。プリコンパイルヘッダーには、ライブラリを置いた場所の絶対パスが UTF-8 で書かれるので、付いていないと、日本語の入ったフォルダ（「デスクトップ」など）の中ではコンパイルできません（C1083）。SDL3 は自分で付けていて、RmlUi には CMakeLists.txt で付けています

## ビルドと SDL3 のラッパー（src/Sdl）

描画・入力・音・ウィンドウは、SDL3 を直接包んだ `src/Sdl/` を Windows でも Linux でも使います（ミドルウェアを OS ごとに分けない。DxLib の互換レイヤーは使わない）。ゲームのコードは `Texture`・`RenderTarget`・`Font`・`Sound`・`TextInput` のクラスと、`gfx::`（描画）・`input::`（入力）・`sys::`（ウィンドウ・時刻）・`audio::`（音声の変換）の関数を使います（`Platform.h` が全部読み込む）。

- **Windows（Visual Studio 2026）:** 「フォルダーを開く」でプロジェクトの直下を開き、構成（`windows-debug` / `windows-release`。`CMakePresets.json`）を選んでビルドします。SDL3（3.4.20）・FreeType（2.13.3）・RmlUi（6.3）などは、初めてのビルドのときにソースを取ってきて一緒にビルドし、exe に入れます（インターネット接続が要る。DLL は要らない）。デバッグ時の作業フォルダは exe のフォルダです（古い版の vcxproj の `$(TargetDir)` と同じ）。コマンドラインなら `cmake --preset windows-release` → `cmake --build --preset windows-release`（「x64 Native Tools Command Prompt」で）
- **Windows（コマンドライン）:** `build_tmg.bat [release|debug] [cmake --preset に渡すもの]`。`vswhere` で Visual Studio を見つけ、64 ビットの環境（`VsDevCmd.bat -arch=amd64`）と、Visual Studio に入っている CMake・Ninja を選んでから、同じ構成（同じビルドフォルダー）でビルドします。「Developer Command Prompt」は初めの設定が 32 ビットなので、そこで直に `cmake --preset` を動かすと 32 ビットで構成されます。32 ビットでは Vulkan のヘッダーの型が変わってコンパイルできない（`binary '==': no operator found`）ので、CMakeLists.txt の始めで止めて、直し方を出します（一度 32 ビットで構成したフォルダーは、コンパイラーを覚えているので `--fresh` が要る。`build_tmg.bat` は自分で付ける）
- **Linux:**
  ```sh
  sudo apt install build-essential cmake ninja-build pkg-config libfreetype-dev fonts-noto-cjk \
    libx11-dev libxext-dev libxrandr-dev libxcursor-dev libxi-dev libxss-dev libxkbcommon-dev \
    libwayland-dev libdecor-0-dev libasound2-dev libpulse-dev libvulkan-dev
  bash build_tmg.sh          # Debug は bash build_tmg.sh debug
  ```
  `build_tmg.sh` は、Ninja があれば Ninja で、無ければ make でビルドします。WSL でソースが Windows 側のディスク（`/mnt/c`）にあるときは、ビルドのフォルダーを WSL の中（`~/.cache/TaikoManyGimmicks/<ソースの場所ごとの番号>/`。いつ消してもよい）に置きます。Windows 側のディスクは WSL からの読み書きが遅いからです（ダウンロードも含めた最初のビルドが 6 分 → 2 分。リンクは 36 秒 → 1 秒）。exe も WSL の中でリンクしてから、`x64/` に写します（ターゲット `tmg_copy_exe`）。`cmake --preset linux-release` → `cmake --build --preset linux-release -j$(nproc)` でもビルドできますが、フォルダーは `out/build/` のままです。
  SDL3・RmlUi などは Windows と同じく取ってきてビルドします（`-DTMG_SYSTEM_SDL3=ON` ならシステムの SDL3）。FreeType はシステムのものを使います（`-DTMG_FETCH_FREETYPE=ON` なら取ってくる）。描画に Vulkan のドライバが要ります（GPU が無い環境では Mesa の lavapipe でも動く）
- どちらも、実行ファイルのフォルダに `Skins` と `Songs` を置いて起動します。起動すると、作業フォルダを実行ファイルのフォルダに移します（`sys::MoveToExecutableFolder`。exe のアイコンに譜面を落としたとき・ショートカットから起動したときも、exe の横の `Skins`・`Songs`・`config.json` などを使う）。譜面のパスを引数に渡すとその譜面を開きます（`--record` も同じ。引数の相対パスは、移す前の作業フォルダから読む）
- ビルドの時間を縮めるために、次のことをしています（`CMakeLists.txt`）。
  - cl のデバッグ情報は、オブジェクトに入れます（`/Z7`）。`.pdb` に書く `/Zi` だと、並べて動いているコンパイルが 1 つの `.pdb` の順番を待ちます。exe の `.pdb` は、リンクのときに同じように作られます。
  - UI の文書を埋め込むソース（`UiFiles.cpp`）は、exe に直接入れずに、小さなターゲット `tmg_ui_files` に分けます。CMake は、作るソース（`add_custom_command`）のあるターゲットのコンパイルを、リンクするライブラリが全部できるまで始めないためです。exe に作るソースを足すときも、同じように分けてください。
  - 時間のかかるソース（`TMG_SLOW_SOURCES`）は、先に始めます。
  - WSL では、構成の間だけ、`PATH` から Windows 側のフォルダー（`/mnt/c/…`）を外します。SDL3 の確かめ（小さなプログラムを 200 回あまりコンパイルする）のたびに、遅いフォルダーを探すためです（構成が 60 秒 → 17 秒）。
- Visual Studio（日本語）でビルドしても、ヘッダーを書き換えたらそれを読むソースをコンパイルし直すように、cl はいつも英語（`VSLANG=1033`。`cmake -E env` を挟む）で動かし、Ninja がヘッダーの依存関係を読む接頭辞も英語に決めています（`CMakeLists.txt`。日本語の環境では、構成のときの接頭辞（Shift-JIS）とビルドのときの cl の出力（UTF-8）が合わず、依存関係が記録されなかった）
- 遊ぶ人向けの説明書（`dist/README.txt`・`TMG_FORMAT.md`・`EDITOR.md`・`SKIN_SCRIPT.md`）と変更履歴（要約の `CHANGELOG.md`・くわしい `CHANGELOG_DETAIL.md`）は、ビルドのたびに実行ファイルの隣の `Docs` へ写します（CMake のターゲット `tmg_bundled_docs`。変わったものだけ）。どれも、この README を見なくても読めるように書いています
- スキン（`Skins`）も、ビルドのたびに実行ファイルの隣へ写します（CMake のターゲット `tmg_skins`。`cmake/CopyNewer.cmake`）。無いものと、元のほうが新しいものだけなので、実行ファイルの隣のスキンを書き換えて試しているものは、元を書き換えるまで残ります
- 使うライブラリ: SDL3・FreeType（上のとおり）、設定画面（文書を並べて描く）と譜面エディター（部品の見た目と文字の入力）の RmlUi 6.3（MIT。初めてのビルドで取ってくる。描画・文字・入力は `src/Sdl/` につなぐので、付属のバックエンド・フォントのエンジン・プラグインは使わない。下の「UI の文書」）、`third_party/`（nlohmann::json 3.11.3、stb_image、stb_vorbis、dr_wav、dr_mp3、dr_flac、cgltf 1.15（3D のモデル。MIT）。1 ファイルで完結するもの。本体は `src/ThirdParty/ThirdParty.cpp` で 1 回だけ作る。.fbx を読む ufbx 0.24.0（MIT かパブリックドメイン。C のソース 1 つで、静的ライブラリ `tmg_ufbx` にする）も）、`../math_expr_jit_cpp`（譜面の数式）、スキンのカスタムシェーダーを変換する DXC（DirectX Shader Compiler v1.10.2611。ビルド済みのものを初めてのビルドのときに取ってきて、exe の隣の `tools/dxc` に写す（ゲームが使う外部のプログラムは `tools` に置く。`Util/ExternalTools`。137 回目までは exe の隣の `dxc`）。LLVM（NCSA）と、`dxil.dll` は Microsoft のライセンス（アプリと一緒に配ってよい）。ライセンスの文も一緒に写す）。譜面エディターは、166 回目に Dear ImGui と ImGuiColorTextEdit をやめて、RmlUi を使う自前の部品（`src/Gui/`）にしました（テキスト欄は ImGuiColorTextEdit を元に書き直したので、そのライセンスの文を `third_party/ImGuiColorTextEdit/LICENSE` に残しています）

OS で処理が違うところだけを `#ifdef _WIN32` で切り替えています（描画・入力・音・フォントは OS で分けない）:

| ファイル | Windows | それ以外（Linux） |
|---|---|---|
| `App/WinMain.cpp` | `WinMain` | `main`（引数を `sys::SetCommandLine` で渡す） |
| `Sdl/System.cpp` | 引数は `GetCommandLineW` から UTF-8 に。アイコンは exe のリソース。垂直同期の時刻（`sys::LastVBlank`。`Sdl/VBlankTracker.cpp` で VSync を待って測る。測れなければ DWM） | 引数は `main` のもの。垂直同期の時刻は取らない（リフレッシュレートだけで描く時刻を決める） |
| `App/Application.cpp` | ロケール `.UTF-8` | ロケール `C.UTF-8` |
| `Util/Encoding.cpp` | `MultiByteToWideChar` など | 自前の UTF-8 ⇔ UTF-32 と iconv（Shift-JIS） |
| `Util/ChildProcess.*` | `CreateProcessW`（引数を Windows の規則で囲む）とジョブオブジェクト | `posix_spawnp`（シェルを通さない）とプロセスグループ |
| `Record/Ffmpeg.cpp` | フォルダを指定したら `ffmpeg.exe` | `ffmpeg` |
| `Script/ShaderCompiler.cpp`（`Util/ExternalTools`） | `tools/dxc/dxc.exe`（`dxcompiler.dll`・`dxil.dll`。DXIL と SPIR-V） | `tools/dxc/bin/dxc`（`tools/dxc/lib/libdxcompiler.so`。SPIR-V） |
| `App/Updater.*` | System32 の `curl.exe`。パッケージは `TaikoManyGimmicks-windows.zip`。起動し直すのは `CreateProcessW`（ジョブから外す） | PATH の `curl`。パッケージは `TaikoManyGimmicks-linux.zip`（入れ替えたファイルに実行できる印を付け直す。exe はいつも）。起動し直すのは `posix_spawnp` |

`src/Sdl/` の動き:

- **描画（SDL_GPU）:** Windows は Direct3D 12（DXIL）か Vulkan、Linux は Vulkan（SPIR-V）。どれで描くかは設定 `RenderDriver`（Auto なら SDL が選ぶ。`SDL_CreateGPUDevice` に名前を渡し、作れなければ SDL が選ぶもので作り直して知らせる。環境変数 `SDL_GPU_DRIVER` があれば、そちらが勝つ。133 回目）。描画の命令と頂点をためて、`gfx::Present` のときに 1 つのコマンドバッファにまとめて送ります（画像の中身と頂点のコピー → 描画先ごとのレンダーパス → ゲームの画面をウィンドウに縦横比を保って拡大して写す）。ブレンド（`Normal`・`Alpha`・`Copy`）・明るさ・加える色・透明の扱い・描く範囲・補間（`Nearest` / `Bilinear`）は旧版（DxLib）と同じ意味です。シェーダーは色に透明度を掛けた形で返し、どのブレンドもその形で重ねます（`CreatePipelines`・`BlendState`。スキン用に足した `Add`・`Subtract`・`Multiply`・`Screen`・`Lighten`・`Darken` は描画先の透明度を変えない）。レイヤー（`gfx::BeginLayer`・`EndLayer`）とエフェクトは、113 回目のスキンの重ね方・エフェクトの項を見てください。透明度の無い画像は黒を透明にします（DxLib の既定の透過色と同じ）。シェーダーは `Sdl/shaders/Sprite.hlsl` を DXC で変換した `SpriteShaders.h`（エフェクトは `Effect.hlsl` を `EffectShaders.h` に、メッシュの頂点シェーダーは `Mesh.hlsl` を `MeshShaders.h` に。変換は `compile_shaders.sh`。ビルドに DXC は要らない）
- **文字:** 既定のフォントは、環境変数 `TMG_FONT` → Windows: Windows のフォントフォルダの MS ゴシック・メイリオ・游ゴシック / Linux: fontconfig で日本語に対応したフォント・よくある場所（Noto CJK・IPA・VL ゴシック・WSL から見える Windows のフォント）の順に探します。スキンのフォントファイルは `Font::AddFile` で登録し、`Font::Create` で名前（日本語名も）が一致すれば使います。無い文字は既定のフォントで描きます。縁取りは FreeType の Stroker で、太さ（`thick` が 7 以上）は輪郭を太らせて描きます
- **UI の文書（165 回目）:** 設定画面は、RmlUi で、HTML・CSS に近い書き方の文書（RML・RCSS。`src/Ui/`）から作ります。文書は exe に埋め込みます（`cmake/EmbedUiFiles.cmake`）。`ui::UiView`（`Sdl/UiView`）が文書 1 つを開き、値や一覧はデータモデル（文書の `{{ 名前 }}`・`data-for` など）で渡します。
  - 大きさ（187 回目）：設定画面は、スキンの画面の大きさ（rx・ry）ではなく、ウィンドウの画素の数で描きます（`Scene::FillsWindow`）。その間は、ゲームの画面（描く先）そのものをウィンドウの画素の数で作ります（`SceneDirector::FitScreen`。画面に入るとき・毎フレーム描く前に合わせる。出るとスキンの大きさに戻す）。なので、`gfx::ScreenWidth`・`ScreenHeight` とマウスの座標もその大きさで、拡大・縮小も左右の黒い帯もありません。どの画面でも出るもの（フェード・コマンドコンソール・デバッグ表示・知らせ・ダイアログ）は、`skin.ScreenX` ではなく `gfx::ScreenWidth` で置きます。スキンを読み直す間だけは、スキンの大きさにします（スキンのキャンバスの大きさが、画面の大きさで決まることがあるため）。文書の倍率は端数になるので、1 行に収める文字（`.fit`）には、幅の誤差の分の余裕（1px）を付けています。
  - 動き（187 回目）：設定画面で動くものは、すべてイージングします。RmlUi のなめらかな送り（`ScrollBehavior::Smooth`）は、ほぼ同じ速さで進んで急に止まるので使いません。送り・選んでいる印（文書の `.marker`）・背景の模様は `Util/Spring`（臨界減衰のばね。動いている途中で行き先が変わっても速さがつながる）、ページの切り替えと候補の一覧は `Entrance`（減速しながら収まる）で、`ConfigView` が毎フレーム `left`・`top` を動かします（この 2 つは、変えても並べ直しになりません）。色とつまみは文書の `transition`（`cubic-out` など。書かないと直線になります）です。
  - 描画（`Sdl/RmlRender.cpp`）：RmlUi の三角形を `gfx` の命令にして、縁をなめらかにする描画先（MSAA 4 倍。`gfx::BeginSmoothLayer`）に描いてから画面に重ねます。文字とアイコンの画像はページにまとまっているので、設定画面 1 枚は 20 回ほどの描く命令で済みます（前の作りは 116 回）。
  - 文字（`Sdl/RmlFont.cpp`）：`Font.cpp` と同じ FreeType。`font-family` は `ui`（画面の文字。Windows はメイリオ → 游ゴシック、Linux は既定のフォントの標準の太さのもの）・`mono`（コマンドコンソールと同じ等幅）と、譜面エディターの `editor`（部品。設定 `EditorFont`、無ければ `ui` と同じ）・`editor-text`（テキスト。`EditorFont`、無ければ Windows は MS ゴシック、Linux は fontconfig の等幅の日本語フォント：`monospace:lang=ja`）。
  - アイコン（`Sdl/RmlIcon.cpp`）：`decorator: icon(名前 太さ)`。線で描くので、どの倍率でもぼやけません。
  - 入力（`Sdl/UiView.cpp`）：マウスは 1 ティックに 1 回まとめて渡し、文字入力欄（`<input type="text">`）に入力している間だけ、キーと IME を渡します。画面の操作（↑↓ など）はゲームの `KeyboardInput` で見ます。
  - RmlUi の癖：重なりの順は、要素を足した後にマウスの位置を渡すと、スタイルが決まる前に並べられ、`z-index` を書いていない要素は並べ直されない（出たばかりの部品が後ろに回る。`editor.rcss` は、どの部品にも `z-index: 0` を付けている）。`display: flex` の要素の直下に文字を書いても出ない（`<div>` で包む）。`<input type="text">` には `text` というクラスが勝手に付く。変化（`transition`）の途中の値にアニメーション（`animation`）は掛からない（別の要素で動かす）。日本語はどこでも折り返す（`word-break: break-all`）。
- **音:** SDL3 のオーディオストリームに自前で混ぜます（48kHz・float・ステレオ。設定 `LowLatencyAudio` では装置の周波数）。`Sound::Load` / `LoadAsync`（別のスレッド。破棄すると読み込みを取りやめる）は全部 float にしてから、`Sound::LoadStream`（試聴）は少しずつ変換しながら鳴らします。周波数を変えると速さと高さが変わり、音量は `10 × log10(volume / 255)` dB です（DxLib と同じ）。全体の音量（設定 `MasterVolume`。`audio::SetMasterVolume255`）は、全部の音を混ぜた後に掛けてから −1〜1 に収めます（変えたときは、出力 1 回分の間に少しずつ変える。録画の音声には掛けない）。音の出力を開けない環境では、音は読み込めません（`Sound` が無効になり、鳴らしても鳴らない。演奏は譜面の時刻で終わる）。音を出す仕組みは設定 `AudioDriver`（SDL のオーディオドライバ。Auto なら SDL の既定で、Windows では wasapi。directsound なども選べる。開けなければ既定に戻す。`SDL_HINT_AUDIO_DRIVER`）で選べます。`AudioDriver`・`AudioBufferFrames`・`LowLatencyAudio` を変えると、出力だけを閉じて開き直します（`sys::ReopenAudio`：`AudioCloseOutput` → 音のサブシステムを閉じて開き直す → `AudioInit`。ミキサーの音（`Sound`）はそのまま続く。134 回目）。ASIO と WASAPI の排他モードは SDL に無いので使えません。録画の音声は音の出力と関係なく作るので、曲と効果音はファイルから読んで動画に入れます（`RecordSession::Begin`）
  - **音の遅れを減らす**（設定 `LowLatencyAudio`。179 回目。既定は切）：装置の周波数のままで、3ms ずつ渡すように開く。WASAPI では、48kHz でない装置を 48kHz で開くと Windows の変換を通り、何を頼んでも 10ms ごとになるため。192kHz の装置で、叩いてから鳴るまでが約 25ms 短くなった。そのかわり、音を作るのが遅れたときの余裕が 20ms ほどから 5ms ほどに減る。曲も同じだけ早く鳴るので、`SongOffset` は合わせ直しになる。DirectSound では使わない（短くすると途切れやすい）
  - **先の時刻に鳴らす予約**（`Sound::Reserve`・`Skin::ReserveSe`。179 回目）：鳴らす時刻を渡しておくと、混ぜる処理が、その時刻に当たるサンプルから鳴らし始める。声（同時に鳴らせる数）は、鳴り始めるときに選ぶ。オートの打音（`Play/AutoSounds`）が使う
- **キーコード:** キーは DirectInput のキーコード（`Key::xx`。DxLib の `KEY_INPUT_xx` と同じ値）で、キー設定のファイルと互換です。OS のキーボードの配列を調べ、日本語配列なら日本語用のキーコード（`@`・`:`・`^` など）、それ以外なら英語配列のキーコードにします（DirectInput と同じ）
- **時刻:** `std::chrono::steady_clock`（`sys::NowNs`）
- **動作確認用の環境変数:** `TMG_CAPTURE=保存先の頭` と `TMG_CAPTURE_FRAMES=60,300`（その番目の `gfx::Present` の直前の画面を BMP で保存）、`TMG_TEST_INPUT=秒:操作=値;…`（決まった時刻に、キーボード・マウス・文字の入力を、本物の代わりに行う。秒はゲームが初めてイベントを見てから。例 `4:click=1225,88;4.4:key=Ctrl+K;4.8:text=あ;5:shot=1`。`shot` はそのときの画面を `TMG_CAPTURE` の名前の後ろに付けて撮る。譜面エディターのウィンドウで行うなら、操作の前に `editor.` を付ける（`5:editor.click=100,40;6:editor.shot=1`。`editor.close=1` は × を押したこと）。書けるものは `Sdl/TestInput.cpp` の頭の説明。ウィンドウが前に無くても・画面が無くても動く。クリップボードは OS のものを使わず、ごみ箱へ移す・OS のアプリやエクスプローラーで開くは、行わずにログに書くだけにする）、`TMG_UI_DIR=フォルダ`（UI の文書（`src/Ui` の .rml・.rcss）を、exe に埋め込んだものの代わりにそこから読む。作り直さずに見た目を試せる）、`TMG_DEBUG_INPUT=1`（受け取ったキーと、カーソルを隠した・出したことを標準エラーに出す）、`TMG_FRAME_LOG=ファイル`（描いたフレームごとに、描く予定の時刻・描き始め・描き終わり・使った VSync の時刻と周期（ns。`sys::NowNs` の時計）・画面に出したか・画面の裏の画像を取るのにかかった時間・GPU を待った時間・FrameCountTimer の実時間からのずれ（フレーム）と直した分（フレーム）を 1 行ずつ書く。FastInput の描く時刻を調べる用）、`SDL_GPU_DRIVER=vulkan` / `direct3d12`（描画の方式を選ぶ）、`TMG_GPU_DEBUG=1`（GPU の検証レイヤー）、`TMG_EDITOR_TEST_INSERT=文`（と `TMG_EDITOR_TEST_LINE=行`。譜面エディターを開いた後に 1 回だけ、その文（`\n` は改行）をその行に入れて保存する。キーを押さずに保存と読み直しを確かめる）、`TMG_EDITOR_TEST_OPEN=パス`（開いた後に 1 回だけ、そのファイルをテキストのタブに開く。エクスプローラーのダブルクリックと同じ）、文と時刻の対応ができたら 1 回だけ行う次のどれか 1 つ（ノーツエディター・トランスフォームの操作と同じ。保存して読み直す）：`TMG_EDITOR_TEST_NOTE=小節,分割数,位置,種類`（例 `2,16,1,2`。音符を置く。種類 `0` でその文字を消す）、`TMG_EDITOR_TEST_ROLL=小節,分割数,位置,小節,分割数,位置,種類`（例 `3,16,4,4,16,8,5`。2 つの位置の間を連打・風船にする）、`TMG_EDITOR_TEST_ERASE=小節,分割数,位置`（右クリックと同じように消す）、`TMG_EDITOR_TEST_TF=操作;操作;…`（トランスフォームの操作を並べたもの。例 `pick=3:0;scroll=1:0.5;hit=40:-20;size=1.5`。書けるものは `ChartEditor::RunTransformTest` の説明。`apply=0` なら書かない）・`TMG_EDITOR_TEST_CANVAS=x,y,ボタン[c][s][a][*フレーム];…`（トランスフォームの画面の上のマウス。ゲームの座標。`TMG_EDITOR_TEST_APPLY` があれば、その後に適用する）・`TMG_EDITOR_TEST_DUMP=ファイル`（書いた後の文を書き出す）、`TMG_EDITOR_TEST_SELECT=パス`（開いた後に 1 回だけ、そのファイルを開いてタブを選ぶ。別の譜面を読み込んだときと同じ）、`TMG_EDITOR_TEST_COMMAND=小節,分割数,位置,種類[,値]`（ノーツエディターの命令を置く。種類 1: BPM・2: 拍子・3: スクロール。値が無ければ消す）、`TMG_EDITOR_TEST_LOAD=パス`（文と時刻の対応ができたら 1 回だけ、その譜面をゲームで読み込む。`TMG_EDITOR_TEST_LOAD_CLOSED=1` を一緒に付けると、エディターを閉じてから読み込み、読み終えたら開き直す）、`TMG_EDITOR_TEST_FIND=文`（検索の欄を出して、その文を探す）、`TMG_EDITOR_TEST_UNDO=1`（音符を 1 つ置いて、読み直した後に Ctrl+Z と同じように元に戻す。`2` なら、その後やり直す）、`TMG_EDITOR_TEST_PLAY=行[,1]`（テキストのカーソルをその行に置いて F5 と同じように再生する。`,1` を付けると、未保存の変更がある状態にしてから）、`TMG_EDITOR_TEST_PREFS=1`（プリファレンスの窓を開いておく）、`TMG_EDITOR_TEST_NOTESBRANCH=0〜3`（ノーツエディターで書き換える分岐。0 は演奏中の分岐）、`TMG_EDITOR_TEST_BAR=小節`（エディターの小節送りのキーと同じく、その小節へ移る）、`TMG_EDITOR_TEST_TYPE=行,列,文`（テキストのカーソルをそこに置いて、文を 1 フレームに 1 文字ずつ入力する。キーボードと同じ道。`\t`・`\n`・`\b`・`\B` の 2 文字は Tab・Enter・Backspace・Shift を押したままの Backspace のキー）、`TMG_EDITOR_TEST_MOUSE=x,y,ボタン[*フレーム数];…`（テキストの欄の左上からの位置（px。`%` なら欄の大きさの割合）へ、1 フレームに 1 つずつマウスを動かす。ボタンが 1 なら左ボタンを押している。本当のマウスの代わりに渡す。`gui::Gui::Test`）、`TMG_EDITOR_TEST_INSPECT=行,値`（インスペクターでその行の命令の値を書き換えたのと同じ）、`TMG_EDITOR_TEST_EXPLORER=操作|パス|パス;…`（エクスプローラーの `copy|もの|先のフォルダ`・`move|もの|先のフォルダ`・`rename|もの|新しい名前` を順に。パスは読み込んでいる譜面のフォルダから）、`TMG_EDITOR_TEST_ALIGN=小節,曲の時刻`（その小節の頭がその時刻に来るように OFFSET を書き換える）、`TMG_EDITOR_TEST_PLAYTIME=曲の時刻`（その時刻から再生する）、`TMG_TEST_OPEN_EDITOR=1`（タイトル・選曲画面を通って、選曲画面の OpenEditor と同じく選んでいる譜面を読み込み、エディターを開く）、`TMG_TEST_COMMAND=/コマンド`（タイトルを通って、選曲画面で 1 回だけその「/」コマンドを打つ）、`TMG_EDITOR_TEST_NEW=folder:名前`・`file:名前`（読み込んでいる譜面のフォルダに作る）、`TMG_EDITOR_TEST_CLICK=曲の時刻[,種類]`（ノーツエディターのその時刻を左クリックしたのと同じ。最後の小節より後ろなら小節を足して置く。テストでは置いた後に保存する。NOTE・ROLL・ERASE・COMMAND も同じ）、`TMG_EDITOR_TEST_CLICKS=曲の時刻[,種類];…;play`（ノーツエディターを順にクリックする。保存しない。前の書き換えを裏で読み終えてから次。`play` は F5 と同じ）、`TMG_EDITOR_TEST_TEMPOGUIDE=chart か BPM`（BPM 推定の目安）、`TMG_TEMPO_POINTS=ファイル`（BPM 推定を作り直すたびに、点ごとの時刻・見当・逆畳み込みの値・確からしさ・ノーツに合わせたか・音だけの見当・窓の中のノーツの数・音の頭が見つかった割合・ずれ（秒）・その時刻の譜面の BPM を書く）、`TMG_TEMPO_FEATURES=ファイル`（BPM 推定の窓ごとの候補の特徴（自己相関・マス目の乗り方・説明のつき方・音符の長さの割合など）と、その時刻の譜面の BPM を、そのファイルに 1 行ずつ書き足す。空のファイルなら列の名前の行から。最後の列はモデルの点。`tools/TrainTempoModel.py` が読む）、`TMG_TEST_CONFIG=ページ[,行[,1]]`（タイトル・選曲画面を通って設定画面を開き、そのページのその行を選ぶ。3 つ目が 1 ならプルダウンも開く）、`TMG_SPECTRUM_CHECK=ファイル`（GPU で作ったスペクトログラムを CPU でも作って、見える範囲のいちばん大きい差と時間を書き足す）、`TMG_EDITOR_PROFILE=ファイル`（譜面エディターの重さを測る：部分（パネルごと・描画など）の 1 フレームの平均のミリ秒を 120 フレームごとに、開く・書き換えた後・保存・文と時刻の対応・BPM 推定（`tempo`）の 1 回ごとのミリ秒を `once 名前=ミリ秒` で、そのファイルに書き足す）、`TMG_UPDATE_API=URL`（自動更新が、最新のリリースの情報をそこから読む。`file:///…` も使える）
- **ダイアログ:** 知らせ・確かめ（`Core/Dialog` の `Dialog::Show`・`Notify`・`Confirm`・`AskRetry` → `sys::ShowMessage` など）は、OS のメッセージボックスではなく、ゲームの画面の中に描きます（`Sdl/MessageBox.cpp`。選ぶまで戻らず、その間ゲームは止まる。メインスレッドから呼ぶ）。画面を作る前・作れなかったとき（`sys::Initialize` の失敗）と、メインスレッド以外からだけ、OS のメッセージボックスになります。`TMG_TEST_NODIALOG=1` があれば出さずに、取り消しを選んだことにします（中身はログに書く。Debug ビルドでは assert の窓も出さない）。
- **ウィンドウを動かしている間:** Windows では、タイトルバーをつかんでウィンドウを動かしている間はモーダルループに入り、メインループの `sys::PumpEvents` から戻りません。SDL がその間タイマーで送る `SDL_EVENT_WINDOW_EXPOSED`（data1 = 1）をイベントウォッチ（`Sdl/System.cpp` の `ModalFrameWatch`）で受け、`sys::SetModalFrame` で決めた処理（`SceneDirector::Run`：`Proc` と `DrawFrame`）でゲームを 1 フレーム進めます。進めるのはメインループの `PumpEvents(true)` の中にいるときだけで、その中ではイベントを取り出しません（ダイアログは OS のメッセージボックス）。
- **ログ:** `sys::Log` は、標準エラーと、exe のフォルダの `TaikoManyGimmicks.log`（`Application::LogPath`。起動のたびに書き直し、前の回の分は `.prev.log`）に、時刻を付けて書きます（`Sdl/Log.cpp`。どのスレッドからでも）。書くのは、起動の情報・画面の切り替え・譜面の読み込み・録画の結果・ダイアログの中身と選んだもの・Sdl 層のエラーです。処理されなかった例外（アクセス違反など）は、番号・場所（モジュール名 + 位置）・呼び出し元を書いてから落ちます。行の数には上限があります（20000 行）。
- `src/Sdl/` は SDL の状態を持つ部分なので、「方針」の決まりの例外です（`tmg` 名前空間のゲームのコードは今までどおり）。SDL のウィンドウ・GPU デバイス・音の出力は、プログラムに 1 つずつしか無く、SDL の音のコールバックなどからもたどる必要があるため、それぞれ関数内の `static` の状態（`gfx` の `G()` など）に持ちます。ゲームのコードからは `gfx::DrawBox` のような名前空間の関数（外部リンケージ）で呼びます。音のコールバックとメインのスレッドが共有する状態は `Mixer::mutex` で守ります

## 版を上げるとき（リリースの手順）

版の番号を手で書くのは、次の 1・2 だけです。リリースのたびに、この順で進めます。

1. **CHANGELOG.md（要約）と CHANGELOG_DETAIL.md（すべての変更）**：両方とも、「## 現在の版」を「## v1.2（タグ）」に書き換え、その上に新しい「## 現在の版」（「v1.2（タグ）からの変更です。まだありません。」）を足す。タグはリリースの日付（`2026_12_13` など）。
2. **`src/App/Application.h` の `Version`** を `"ver1.2"` にする。ウィンドウの題、自動更新が比べる今の版、パッケージを作る `tools/MakeRelease.py`（手元だけにある）が出すリリースの名前に使う。
   - Windows の exe に入れるマニフェストの版（`1.2.0.0`）は、ビルドのときにここから作る（`manifest/ActiveCodePageUTF8.manifest.in`）ので、手では直さない。
3. 1・2 をコミットして、プッシュする。
4. そのコミットで Windows と Linux の Release をビルドして、パッケージ（`TaikoManyGimmicks-windows.zip`・`TaikoManyGimmicks-linux.zip`）を作る。Docs の変更履歴もビルドのときに写るので、必ず 1・2 の後に作る。
5. GitHub でリリースを作る。タグは 1 の日付で、3 のコミットに付ける。名前は版（`v1.2`）にして、4 の zip を 2 つとも付ける。
   - 自動更新は、いちばん新しいリリース（pre-release・draft は除く）の名前の数を今の版と比べ、名前に windows / linux を含む .zip を取ってくる。

変えないもの：`dist/README.txt` の「ver1.0 からの TaikoManyGimmicks は…」（作り直した最初の版のこと）、変更履歴の前の版の見出し、コメントの中の例（`v1.1 など`）。

## 方針

- **書き換えられるグローバル変数・静的メンバなし。** 全状態は `Application` が 1 つだけ持つ `GameContext` か、各シーンのメンバにあります（例: config.json の写しを残すかどうかは `GameContext::settings`（`SettingsFile`）のメンバ）。不変の定数（`const` / `constexpr`。例: `Application::WindowText`）はグローバル・静的メンバでもかまいません。関数内の `static` も、不変なら使ってかまいません（設定の定義の表など）。C の API に渡す文字列の定数は、NUL 終端が保証される `std::string` などにします（`std::string_view` は保証されない）。
- **外部リンケージを持つグローバル関数は、入り口（Windows の `WinMain` / `main`）だけ。** ほかはクラスのメンバ関数です（ユーティリティは `Text::Trim` や `NumberParse::Int` のような static メンバ）。1 つの .cpp の中だけで使う補助の関数（無名の名前空間か `static`。内部リンケージ）は使ってかまいません。`src/Sdl/` は下の「ビルドと SDL3 のラッパー」を参照。
- **定数は定数として書く。** 定数を返すだけの関数（`static constexpr int Gutter() { return 2; }` のようなもの）は作らず、`static inline constexpr`（`std::string` や `std::filesystem::path` などコンパイル時に作れない型は `static inline const`）の静的メンバにします。例: `TextureSheet::Gutter`、`JiroEnvironment::MeasurePx`、`Replay::LastPath`。
- **範囲をポインタで渡す C・標準の関数は直接使わない**（140 回目。範囲の外を読む・書く間違いを防ぐ）。
  - 数の読み書きは `Util/NumberParse`（`std::from_chars`・`std::to_chars` を `std::string_view`・`std::string` で包んだ `FromChars`・`ToChars` と、その上の関数）。`atoi`・`atof`・`sscanf`・`snprintf` の数も使わない（C の atoi のような読みは `NumberParse::Leading`）。
  - C の文字列は `std::string_view` で扱う（`strlen`・`strncmp`・`memcmp` を使わない）。
  - ゲームの関数は、バイト列・配列を (ポインタ, 長さ) で受け取らずに `std::span` で受け取る。何のバイト列でもよいもの（`Sha256::Update`・`ZipArchive::Crc32`・`ChildProcess::WriteInput`）は `std::span<const std::byte>` で、渡す側は `std::as_bytes` で作る。
  - 読み取った画（1 画素 4 バイト・1 行の余りあり）は `PixelView`（`Sdl/PixelView.h`。作るときに大きさを確かめ、余りを詰めて写す `CopyPacked` を持つ）。GPU の転送用の記憶域は `MappedTransfer`（`Sdl/GpuInternal.h`。開く・閉じるを 1 つにし、範囲の外には書かない・読まない）。
  - C の API（SDL・stb_image・cgltf・ufbx・Vulkan など）から受け取ったポインタは、受け取ったところで大きさと一緒に `std::span` にする（stb_image の結果は `std::unique_ptr` で持つ）。
  - そのままにしているもの：動作確認用の環境変数の `std::getenv`、動作確認用にファイルへ書く `fopen`・`fprintf`、ログ（`Sdl/Log.cpp`）、C の API の中への受け渡しそのもの。
- **TJA と TMG の二重実装を 1 本化。** 判定・進行・分岐・オートプレイ・ノーツ描画はテンプレート 1 本にまとめ、両形式で採点・演出・オートプレイの挙動はそろえ、データの持ち方が違う部分だけ型で分けています。
- **元ソースと見比べやすくする。** 譜面データのメンバ名（`AbsTime`, `TJANoteDatas`, `NowBranchFlag` など）と列挙子名は元のままです。
- **画面座標はトップダウン。** DxLib と同じく左上が (0, 0)、右下が (1, 1)（px では (ScreenX, ScreenY)）で、x は右へ、y は下へ増えます。コメントの「上へ」は y が減る向きです。角度も画面座標のまま扱うので、正の向きは画面上で時計回りです（譜面の `#SCROLL` の虚部・極座標の角度は上・反時計回りが正なので、読み込み時や位置の計算で符号を反転します）。
- **時刻は秒。** 譜面の時刻（`AbsTime` など）・演奏の時計・演出の経過・演奏データ（.tmgreplay）の時刻は、すべて秒（小数あり）で持ちます。ms で書く設定（config.json の `JudgeGood` などの判定の幅・`SongBlankTime`・`SongOffset`・`SongSyncThreshold`、skinconfig の `flashms`・`nextflamems`）は読むところで秒にします（`GameConfig::JudgeGoodSec` など）。

## ディレクトリ構成

```
(プロジェクトの直下)
├─ CMakeLists.txt, CMakePresets.json  ビルド（Windows・Linux 共通）
├─ cmake/      ビルドで使うもの（CopyNewer：スキンを exe の隣に写す、EmbedUiFiles：UI の文書を exe に埋め込む）
├─ dist/       exe と一緒に配る説明書（README.txt）
├─ manifest/   ActiveCodePageUTF8.manifest.in（プロセスのコードページを UTF-8 にするマニフェスト。版を入れてビルドのフォルダに写し、Windows の exe に入れる）
├─ third_party/ nlohmann/json.hpp, stb_image, stb_vorbis, dr_wav, dr_mp3, dr_flac など（1 ファイルで完結するライブラリ。ImGuiColorTextEdit はライセンスの文だけ）
├─ math_expr_jit_cpp/  譜面の数式（math_expr）
├─ Skins/・Languages/  スキン・画面に出す言葉の訳（ビルドのたびに exe の隣に写す）
├─ tools/      開発用の道具（リポジトリには入れていない。手元だけに置く）：UpdateLanguageKeys.py（訳の鍵をそろえる）・MakeRelease.py（自動更新が取ってくるリリースのパッケージを作る）・TrainTempoModel.py（BPM 推定の学習）・MakeDefaultSkin.py・MakeClassicHDSkin.py（147 回目で外した、作り直しの途中の Default と ClassicHD の画像を AviUtl2 で作る）など
├─ Legacy/     古い版（DxLib。src/・TaikoManyGimmicks.vcxproj・NuGet の packages/）
└─ src/
   ├─ Sdl/        SDL3 のラッパー: System（初期化・ウィンドウ・時刻）, Graphics（SDL_GPU の描画）, Font（FreeType）,
   │              Input（キーボード・マウス・文字入力欄）, Audio（音）, shaders/（シェーダー）,
   │              EditorWindow（譜面エディターのウィンドウ：開く・入力の振り分け・画面に出す）, MessageBox（ゲームの画面の中に描くダイアログ）,
   │              Log（本体のログと、落ちたときの記録）, Model（3D のモデル。glTF・FBX）, Matrix4（4 × 4 の行列）,
   │              UiView（UI の文書の画面。RmlUi。描画・文字・アイコンは RmlRender・RmlFont・RmlIcon）, TestInput（動作確認用の入力）
   ├─ Ui/         UI の文書（.rml・.rcss）: common.rcss（色・部品の見た目）, config.rml・config.rcss（設定画面）, editor.rml・editor.rcss（譜面エディターの部品の見た目）
   ├─ Gui/        譜面エディターの画面の部品: Gui（使う側に見せるもの）, GuiTypes（位置・色・キー・部品の指定）, GuiInternal（中の状態）,
   │              GuiElement（RmlUi の要素を置く）, GuiWindow（フレーム・ウィンドウ・並べ方）, GuiInput（キーとマウス）, GuiItem（ボタン・スライダーなど）, GuiField（文字と数の欄）,
   │              GuiPopup（メニュー・小窓）, GuiTable（表・タブ）, GuiDock（ドッキング）, GuiColor（色の欄）, GuiDraw（図を描く）, TextEditor（テキスト欄。TextEditorView：描く・キーとマウス）
   ├─ App/        Application（起動・終了）, SceneDirector（メインループ）, CommandConsole（/ コマンド）,
   │              SettingActions（設定の変更・反映・保存。設定画面と / コマンドで共通）, GameContext（共有状態）, WinMain,
   │              SkinLoading（スキンを読む・譜面が決めたスキン SKIN:）, Updater（自動更新）,
   │              ChartLoader（譜面の読み込みの流れ）, ChartSetup（曲・音量の反映と、設定とスキンから読み方 ChartReadOptions を作る）
   ├─ Core/       Clock / Stopwatch, InputFlag / KeyboardInput / MouseInput / FrameInput（スキンが読むキーとボタン）, FadeController, SceneState,
   │              Dialog（知らせ・確かめのダイアログ）, SkinMetrics（スキンの寸法）, SoundData（読み込んだ音）
   ├─ Config/     GameConfig（設定）, KeyConfig（キー設定）, SettingsFile（config.json の読み書き・旧 ini からの移行）
   ├─ Skin/       Skin（skinconfig.json の寸法・効果音・elems）, SkinConfigReader（skinconfig.json を読む）, SkinTypes
   ├─ Script/     スキンの要素（elems）: SkinElements（並びと Lua の要素・画面が渡すもの）, ScriptApi（Lua から使う関数）,
   │              ScriptValues（Lua から読む本体の値の表）, ScriptResources（Lua の要素の画像・フォント）, ScriptState（安全に閉じた Lua 1 つ）,
   │              ShaderCompiler（カスタムシェーダーの HLSL を、同梱の DXC で読むときに変換する）
   ├─ Song/       SongLibrary（Songs フォルダの一覧）, SongData, SongSelection
   ├─ Chart/      ChartTypes / ChartData（譜面データ。音符・分岐は読み終えたら書き換えず、演奏で変わるものは別に持つ。下の「譜面と演奏の状態」）, ChartSource（ファイルの行。#INCLUDE は、演奏ではパーサーがその行に来たときに読み、エディターの文の並びでは展開する）,
   │              ChartInfo / ChartInfoReader（ヘッダとコースの範囲）, ChartHeaderText（曲の一覧用に、ヘッダーの行だけを取り出す）, ChartResult（エラー位置つきの結果）,
   │              ChartHeader（ヘッダを譜面に写す）, ChartReadOptions（読み方）, GameEnvironment（再現する演奏環境）,
   │              TjaChartParser, TmgChartParser, TjaToTmgConverter（昔の TMG の命令のある .tja）, PlainTjaConverter（今の .tja）, ChartLint（書き方の確かめ）, ChartSyntax（共通の構文処理・命令表 CommandTable）, ChartCommand（命令の事実だけの表。下の「命令の表」）,
   │              KeyMotion（キーの並びのたどり方。#GRADATION・#TEMPOSTART・#JPOSSTART で共通）, TempoCurve（BPM が少しずつ変わる区間の、位置と時刻の対応）
   ├─ Play/       PlaySession（演奏状態）, PlayLogic（ゲーム処理 1 回分を進める順。次の 4 つを持つ）, NoteJudge（叩いた判定）, NoteProgress（時間経過）,
   │              BranchDirector（譜面分岐）, AutoPlayer, AutoSounds（オートの打音の予約）, SongSync（曲と時計のずれの補正）, NoteIndex（ノーツの索引）, EffectList（時刻を過ぎると効く命令の一覧）, NoteTimeline（SUDDEN/JPOS/GRADATION など、描く時刻で決まる音符の様子を持つ）, NoteMotion（その様子の型）, SeNotes（音符の名前）
   ├─ Render/     LabelText（背景付きの文字）, PlayField（座標系）, NoteRenderer（ノーツ描画）, NoteInspector,
   │              EditorGrid（譜面制作モードのグリッド）, NoteCuller（カリング）, CullCheck（カリングの自己確認）,
   │              TextureSheet（スキンの分割画像）
   ├─ Record/     Replay（演奏データ .tmgreplay）, RecordState（演奏データの記録・録画の予約）, RecordSession（書き出し 1 回分）, Ffmpeg, AudioMix, SeLog
   ├─ EditorUi/   ChartEditor（譜面エディターの画面。試作。ChartEditorTime：時間軸のパネル、ChartEditorNotes：ノーツエディターと譜面の書き換え、ChartEditorAssist：テキストの入力の候補と命令の説明、ChartEditorTransform：トランスフォームの画面、ChartEditorTransformEdit：値を変える・書く・ゲームに映す、ChartEditorTransformTime：目盛りと帯、ChartEditorProperties：プロパティ・近くのもの・差分、ChartEditorTools：エクスプローラー・インスペクター、CurveWindow：曲線を描く窓、ChartEditorDraw：共有する描き方、ChartEditorUi：画面の小物）
   ├─ Editor/     譜面エディターの、ゲームに頼らない処理: ChartLines（文の行）, ChartSourceMap（文の行と小節・時刻の対応）, ParsedChart（エディターが読んだ譜面と、裏で読む ChartReadJob）,
   │              CourseWriter（無い難易度を足す文）, CommandRemover（範囲の命令を消して整える）,
   │              NoteEditing（タイムラインで音符を置くときの文の書き換え）, TransformState（トランスフォームの状態）, NoteTransform（値と命令の書き方）,
   │              NoteLocator（音符と文の対応）, LineFlows（命令の行がどの流れ（分岐の段・重ねる範囲）のものか）, LineDiff（行の差分）, CommandHelp（命令の表）, CommandLerp, CurveCommand（#CURVE の行の読み書き）, JposScrollConverter（#JPOSSCROLL を #JPOSSTART に書き直す）, ChartHighlight（テキストの色分け）,
   │              EditorKeys（キー）, TimeWarp, Waveform（波形・RMS・立ち上がり）, Spectrogram（スペクトログラム・スペクトル流束）, TempoEstimate（BPM 推定）
   ├─ Scenes/     Title / SongSelect / ChartLoad / Playing（+ PlayingRenderer）/ Result / Config（ConfigScene：出すものと操作、ConfigView：文書とのつなぎ）
   ├─ ThirdParty/ third_party の 1 ファイルのライブラリ（stb・dr_libs・cgltf）の本体
   └─ Util/       Text, TextLines（文を行に分ける）, TextFileReader, Encoding, Formula（数式評価。math_expr を使う）, MathEx（極座標・イージング）, BezierCurve（点を並べて作る変化の曲線）,
                  NumberParse（ロケールに依らない数の読み書き）, ChildProcess（外部コマンド）, Sha256, ZipArchive（zip の展開。自動更新）, FileIo（ファイルの読み書き・大きさと更新時刻）, WorkerThread（裏のスレッド。例外を受けて理由を渡す）
```

## 処理の流れ（疑似マルチスレッド）

FreedomBarrierStyle（`FreedomBarrierStyle_Old/Source/Main.cpp`）と同じ方式です。

- ゲーム処理（入力・判定・譜面読み込み = 各シーンの `Update()`）と描画（`Draw()`）は、どちらも **1 本のスレッド** で行います（`SceneDirector::Run`）。
- 入力・判定・描画のスレッドは 1 つです。`FastInput` のメインループは、キーなどが来るたび（来なければ約 2ms ごと）に `Proc()` を呼び、間は眠って待ちます（`sys::WaitForEvents`。Windows は細かいタイマーとウィンドウへの合図、ほかは SDL の待ち方。描く時刻の 1ms 前からは眠らずに回す。録画のコマを作っている間も眠らない）。描く時刻（垂直同期から `FastDrawRate` フレーム（既定 0.5）経った時刻）になったら `Draw()` → `gfx::Present` を 1 回だけ挟みます（`SceneDirector::NextFastDrawTick`）。垂直同期の時刻は Windows では、ウィンドウのある画面の VSync を別のスレッドで待って測ります（`Sdl/VBlankTracker.cpp`。`D3DKMTWaitForVerticalBlankEvent`。Chromium と同じ取り方。同じ VSync で 2 回起きたもの・起きるのが遅れたものを除いて、時刻 = 位相 + 番号 × 周期 を直近 4 秒の合図に当てる）。測れるまで（1 秒足らず）と測れないときは DWM の合成の時刻（`DwmGetCompositionTimingInfo`。ほかの画面（仮想ディスプレイなど）があると、その分も混ざった合成の間隔になり、使えないことがある）、それも合わなければ表示のリフレッシュレートだけで決めます（このときは VSync との位置が決まらない）。VSync を待つ設定（`FastInput` でない）では、待つのは `gfx::Present` に任せます。
- そのため入力の時間精度はフレームレートに縛られません。しかも処理と描画が同じスレッドなので、状態の排他は要りません。
- **押した時刻で判定**（設定 `JudgeByPressTime`。既定で入。179 回目）：打面は、押したことに気づいたゲーム処理の時刻ではなく、押した時刻に叩いたことにします。`input::KeyboardState` が、前に見たときより後に押されたキーを、時刻と一緒に押した順に渡し（`KeyPress`）、`PlayingScene::StepPlay` が、譜面をその時刻まで進めてから（`AdvanceTo`）叩きます。1 回のゲーム処理の間に押した分は、全部判定します。演奏データにも、その時刻で残ります。オートを切ったティックでは、切った時刻より前に叩いたことにはしません。
  - Windows では、押した瞬間の時刻を取るために、別のスレッドで生の入力を受け取ります（`SDL_HINT_WINDOWS_RAW_KEYBOARD`・`input::SetPrecisePressTime`）。ふつうのウィンドウのメッセージの時刻は約 16ms きざみなので使わず、そのときは気づいた時刻にします。
- **オートの打音**（`Play/AutoSounds`。179 回目）：オートがこれから叩く時刻は分かっているので、0.1 秒先までの打音を、叩く時刻ちょうどに鳴るように予約しておきます（`PlayLogic::PlanAutoSounds`）。分岐の行き先が変わって叩かなくなった分や、止めたときの残りは、鳴る前に取りやめます。まだ決まっていない分岐の判定時刻より先は予約しません。ゲーム処理の間隔が違っても、打音の間隔は変わりません。連打の打音は、前の打音から 8ms より近ければ鳴らしません（とても速い連打の音が、うなりになるため。打数と成績は変わらない）。録画の書き出しでは使いません（前から、叩いた時刻に音を入れている）。

| 設定（config.json の `Config`） | 既定 | 意味 |
|---|---|---|
| `WaitVSyncFlag` | true | false なら VSync を待たずに `Proc → Draw` を交互に回す |
| `FastInput` | true（Windows 以外は false） | true なら上の疑似マルチスレッド（178 回目までは眠らずに回していて、CPU を 1 コア分近く使っていた）。false なら `gfx::Present` で VSync を待つ通常のループ。画面に出す方式は、Direct3D 12 は MAILBOX、Vulkan は VSYNC（FIFO。Vulkan の MAILBOX はウィンドウ表示ではドライバーが出す時刻を決めるので、こちらの出す時刻と近いとカクつく。どちらも画面の画像は待たずに取る。`ChoosePresentModeFor`） |
| `FastDrawRate` | 0.5 | VSync から描画までの遅らせ量（フレーム単位） |
| `FrameCountTimer` | false | true ならノーツの描画の時刻をフレームの数で決める（`ChartClock::BeginDrawFrame`）。フレームの番号は「演奏を始めてから何回目の VSync か」で数え（描く時刻が揺れても番号は揺れない）、時刻は 1 フレームにきっちり 1/リフレッシュレート 秒ずつ進める（リフレッシュレートは、測った周期にいちばん近い整数か 整数 × 1000/1001。120.0037Hz の画面なら 120）。画面の本当の周期と少し違う分、実時間から少しずつずれていくので（120.0037Hz なら 4.5 分で 1 フレーム）、始めるときにずれていく向きの反対へ 0.4 フレームずらしておき、ずれが半フレームを越えたら画面の中に音符（小節線を除く）が無いときに、1 フレームを越えたら音符があってもその場で、1 フレーム分だけ直す。VSync を待って測った時刻（`sys::MeasuredVBlank`。DWM は使わない）が無いときは、前のとおり演奏を始めた時刻からの経過時間をフレーム数に切り捨てる |

1 スレッドになったため、旧実装でロジックスレッドを止めて「待っていた」処理は、すべて待たない作りに変えました。
- **フェード**：`scene.FadeTo(次の画面)` で要求します。フェード中もロジック（各画面の `Update()`）は止めません。フェードアウト中は行き先がもう決まっているので、`SceneState` が別の画面への切り替え要求（`ChangeTo` / `FadeTo`）を無視します。読み込み画面は 1 回しか読み込まず、選曲画面はフェードアウト中に試聴しません。フェードアウトが終わった後は、次の画面のフェードインが始まるまで黒のままにします（切り替え前の画面が 1 フレームだけ素の明るさで見えないように）。画面が変わったらその場で `OnEnter` を呼ぶので、`OnEnter` 前の画面が描かれることはありません。
- **選曲画面のスクロール**：FreedomBarrierStyle と同じく移動要求を積み上げる方式なので、待たずに次の入力を受け付けます（後述）。
- **コンフィグの値入力・キー割り当て**：入力中は毎ティック状態を確認するだけです。
- **譜面読み込み**：読み込み画面を 1 回描いてから読み始めます（旧 `WaitVSync(2)` の代わり）。譜面の解析は読み込み用のワーカースレッドで行います。ワーカーは専用の `ChartData`（`ChartLoader::work_`）と設定のコピーだけを触り、読み終えたらメインスレッドで演奏状態と入れ替えます（確認・エラーのダイアログもメインスレッドで出します）。解析中の乱数（RandomRate・`Math.random`）はパーサーごとの乱数を使います。曲（`WAVE:`）は別のスレッド（`Sound::LoadAsync`）で読みます。どちらも `ChartLoader::Update()` を毎ティック呼んで待つので、その間も読み込み画面とフェードは動き続けます。再生速度・音量は読み終えてから設定します。
- **設定の読み直し（既定 F8・`/ReloadConfig`。135 回目）**：`SettingActions::Reload` が config.json を新しい `GameConfig`・`KeyConfig` に読み（`SettingsFile::Reload`。ファイルが無くても旧ファイルからは作らない）、表の項目ごとに今の値と比べて、違うものだけを `TryAssign` → `Apply`（設定画面で 1 つずつ変えたのと同じ）。スキンの設定が違えばスキンを読み直し、キー設定は入れ替える。読めないところがあれば何も変えない（JSON の書き間違いより後ろが既定値に戻らないように。次に保存するときは元のファイルの写しを残す）。演奏中に変えられない項目（`SettingWhen::OutsidePlaying`）は今の値のまま。書き出し中・設定画面では読み直さない。
- **曲リストの再読み込み（既定 F5）・スキンの再読み込み（既定 F6）**：メッセージを 1 回表示してから読み込みます。スキンの画面の大きさ（rx・ry）が変わったら、ゲームの画面（描く先）を作り直します（`sys::SetScreenSize`。ウィンドウの大きさはそのままで、縦横比を保って映す。前の画面は譜面エディターが同じフレームで使っているかもしれないので、4 フレーム後に放す）。動画を書き出している間だけは、前の大きさのまま。F6 では、大きさと更新時刻が前に読んだときと同じ画像と音は、読み直さずに使い回します（`ScriptResources` が前のスキンから引き取る。`FileIo::StampOf`）。2 秒以内にもう一度 F6 を押すと、全部読み直します（時刻も大きさも変わらない書き換えからの逃げ道）。

キー入力は、提供された `InputFlag`（Down/Press/Up/Release）で毎ティック全キーを更新する方式に変えました。旧 `KeyProcess` の「問い合わせたキーだけラッチする」方式ではありません。

## / コマンド（旧 C# 版のコマンド入力）

どの画面でも `/` を押すと入力欄が開きます。`/コマンド名 値` を入力して Enter で実行し、Esc で取り消します（文字入力欄はすべて Esc で取り消せます）。入力中もゲームの処理（判定・ノーツの進行など）は止まりません。打っている文字でゲームが反応しないよう、入力中はゲーム側からはキーとマウスが押されていないように見えます。
- コマンド名の大文字小文字は区別しません。
- 入力中は、今使えるコマンドのうち、名前が入力中の文字列で始まるものと、名前の途中に含むもの（後に並べる。当てはまったところを白く出す。`CommandConsole::MatchingCommands`）が候補として並びます。
- **Tab で補完**します。候補が 1 つならコマンド名と空白まで埋め、複数なら頭が一致する候補の共通部分まで埋めます。それ以上埋められないときは Tab を押すたびに候補を順に切り替えます。真偽値の設定で値を入力中なら `true` / `false` を切り替えます。値の候補も、頭が一致するものを先に、途中に含むものを後に出します（`EnvironmentMode jiro` → Taikojiro・Taikodaijiro）。**Shift+Tab** は逆の順に切り替えます（切り替え始めは最後の候補から）。
- **↑・↓ で実行した行を選べます**（↑ で前の行、↓ で次の行。いちばん新しい行の次は、選び始める前に入力していた行）。Enter で実行した行を、ゲームを閉じるまで 100 行まで覚えます（同じ行は新しいものだけ残す。`CommandConsole::History`）。IME で変換中の Tab・↑・↓ は IME が使います（`TextInput::IsComposing`）。
- Enter / Esc で閉じた直後（150ms）に押されたキーと、閉じたときに押していたキーは、離すまで画面側の操作になりません（確定の Enter が選曲画面の決定として漏れないように）。コンフィグ画面の値入力・キー割り当て、譜面読み込み（エラーのダイアログを含む）の後も同じです。
- 実行後 5 秒間（行の多いものはもっと長く）、結果（「JudgeGoodの値を30にしました」など）を表示します。

| 使える場面 | コマンド |
|---|---|
| いつでも | `AutoPlayFlag` `SkinFolderName`（スキンを読み直す） `HiddenSkinElements` `SkinSetting`（スキンの設定。下記） `WaitVSyncFlag` `FastInput` `FastDrawRate` `FrameCountTimer` `JudgeByPressTime` `AudioDriver` `AudioBufferFrames` `LowLatencyAudio` `WindowSizeWidth` `WindowSizeHeight` `JudgeOffset` `DrawRangeWidth` `DrawRangeHeight` `GridScreen` `DebugScreen` `DebugBound` `DebugCullCheck` `MasterVolume` `SongSyncThreshold` `YtDlpPath` `FfmpegPath` `Record*`（録画の設定） `Record`（録画。下記） `SaveReplay`（演奏データに名前を付けて残す。下記） `SaveConfig` `Editor`（譜面エディターを開く。「譜面エディター」） |
| 演奏画面以外 | `JudgeGood` `JudgeOk` `JudgeBad` `ConstantSCROLL` `ConstantBPM` `AddSCROLL` `SongPlaySpeed` `SongBlankTime` `SongOffset` `SongVolume` `SEVolume` `ChartHeaderSound` `EnvironmentMode` `RandomRate` `RollSpeed` `ChartCreateMode`、および C# 版の別名 `ConstantSpeedSCROLL` `ConstantSpeedBPM` `TJAHeaderSound` |
| 譜面制作モードで停止中 | `barlinecount`（指定した小節へ移動） |
| 上に加えてグリッド表示中 | `cgridbeat` `cgridbeatwidth` `cgridbeatheight` `cgridrate` `cgridratewidth` `cgridrateheight` `pgridbeat` `pgriddivvalue` `pgridsita` `pgridrate` `gridtype`（0:直交 / 1:極座標） `gridmode`（0:マス単位 / 1:px 単位） |

- 名前を変えた設定（`StableVSyncFlag` → `FrameCountTimer`、`DrawingOperationRangeWidth` / `Height` → `DrawRangeWidth` / `Height`）は、前の名前でも読み書きできます（config.json・config.ini・演奏データ・「/」コマンド。`GameConfig::RenamedSettings`）。
- 設定（config.json の `Config`）の全項目を、同じ名前で変更できます。キーコンフィグは対象外です。`EnvironmentMode` は `Default` / `Taikojiro` / `Taikodaijiro` / `TJAPlayer` / `OpenTaiko` を指定し（前の名前 `None` も読む）（大文字小文字は区別しない）、Tab で順に補完できます。変えるとすぐ config.json に保存します。
- 変更はその場で反映します（`WaitVSyncFlag`/`FastInput` はメインループの方式、`WindowSize*` はウィンドウの大きさ、`MasterVolume` は鳴っている音ぜんぶ、`SEVolume`/`SongPlaySpeed` は効果音にも反映）。`SkinFolderName` とスキンの設定はスキンを読み直します（画面の大きさ (rx・ry) も変わる）。
- `/SaveConfig` で今の設定とキー設定を config.json に書き出します。真偽値は JSON の `true`/`false` で書き、読み込み時は `1`/`0`（数でも文字列でも）も受け付けます。旧実装は `1`/`0` で書き出しながら読み込めなかったため、これも直しています。
- 値には空白を含められます（コマンド名より後ろ全部が値になります）。
- 真偽値は `1`/`0`/`true`/`false` を受け付けます。C# 版の `AutoPlayFlag` は 0 がオンでしたが、ここでは 1 がオンです。
- グリッド系コマンドに合わせて、譜面制作モードのグリッド描画も C# 版と同じ直交／極座標グリッドに置き換えました。マウス位置に最も近い格子点と、その座標も表示します。

## 譜面エディター（試作）

使う人向けの説明は [EDITOR.md（譜面エディターの使い方）](EDITOR.md) にあります。この節は、作り・保存の形式などの詳しい説明です。

譜面制作モード（`ChartCreateMode`）で譜面を読み込んでいるとき、ショートカット `OpenEditor`（既定 F7）か `/Editor` で、ゲームとは別のウィンドウ「TMG Editor」を開きます。起動時の引数 `--editor`（譜面のパスと一緒に）なら、譜面制作モードにして読み込み、読み終えたら開きます（エディターのウィンドウは入力を受けるウィンドウにしない）。選曲画面の `OpenEditor` は、選んでいる譜面（コースを選んでいればそのコース。無ければ鬼か、ある中で一番上）を譜面制作モードにして読み込み、読み終えたら開きます（`SongSelectScene::LoadForEditor`）。`/MakeChart 名前 [tmg | tja]` は、選曲画面で選んでいるジャンルのフォルダに `名前/名前.拡張子` のひな形を作って、同じように開きます。

- **画面の並べ方**：Visual Studio・VS Code のように、パネル（テキスト・波形・スペクトログラム・立ち上がり・BPM 推定・タイムライン・ノーツエディター・トランスフォーム・エクスプローラー・インスペクター・プロパティ・近くのもの・書く行の差分）をタブの見出しでドラッグしてドッキングし直せます（`Gui/GuiDock`。枠を分ける・タブにする・浮いた枠にする。パネルはエディターのウィンドウの中だけ。動かしている途中の Esc でやめる）。初めて開いたとき（と「表示 → 並べ方を元に戻す」）は、左にエクスプローラー、右の上にプロパティ・インスペクター（タブ）、右の下に近くのもの・書く行の差分（タブ）、真ん中の上にテキスト・トランスフォーム（タブ）、下に波形・スペクトログラム・立ち上がり・BPM 推定（タブ）と、タイムライン・ノーツエディター（タブ）を並べます（`ChartEditor` が `Gui::DockPlace` で決める）。前の版の `editor_layout.ini`（ノーツエディター・トランスフォームの並べ方が無い）で開いたときは、この 2 つをタイムライン・テキストと同じところにタブで入れます（その 2 つを隠していても、覚えている並べ方から入れ先を決める。`ChartEditor::DockBesideOnFirstUse`）。並べ方とパネルの表示・非表示、エディターのウィンドウの位置・大きさ・最大化（`[TMGEditor][Window]`。開く前に読む。その位置がどの画面にも入っていなければ真ん中に出す）、スペクトログラムの作り方（`[TMGEditor][Spectrum]`）、トランスフォームの設定（`[TMGEditor][Transform]`。`TransformSettings`）は、作業フォルダ（`config.json` と同じところ）の `editor_layout.ini` に保存します（変えたときに、2 秒ごと・閉じるときに `FileIo::WriteFileAtomic` で書く。枠の並び・浮いている窓の位置・手で変えた表の列の幅は `Gui::SaveLayout` が文にする。165 回目までの、Dear ImGui の書き方の並べ方も読める。パネルの表示・非表示は `[TMGEditor][Panels]` の欄）。上にメニュー（ファイル：保存・ファイルから読み直す・エディターを閉じる／編集：元に戻す・やり直す・切り取り・コピー・貼り付け・すべて選択・検索・タブを閉じる／再生：カーソルの小節から再生・止める（F5）／表示：各パネルの表示・並べ方を元に戻す／設定：今の時刻を追いかける・フォント・文字の大きさ・プリファレンス）、下に Visual Studio のような青い状態の行（停止中・再生中、小節、今の時刻、拡大の度合い、知らせ。再生中に桁が変わっても右の欄が動かないように、欄ごとに幅を決め、秒数は小数 3 桁に固定する。右に、カーソルの行と列・文字コード・改行。長い知らせは右の欄の手前で「…」にして、マウスを乗せると全部出す。狭くて入らなければ、音符の数・文字コードと改行・カーソルの位置の順に省く）。色合いは Visual Studio の暗い色合いに近づけています（`src/Ui/editor.rcss` の頭の色の名前）
- **フォント**：設定の `EditorFont`（フォントの名前か、フォントファイルのパス。空なら既定のフォント）と `EditorFontSize`（px。既定 16）。名前から探すやり方は `ConsoleFont` と同じ（`Sdl/Font.cpp` の `ResolveFontSpec`）。指定したフォントに無い文字（日本語など）は既定のフォントで出します（部品はメイリオなど、テキストは MS ゴシックなど。上の「UI の文書」の `editor`・`editor-text`）。エディターを開いている間に設定を変えると（ゲームの設定画面・`/` コマンド・エディターの「設定」メニュー）、次のフレームからそのフォントで描きます
- **スライダーと数の欄**：拡大率・音符の大きさ・時間の細かさ・目印の見つけ方・追いかける位置・文字の大きさのスライダーには、右に数を直接入れる欄を並べます（`EditorDraw::SliderWithInput`。欄で Enter を押すか、欄を離れたら決まる）。どのスライダーも、ダブルクリックか Ctrl + クリックで、その場所で数を打てます
- **テキスト**：読み込んでいる譜面のファイル（#INCLUDE 先は、F12 や書き換えたときに開く）を色分けして編集します（`Gui/TextEditor`。下の「テキスト欄」）。ファイルごとのタブで、エクスプローラーから開いたほかの譜面も並べられます（読み込んでいる譜面のタブは閉じられない）。Ctrl+S（「ファイル → 保存」）で選んでいるタブを、元の文字コード（Shift-JIS なら Shift-JIS に戻す。Shift-JIS で書けない文字があれば保存しない）・BOM・改行（CRLF / LF）のまま、一時ファイルに書いてから置き換えます。読み込んでいる譜面のファイルなら、`ReloadChart`（既定 Q）と同じく止めて読み直します。未保存の変更があるタブには印が付きます。ファイルが外で書き換えられたら、未保存の変更が無ければ読み直し、あれば知らせます。タブを閉じる・読み直す・エディターを閉じるときに未保存の変更があれば確認します
- **命令の表**（`Chart/ChartCommand.h`。182 回目）：命令ごとに、どの読み込みが受け付けるか（.tmg・.tja・変換してから読む昔の .tmg の命令）・引数の有無・囲みの種類と役目（始まり・次・終わり）・「境目」か・タイムラインに印を出すかを、1 行ずつ書いた表です。**命令を足すときは、ここに 1 行足してから**、読み込みの処理（`CommandTable`）と説明（`CommandHelp`）を書いてください。
  - 「境目」は、譜面の形や後ろの命令の読み方を変える命令です。音符ごとには書けず、音符の前後の命令を書き換えるときは、この行を越えて探しません（ノーツエディター・トランスフォーム・`NoteEditing`）。
  - 処理・書き方・説明・引数の欄は、使う所ごとに違うので、この表には入れていません。太鼓さん大次郎の知っている命令も、`DaijiroEnvironment` が別に持ちます。
- **テキストの入力の補助**（`EditorUi/ChartEditorAssist.cpp`・`Editor/CommandHelp`）：
  - **入力の候補**：行の頭の `#` の後ろでは命令（`CommandHelp` の表。.tmg なら引数の無いものは `()`、あるものは `(` まで入れる。TJA は TJA の書き方）、.tmg の命令の括弧の中で名前を書き始めると、`#VARIABLE`・`#FUNCTION`・`#CURVE` の Define で作った名前（文を書き換えるたびに作り直す）・`Formula::BuiltinNames`（`Math.sin` などと `PI` などの定数）・`TmgChartParser::SubstitutedNames`（`NowValue.Scroll` など）・言葉（`ChartHighlight::Keywords`）を、名前の始まりが合うもの、含むものの順に 60 個まで出します。↑・↓・PageUp・PageDown で選び、Tab・Enter で入れ、Esc で閉じる（そのキーは `Gui::EatKey` で使ったことにして、テキストに渡さない）。クリックで選んでも、キーはテキストが受けたまま。Ctrl+Space で、書き始める前でも出す。消したとき（Backspace・Delete）は、出していれば作り直すだけ
  - **命令の説明**：命令の名前にマウスを 0.35 秒止めると、書き方と短い説明（`CommandHelp`。TMG_FORMAT.md の命令一覧と同じ中身）を出す
  - **行番号**をクリックするとその行を改行まで選び（ドラッグで何行も）、ドラッグで選んでいる間に欄の外へ出ると、その向きへ送る（遠いほど速く）
  - **畳む**：`COURSE:` から次のコースの前まで・`#START`〜`#END`・`#BRANCHSTART`〜`#BRANCHEND`・`#N`／`#E`／`#M` の段・`#GRADATION(Set)`〜`(End)`・`#TEMPOSTART`〜`#TEMPOEND`・`#JPOSSTART`〜`#JPOSEND` を、行番号と文の間の印か右クリック（ここを畳む・すべて畳む・すべて開く）で畳む。範囲は書き換えるたびに作り直して渡し、行を足す・消すと畳んでいる範囲もずらす。畳んだ中にカーソルが入ったら開く
  - 行の畳み・行番号で選ぶことなどは、テキスト欄（`Gui/TextEditor`）が持つ。描く行・マウスの位置・上下の移動・スクロールは、畳んだ範囲を除いた「見える行」で数える。コードからカーソルを動かした・書き換えた後は、カーソルの見えるところへ送るだけで、フォーカスは移さない（ノーツエディターで置いても、キーはノーツエディターが受けたまま。定義へ移る・編集のメニューなど、テキストに入力を移すところは `ChartEditor::FocusText` で移す）
  - **書き方の確かめ**（`Chart/ChartLint`）：0.6 秒手を止めるたびに、書いている途中の文を裏のスレッドで全部のコースについて読み、最初のエラーを下の行（「✓ 書き方 OK」か「× N 行目: …」）とその行の赤い印に出す。読み込めなかった譜面はゲームの読み込み画面で待ち（`ChartLoader` の WaitingFix）、テキストの上に理由を出して、直して保存すると読み直す。知らせ（0.6.6α と値が違うなど）もテキストの上に出す
  - 下の行の右に、選んでいる範囲の文字・音符・小節の数（選んでいなければファイル全体の音符・小節の数）。テキストの文字の大きさは `EditorTextFontSize`（0 なら `EditorFontSize` と同じ）
- **再生（F5）**：エディターのウィンドウが入力を受けているとき、F5（「再生 → カーソルの小節から再生」）で、テキストのカーソルの行の小節（その行より後ろの最初の音符の小節。`ChartSourceMap::PositionOfLine`）から再生します（ゲームの「この小節から再生」（既定 Space）と同じ処理。`PlayingScene::StartFromCursor`）。読み込んでいる譜面のタブを選んでいないとき・文と時刻を対応させられないときは、今の小節から。未保存の変更があれば、保存して読み直してから再生します。再生中の F5 は止めます（`ReloadChart`（既定 Q）と同じく、読み直して停止中に戻る）。エディターからの頼みは `ChartEditor::TakePlayRequest`・`TakeStopRequest` で演奏画面が受け取ります
- **今の小節から**：時間軸のパネル（波形・スペクトログラム・立ち上がり・タイムライン・ノーツエディター）を選んでいるときの F5 は、テキストのカーソルではなく今の小節（譜面制作モードのカーソル）から再生します。タイムラインのツールバーの「テキストの小節 N へ」・右クリックの「テキストの小節 N へ」・タイムラインのダブルクリック（その小節へ移ってテキストも）で、テキストをその小節の行へ移します
- **小節送りのキー**：エディターのウィンドウが入力を受けているとき（タイムラインのクリックで小節へ移った後など）も、ゲームの小節送りのキー（キー設定の EditNextBar・EditPrevBar・EditLastBar・EditFirstBar。既定 PgUp・PgDn・End・Home。Shift で 4 小節ずつ）で送れます（テキスト・欄に入力しているときは、そちらが使う。エディターのウィンドウのキーはゲームに渡らないので、押したキーをゲームのキーコードで覚えて、キー設定と照らして PlayingScene に頼む。`ui::TakeEditorKeyPresses`・`KeyConfig::ShortcutMatches`）
- **編集のショートカット**：Ctrl+S（保存）、Ctrl+Z（元に戻す）、Ctrl+Y・Ctrl+Shift+Z（やり直す）、Ctrl+X・Ctrl+C・Ctrl+V・Ctrl+A（切り取り・コピー・貼り付け・すべて選択。テキストの中）、Ctrl+F（検索の欄を出す。Enter・F3 で次、Shift+Enter・Shift+F3 で前、Esc で閉じる。英字の大文字・小文字は区別しない。見つけたところを選んで、そこへ送る）、Ctrl+W（選んでいるタブを閉じる。読み込んでいる譜面のタブは閉じられない）、F5（再生・止める）。「編集」メニューからも選べます。**元に戻す・やり直す**は、テキストに入力しているとき（テキストの部品が入力を受けているとき）はテキストの部品が自分で受け（文だけが戻る。保存は Ctrl+S）、それ以外（ノーツエディター・トランスフォーム・タイムラインなどにいるとき）とメニューでは、読み込んでいる譜面の文（メニューは選んでいるタブ）を戻します。このとき、保存してあった文書は、戻した後の文も保存して読み直します（ノーツエディター・トランスフォームの書き換えは、いつも保存してあるので、置いた音符を Ctrl+Z で消すと、ゲームの譜面も戻る。未保存の変更があった文書は、文だけを戻す）。数や文を入力している欄があれば、Ctrl+Z などはその欄が先に受けます
- **右クリックのメニュー**：テキスト（元に戻す・やり直す・切り取り・コピー・貼り付け・すべて選択・検索（選んでいる文を探す）・カーソルの小節から再生・ここを畳む・すべて畳む・すべて開く）、テキストのタブ（保存・タブを閉じる・ほかのタブを閉じる（未保存の変更があるタブは残す）・エクスプローラーでフォルダを出す・パスをコピー）、波形・スペクトログラム・立ち上がり・BPM 推定・タイムライン（その時刻と小節・一番近い小節へ移る・その時刻から再生・その小節から再生・テキストのその小節へ・ここを OFFSET にする・小節 N の頭をここに合わせる・今の時刻を追いかける・今の時刻へ戻る）、インスペクターの行の番号（テキストのその行へ・この命令の小節から再生・命令の行をコピー）、エクスプローラー（後の「エクスプローラー」）。ノーツエディターの右クリックは音符・命令を消す、トランスフォームの右クリックは重なっている音符の一覧のまま
- **色分け**（`Editor/ChartHighlight.h`。連打・風船の区間（`50008` の `5` から `8` まで。行をまたいでも続く）の中の `0` は、区間の頭（`5`・`6`・`7`・`9`）と同じ色。区間とその頭の数字が行をまたいで変わる書き換えをしたら、全部を色分けし直す）：行全体と前の行の様子（`#START`〜`#END` の中か）を見て色を付けます。`//` コメント（`WAVEURL:` の値の中の `//` は除く）、`#命令`、ヘッダー（`TITLE:` など。名前はヘッダーの色、値は種類で：`TITLE`・`SUBTITLE`・`WAVE`・`GENRE`・`MAKER` などは文字列、`BPM`・`OFFSET`・`LEVEL`・`SCOREINIT`・`BALLOON` などは数、`COURSE` は言葉）、`#START`〜`#END` の中の数字と `,` だけの行は音符（数字ごとに 0 / ドン / カッ / 連打・風船の色）、ほかは式（文字列・数・`Math.sin` などの名前・TMG の `Define`・`int` などの言葉・記号）。`#START`・`#END` を書き換えたら全部を色分けし直します
- **音符の色**：0 は薄い灰、ドン 1 は赤・カッ 2 は青、大ドン 3・大カッ 4 は濃い赤・濃い青、連打 5・終わり 8 は黄、大連打 6・風船 7・くす玉 9 は濃い橙、連打・風船の区間の中の 0 は区間の頭と同じ色（色の番号と色は `Editor/ChartHighlight` が持つ）
- **波形**（`Editor/Waveform.h`。1 画素の区間は、画面の左端ではなく曲の時刻 0 から数えた格子に固定して、送ってもちらつかないようにし、画素の途中から始まる分はずらして描く。RMS は前後の値の間を直線で補う）：曲を別のスレッドで 1 チャンネルにし、16 サンプルごとの最小・最大を 4 倍ずつまとめた段（拡大・縮小しても数個の値で描ける）、20ms の窓を 10ms ずつずらした RMS の包絡線、RMS の増えた分が前後 0.25 秒の平均の 1.5 倍と最大の RMS の 2% の和を超えた山（50ms より近いものは大きい方）を立ち上がりの目印（上の橙の線）として描きます。赤い線が今の時刻
- **好きな時刻から再生・OFFSET**：波形・BPM 推定のダブルクリックと、時間軸のパネルの右クリックの「N 秒から再生」で、小節の途中の時刻からでも再生します（`ChartEditor::TakePlayTimeRequest` を演奏画面が受け、`PlayingScene::StartFrom`。止めると、その時刻を含む小節に戻る）。右クリックの「ここを OFFSET にする」「小節 N の頭をここに合わせる」は、その小節の頭がその時刻に来るように `OFFSET:`（最初の小節が曲の −OFFSET 秒）を書き換えて保存します（1ms に丸める。無ければ BPM の行の後ろに足す。`ChartEditor::AlignBarlineTo`）
- **BPM 推定**（`Editor/TempoEstimate`）：スペクトログラムの立ち上がりの強さから、前後 0.1 秒の平均を引いた手がかりの自己相関を、0.1 秒ごとに前後 3 秒で（裏のスレッドで作る。4 分の曲で 0.5 秒ほど。作っている間は前のものを出す）、60〜300 BPM の 1 拍の長さについて求め、その山を候補にします。**候補ごとに 1 拍と 16 分音符のマス目を置き**、マス目の上の手がかりの平均が窓全体の 1.3 倍に満たない・16 分のマス目の上がマス目の間（半分ずらした位置）の 2 倍に満たないものは、リズムが合わないので捨てます。**音符の長さの聞き分け**：窓の中の音の頭の、隣どうしの間隔を候補の 1 拍の長さで割り、1 小節・2 分・付点 4 分・4 分・付点 8 分・8 分・3 連符（12 分）・16 分・6 連符（24 分）・32 分のどれか（長さの ±8% か ±0.02 拍の大きい方の中で一番近いもの）に当てはめ、山の大きさで重みを付けて、それぞれで説明できた割合と、よく使う音符ほど重みの高い「説明のつき方」（0〜1）を出します（間違った BPM では、16 分が 3 連符に見えたり、説明のつかない間隔が増えたりする。`TempoEstimate::NoteValues`）。**選び方**：目安が無いときは、**学習したモデル**（`Editor/TempoModel.h`。`tools/TrainTempoModel.py` が、18 曲の譜面の BPM を正解にして学習した重み）の点（自己相関・マス目の乗り方・説明のつき方・捨てたか・BPM の高さ・音符の長さの割合の重み付きの和）の一番大きい候補を選びます（捨てた候補も、捨てたことを特徴の 1 つにして比べる：速い曲では正しい BPM の 16 分のマス目が細かすぎて捨てられやすいため）。目安があるときは、捨てなかった候補から、自己相関 × 目安から離れるほど下げた重み × 説明のつき方 の一番大きいものを選びます。選んだ長さは、窓の中の音の頭（手がかりの山。列より細かい時刻）を 16 分のマス目に当てはめた重み付きの最小二乗で詰めます（列の刻み 11.6ms より細かく決まる。BPM 173.5 のクリック音で誤差 0.01）。**目安の BPM**（パネルの上の欄。0 なら使わない）か「譜面の BPM を目安にする」（時刻ごとの譜面の BPM）があれば、候補を目安の前後 ±15% だけにし（合うものが無ければ目安の半分・倍の前後でも探して、目安の側にそろえる：譜面は 330 で音は 165 で刻む、など）、倍・半分を取り違えません（editor_layout.ini の `TempoGuide`・`TempoGuideChart`）。**ノーツに合わせる**（パネルの「ノーツに合わせる」。editor_layout.ini の `TempoNotes`。初めは入っている）：今の分岐の叩く音符（ダミーを除く）の、曲の時刻と拍の位置（前の音符からの時刻の差（#DELAY の分を除く）× その区間の BPM ÷ 60 を足したもの。`NotesSnapshot::tempoNotes`）を渡し、窓の真ん中の区間（BPM が変わらず、1ms より長い #DELAY も時刻の戻りも無いところ。真ん中より前の最後のノーツの区間）のノーツが 8 個以上ある窓では、ノーツに合わせて測ります。ノーツから使うのは「何拍目か」だけで、時刻は音の頭から測ります（譜面の BPM がずれていれば、音の BPM が出る）：ノーツの譜面の時刻を、窓の真ん中を中心に伸び縮み（±5%）・ずらして、ノーツの上の手がかりの和が一番大きいところを探し（ずらしはまず ±70ms。前の窓が同じ区間で測れていれば、そのずらしの前後を探す（譜面の BPM が少しずれて、ノーツが音から少しずつ離れていくところをたどる）。音の頭が足りなければ ±半拍まで広げる）、ノーツごとに一番近い音の頭（±35ms と 1/8 拍の小さい方の中）を見つけて、音の頭の時刻 = 切片 + 拍の位置 × 1 拍の長さ を重み付きの最小二乗で決めます（ずれの大きいものを除いてもう一度）。音の頭が見つかったノーツが 70% 未満・見つかったノーツが 2 秒にわたらない窓（曲の頭・休みの前後・短い区間）は、音だけの見当にします。区間ごとにするのは、BPM が大きく変わるところ（倍にするなど）をまたいで 1 つの速さで当てはめると、両側が混ざるためです。ノーツに合わせた点は緑で描き、確からしさは音の頭が見つかったノーツの割合。マウスを乗せると、ノーツの数・見つかった割合・ノーツと音の頭のずれ（中央値。音の頭の見つけ方で数 ms〜十数 ms 遅れて出るので目安）・音だけの見当も出します。時間ごとの見当（0.1 秒ごとの点を直線でつなぐ。見当を出さなかった窓では切り、点の間が 6px 以上なら点も出す。濃いほど確か。**変化をくっきり（逆畳み込み）**：見当は前後 3 秒の窓の中で均したものなので、BPM が変わるところは窓の長さだけなだらかになる。そこで、見当（log2 BPM）を「点ごとの本当の BPM に窓の形を畳み込んだもの」と見て、確からしさ × |畳み込んだもの − 見当|（0 の近くだけ 2 乗）の和 ＋ 全変動（隣どうしの差の絶対値の和）を一番小さくする本当の BPM を ADMM で求める（段々になり、飛び離れた見当に引っぱられにくい。変化は、確からしさ × 秒 の和が 0.6 を越える見当に支えられたものだけ残る）。窓の形は、箱 × 点ごとの受け持ちの音の強さ（窓の中では音の大きいところほど見当に効くため）。解く前に見当のオクターブを前の点にそろえ（倍・半分の取り違えで段ができないように）、まとまりごとに多数決で戻す（倍・半分を行き来する見当も、区間ごとにどちらかにそろう）。0.6 秒より短く続く変化は 1 つの段にまとめ、段で区切った区間は、窓の中が平らな点の見当の重み付きの中央値にする。なだらかな変化（それより長く続く変化と、同じ向きの段が 9 秒より近くに続くところ：リタルダンドなど）は見当のまま。どの点も、窓の中の見当の範囲に収める。`TempoEstimate` の `sharp`。パネルの「変化をくっきり（逆畳み込み）」で切り替え、editor_layout.ini の `TempoSharp`。マウスを乗せると、2 番目の候補（選んだものと 3% 以上違うもので点の一番高いもの。倍・半分で迷っているのが分かる）と、聞き分けた音符の長さの割合も出す）と、譜面の BPM（赤い段々の線）と、曲全体の見当（確からしさで重みを付けた中央値）を出します。目安が無いときは、倍・半分・4/3 倍の値になることがあります（学習した曲に速い曲が多いので、モデルは速めを選びやすい。150 BPM の曲を 300 に、105 を 210 に、など）
  - **譜面の BPM のわずかな誤差**（`TempoEstimate::MeasureDrift`。182 回目）：ノーツに合わせて測った点の「ノーツと音の頭のずれ」を、時刻に対する 1 本の線と見て、曲の頭と終わりのずれ・直した BPM（`Drift::BpmFactor`）を出します。点の一部は 16 分音符 1 つ分ずれた所へ合ってしまうので、最小二乗をそのまま使わず、前後 6ms にいちばん多くの点が乗る線を探してから、乗った点だけで当てはめ直します。点の 7 割以上が乗り、曲の 7 割以上に広がり、曲の 35% 以上を点が覆うときだけ出します（曲が 30 秒以上。誤差は 1% まで）
- **スペクトログラム・立ち上がり**（`Editor/Spectrogram.h`）：波形と同じスレッドで、ハン窓（既定 2048 サンプル）を既定 512 サンプルずつずらした短時間フーリエ変換（44.1kHz で 1 列 11.6ms）を、30Hz〜16kHz の対数の周波数 256 段の dB（曲の最大から 80dB 下まで）にします。立ち上がりのパネルは、段ごとのスペクトル流束（前の列の同じ段と上下の段の最大からの増え。20dB で一番明るい）と、その平均の強さの線、強さの山（前後 0.25 秒の平均の 1.4 倍 + 0.05 を超え、50ms 以上離れたもの）の目印。画像は 2048 列ずつの RGBA8 の GPU の画像にして（`ui::CreateEditorTexture`。`Sdl/EditorWindow` が SDL_GPU で作ってすぐ送る）、見えるところだけを 1 フレームに 2 枚まで作ります。**上限**：列は 65536 まで（長い曲は隣の列をまとめる。44.1kHz で約 12 分 40 秒を超えると 1 列が 2 ホップ以上になる）、計算した値は 1 曲で 16MB ×2、GPU の画像は全部作っても 65536 × 256 × 4 バイト ×2（約 128MB）まで。曲の頭からの時刻・拡大・送り・今の時刻・小節線は波形・タイムラインと同じです。**GPU で計算する**（既定で入っている。ツールバーのチェック）：FFT と段にまとめるところを、ゲームと同じ GPU のデバイスの計算シェーダーで行います（`Sdl/GpuCompute`・`Sdl/shaders/Stft.hlsl`。1 グループで 1 列、共有メモリの中で基数 2 の FFT。2048 列ずつ送って読み戻し、まとめる列の最大は CPU で。シェーダーは `compile_compute.sh` で SPIR-V と DXIL にした `StftShaders.h` をリポジトリに入れる）。使えないとき（デバイス・シェーダーが無い・失敗した）は CPU で計算します。結果は CPU と同じ（見える範囲の差は 0.002dB ほど）で、async（3 分ほど）の FFT は Release で CPU 0.21 秒 → GPU 0.014 秒。チェックにマウスを乗せると、今のものをどちらで何秒で作ったかを出します（`[TMGEditor][Spectrum]` の `Gpu`）。読み終えるまで（スペクトログラムも作り終えるまで）波形も出ません
- **スペクトログラムの細かさ**：スペクトログラム・立ち上がりのパネルの上の欄で、「時間の細かさ」（列をずらす幅。32〜4096 サンプル。小さいほど時間方向に細かい。ミリ秒も出す）と「窓」（512・1024・2048・4096 サンプル。小さいほど音の頭がくっきりし、大きいほど低い音の高さが細かく分かれる）を選べます。つまみを放したとき・窓を選んだとき（値が決まったとき）だけ作り直し、作り直している間は前のものを出しておきます（`Waveform::Load` が同じ曲を別の設定で読み直すとき `Rebuilding`）。列の数の上限は 65536（3 分の曲をずらす幅 128 サンプルで作っても、隣の列をまとめない）
- **スペクトログラムの濃淡・くっきり**：「暗い所を切る」（これより弱いところを黒にする。0〜0.9）と「濃淡」（ガンマ。1 より小さいと弱い音も明るく、大きいと強い音だけが明るい）は、画像だけを作り直します（見えるところから 1 フレームに 2 枚ずつ）。「くっきり」（0〜10）は、窓の長さで時間方向にぼやけた分を、段ごとに Richardson-Lucy 法の逆畳み込みで戻して、音の立ち上がりをくっきり見せます（重みはハン窓の 2 乗どうしの重なり。前後 8 列まで。数は繰り返す回数。作り直す）。どれも `[TMGEditor][Spectrum]` に保存
- **立ち上がりの補正**：立ち上がりのパネルの 2 段目で、目印の見つけ方を変えられます（作り直さずにすぐ見つけ直す。`Spectrogram::FindPeaks`）：「目印の感度」（前後 0.25 秒の平均の何倍を超えたら目印にするか。既定 ×1.4）・「下限」（それに足す値。既定 0.05）・「まとめる間隔」（これより近い目印は大きい方だけ。既定 50ms）。**「聴こえ方に合わせる」**（作り直す）を入れると、人が音の頭として聞き分けられる立ち上がりに寄せます：段ごとに耳の感度（A 特性）で重み付けし、前の列ではなく 20ms 前の列と比べ（ずらす幅を小さくしても、ゆっくり大きくなる音を頭と見ない）、その列で一番大きい段より 50dB 以上小さい段（大きい音に隠れて聞こえない）は数えません。設定は `[TMGEditor][Spectrum]` に保存
- **タイムライン**（音符は見るだけ。上の目盛りのドラッグで時刻を送り、Shift + クリック・ドラッグでトランスフォームで選ぶ。下にトランスフォームの帯。ゴーゴー・JPOSSCROLL の印は、演奏の進みで倒される `GOGOFlag`・`JPOSFlag` ではなく、読み込んだときに付ける `WrittenEvents` を見るので、通り過ぎても消えない）：波形と同じ時間軸（曲の時刻 = 譜面の時刻 − BlankTime）で、小節線と番号（水色がカーソルの小節）・音符（ドン赤・カッ青・大きい音符は大きく・連打と風船は終わりまでの帯。ほかの分岐とダミーは薄く）・命令（BPM・SCROLL・DELAY・GOGO（区間を橙で塗る）・SECTION・LEVELHOLD・SUDDEN・JPOS・BRANCH・TMG の GRADATION と HiSpeed）を並べます。ホイール（と横のホイール）かドラッグで送り、Ctrl + ホイールでマウスの位置を中心に拡大縮小、クリックで一番近い小節へ移ります（譜面制作モードで止めているとき。`/barlinecount` と同じ）。「今の時刻を追いかける」（タイムラインのツールバーか「設定」メニュー。既定で入っている。Ctrl+L で切り替え。ドラッグ・ホイールで送るとやめる）では、今の時刻をいつもパネルの決めた位置（「追いかける位置」。タイムラインのツールバーか「設定」メニュー。左端 0%〜右端 100%、既定は真ん中 50%。editor_layout.ini の `[TMGEditor][View]` に保存）に置き、再生中は時刻と一緒に滑らかに流れます（波形・スペクトログラム・ノーツエディターも同じ時間軸）。小節を移った・再生を始めたなど時刻が跳んだときは、約 0.3 秒かけて滑らかに真ん中へ戻ります。追いかけている間のホイールの拡大・縮小は、今の時刻を真ん中にしたまま。音符を置くのは、次のノーツエディターです
- **ノーツエディター**（1 次元。`EditorUi/ChartEditorNotes.cpp`・`Editor/NoteEditing.h`）：タイムラインと同じ時間軸に、音符を大きく、小節ごとの分割の線（拍は長く。詰まりすぎるときは拍だけ・小節線だけ）と一緒に出します。**分割数**（4/4 の 1 小節を何等分した位置に置くか。拍子の違う小節は拍子を掛けた数のマス目：`#MEASURE(3/4)` で 16 分割なら 12 マスで、拍（4 分音符）ごとに長い線。掛けて整数にならなければ、その小節を分割数で等分。`ChartEditor::TicksOf`）は 1〜1536 を自由に入力でき（4・8・12・16・24・32・48 はボタン）、左の「分割数」を押すと **osu! 風の拍の出し方**（「拍」。1 拍を何等分するか：1/4 = 1 小節の 16 等分、1/6 = 24 等分。1 小節を 4 拍として数える。入力も 1/N の N）に切り替わります。**拡大**（時間軸の px/秒。ホイールと同じ。今の時刻の位置を動かさずに変わる）と**音符**（音符の大きさの倍率 ×0.25〜×4）もツールバーで変えられます（分割数の出し方と音符の倍率は editor_layout.ini に保存）。音符は時刻の遅いものから描くので、重なったときは前の音符が手前です（タイムラインも同じ）。種類（ドン・カッ・大ドン・大カッ・連打・大連打・風船）を選んで、左クリックで置き、右クリックで消します。**新しい小節**：ツールバーの「小節を足す」で、最後の小節の後ろに空の小節（`,`。長さは最後の小節と同じ）を足します。最後の小節より後ろをクリックすると、そこまで小節を足して音符を置きます（足す小節は点線の枠で出す。連打・風船は小節を足すだけ。64 小節先まで）。**連打・風船は 2 回続けて置いた間**：1 回目のクリックで片方の端、2 回目でもう片方の端を決めます（どちらが先でも、別の小節でもよい。途中で分割数を変えてもよい。右クリックか Esc でやめる）。始まりに連打・風船の文字、終わりに `8` を書き、間にあった音符は消します（.tmg は連打の間に音符があると、そこで連打が終わるため）。右クリックで消すとき、連打・風船は始まり・終わり・間のどこを押しても、始まりと終わりを一緒に消します。譜面の文をただ 1 つの元にして、その小節の音符の行を書き換えます。**保存はしません**（Ctrl+S で保存したときと、F5 などで再生するとき（保存してから再生する。`ChartEditor::SaveBeforePlay`）に、ゲームが読み直す。テキストの「元に戻す」（Ctrl+Z）で戻せる）。保存していない文は、エディターが裏のスレッドで読み込んでいる譜面のコースについて読み（`ChartLint::ParseCourse`。ゲームの読み込みと同じ解析。乱数で音符を入れ替える RandomRate は 0 にし、曲の前の空白はゲームの譜面に合わせる。`ChartEditor::UpdateDraft`）、ノーツエディターはその読んだもの（文と時刻の対応・音符）で出す・置くので、保存せずに続けて置けます（テキストで書き換えた文も、読み終えるとノーツエディターに出る）。読み終えるまで（小さい譜面なら 1〜2 フレーム）は置けず、書き方の誤りで読めなければ理由を出します。トランスフォーム・インスペクター・タイムラインなどは、今までどおりゲームが読んだ（保存した）譜面を使います。置く位置が今の文字と重なればその文字だけを書き換え、重ならなければ小節の文字の数を分割数との最小公倍数にそろえます（文字ごとに後ろへ `0` を足すので、行の間にある命令も含めて、どの時刻も変わりません。1536 文字を超えるならやめる）。空の小節 `,` には分割数の数の文字を入れます。並べ直した後に文字を減らす（まとめる）ことはしません。**置けないとき**：保存していない文を読んでいる途中・その文に書き方の誤りがある、読み直し中、#INCLUDE 先の行・旧形式の .tja を .tmg に直して読んだ譜面（文と時刻を対応させられない）。小節の中の位置と時刻は、読み込んだときの文字ごとの時刻で行き来します（`ChartSourceMap::Measure::TimeAt`・`FractionAt`。小節の途中で `#BPMCHANGE`・`#DELAY` などがあって等分にならない小節だけ、読み込みのときに `BarlineData::SlotSpans` に残す：`ChartParseCommon::SlotSpanRecorder`。等分の小節は、頭から小節の長さ（`BarlineData::Length`）までの等分。`#DELAY` の飛びの中をクリックしたら、近い方の端の文字）。拍子が負の小節（`#MEASURE(-1/4)` など。時刻を戻る）は、終わりから頭までを範囲にし（`ChartSourceMap::Measure::Low`・`High`）、重なった小節と同じく別の段に出して置けます。**分岐**：**命令の印**：小節の番号の下に、譜面の文に書いてある命令（#START・#END・分岐の段の印を除く。分岐の外と、書き換える分岐のもの）を、効く時刻に出します。6px の中のものは 1 つにまとめ、2 つまでならそのまま、もっと多ければ「最初の命令 +N」と出し、名前は 2 段に重ならないように置きます（入らなければ印だけ。小節の番号も重なるなら出さない）。印にマウスを乗せると、まとめた命令の一覧（行と命令）を印の位置に出します（`DrawCommandList`。マウスには付いて動かない。20 行か画面に入りきらなければ、一覧の中へマウスを動かしてスクロールできる。入りきっていればマウスを受け取らない）。ツールバーの「分岐」で、見る・書き換える分岐（演奏中の分岐・普通・玄人・達人）を選べます（B キーで順に切り替え。分岐の段の小節は段の色を薄く敷き、始まりに段の名前を出す）。「並べて出す」（既定で入っている。譜面に分岐があるとき）では、普通・玄人・達人を 3 段に並べて出し（分岐の外の音符はどの段にも。段の名前は左上、書き換える分岐の段は少し明るい）、マウスのある段の分岐に置く・消します（押した段が、書き換える分岐になる。editor_layout.ini の `NotesParallel`）。分岐の中は、選んだ分岐（`#N`・`#E`・`#M`）の小節に置きます。**キー**（パネルを選んでいて、欄に入力していないとき）：1〜7 で音符の種類（譜面の数字と同じ。1 ドン・2 カッ・3 大ドン・4 大カッ・5 連打・6 大連打・7 風船。命令を置いているときは音符に戻る）
- **ノーツエディターの命令・表示**：ツールバーの「音符」を「BPM」「拍子」「スクロール」に切り替えると、左クリックでその位置（分割の位置。拍子は小節の頭）に `#BPMCHANGE`・`#MEASURE`・`#SCROLL` を置き（.tmg は `#BPMCHANGE(180)`、.tja は `#BPMCHANGE 180`。値は欄に書く。式も可。BPM が空なら、その時刻の BPM）、右クリックでその位置のすぐ上の同じ命令を消します。位置に文字が無ければ、小節の文字を増やしてから（時刻は変わらない）、その文字の前で行を分けて書きます。すぐ上に同じ命令があれば書き換えます。BPM・拍子・スクロールの変わるところは、小節の番号の下に色付きの文字で出します。**拡大率はほかの時間軸のパネル（波形・タイムラインなど）と別**で（`[TMGEditor][View]` の `NotesPxPerSec`）、送り位置も別に持ちます（追いかけ・追いかける位置は共通）。ツールバーは、入らないところで次の行へ折り返します（置くもの（音符・BPM・拍子・スクロール）と音符の種類のボタンは、いつも 2 行目から）。音符を置いた後は、譜面を読み直している間も前に読んだ譜面（音符・小節・命令の印）を出しておくので、点滅しません（`UpdateNotesSnapshot`）
- **時間の重なった小節**（ノーツエディター）：小節の範囲（頭から、小節の長さ `BarlineData::Length` まで。`#DELAY` で次の小節が前に来ても、その小節の長さ）が時間の上で重なるときは、段の中を上下に分けます。小節は文の順に、空いている一番上の段へ（長さ 0 の小節は段を増やさない。8 段まで）。音符は、その小節線の `BarlineData::FirstNote`（小節線を置いたときの、次に置くノーツの番号）から次の小節線のものの前までを、その小節の音符とします。マウスのある段の小節に置く・消します（`ChartEditor::MeasureForEdit`）
  - **重ねた範囲**（`#LAYERSTART`）：元の流れの小節を先に段に入れてから、重ねた小節を下の段へ入れます。下の段の小節の番号は、その段の左上に出します（段が低いときは、一番上の行の空いている所だけ。`ChartEditorDraw.h` の `LabelSpots`）。
  - **前後のもの**（前後の音符・小節、連打の間に消す音符、「値が変わった」の印）は、同じ流れの番号の中だけで探します（`NoteLocator`・`ChartSourceMap`）。文の上で次の小節が、時刻の上で次とは限らないためです。
  - **戻す命令**（トランスフォームなど）は、範囲の境目の行を越えずに、その手前に書きます（`ChartSourceMap::NextLayerLine`）。足す小節は、最後の小節が重ねる範囲の中なら、`#LAYEREND` の後ろに書きます（`LayerEndLine`）。
- **BPM で流す**（ノーツエディターのツールバー。`[TMGEditor][View]` の `NotesBpmFlow`）：ゲームの画面と同じく、BPM が速いところほど速く流れる（音符の間が広い）ように時間軸を伸び縮みさせます（区間ごとに |BPM| ÷ 最初の BPM の速さ。`Editor/TimeWarp.h`）。拡大率は最初の BPM での 1 秒の幅で、分割の線・置く位置・マウスの時刻もこの伸び縮みに合わせます
- **トランスフォーム**（2 次元。使い方は EDITOR.md の 6 章。`EditorUi/ChartEditorTransform*.cpp`・`EditorUi/ChartEditorProperties.cpp`・`Editor/TransformState.h`）：ゲームが描いた結果をそのまま映し（エディターは音符を描き直さない）、その上に、選んだ音符の道具の取っ手だけを重ねます。
  - **映す**：`PlayingRenderer::DrawNotesLayer` が、そのフレームに描くノーツ（`plannedNotes_`）を、ノーツを描く範囲（画面の中心から ±DrawRange）の絵にもう一度描き、描いたノーツ（`NoteSprite`。番号 `index` つき）も渡します（`ChartEditor::NotesLayer`。欲しがっているときだけ）。「ゲームの画面」なら、ゲームの画面のテクスチャ（`gfx::ScreenEditorView`）と、画面の外の分のノーツの絵。クリックで選ぶのも、選んでいるものの輪も、描いたノーツの位置・形で決めます。右クリックの「近くのもの」は、`PlayingRenderer::AnswerNearbyQuery` が、出ていないノーツも含めて位置を求めて渡します（番号の順 = 記述順）
  - **時刻を送る**（`ChartEditor::ScrubTime`）：止めているとき、`PlayingScene::UpdateEditMode` がその時刻を今の時刻にして状態を作ります（SUDDEN・JPOSSCROLL・NOTESPAWN・GRADATION などは、停止中は毎フレーム読み込んだ値から進め直しているので、小節の途中でもそのまま作れる）。小節を送る・再生の位置を決めると、やめます。覚えるのは曲の時刻なので、読み直しても続きます
  - **値**（`TransformEntry`）：選んだ・変えた音符ごとに、譜面に書いてある値（`loaded`）と変えた値（`desired`）を持ちます（ほかの音符を選んでも残る）。音符は「小節と、その小節の何文字目か」（`TransformKey`）で覚え、読み直したら探し直します（`NoteLocator`。小節線の `FirstNote` から次の小節線の `FirstNote` の前までの、`0` でない音符を、文の `0` でない文字と順に対応させる）。GRADATION は `GradationEdit`（キー・設定・区間）。戻す・やり直すは、この全部（`TransformDraft`）の写し
  - **後ろの音符にも続ける**（`TransformSettings::carryAll`。既定）：変えていないまとまりは、前の音符で変えた値が続いていればそれに従います（`TransformEntry::Follow`。`shown` と `desired` を、今ゲームに出ている譜面の値に合わせる）。書いてある値と同じ値でも、決めた値（`pinned`）は、前の音符の値が続かないように書きます。Lerp の最初の音符は、値が変わらなくても命令を書きます（`forced`）。Lerp の終わりの値を次の音符に書くとき（`TransformSettings::lerpEnd`）は、次の音符を選ばずに足し（`LerpEndEntry`）、入れたまとまりに印を付けます（`lerped`。書かない設定で掛け直したら、その分だけ元に戻す）
  - **いくつか選んだとき**（`ApplyTransformField`）：同じ値・足す・少しずつ（Lerp）。つまんでいる間は、つまみ始めたときの値に戻してから変え直します
  - **命令文を少しずつ変える**（`Editor/CommandLerp.h`・`ChartEditor::ApplyLerpText`）：`#SCROLL(1~2, 0~-1)` のようなひな形を、音符ごとの割合（`TransformRates`。[一番前の音符, 一番後ろの音符の次) を 0〜1 とする）で 1 行の命令にし、`TransformWriter::Read`（`Commands` の逆）で値に直します。値として持っていない命令（`#DELAY` など）は、その行を `TransformEntry::extra` に持ち、音符の前に足します。GRADATION を入れているときは、キーの時刻を割合として、キーの値を変えます
  - **この時刻の位置**（`ChartEditor::PositionField`）：スクロールを 1 変えると今の時刻の位置が何 px 動くか（`TransformTravel`。スクロール 1 と 0 の位置の差。音符・時刻ごとに違うので、`TransformField::getAt`・`setAt` は音符も受け取る）から、スクロールと位置を互いに直します
  - **BPM・拍子**：`#BPMCHANGE`・`#MEASURE` を変えると時刻が変わるので、帯・判定の時刻は、今ゲームに出ている譜面の時刻（`TransformEntry::liveTime`）を使います。拍子は小節の途中では変えられないので、`TransformInserts` がほかの値とは別に、小節の頭に書きます（後ろに続けないなら、変えない小節の頭で戻す）
  - **書く**（`TransformInserts`）：音符の順に、その音符の前で効いている値（すぐ前の音符か、後ろに続ける前の音符で変えた値。間の文が変えるまとまりは、書いてある値）から変えた値にする命令を前に、後ろに続けないまとまりは、次の音符を変えないなら元の値に戻す命令を後ろに入れます（`NoteEditing::InsertCommands`。すぐ上・下の同じ名前の命令は書き換える。間の空の行・コメント・ほかの命令は飛ばす。字下げはそろえる。音符の後ろが `0` と `,` だけなら、行を分けずにその後ろへ）。`#NOTESPAWN` の秒数は命令のあった音符から数えるので、後ろの音符から見た秒数に直して比べます（`NoteTransform::SeenLater`）。`VisibleSpan` は、`#SUDDEN`・`#NOTESPAWN` をまとめた「見える区間」
  - **ゲームに映す**（`TransformPreview`）：変えるたびに、書いた後の文を裏で読み（`ChartReadJob`。中身は `ChartLint::ParseCourse`。ゲームの読み込みと同じ解析・同じ乱数の種）、`PlayingScene::SwapChart` がゲームの譜面の中身と入れ替えます（`ChartData::SwapParsed`。曲・時計・今の時刻などはそのまま。音符は演奏で書き換わらないので、戻す手間は無い）。元の譜面は持っておき、やめたら戻します。再生もそのままできます（止めると読み直すので、また映し直す）。0.9MB の譜面で、読むのに約 0.07 秒・入れ替えに約 0.04 秒。映した譜面の値を読み返し、決めた値と違えば知らせます（`CheckTransformResult`）
  - **適用**：文に入れて保存します。映している譜面が書いた文のものなら、そのまま使います（`AdoptTransformPreview`。読み直さない）。そうでなければ、いつもの読み直し
  - **`#GRADATION(Set, …)` の 6 つ目（キーの時刻）**：帯でキーの時刻を動かせるように足した書き方です（`GradationData::KeyTimes`。省くと今までどおり等しい間隔。等しい間隔なら書かない）。値の数がキーの時刻の数と違う命令はエラーにします（`TmgChartParser::CheckKeyCount`）
  - **キーの割り当て**（`Editor/EditorKeys.h`）：エディターが受けるキーを `EditorKeymap` の表にまとめ、プリファレンスの「キー」で変えられるようにしています（`editor_layout.ini` の `[TMGEditor][Keys]` に、既定と違うものだけ「Ctrl+Shift+Z|F12」の形で残す）。テキストの部品が受けるキーも、`gui::TextKey` の表（`TextKeyTable`）にして渡します（部品の既定は `TextEditor::DefaultKeys`）。動かすキーは Shift を足すと選びながら動きます
  - **テキストの VS Code と同じ編集**（`Gui/TextEditor`）：Ctrl+D（`AddNextOccurrence`）・Ctrl+Shift+L（`SelectAllOccurrences`）、選ばずに写す・切り取ると行ごと（`Copy`・`Cut`。行ごと写した文はタブで共有する `lineClipboard_` に覚え、同じ文を選ばずに貼ると行の頭に入れる）。F12 の定義へ移る・Ctrl+H の置換は `ChartEditor::GoToDefinition`・`ReplaceAll`（全部を選んで `ReplaceSelections` で 1 回に）
  - **`#GRADATION(Set, In~Out~In, …)`（区間ごとの進み方・曲線）**：値と値の間ごとの動き方です（`GradationData::Eases`。1 つずつなら空で、どの区間も `Ease`）。片方だけ並べたときは、もう片方はどの区間も同じ。値の並び・`#VARIABLE(Write, v, a~b)`・キーの時刻の数が、並べた数より 1 つ多くなければエラーにします（`CheckKeyCount`。`EaseList`）。トランスフォームでは `GradationSetting::each`（「区間ごとに決める」）。名前は `Easing::ModeNames`・`CurveNames` にまとめてあります
  - **差分**（`Editor/LineDiff.h`）：書く前と後の文を比べます（少しの行を足した・消した・書き換えた文のための、近くの同じ行を探すだけの比べ方）
- **難易度を選び直す**（`ChartEditor::RequestCourse`）：難易度の一覧は、書き方の確かめ（`ChartLint::Check`）がヘッダーから調べたものです（`ChartLint::Course`）。選ぶと、`PlayingScene`（読めなかった譜面を直しているときは `ChartLoader`）が `TakeCourseRequest` で受け取り、`SongSelection::course` と `ChartData::SourceCourse` を変えて読み直します
- **無い難易度を足す**（`ChartEditor::AddCourse`・`Editor/CourseWriter`。184 回目）：足す行と入れる場所は `CourseWriter::Add` が決めます。`Content::Timing`（空の譜面）は、小節と、曲に合わせる命令（`CourseWriter::FollowsSong`：BPM・拍子・ディレイ・ゴーゴー・歌詞、`#IF`・`#LOOP`・変数の定義など）だけを残します。分岐の後の時刻は最後に書いた段で決まるので、分岐は最後の段の小節にし、重ねる命令は始めの範囲だけにします。小節の途中に命令があれば、同じ時刻になるように、いちばん少ない数の `0` で分けます。`Content::Copy` は全部を写します。文に入れたら（元に戻せる）、上の `RequestCourse` で保存して読み込みます。読み込むたびに、選曲画面の一覧の題名・難易度・★も今のヘッダーのものにします（`SongLibrary::Refresh`）
- **選んだ範囲の命令を消して整える**（`ChartEditor::DrawCommandCleanPopup`・`Editor/CommandRemover`。186 回目）：消せる命令の種類は `CommandRemover.cpp` の `kGroups` の表です（`ChartCommand` に命令を足して、どこにも分類しなければコンパイルが止まります）。範囲の後ろの音符のための値は、元の文と消した文の両方で「今効いている値」を前から追い（`StateWalk`）、違ったものを書きます。書く所は、範囲のすぐ後ろと、値が前の値へ戻る所（分岐の次の段・重ねる次の範囲・それぞれの終わり）です。取り込むファイルの中の命令も、`ChartLines` で展開したもので追います。値を持ち続ける命令を足したら、`StateKey` と `IsDefault` にも足してください
- **変化の曲線**（`.tmg` の `#CURVE`。書き方は TMG_FORMAT.md の 7 章）
  - **読む**：作った曲線（`BezierCurve`。作った後は変わらない）は `ChartData::Curves` に並べ、使う命令は同じ 1 つを指します（`GradationEase::custom`）。値の並びのたどり方（進み方・曲線・キーの時刻）は `KeyMotion` にまとめ、`#GRADATION`・`#TEMPOSTART`・`#JPOSSTART` が同じものを使います（読むのは `TmgChartParser::ReadKeyMotion`）。
  - **描く窓**（`EditorUi/CurveWindow`）：点を動かすのは窓の中だけで、譜面の文に書くのは `ChartEditor` です。文の行との行き来は `CurveCommand`。
  - 無い名前を書いた `#GRADATION` は、今までどおり `In`・`Linear` で読み、エディターにだけ知らせます（`ChartNotices`。`AddWarning` は遊ぶときに窓を出すので使わない）。
- **BPM が少しずつ変わる区間**（`#TEMPOSTART`〜`#TEMPOEND`。`TempoRegion`・`TempoCurve`）
  - **2 回読む**：区間の長さは終わりまで読まないと決まらないので、1 回目で長さを測り（`tempoMeasured_`）、2 回目でその長さの曲線を使って時刻を決めます。長さが変わるなら（中の `#IF` が `NowValue.BPM` を見るなど）、決まるまで読み直し、決まらなければエラーです。区間の無い譜面は 1 回だけです。
  - **時刻**：位置（拍）p までの時間は ∫ 240 ÷ BPM(u) du。区間の中の音符・小節線の時刻はこの積分の差で決め、`BPM` にはその場所の値を入れます。普通のスクロールは、この値だけで流れます。
  - **`#BMSCROLL`・`#HBSCROLL`**：音符の間の道のりは、区間の中では位置の差です（`TempoRegion::At`。区間の途中の今の時刻からも測れる）。
- **判定枠の動く区間**（`#JPOSSTART`〜`#JPOSEND`。`JposRegion`）
  - `NoteTimeline` が、始まった順に、区間が動かした量を足します（`JposRegionOffset`）。区間の値は、始まったときの位置からの px。`Default` は、それまでに動いた分を打ち消す値です。
  - **重なりはエラー**（`TmgChartParser::CheckJposOverlap`。読み終えてから、同時に通りうる段どうしの時刻を比べる）。`#JPOSSCROLL` どうしの重なりは今までどおり読んで、エディターにだけ知らせます。
  - **書き直し**（`Editor/JposScrollConverter`）：1 つの `#JPOSSCROLL` を、次の `#JPOSSCROLL` までの区間 1 つにします。重なっていた動きは、足した位置をキーに並べます（直線どうしなので、ずれない）。書いた後の文をもう一度読んで、時刻の違う区間は元の行に戻し、理由を返します。読むのに時間のかかる譜面があるので、エディターでは裏で動かします（`ChartEditor::StartJposConvert`。その間に文が変わったら、使わない）。
- **テキスト欄**（`Gui/TextEditor`・`TextEditorView`）：動きは VS Code に合わせます。
  - **カーソル**：いつも 1 つ以上のカーソル（選び始めた位置と、今の位置）の一覧で持ち、1 つのときも同じ処理を通ります。矩形選択は、行ごとにカーソルを作ったものです（横の位置は、日本語・タブの幅に合わせて画面の位置で決める）。重なったカーソルは 1 つにまとめます。
  - **書き換え**：文字を入れる・消す・貼り付ける・字下げ・行の移動（Alt + ↑・↓）・文の移動（Alt + ←・→）など、どれも「範囲を文に替える」の一覧（`Edit`）にして `Apply` に渡し、変わった行をまとめて 1 つの「元に戻す」の記録にします（前と後のカーソルも覚える）。続けて打った文字は 1 回で戻り、IME で決めた文は 1 回分です。
  - **色分け**：行を渡して色の番号を決めてもらいます（`SetColorizer`。`Editor/ChartHighlight`）。書き換えた行だけを決め直し、大きな譜面は 1 フレームに 4000 行ずつ。
  - **描く**：見えている行だけを、同じ色の続きごとに描きます。横に送れる幅は、一番広い行の幅（覚えておき、書き換えたら測り直す）。行番号は、横に送っても左に残します。
  - ImGuiColorTextEdit（BalazsJako。MIT）に手を入れて使っていたものを、この部品のために書き直したものです。
- **#INCLUDE の読み方**：演奏の解析（`TmgChartParser`）は、#INCLUDE を前もって展開せず、その行に来たときに取り込むファイルを読みます（`ChartSource::Includes::Defer`・`OpenInclude`）。読んでいる場所は「ファイルと行」の並び（`TmgChartParser::frames_`。取り込みの入れ子の分だけ積む）で持ち、`#LOOP` はその並びを丸ごと覚えて `#LOOPEND` で戻すので、取り込むファイルの境目をまたいでもよい。選ばれなかった `#IF` の枝の中の #INCLUDE は読まない。小節の頭では、小節の終わりの `,` までの行（取り込むファイルの中も）を 1 度だけ読んでためておき（`ReadMeasure`・`measureLines_`）、文字を数えてから、ためた行を順に処理する（182 回目。前は、数えるときと処理するときの 2 度読んでいて、`{式}` の計算・取り込み・誤りの知らせを両方に書いていた）。パスの `{式}` は読むときに計算する（`TmgChartParser::IncludeName`）。取り込むファイルにヘッダー・`#START()`・`#END()` があればエラー（`CheckIncluded`）。音符の配列を先に確保する数には、`{式}` の無い #INCLUDE をたどった取り込むファイルの中の分も入れる（`IncludedEstimate`。読みながら広げ直さないように）
- **音符を重ねる**（`#LAYERSTART`〜`#LAYEREND`。書き方は TMG_FORMAT.md の 9 章）：範囲ごとに、`#LAYERSTART` の所の時刻と状態から読み直し、置いた音符・小節線はそのまま配列の後ろに並べます。
  - **状態の写し**：読み進めるときの状態は、`TmgChartParser` の基底の `TmgChartFlow` に置きます。範囲の始まりへ戻すとき・元の範囲の終わりから続けるときは、これの写し（`SaveFlow`・`RestoreFlow`）を入れ直します。範囲ごとに分かれるものをパーサーに直に置くと、範囲の境目で混ざるので、必ず `TmgChartFlow` に置いてください（`#VARIABLE`・`#FUNCTION` は、わざと戻しません）。
  - **元の範囲**：小節が初めに書かれた範囲。後ろの譜面は、ここの終わりから続きます。ほかの範囲は `OverlayRange` で「重ねたもの」にし、`End` なら終わりが合うように時刻をずらします。
  - **流れの番号**（`TMGNoteData::Layer`・`BarlineData::Layer`）：0 が元の流れ、1 からは重ねた範囲ごとの番号。入れ子の中の元の範囲は、外の番号のまま。.tja は、いつも 0（`TJANoteData::Layer` は定数）。
  - **境目の空白の音符**：次の音符を待っている命令は、範囲の境目で、長さ 0 の空白の音符に付けて置きます（`PlaceWaitingEvents`）。範囲の頭にも空白の音符を置いて、配列の上で前にある流れの `#GRADATION`・`#NOTESPAWN` を、そこで止めます（`PlaceFlowHead`）。演奏中のこれらは「配列でここから後ろの音符」に効くためです。
  - **演奏**：配列の順が時刻の順と違ってくるので、順序が結果に効くもの（叩く相手・`#JPOSSCROLL`・ゴーゴー・歌詞・音符の名前など）は、重ねた譜面だけ時刻の順で見ます（`NoteIndex::Layered`・`Before`）。前後の小節線を見る所は `ChartData::BarlineAt`・`NextBarline` を使います。重ねていない譜面は、今までと同じ道を通ります。
- **#INCLUDE 先の書き換え**（`Editor/ChartLines.h`）：小節線は、その小節の 1 文字目がある所（`BarlineData::Include`。`ChartData::Includes`（`IncludeSite` の一覧）の番号。同じファイルを何か所で取り込んでも、所ごとに別。0 は譜面のファイル）と、そのファイルの行（`SourceLine`）を覚えています。エディターは #INCLUDE を展開した行（`ChartLines`。行ごとに元のファイルと行を覚える。取り込みが無ければファイルの行そのまま。パスに `{式}` のあるもの・読めないものは展開しない）を作り、文と時刻の対応（`ChartSourceMap::Build`）を作るときに、ファイルと行を展開した行に直します（取り込んだ所は、取り込んだ行・ファイルをたどって対応させる。`#INCLUDE` の行そのものは、取り込んだ文の初めの行とみなす）。ノーツエディター・トランスフォームはこの並びで書き換えます。書き換えた後の並びは、元の並びとの差分（Myers の方法）で、消した行は元のファイルから、足した行はすぐ後ろの元の行のファイルに入れて、ファイルごとの文に戻します（`ChartLines::Split`）。取り込むファイルはタブに開いて書き換え（`ChartEditor::CommitIncludedEdit`）、譜面を保存するときに一緒に保存します。保存していない取り込むファイルの文も、書き方の確かめ・ノーツエディターの下書き・ゲームに映す読み込みで読みます（`ChartSource::LoadText` の `texts`）。テキストのカーソル・インスペクター・「テキストの N 行目へ」は、ファイルの行と展開した行を行き来します（`ChartLines::IndexOf`・`ChartEditor::JumpToChartLine`）
- **テキストのカーソルの位置へ時刻を動かす**（`ChartEditor::SeekToTextCursor`）：カーソルの行・列を `ChartSourceMap::SlotAt` で小節と何文字目かに直し、`SlotTime` の時刻（音符の無い文字は、前後の音符の間を等分）へ `ScrubTo` で送ります。保存していない変更があれば、前後の同じ行から、読み込んだときの行に直します
- **文と時刻の対応**（`Editor/ChartSourceMap.h`）：譜面を読むとき、小節線（`BarlineData::SourceLine`）にその小節の 1 文字目のファイルの行を覚えておき（演奏には使わない）、読み込んだときのファイルの中身から、各小節の文字の数と `,` の行を数えます。1 行に `1111,2222,` のように書いても、読まれるのは最初の `,` までです（ゲームと同じ）。`#INCLUDE` で同じファイルを何回か取り込んだときは、取り込んだ所ごとに分けて対応させます（`IncludeSite`。小節線の `BarlineData::Include`）。小節の終わりは、小節線に覚えた小節の長さ（`BarlineData::Length`。小節の最後の文字を置いた後までの時刻の差）から決めます（分からなければ次の小節の頭）
- **エクスプローラーで作る**：フォルダ・ファイル・一番上のフォルダの右クリックの「新しいフォルダ...」「新しいファイル...」で、名前を入れて作ります（ファイルの右クリックなら、そのファイルと同じフォルダに。使えない文字・もうある名前は作らない。.tmg・.tja なら、ヘッダーを全部書いた譜面のひな形（`Chart/ChartTemplate`。TITLE はファイルの名前、.tmg は `TMGVERSION:1` も）を書き、テキストで開けるファイルはタブに開く）
- **エクスプローラー**：開いているファイル（テキストで選んでいるタブ。無ければ読み込んでいる譜面。別の譜面を読み込んだ・エディターを開き直したときは、テキストのパネルが隠れていても、その譜面のタブを選ぶ）と同じフォルダを根にして、フォルダと譜面（.tja・.tmg）・音（.ogg・.wav・.mp3・.flac・.opus）・画像（.png・.jpg・.bmp・.webp）を木で出します。タブを選び直すと、そのファイルのフォルダに移ります。「上のフォルダへ」で 1 つ上のフォルダを根にでき（開いているファイルのフォルダまでは初めから開く）、「開いているファイルのフォルダへ」で戻ります（フォルダの中身は開いたときに読み、「最新の状態にする」とエディターを開き直したときに読み直す）。譜面をダブルクリックするとテキストのタブに開きます。譜面を右クリックすると、「テキストのタブに開く」と「この譜面を読み込む」（ゲームでその譜面を読み込む。ファイルを落としたときと同じ。`ChartEditor::TakeLoadRequest` を `SceneDirector` が受ける）を選べます。保存すると譜面を読み直すのは、読み込んでいる譜面のタブだけです。クリックで選び、右クリック（とキー）で、切り取り（Ctrl+X）・コピー（Ctrl+C）・貼り付け（Ctrl+V）・名前を変える（F2）・ごみ箱へ移す（Delete。確かめる。`sys::MoveToTrash`。Windows の SHFileOperation）・エクスプローラーで開く（OS のもの。`sys::RevealInFileManager`）ができます。何も無いところの右クリックは、一番上のフォルダに作る・貼り付け・エクスプローラーで開く・最新の状態にする。行をドラッグしてフォルダ（か一番上のフォルダ）に落とすと移し（Ctrl を押しながらなら写す）、OS からこのパネルに落としたファイル・フォルダは、落とした行のフォルダへ写します（`ui::SetEditorDropZone`・`TakeEditorDrops`。パネルの外に落としたものは今までどおりゲームで開く）。同じ名前があれば「名前 (2)」にし、フォルダをその中へは移しません。読み込んでいる譜面（を含むフォルダ）と未保存の変更があるファイルは、移す・名前を変える・ごみ箱へ移すことができません。移したファイルを開いているタブは、パスを付け替えます。一覧を書き換える操作は、一覧を描き終えてから行います
- **譜面分岐のパネル**は外しました（TODO：より良い案が出るまで）。分岐はテキストで書き、ノーツエディターの「分岐」「並べて出す」で見る・置きます
- **プリファレンス**（「設定 → プリファレンス...」）：エディターの設定をまとめた窓です。全般（フォント・文字の大きさ・テキストの文字の大きさ・今の時刻を追いかける・追いかける位置・時間軸の拡大・ホイールで送る量（パネルの幅の割合。Shift で 5 倍。`WheelStep`））、ノーツエディター（分割数・拍で出す・BPM で流す・拡大・音符の大きさの倍率・ホイールで送る量（ノーツエディターだけの値。`NotesWheelStep`））、スペクトログラム（パネルの上の欄と同じもの）、トランスフォーム（スナップ・判定のずれを小節の比で合わせる・何秒先まで出すか・何秒前の位置か・ゲームと同じ見た目・プレビュー・選んだ音符だけ）。パネルの欄・メニューと同じ値を変えます（`editor_layout.ini` と `config.json` に残るもの）
- **インスペクター**：テキストのカーソル（か「今の小節」：譜面制作モードのカーソルの小節）の前後 80 行の命令を、同じ小節ごとにまとめて（左の列に小節を 1 回だけ。まとまりごとに背景を変える。クリックでその小節へ移る）、1 つずつ 3 段（1 段目：命令文、2 段目：行の番号と時刻（曲の時刻の秒。クリックでテキストのその行へ、右クリックでメニュー）、3 段目：値の欄。引数を取らない命令（#START・#GOGOSTART・#BARLINEOFF・#SECTION・#N など）は値の欄を出さない）で並べます（カーソルに一番近い命令に色を付けて見えるところへ送る）。行の番号をクリックするとテキストのその行へ移ります。値を書き換えて Enter で、その行の値（TJA は命令の後ろ、TMG は括弧の中）を書き換えます（テキストの「元に戻す」で戻せる。保存は Ctrl+S）。引数がいくつもある命令（`#SCROLL` の複素数・極座標、`#JUDGEDELAY`、`#GRADATION`、`#NOTESPAWN`、`#SUDDEN`、`#JPOSSCROLL`、`#BRANCHSTART`、`#COLOR`、`#BARLINESIZE`、`#VARIABLE`、`#FUNCTION`）は、引数ごとに名前の付いた欄にし、種類・進み方・曲線などの決まったものはプルダウンで選びます（種類を変えて引数の数が変わると、欄の数も変わる。末尾の空の引数は書かない。`ArgumentsOf`）。時刻は、読み込んでいる譜面のファイルだけに出ます。未保存の変更があるときは、その文を裏で読んだもの（ノーツエディターの下書き）から出し、読み終えるまでは、行の数が同じなら前の時刻を出しておきます（小節の途中の命令の時刻は、その後ろの最初の文字の時刻。`ChartSourceMap::Measure::TimeAt`）
- **作り**：`Sdl/EditorWindow` がゲームと同じ GPU のデバイスでウィンドウを取り（スワップチェーンは別。MAILBOX、無ければ VSYNC で、画面の裏の画像を待たずに取る）、ゲームの画面を出した後に 1 回描きます（画面の更新 1 回に 1 回まで）。`sys::PumpEvents` はイベントをウィンドウの ID で振り分け、エディターのウィンドウのものは `gui::Gui` に渡します（落とした譜面はゲームへ）。エディターのウィンドウが入力を受けている間、ゲームからはキーとマウスが押されていないように見えます。エディターの閉じるボタンはエディターだけを閉じ、ゲームのウィンドウを閉じると（エディターが開いていても）終わります。文字入力（IME）はエディターのウィンドウが入力を受けているときだけ有効にします
- **画面の部品**（`src/Gui`。166 回目。それまでは Dear ImGui）：パネルの中身（`EditorUi/`）は、毎フレーム「ここにボタン」「ここに文字」と上から順に書きます（`if (ui.Button("保存")) { … }`。書いたものだけが出る）。見た目と文字の入力は、設定画面と同じ RmlUi に任せます。役割は次のとおりです。
  - **`gui::Gui`**：部品を置く所・当たり判定・押したか・フォーカス・メニュー・表・ドッキング・ツールチップを決めます。部品の名前は `"見える文###ID"`（ID は、見える文を訳しても変わらない）。
  - **RmlUi**：色・枠・角丸・アイコン・変わり方（`src/Ui/editor.rcss` の、部品の種類ごとのクラスと `:hover`・`:active`・`:checked`・`:disabled`・`:focus`）と、文字入力欄（`<input>`・`<textarea>`。カーソル・選択・IME）。入力欄の要素は、入力している間だけ 1 つ作ります。
  - **要素**（`GuiElement`）：部品 1 つが RmlUi の要素 1 つです。要素は「文書に並べない子」として足し、位置と大きさは `gui::Gui` が決めるので、RmlUi は並べ直しません。同じ ID の部品は同じ要素を使い続け、書かれなくなった要素は捨てます。文字の形は、文・フォント・色が同じ間は覚えておきます。
  - **図**（`GuiDraw`。`ui.Draw()`）：波形・音符・取っ手などの線・丸・画像です。続けて描いた図は 1 つの要素にまとめ、部品と図は書いた順に重なります。
  - **描く**：設定画面と同じ `Sdl/RmlRender`（縁をなめらかにする描画先）です。エディターのウィンドウ 1 フレームは、Release で 0.9〜1.8 ミリ秒ほど（32,833 行の譜面を再生しながらで 1.8。前の Dear ImGui より 0.2〜0.7 ミリ秒ほど長い。`TMG_EDITOR_PROFILE` で測れる）。
  - **決まり**：メニュー・小窓は、外を押すか Esc で閉じます（外を押したクリックは、下の部品には渡さない）。右クリックのメニューは、ボタンを放したときに開きます。確かめの窓（`BeginModal`）が出ている間は、ほかを操作できません。
  - **狭いパネル・大きい文字**：ツールバーの部品は、幅を数えて、入らなければ次の行へ折り返します（`Gui::SameLineIfFits`）。スライダーの横の数の欄は、両端の数が入る幅にします（`EditorDraw::SliderWithInput`）。
  - 部品の余白と大きさは `GuiTypes.h` の `Metrics`、色と角丸は `editor.rcss` で変えます（`TMG_UI_DIR=フォルダ` なら、ビルドし直さずに試せる）。
- **譜面を閉じたとき**：ゲームで譜面を閉じた（演奏画面・読み込み画面から、選曲画面などへ移った）ら、エディターも閉じます。未保存の変更があれば、閉じるかを 1 回だけ聞きます（「閉じない」を選んだら、開いたまま）
- **大きな譜面**（3 万行・76 万バイトほど）：毎フレーム全部の行を見ないようにしています。テキストの色分けは 1 フレームに 4000 行ずつ（`TextEditor`）、描くのは見えている行だけで、一番広い行の幅は覚えておきます。インスペクターは出す範囲の行だけを取り（`TextEditor::GetLineText`）、譜面分岐は書いてある分岐と小節ごとの分岐の番号を、文と時刻の対応を作り直したときだけ探します
- **まだ無いもの**：トランスフォームで、`#VARIABLE` を使った式のまま値を出す・`#VARIABLE` の `a~b` を使った GRADATION を読む・小節線を出していない空の小節を選ぶ。ノーツエディターで、ドラッグで音符を動かす・範囲を選んで写す

## 選曲画面（FreedomBarrierStyle の選曲ロジック）

`FreedomBarrierStyle_Old/Source/System/OldGame/SongSelect.*` のロジックを移植しました。
- **移動要求の積み上げ**：カッ（または矢印キー・ホイール）を押すたびに `motionDirection_` に移動量を積み、1 段ずつ演出します。1 段の時間は `100ms / 1.125^(残り段数 - 1)` なので、連打するほど速く流れます。操作を待たせることはありません。
- **13 個の箱を並べる**：選択中の箱を中心に 13 個並べ、選択中の前後に 1 段分の隙間を空けます（隙間も演出に合わせて動きます）。
- **ジャンル**：`genre.ini` があるフォルダは「ジャンルの箱」になり、ドン（Enter）で開閉します。開いたジャンルの中身はその直後に展開され、各階層ではジャンルを先に、曲を後に並べます。`GenreColor=#RRGGBB` の色は、その箱と中の曲の箱に加算されます。`EnvironmentMode=Taikojiro` のように書くと、中の `.tja` をその再現環境で読みます（下の「genre.ini の再現環境」）。読むのは `Song/GenreIni`（`=` の前後の空白は取り、知らない項目は飛ばす）です。
- **genre.ini の再現環境**：譜面を読むとき（`ChartSetup::EnvironmentFor`）、譜面のフォルダから上へ（譜面のフォルダ `SongFolders` まで。その外の譜面なら、ドライブの一番上まで）たどり、`EnvironmentMode` の書いてある一番近い `genre.ini` のものを使います。どこにも無ければ設定の `EnvironmentMode` です。選曲画面・落とした譜面・コマンドラインのどれから開いても同じです（ジャンルの箱ではなく、譜面のパスで決めるため）。`Default` と書けば、上のフォルダや設定に関わらず再現しません。使えない値は、書いていないものとして扱い、曲の一覧を作るときに知らせます。読み込みに使った環境はログ（`chart: load … environment …`）に出ます
  - 読んだ譜面の環境は `ChartData::Environment` に残ります。譜面エディターの下書き・トランスフォームのプレビューは、それを使います（開いているだけの譜面の書き方の確かめは、パスから決めます）
  - 演奏データ（`.tmgreplay`）には、設定の値ではなく、演奏したときの環境（`ChartData::Environment`）を書きます。書き出すときは `genre.ini` を見ずに、演奏データの環境で読みます（後から `genre.ini` を変えても、演奏したときと同じになる）
- **試聴**：同じ曲に 1 秒止まると、その曲の `WAVE:` をストリーミングでループ再生します。音量は `SONGVOL:` × config の `SongVolume` です。読み込み画面・タイトル（フェード開始時）・コンフィグへ移り始めた時点で止めます。
- **キー**：Enter はドン、↑←/↓→ はカッと同じです。Esc（または右クリック）で難易度選択 → 曲リスト → タイトルの順に戻ります。

マウス操作
- ホイール：曲を移動（奥へ回すと前の曲）
- 箱を左クリック：その箱へ移動。選択中の箱ならドン（箱は重なっているので、手前に描かれている箱を 1 つだけ選ぶ）
- 難易度選択中：難易度の行をクリックで選択、選択中の行をもう一度クリックで開始。「Return To SongSelect」で曲リストに戻る
- 右クリック：戻る
- マウスのボタンはキーと同じく `InputFlag` で状態を持ち、1 回押すと 1 回だけ反応します（旧実装の入力ログ方式では 1 回のクリックが複数回処理されることがあった）。

## 画面に出す言葉（ローカライズ）

- 訳はプロジェクト直下の `Languages/<言語>.json`（ビルドのたびに `x64/<構成>/Languages` へ写す）。設定 `Language`（既定 `ja`。コンフィグ画面の「表示」、`/Language en`）で選び、変えるとすぐ反映します。
- 形式：`{ "Name": "English", "Strings": { "日本語の文": "訳", … } }`。**鍵は日本語の文そのもの**で、訳が無い（か空の）文は日本語のまま出ます。
- コード（`Util/Localization`。訳の表は `GameContext::lang`）：
  - 画面に出す文は `ctx_.lang.Tr("…")`。文を組み合わせるときは穴あきの文を鍵にして `ctx_.lang.Format("{0} を {1} にしました", a, b)`（言葉によって語順が変わるため。`+` でつながない）。
  - 設定の表などのように、文を一度変数に入れてから出すものは、書くところを `TrKey("…")`（何もしない目印）で囲み、出すところで `Tr` を通す。
- BPM 推定の選び方を確かめる・学習する：`python tools/TrainTempoModel.py 特徴のファイル…`（`TMG_TEMPO_FEATURES` で曲ごとに書き出したもの）。曲を 1 つずつ外して学習し、外した曲で、譜面の BPM の ±3% の候補を選べた窓の割合を、規則の選び方と比べて出します（numpy などは使わない）。`--write src/Editor/TempoModel.h` で、全部の曲で学習した重みをヘッダーに書きます（`--no-cv` で比べるのを飛ばす。曲ごとの重みをそろえ、L2 正則化 0.05。`--stride 秒` で、曲ごとにその秒数に 1 つの窓だけを使う：既定 0.5。0.1 秒ごとの窓は隣どうしがほとんど同じなので）。`--check src/Editor/TempoModel.h` は、学習せず、書き出したモデルの点が C++ とこのヘッダーで合うかを確かめます。特徴を変えるときは、`TrainTempoModel.py` の `features_of` と `TempoEstimate.cpp` の `ModelScore` を同じにします。
- 鍵をそろえる：`python tools/UpdateLanguageKeys.py`。ソースから鍵を集め、`ja.json`（全部の鍵。ほかの言語を作るときのひな形）を作り直し、ほかの言語に足りない鍵を空で足します（`--check` で数だけ）。
- 今訳しているのは、コンフィグ画面・コマンドコンソール・タイトル・読み込み画面・設定を変えたときのメッセージなど。譜面の読み込みのエラー・録画のエラーなどの細かいメッセージはまだ日本語のまま。

## Legacy 移行（古い版を Legacy/ に、この版を直下に。2026-11-26 に移した）

- `tools/MigrateLegacy.ps1`（`pwsh tools/MigrateLegacy.ps1 -DryRun` で何をするかだけ表示）。古い版（src・vcxproj・NuGet の packages）を `Legacy/` に移し（出力は `Legacy/<構成>/`）、この版（src・third_party・manifest・cmake・dist・CMakeLists.txt・CMakePresets.json・説明書）を直下に、この README を直下の `REFACTORED.md` に移します（`refactored/` に残ったほかのファイルも直下へ。ビルドの作業場所の `refactored/out` は残す）。slnx・.gitignore・vcxproj の参照も書き換え、手で直す説明文の場所を一覧にします。git のリポジトリなら git mv で移します（コミットはしない）。
- `CMakeLists.txt` は、直下でも、移す前の `refactored/` の中でも動きます（`math_expr_jit_cpp`・`Resource.rc`・`x64` のあるフォルダを `TMG_ROOT_DIR` として探す）。
- exe の名前：`x64/<構成>/TaikoManyGimmicks.exe`（CMake のターゲットも `TaikoManyGimmicks`）、古い版は `Legacy/<構成>/TaikoManyGimmicks_Legacy.exe`。移す前の並び（`refactored/` の中）でビルドしたときだけ、同じフォルダに出る古い版とぶつからないように `TaikoManyGimmicks_Refactored.exe`。

## 文字コード（UTF-8 が既定）

- プログラム内の文字列はすべて UTF-8 です。DxLib にも `SetUseCharCodeFormat(DX_CHARCODEFORMAT_UTF8)` で UTF-8 として扱わせています。ソースは BOM 付き UTF-8 で、`/execution-charset:utf-8` によって文字列リテラルも UTF-8 で埋め込まれます。
- 同梱のスキン：`Skins/Default`（1280 × 720。108〜146 回目は `Skins/Classic` という名前だった。その間の Default（作り直しの途中のもの）と、Classic を 1920 × 1080 でなぞった `Skins/ClassicHD` は、147 回目でリポジトリから外した。控えは手元だけ）と、`Skins/ClassicFHD`（1920 × 1080、エミュレート解像度 1280 × 720。172 回目。Default の画像を測ってなぞり直したもの。要素はすべて Lua で、`Skins/Default/Elements` と位置・大きさの数だけが違う。音符の画像は Default と同じ。Default の要素の動きを直したら、こちらも同じに直す）。
- エミュレート解像度（`skinconfig.json` の `Info.emulate`。省くと 1280 × 720。`SkinMetrics::EmulateX`・`ChartScale`）：譜面に書く px（`#JPOSSCROLL` の動き・`#JUDGEDELAY` の位置・`#BARLINESIZE`・`Screen.Center`・`SCROLLFIELD.width`）と設定の描画範囲（DrawRange）は、この大きさの画面の px。画面（`rx`・`ry`）との割合（縦と横の小さいほう。1920 × 1080 なら 1.5）で、描くときに画面の px にする（`PlayField`：判定枠の移動・`JUDGEDELAY` の位置・描画範囲、`PlayingRenderer`：小節線、`NoteCuller`：見積もりの余白）。譜面の値は書いたまま持つ（`Screen.Center`・`SCROLLFIELD.width` は割合で割って、小節線の初めの値も割合で割って入れる）。譜面エディターのトランスフォームの画面も、譜面の px で描く（ゲームの画面の px は割合で割る。目盛り・スナップも譜面の px）。グリッドの px の目盛りも譜面の px。
- C++ の要素（`.wasm`）のソースは `Skins/Default/Wasm`（カスタムシェーダーの見本は `Skins/Default/Shaders`）。
- スキンの設定は `skinconfig.json` だけです（`Skin/SkinConfigReader`。旧 `skinconfig.ini` は読みません）。書き方は `SKIN_SCRIPT.md`（exe に同梱）。
  - `Info`・`Sound`・画面（`Title`・`SongSelect`・`Loading`・`Playing`・`Result`）の `elems` と、演奏の寸法（`Playing.Lane`・`Note`・`Barline`。`SkinMetrics`）だけ。画像・フォント・並べ方・動きは Lua が持つ。
  - 名前ごとの読み方（`Field`）を並べて読むので、知らない名前は自動で知らせる。JSON として読めないときは、前に読んだスキンのまま（F6 で書き間違えても真っ黒にならない）。コマンドラインから録画するときは、知らせのダイアログを出さない。
- スキンの要素（`Script/`）：本体には、スキンの絵を描く実装はありません。各シーンは `SkinElements::Draw` を呼ぶだけで、画面に何をどう描くかは `elems` に並べた Lua が決めます（`Render/` に残っているのは、音符（`NoteRenderer`）と、デバッグ表示・グリッドなどスキンと関係ないもの）。
  - 画面が Lua に渡すもの（`ScreenView`）：演奏画面は、このフレームに描く音符（`PlanNotes`。要素より先に決める）と、それを全部描く関数。選曲画面は箱の並び。読み込み画面は文と進み具合。
  - 音符は数が多いので、`gfx.notes(画像)` で本体がまとめて描く（`NoteLook`：画像のコマと小節線の色。大きさは `SkinMetrics`）。譜面エディターは、最後に `gfx.notes` に渡された見た目（`LastNoteLook`）で描く。
  - 叩いたときの演出（爆発・判定文字・足した点・飛んでいく音符）は、叩いた記録（`HitLog`）を受け取る Lua の `hit` が作る。
  - 選曲画面のクリックは、Lua が `clickable` で決めた範囲（`ClickArea`）を `SongSelectScene::HandleClick` が見る。
  - マウスを動かす `set_mouse`（132 回目。WebAssembly は `tmg_set_mouse`）：`SkinElements::SetMouse` → `input::SetMousePosition`（ゲームの画面の座標を、`MousePosition` と逆の向きに直して `SDL_WarpMouseInWindow`。対応は `ScreenMapping`）。ゲームのウィンドウに入力が来ていない（`SDL_WINDOW_INPUT_FOCUS` が無い）・しまってある・録画の書き出し中は動かさない。動かしたら `MouseInput::RefreshPosition` で、同じフレームの `game.mouse_x` から新しい位置にする。
  - キー・マウスのボタンとカーソル（169 回目。`key_down`・`mouse_pressed`・`hide_cursor` など。WebAssembly は `tmg_key`・`tmg_mouse`・`tmg_hide_cursor`）：
    - 状態は `Core/FrameInput`。描く 1 フレームの間にゲーム処理が何回も進むことがある（FastInput・録画の書き出し）ので、`SceneDirector::Proc` がティックごとに `Collect` で集めておき、`SkinElements::BeginFrame` がフレームの初めに「このフレームで押した・離した」へ移す。画面に入ったフレームと、一時停止の画面を出したフレームでは、それまでの分を捨てる（その画面を出したキーを、押したことにしない）。コマンドの入力などが使った入力は、`Collect` の前に消えているので入らない。
    - キーの名前は `KeyConfig::ParseKeyName`（設定画面・`/Shortcut` と同じ）。探した結果は `SkinElements::KeyIndex` が覚える。
    - 録画：演奏中は `RecordState::CaptureKeys` が、押しているものの変わった分を演奏データに残す。書き出しでは `FrameInput::BeginReplay` で実際の入力を切り離し、`PlayingScene::ApplyReplayKeys` がゲーム処理の時刻ごとに押す・離す。判定には使わない。
    - カーソル：`hide_cursor` はそのフレームの間だけ効く。画面を描き始めるときに消しておくので、最後に描いた画面（一時停止しているなら `Pause`）が決める。`SceneDirector::DrawFrame` が `input::SetCursorVisible` に渡す。ゲームのウィンドウが前に無い・マウスがほかのウィンドウ（譜面エディター）の上にあるなら、そこでいつも出す（カーソルの表示は、ウィンドウごとではなくアプリに 1 つなので）。
  - Lua（5.4）は FetchContent で取り、**C++ としてコンパイル**する（エラーが例外で飛ぶので、Lua から呼ばれる関数のデストラクターが動く。ヘッダーを `extern "C"` で囲まない）。スキンは人からもらうものなので、`io`・`os`・`package`・`debug` は入れず、テキストだけを読み、メモリと 1 回の呼び出しの命令の数に上限を付け、`__gc` を付けさせない（`ScriptState`）。パスはスキンのフォルダの中だけ（`SkinElements::ResolvePath`）。
  - Lua の値を作る処理（表・文字列・`luaL_ref` など）は、メモリが足りないとエラー（例外）になるので、必ず `ScriptState::Call` の中（か Lua から呼ばれた関数の中）で行う。外で起こると受け止める所が無く、ゲームごと終わる。
  - Lua から呼ぶ関数（`ScriptApi`）は sol2 3.5.0（`third_party/sol2`。CMake の `tmg_sol2`）でつなぐ（144 回目）：
    - 関数は型のある引数で書き、sol2 が読む。引数の型（`Number`・`OptNumber`・`Text`・`Name`・`Table`・`OptTable`・`Handle<画像など>`・`Drawing`（描く関数だけ。draw の外ならエラー））は、`Read` で `luaL_check…` と同じに読む（エラーの文も同じ）。sol2 は引数を左から読むので、まちがいが 2 つあれば左のものを知らせる。
    - 画像・フォントなどは、userdata（中身はポインター）に種類ごとの metatable（`kTypeName`：`tmg.image` など）を付けたもの（`OpenType`。欄は `ImageFields` など、関数は表）。
    - Lua のエラーは例外で飛ぶので、sol2 のスタックを片付けるデストラクター（`sol::table` の `for_each`・`load_result` など）が、エラーの文を消してしまうことがある。表を回すのは `ForEachField`、値はスタックの上のまま扱う型（`sol::stack_object`・`sol::stack_table`）にする。真偽は `Truthy`（Lua の決まり：nil と false のほかは真）で読む。
    - sol2 の Debug での型の確かめは切ってある（`SOL_IN_DEBUG_DETECTED=0`。Debug と Release でエラーの文を同じにするため）。
    - `ScriptState`・`SkinElements`（Lua の状態と、要素の関数を持つ側）は C API のまま。
  - **WebAssembly の要素**（`Script/WasmElement`。`.wasm`。書き方は `SKIN_SCRIPT.md` の 8 章、C++ のヘッダーと見本は `Skins/Default/Wasm`）：wasmtime 51.0.0（ビルド済みの静的ライブラリ `tmg_wasmtime`。読むときに Cranelift で機械語にする）を、C++ の API（`wasmtime.hh`。C API を包んだヘッダー。145 回目）で動かす。エンジンと本体の関数の表（リンカー）は `WasmRuntime` に 1 つ、要素ごとにストア（メモリ・時間の上限）とインスタンスを作り（グローバルは分かれる）、`tmg_load`・`tmg_start`・`tmg_update`・`tmg_hit`・`tmg_draw` を呼ぶ（`_initialize` があれば先に）。`.wasm` から呼べるのはモジュール "tmg" の本体の関数と、害の無い最小の WASI（`wasi_snapshot_preview1`。標準出力は Skin.log へ・時計は本体の時計・乱数は要素の並び。ファイルは無い）だけで、ほかのものを使うものは読まない（`Linker::get` で確かめる）。本体の関数は「R 関数(Host&, 引数…)」の形で書き、`Native<F>` が wasmtime の呼ぶ形（`Caller` と引数を受け取り、戻り値か trap を返す）にして `Linker::func_wrap` に渡す（引数・戻り値の型から wasmtime が WebAssembly の関数の形を作り、値を型のまま受け渡す。呼んだ要素はストアのデータ）。`.wasm` が書いた関数は、形を確かめた `TypedFunc`（`WasmElement::Impl::exports`）で持って呼ぶ。文字列は (.wasm のメモリの位置, バイト数)、構造体は (位置, 大きさ) で受け取り、範囲を確かめてから決めた位置で読み書きする。メモリは要素ごとに `MaxMemory`（`Store::limiter`）、1 回の呼び出しは `CallLimit` まで（エポック：`WasmRuntime` のスレッドが `kEpochTick` ごとに進め、呼ぶ前に `set_epoch_deadline` で数を決める。作る（instantiate）前にも決める。決めないと 0 で、すぐ止まる）。本体の関数で見つけた間違いの全文は `WasmElement::SetHostError` に持ち、wasmtime のエラーの文（呼び出しの履歴つき）は「wasm trap: 理由」の 1 行にする。（105 回目は WAMR のインタープリターで動かしていたが、計算が Lua の 1.5〜2 倍、数学関数は Lua より 10 倍遅かったので入れ替えた）
  - **重ね方・エフェクト・レイヤー・カスタムシェーダー**（113 回目。書き方は `SKIN_SCRIPT.md` の 4 章）：
    - レイヤー（`gfx::BeginLayer`・`EndLayer`）：開くと、GPU の画像の無い仮の描画先（大きさは下の本物の描画先と同じ）に描かせて、命令をためる。閉じるときに、その命令の頂点（と描く範囲）から描いたものの範囲を出し、エフェクトが広がる分（`LayerPadding`）を足して（下の描画先の外は、広がる分まで）、その大きさ（32px 単位に切り上げ）の画像を借り（`TakeLayerImage`）、ためた命令の描画先を付け替え、頂点と描く範囲を画像の左上からの座標にする。入れ子は内側から閉じるので、内側を重ねる命令も外側の命令として付け替わる。中で `RenderTarget::BeginDraw` しても（`gfx.notes` の中の本体の描画）、その命令は付け替えない。
    - 画像は色に透明度を掛けた形（`GpuImage::premultiplied`。シェーダーの `Premultiplied`）。エフェクトは画像から画像へ、画面全体の三角形 1 つで描く命令（`Command::Type::Filter`・`FilterPass`）を足していく（`ApplyEffects`。シェーダーは `Sdl/shaders/Effect.hlsl` を `compile_shaders.sh` で `EffectShaders.h` にしたもの）：ぼかしは横・縦の 2 回（半径の 1/3 を標準偏差。片側 32 点までにして、広ければ間をあけて補間で読む）、発光は明るい所を取り出して（`Threshold`）ぼかし、強さを掛けて加算、影は透明度だけを色にしてぼかし、ずらして下に置く、縁取りは横の回で同じ行の一番近い形までの距離を 2 バイトにして書き、縦の回でそこから形のふちまでの距離を出して太さの中を塗る（透明度 a の画素は真ん中から a − 0.5 はみ出す形とみなす。ふちがなめらかになる）。色調補正・単色化は色の行列（`gfx::ComposeColorMatrix` で、続くものをまとめる）。
    - **キャンバス**（164 回目。書き方は `SKIN_SCRIPT.md` の 4 章「キャンバス」）：`gfx::Canvas` は、描ける画像（`Texture` の派生）で、1 色 16 ビット（`GpuImage::wide`。起動のときに `ChooseWideFormat` で RGBA16（使えなければ RGBA16F）に決め、「canvas: RGBA16」のようにログに出す。8 ビットだと、毎フレーム薄めたときに丸めで消えきらない跡が残る）。
      - `BeginDraw(keep)` で描画先をキャンバスに替え（0 なら消す・1 なら残す・間なら、全体に掛ける四角形（`AppendScale`）で薄める）、`EndDraw` で戻す。開いているものは `State::canvases`（`CanvasRecord`）に積み、レイヤーと入れ子にできる（描画先の深さ `targetDepth` で、閉じ忘れたものを内側から閉じる）。
      - 描画先を読みながら描くことはできないので、描き始めに何もしない命令（`Command::Type::Skip`）を 1 つ置いておき、途中でそのキャンバス自身が読まれたら、その命令を「前の絵を写す」命令に替えて、写したほうを読む（`SourceImage`）。
      - 描画先の形が違うパイプラインは、使うときに作る（`SpritePipeline`。鍵の `kKeyTargetWide`・`kKeyTarget3D`）。
      - 重ね方の `Mask`・`Erase` は、下の色と透明度に、描くものの透明度（`Erase` は 1 から引いたもの）を掛けるブレンド。`Mask` は描いていない所も消すので、いつもレイヤーにためて（`DrawScope`）、閉じるときに、描いたものの範囲の外を消す四角形も足す（`AppendMaskOutside`。描く範囲（clip）の中だけ）。
      - スキン：`load` の `{ canvas = … }` は `ScriptResources::Canvas`（名前ごとに 1 枚。`ScriptImage::canvas`）。`ScriptCanvas` は、使う画面（`screens`）・前に描いた時刻（`drawn`）・まだ掛けていない薄める割合（`keep`）を持つ。薄めるのは 256 分の 1 以上たまってから（FPS が高いときに、丸めの誤差と描く量を増やさないため）。時間は画面の時刻で測り、進んでいなければ実時間（`SecondsSinceDrawn`）。消すのは `SkinElements::BeginFrame`（画面に入ったとき。ほかの画面でも使うものは残す。書き出しでは全部）。
      - Lua（`gfx.canvas`・`begin_canvas`・`end_canvas`・`copy_screen`）と WebAssembly（`tmg_load_canvas`・`tmg_canvas_begin`・`tmg_canvas_end`・`tmg_copy_screen`。`tmg_skin.h` の `tmg::Canvas`・`tmg::DrawTo`）は、どちらも `SkinDraw::LoadCanvas`・`BeginCanvas`・`CopyScreen` を呼ぶ。開いたものは、レイヤーと同じ並び（`SkinLayer::Kind`）に積む。
    - 画像の使い回し：レイヤー・エフェクトの画像は大きさごとに持ち（`State::layerPool`）、借りるときは「その画像を初めて使う命令の番号」より前に返されたものだけを使う（返したときの命令の数 `freeFrom`。レイヤーの画像は、開いたときの命令から使うので、開く前に返されたものだけ）。命令を送ると、どれも番号 0 から使える。300 フレーム使わなかったものは放す。
    - カスタムシェーダー（`gfx::EffectShader`。`ScriptResources::Shader` が持つ）：GPU のドライバに合わせて `.spv`・`.dxil` を読み（先頭の形だけ確かめる）、エフェクトの頂点シェーダーと組んでパイプラインを作る。uniform は組み込みのエフェクトと同じ形（`EffectUniforms`：大きさ・1px・画面での位置・時刻・値 64 個（126 回目から。`gfx::kEffectParams`。WebAssembly の要素からは 16 個））。ほかの画像（`gfx::Effect::images`。3 枚まで。164 回目）は、テクスチャーの 1〜3 番に渡す（無い所は白い画像を結び、uniform の `imageInfo` で「無い」と知らせる。uv の範囲・大きさ・透明度を掛けた形かは `imageRect`・`imageInfo`）。渡すときは、`uv` が描いたものの範囲と合うように、レイヤーの画像を切り上げずに範囲ちょうどの大きさにする。WebAssembly の `tmg_effect` は、構造体の大きさ（120 か 136 バイト）で、`images` があるかを見分ける（前に作った `.wasm` もそのまま動く）。
    - スキン（`Script/SkinDraw`）：描き方の `blend`・`effects` は `DrawScope` が受け持つ（エフェクトがあれば、その 1 つをレイヤーに普通に描いて、閉じるときに重ね方・濃さで重ねる）。Lua・WebAssembly の値は `SkinEffect`（省いた値は無し）にして、`ToEffect` で既定の値・範囲を決める。要素が開いたレイヤーは `SkinElements::Layers` に持ち、要素の `draw` の後に残っていれば閉じる（`Present` も、閉じていないレイヤーを閉じる）。
  - **3D（メッシュ・3D の場面・モデル・頂点シェーダー）**（127 回目。書き方は `SKIN_SCRIPT.md` の 4 章）：
    - メッシュ（`gfx::DrawMesh`・`gfx::Mesh`）：頂点（`gfx::MeshVertex`：位置・uv・色・法線。48 バイト）はスプライトと別のバッファ（`meshVertexBuffer`）に、三角形の番号は 32 ビットの番号のバッファ（`indexBuffer`）にためて、`SDL_DrawGPUIndexedPrimitives` で描く（命令は `Command::Type::Mesh`・`MeshRecord`）。頂点シェーダーは組み込みの `Sdl/shaders/Mesh.hlsl`（`MeshShaders.h`）か、スキンのもの（`gfx::VertexShader`）で、ピクセルシェーダーはスプライトと同じ。uniform（`MeshUniforms`：行列 5 つ・明るさと濃さ・加える色・光・描く先の大きさと時刻・付け替えの補正・値 64 個）は頂点シェーダーの slot 0 に送り、描いた後にスプライトの uniform・頂点を結び直す。パイプラインは、重ね方・面を切る向き・奥行きの比べ方と残し方・描く先が 3D の場面か の組み合わせごとに、初めて使うときに作る（`MeshPipeline`・`SpritePipeline`。作れなかったことも覚える）。画像の読み方（sampler）は、補間 2 つ × 端（伸ばす・繰り返す）の 4 つ。
    - 3D の場面（`gfx::Begin3D`・`gfx::Camera`・`gfx::Light`）：レイヤーの一種（`LayerRecord::scene`）。閉じるときに借りる画像（`NewSceneImage`）は、MSAA（使えれば 4 倍）の色の画像と奥行きの画像（D32・D24・D16 の使えるもの。起動のときに `ChooseSceneFormats` で決めて「3D: depth D32, samples 4」のようにログに出す）を持ち、レンダーパスで本物の画像へ resolve する。カメラの空間は画面と同じ向き（x 右・y 下・z 奥。px）で、既定のカメラは z = 0 の面が等倍に見える位置（`MakeScene`）。光は頂点シェーダーでの拡散光（Lambert）と環境光だけ。場面の中で開いたレイヤーも同じカメラの場面になる。スプライト（画像・文字・図形）は、場面の中でも奥行きを使わない。
    - 範囲と付け替え：メッシュの範囲は、頂点をカメラで写した範囲（頂点シェーダーがスキンのものなら、描く先の全体）。レイヤーの画像を範囲に合わせて付け替えたときは、クリップ空間の補正（`ClipAdjust`）を uniform で渡し、頂点シェーダーが掛ける（スプライトは頂点を直す）。
    - 場面の外のメッシュ・モデル（`gfx::DrawInScene`）：遠近感の無い場面を 1 つ開いて普通の重ね方で描き、今の重ね方・濃さで重ねる（縁を滑らかにし、そのものの中で奥行きを比べる）。
    - モデル（`Sdl/Model`。中身の形は `Sdl/ModelData.h`。読むのは `ModelGltf.cpp`・`ModelFbx.cpp`）：cgltf 1.15（`third_party/cgltf.h`。実装は `src/ThirdParty/ThirdParty.cpp`）で glTF 2.0 を読み、座標を画面の向きに直す（x の軸で 180 度回す：(x, −y, −z)）。アニメーション（線形（回転は球面線形）・段階・3 次スプライン）・ポーズの上書き・ノードの行列を親から順に出し、スキン（頂点ごとにボーン 4 つまで）は CPU で頂点を動かして、材質ごとに `gfx::DrawMesh` で描く（不透明・切り抜き（`MASK`。画像の透明度をしきい値で 0 か 1 に）を先に、半透明（`BLEND`。奥行きを残さない）を後に。`doubleSided` でなければ裏を切る）。画像は埋め込み（buffer view・data URI）か、モデルの隣のファイル。
    - FBX（128 回目）：ufbx 0.24.0（`third_party/ufbx/`）で読み、glTF と同じ形（`Model::Data`）に直す。向き・長さ（y 上・z 手前・1 が 1m）、ピボット・回転の前後の回転・メッシュだけに掛ける変換・親の大きさを受け継がないノードは、ufbx が普通の親子（位置・回転・大きさ）に直す（`space_conversion = MODIFY_GEOMETRY` など）。多角形は三角形に分け、材質ごとに 1 つにまとめて、同じ中身の角を 1 つの頂点にする（`ufbx_generate_indices`）。uv は上下を逆に。スキンはメッシュの初めの 1 つで、ボーンの行列は `geometry_to_bone`。アニメーションはスタックごとに `ufbx_bake_anim`（30 fps・初めを 0 秒に）で線形の値にする。材質は両面、透明の扱いは不透明度と画像の濃さで決める（FBX に決まりが無いので）。ゲームがファイルを読んで `ufbx_load_memory` に渡す（`tmg_ufbx` は `UFBX_NO_STDIO` などで、ファイルを開く・使わない機能を外す）。
    - 頂点シェーダー（`gfx::VertexShader`。`ScriptResources::VertexShader` が持つ）：スキンの `tmg_mesh.hlsli`（Default）が uniform の並びを `Mesh.hlsl` と同じに書き、スキンの `vertex` の結果に補正を掛ける `main` を持つ。`ShaderCompiler::Prepare` に `Stage::Vertex` を渡すと `vs_6_0` で変換する（変換したものの名前の元にも入れる）。読むときにパイプラインを 1 つ作って確かめる。
    - スキン：Lua（`gfx.mesh`・`gfx.begin_3d`・`gfx.end_3d`・`gfx.scene_3d`・`load` の `vertex_shader`・`model`・`モデル:draw`）と WebAssembly（`tmg_mesh`・`tmg_begin_3d`・`tmg_end_3d`・`tmg_model_draw` など。`tmg_skin.h` の `tmg::Mesh`・`tmg::Scene3D`・`tmg::Model`）は値を読んで `SkinDraw::Mesh`・`Begin3D`・`DrawModel` を呼ぶ（頂点を作るのは `SkinMesh::SetVertices` で共通）。WebAssembly の要素が読んだもの（画像・フォント・シェーダー・頂点シェーダー・モデル・音）の番号は `WasmElement::Handles`。
  - **音**（131 回目。書き方は `SKIN_SCRIPT.md` の 4 章「音」）：`load` の `{ sound = …, voices = … }` は `ScriptResources::Sound`（パスと `voices` ごとに 1 つ。`ScriptSound`：`tmg::Sound`・長さ・読めたか。音の出力を開けないときも、読めるかと長さは変換して調べる）。鳴らす・止める・鳴っているかは `Script/SkinSound`（Lua・WebAssembly で共通）。
    - 演奏中：`Sound::PlayVoice`（声ごとの音量と速さ。`Sdl/Audio` の声に `gain`・`speed` を足した）。`Sound` の音量を設定の効果音の音量（`SetVolume255`。設定を変えたら `ScriptResources::SetSoundVolume`）にして、声ごとに `volume` を掛ける。くり返すものは止めるまで鳴る。
    - 録画の書き出し：鳴らさずに `SeLog::PlaySkinSound`・`StopSkinSound` に記録し（鳴っているかも `SeLog` が終わりの時刻から決める。`voices` を超えたら古いものを止める）、`RecordSession` が `AudioMix` で混ぜる（声の `loop` と `SetVoiceEnd` で、くり返しと止めたところを再現する）。
  - **描く処理・値は Lua と WebAssembly で共通**：描く処理の本体（画像・数字・文字・図形・音符・クリックできる範囲・`ease`・読むもの）は `Script/SkinDraw`。Lua（`ScriptApi`）と WebAssembly（`WasmElement`）は引数を読んで、これを呼ぶだけ。本体の値（`ScriptValues`）は値を `ScriptOut`（Lua のスタック・WebAssembly に渡す値）に書く形で、表は `ScriptTable`
  - 読める値を増やすときは `ScriptValues.cpp` の表に 1 行足して、`SKIN_SCRIPT.md` にも書く。読み込み画面では譜面の値を読ませない（読み込みのスレッドが書いている途中のため）。
  - 隠す要素（設定 `HiddenSkinElements`。`スキンのフォルダ|画面|要素` を `;` で区切る。`GameConfig::SkinElementHidden` など。要素の拡張子 `.lua`・`.wasm` は見ずに比べる（`WithoutElementExtension`。スキンが要素を Lua と WebAssembly で入れ替えても隠したままに））：`SkinElements::RefreshHidden` が、設定の文が変わったときに要素ごとの `hidden` を付け直し、`draw` だけを呼ばない（`start`・`hit`・`update` は呼ぶので、出し直すと続きから動く）。設定画面では、今のスキンの要素の一覧から切り替える（`SettingList::SkinElements`。選んでもプルダウンは閉じない。入力欄をクリックしても直接入力せずに一覧を出す）。
  - スキンの選び方（設定 `SkinFolderName`。`Skin::List`：Skins の中の、skinconfig.json のあるフォルダ）：要素の `load` は読み込むときに 1 回だけ動くので、変えたらスキンを読み直す（`SettingEffect::Skin` → `GameContext::skinReloadRequested` → `SceneDirector` が次のゲーム処理で `ReloadSkin`。譜面の読み込み中と、設定画面で ←→ を押し続けている間は待つ）。
  - スキンの設定（skinconfig.json の `Settings`。`Skin/SkinSetting`）：スキンが書いた項目を、`SettingInfo` の形（`field` が `SkinSettingField`：スキンのフォルダと既定値）にして、設定画面の「スキン」のページ（`SettingCategory::Skin`。表の `SkinFolderName`・`HiddenSkinElements` の後ろ）に並べる。値の確かめ・書き方は表の項目と同じ `GameConfig::TryAssign`・`ValueOf`（`SettingInfo::Normalize`）で、値は `GameConfig::SkinSettings`（スキン → 名前 → 値の文字列。config.json の `"SkinSettings"`。使っていないスキンの値も残す。今のスキンで使えない値は既定値として読む）。型は `default`・`choices` で決める（選ぶ・オン・オフ・数。数はすべて整数なら整数）。名前・説明・単位・選択肢の名前は言語ごとに書ける（`SkinText`。設定画面は今の言語の文を入れた `SettingInfo` を、スキンを読み直したか言語を変えたら作り直す：`ConfigScene::RefreshSkinItems`）。Lua は `settings.<名前>`（`ScriptApi::Open` の `settings` の `__index`。オン・オフは真偽値、数は数、選ぶ設定は値の文字列。無い名前・書き込みはエラー）。「/」コマンドは `/SkinSetting 名前 値`。Default は色（`color`：`1p`・`2p`）を持ち、`layout.color("…png")` で `1pColor`・`2pColor` の画像を選ぶ。前の設定 `SkinColor` は読み飛ばす（`GameConfig::RemovedSettings`）。
  - 音符の名前（`Play/SeNotes`）：読み込み画面の終わり（と譜面を入れ替えたとき）に、ノーツの番号ごとに決める（`PlaySession::seNotes`。`notes()` の 5 つ目の値）。分岐ごとの並び（共通の音符と、その分岐の音符。共通の音符は普通譜面の並びで決める）を時刻の順にして、面・縁は前後の間隔（16 分音符を 1 とする拍。手前の音符の BPM で測る）で決める（TJAPlayer3・OpenTaiko の `tSenotes_Core_V2` の動きにそろえた）：後ろが 8 分音符まで詰まっていれば「ド」「カ」、まとまりの最後は「ドン」「カッ」。「コ」は前後が空いた 16 分以内の 3 連「ドコドン」・5 連「ドコドコドン」と、8 分の 3 連「ドコドン」（BPM 120 以上）だけ。ダミーには付けない。同じ時刻（差が 1 マイクロ秒まで）の音符は 1 つの打ち込みとして数え、種類は先に書いたもので見る（`Sequence::Moment`。前は間隔 0 の連打として数えていたので、重ねた音符がいつも「ド」「カ」になっていた）。
  - 連打・風船の数（`PlaySession::roll`。`RollTally`）：手で叩いた（`NoteJudge`）・オートで叩いた（`AutoPlayer`）連打・風船のノーツの番号と、叩いた数・残りの打数（`TallyRoll`）。`game.roll_count`・`roll_kind`・`rolling`・`balloon_remaining`。
- .tmg の数式の変数・関数（`#VARIABLE`・`#FUNCTION`。`Util/Formula` の `FormulaScope`）。定義は譜面を読む順（行の順）に効き、値は読み込みのときに計算します（演奏中に計算し直すことはしません）。
  - `#VARIABLE(Define, 名前 in 型, 初期値)`：型は `int`・`double`・`bool`（省くと `double`。`名前 -> 型` も読む）、初期値は省くと 0。`#VARIABLE(Write, 名前, 式)`：型に合わせて入れる（`int` は 0 の方へ切り捨て、範囲外はエラー。`bool` は 0 以外なら 1）。`#VARIABLE(Undef, 名前)`。1 つ目は `1`・`2`・`0` とも書けます。
  - `#FUNCTION(Define, 名前(引数 in 型, 引数) -> 型, 式)`：引数の型を省くと double。結果は型に合わせる。引数の数か型が違えば同じ名前で何個でも定義できる（呼ぶときは引数の値がそのまま入る型のものを選ぶ）。`引数 in 型 = 式` で既定の値（作るときに計算する。後ろの引数だけ）を付けると、呼ぶときに省ける（省かずに呼べるものがあれば、そちらを選ぶ）。`#FUNCTION(Undef, 名前)` はすべてのオーバーロードを消す。
  - `#GRADATION(Set, …)` と `Start` の間の `#VARIABLE(Write, v, a~b)`：v が値の並びを持ち、`#SCROLL(v)` は `#SCROLL(a~b)` と同じ、`#ANGLE(Math.sin(v) * 90)` のような式は演奏中に毎フレーム、その時点の v で計算し直す。値の並びは `#GRADATION(End)` まで残り、Start〜End の間の命令が v を使っていれば、その命令の値を足した同じ GRADATION（時刻は同じ。`TmgChartParser::GradateInSection`）を、そこから後ろの音符に始め直す。
  - 命令の括弧の中は改行してよい（行の終わりが `( , ~` や演算子、または次の行の始めが演算子・`~`・`)` のとき、つなげて読む）。
  - 関数の中では、定義した時点で定義済みの変数・関数を使える（変数は呼んだときの値を読む）。同じ名前の変数・関数（組み込みの `PI`・`Math.sin` などを含む）がもうあるとき、定義していない名前を使ったときは読み込みのエラーです。
  - `NowValue.Scroll` などの定数は、命令の行を読むときに数に置き換えるので、関数の中に書くと定義した時点の値になります。ヘッダー `TMGVERSION:1` 以上の譜面では、`NowValue.…` だけは置き換えず、式の中の名前（`FormulaScope::DefineLiveValue`。式を計算する前に今の値を入れる）として読むので、関数を呼んだときの値になります（式の外の `#LYRIC(NowValue.BPM)` などには数が入らない）。分岐（`#N`・`#E`・`#M`）の中で定義したものも、行の順で後ろなら別の分岐から見えます。
- .tmg の数式は、TMG ver0.6.6α（元の C++ 版の `StringFormula`。`Util/LegacyFormula` に写した）の読み方とも比べます。0.6.6α と値が違えば今の値を使い、今の書き方では読めず 0.6.6α では読めれば 0.6.6α の値を使って、読み込みの後にまとめて知らせます（20 件まで。録画の書き出し中は出さない）。0.6.6α は演算子を % → / → * → + → − の順に計算し（`1-2+3` は -4）、括弧の前の符号を捨て（`-(1+2)` は 3）、`1e-5` の `-` を引き算にしていました。
- 譜面の開始時刻：最初のノーツが「見た目で 1 小節分」（普通のスクロールで 240 / (BPM × |SCROLL|) 秒。|SCROLL| は 0.25 で止めるので 4 小節分まで）流れる前に譜面が始まるように、足りなければ曲の前の空白を足して読み直します（`ChartLoader`）。前奏が長い曲を飛ばすことはしません。BMSCROLL・HBSCROLL・極座標のスクロール・`#JUDGEDELAY` の最初のノーツは今までどおり（足さない）。
- ファイル（譜面・旧 config.ini・旧 keyconfig.ini・genre.ini・#INCLUDE 先）は読み込み時に文字コードを決めて UTF-8 にそろえます（`Encoding::Detect` → `Decode`）。決め方は上から順に:
  1. **BOM** があればそれ（UTF-8 / UTF-16 LE / UTF-16 BE）
  2. **TITLE ヘッダー**（`#START` より前の、行頭の `TITLE:` の値。`//` 以降のコメントは除く）に ASCII 以外の文字があれば、その値が UTF-8 として正しいかで UTF-8 / Shift-JIS。英数字だけのタイトルでは決められないので次へ
  3. **#INCLUDE 先**は、読み込み元のファイルが TITLE で決めた文字コードを引き継ぐ（取り込むファイルにはふつう TITLE が無いため。取り込むファイルに BOM か自分の TITLE があればそちらが優先）
  4. ファイル全体が UTF-8 として正しいかで UTF-8 / Shift-JIS（今までの決め方。TITLE の無い設定ファイルなどもこれ）
  - UTF-8 と決まったのに UTF-8 として正しくないところ（コメントに紛れた壊れたバイトなど）は、そこだけ置換文字（U+FFFD）にする。今までは 1 バイトでも正しくないとファイル全体を Shift-JIS とみなしていたので、日本語のタイトルの UTF-8 の譜面でも全体が文字化けしていた
  - `TITLE:` `:` `//` 改行は Shift-JIS の 2 バイト文字の 2 バイト目には現れないので、変換前のバイト列のまま探せる
  - 確認: `x64/Debug/Songs` の全 20 譜面の解析結果は、今までの決め方と完全に一致した。合成した譜面で、UTF-8 の譜面に壊れたバイトが混ざっていてもタイトル・サブタイトルが正しく読めること、#INCLUDE 先が読み込み元の文字コードを引き継ぐこと、TITLE の後ろのコメントは判定に使わないこと、Shift-JIS・英数字だけのタイトル・BOM 付きは今までどおりに読めることを確かめた。TITLE が UTF-8 でほかの行が Shift-JIS という混在したファイルでは、TITLE が優先されるのでほかの日本語は置換文字になる
- 変換はメモリ上だけで行い、元のファイルは書き換えません。ただし TJA→TMG 変換で書き出す `.tmg` は UTF-8 になります。
- パスも UTF-8 で扱います。`std::filesystem` には `Encoding::ToPath` / `FromPath` を通して渡し、メッセージボックスは `Dialog::Show`（MessageBoxW）で出します。
- **マニフェスト**：`manifest/ActiveCodePageUTF8.manifest.in`（`<activeCodePage>UTF-8</activeCodePage>`）に版（`Application::Version` から作る）を入れてビルドのフォルダに写し、exe に埋め込みます（CMakeLists.txt。MSVC ではマニフェストのファイルをソースに入れる）。Windows 10 1903 以降では、プロセスの ANSI コードページが UTF-8 になり、C ランタイムや `*A` 系 API も UTF-8 で動きます（互換レイヤー・SDL2 は UTF-8 のまま扱う）。C ランタイムも `setlocale(LC_ALL, ".UTF-8")` で UTF-8 にしています。

## 元コードとの対応表

| 元 | 新 |
|---|---|
| `main.cpp` `WinMain` の初期化・終了 | `App/Application.cpp` |
| `main.cpp` `WinMain` のメインループ | `SceneDirector::Run` / `DrawFrame` |
| `sub.cpp` `ProcessThread` | `SceneDirector::Proc`（同じスレッドで交互に実行） |
| `ProgressFlag` | `GameContext::scene`（`SceneState`） |
| `FL`（`FileLoad`） | `GameConfig` + `KeyConfig` + `Skin` + `SongLibrary` |
| `CD`（`ChartData`） | `GameContext::session.chart` |
| `AnimationTime[]` | `session.anim`（`AnimationTimers`）。選曲画面用の分は `SongSelectScene::motionDirection_` |
| `HitNoteDatas[]` / `AddHitNoteData` | `session.hits`（`HitLog`。叩いた記録。演出はスキンの Lua が作る） |
| `FeedPal` / `FeedInBack` | `FadeController` + `SceneState::FadeTo` |
| `KeyBuf` / `KeyInt` / `KeyProcess` / `KeyLongProcess` | `KeyboardInput::Triggered` / `IsDown`（`InputFlag` で毎ティック更新） |
| `for (i<10) { KeyProcess(LD[i]) ... }` | `KeyConfig::FirstTriggered`（走査順も同じ） |
| `SongSelector` / `CourseSelector` / `CourseSelect` | `GameContext::selection`（`SongSelection`） |
| `DragFilePath` | `GameContext::dragFilePath` |
| `DrawRange*` / `NoteDrawRate` / `Note_ox,oy` / `GetTJANotePos` / `GetTMGNotePos` | `PlayField` |
| `TitleProcess` / `TitleDraw` | `TitleScene` |
| `SongSelectProcess` / `SongSelectDraw` | `SongSelectScene` |
| `ChartLoadProcess` | `ChartLoader`（流れ）+ `ChartSource` + `ChartInfoReader` + `TjaChartParser` + `TjaToTmgConverter` + `TmgChartParser` |
| `LoadTJAChartData` / `LoadTMGChartData`（ヘッダ） | `SongLibrary::ReadSong`（`ChartInfoReader` を使う） |
| `LoadDivGraph` / `LoadSoundMem` / `CreateFontToHandle` / `MakeScreen` / `MakeKeyInput` と `Delete*` / `Init*` | `Texture` / `Sound` / `Font` / `RenderTarget` / `KeyInput`（`Dx/DxHandle.h`）、`TextureSheet`（分割画像。コマの周りに余白を付けて並べ直した 1 枚の一部。`Dx/TextureSheet.h`） |
| `ChartLoadDraw`, `LoadScreen`, `LoadMotion` | `ChartLoadScene` |
| `PlayingProcess` | `PlayingScene`（+ `NoteProgress` / `BranchDirector` / `AutoPlayer` / `NoteJudge`） |
| `PlayingDraw` | `PlayingRenderer`（+ `NoteRenderer` / `NoteInspector`。背景・枠・演出などはスキンの Lua） |
| `ResultProcess` / `ResultDraw` | `ResultScene`（`TitleScene.h` 内） |
| `ConfigProcess` / `ConfigDraw` | `ConfigScene`（項目名・説明・設定処理を 1 つの表に統合） |
| `ChartNoteHitProc`（TJA/TMG 2 つ） | `NoteJudge::TryHit<Note>` |
| `ChartSubProc`（2 つ） | `NoteProgress::AdvanceNote<Note>` |
| `ChartDrawProc`（2 つ） | `NoteTimeline::UpdateTja` / `UpdateTmg` |
| `HitNoteProcDisp_*` | スキンの要素（`Skins/Default/Elements/hit_back` / `hit_front`。C++ の `.wasm`（ソースは `Skins/Default/Wasm`）と、同じ動きの Lua） |
| `OriginalDrawGraph` / `DrawScore` / `DrawCombo` / `DrawResultValue` / `DrawStringandBG` | スキンの Lua（`ScriptApi`）・`LabelText` |
| `StringFormula` | `Formula::Evaluate` |
| `strtrim` / `split` / `getnumstring` / `stob` など | `Text::*` |
| `LoadFileTEXT` / `WriteFileTEXT` | `TextFileReader`（読む。旧 `TextFile` は 98 回目で消した。書くのは使う所でその場に）（難読化形式の `LoadBinaryFileTEXT` / `WriteBinaryFileTEXT` は使われていないので削除） |
| `GetEasingRate` | `Easing::Rate` |

### TJA と TMG の違い

.tmg の書き方（ヘッダー・命令・数式など）は [TMG_FORMAT.md](TMG_FORMAT.md) にまとめています。

採点・演出・オートプレイは同じです（「可」の加点は「良」の半分 `(AddScore * 10) / 2`、連打・風船でスコア表示が跳ねる、オートプレイは左右交互で大音符は両手）。
違うのは譜面の書き方から来るものだけです。

| 項目 | TJA | TMG |
|---|---|---|
| ダミーノーツ（`#DUMMYSTART`） | なし | 判定・不可・オートの対象外 |
| 打音の音量を途中で変える（`#CHANGESEVOL`） | なし（ヘッダーの `SEVOL:` だけ） | 次の音符の時刻から（`ChartData::SeVolumeAt`） |
| 演奏を途中で終える（`#FORCEEND`） | なし | 曲を止めて結果の画面へ（`ChartData::ForceEndTime`） |
| 書かれている段 | `IsBranch` | `IsBranch` |

## 元の挙動から意図的に変えた点

挙動はできるだけ元のままにしましたが、次の点だけ変えています。

**削除したもの（使われていない、または Windows ビルドでは無効なコード）**
- `#ifdef __ANDROID__` の分岐（vcxproj は Windows 専用のため）
- F2 の `ScreenFlipFlag`（どこからも読まれていなかった）
- F3 のグリッド設定（`GridConfig` / `NowGridConfigFlag`。処理が空だった）
- 未使用の変数 `DeployMotion`、`binaryflag`、`PlaySongPath`、`LoadMotion.end()` の空呼び出し

**修正したバグ**
- ドラッグ&ドロップした `.tja` を `.tmg` に変換すると、ドロップしたファイルではなく選曲中の曲のファイルをリネームし、曲リストを上書きしていた → ドロップしたファイルを変換するようにした
- 曲が 0 曲のときに譜面読み込みへ進むと範囲外アクセスになっていた → 選曲画面に戻すようにした
- デバッグ用のノーツ情報表示で、前の譜面の選択番号が残っていると範囲外アクセスになっていた → 番号を範囲内に収めるようにした
- コンフィグで数値以外を入力したとき `DeleteKeyInput` が呼ばれず、入力ハンドルが残っていた → 必ず解放するようにした
- キー設定の値が 0～255 の範囲外だと配列の範囲外アクセスになっていた → 範囲外のキーは無視するようにした

**内部の作りだけ変えたもの（見た目の挙動は同じ）**
- フェードは、別スレッドで `FeedPal` を書き続けるのをやめ、「開始時刻・方向・長さ」から描画側がその場で濃さを計算する方式にした
- 判定幅の補正（Good ≤ Ok ≤ Bad）と効果音の再生速度の設定は、メインループ開始前に行うようにした
- 演奏画面で使うタイトルの幅は、譜面読み込み直後に計算するようにした（旧実装では読み込み画面の描画中に計算していたため、読み込みが速いと計算されないことがあった）

**第 2 段階で直した元の挙動**
- `SONGVOL:` が無い（または `ChartHeaderSound` が false）ときは 100 として扱う。TJA/TMG 共通で、config の `SongVolume` を掛ける。旧実装では TJA は音量 0、TMG は `SongVolume` を無視していた
- ドラッグ&ドロップした譜面は、TJA/TMG ともドロップ時に決めた Oni を基準にコースを切り出し、演奏中のコース表示も Oni のままにする。旧実装では TMG だけ Easy 基準だった（184 回目から、難易度が 2 つ以上あれば選べる。下の「落とした譜面の難易度を選ぶ」）
- TMG の定数置換は単語単位で行う（`NowValue.Scroll` が `NowValue.Scrolli` を壊さない）
- `BranchScore` は「良」「可」で `Score` と同じだけ加算し、`#SECTION` でリセットする。これでスコア条件の分岐（`#BRANCHSTART s`）が働く
- オートプレイは常に「良」として、手で「良」を出したときと同じく `Good` / `Score` とその分岐用の値（`BranchGood` / `BranchScore`）をすべて加算する。旧実装の `GetRand(100) < 100` による「可」扱いは削除した
- コンフィグの値入力は Esc で取り消せるようにした（旧実装では Esc でも入力内容が設定されていた）

**第 4 段階で変えた点**
- **DxLib ハンドルのラッパー**（`Dx/DxHandle.h`）：画像・音・フォント・描画先・文字入力欄を、ハンドルを 1 つ所有するクラス（コピー不可・ムーブ可、破棄時に自動解放）にした。BaseTaikoProject の `DxHandle` と同じ考え方。`Skin` の `ImageData::frames` / `FontData::font` / `SoundData::sound`、曲（`ChartData::Song`）、試聴、読み込み画面の回転ノーツ、/ コマンドとコンフィグの入力欄がこれを使う。終了時は `InitGraph` などで一括解放せず、持ち主を `DxLib_End` の前に破棄する
- **譜面パーサー**（BaseTaikoProject の `TJAReader` の作り）:
  1. `ChartSource::Load` がファイルを行に分ける（.tmg は `#INCLUDE` をここで展開し、各行の元のファイル・行番号を覚える）
  2. `ChartInfoReader::Read` が `#START`～`#END` の外を読み、ヘッダ（`ChartInfo`）とコースごとの情報・範囲（`CourseInfo`）を求める。ヘッダ・コースの項目は「名前 → 処理」の表で引く
  3. `TjaChartParser` / `TmgChartParser::Parse` が、選んだコースの範囲だけを読む。命令も「命令名 → メンバ関数」の表（`CommandTable`）で引く
  4. 書き方の誤りは例外ではなく `ChartResult`（`ChartDiagnosis`: ファイル・行・文字位置・内容）で返し、`ChartLoader` がそのままダイアログに出す（`#INCLUDE` 先の誤りも、そのファイルの行番号で出る）
  - 選曲画面の一覧（`SongLibrary`）も同じ `ChartInfoReader` でヘッダを読むようになったので、選曲画面と演奏でコースの解釈が食い違わない。一覧では、音符の行を行に分けず、文字コードも直さない（`Chart/ChartHeaderText`。ヘッダーの行だけを `ChartInfoReader::ReadFile` に渡す）
  - ノーツの時刻の計算（小節の頭で `,` までのノーツ数を数えて等分する）と各命令の効果は旧実装のまま
  - これに伴って直った点: `BALLOON:` が他のコースの分まで足し合わされていた → コースごとにした / `#BMSCROLL` などが他のコースにも効いていた → コースごとにした / `.tmg` に `#INCLUDE` があるとコースの開始行がずれていた / `COURSE:5` など未対応の番号で範囲外アクセスになっていた → 無視する / 引数が足りない命令で範囲外アクセスになっていた → エラー表示 / ドロップした譜面に Oni が無いと空の譜面になっていた → 最後に書かれたコースを使う / `#N` と `#NOTESPAWN`、`#M` と `#MEASURE` のような命令名の取り違え → 命令名の直後が英大文字なら別の命令とみなす
  - `BPM:` が無い譜面は 120 として扱う（旧実装は 0 で、時刻が計算できなかった）。数値の空欄（`SONGVOL:` だけ等）は未指定として扱う
- **飛んでいくノーツ**：FreedomBarrierStyle 旧実装（`Playing.cpp`）と同じ円弧移動にした。判定枠と魂の位置の垂直二等分線上（半径 280 だけずらした点）を中心に 500ms で回る。黄色く光って消える演出は無し。大連打は頭のコマ（8）、連打は連打ノーツ自体が飛ぶ。FBS は終点を `{800, -90}` に固定していたが、ここではスキンの魂の位置を使う（既定スキンではほぼ同じ）。そのため skinconfig の `hitheight` は使わなくなった
- **リザルト画面にスコアを表示**：`Image:GAME_RESULT_NUMBER_SCORE` と `Config:SKIN_RESULT_NUMBER_SCORE {compressionrate}` を追加（既定スキンにも追記済み: 右端 x=390, y=200）。スキンに無ければ「良」の数字画像で同じ位置に描く
- **読み込み画面の回転ノーツ**は、起動時ではなく読み込み画面が始まる直前（`OnEnter`）に作り、画面を出るときに解放する
- **隠し設定 `Error` を削除**（config.ini の `Error:Error`、文字化け表示、ビープ音）

**第 5 段階で変えた点**
- **画面切り替え中もロジックを止めない**（上の「フェード」を参照）。フェードイン後に入力を止める処理もなくした
- `/` コマンドの別名 `TJACreateMode` を削除し、`ChartCreateMode` に一本化した
- **譜面制作モードの小節送り**：選曲画面と同じ動き（`Core/StepMotion`）。カーソルはすぐ動き、表示が 1 小節ずつ追いかける。積み上げるほど 1 小節が速くなり（100ms / 1.125^(残り-1)）、ティックが粗くても遅れない。Home/End のような大きな移動も同じ
- **譜面制作モードのノーツの状態**：停止中は判定を行わず、カーソルの小節を境に「前は通過済み・以降は未判定」と毎回決め直す。カーソルを戻せばノーツも元に戻り、Space で再生すると前のノーツは不可にならない
- 追加の修正:
  - フェードアウトが終わった瞬間に、切り替え前の画面が 1 フレーム素の明るさで描かれていたのを直した（黒のまま次の画面へ）。切り替えた画面は同じティックのうちに `OnEnter` する
  - `/` コマンドの入力中もゲームの処理を止めない（入力だけ止める）
  - 譜面制作モードの小節送りをマウスホイールでもできるようにした（奥へ回すと前の小節。ノーツの中身の一覧を開いているときはそちらのスクロール）
  - 小節番号の範囲外アクセスを直した（譜面制作モードで読み直して小節が減ったときなど）。`ChartData::CurrentBarlineTime()` は範囲外でも読める
  - 譜面制作モードの BMSCROLL/HBSCROLL: BPM 変化の旗（`BpmchangeFlag`）を下ろさず、表示している時刻から毎回作り直すようにした（カーソルを戻すと見え方が戻らなかった）。表示時刻ちょうどのノーツも通過済みにするので、小節の頭で負の BPM・負の MEASURE に変わる場合も、その小節を表示した時点で新しい BPM の向きで流れる
  - **GRADATION の区間番号**：値が n 個なら区間番号を必ず 0～n-2 に収める（区間の境目ちょうど・時間 0・NaN のとき n-1 以上になり、値の配列の外を読んでいた）。演奏中に変化し終えた GRADATION も Flag を Null にしない（Null にすると次の GRADATION の開始ノーツが範囲の区切りにならず、変化中の前の GRADATION が後ろの範囲まで書き換えていた）。譜面制作モードでは、時刻を戻すと開始前の値・途中の値に戻る
  - その他の範囲外アクセス：数字画像で負の値を描くとき、満タンの魂の画像が 1 コマしか無いとき（0 で割っていた）、式の `%` で 0 を指定したとき
- 第 5 段階の追加 (2):
  - **飛んでいくノーツをリングバッファで管理**（`Core/RingBuffer.h`）：容量固定の FIFO（`std::array` 1 つ、ヒープを使わない、満杯なら一番古いものを上書き）。飛んでいくノーツは判定演出から分けて `FlyingNote`（叩いた時刻・コマ番号）として積む。寿命（500ms）がすべて同じなので、終わったものは必ず先頭に並び、先頭から捨てるだけで済む。飛び始めは「最初に描いた時刻」ではなく「叩いた時刻」。判定演出（爆発・判定文字・加算スコア）も同じリングバッファにし、古い順に描く（後から叩いたものが手前）
  - **譜面読み込み画面で止まらない**：曲を非同期で読むようにした（上の「譜面読み込み」を参照）。解析が終われば、曲を読んでいる間も読み込み画面とフェードが動く
  - **メモリの断片化対策**：
    - 毎フレーム組み立てる表示用の文字列（デバッグ表示・小節番号・グリッドの目盛り・ノーツの中身の一覧・難易度の★・Tips）を、`std::string` の連結からスタック上の固定長バッファ（`Core/FixedText.h`、printf 形式）に変えた。Tips の一覧は毎フレーム `std::string` を作らず、文字列リテラルを指すだけにした。曲名なども描くたびにコピーしない
    - 毎ティック作っていた作業用の配列（選曲画面の箱の並び、譜面制作モードの BPM 変化の作り直し）を、固定長の配列やメンバに持って使い回すようにした
    - 歌詞をノーツごとの `std::string` から `ChartData::Lyrics` の添字（`LyricIndex`）に変えた（旧実装は歌詞が付いた後のノーツすべてが歌詞の文字列をコピーして持ち、毎フレーム現在の歌詞を文字列でコピーしていた）
    - **音符のデータの並び**（`Chart/ChartTypes.h`）：`TMGNoteData`・`TJANoteData` のメンバは大きさの順（8 バイト・4 バイト・1 バイト）に並べ、音符ごとに持つ列挙（`BranchType`・`GOGOTime` など）は 1 バイトにする（隙間を作らない。音符は何十万個にもなる）。命令のあった音符だけが持つ `#GRADATION`・`#NOTESPAWN` は音符の中に置かず、`ChartData::Gradations`・`NoteSpawns` に並べて、音符は添字（`GradationIndex`・`NoteSpawnFirst`/`NoteSpawnCount`）を持つ（読むときは `ChartData::GradationOf`・`GradationFlagOf`・`NoteSpawnsOf`）。`GradationData` は、変える値の分だけ並びを持つ（`Tracks`。16 種類分の置き場は持たない）。区間ごとの秒数は持たずに求め（`SegmentSec`）、演奏中の今の区間も持たない。演奏中の値（`NoteTimeline`）・カリングの値の範囲（`NoteCuller`）も、変える値の分だけ持つ。`TMGNoteData` は 1,296 → 272 バイト、`TJANoteData` は 168 バイト、`GradationData` は 920 → 104 バイト（と使う値の並び）
    - **譜面と演奏の状態**（180 回目）：音符（`TJANoteData`・`TMGNoteData`）・分岐・`DaijiroRange` は、読み終えたら書き換えない。変わるものは、だれが変えるかで 2 つに分けて持つ
      - 演奏で変わるもの（ゲーム処理だけが書く）：`ChartProgress` の `NoteStates`（判定し終えたか・消えたか・叩ける段・連打の途中か・風船の残り）・`BranchStates`（決めたか・決めた段）・`DaijiroRangeStates`。どれも、音符・分岐・範囲と同じ番号で並ぶ。読み終わりに `ChartData::ResetStates` が、演奏する前のものにする
      - 描く時刻で決まるもの：`NoteTimeline` が持つ（SUDDEN・JPOSSCROLL の進み・`#NOTESPAWN` で出ているか・`#GRADATION` の値・BMSCROLL/HBSCROLL の位置の元）。`MotionOf`・`JposOf`・`Displayed`・`ParamsOf` で読む。譜面が変わると（`NoteIndex::BuildRevision`）始めからにする
      - そのため、`ChartData` の「叩けるか・見えるか」は音符の番号で聞く（`OnPlayableBranch(i)`・`Shows(i)`・`CanRoll(i)`）。`IsBranch` は書かれている段で、分岐が決まっても変わらない（今叩ける段は `NoteState::branch`）。`Type` も、叩いても変わらない
      - 前は音符そのものに書き込んでいたので、始めの値が残らず、停止・巻き戻しのたびに、書き込んだものを戻す処理が要った（戻し忘れが不具合になっていた）。叩いた音符は `Type` が `'0'` になるので、譜面エディターのタイムラインからも消えていた
    - 譜面を読む前に、ノーツ文字と小節の数からノーツ・小節線の配列を確保しておく（`ReserveFor`）。譜面を読み直すときは `ChartData::Reset()` で配列の中身だけ捨てて領域を使い回す。.tmg の行は 1 つの文字列を使い回して読む
- 第 5 段階の追加 (3):
  - **譜面の解析を読み込み用のスレッドへ**：計測すると、曲の非同期読み込みは効いていて、止まっていたのは譜面の解析（Debug ビルドで 70ms 程度）だった。解析もワーカースレッドで行うようにし、読み込み中にロジックのティックが長く止まらないことを確認した（最大 2.5ms）
  - **現在時刻の取り方を FBS の `_Playing::ChartNowTime` と同じにした**（`Core/Clock.h` の `ChartClock`）。演奏開始時点から測り、再生速度を掛ける。判定などのロジックは実時間（`NowMs()`）、ノーツの描画は `StableVSyncFlag` のとき経過フレーム数から求める（`NowMs(true, FastDrawRate)`：経過時間をフレーム数に切り捨て、表示までの `FastDrawRate` フレームを足して時刻に戻す）。旧 `ChartData::GetNowTime` と `GameContext::vsyncFrame` は無くなった
- 第 5 段階の追加 (4) — ノーツ判定と描画の最適化:
  - **処理時間の表示**（`Core/PerfMeter.h`）：演奏画面のデバッグ表示に、ロジック（ノーツの進行・分岐・判定/オート、1 ティックあたり）と描画（演出状態の更新・BMSCROLL の時刻・ノーツの描画、1 フレームあたり）の処理時間（平均/最大 ms）を出す
  - **ノーツの索引**（`Play/NoteIndex`）：読み込み後に、全ノーツの時刻順の一覧、分岐ごとの時刻順の一覧、種類ごとの一覧（連打・風船、SUDDEN、JPOSSCROLL、NOTESPAWN、GRADATION の開始、ゴーゴー・LEVELHOLD）を作る。種類ごとの一覧は書かれた順で、効く順は使う側（下の `EffectList`）が決める。分岐が決まると、叩ける段（`NoteState::branch`）が変わるので、`ChartData::BranchRevision` が変わったら分岐ごとの一覧を作り直す。効く時刻の順は `SortSteps`（0.000001 秒以内は同時とみなして書いた順、時刻 0 より前のものはまとめて書いた順）。どのノーツが先か（`Before`。叩く相手を決めるのに使う）は、重ねた譜面と `Taikodaijiro` では時刻の順
    - **ノーツの流れ**（`NoteIndex::Flow`・`Lanes`。170 回目）：BMSCROLL/HBSCROLL の位置は、ノーツを前から順につないで決める。配列は書かれた順なので、譜面分岐があると、1 つ前にあるのは別の段のノーツのことがある。そこで `#N`/`#E`/`#M` のまとまり（`ChartData::BranchBlocks`。ノーツは添字 `BranchBlock` を持つ）ごと・分岐の外ごとの「ひと続き」に分けて、それぞれの始まりがどのノーツの続きかを決めておく。まとまりの始まりは `#BRANCHSTART` の手前の続き、`#BRANCHEND` の後は流れる段（`ChartData::FlowBranchOf`）の終わりの続き（`TJAPlayer` の再現では、TJAPlayer3 と同じく最後に書いた段の続き）。分岐が決まるたびに作り直す。分岐の無い譜面ではひと続きが 1 つだけで、計算は今までと同じ
    - 流れに沿って見るもの：`NoteTimeline::RebuildBmPositions`・`UpdateReturning`（負の BPM で戻ってくるノーツの範囲。段の流れごと。止めて見る画面も同じものを使う）、`PlayingRenderer::PlanTmgNotes` の道のり、次郎の再現の区間の切り捨て（`NoteTimeline::BuildJiroSegments`）と正の `#DELAY` の停止（`JiroScrollStop::block`。段で違う命令を書いた分岐では `everyLane` で、どの段にも効く）
    - **段の状態**（171 回目）：`TmgChartParser::EnterBranch` が、`#BRANCHSTART` の手前の状態（雛形・待っている命令・`#BARLINEOFF`・GRADATION・NOTESPAWN。`BranchBase`）を覚えておいて、段に入るたびに戻す。段の終わりで待っている命令（ゴーゴーなど）は、段の終わりに空白の音符を置いて付ける（`PlaceWaitingEvents`。.tja は `TjaChartParser::FlushEvents`。最後に書いた段も同じ（179 回目）。ただし .tja で `#BRANCHEND` を書かずに次の `#BRANCHSTART` を書いたときは、最後の段の終わりの命令が、次の分岐のどの段にも効く。`#M` の最後に次の分岐のための `#SECTION` を書いた譜面が多いため）。.tja の `#BARLINEOFF`・`#BARLINEON` も段に入るたびに戻し、分岐の後は最後に書いたもの（`writtenBarlineOff_`）が続く。`#LYRIC` は、通った段のものだけが出る。移った先で GRADATION・NOTESPAWN の状態が、配列の上で前にある音符のものと違えば、付け直すための空白の音符を頭に置く（`FlowHeadNeeded`・`PlaceFlowHead`）。段の終わりに置いた音符は、次の分岐を決めるときに一緒に決める（`BranchDirector::SettleNotesBefore`）
    - **始まって終わっていない連打**（171 回目）：`ChartParseCommon::OpenRolls` が段ごとに持つ（.tja・.tmg で同じ）
  - 旧実装はノーツの進行・判定・オート・演出状態の更新のどれも「全ノーツを配列の先頭から順に」処理していた。新しい実装は、そのティック/フレームで**何かが起こりうるノーツだけを索引で集め、配列の順に並べ直してから、旧実装と同じ 1 ノーツ分の処理を行う**。それ以外のノーツは旧実装でも何も変わらないので、結果は同じになる:
    - `NoteProgress`（演奏中）：前のティックから今までに時刻を過ぎたノーツ・不可の幅を過ぎたノーツ（時刻順の一覧を読み進めるだけ）と、連打・風船すべて。演奏を始めた最初のティック・分岐が決まった後・譜面制作モードから再生したときは、旧実装どおり全ノーツを処理する
    - `NoteJudge`：判定幅の中のノーツを時刻順の一覧で探し、条件を満たすもののうち配列でいちばん前のもの（= 旧実装が判定して止まるノーツ）を求め、それより前の連打・風船とそのノーツだけを配列の順に処理する
    - `AutoPlayer`：叩ける分岐の時刻順の一覧で、時刻を過ぎたまだ叩いていない音符と、連打・風船すべて
    - **命令が効いているかは、いつも時刻から求める**（`Play/EffectList`。182 回目）：SUDDEN・JPOSSCROLL・NOTESPAWN・GRADATION・ゴーゴー・LEVELHOLD は、「済んだ」という印を持たず、進めるたびに「その命令の時刻を過ぎたか」で決める（`Taken`）。時刻を戻せば元に戻るので、停止中に見えるもの・途中から再生したものが、頭から演奏したときと同じになる。前は命令ごとに印を持ち、止めたとき・巻き戻したときに印を消して頭からやり直していた
      - 覚えるのは、譜面分岐で決まることだけ：命令は、その段が叩ける間に時刻を過ぎると効き、効いたものは、後で段が変わっても効いたまま。段が変わったとき（`ChangeLanes`）に、どの命令が効くか（`open`）を決め直す
      - 段が変わって、もう時刻を過ぎていた命令がまとめて効くときの順は、ゴーゴーは時刻の順、`#NOTESPAWN` は書かれた順（`Order`。前からの決まり）
      - 時刻は 3 つ：描画の時刻で効くもの（SUDDEN・NOTESPAWN。`drawClock_`）、ゲーム処理の時刻で効くもの（JPOSSCROLL・GRADATION。`gameTime_`）、そのうち止めた時刻ちょうどのものも過ぎたことにするもの（ゴーゴー・LEVELHOLD。`gameClock_`）
      - 前に進めたときの続きを足していくのは、TJAPlayer3 の再現の JPOSSCROLL だけ（本家が 1 コマごとの差を足しているため）
    - `NoteTimeline`：種類ごとの一覧だけを更新する。BPM・歌詞・HiSpeed は「配列でいちばん後ろの通過済みノーツ」の値なので、時刻順の一覧の先頭からの最大のノーツ番号で求める
  - **ノーツの描画**：1 ノーツの位置（x と y）を 1 回の計算で求め（`PlayField::NoteOffsets`）、小節線・連打の始点などでは同じ値を使い回す（今までは同じ計算を最大 6 回していた）。画面外のノーツを飛ばす処理（カリング）は、GRADATION などで位置が動くため今回は入れていない
  - **画面外のノーツを除く（カリング）**（`Render/NoteCuller`）：通常スクロールのノーツの判定枠からの距離は「|ノーツの時刻 − 現在時刻| × k」（k = 1 小節の px × BPM / 240 × |スクロール|。TMG は JUDGEDELAY の時刻と x, y のずれを含める）なので、判定枠から描画範囲のいちばん遠い角までの距離より遠いノーツは描画範囲に入らない。k を 2 のべき乗ごとに分けた時刻順の一覧を作り、毎フレーム「入りうる時刻の範囲」だけを二分探索で取り出して、旧実装と同じ判定（`InRange` など）に通す。連打・風船、SUDDEN、GRADATION の範囲、TMG の小節線、時刻や速さが有限でないノーツは毎フレーム必ず候補に入れる。BMSCROLL/HBSCROLL の譜面はカリングしない。テストプログラムで、283 譜面の全コース・ランダムな時刻と判定枠の位置 54 万回について、描画範囲に入るノーツが候補から漏れないことを確認した（範囲をわざと狭めると漏れが見つかることも確認）
  - **飛んでいくノーツ**は、最初に描いた時刻から飛び始めるように戻した（FBS と同じ）
  - **カリングの対象を広げた**（今まで毎フレーム必ず位置を計算していたもの）:
    - SUDDEN：止まっている間（`NoteMotion::Stopped`）だけ位置が時刻で決まらないので、`NoteTimeline` が毎フレーム集めた「止まっているノーツ」だけを必ず候補にし、それ以外は通常どおり一覧で探す（出現前は描かれない）
    - TJA の連打・風船：始点と終点の両方の時刻を一覧に入れる（どちらかが描画範囲に入れば描かれる）。叩いている間（`NoteState::Going`）は、状態を毎フレーム見て必ず候補にする
    - GRADATION の範囲：スクロール・JUDGEDELAY などが「指定した値の間をイージングで」動くので、イージングのはみ出し（Back・Elastic など）も含めた値の範囲から、速さの下限・時刻のずれ・位置のずれの上限を求めて一覧に入れる
    - TMG の小節線：位置に関係なく描かれるが、画面の外に完全に出ていれば映らないので、画面の範囲で探す（小節線の長さ・太さ・ノーツ画像の大きさ・分岐アニメのずれを余白に含める）
    - 残る「必ず候補」: TMG の連打・風船、始点か終点に SUDDEN が付いた TJA の連打・風船、速さが 0 になりうるもの。BMSCROLL/HBSCROLL の譜面はカリングしない
    - テスト: 283 譜面と、これらの要素を詰め込んだ合成譜面 24 個で、ランダムな状態（SUDDEN・連打の旗・GRADATION の途中）と「特別なノーツを描画範囲/画面の端ぎりぎりに置く」配置で、描かれる（映る）ノーツが候補から漏れないこと、GRADATION の値が見積もりの範囲に収まることを確認した。止まっている SUDDEN を渡さない・連打の旗を見ない・GRADATION を無視する・分岐アニメのずれを除く・イージングのはみ出しを除く、のそれぞれをわざと入れるとテストが失敗することも確認した
  - **デバッグ表示を「情報」と「当たり枠（Bound）」に分けた**：DebugScreen キー（既定 2）で情報（FPS・処理時間・ノーツの中身など）、Shift + DebugScreen キーで当たり枠を切り替える。config.ini / `/` コマンド / コンフィグ画面の `DebugBound` でも切り替えられる
  - **差分テストで確認**：最適化前の実装をそのまま残したもの（参照）と新しい実装を、同じ譜面・同じ入力で並べて動かし、毎ティック全ノーツと成績・演出のタイマー・判定演出を比べるテストプログラムを作った（ゲームのソースには含めていない）。旧 TMG の曲フォルダ 283 譜面（分岐・GRADATION・NOTESPAWN・JPOSSCROLL・SUDDEN・BMSCROLL/HBSCROLL・風船を含む）の全コースで、手動（ランダムに叩く）・オート・譜面制作モードから再生 の各パターン、判定幅も途中で変えながら 1448 回・約 2960 万ティック動かし、不一致は 0。テスト側がずれを見つけられることも、わざと誤りを入れて確認した
- 第 5 段階の追加 (5) — `#INCLUDE` を大量に使った重い譜面（例: 2,513 個の `#INCLUDE` で展開後 162 万行・38.6 万ノーツ・GRADATION の開始 32 万個）:
  - **`TextFileReader`**（`Util/TextFileReader`。libarrier の `TextfileReader` が元）：ファイル全体を 1 つの文字列に読み、各行はその中を指す `std::string_view` で表す（行ごとに文字列を作らない）。改行の区切り方は旧 `TextFile` と同じ（LF で区切り、行末の CR を 1 つ除く。改行コードが混在していても読める）。行に分ける所は、画面に出す文などと同じ `TextLines`（`Util/TextLines.h`。180 回目。手書きで 1 行ずつ切り出していた 11 か所をまとめた）を使う。使う所の無かった検索（`Find`・`LinesView`・`LineOf` など）は 180 回目に消した（本文の中を探すなら `Data().find` で足りる。行と桁は、行ごとに読む側が知っている）。ファイルを行で読むところ（旧形式の ini・genre.ini・旧形式の .tja の変換・演奏データ・譜面）は、どれもこれで読む（行は本文を指す `string_view` のまま見る。行ごとの `std::string` の並びに写さない）
  - **`ChartSource`**：同じファイルは何度 `#INCLUDE` しても 1 回だけ読み、展開した結果は「どのファイルの何行目から何行」という区間の並びで持つ（行の配列を作らない）。行は `std::string_view` で返し、コメント・前後の空白を除いた行も元の本文の一部分を指すだけ。前から順に読むときは直前の区間を覚えているので速い
  - **曲リストはヘッダだけ読む**（`ChartSource::Includes::Skip`）：`#INCLUDE` 先は読まない（BaseTaikoProject と同じくヘッダとコースの情報だけ使う）。演奏するときは全部展開する
  - `ChartInfoReader` も行ごとに文字列を作らないようにした。.tmg の定数の置き換えは `.` の無い行では何もしない
  - 解析: 命令は行の先頭の「`#` + 英大文字・`_` の並び」で表から引く（命令名がすべて `#` + 英大文字なので、1 つずつ比べた場合と結果は同じ）。符号と数字・`.` だけの式は `std::stod` を直接使う（式の処理を通しても同じ結果になる）。`#GRADATION(End)` で開始ノーツの GRADATION を複製しない。ノーツを置くとき、すぐ空に戻す NOTESPAWN・GRADATION の配列は複製せずに移す
  - Debug ビルドでは、文字列の処理が多い解析がまだ遅い（上の譜面で 30 秒ほど。Release では約 1 秒）。重い譜面は Release ビルドで試すのがよい
  - **GRADATION**：範囲内のノーツには書き込まず、読むとき（`NoteTimeline::ParamsOf`。描くノーツ・連打の終点・ノーツの中身の一覧）に、範囲の今の値を重ねて返す（180 回目。前は読む直前に音符へ書き込んでいた）。毎フレーム見るのは、範囲ごとの「始まったか・途中か・終わったか」だけで（`GradationSlot`）、途中の値は、その範囲のノーツを読むときに時刻から計算する（描かない範囲は計算しない）
  - **GRADATION の中身は 1 つだけ持つ**（`TmgChartParser::GradationPool`）：同じ値の並び（`GradationData`）を持つ範囲は、同じ物を指す。読んだ後は書き換えない
  - **同じ数式は 1 回だけ計算する**（`TmgChartParser::Evaluate`）：名前（`#VARIABLE`・`#FUNCTION`）を使っていないうちは、式の文字列ごとに値を覚える（`NowValue.` を使う式は覚えない）
  - カリングの準備でイージングの値の範囲を種類ごとに 1 回だけ計算する。描画ループでは、非表示（NOTESPAWN）・出現前の SUDDEN のノーツを位置の計算の前に除く
  - 結果（Release、上の譜面）: 読み込みの展開 694ms → 16ms、ヘッダ 173ms → 11ms、解析 1.9s → 1.1s、カリングの準備 5.0s → 0.2s、演出状態の更新 平均 11.6ms → 0.09ms／フレーム。実際に最後まで演奏して、いちばん密な所でも 120FPS を保った
  - 確認: 書き換えの前に、全譜面（283 + 合成 24 + `x64/Debug/Songs`）の全コースの解析結果（全ノーツの全項目・ヘッダ・コースの範囲・曲リストの項目）の指紋を取り、書き換え後と完全に一致することを確かめた。判定・進行・演出状態の新旧の比較とカリングの確認も、すべて通った
- 第 5 段階の追加 (6) — **yt-dlp による音源の取得（WAVEURL:）**:
  - 譜面ヘッダに `WAVEURL:https://...` を書くと、`WAVE:` のファイルが無いときだけ、その URL の音源を yt-dlp で取得して使う（`WAVE:` のファイルがあればそちらが優先。他のシミュレーターとの互換を保つため `WAVE:` はそのまま）
  - 取得した音源は ogg（yt-dlp の `-x --audio-format vorbis`。変換に ffmpeg を使う）にして、作業フォルダの `Cache\Audio\<URL のハッシュ>.ogg` に保存する。2 回目からは取得せずにキャッシュを読む。一時フォルダ（`Cache\Audio\tmp`）に作ってから移すので、途中で止めても壊れたファイルはキャッシュに残らない
  - 取得は読み込み画面で行う（専用のスレッド。画面は止まらない）。進み具合を表示し、**Esc で中止**して選曲画面へ戻れる。取得できなかったときはメッセージを出し、`WAVE:` のファイルが無いときと同じく曲なしで演奏する
  - 選曲画面の試聴は、取得済み（キャッシュにある）のときだけ鳴らす
  - URL は `http://` / `https://` で始まり、`"` や制御文字を含まないものだけ受け付ける（コマンドの組み立てを悪用されないように）。値は元の行から読む（`//` 以降をコメントとして消す処理で `https://` が切れないように。行頭か空白の直後の `//` だけをコメントとみなす）
  - 設定（config.json / `/` コマンド）: `YtDlpPath`（既定 `yt-dlp` = PATH から探す）、`FfmpegPath`（空なら yt-dlp に任せる）
  - 仕組み: `Util/ChildProcess`（外部コマンドをウィンドウを出さずに起動し、出力を 1 行ずつ読む。ジョブオブジェクトに入れるので、中止すると yt-dlp が起動した ffmpeg も終わる）、`Song/AudioFetcher`（取得・変換・キャッシュ）、`ChartLoader` の取得の段階（`FetchingSong`）
- 第 5 段階の追加 (7) — **読み込みの進み具合の表示**（`Chart/LoadProgress.h`）:
  - 読み込み画面に「今何をしているか」と経過時間を出す: 譜面ファイルの読み込み（読んだファイル数・展開した行数）→ ヘッダとコースの読み取り → 譜面の解析（割合・行数・ノーツ数。進捗バー付き）→ 譜面の後処理 → 音源の取得（yt-dlp。割合と進捗バー）→ 曲の読み込み
  - 読み込み用のスレッド（`ChartSource`・パーサー）が atomic な値に書き、読み込み画面が読む。パーサーは 4096 行ごとにしか書かないので、解析の速さにはほとんど影響しない（解析結果が変わらないことも確認済み）
- 第 5 段階の追加 (8):
  - **演奏画面の録画**（`Record/`。ffmpeg で動画にする）:
    - **演奏データ**（`Record/Replay`。ファイル `.tmgreplay`）：普通に演奏するたびに（譜面制作モードを除く）、叩いた打面と時刻（判定に使った譜面上の時刻）・オート演奏の切り替え（演奏中のショートカットキーでの切り替えも）を記録し、曲が終わったら結果（スコア・良・可・不可・連打・コンボ）と一緒に `Replays\last.tmgreplay` に保存する。マウスの位置（スキンの `game.mouse_x`・`mouse_y`。ゲームの画面の座標）も、動いたときに記録する（`M <時刻> <x> <y>` の行。動かし続けても 1 秒に 240 回まで（`RecordState::MouseInterval`）。この行を知らない版は読み飛ばす）。書き出すときは、ゲーム処理の時刻までのいちばん新しい位置をスキンに渡す（`MouseInput::SetReplayPosition`。実際のマウスは読まない。位置の記録が無い演奏データと `/Record auto` では実際のマウスのまま。137 回目）。押しているキーとマウスのボタンも、変わったときに記録する（`K <時刻> <番号> <1|0>` の行。番号はキーコードと、256 左・257 右・258 中ボタン（`FrameInput`）。この行・番号を知らない版は読み飛ばす。スキンの見た目にだけ使い、記録が無ければ何も押していないことにする。169 回目）。譜面のファイル・コース・解析に使った乱数の種・譜面ファイルの指紋と、解析・判定に効く設定（`SongPlaySpeed` `SongBlankTime` `SongOffset` `ConstantSCROLL` `ConstantBPM` `AddSCROLL` `RandomRate` `EnvironmentMode` `JudgeGood` `JudgeOk` `JudgeBad` `JudgeOffset` `RollSpeed`）も入れる（旧版の `TaikojiroEnvironmentFlag` は読み替える）。途中で Esc で抜けた演奏と、最初から最後までオート演奏だった演奏は保存しない。保存したことは結果画面の下に出す
    - `/SaveReplay 名前`：最後の演奏データに名前を付けて `Replays\名前.tmgreplay` に残す（名前を省くと「曲名 日時」。同じ名前があれば上書きしない）
    - `/Record`：**最後の演奏データを書き出す**。`/Record 名前` で名前を付けて残した演奏データを書き出す（`.tmgreplay` のファイルをウィンドウや exe にドロップしても同じ）。書き出すときは、譜面を演奏したときと同じコース・同じ乱数の種で読み直し、解析・判定に効く設定を一時的に演奏したときの値にして（書き出しが終わる・やめると元に戻す）、記録した出来事を同じ時刻に起こす。判定・分岐・スコアが演奏どおりに再現され、書き出しの終わりに、曲が終わった時点の成績が演奏と同じだったかを表示する。譜面ファイルが演奏したときから変わっていれば注意を出す
    - `/Record auto`：次の演奏を**オート演奏でその場で書き出す**（実時間を待たない。演奏はしない）。`/Record ignore`：次の演奏を**何も叩かずにその場で書き出す**（オート演奏も切る。音符は叩かれずに流れていき、不可になる。`RecordState::Reservation::Ignore`）。`/Record off` でどちらの予約も取り消す。譜面制作モードでは録画しない（予約は次の普通の演奏まで残る）
    - 起動時の引数: `TaikoManyGimmicks.exe --record 譜面.tja`（オート演奏で書き出す。`--record=auto` とも書ける）、`--record=ignore`（何も叩かずに書き出す）、`TaikoManyGimmicks.exe 演奏データ.tmgreplay`（その演奏データを書き出す）
    - 書き出し: 1 フレームずつ「時刻を決める → その時刻までゲーム処理を進める（実時間 0.5ms ごと。記録した入力はその時刻ちょうど）→ 演奏画面を描く → 画面を読み取って ffmpeg の標準入力へ送る」を繰り返す。画面の読み取りは GPU に頼むだけで待たず、3 フレーム後に受け取る（その間に次のフレームを描く。受け渡しのバッファは使い回し、画素は R, G, B のまま `rgb0` として送る。`gfx::AsyncCapture`）。画面には最後に描いたフレームと進み具合・**生成 FPS**（直近 0.5 秒と平均。動画の何倍の速さで作れているかも）を出し、Esc で中止できる（書きかけのファイルは消す）。書き終えたら、かかった時間と平均の生成 FPS も表示する
    - 音声は**曲＋叩いた音**: 曲・効果音は鳴らさずに、鳴らしたはずの時刻を記録し（効果音は `Skin::PlaySe` が `SeLog` に記録する）、最後に DxLib のソフトサウンドで読んだ波形を混ぜて WAV にする。再生速度（`SongPlaySpeed`）・音量（`SONGVOL` / `SEVOL` / `SongVolume` / `SEVolume`）・効果音を同時に鳴らせる数はゲームと同じにし、大きすぎるところだけをなめらかに抑える。映像（一時ファイル .mkv）と音声を ffmpeg でまとめて出力する
    - 設定（config.json / `/` コマンド / コンフィグ画面）: `FfmpegPath`（ffmpeg の exe かそのフォルダ。空なら PATH の ffmpeg）、`RecordFolder`（既定 `Recordings`）、`RecordFps`（既定 60）、**`RecordEncoder`**（映像のエンコーダ。既定 `Auto`：この環境で使えるもののうち速いもの（NVIDIA・Intel・AMD の GPU の H.264、無ければ `libx264`）。使えるかは、録画の前とコンフィグ画面の ▼ を開いたときに、ffmpeg で小さな画を試しにエンコードして調べる（`Record/VideoEncoders`）。`h264_nvenc`・`hevc_nvenc`・`h264_qsv` などの名前も書ける。`vulkan_h264` は ffmpeg ではなく Vulkan Video で H.264 にする（`Record/VulkanVideoEncoder`。引数は `-qp 28 -g 120 -quality 0`。音声とまとめるときだけ ffmpeg を使う。速いが、同じ大きさなら NVENC のほうがきれい））、`RecordEncoderArgs`（既定 `Auto`：エンコーダごとのおすすめ。例：`libx264` は `-preset veryfast -crf 18 -pix_fmt yuv420p`、`h264_nvenc` は `-preset p4 -rc vbr -cq 26 -b:v 0 -pix_fmt yuv420p`。コンフィグ画面の ▼ でエンコーダを選び直すと `Auto` に戻す。前の既定値（`libx264` と `-preset veryfast -crf 18 -pix_fmt yuv420p`）のままの設定は、読み込むときに両方 `Auto` にする）、`RecordAudioEncoder`（既定 `aac`）、`RecordAudioArgs`（既定 `-b:a 192k`）、`RecordExtension`（既定 `mp4`。コンフィグ画面の ▼ で mp4・mkv・mov・webm を選べる（ほかの拡張子も書ける）。`Record/RecordContainers` が、どの ffmpeg でも入れられない映像・音声のエンコーダの表を持ち、▼ ではその形に「× … は入れられません」と出し、拡張子・エンコーダを変えたときにも知らせる（止めはしない。136 回目））。ffmpeg のエンコードのログ（起動したコマンド・入出力の形式・エンコーダの設定・最後の集計・警告・エラー）は、録画ごとに動画と同じ名前の `<曲名> <日時>.ffmpeg.log` に書き、失敗したときはその最後の数行を表示する。結果（保存先・演奏と同じ成績だったか・失敗の理由）は保存先の `record.log` にも 1 行ずつ残す
    - 確認: 115 秒の譜面を 36 秒、38.6 万ノーツの重い譜面（4 分 29 秒）を読み込み込みで 88 秒で書き出せた（1280×720・60fps・libx264）。曲の位置が譜面の時刻どおりで、最初から最後までずれないこと（再生速度 1.5 倍でも）、ノーツの無いところでは曲だけになり（差 -36dB）叩いた音が入っていることを、出力を波形で比べて確かめた。実際にキーを送って遊び（TJA・TMG のギミック譜面。同時押しと、途中でのオート演奏の切り替え 2 回を含む）、`/SaveReplay` で残した演奏データを `/Record` で書き出した結果が演奏と同じ成績（良・可・不可・連打・スコア）になることを確かめた（生成は平均 250～300fps）。書き出しの前に `SongPlaySpeed` を変えておいても演奏したときの速さで書き出され、終わると元の値に戻ることも確かめた。読み込んだ譜面が演奏データと違う（ファイルか乱数の種が違う）ときは書き出さない。Esc で中止すると一時ファイルが残らないこと、エンコーダの名前を間違えると ffmpeg のエラー（Encoder not found）が理由として出ることも確かめた
  - **同時押しが効かなかった**のを直した：今の入力は「押した瞬間」のティックでしか分からないのに、1 ティックに 1 つの打面しか判定していなかった。押した打面をすべて、旧実装と同じ順（割り当て番号ごとに 左ドン・右ドン・左カ・右カ）で判定する
  - **加算スコア・判定文字の動き**：旧実装は動いている区間でしか値を更新しなかったので、描くタイミングが区間の端からずれると途中の値（半透明・途中の位置）のまま残っていた。経過時間だけで値を決めるようにした（加算スコアは右から滑り込み、少し止まって、スコア欄へ下りながら消える）
  - **カリングの自己確認**（`Render/CullCheck`、設定 `DebugCullCheck`）：毎フレーム、候補に入らなかったノーツにも描画と同じ判定をかけ、描かれる（TMG の小節線は画面に映る）のに漏れたノーツを数えて `CullCheck.log` に書く。描くかどうかの判定は描画ループと共通の関数（`PlanTjaNote` / `PlanTmgNote`）にした。画面に映るかは、描く形（ノーツの四角・小節線の太い線・連打の胴体）と画面の重なりで調べる（`NoteRenderer::Footprint`）。`x64/Debug/Songs` の全 20 譜面を、オートと「叩かない（ノーツが判定枠を過ぎて流れていく）」の両方で最後まで動かし、漏れは 0 だった
  - **曲と演奏のタイマーのずれの補正**（`Play/SongSync`、設定 `SongSyncThreshold`。既定 10ms、0 で無効）：演奏中、曲の再生位置（`BlankTime` + 再生位置 / 周波数）と演奏の時計を 100ms ごとに比べ、実時間で設定値以上ずれたら**曲の再生位置を時計に合わせる**（時計を戻すと判定済みのノーツと食い違い、進めるとノーツを飛ばすので、時計は動かさない）。合わせた直後 500ms は測らない。1 回だけのずれ（音の装置が一度にまとめて受け取ったときなど）では合わせず、2 回続けて越えたら合わせる。デバッグ表示にずれと合わせた回数を出す。再生位置は、混ぜる処理が呼ばれた時刻をならした時計（`Sdl/Audio` の `FeedClock`）で、混ぜた塊の間も埋めて答える。普段のずれは ±1.2ms 以内（WASAPI・DirectSound で測った。塊の間を埋めていなかった 178 回目より前は、WASAPI で −9.9〜+10.0ms、DirectSound で最大 −41〜+46ms で、合わせ直しが何度も起きていた）
  - **起動時の引数で譜面を開く**：exe のアイコンに譜面をドロップする（引数に譜面のパスを渡す）と、ウィンドウへのドロップと同じく鬼のコースで読み込む（184 回目から、下のように選べる）
  - **落とした譜面の難易度を選ぶ**（`SceneDirector::OpenDropped`。184 回目）：ヘッダーだけを読み（`SongLibrary::ReadSong`）、難易度が 2 つ以上あれば、曲の一覧の一番前に足して（`SongLibrary::AddDropped`。もう一覧にあるファイルなら、それを使う）、選曲画面の難易度選択を開く（`SongSelection::openPath`。`SongSelectScene::OpenRequested` が受け取る）。スキンの難易度選択をそのまま使うので、スキンの直しは要らない。1 つだけ・ヘッダーを読めない・譜面エディターで作っている間は、今までどおりすぐ読み込む。足した曲は、一覧を読み直しても残る（1 曲だけ。次に落とすと入れ替わる）
    - 起動時の引数も同じ。`--course=<COURSE: に書ける名前か 0〜4>` なら選ばずに読み込む（読めない値はログに書いて、無いものとする）。`--record`・`--editor` は選ばずに、`--course` か鬼で読み込む
  - **config.ini の空の値**：値が空の行を「INT32_MAX」として読んでいたため、空の文字列の設定（`FfmpegPath:` など）が `2147483647` になっていた。数値・真偽値だけ従来どおりにし、文字列は空のまま読む
  - **画面座標のコメント**：画面座標はトップダウン（左上が (0, 0)、右下が (1, 1)、y は下へ増える）なので、それに合わせてコメントを直した（上の「方針」も参照）。向きを取り違えていたもの（加算スコアは「上へ」ではなくスコア欄へ下りながら消える、難しい段への分岐は新しい段が上から下りてくる、TJA→TMG 変換の虚部は画面の y と同じ向き）を直し、「上側/下側の爆発」は重ねる順（奥/手前）だと分かる書き方にした
- 第 5 段階の追加 (9):
  - **文字コードの判定を TITLE ヘッダーから**行うようにした（上の「文字コード」を参照）
  - **NOTESPAWN で消える小節線・ノーツが判定枠を数 px 過ぎてから消えていた**のを直した（例: 小節の頭の小節線と最初のノーツに `#NOTESPAWN(2,0)`＝判定の時刻で消す、が付いている譜面）。カリングではなく、表示・非表示を決める時刻と位置を決める時刻の違いだった: 消すかどうかはゲーム処理の時刻（`chart.NowTime`）で、位置は描画の時刻（`NoteClock`。フレーム単位にそろえて `FastDrawRate` 分を足した時刻）で決めていたので、描画の時刻のほうが少し進んでいるフレームでは「判定枠を過ぎた位置に描かれるのにまだ消えていない」ことがあった（旧実装も同じ作り）。表示だけに効く出来事（**NOTESPAWN** の表示・非表示、**SUDDEN** の出現・動き出し）は位置と同じ描画の時刻で決めるようにした（`NoteTimeline::UpdateTja/UpdateTmg(drawMs)`）。SUDDEN の動き出しで位置が一瞬跳ぶことも無くなる。成績・分岐に効くもの（ゴーゴー・LEVELHOLD・BPM）、JPOSSCROLL、GRADATION（JUDGEDELAY を動かしうる）は今までどおりゲーム処理の時刻のまま。録画の書き出しでは、2 つの時刻の差は設定 `JudgeOffset` の分だけなので、0（既定）なら書き出しの結果は変わらない
    - 確認: 修正前は小節線が判定枠の中心を 0.2～3px 過ぎた位置まで描かれてから消えていた。修正後は最後に描かれる位置がすべて判定枠の中心より手前（0.1～4.3px 手前）になった（序盤 16 秒の小節線 18 本を記録して確かめた）。新旧の判定・進行・演出状態の比較（描画の時刻＝ゲーム処理の時刻として）とカリングの確認も通った
  - **`JiroBPMDelayFlag`（太鼓さん次郎の BPMCHANGE によるズレの再現）を作り直し、`TaikojiroEnvironmentFlag`（太鼓さん次郎の環境の再現）に改名した**（`TjaChartParser::ApplyJiroBpmDelay`。第 6 段階で `EnvironmentMode = Taikojiro` に変えた）。旧名の別名は置かない（config.ini の `JiroBPMDelayFlag` は読まれず、オフになる）。旧実装は「小節の中に BPMCHANGE があるか」を数える旗を持っていたが、条件が `>= 0`（常に真）になっていたため、オンにすると BPMCHANGE の有無に関係なく**全小節**の長さをミリ秒未満で切り捨てていた（BPMCHANGE の無い譜面もずれ、小節の数だけずれがたまる）
    - 次郎 Ver.2.92 の検証記事（[太鼓さん次郎 Ver.2.92 の内部仕様雑記](https://note.com/lime_5137/n/n672c0a41495d)）によると、次郎は #BPMCHANGE のたびに「BPMCHANGE が掛かった最初の 1 小節の長さ」と「次の BPMCHANGE までの残りの小節をまとめた長さ」を、それぞれミリ秒未満を切り捨てて計算しているらしい（1 回につき 0～2ms 早くなる。記事の例: BPM220・BPMCHANGE 2 回・各 4 小節 → (1090 + 3272) × 2 = 8724ms。正しくは 8727.27ms。記事も「要確認」としている）
    - これに合わせて、BPMCHANGE が掛かった位置から区間を始め、最初のかたまり（BPMCHANGE が小節の頭なら 1 小節、小節の途中ならそこから小節の終わりまで）を置き終えたところでその長さの端数を、次の区間が始まるところで残りのかたまりの長さの合計の端数を、それぞれ以降の時刻から引く（直前のノーツの間隔も合わせて縮める）。小節の途中の BPMCHANGE もその位置で区切るので、1 小節に何回も BPMCHANGE がある譜面（ソフランなど）ではそのたびにずれる。最初の BPMCHANGE より前はずらさない。譜面分岐では分岐の始まりの状態に戻してから各分岐を読む
    - 確認: 記事の例の譜面で、2 つ目の区間の始まりまで 4362ms、3 つ目の BPMCHANGE まで 8724ms と記事の値に一致した。BPMCHANGE の無い譜面はずれない。小節の途中の BPMCHANGE・分岐の中の BPMCHANGE でも、ノーツの時刻と間隔のつながりが崩れないことを確かめた。オフのときの解析結果は `x64/Debug/Songs` の全譜面で前と同じ
  - `TaikojiroEnvironmentFlag` では、太鼓さん次郎が**秒数を小数点以下 3 桁（10 進。1ms）までしか持てない**ことも再現する（`TjaChartParser::JiroSeconds`。4 桁目から下を 0 の方へ切り捨てる）。対象は秒数で書くヘッダの `OFFSET:` と `#DELAY`（と、下のノーツの時刻）。10 進では 3 桁に収まる値（1.001 など）が 2 進の誤差で 1.0009999… になっても 1.001 のまま扱う。秒数ではない値（`BPM:` `#BPMCHANGE` `#SCROLL` `#MEASURE` `#BRANCHSTART` の条件値）は切り捨てない（次郎でも 3 桁に限られない）
    - 確認: `BPM:150.0009` `OFFSET:-0.0016` `#BPMCHANGE 133.33339` `#DELAY 0.0016` `#MEASURE 3.0001/4` の譜面で、OFFSET は -0.001・DELAY は 0.001 として、ほかはそのままの値で計算され、小節線の時刻が手計算と一致した。オフのときの解析結果は前と同じ
  - `TaikojiroEnvironmentFlag` では、太鼓さん次郎が**時刻も秒の小数点以下 3 桁（1ms）までしか持てない**ことも再現する（`TjaChartParser::QuantizeJiroTimes`。解析の終わりに行う）
    - 小節（小節の途中に BPMCHANGE があればそこで区切ったかたまり）の i 文字目（0 から）のノーツは、かたまりの頭から **floor(小節の時間 × (i / N))** ms に置く（N は小節の文字数。`JiroDelay::chunkSlots` で文字を数え、切り捨てる 1ms 未満をノーツごとに覚えておく）。切り捨ては 1 個ずつなので、後ろのノーツほどずれがたまることは無い（「切り捨てた間隔 × 何個目か」だと、小節の終わりから次の小節の頭までだけ間隔が広がって見える）。間隔が 1ms 未満の小節では、いくつかのノーツが同じ時刻に重なる。かたまりの頭（＝次の小節の位置）は切り捨ての影響を受けず、BPMCHANGE によるズレのとおりに決まる
    - その上で、ノーツ・小節線・分岐の時刻を**曲の頭からの 1ms 単位**に 0 の方へ切り捨てる。原点は曲が鳴り始める時刻（`BlankTime`。演奏者の補正の `SongOffset` の分も除く）で、OFFSET はこの原点に対する値なので、次郎と同じ時刻の数え方になる。切り捨ては時刻ごとに 1 回で、切り捨てた時刻を積み上げることはしない（積み上げると記事の値からずれる）
    - 次のノーツまでの間隔（`RelaTime`。BMSCROLL/HBSCROLL の位置に使う）は、前後のノーツの時刻を動かした差だけ直すので、時刻とのつながりは崩れない（分岐の切り替わりや DELAY のところも元のずれ方を保つ）
    - 確認: BPM140 の 16 分（間隔 107.14ms）は 107ms と 108ms の間隔になり、小節の最後のノーツから次の小節の頭（1726ms。切り捨て前 1726.59ms）までも 107ms。`#MEASURE 1/1000`（1.7ms）の 4 個は 0・0・0・1ms、BPM240 の `#MEASURE 1/1000`（1ms）の 4 個は同じ時刻に重なり、`#MEASURE 3/1000`（5.1ms）は 0・1・2・3ms になった。小節の途中の BPMCHANGE・分岐・DELAY を含む譜面でも、すべてのノーツの時刻が曲の頭からの整数 ms になり、時刻と間隔のつながりも崩れない。記事の例は 8724ms のまま。`x64/Debug/Songs` の全 .tja でも同じことを確かめ、オフのときの解析結果は前と同じ
  - `TaikojiroEnvironmentFlag` では、BMSCROLL/HBSCROLL の位置も太鼓さん次郎と同じく**区間ごとに画素単位で切り捨てて積み上げる**（`Chart/JiroEnvironment.h`、`TjaChartParser::MeasureJiroScrollSegments`、`NoteTimeline::RebuildBmPositions`、`PlayField::NoteOffsets`）。太鼓さん次郎は論理画面（幅 512px。1 小節 = 420px）の上で、BPMCHANGE で区切った区間ごとに長さ（区間の時間 ms × BPM × 420 / 240000 × そのノーツのスクロール）を 0 の方へ切り捨てて足していく。譜面はこのずれが溜まった状態で作られているので、切り捨てないと逆走式ダミーなどの位置がずれる
    - 区間の途中（最後の区切りからノーツまで、今いる区間の進んだ分）は切り捨てない。区切りは BPMCHANGE（同じ BPM への変更も区切りになる）。負の長さの区間は 0 の方へ（-0.105px → 0px）。逆走の往復（+BPM で進んで -BPM で戻る）は、行きも帰りも正の長さとして足す。スクロールは区間のものではなく、位置を求めるノーツ自身のものを区間ごとに掛けてから切り捨てる
    - 位置の作り直し（判定枠からの距離 `NoteMotion::position`。毎フレーム）を `PlayingRenderer` から `NoteTimeline::RebuildBmPositions` に移し、その中で「通過したノーツ（積み上げの起点）からノーツまでの間にある区切りで終わる区間の切り捨てのずれ」を求める。ずれはノーツのスクロールで変わるので、使ったスクロールの値ごとに区切りごとのずれの累積を作っておき、差を引くだけにしている（BPMCHANGE 6431 個の譜面でも数万個の数値）
    - 確かめ方: 太鼓さん次郎 Ver.2.92 を実際に動かし、区間の数・長さ・スクロールを変えた検証用の譜面でノーツの間隔を測った（1/48 小節 8.75px × 24 区間: 区切りが BPMCHANGE なら 297px = 105 + 24 × 8、区切りが無ければ 315px のまま。極小の小節 100 個: 135px。1 小節の中の 7・13 文字目: 61・113px。BPM100 の 1/7 小節（342ms）: 59.85px → 59px。負の区間: 0px。スクロール 2・1.3: 区間ごとに 17.22 → 17px・11.19 → 11px。途中の区間だけスクロール 2: 影響なし）
    - **正の `#DELAY` は停止**（`JiroEnvironment::ScrollDelay` / `StopTime`）：BMSCROLL/HBSCROLL では、正の DELAY は距離にも区間の長さにも入らず、DELAY を持つノーツ（DELAY の直前のノーツ）が判定枠を過ぎてから DELAY の間、後ろのノーツが止まる（`NoteTimeline::RebuildBmPositions` で鎖の起点の時刻を今の時刻に合わせる）。負の DELAY は今までどおり距離に入る。DELAY は区間の区切りにはならない
      - 確かめた方法: 1/8 小節おきのノーツの間に DELAY 0.25 → 間隔は 52.5px のまま、DELAY -0.1 → 31.5px。47ms × 2 の区間 12 個の真ん中に DELAY +0.01 → 333px、-0.01 → 309px（太鼓さん次郎と一致）
    - **譜面分岐の時間の並びは 1 本だけ**（`Chart/JiroBranchTimeline.h`。171 回目）：次郎は、小節の頭・BPM・`#DELAY` を `#BRANCHSTART` の後で最初に書いた段の 1 本だけ持つ。後の段の `#BPMCHANGE`・`#DELAY` は効かず、`#MEASURE` は最初の段の同じ小節に同じ拍子があるときだけ、文字を置く間隔に効く。分岐の後は最初の段の終わりから続く。`#SCROLL` は段ごとに別々に進み、分岐の後も流れている段の値が続く（`JiroLaneScroll`・`ChartData::ScrollOf`。描く候補は `NoteCuller` がいちばん遅い段で決める）。段で命令か小節の数が違うか、小節の途中に `#DELAY` がある分岐だけで使う（ほかは段ごとに読んでも同じ）
      - 確かめた方法: 段ごとに命令・小節の数・書く順を変えた譜面 40 個余りの、次郎 Ver.2.92 の画面の音符の位置を測った。直していない違い: 拍子を一部の段だけに書くと、次郎は文字を置く間隔の拍子も段ごとに持ち、分岐の後まで続ける。同じ段を 2 回書いて別の `#SCROLL` を付けると、次郎では後に書いた方が両方に効く
    - **命令の行の文字数の制限**：太鼓さん次郎は `#BPMCHANGE`・`#MEASURE` の行を先頭の 18 文字まで（`#DELAY` は 16 文字まで）しか読まない（`#MEASURE -2/2000000`（19 文字）は `-2/200000` として効く。`JiroEnvironment::CommandLineChars`・`DelayLineChars`）。引数の先頭の数を読み、数の後ろは見ない・読めなければ無視する。次郎で作った譜面は、この読み方で見え方を合わせてあるので再現する
    - 確認: 逆走式ダミーのあるギミック譜面で、譜面の後ろにある逆走式ダミーの位置を太鼓さん次郎と比べた（0.25 倍速で録画し、同じ譜面時刻のコマで比べた。太鼓さん次郎はノーツを判定より約 14ms 遅れて描くので、その分ずらして比べた）。前半（250 コマ）は二乗平均で 0.8 論理 px、後半の判定枠から広がっていくノーツ（スクロール 426〜1707 なので距離の誤差が数百倍になる）は 6 個のうち 4 個が 2 論理 px 以内、2 個が約 7 論理 px 左。DELAY の扱いを直す前は、後半のノーツは 1700〜7000 論理 px 右（画面の外）にあった。オフのときは前と同じ
  - **HBSCROLL の逆走式ダミーの表示がたまに崩れていた**のを直した。BMSCROLL/HBSCROLL のノーツの位置は「通過したら自分の BPM で流れる」・「逆走区間の前に戻ってくるノーツを先に出す」・今の BPM で決まるが、これらはゲーム処理の時刻で、位置は描画の時刻で決めていた（旧実装も同じ）。逆走式ダミーのように BPM が極端（60000 BPM など）だと 1ms の違いで位置が何小節分も変わるので、2 つの時刻が少しずれたフレームではノーツがとんでもない位置に描かれていた。これらは位置にしか効かないので、描画の時刻で時刻の順に決めるようにした（`NoteTimeline::UpdateBmScroll`。今の BPM・HiSpeed・歌詞も描画の時刻）。判定・成績は変わらない。179 回目に、.tja のノーツが持っていた 2 つの印（`BMFlag`・`BpmSpawnFlag`）を無くし、過ぎたかは時刻で、戻ってくるノーツは範囲（`returning_`）で持つようにした（止めて見る画面だけ別の決まりだったのも、演奏と同じになった）
    - 確認: `x64/Debug/Songs/gimmicks` の HBSCROLL の 13 譜面で、ゲーム処理の時刻を描画の時刻から ±3ms ずらしながら 1 フレームずつ位置を求めて、ずらさない場合と比べた。修正前は 1 曲あたり 2～30 フレームでノーツが最大 2000 小節分ずれた位置に描かれていたが、修正後はすべての譜面で 0 フレームになった。ゲーム処理の間隔を 0.2ms ごととランダム（0.5～17ms）にして比べても、表示の状態は変わらないことも確かめた（処理の順番による違いは無い）
- **分割画像の隣のコマの画素が混ざっていた**のを直した（`TextureSheet::Load`）。スキンの分割画像（ノーツ・数字・爆発など）は `LoadDivGraph` で読んでいたので、各コマが 1 枚のテクスチャに隙間なく並んだ一部になっていた。バイリニア（`DX_DRAWMODE_BILINEAR`）で拡大縮小・小数座標・連打の胴体の引き伸ばしをすると、コマの縁の画素を補間するときに隣のコマの画素まで読んでしまい、ノーツの縁に隣のコマの色が混ざっていた（旧実装も同じ）。連打を長く引き伸ばすと、混ざる範囲も「半画素 × 倍率」に広がるので、胴体の両端が数十 px にわたって半透明になっていた
  - 2 コマ以上の画像は、**コマの周りに 2px の余白を付けて並べ直した画像**（`TextureSheet::atlas`。`MakeScreen`）を作り、各コマをその一部（`DerivationGraph`）にする。余白にはコマの縁の列・行（四隅は角の画素）を引き伸ばして描くので、補間で縁の外側を読んでも、1 枚だけの画像を描いたときと同じ縁になる。余白は描く範囲には入らない（各コマの大きさ・位置は今までどおり）。補間で読むのは縁の外側 1 画素までなので 2px で足りる（DxLib の 2D の描画はミップマップを使わない）。各コマは 1 枚のテクスチャを共有するので、続けて描くと DxLib がまとめて描ける（コマごとに別の画像にするより速い）。1 コマの画像は今までどおりファイルから読む
  - 並べ直す画像には、元の画像を `LoadGraph` で読んで `DrawRectGraph` / `DrawRectExtendGraph` で描く。描くときは `DX_BLENDMODE_SRCCOLOR`（アルファも含めて元の値で上書き。`NOBLEND` でもアルファ付きの画像はアルファブレンドになり、半透明の画素の色とアルファが 2 乗されてしまう）・補間なし・アルファテストなし（透明な画素の色もそのまま）。透過色の扱いは `LoadGraph` のとおりで `LoadDivGraph` と同じ
  - `MakeScreen` の画像はデバイスロスト（フルスクリーンとの切り替え・GPU のリセットなど）で中身が消えるので、**`GraphRestorer`**（`Dx/GraphRestorer`）に描き直す手順を登録する。DxLib の `SetRestoreGraphCallback` は引数の無い関数を 1 つしか登録できないので、手順を `GraphRestorer` に集め、1 つの関数からすべて呼ぶ。登録は `GraphRestorer::Registration`（破棄すると登録が外れる。描き直す画像と一緒に持ち、画像より後に宣言する）。呼ぶ順番は登録した順（`std::map` に番号で持つ。読み込み画面の回転する連打ノーツはノーツの各コマを使って描くので、コマの後に描き直す必要がある）。描き直す手順はゲームの描画の途中で呼ばれるので、描画の設定（描画先・ブレンド・補間・明るさ・アルファテスト）は `DrawSettingsScope` で覚えて戻す
  - 復元の関数から `GraphRestorer` へは、DxLib のメインウィンドウのプロパティ（`SetPropW` / `GetPropW`）に持たせたアドレスでたどる。静的変数・グローバル変数は使わないが、実質的にはメインウィンドウに結び付いた共有の状態（ウィンドウ 1 つにつき `GraphRestorer` は 1 つ）。`GameContext::graphs` が持ち、`DxLib_Init` の後に `Install`、破棄するときに外す。読み込み画面の回転する連打ノーツ（`ChartLoadScene::spinner_`。`MakeScreen` に 1 回描いて使い回す）も登録して描き直す
  - スキンを読む前に描画先を裏画面にする（`Application::Initialize`）。`DxLib_Init` 直後の描画先は表画面で、表画面から描画先を切り替えると画面の更新を待つため、並べ直す画像 1 枚ごとに 5～7ms かかっていた
  - 確認: 各コマを別々の不透明な単色にした note.png のスキンで、同じ場面を可逆圧縮で書き出して比べた。`LoadDivGraph` ではノーツの縁の 1 列が隣のコマの色と混ざっていた（例: 黄のコマの縁が黄 51%・紫 49%）が、修正後は 609 画素すべてがそのコマの色だけになった。Default スキンの分割画像 20 枚を並べ直した画像は、コマは元の画像と、余白はコマの縁の画素と RGBA まですべて一致した。全体を別の色で塗りつぶしてから描き直すと、すべての画素が元に戻り、描画の設定も呼ぶ前に戻った。`#SCROLL 12` の 2 小節の連打で、修正前は胴体の尻尾側の端が約 45px にわたって半透明（背景が透ける）だったが、修正後は不透明になった。Default スキンの分割画像の読み込みは `LoadDivGraph` 77ms に対して 91ms。本物のデバイスロスト（フルスクリーンとの切り替え）は画面の解像度が変わるので試していない（`SetGraphMode` で画面を作り直すと `MakeScreen` の中身は消えるが、DxLib は復元の関数を呼ばなかった。既定では画面モードの変更でグラフィックスの仕組みごと作り直す〈`SetChangeScreenModeGraphicsSystemResetFlag`〉ため、デバイスロストとは別の扱いらしい。このゲームは起動後に画面モードを変えない）
- **連打の尻尾の手前に 0～1px の筋（隙間のような線）が見えていた**のを直した（`NoteRenderer::DrawRoll`、読み込み画面の回転する連打ノーツも同じ）。尻尾の画像は平らな辺のすぐ外側にアンチエイリアスの半透明の画素（アルファ 1・5 の黒）があり、胴体の後に尻尾を描いていたので、それが胴体の上に乗って 1 列だけ約 2% 暗くなっていた。描く順番を尻尾 → 胴体 → 頭にした（胴体は尻尾の中心より 2px 先まで伸びているので、尻尾の平らな辺の縁は胴体の下に隠れる）
  - 確認: 連打の尻尾のつなぎ目の列が、修正前は周りより暗かった（255 → 250）が、修正後は周りと同じになった
- **風船に重なった小節線**：風船を叩いている間（判定枠に留まっている間）も、小節線はそのノーツ本来の位置を流れていく
- **デバッグ表示**：タイトル画面のスキン情報と、FPS・TPS の表示を、デバッグ表示（`DebugScreen`）のときだけ右上に出すようにした。185 回目から、TPS（`Proc` の回数 ÷ 時間。高速入力では、描く直前の眠らない 1ms に回した分がほとんどだった）の代わりに、1 フレームに回せた回数・眠らずに回し続けたときの 1 秒の回数・いちばん時間のかかった 1 回を出す（`Core/SceneState.h` の `LoopMeter`。直近 1 秒の値で、イベントを読むところから `Proc` の終わりまでを測る。眠る時間と描く時間は入れない）
- **文字入力の Esc**：入力欄を Esc で取り消せるようにした（`MakeKeyInput` の CancelValidFlag を有効にした）
- **TJA → TMG 変換**（`TjaToTmgConverter`）を作り直した。旧 C# 版 `Main.cs` が .tja の追加命令をどう読んでいたかをそのまま再現する:
  - 引数は「命令名の後の空白 1 つを除いて ' ' で区切る（空の要素も残す）」「数値に読めなければ 0」（C# の `float.TryParse` と同じ）
  - `#SCROLL` の複素数・極座標は旧版と同じ計算で実部・虚部にしてから `#SCROLL(実部, 虚部)` にする
  - `#GRADATION start 秒 type1 type2` → 変化前の命令 → `#GRADATION end` → 変化後の命令 → ノーツ を、次のノーツの時刻の「秒」前から変化する `#GRADATION(Set, …)` `#SCROLL(前~後)` … `#GRADATION(Start)` にする。start 側で設定していない種類の命令は end 側でも普通に設定される（旧版と同じ）。`#GRADATION init` は `#GRADATION(End)` に加えて、旧版どおり変化前の値に戻す命令を足す
  - 譜面分岐で旧版が戻さなかった値（JUDGEDELAY・SIZE・COLOR・ANGLE）は、`#E`/`#M` の後に前の分岐の終わりの値を設定する命令を足す
  - `#JPOSSCROLL` の向き（0 以外は右）、`#SUDDEN`（出現時間 0 のときだけ無効）、`default` の大文字小文字を旧版に合わせた。`#ROTATE` は .tmg に無いのでコメントにする
  - 旧変換の不具合（`#GRADATION end` の後の値が揃わないと以降の行を全部消していた、start と end の間の他の命令を消していた、`1+i` のように虚部の数字が無いと変換後に読めなかった など）は作り直しで無くなった
  - 旧版の `#DELAY (秒)` 形式（時刻を壊すだけだった）は無視する。`#LYRIC` の `,` は、そのまま歌詞になる（.tmg の `#LYRIC` は、括弧の中を全部歌詞として読む。`ChartSyntax::WholeArgument`。179 回目）
  - **昔の TMG の命令の無い .tja**（179 回目。`PlainTjaConverter`。譜面エディターの「.tja を .tmg に変換...」だけが使う）：旧版ではなく、今の .tja と同じ動きになるように書き換える。引数は `TjaChartParser` と同じ読み方をし、書いてある桁のまま残す。.tja と .tmg で決まりの違う所（`#BRANCHEND` の無い分岐・分岐の後の小節線）には命令を足し、.tja で読まない命令はコメントにする。手元の .tja 1,109 本（2,925 コース）を変換して読み比べ、違ったのは 5 コースだけだった（`#BRANCHSTART` の後の `#N` を書き忘れた 2 本と、見えない印だけが違う 2 本）
- **内部の時刻を ms から秒にした**（上の「方針」を参照）。.tmgreplay は版 2（時刻が秒）で書き、版 1（時刻が ms）も読める。デバッグ表示の処理時間・曲のずれは ms のまま表示する
  - 確認: ギミックの多い 4 譜面（太鼓さん次郎の再現のものを含む）をオート演奏で可逆圧縮の動画に書き出し、ms のときの動画とコマごとに比べた。ノーツの位置は同じで、違いはオート演奏が叩く瞬間が 1 ティック（0.5ms）前後することによる演出のずれだけ（ノーツの時刻が書き出しのコマの時刻とちょうど同じとき、ms では等しく、秒では 2 進の丸めでわずかに前になる）。最終成績は 3 譜面で同じ。版 1 の演奏データ（281 打）を書き出すと演奏と同じ成績になった
  - 1 譜面だけ最終成績が変わった（620 → 617 コンボ）。この譜面は `#MEASURE 1/99999999999999`（約 2e-14 秒）のような極小の差でノーツの順番を決めつつ、`#DELAY -200000` で時刻が一度 -20 万秒まで振れるため、その間の double の精度（約 3e-11 秒）より細かい差は ms でも秒でも丸め誤差になり、同じ時刻のノーツの前後が入れ替わる。ms のときの結果もたまたまのもの。分岐の確定を時刻で区切る今の方式は大次郎（群ごとに確定する）とも違うので、大次郎の環境の再現で扱う（第 8 段階: .tja の時刻を補償つきの和にし、大次郎モードでは選んだ分岐の音符を後の分岐で消さないようにして、参考動画と同じ 620 コンボになった）

**第 6 段階で変えた点**

- **DxLib をやめ、Windows でも SDL2 の互換レイヤー（`dxsdl/`）を使う**（第 7 段階で、SDL3 を直接包んだ `src/Sdl/` に置き換えた）。ミドルウェアを OS ごとに分けないため。ビルドは CMake に一本化し、`TaikoManyGimmicks.Refactored.vcxproj`（.filters / .user）と `packages.config` を削除して、`TaikoManyGimmicks.slnx` からも外した（元の版の vcxproj と DxLib の NuGet パッケージはそのまま）。32 bit（Win32）の構成は用意していない
- **設定を config.json の 1 つにまとめた**（`Config/SettingsFile`。nlohmann::json で読み書きする）。`"Config"` が旧 config.ini、`"KeyConfig"` が旧 keyconfig.ini の内容（打面のキーは 16 個までの配列 (割り当てた分だけ。設定画面の ＋ で足し、外すと詰める)、ショートカットは数）。項目の名前・検証・既定値は今までと同じで、書き出す並びも同じ。// と /* */ のコメントを書ける。真偽値・数は JSON の型で書くが、読むときは文字列（`"30"` など）も受け付ける
  - config.json が無ければ、旧 config.ini と keyconfig.ini を読んで（あれば）config.json を作る。旧ファイルは消さない
  - config.json が JSON として読めなければ、既定の設定で起動してメッセージを出し、ファイルは書き換えない（第 7 段階で変更: 読める所まで読み、上書きする前に `config.json.bak` へ写しを残す。B-08）
- **`TaikojiroEnvironmentFlag` を `EnvironmentMode` にした**（`GameEnvironment`: `None` / `Taikojiro` / `Taikodaijiro` / `TJAPlayer`。1 つだけ選ぶ。既定は `None`）。`Taikojiro` は今までの `TaikojiroEnvironmentFlag = true` と同じ動き、`None` は `false` と同じ動き。`Taikodaijiro` と `TJAPlayer` の再現はまだ無く、今は `None` と同じ動き（環境ごとの動きは `config.Reproduces(GameEnvironment::…)` で分ける）。旧 config.ini の `TaikojiroEnvironmentFlag` と、旧版の演奏データ（.tmgreplay の `Setting TaikojiroEnvironmentFlag=…`）は読み替える
- **譜面の数式を `../math_expr_jit_cpp`（math_expr）のインタプリタで評価する**（`Util/Formula`）。書き方は今までと同じにするため、math_expr に次を足した: `%`・`^`（`operator%` / `operator^` の名前で登録した関数を呼ぶ）、単項の `+`（符号の連続は再帰せずに数える）、`Math.sin` のようなドットを含む名前、`+ - * /` を登録した関数で置き換える仕組み（`operator+` など。登録が無ければ今までどおり組み込みの計算で、JIT もそのまま）。Formula は、今までと同じ名前の関数・定数と、途中の値が数でない（無限大・NaN）か 0 で割ったらエラーにする演算子を登録する。math_expr の階乗（`x!`）は今までの書き方に無いので使えないようにしている
  - 確認: 旧 Formula と新しい Formula に、手で選んだ式と、乱数で作った 100 万個の式（関数・定数・演算子・符号・括弧の組み合わせ）を与え、値（ビット単位）とエラーになるかどうかが全部一致した

**第 7 段階で変えた点**（2026-11-17）

- **SDL3 を直接包んだ `src/Sdl/` に移した**（上の「ビルドと SDL3 のラッパー」）。`dxsdl/`（DxLib の互換レイヤー）と `src/Dx/`（DxLib のハンドルの持ち主クラス・`GraphRestorer`）は削除し、`TextureSheet` は `Render/` に移した。描画は SDL_GPU（Direct3D 12 / Vulkan）、時刻は `std::chrono`
- **設定画面を作り直した**（`Scenes/ConfigScene`。165 回目で、見た目を UI の文書 `src/Ui/config.rml`・`config.rcss` に移した。`ConfigScene` が出すもの（`BuildModel`）と操作を決め、`ConfigView` が文書に渡す・当たり判定（要素の `part`・`index`・`sub` 属性）・一覧の送り・候補の窓の位置・文字の欄を受け持つ。キーボードはゲームの `KeyboardInput` で見て、RmlUi にはマウスの乗った見た目・一覧の右の棒・文字の欄だけを任せる）。設定の定義は `GameConfig::Settings()` の 1 つの表にまとめ、設定画面と「/」コマンドの両方がそれを使う（`App/SettingActions`）。ページはゲーム・判定・音・表示・スキン・録画・その他・キー・ショートカット（譜面エディターの設定 EditorFont・EditorFontSize は出さない。エディターのプリファレンスと「/」コマンドで変える）。変えた値はすぐ反映して config.json に保存する。**譜面のフォルダ（SongFolders）**は ▼ のプルダウンで、足してあるフォルダを外し（無いフォルダには「(ありません)」）、「＋ フォルダを選んで足す…」で OS のフォルダを選ぶ窓から足し（ゲームのフォルダの中なら相対パスで。`sys::PickFolder`）、「↻ 曲の一覧を読み直す」も選べる。曲の一覧は、設定画面にいる間は読み直さず、閉じるときに 1 回読み直す。プルダウンは ↑↓・Enter で選び、ホイールで一覧を回す（回しても、選んでいる行の所へ引き戻さない。回した後はマウスの下の行を選び、選んでいる行が外に出たら見えている端の行に移す。`ConfigScene::UpdateDropdown`）。一覧の送り（ホイール・↑↓ など）はなめらかに動き（出している位置を送った位置へ寄せる。当たり判定も同じ位置）、上・下にまだ項目があるときは、その端をぼかし、背景には奥ほどゆっくり動く輪の模様（ページ・一覧の送り・マウスに合わせて動く。行・左の欄は少し透かす）。キーのページの打面の名前（左ドンなど）も訳す。叩いたノーツを飛ばして見せるかは、スキンの要素（`flying_notes`・`soul_explosion`）を設定「隠すスキンの要素」で隠して決める（旧スキンの `SKIN_PLAYING_HITNOTE` の `displayflag`。スキンに書いてあっても読まない。111 回目までは設定 HitNoteDisplay）。**飛ばすノーツの数**は、同梱のスキンの設定 `hit_note_limit`（既定 128。111 回目までは設定 HitNoteLimit。config.json に残っていても知らせずに読み飛ばす）：同時に飛んでいるノーツの数の上限（Lua は `settings.hit_note_limit`、C++ の要素は `tmg::Setting`）。旧版は叩いた演出を 128 個の輪の置き場に入れ、あふれたら古いものから上書きしていた（`HitNoteLimiter`）が、Lua のスキンにしたときに上限が無くなっていた。Default スキンは、旧版と同じくリングバッファのように、いっぱいなら一番古いものを上書きする（`Elements/hits.lua` の `add` の `limit`。入れ物は両端だけで足し・捨て、詰め直さない）。魂ではじける演出（`soul_explosion.lua`）は、飛んでいるものを flying_notes.lua と同じ入れ物（同じ上限）で自分でも持ち、上書きされずに飛び終えた（魂に着いた）ものだけをはじけさせる（終わったときの関数で、はじけるものの入れ物へ移す）
- **ショートカットキーを設定できるようにした**（KeyConfig の `…Input`。Shift・Ctrl との組み合わせも書ける）
- **録画は映像と音声を別のスレッドで作り、最後に 1 つにまとめる**（`Record/RecordSession`）。取り消すとすぐ戻る
- **外部コマンドはシェルを通さずに起動する**（`Util/ChildProcess`。引数の配列）
- **自動更新**（`App/Updater`。115 回目）：起動したときに GitHub の最新のリリース（API の `releases/latest`）の名前の数（v1.1 → 1.1。作者はタグを日付にしているので、名前を版にする。名前に数が無ければタグ）を今の版（`Application::Version`）と比べ、新しければ画面の下に知らせる（押すと何かする知らせ。`sys::PostNotice` の action）。選んだら、この OS のパッケージ（添付ファイルの名前に windows / linux を含む .zip）を curl でダウンロードし、大きさと SHA-256（GitHub の `digest`）を照らして、ゲームが `Update/new` に展開する（`Util/ZipArchive`。Deflate は stb_image の zlib で戻す。CRC-32 を確かめ、展開先の外を指す名前・暗号化・zip64・リンクは断る。Linux の tar は zip を読めないため、OS のものは使わない）。入れ替えは終えるとき（`Application::Shutdown`。画面・音・スキンを閉じた後）：パッケージのファイルを移し、前からあったものは `Update/Previous` へ移す（移せなければ、移した分を戻す）。前の版のパッケージにだけあったファイルは、パッケージの中の一覧 `ReleaseFiles.txt` の差で片付ける（新しいパッケージに一覧が無ければ（手で作った zip）、前の一覧も片付ける）。Linux では、入れ替えたファイルに実行できる印を付け直す（前のものが実行できたなら。exe はいつも。Windows で作った zip には印が無いため。DXC も、変換で起動する前に印が無ければ付ける）。Songs・Replays・Recordings・Cache・Update・config.json・*.log には触らない。結果は `Update/result.txt` に書いて、次の起動で知らせる。パッケージは `tools/MakeRelease.py` で作る（手で作った zip でもよい。中身は直下か、1 つのフォルダの中）
- **math_expr は再帰しない作りにした**（解析・評価・破棄・JIT）。引数は 512 個まで
- **数の読み書きはロケールに依らない `Util/NumberParse`**（`std::from_chars` / `std::to_chars` を `std::string_view`・`std::string` で包んだもの。140 回目からは `atoi`・`atof`・`sscanf` も使わない）
- そのほか `bug.md` の不具合（演奏・譜面・設定・曲・スキンなど）を直した

**EnvironmentMode の再現**（2026-11-17）

- .tja を読んで演奏するときだけ効く。読み込みでは `ChartReadOptions::Reproduces(GameEnvironment::…)`（`GameEnvironment` は `Chart/GameEnvironment.h`）、演奏中は `ChartData::Environment` で分ける
- `TJAPlayer`: 虚部の向き（`TjaChartParser::Scroll`）、小節線の回転（`NoteSprite::barlineTheta`）、通過後の HB/BMSCROLL（`NoteTimeline::RebuildBmPositions`・`PlayField::NotePosition`）、JPOSSCROLL のデルタタイム（`NoteTimeline::UpdateTja`）、SUDDEN の虚部（`PlayField::NoteOffsets`）。SUDDEN の読み方は次の `OpenTaiko` と同じ
- `OpenTaiko`（139 回目。Issue #2。OpenTaiko の `CTja`・`NotesManager` の読み方にそろえた）: SUDDEN の秒が 1ms に満たない（0 など）なら「指定なし」（出現なし: 初めから見えて止まっている。停止なし: 止まらない。両方なし: やめる。負の値もそのまま使う）。停止だけ指定なしなら、その後の連打・風船の始点を見えないままにする（`SuddenFlag` 3。TJAPlayer3 の不具合を OpenTaiko も残している。連打は始点が終点まで描くので始点だけ。`TjaChartParser::Sudden`・`CommitNote`）。小節線は SUDDEN で隠れない（`PlayingRenderer`）。ここまでは `TJAPlayer` も同じ。JPOSSCROLL は、次の JPOSSCROLL が始まると、動いている途中の前のものをそこで止める（`NoteTimeline::UpdateTja`。OpenTaiko が読み込みの後に移動を切り詰めるのと同じ。時間 0 の移動は止めない）。複素数スクロールの虚部の向き・SUDDEN の縦・JPOSSCROLL を経過時間で決めるのは Default と同じ。Default と食い違う（0 の意味・小節線・連打・重なり）ので、既定は Default のまま
- どの環境でも読む .tja の書き方（139 回目）: 数の `inf`・`-inf`・`infinity`（`ChartSyntax::TjaReal`）、`#JPOSSCROLL` の距離の複素数 `a+bi`（`ChartSyntax::TjaComplex`。虚部で縦に動かす。`TJANoteData::JPOSMotionPx_y`）と向きの省略（0）。ゲームと譜面エディター（トランスフォームの読み書き・インスペクター）で同じ読み方を使う
- `Taikodaijiro`（174 回目に、決まりごとの部品へ作り直した。.tja だけ。演奏中は `ChartData::Daijiro()` で分ける）: 決まりと、それをどう確かめたかは `Chart/DaijiroEnvironment.h` の先頭にまとめてある
  - 時刻: 見えるか・叩けるか・どれが先かは、大次郎と同じ足し方をした時刻（`TJANoteData::DaijiroTime`。秒。`TjaChartParser::AdvanceDaijiroTime`）を、許す差なしで比べる。位置は、ほかの環境と同じ `AbsTime`
  - 読み込み（`TjaChartParser` の Daijiro の付いた関数）: 段に入るたびに戻すもの（`DaijiroBase`・`EnterDaijiroLane`）、要素の番号と範囲（`RecordDaijiroElements`・`ChartData::DaijiroElements`・`DaijiroRanges`。同じ分岐記号が続く所で 1 つ。分岐の外が続く所も 1 つの範囲で、いつも見える）、重なりの組（`BuildDaijiroGroups`・`DaijiroGroups`）、知らない命令の数字（`ReadDaijiroCommand`）。ゴーゴーは、音符ごとに中に書いたか（`TJANoteData::DaijiroGogo`）を読みながら付ける
  - 分岐（`Play/DaijiroBranches`。`BranchDirector` から任せる）: 分岐を決める・元の段を隠す・`#SECTION`・`#LEVELHOLD` を、起きた時刻の順に進める。叩けるかは `NoteState::branch`、見えるかは `DaijiroRangeState::kept` に書く（描くかは `ChartData::Shows`、連打・風船を叩き始められるかは `ChartData::CanRoll`）。譜面制作モードで途中から再生するときは、譜面の頭からそこまでを演奏せずに進める（`DaijiroBranches::SkipToNow`。どんな成績でも同じ段になる `#BRANCHSTART` だけ、段を切り替える）
  - ゲーム処理は、上のことが起きる時刻と、叩いている連打の終わりで区切って進める（`DaijiroBranches::NextStop`・`PlayLogic::Advance`）。ゲーム処理の間隔（FastInput・録画の fps・処理落ち）で、分岐や成績が変わらない。ほかの環境では、分岐の判定時刻だけで区切る（次の「ゲーム処理の間隔とオート」）
  - 炎（`NoteIndex::GogoNotes`・`NoteTimeline::ApplyPassedEvents`。177 回目に直した）: 叩ける段（と分岐の外）の音符・`8`・消していない小節線を時刻の順に見て、過ぎると炎の状態が変わるものだけを集める（状態は、そのノーツの `DaijiroGogo`）。炎は、描画の時刻ではなくゲーム処理の時刻で見る（段の切り替え・叩いた瞬間とそろえる）。音符はいつも、`8`（連打・風船の終わりも）は先に過ぎた音符・`8` のどれよりも後ろに書いてあるとき、小節線は先に過ぎた小節線（炎を消すものは、音符も）のどれよりも後ろに書いてあるときだけ数える。時刻の差が `DaijiroEnvironment::SameTime` より小さいものは同時とみなし、書いた順に見る（数えるもののうち、後に書いたものの状態になる）。段が決まると集め直すので、もう過ぎたものも新しい段で見直す（叩いた音符も `Type` は変わらないので、そのまま数える）
  - 描くもの（`Render/DaijiroSprites`・`PlayingRenderer::PlanDaijiroNotes`）: 要素ごとの「出る時刻」「消える時刻」から、組の絵と位置をその時刻だけで決める（コマの間隔で変わりうるのは、組に重なった音符のうち、割れた風船と手で叩いた音符が消えた時刻だけ）。叩かれた音符が消えた時刻は、その音符の時刻にする。どのノーツの位置に描くかは `DaijiroSprites::FlowOf`（叩いている間は判定枠、割れずに終わった風船・くす玉は終点の `ChartData::RollEndOf`。譜面制作モードで止めているときと、途中から再生したときは、終わりの時刻を過ぎていれば終点）。段の切り替えのアニメーションは、決めてから 1.5 コマ後に動き始める（`DaijiroEnvironment::BranchAnimationDelay`。元の段を隠す時刻は別の `LaneHideDelay`）。手前・奥は、範囲（先に書いたほうが手前）→ 音符・小節線 → 番号の順（177 回目）。音符と小節線は、いつも別々の `NoteSprite`。ほかの環境のカリング（`NoteCuller`）は通らない
  - 点数（`Chart/DaijiroScoring`）: 読み終えたときに基本点と差を決め、`PlaySession` が 1 打ごとに聞く。オートの連打の打ち方は `AutoPlayer::HitDaijiroRoll`
  - 試験の道具は TMG-harness の run/daijiro177（計算模型 `model/sim177.py`、録画なしで譜面の一覧の全部をゲームと模型で突き合わせる `modelcmp.py`）、run/daijiro174（場面を並べた譜面 `items.py`、録画と模型の比較 `cmpdraw.py`）、run/playsim（画面なしの演奏 playsim・drawsim・bsim）

### ゲーム処理の間隔とオート

オートの打数と分岐の行き先は、ゲーム処理の間隔（FastInput・録画の fps・処理落ち）で変わらないようにしてあります（`Taikodaijiro` は 174 回目、ほかの環境と .tmg は 175 回目。不可の幅（`JudgeBad`）より長く止まったときは 176 回目で、`Taikodaijiro` 以外だけ）。
- 分岐：まだ決めていない `#BRANCHSTART` の判定時刻で、1 回のゲーム処理を区切って進める（`BranchDirector::NextStop`・`PlayLogic::Advance`）。判定時刻より前に叩いた分だけで決まる。`#LEVELHOLD` も、描いたコマではなく判定時刻と比べる（`BranchDirector::HoldPassed`）
- 連打・風船（`AutoPlayer::HitRolls`）：続いているものを全部いっしょに、前の 1 打から 1 / `RollSpeed` 秒おきに叩く。次に叩く時刻は譜面の時刻で持ち、1 打は（ゲーム処理の時刻ではなく）その時刻に叩いたものとして数える。続いているものが無い間は待ち、始まったらすぐに叩くので、1 回のゲーム処理の間に始まって終わる短い連打も 1 打叩く
- 1 回のゲーム処理で 2 打以上になる分は、音と演出を出さずに数だけ数える
- 普通の音符：見逃しの判定（`NoteProgress`）はオートより先に動くので、オートの間は、オートを始めた時刻より後に不可の幅を過ぎる音符を見逃しにしない（`NoteProgress::SetAutoPlay`・`MissLine`）。どれだけ遅れても、オートが良で叩く。途中で手からオートに切り替えたときは、そこまでに不可の幅を過ぎた音符だけが不可になる。`Taikodaijiro` では、オートも遅れた音符は叩かない決まり（`AutoPlayer::TooLate`）なので、見逃しも今までどおり
- 時刻がちょうど同じときに足し算の端数で結果が変わらないように、1 マイクロ秒より近ければ同時とみなす（`AutoPlayer::SameTime`）。同時なら、分岐を決める → `#SECTION` → 叩く の順
- 新しく時刻で起きることを足すときも、「今の時刻」を起点に次の時刻を決めない（端数が積もって、間隔で結果が変わる）
- 確かめる道具：TMG-harness の run/roll175（`final.sh`。間隔を変えて画面なしで演奏し、成績・連打ごとの打数・分岐ごとの行き先を比べる。`stall.sh` は、不可の幅より長く止まったとき）

## 検証

第 7 段階:
- Linux（Ubuntu 24.04、GCC 13。描画は Vulkan（lavapipe））と Windows（MinGW-w64 GCC 13 のクロスビルドを Windows 上で実行。描画は Direct3D 12 と Vulkan の両方）でビルドし、どちらも警告・エラーなし。MSVC でのビルドはしていない
- SDL3 のラッパーの試験プログラムで、同じ絵が Linux（Vulkan）・Windows（Direct3D 12・Vulkan）で描けること（Direct3D 12 と Vulkan の画面は画素単位でほぼ一致）、音の読み込み・ストリーミング・取りやめ・読めないときの動きを確かめた
- Linux と Windows で起動し、演奏（オート）→ リザルトまで画面を保存して確かめた。新しい設定画面での操作と config.json への保存も確かめた
- 本物の ffmpeg での録画はしていない（この環境に ffmpeg が無いため。引数・流れ・取り消しは偽の ffmpeg で確かめた）

第 6 段階:
- Linux（Ubuntu 24.04、GCC 13、システムの SDL2・FreeType）と Windows（MinGW-w64 GCC 13 のクロスビルド。SDL2・FreeType は CMake が取ってきてビルド）でビルドし、どちらも警告・エラーなし。MSVC でのビルドはしていない（この環境に無いため）
- Linux（WSLg）と Windows で起動し、タイトル → 選曲 → 演奏（オート）→ リザルトまで画面を保存して確かめた。Windows では GPU で 165 fps、日本語のフォント（MS ゴシック）も出ることを確かめた
- config.json: 旧 config.ini・keyconfig.ini からの移行（`TaikojiroEnvironmentFlag` の読み替えを含む）、無効な値の無視、文字列の数、コメント、BOM、日本語の値、壊れた JSON を書き換えないこと、書き出して読み直すと同じになることを、Linux と Windows で確かめた
- `/EnvironmentMode` の Tab 補完と、変えたときに config.json に保存されることを確かめた
- math_expr: 付属のセルフテスト（JIT とインタプリタの比較 600 件）と、`%`・`^` と演算子の置き換えを JIT とインタプリタの両方で確かめた

第 2～第 4 段階（疑似マルチスレッド、/ コマンド、挙動修正、FBS 選曲画面、UTF-8 化、マウス操作、DxLib ラッパー、パーサーの作り直し、飛んでいくノーツなど）はビルドまでの確認です。実行しての動作確認はしていません。
- マニフェストが exe に埋め込まれていること（`activeCodePage` = UTF-8）は確認済み

- Debug/Release × x64/Win32 のビルドで警告・エラーなし（警告レベル 3）
- obj ファイルのシンボルを調べ、自作コード由来のグローバル変数・関数内 static・グローバル関数（`WinMain` を除く）が無いことを確認した
- 第 1 段階の時点で、元版と新版を同じキー操作で動かし、画面を比較した（タイトル → 選曲 → 難易度 → オート演奏 → デバッグ表示 → 終了）
  - TJA の実曲: 同じ画面になった（コンボ数・デバッグ表示の値も一致）
  - TMG のギミック譜面（複素数/極座標スクロール、GRADATION、SIZE/COLOR/ANGLE/ALPHA、JUDGEDELAY、DUMMY、NOTESPAWN、HISPEED、JPOSSCROLL、RESETCOMMAND、数式）: 同時刻で魂ゲージ・成績・描画が一致した
- TJA→TMG 変換は、変換処理だけを取り出したテストプログラムで、GRADATION・複素数/極座標 SCROLL・譜面分岐・JPOSSCROLL などを含む .tja を変換し、出力が旧版の解釈と一致することを確認した（ゲーム上での動作は未確認）
- 未検証: 譜面制作モード、キーコンフィグ画面での変更、譜面分岐を含む譜面
