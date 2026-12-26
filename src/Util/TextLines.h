#pragma once
#include "PlatformBase.h"
#include <iterator>

namespace tmg {

// 文を行に分けて、前から順に見る: for (const std::string_view line : TextLines(text)) { … }
//   - '\n' で区切り、行末の '\r' を 1 つ除く (改行コードが混ざっていてもよい)。
//     行は text の一部を指すだけで、写さない (text を先に消さないこと)
//   - 終わりの改行の後ろの空の行は、Tail::Count なら 1 行に数える (画面に出す文)。Tail::Ignore なら数えない (ファイルの行)。
//     空の文は、Count なら空の 1 行、Ignore なら 0 行
class TextLines {
public:
	enum class Tail { Count, Ignore };

	explicit TextLines(std::string_view text, Tail tail = Tail::Count) : text_(text), tail_(tail) {}
	// (その場で作った文字列は、見終わる前に消えるので受け取らない)
	template<class T>
		requires std::same_as<T, std::string>
	explicit TextLines(T&& text, Tail tail = Tail::Count) = delete;

	class Iterator {
	public:
		using value_type = std::string_view;
		using difference_type = std::ptrdiff_t;

		Iterator(std::string_view text, Tail tail) : rest_(text), tail_(tail), last_(text.empty() && tail == Tail::Ignore) { ++*this; }

		std::string_view operator*() const { return line_; }
		Iterator& operator++() {
			if (last_) {
				done_ = true;
				return *this;
			}
			const size_t end = rest_.find('\n');
			line_ = rest_.substr(0, end);
			if (line_.ends_with('\r')) { line_.remove_suffix(1); }
			rest_.remove_prefix(end == std::string_view::npos ? rest_.size() : end + 1);
			last_ = end == std::string_view::npos || (rest_.empty() && tail_ == Tail::Ignore);
			return *this;
		}
		void operator++(int) { ++*this; }
		bool operator==(std::default_sentinel_t) const { return done_; }

	private:
		std::string_view rest_; // まだ見ていない所
		std::string_view line_;
		Tail tail_;
		bool last_ = false; // line_ が最後の行
		bool done_ = false;
	};
	Iterator begin() const { return Iterator(text_, tail_); }
	std::default_sentinel_t end() const { return {}; }

	std::vector<std::string_view> All() const {
		std::vector<std::string_view> lines;
		lines.reserve((size_t)std::count(text_.begin(), text_.end(), '\n') + 1);
		for (const std::string_view line : *this) { lines.push_back(line); }
		return lines;
	}

private:
	std::string_view text_;
	Tail tail_;
};

} // namespace tmg
