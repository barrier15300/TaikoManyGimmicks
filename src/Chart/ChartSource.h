#pragma once
#include "Platform.h"
#include "Chart/ChartResult.h"
#include "Chart/ChartTypes.h"
#include "Chart/LoadProgress.h"
#include "Util/TextFileReader.h"

namespace tmg {

// 譜面ファイルの形式
enum class ChartFormat { Tja, Tmg };
// 拡張子 (.tja / .tmg。大文字小文字は問わない) から決める形式。どちらでもなければ nullopt
std::optional<ChartFormat> ChartFormatOf(const std::filesystem::path& path);

// 読み込んだ譜面ファイルの全行 (BaseTaikoProject の TextfileReader に相当)
//
//   .tja: 各行のコメント ("//" 以降) と前後の空白を取り除く
//   .tmg: コメントだけ取り除き (行頭の空白は残す)。#INCLUDE(ファイル名) は、演奏では展開せずに行のまま残し、
//         パーサーがその行に来たときに読む (Includes::Defer・OpenInclude)。譜面エディターの文の並びでは、その場に展開する (Includes::Expand)
//
// 文字コードは TextFileReader が UTF-8 にそろえる (Shift-JIS などは自動変換)。
// エラー表示のため、各行が元はどのファイルの何行目だったかを覚えておく。
//
// 行は文字列を複製せず、読み込んだファイルの本文を指す std::string_view で持つ
// (コメントや前後の空白を除いた行も、本文の一部分なので指すだけで済む)。
// #INCLUDE は、同じファイルを何度取り込んでも 1 回だけ読み、展開した結果は
// 「どのファイルの何行目から何行」という区間の並び (Segment) で表す。
// そのため #INCLUDE を大量に使った譜面でも、行数分の文字列や配列は作られない。
class ChartSource {
public:
	// ファイルの代わりに読む文 (PathKey ごと。譜面エディターが保存していない文を読む)
	using Texts = std::map<std::string, std::string>;
	// パスを比べるための形 (区切り・. と .. をそろえる。Windows では大文字・小文字を区別しない)
	static std::string PathKey(const std::string& path);

	struct Origin {
		int file = 0; // 読んだファイルの番号 (FilePath の引数)
		int line = 0; // 1 から
		int include = 0; // 取り込んだ所 (IncludeSites の番号)
	};

	enum class Includes {
		Expand, // #INCLUDE をその場に展開する (譜面エディターの文の並び。ファイル名に {式} があるもの・読めないものは、展開せずに行のまま残す)
		Skip,   // #INCLUDE の行は読み飛ばし、取り込むファイルも読まない (ヘッダとコースの情報だけ使うとき)
		Defer,  // #INCLUDE を展開せず、行のまま残す (演奏用。TmgChartParser がその行に来たときに OpenInclude で読む)
	};

	// progress: 読んだファイル数・展開した行数を書く先 (読み込み画面の表示用。なくてよい)
	static ChartResult<ChartSource> Load(const std::string& path, ChartFormat format, Includes includes = Includes::Expand, LoadProgress* progress = nullptr);
	// path のヘッダーだけを読む (曲リスト用。ChartHeaderText)。譜面の本体と #INCLUDE の行は入らないので、行の番号は元のファイルと合わない
	static ChartResult<ChartSource> LoadHeader(const std::string& path, ChartFormat format);
	// path のファイルの中身の代わりに text を読む (#INCLUDE 先はファイルから。譜面エディターが保存していない文を確かめる: ChartLint)
	// texts: #INCLUDE で取り込むファイルのうち、ファイルの代わりに読む文 (無ければファイルから)。
	// Includes::Defer なら、OpenInclude で使うので、この ChartSource を使い終えるまで残しておくこと
	static ChartResult<ChartSource> LoadText(const std::string& path, std::string text, ChartFormat format, const Texts* texts = nullptr, Includes includes = Includes::Expand);

