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
	// 検索結果 (元の exist_info)
	class FindResult {
	public:
		FindResult() = default;
		FindResult(size_t index, size_t length) : index_(index), length_(length) {}

		explicit operator bool() const { return Found(); }
		bool Found() const { return index_ != std::string_view::npos; }
		size_t Index() const { return index_; }    // 見つかった位置 (本文の先頭から)
		size_t Length() const { return length_; }  // 探した文字列の長さ
		size_t Next() const { return Found() ? index_ + length_ : std::string_view::npos; } // 続きを探す位置

	private:
		size_t index_ = std::string_view::npos;
		size_t length_ = 0;
	};

	// 連続した行の範囲 (元の lines_view)。読み込んだ TextFileReader を指すだけで、行や本文は複製しない
	class LinesView {
	public:
		LinesView(const TextFileReader& reader, size_t begin, size_t count);

		size_t Size() const { return count_; }
		bool Empty() const { return count_ == 0; }
		std::string_view operator[](size_t index) const { return reader_->lines_[begin_ + index]; }
		std::vector<std::string_view>::const_iterator begin() const { return reader_->lines_.begin() + begin_; }
		std::vector<std::string_view>::const_iterator end() const { return reader_->lines_.begin() + begin_ + count_; }

		// 範囲の本文 (最初の行の先頭から最後の行の末尾まで。途中の改行も含む)
		std::string_view Data() const;
		// 本文の cursor 文字目が何行目か (範囲の先頭から。範囲外なら npos)
		size_t LineOf(size_t cursor) const;
		// line 行目の先頭が本文の何文字目か
		size_t CursorOf(size_t line) const;
		// 本文の cursor 文字目が、その行の何文字目か
		size_t ColumnOf(size_t cursor) const;

		FindResult Find(std::string_view target, size_t offset = 0) const;
		FindResult FindLast(std::string_view target, size_t offset = std::string_view::npos) const;
		std::vector<FindResult> FindAll(std::string_view target) const;

		LinesView Sublines(size_t start, size_t count = std::string_view::npos) const;

	private:
		const TextFileReader* reader_;
		size_t begin_;
		size_t count_;
	};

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

	LinesView Lines() const { return LinesView(*this, 0, lines_.size()); }
	LinesView Sublines(size_t start, size_t count = std::string_view::npos) const { return LinesView(*this, start, count); }

	size_t LineOf(size_t cursor) const { return Lines().LineOf(cursor); }
	size_t CursorOf(size_t line) const { return Lines().CursorOf(line); }
	size_t ColumnOf(size_t cursor) const { return Lines().ColumnOf(cursor); }

	FindResult Find(std::string_view target, size_t offset = 0) const;
	FindResult FindLast(std::string_view target, size_t offset = std::string_view::npos) const;
	std::vector<FindResult> FindAll(std::string_view target) const { return Lines().FindAll(target); }

private:
	void CreateIndex();

	std::string data_;
	std::vector<std::string_view> lines_;
	Encoding::Detection detected_;
};

} // namespace tmg
