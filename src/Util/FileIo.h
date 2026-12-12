#pragma once
#include "PlatformBase.h"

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
	// あるフォルダからの相対パスとして使ってよいか (空・絶対パス・. や .. を含むもの・: を含むもの (ドライブ・NTFS のストリーム) はだめ)。
	// 外から来たパス (パッケージの中の名前など) が、そのフォルダの外を指さないように
	static bool IsSafeRelative(const std::filesystem::path& path);
};

} // namespace tmg
