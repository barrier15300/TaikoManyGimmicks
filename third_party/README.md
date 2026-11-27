# third_party

1 ファイルで完結するライブラリを、そのまま入れています。
stb・dr_libs の実装は `src/Sdl/ThirdParty.cpp` で 1 回だけ生成します。

| ファイル | 版 | 用途 | 入手元 | ライセンス |
|---|---|---|---|---|
| nlohmann/json.hpp, nlohmann/json_fwd.hpp | v3.11.3 | 設定ファイル (config.json) | https://github.com/nlohmann/json | MIT |
| stb_image.h | v2.32 | 画像 (PNG / JPEG / BMP など) | https://github.com/nothings/stb | パブリックドメイン または MIT |
| stb_vorbis.c | v1.24 | OGG Vorbis | https://github.com/nothings/stb | パブリックドメイン または MIT |
| dr_wav.h | v0.14.7 | WAV | https://github.com/mackron/dr_libs | パブリックドメイン または MIT-0 |
| dr_mp3.h | v0.7.5 | MP3 | https://github.com/mackron/dr_libs | パブリックドメイン または MIT-0 |
| dr_flac.h | v0.13.5 | FLAC | https://github.com/mackron/dr_libs | パブリックドメイン または MIT-0 |

ライセンスの全文は各ファイルの先頭か末尾にあります。

SDL3 (3.4.20) と FreeType (2.13.3) はここには入れていません。SDL3 は CMake (FetchContent) がビルドのときに取ってきます。FreeType は Windows では取ってきて、Linux ではシステムのものを使います (`CMakeLists.txt`)。
