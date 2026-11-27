#pragma once
#include "Platform.h"

namespace tmg {

// テキストファイルの行単位読み書き (旧 ExLib の LoadFileTEXT / WriteFileTEXT)
//
// path は UTF-8。読んだ内容は Encoding::ToUtf8 で UTF-8 にそろえる (Shift-JIS などは自動変換)。
class TextFile {
public:
	TextFile() = delete;

	// 各行のコメント ("//" 以降) と前後空白を取り除いて読む
	static bool Load(std::vector<std::string>& lines, const std::string& path);
	// 何も取り除かずに読む (改行コードだけ除く)
	static bool LoadRaw(std::vector<std::string>& lines, const std::string& path);
	// UTF-8 で書く
	static bool Save(const std::vector<std::string>& lines, const std::string& path);

};

} // namespace tmg