	ChartFormat Format() const { return format_; }
	const std::string& Path() const { return files_[0]->path; }
	int LineCount() const { return lineCount_; }
	// index 行目 (0 から)。前から順に読むと速い (直前に読んだ区間を覚えている)
	std::string_view Line(int index) const;
	// index 行目の、コメントや空白を取り除く前の行 (URL のように "//" を含む値を読むとき)
	std::string_view RawLine(int index) const;
	Origin OriginOf(int index) const;
	// 展開した #INCLUDE の所 (0 は譜面のファイル)
	const std::vector<IncludeSite>& IncludeSites() const { return includes_; }
	// 読んだファイルの数と、そのパス (0 は path のファイル)
	int FileCount() const { return (int)files_.size(); }
	const std::string& FilePath(int file) const { return files_[(size_t)file]->path; }

	// index 行目 (0 から) のエラー情報を作る。column は行内の位置 (0 から)
	ChartDiagnosis Diagnose(ChartError code, int index, size_t column = std::string::npos) const;

	// 譜面本体の開始・終了の命令か (.tja は "#START"、.tmg は "#START()" など)
	bool IsStart(std::string_view line) const;
	bool IsEnd(std::string_view line) const;

	// ---- その行に来たときに読む #INCLUDE (Includes::Defer。TmgChartParser) ----
	// ファイル from の #INCLUDE から、ファイル name (from のファイルのフォルダから探す) を開く (読んであればそれを使う)。
	// 番号を返す。読めなければ nullopt (included に、探したパス)
	std::optional<int> OpenInclude(int from, const std::string& name, std::string& included);
	// ファイル file (FilePath の番号) の行の数・line 行目 (0 から。コメントを除いたもの)・コメントを除く前の行
	int FileLineCount(int file) const { return (int)files_[(size_t)file]->lines.size(); }
	std::string_view FileLine(int file, int line) const { return files_[(size_t)file]->lines[(size_t)line]; }
	std::string_view FileRawLine(int file, int line) const { return files_[(size_t)file]->reader.Line((size_t)line); }
	// ファイル file の line 行目 (0 から) のエラー情報。column は行内の位置 (0 から)
	ChartDiagnosis DiagnoseAt(ChartError code, int file, int line, size_t column = std::string::npos) const;
	// #INCLUDE の行か (コメントを除く前の行の頭で見分ける。字下げした行は空白の後ろ)
	static bool IsIncludeLine(std::string_view rawLine);

private:
	// 読んだファイル 1 つ (同じパスは 1 回だけ読む)
	struct File {
		std::string path;
		TextFileReader reader;
		std::vector<std::string_view> lines; // コメント・空白を除いた行 (reader の本文を指す)
	};
	// 展開した行の連続した区間: file の firstLine 行目 (0 から) から count 行。展開後の begin 行目から
	struct Segment {
		int file = 0;
		int firstLine = 0;
		int count = 0;
		int begin = 0;
		int include = 0;
	};

	ChartSource() = default;
	// path を読む (読んであればそれを使う)。読めなければ nullopt
	// parent: 読み込み元のファイルが TITLE で決めた文字コード (#INCLUDE 先に引き継ぐ)
	std::optional<int> OpenFile(const std::string& path, std::optional<TextEncoding> parent = std::nullopt);
	// 読んだファイルの行を下ごしらえして、ファイルの一覧に足す (OpenFile・LoadText)。ファイルの番号を返す
	int AddFile(std::unique_ptr<File> file);
	// include: file を取り込んだ所 (includes_ の番号)
	std::optional<ChartDiagnosis> Append(int file, int depth, Includes includes, int include = 0);
	void AddSegment(int file, int firstLine, int count, int include);
	const Segment& SegmentOf(int index) const;

	ChartFormat format_ = ChartFormat::Tja;
	std::vector<std::unique_ptr<File>> files_;
	std::unordered_map<std::string, int> fileByPath_;
	std::vector<Segment> segments_;
	std::vector<IncludeSite> includes_{ IncludeSite() };
	int lineCount_ = 0;
	int includeCount_ = 0; // #INCLUDE で取り込んだ回数 (多すぎれば読むのをやめる)
	mutable size_t lastSegment_ = 0; // 直前に読んだ区間 (前から順に読むときの近道)
	LoadProgress* progress_ = nullptr; // Load の間だけ使う
	const Texts* texts_ = nullptr;     // LoadText の間だけ使う
};

} // namespace tmg
