# UI の文書 (.rml・.rcss) の中身を、C++ のソース 1 つにする (exe に埋め込むため。CMakeLists.txt のビルドのときに動く)。
#   cmake -DFOLDER=<文書のフォルダ> -DOUTPUT=<作るソース> -P EmbedUiFiles.cmake
# 作るもの: src/Ui/UiFiles.h の UiFiles() (名前と中身の並び)
file(GLOB files "${FOLDER}/*.rml" "${FOLDER}/*.rcss")
list(SORT files)
set(arrays "")
set(entries "")
set(index 0)
foreach(file IN LISTS files)
	get_filename_component(name "${file}" NAME)
	file(READ "${file}" bytes HEX)
	string(REGEX REPLACE "([0-9a-f][0-9a-f])" "0x\\1," bytes "${bytes}")
	string(REGEX REPLACE "(................................................................................)" "\\1\n" bytes "${bytes}") # (1 行 16 バイト)
	string(APPEND arrays "constexpr unsigned char kFile${index}[] = {\n${bytes}0x00 };\n")
	string(APPEND entries "\t\t{ \"${name}\", { reinterpret_cast<const char*>(kFile${index}), sizeof(kFile${index}) - 1 } },\n")
	math(EXPR index "${index} + 1")
endforeach()
file(WRITE "${OUTPUT}"
	"// 自動で作ったファイル (cmake/EmbedUiFiles.cmake)。書き換えるのは src/Ui の文書のほう\n"
	"#include \"Ui/UiFiles.h\"\n\n"
	"namespace tmg {\nnamespace {\n\n${arrays}\n} // namespace\n\n"
	"std::span<const ui::UiFile> UiFiles() {\n\tstatic const ui::UiFile files[] = {\n${entries}\t};\n\treturn files;\n}\n\n} // namespace tmg\n")
