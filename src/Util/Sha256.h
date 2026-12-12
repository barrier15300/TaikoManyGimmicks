#pragma once
#include "PlatformBase.h"

namespace tmg {

// SHA-256 (FIPS 180-4)。自動更新 (App/Updater) が、ダウンロードしたパッケージを GitHub が出す値 (digest) と照らすのに使う
class Sha256 {
public:
	Sha256();

	void Update(std::span<const std::byte> data);
	// 終わりにして、値を 16 進の小文字 (64 文字) で返す (この後は Update しない)
	std::string FinishHex();

	// ファイルの中身の値 (16 進の小文字)。読めなければ nullopt
	static std::optional<std::string> OfFile(const std::filesystem::path& path);

private:
	void Block(const std::array<unsigned char, 64>& block);

	std::array<std::uint32_t, 8> state_;
	std::array<unsigned char, 64> buffer_{};
	size_t buffered_ = 0;     // buffer_ にためたバイト数
	std::uint64_t length_ = 0; // 全体のバイト数
};

} // namespace tmg
