#include "Editor/ChartLines.h"
#include "Chart/ChartSource.h"
#include "Util/Encoding.h"
#include "Util/FileIo.h"

namespace tmg {

namespace {

// 2 つの行の並びの、同じ行の対応 (Myers の差分。違いの少ないものを速く): 同じ行の組 (a の行, b の行) を順に
std::vector<std::pair<int, int>> CommonLines(const std::vector<std::string>& a, const std::vector<std::string>& b) {
	std::vector<std::pair<int, int>> common;
	// (頭と終わりの同じ行は先に除く)
	int head = 0;
	const int n0 = (int)a.size(), m0 = (int)b.size();
	while (head < n0 && head < m0 && a[(size_t)head] == b[(size_t)head]) {
		common.emplace_back(head, head);
		++head;
	}
	int tail = 0;
	while (tail < n0 - head && tail < m0 - head && a[(size_t)(n0 - 1 - tail)] == b[(size_t)(m0 - 1 - tail)]) { ++tail; }
	const int n = n0 - head - tail, m = m0 - head - tail;
	auto same = [&](int x, int y) { return a[(size_t)(head + x)] == b[(size_t)(head + y)]; };
	if (n > 0 && m > 0) {
		// (v[k]: 違いの数 d で、対角線 k の届いた一番遠い x。たどり直すために、d ごとに使う範囲 [-d-1, d+1] だけを写しておく)
		const int max = n + m, offset = max + 1;
		std::vector<int> v((size_t)(2 * max + 3), 0);
		std::vector<std::vector<int>> trace;
		for (int d = 0; d <= max; ++d) {
			trace.emplace_back(v.begin() + (offset - d - 1), v.begin() + (offset + d + 2));
			bool done = false;
			for (int k = -d; k <= d; k += 2) {
				int x = k == -d || (k != d && v[(size_t)(offset + k - 1)] < v[(size_t)(offset + k + 1)]) ? v[(size_t)(offset + k + 1)] : v[(size_t)(offset + k - 1)] + 1;
				int y = x - k;
				while (x < n && y < m && same(x, y)) {
					++x;
					++y;
				}
				v[(size_t)(offset + k)] = x;
				if (x >= n && y >= m) {
					done = true;
					break;
				}
			}
			if (done) { break; }
		}
		// (後ろからたどって、同じ行の組を集める)
		std::vector<std::pair<int, int>> middle;
		int x = n, y = m;
		for (int d = (int)trace.size() - 1; d >= 0; --d) {
			const std::vector<int>& slice = trace[(size_t)d];
			auto at = [&](int k) { return slice[(size_t)(k + d + 1)]; };
			const int k = x - y;
			const int pk = k == -d || (k != d && at(k - 1) < at(k + 1)) ? k + 1 : k - 1;
			const int px = at(pk), py = px - pk;
			while (x > px && y > py) {
				middle.emplace_back(x - 1, y - 1);
				--x;
				--y;
			}
			x = px;
			y = py;
		}
		for (auto it = middle.rbegin(); it != middle.rend(); ++it) { common.emplace_back(head + it->first, head + it->second); }
	}
	for (int t = tail; t > 0; --t) { common.emplace_back(n0 - t, m0 - t); }
	return common;
}

} // namespace

std::vector<std::string> ChartLines::SplitText(const std::string& text) {
	std::vector<std::string> lines;
	size_t start = 0;
	while (true) {
		const size_t end = text.find('\n', start);
		std::string line = text.substr(start, end == std::string::npos ? std::string::npos : end - start);
		if (line.ends_with('\r')) { line.pop_back(); }
		lines.push_back(std::move(line));
		if (end == std::string::npos) { break; }
		start = end + 1;
	}
	return lines;
}

std::optional<std::vector<std::string>> ChartLines::ReadLines(const std::string& path) {
	const std::optional<std::string> bytes = FileIo::ReadFileBytes(Encoding::ToPath(path));
	if (!bytes) { return std::nullopt; }
	return SplitText(Encoding::Decode(*bytes, Encoding::Detect(*bytes).encoding));
}

ChartLines ChartLines::Expand(const std::string& path, const std::string& text, const std::map<std::string, std::string>& texts) {
	ChartLines result;
	result.paths.push_back(path);
	result.keys.push_back(ChartSource::PathKey(path));
	const std::optional<ChartFormat> format = ChartFormatOf(Encoding::ToPath(path));
	if (format == ChartFormat::Tmg && text.find("#INCLUDE") != std::string::npos) {
		if (auto source = ChartSource::LoadText(path, text, ChartFormat::Tmg, &texts); source && source->FileCount() > 1) {
			for (int f = 1; f < source->FileCount(); ++f) {
				result.paths.push_back(source->FilePath(f));
				result.keys.push_back(ChartSource::PathKey(source->FilePath(f)));
			}
			result.firstIndex.resize(result.paths.size());
			result.includes = source->IncludeSites();
			result.includeIndex.resize(result.includes.size());
			const int count = source->LineCount();
			result.lines.reserve((size_t)count);
			result.files.reserve((size_t)count);
			result.fileLines.reserve((size_t)count);
			for (int i = 0; i < count; ++i) {
				const ChartSource::Origin origin = source->OriginOf(i);
				std::string_view raw = source->RawLine(i);
				if (raw.ends_with('\r')) { raw.remove_suffix(1); }
				result.lines.emplace_back(raw);
				result.files.push_back(origin.file);
				result.fileLines.push_back(origin.line - 1);
				const auto at = [&](std::vector<int>& index) -> int& {
					if ((int)index.size() < origin.line) { index.resize((size_t)origin.line, -1); }
					return index[(size_t)(origin.line - 1)];
				};
				if (int& first = at(result.firstIndex[(size_t)origin.file]); first < 0) { first = i; }
				at(result.includeIndex[(size_t)origin.include]) = i;
			}
			return result;
		}
	}
	result.lines = SplitText(text);
	result.files.assign(result.lines.size(), 0);
	result.fileLines.resize(result.lines.size());
	for (size_t i = 0; i < result.lines.size(); ++i) { result.fileLines[i] = (int)i; }
	return result;
}

int ChartLines::FileIndex(const std::string& path) const {
	const std::string key = ChartSource::PathKey(path);
	for (size_t f = 0; f < keys.size(); ++f) {
		if (keys[f] == key) { return (int)f; }
	}
	return -1;
}

int ChartLines::IndexOf(const std::string& path, int line) const {
	return IndexAt(FileIndex(path), line);
}

int ChartLines::IndexAt(int file, int line) const {
	if (file < 0 || file >= (int)paths.size()) { return -1; }
	if (!Included()) { return line >= 0 && line < (int)lines.size() ? line : -1; }
	const std::vector<int>& first = firstIndex[(size_t)file];
	if (line >= 0 && line < (int)first.size() && first[(size_t)line] >= 0) { return first[(size_t)line]; }
	// (#INCLUDE の行は、展開した並びには無い。取り込んだ文の初めの行)
	for (size_t i = 0; i < includes.size(); ++i) {
		const IncludeSite& site = includes[i];
		if (site.Parent >= 0 && site.Line == line && includes[(size_t)site.Parent].File == file) { return IndexIn((int)i, 0); }
	}
	return -1;
}

int ChartLines::IndexIn(int include, int line) const {
	if (!Included()) { return include == 0 ? IndexAt(0, line) : -1; }
	if (include < 0 || include >= (int)includeIndex.size()) { return -1; }
	const std::vector<int>& index = includeIndex[(size_t)include];
	return line >= 0 && line < (int)index.size() ? index[(size_t)line] : -1;
}

ChartLines::SplitError ChartLines::Split(const std::vector<std::string>& after, const std::vector<std::vector<std::string>>& current, std::map<int, std::vector<std::string>>& changed) const {
	SplitError error;
	// (この行が、今のファイルの文と同じか)
	for (size_t i = 0; i < lines.size(); ++i) {
		const auto& file = current[(size_t)files[i]];
		if (fileLines[i] < 0 || fileLines[i] >= (int)file.size() || file[(size_t)fileLines[i]] != lines[i]) {
			error.kind = SplitError::Kind::TextChanged;
			return error;
		}
	}
	// ファイルごとの、消す行と、行の前に足す行 (行の数の位置は終わり)。足した行の組がどこ (展開した行) のものか
	class FileEdit {
	public:
		std::vector<bool> removed;
		std::map<int, std::vector<std::string>> inserted;
		std::map<int, int> insertedFrom;
		bool touched = false;
	};
	std::vector<FileEdit> edits(paths.size());
	for (size_t f = 0; f < paths.size(); ++f) { edits[f].removed.assign(current[f].size(), false); }
	const std::vector<std::pair<int, int>> common = CommonLines(lines, after);
	std::vector<std::string> pending; // (まだ置き場所の決まらない、足した行)
	auto place = [&](int index, bool before) {
		// 足した行を、展開した行 index の前 (before) か後ろに
		if (pending.empty()) { return true; }
		const int file = files[(size_t)index];
		const int at = fileLines[(size_t)index] + (before ? 0 : 1);
		FileEdit& edit = edits[(size_t)file];
		const auto from = edit.insertedFrom.find(at);
		if (from != edit.insertedFrom.end() && from->second != index) {
			// (何か所でも取り込んでいるファイル: 同じところへの同じ書き換えならよい)
			if (edit.inserted[at] != pending) {
				error.kind = SplitError::Kind::SharedFile;
				error.path = paths[(size_t)file];
				return false;
			}
		}
		else {
			edit.inserted[at].insert(edit.inserted[at].end(), pending.begin(), pending.end());
			edit.insertedFrom[at] = index;
		}
		edit.touched = true;
		pending.clear();
		return true;
	};
	int a = 0, b = 0;
	auto removeUntil = [&](int end) {
		for (; a < end; ++a) {
			if (!place(a, true)) { return false; }
			edits[(size_t)files[(size_t)a]].removed[(size_t)fileLines[(size_t)a]] = true;
			edits[(size_t)files[(size_t)a]].touched = true;
		}
		return true;
	};
	for (const auto& [x, y] : common) {
		// (y より前の、対応しない新しい行は足し、x より前の、対応しない元の行は消す。足す行は、消す最初の行か、対応する行の前に)
		for (; b < y; ++b) { pending.push_back(after[(size_t)b]); }
		if (!removeUntil(x) || !place(x, true)) { return error; }
		a = x + 1;
		b = y + 1;
	}
	for (; b < (int)after.size(); ++b) { pending.push_back(after[(size_t)b]); }
	if (!removeUntil((int)lines.size())) { return error; }
	if (!pending.empty()) {
		if (lines.empty()) {
			edits[0].inserted[0] = pending;
			edits[0].touched = true;
		}
		else if (!place((int)lines.size() - 1, false)) { return error; }
	}
	for (size_t f = 0; f < paths.size(); ++f) {
		const FileEdit& edit = edits[f];
		if (!edit.touched) { continue; }
		std::vector<std::string> result;
		const std::vector<std::string>& source = current[f];
		for (size_t line = 0; line <= source.size(); ++line) {
			if (const auto it = edit.inserted.find((int)line); it != edit.inserted.end()) { result.insert(result.end(), it->second.begin(), it->second.end()); }
			if (line < source.size() && !edit.removed[line]) { result.push_back(source[line]); }
		}
		if (result != source) { changed[(int)f] = std::move(result); }
	}
	return error;
}

} // namespace tmg
