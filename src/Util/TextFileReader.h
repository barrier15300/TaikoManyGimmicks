#pragma once
#include "PlatformBase.h"
#include "Util/Encoding.h"

namespace tmg {

// テキストファイルを「1 つの文字列 + 行の位置の索引」として持つ (libarrier::TextfileReader / BaseTaikoProject と同じ考え方)
//
// ファイル全体を 1 つの std::string に読み、各行はその中を指す std::string_view で表す。
// 行ごとに std::string を作らないので、行数の多いファイルでも確保は 2 回 (本文と索引) だけで済む。
//
// 文字コードは読み込み時に UTF-8 にそろえる (Encoding::Detect で決める。TITLE ヘッダー → 全体。Shift-JIS などは自動変換)。
// 改行は TextFile::LoadRaw と同じ規則で区切る: '\n' で区切り、行末の '\r' を 1 つ取り除く。
// 最後が改行で終わるときは、その後ろに空の行を作らない (std::getline と同じ)。
// (元の TextfileReader は改行コードが混在すると行を作らないので、ここでは混在しても読めるようにした)
class TextFileReader {
public:
	TextFileReader() = default;
	// 行は本文を指すので、コピー・ムーブで本文の場所が変わらないようにムーブだけ許し、索引を作り直す
	TextFileReader(const TextFileReader&) = delete;
	TextFileReader& operator=(const TextFileReader&) = delete;
	TextFileReader(TextFileReader&& other) noexcept { *this = std::move(other); }
	TextFileReader& operator=(TextFileReader&& other) noexcept;

	// path (UTF-8) を読む。開けなければ false
	// parent: 読み込み元のファイルが TITLE で決めた文字コード (#INCLUDE 先。Encoding::Detect の 3)
	bool Read(const std::string& path, std::optional<TextEncoding> parent = std::nullopt);
	// 読んだファイルの文字コードと、その決め方
	const Encoding::Detection& Detected() const { return detected_; }
	// 文字列 (UTF-8 に変換済みのもの) をそのまま本文にする
	void Assign(std::string text);

	std::string_view Data() const { return data_; }
	bool Empty() const { return data_.empty(); }

	size_t LineCount() const { return lines_.size(); }
	std::string_view Line(size_t index) const { return lines_[index]; }
	const std::vector<std::string_view>& LineViews() const { return lines_; }

private:
	void CreateIndex();

	std::string data_;
	std::vector<std::string_view> lines_;
	Encoding::Detection detected_;
};

} // namespace tmg
