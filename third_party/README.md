# third_party

1 ファイルで完結するライブラリを、そのまま入れています。
stb・dr_libs・cgltf の実装は `src/ThirdParty/ThirdParty.cpp`（CMake の `tmg_thirdparty`） で 1 回だけ生成します。
ufbx は C のソース（`ufbx/ufbx.c`）を、CMake で静的ライブラリ（`tmg_ufbx`）にします。
sol2 はヘッダーだけで、CMake の `tmg_sol2`（インクルードの場所と設定）を通して使います。

| ファイル | 版 | 用途 | 入手元 | ライセンス |
|---|---|---|---|---|
| nlohmann/json.hpp, nlohmann/json_fwd.hpp | v3.11.3 | 設定ファイル (config.json) | https://github.com/nlohmann/json | MIT |
| stb_image.h | v2.32 | 画像 (PNG / JPEG / BMP など) | https://github.com/nothings/stb | パブリックドメイン または MIT |
| stb_vorbis.c | v1.24 | OGG Vorbis | https://github.com/nothings/stb | パブリックドメイン または MIT |
| dr_wav.h | v0.14.7 | WAV | https://github.com/mackron/dr_libs | パブリックドメイン または MIT-0 |
| dr_mp3.h | v0.7.5 | MP3 | https://github.com/mackron/dr_libs | パブリックドメイン または MIT-0 |
| dr_flac.h | v0.13.5 | FLAC | https://github.com/mackron/dr_libs | パブリックドメイン または MIT-0 |
| cgltf.h | v1.15 | 3D のモデル (glTF 2.0: .glb / .gltf) | https://github.com/jkuhlmann/cgltf | MIT |
| ufbx/ufbx.h, ufbx/ufbx.c | v0.24.0 | 3D のモデル (FBX: .fbx) | https://github.com/ufbx/ufbx | MIT または パブリックドメイン (Unlicense) |
| sol2/sol/ (ヘッダー) | v3.5.0 | Lua とのつなぎ (`Script/ScriptApi.cpp`) | https://github.com/ThePhD/sol2 | MIT |

ライセンスの全文は各ファイルの先頭か末尾にあります（ufbx は `ufbx/LICENSE`、sol2 は `sol2/LICENSE.txt`）。

`ImGuiColorTextEdit/LICENSE` はライセンスの文だけです。譜面エディターのテキスト欄（`src/Gui/TextEditor`）は、ImGuiColorTextEdit（BalazsJako。https://github.com/BalazsJako/ImGuiColorTextEdit 。MIT）を元に書き直したものなので、残しています（ライブラリそのものは使っていません）。

SDL3 (3.4.20)・FreeType (2.13.3)・RmlUi (6.3。設定画面と譜面エディターの見た目・文字の入力。MIT) などはここには入れていません。SDL3・RmlUi などは CMake (FetchContent) が初めてのビルドのときに取ってきます。FreeType は Windows では取ってきて、Linux ではシステムのものを使います (`CMakeLists.txt`)。
