#pragma once
#include "Platform.h"
#include "Chart/ChartTypes.h"

namespace tmg {

// 譜面エディター: 譜面の文を、#INCLUDE を展開した行の並びにしたもの (譜面を読むときと同じ並び。小節線の SourceLine はこの行)。
// 行ごとに、元のファイルとその行を覚えておく。ノーツエディター・トランスフォームは、この並びで書き換えて (Split で) ファイルごとの文に戻す。
// 取り込みが無ければ、行はファイルの行そのもの
class ChartLines {
public:
	std::vector<std::string> lines;  // 展開した行
	std::vector<int> files;          // 行ごとの元のファイル (paths の番号。0 は譜面のファイル)
	std::vector<int> fileLines;      // 行ごとの元のファイルの行 (0 から)
	std::vector<std::string> paths;  // 読んだファイル (0 は譜面のファイル)
	std::vector<std::string> keys;   // そのパスを比べる形 (ChartSource::PathKey)
	std::vector<std::vector<int>> firstIndex; // ファイルの行ごとの、最初の展開した行 (取り込みがあるときだけ。無ければ -1)
	std::vector<IncludeSite> includes;        // 取り込んだ所 (File は paths の番号。取り込みがあるときだけ)
	std::vector<std::vector<int>> includeIndex; // 取り込んだ所ごとの、ファイルの行 → 展開した行 (取り込みがあるときだけ。無ければ -1)

	// path の文 text を展開する (.tmg の #INCLUDE。取り込むファイルの文は texts (ChartSource::PathKey ごと) にあればそれ、無ければファイルから)。
	// 展開できなければ (.tja・取り込むファイルを読めない など)、text の行そのまま
	static ChartLines Expand(const std::string& path, const std::string& text, const std::map<std::string, std::string>& texts = {});
	bool Included() const { return paths.size() > 1; }
	// 文を改行で分けた行 (行の終わりの '\r' は除く)・ファイルを読んで (文字コードを見分けて) 行に分けたもの
	static std::vector<std::string> SplitText(const std::string& text);
	static std::optional<std::vector<std::string>> ReadLines(const std::string& path);
	// ファイル path の番号 (無ければ -1)
	int FileIndex(const std::string& path) const;
	// ファイル path の line 行目の、展開した行 (無ければ -1。何か所でも取り込んでいれば最初。#INCLUDE の行なら、取り込んだ文の初めの行)
	int IndexOf(const std::string& path, int line) const;
	// ファイルの番号 file (paths の番号) の line 行目の、展開した行 (無ければ -1。何か所でも取り込んでいれば最初)
	int IndexAt(int file, int line) const;
	// 取り込んだ所 include (includes の番号) の line 行目の、展開した行 (無ければ -1)
	int IndexIn(int include, int line) const;
	// 展開した行 index の、元のファイルのパスと行
	const std::string& PathOf(int index) const { return paths[(size_t)files[(size_t)index]]; }
	int FileLineOf(int index) const { return fileLines[(size_t)index]; }

	class SplitError {
	public:
		enum class Kind { None, TextChanged, SharedFile } kind = Kind::None;
		std::string path; // (SharedFile: 何か所でも取り込んでいて、違う書き換えになるファイル)
	};
	// この行から書き換えた行 after を、ファイルごとの文に戻す。current: ファイルごとの今の行 (paths の順。この行を作った文)。
	// 変わったファイルの番号と、その新しい行を changed に入れる。足した行は、すぐ後ろの元の行のファイルに入れる (無ければすぐ前の行のファイル)
	SplitError Split(const std::vector<std::string>& after, const std::vector<std::vector<std::string>>& current, std::map<int, std::vector<std::string>>& changed) const;
};

} // namespace tmg
