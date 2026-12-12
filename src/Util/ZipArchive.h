#pragma once
#include "PlatformBase.h"

namespace tmg {

// zip を展開する。自動更新 (App/Updater) が、ダウンロードしたパッケージ (GitHub の Releases の添付ファイル) に使う。
// OS のもの (tar など) に頼らないのは、Linux の tar が zip を読めないため。Deflate の展開は stb_image の zlib を使う
//
// 読めるもの: 格納 (方式 0)・Deflate (方式 8)。中身ごとに CRC-32 を確かめる。
// 断るもの (false): 暗号化・zip64・リンク・名前に .. や絶対パスがあるもの (展開先の外を指すもの)・名前の文字コードが UTF-8 でないもの。
// 名前の区切りは / と \ のどちらでもよい (Windows の古い作り方の zip は \)
class ZipArchive {
public:
	ZipArchive() = delete;

	// zip の中身を folder の中へ展開する (folder は作る。同じ名前のファイルは上書きする)。
	// できなければ false (error に理由。どのファイルかも)。cancel が true になったら、途中で止めて false。
	// Linux: Unix で作った zip が実行できる印 (x) を付けているファイルは、実行できるようにする
	static bool Extract(const std::filesystem::path& zip, const std::filesystem::path& folder, std::string& error,
		const std::atomic<bool>* cancel = nullptr);

	// CRC-32 (zip・PNG のもの)。crc に前の部分の値を渡すと続けて計算する
	static std::uint32_t Crc32(std::span<const std::byte> data, std::uint32_t crc = 0);
};

} // namespace tmg
