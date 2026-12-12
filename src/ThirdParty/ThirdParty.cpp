// 1 ファイルで完結するライブラリ (third_party/) の実装をここで 1 回だけ生成する
//   stb_image (画像) / stb_vorbis (OGG Vorbis) / dr_wav / dr_mp3 / dr_flac (音声) / cgltf (3D のモデル)
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wunused-value"
#endif

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#include "stb_image.h"

#include "stb_vorbis.c"

#define DR_WAV_IMPLEMENTATION
#include "dr_wav.h"

#define DR_MP3_IMPLEMENTATION
#include "dr_mp3.h"

#define DR_FLAC_IMPLEMENTATION
#include "dr_flac.h"

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4996) // (fopen など。ファイルは Model.cpp が渡す関数で読む)
#endif
#define CGLTF_IMPLEMENTATION
#include "cgltf.h"
#if defined(_MSC_VER)
#pragma warning(pop)
#endif

#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
