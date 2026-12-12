#pragma once
#include "PlatformBase.h"

namespace tmg {

// ゲームが使う外部のプログラム (DXC・ffmpeg・yt-dlp) の場所。どれもゲームのフォルダの tools に置く
// (ゲームは起動したときに exe のフォルダへ移るので、tools は相対パスで探す)
//   - DXC (スキンのシェーダーを変換する。ゲームと一緒に配る): tools/dxc
//   - ffmpeg・yt-dlp (遊ぶ人が入れる): tools の直下に置けば、設定に場所を書かなくても使う。無ければ前と同じく PATH から探す
class ExternalTools {
public:
	static inline const std::filesystem::path Folder = L"tools";

	// tools の直下にある name (Windows は name.exe) の絶対パス。無ければ nullopt
	static std::optional<std::filesystem::path> Find(std::string_view name);
	// 設定に書いたプログラム: 名前だけ (フォルダを含まない) なら、tools の直下にあればそのパスを、無ければ名前のまま (PATH から探す) 返す。
	// パスならそのまま
	static std::string Locate(const std::string& nameOrPath);
	// DXC の実行ファイル (Linux は tools/dxc/bin/dxc。libdxcompiler.so は tools/dxc/lib から読む: dxc の RPATH が $ORIGIN/../lib)
	static std::filesystem::path Dxc();
};

} // namespace tmg
