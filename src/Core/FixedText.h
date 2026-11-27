#pragma once
#include "Platform.h"
#ifndef _WIN32
#include <clocale>
#include <locale.h>
#endif

#include <cstdarg>

namespace tmg {

// 容量固定の文字列 (毎フレーム組み立てる表示用の文字列向け)
//
// std::string の連結 ("FPS:" + std::to_string(...)) は毎フレーム小さなヒープ確保と解放を繰り返し、
// メモリの断片化の原因になる。これはスタック上の固定長バッファに printf 形式で書くだけなので、ヒープを使わない。
// 入りきらない分は切り捨てる (表示用なので落ちない方を優先)。
// 数の書式 (%f の小数点など) はロケールに依らず、いつも C ロケールと同じにする (地域の設定で "1,5" にならない)。
template<size_t Capacity>
class FixedText {
	static_assert(Capacity > 1, "FixedText の容量は 2 以上");
public:
	FixedText() { data_[0] = '\0'; }

	// 書式付きで書き直す
	FixedText& Format(const char* format, ...) {
		size_ = 0;
		data_[0] = '\0';
		va_list args;
		va_start(args, format);
		AppendV(format, args);
		va_end(args);
		return *this;
	}
	// 書式付きで後ろに足す
	FixedText& Append(const char* format, ...) {
		va_list args;
		va_start(args, format);
		AppendV(format, args);
		va_end(args);
		return *this;
	}

	const char* c_str() const { return data_.data(); }
	size_t Size() const { return size_; }
	bool Empty() const { return size_ == 0; }

private:
	void AppendV(const char* format, va_list args) {
		if (size_ >= Capacity - 1) { return; }
		char* destination = data_.data() + size_;
		const size_t room = Capacity - size_;
#ifdef _WIN32
		// C ロケールを指定して書く (入りきらなければ切り捨てて終端を書き、-1 を返す)
		_vsnprintf_s_l(destination, room, _TRUNCATE, format, CLocale(), args);
		size_ += std::strlen(destination); // 切り捨てられた分は数えない
#else
		// このスレッドだけ一時的に C ロケールにして書く
		const locale_t previous = uselocale(CLocale());
		const int written = std::vsnprintf(destination, room, format, args);
		uselocale(previous);
		if (written < 0) {
			data_[size_] = '\0';
			return;
		}
		size_ = (std::min)(size_ + (size_t)written, Capacity - 1); // 切り捨てられた分は数えない
#endif
	}

#ifdef _WIN32
	static _locale_t CLocale() {
		static const _locale_t locale = _create_locale(LC_NUMERIC, "C");
		return locale;
	}
#else
	static locale_t CLocale() {
		static const locale_t locale = newlocale(LC_NUMERIC_MASK, "C", duplocale(LC_GLOBAL_LOCALE));
		return locale;
	}
#endif

	std::array<char, Capacity> data_{};
	size_t size_ = 0;
};

} // namespace tmg
