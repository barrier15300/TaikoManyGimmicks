#include "Util/TextFileReader.h"
#include "Util/Encoding.h"
#include "Util/FileIo.h"
#include "Util/TextLines.h"

namespace tmg {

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
	const std::optional<std::string> bytes = FileIo::ReadFileBytes(Encoding::ToPath(path));
	if (!bytes) { return false; }
	detected_ = Encoding::Detect(*bytes, parent);
	Assign(Encoding::Decode(*bytes, detected_.encoding));
	return true;
}

void TextFileReader::Assign(std::string text) {
	data_ = std::move(text);
	CreateIndex();
}

void TextFileReader::CreateIndex() { lines_ = TextLines(data_, TextLines::Tail::Ignore).All(); }

} // namespace tmg
