#include "Util/TextFileReader.h"
#include "Util/Encoding.h"

namespace tmg {

// ------------------------------------------------------------
// TextFileReader
// ------------------------------------------------------------

TextFileReader& TextFileReader::operator=(TextFileReader&& other) noexcept {
	if (this != &other) {
		data_ = std::move(other.data_);
		detected_ = other.detected_;
		other.lines_.clear();
		CreateIndex(); // (短い文字列はムーブで場所が変わるので、行の位置は作り直す)
	}
	return *this;
}

bool TextFileReader::Read(const std::string& path, std::optional<TextEncoding> parent) {
	std::ifstream fs(Encoding::ToPath(path), std::ios::in | std::ios::binary | std::ios::ate);
	if (!fs.is_open()) { return false; }
	const std::streamoff size = fs.tellg();
	if (size < 0) { return false; }
	fs.seekg(0, std::ios::beg);
	std::string bytes((size_t)size, '\0');
	if (size > 0 && !fs.read(bytes.data(), size)) { return false; }
	detected_ = Encoding::Detect(bytes, parent);
	Assign(Encoding::Decode(bytes, detected_.encoding));
	return true;
}

void TextFileReader::Assign(std::string text) {
	data_ = std::move(text);
	CreateIndex();
}

void TextFileReader::CreateIndex() {
	lines_.clear();
	const std::string_view data = data_;
	lines_.reserve((size_t)std::count(data.begin(), data.end(), '\n') + 1);
	size_t begin = 0;
	while (begin < data.size()) {
		size_t end = data.find('\n', begin);
		const size_t next = end == std::string_view::npos ? data.size() : end + 1;
		if (end == std::string_view::npos) { end = data.size(); }
		size_t lineEnd = end;
		if (lineEnd > begin && data[lineEnd - 1] == '\r') { --lineEnd; } // 行末の '\r' を 1 つ
		lines_.push_back(data.substr(begin, lineEnd - begin));
		begin = next;
	}
}

TextFileReader::FindResult TextFileReader::Find(std::string_view target, size_t offset) const {
	return FindResult(std::string_view(data_).find(target, offset), target.size());
}

TextFileReader::FindResult TextFileReader::FindLast(std::string_view target, size_t offset) const {
	return FindResult(std::string_view(data_).rfind(target, offset), target.size());
}

// ------------------------------------------------------------
// LinesView
// ------------------------------------------------------------

TextFileReader::LinesView::LinesView(const TextFileReader& reader, size_t begin, size_t count)
	: reader_(&reader),
	begin_((std::min)(begin, reader.lines_.size())),
	count_((std::min)(count, reader.lines_.size() - (std::min)(begin, reader.lines_.size()))) {
}

std::string_view TextFileReader::LinesView::Data() const {
	if (Empty()) { return std::string_view(); }
	const std::string_view all = reader_->data_;
	const size_t first = (size_t)((*this)[0].data() - all.data());
	const std::string_view lastLine = (*this)[count_ - 1];
	const size_t last = (size_t)(lastLine.data() - all.data()) + lastLine.size();
	return all.substr(first, last - first);
}

size_t TextFileReader::LinesView::LineOf(size_t cursor) const {
	const std::string_view data = Data();
	if (cursor >= data.size()) { return std::string_view::npos; }
	const char* target = data.data() + cursor;
	// 行の末尾がその文字より前にある行を飛ばす (行は本文の中で前から順に並んでいる)
	const auto it = std::lower_bound(begin(), end(), target, [](std::string_view line, const char* p) {
		return line.data() + line.size() < p;
	});
	return (size_t)(it - begin());
}

size_t TextFileReader::LinesView::CursorOf(size_t line) const {
	if (line >= count_) { return std::string_view::npos; }
	return (size_t)((*this)[line].data() - (*this)[0].data());
}

size_t TextFileReader::LinesView::ColumnOf(size_t cursor) const {
	const size_t line = LineOf(cursor);
	if (line == std::string_view::npos) { return std::string_view::npos; }
	return cursor - CursorOf(line);
}

TextFileReader::FindResult TextFileReader::LinesView::Find(std::string_view target, size_t offset) const {
	return FindResult(Data().find(target, offset), target.size());
}

TextFileReader::FindResult TextFileReader::LinesView::FindLast(std::string_view target, size_t offset) const {
	return FindResult(Data().rfind(target, offset), target.size());
}

std::vector<TextFileReader::FindResult> TextFileReader::LinesView::FindAll(std::string_view target) const {
	std::vector<FindResult> results;
	if (target.empty()) { return results; }
	size_t offset = 0;
	while (const FindResult found = Find(target, offset)) {
		results.push_back(found);
		offset = found.Next();
	}
	return results;
}

TextFileReader::LinesView TextFileReader::LinesView::Sublines(size_t start, size_t count) const {
	const size_t begin = begin_ + (std::min)(start, count_);
	const size_t available = count_ - (std::min)(start, count_);
	return LinesView(*reader_, begin, (std::min)(count, available));
}

} // namespace tmg
