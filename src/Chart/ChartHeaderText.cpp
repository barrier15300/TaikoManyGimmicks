#include "Chart/ChartHeaderText.h"
#include "Chart/ChartSyntax.h"
#include "Util/Encoding.h"
#include "Util/FileIo.h"
#include "Util/Text.h"

namespace tmg {

std::optional<std::string> ChartHeaderText::Read(const std::string& path) {
	constexpr size_t kBlock = 1 << 20;
	const std::filesystem::path file = Encoding::ToPath(path);
	const FileIo::File in = FileIo::OpenRead(file);
	std::error_code error;
	const std::uintmax_t size = in ? std::filesystem::file_size(file, error) : 0;
	if (!in || error) { return std::nullopt; }

	ChartHeaderText header;
	std::string block((std::min)((size_t)size + 1, kBlock), '\0'); // (+ 1: 1 回で終わりまで読めたと分かるように)
	size_t kept = 0; // block の先頭に残した、終わりまで読み込めていない行のバイト数
	for (bool first = true;; first = false) {
		if (kept == block.size()) { block.resize(block.size() * 2); } // (1 行が block より長い)
		const size_t got = std::fread(block.data() + kept, 1, block.size() - kept, in.get());
		if (std::ferror(in.get())) { return std::nullopt; }
		const bool last = got < block.size() - kept;
		const std::string_view data(block.data(), kept + got);
		size_t begin = 0;
		if (first) {
			begin = Encoding::BomLength(data);
			if (begin == 2) { return std::nullopt; } // UTF-16
			header.text_ = data.substr(0, begin);
		}
		const size_t used = begin + header.Take(data.substr(begin), last);
		if (last) { break; }
		kept = data.size() - used;
		std::memmove(block.data(), block.data() + used, kept);
	}
	return std::move(header.text_);
}

size_t ChartHeaderText::Take(std::string_view data, bool last) {
	size_t at = 0;
	if (skipping_) {
		at = data.find('\n');
		if (at == std::string_view::npos) { return data.size(); }
		skipping_ = false;
		++at;
	}
	while (at < data.size()) {
		if (inside_) {
			// 本体は、"#E" のある行まで飛ばす
			size_t mark = data.find('#', at);
			while (mark != std::string_view::npos && !data.substr(mark).starts_with("#E")) { mark = data.find('#', mark + 1); }
			const size_t before = data.rfind('\n', mark);
			if (before != std::string_view::npos && before >= at) { at = before + 1; }
			if (mark == std::string_view::npos) {
				const std::string_view rest = Text::TrimView(data.substr(at));
				skipping_ = !rest.empty() && rest.front() != '#';
				return skipping_ ? data.size() : at;
			}
		}
		const size_t end = data.find('\n', at);
		if (end == std::string_view::npos) {
			if (!last) { return at; }
			AddLine(data.substr(at));
			return data.size();
		}
		AddLine(data.substr(at, end - at));
		at = end + 1;
	}
	return at;
}

void ChartHeaderText::AddLine(std::string_view line) {
	std::string_view command = line;
	if (!command.empty() && command.back() == '\r') { command.remove_suffix(1); }
	command = Text::TrimView(Text::RemoveCommentView(command));
	if (inside_) {
		if (!ChartSyntax::IsCommand(command, "#END")) { return; }
		inside_ = false;
	}
	else { inside_ = ChartSyntax::IsCommand(command, "#START"); }
	text_.append(line);
	text_ += '\n';
}

} // namespace tmg
