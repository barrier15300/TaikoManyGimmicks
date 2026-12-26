#pragma once
#include "PlatformBase.h"
#include <cstdio>

namespace tmg {

// ファイル全体の読み書き (バイト列のまま。改行も文字コードも変えない)
class FileIo {
public:
	FileIo() = delete;

	class Closer {
	public:
		void operator()(std::FILE* file) const { std::fclose(file); }
	};
	using File = std::unique_ptr<std::FILE, Closer>;
	// 読むために開く (開けなければ空)。大きなかたまりで読む用に、緩衝は付けない
	// (std::ifstream は、大きく読んでも 4 KB ずつになり、100 MB を超える譜面では 4 倍遅い)
	static File OpenRead(const std::filesystem::path& path);
	// ファイル全体を読む。読めなければ nullopt
	static std::optional<std::string> ReadFileBytes(const std::filesystem::path& path);
	// 書き換わったかを見分ける印 (大きさと更新時刻)
	class Stamp {
	public:
		std::uintmax_t size = 0;
		std::filesystem::file_time_type time;
		bool operator==(const Stamp&) const = default;
	};
	// 無い・調べられないファイルは nullopt
	static std::optional<Stamp> StampOf(const std::filesystem::path& path);
	// bytes を temp に書いてから target に置き換える (途中で失敗しても target を壊さない)。
	// どこで失敗しても temp は消して false を返す
	static bool WriteFileAtomic(const std::filesystem::path& target, std::string_view bytes, const std::filesystem::path& temp);
	// あるフォルダからの相対パスとして使ってよいか (空・絶対パス・. や .. を含むもの・: を含むもの (ドライブ・NTFS のストリーム) はだめ)。
	// 外から来たパス (パッケージの中の名前など) が、そのフォルダの外を指さないように
	static bool IsSafeRelative(const std::filesystem::path& path);
};

} // namespace tmg
