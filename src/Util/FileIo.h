#pragma once
#include "Platform.h"

namespace tmg {

// ファイル全体の読み書き (バイト列のまま。改行も文字コードも変えない)
class FileIo {
public:
	FileIo() = delete;

	// ファイル全体を読む。開けなければ nullopt
	static std::optional<std::string> ReadFileBytes(const std::filesystem::path& path);
	// bytes を temp に書いてから target に置き換える (途中で失敗しても target を壊さない)。
	// どこで失敗しても temp は消して false を返す
	static bool WriteFileAtomic(const std::filesystem::path& target, std::string_view bytes, const std::filesystem::path& temp);
};

} // namespace tmg
