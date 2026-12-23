#pragma once
// UI の文書 (このフォルダの .rml・.rcss) を exe に埋め込んだもの。中身は、ビルドのときに cmake/EmbedUiFiles.cmake が作る
#include "Sdl/UiView.h"

namespace tmg {

std::span<const ui::UiFile> UiFiles();

} // namespace tmg
