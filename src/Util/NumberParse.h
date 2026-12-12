#pragma once
// ロケールに依存しない数の読み書き (std::from_chars / std::to_chars)。
//   - std::from_chars・std::to_chars は範囲をポインタで渡すので、直接は使わない。string_view・string で渡すここの関数を使う
//     (FromChars・ToChars がそれをそのまま包んだもの。ほかはその上に作ってある)。
//   - 読み: 前後の空白を除いた全体が数でなければ失敗 (途中までの数を黙って読まない)。先頭の '+' は許す。
//   - 部分読み (Prefix*): 先頭の数だけを読み、読んだ長さを返す ("2s" の "2" など)。
//   - C の atoi・atof のような読み (Leading): 前の空白を飛ばして先頭の数だけを読む。読めなければ 0 (動作確認用の環境変数など)。
//   - 書き: ToString は値を元に戻せる最短の表記、ToFixed は小数点以下の桁数を決めた表記。小数点は常に '.'。
// std::stoi / std::stod / std::atoi / std::atof / std::sscanf / std::to_string / printf 系 / ストリームの数の変換は
// C ロケールに左右されるので、ゲームのコードでは使わない (C ロケールで書く FixedText は使ってよい)。
#include <charconv>
#include <cmath>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <type_traits>

namespace tmg {

// 数の読み書き (ロケールに依らない。std::from_chars / std::to_chars)
class NumberParse {
public:
	NumberParse() = delete;

	// FromChars の結果
	class CharsRead {
	public:
		std::size_t used = 0; // 読めた文字数 (読めなければ 0)
		std::errc error{};    // 読めなかったわけ (読めれば std::errc{})
		explicit operator bool() const { return error == std::errc{}; }
	};

	// ---------------------------------------------------------------------------
	// std::from_chars を string_view で包んだもの: s の先頭 (空白も '+' も飛ばさない) の数を読む。value は読めたときだけ書き換える
	// ---------------------------------------------------------------------------
	template<class Int>
		requires std::is_integral_v<Int>
	static CharsRead FromChars(std::string_view s, Int& value, int base = 10) {
		return Result(s, std::from_chars(s.data(), s.data() + s.size(), value, base));
	}

	template<class Float>
		requires std::is_floating_point_v<Float>
	static CharsRead FromChars(std::string_view s, Float& value, std::chars_format format = std::chars_format::general) {
		return Result(s, std::from_chars(s.data(), s.data() + s.size(), value, format));
	}

	// ---------------------------------------------------------------------------
	// std::to_chars を std::string で包んだもの (入りきるまで場所を広げて書く)。args は std::to_chars の値から後ろの引数
	// (例: ToChars(1.5, std::chars_format::fixed, 3) は "1.500")。書けなければ空
	// ---------------------------------------------------------------------------
	template<class... Args>
	static std::string ToChars(Args... args) {
		std::string text(64, '\0');
		for (;;) {
			const auto r = std::to_chars(text.data(), text.data() + text.size(), args...);
			if (r.ec == std::errc{}) {
				text.resize(static_cast<std::size_t>(r.ptr - text.data()));
				return text;
			}
			if (text.size() >= MaxCharsSize) { return std::string(); }
			text.resize(text.size() * 2);
		}
	}

	static std::string_view Trim(std::string_view s) {
		while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) { s.remove_prefix(1); }
		while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) { s.remove_suffix(1); }
		return s;
	}

	// ---------------------------------------------------------------------------
	// 部分読み: s の先頭 (空白は飛ばさない) の数を読む。読めた文字数を返す (0 なら読めなかった)。
	// ---------------------------------------------------------------------------
	template<class Int>
		requires std::is_integral_v<Int>
	static std::size_t PrefixInteger(std::string_view s, Int& value, int base = 10) {
		std::size_t skip = 0;
		if (!s.empty() && s.front() == '+') { skip = 1; } // from_chars は先頭の '+' を受け付けない
		if (skip == 1 && (s.size() < 2 || s[1] == '-' || s[1] == '+')) { return 0; }
		Int result{};
		const CharsRead read = FromChars(s.substr(skip), result, base);
		if (!read) { return 0; }
		value = result;
		return skip + read.used;
	}

	// 有限の値だけを受け付ける (inf・nan・範囲外は 0 を返す)
	template<class Float>
		requires std::is_floating_point_v<Float>
	static std::size_t PrefixFloat(std::string_view s, Float& value) {
		std::size_t skip = 0;
		if (!s.empty() && s.front() == '+') { skip = 1; }
		if (skip == 1 && (s.size() < 2 || s[1] == '-' || s[1] == '+')) { return 0; }
		Float result{};
		const CharsRead read = FromChars(s.substr(skip), result);
		if (!read || !std::isfinite(result)) { return 0; }
		value = result;
		return skip + read.used;
	}

	// ---------------------------------------------------------------------------
	// 全体読み: 前後の空白を除いた全体が数のときだけ true
	// ---------------------------------------------------------------------------
	template<class Int>
		requires std::is_integral_v<Int>
	static bool TryInteger(std::string_view input, Int& value, int base = 10) {
		const auto s = Trim(input);
		if (s.empty()) { return false; }
		Int result{};
		const std::size_t used = PrefixInteger(s, result, base);
		if (used == 0 || used != s.size()) { return false; }
		value = result;
		return true;
	}

	template<class Float>
		requires std::is_floating_point_v<Float>
	static bool TryFloat(std::string_view input, Float& value) {
		const auto s = Trim(input);
		if (s.empty()) { return false; }
		Float result{};
		const std::size_t used = PrefixFloat(s, result);
		if (used == 0 || used != s.size()) { return false; }
		value = result;
		return true;
	}

	static bool TryInt(std::string_view s, int& value, int base = 10) { return TryInteger(s, value, base); }
	static bool TryInt64(std::string_view s, long long& value, int base = 10) { return TryInteger(s, value, base); }
	static bool TryDouble(std::string_view s, double& value) { return TryFloat(s, value); }

	// 読めなければ std::invalid_argument を投げる
	static int Int(std::string_view s, int base = 10) {
		int v = 0;
		if (!TryInt(s, v, base)) { throw std::invalid_argument("invalid integer"); }
		return v;
	}
	static long long Int64(std::string_view s, int base = 10) {
		long long v = 0;
		if (!TryInt64(s, v, base)) { throw std::invalid_argument("invalid integer"); }
		return v;
	}
	static double Double(std::string_view s) {
		double v = 0;
		if (!TryDouble(s, v)) { throw std::invalid_argument("invalid finite number"); }
		return v;
	}

	// C の atoi・atof のように読む: 前の空白を飛ばし、先頭の数だけを読む ("12abc" は 12)。読めなければ 0 (範囲外・inf も 0)
	template<class T>
		requires std::is_arithmetic_v<T> && (!std::is_same_v<T, bool>)
	static T Leading(std::string_view s) {
		T value{};
		if constexpr (std::is_integral_v<T>) { PrefixInteger(Trim(s), value); }
		else { PrefixFloat(Trim(s), value); }
		return value;
	}

	// ---------------------------------------------------------------------------
	// 書き
	// ---------------------------------------------------------------------------
	template<class T>
		requires std::is_arithmetic_v<T> && (!std::is_same_v<T, bool>)
	static std::string ToString(T value) { return ToChars(value); }

	// 小数点以下 digits 桁 (四捨五入)。digits は 0..17 に丸める
	static std::string ToFixed(double value, int digits) {
		if (digits < 0) { digits = 0; }
		if (digits > 17) { digits = 17; }
		return ToChars(value, std::chars_format::fixed, digits);
	}
	// 小数 digits 桁 (0〜17) までで書き、終わりの 0 と小数点を取る (1.5、120 など。-0 は 0)
	static std::string ToTrimmed(double value, int digits) {
		std::string text = ToFixed(value, digits);
		if (text.find('.') != std::string::npos) {
			while (!text.empty() && text.back() == '0') { text.pop_back(); }
			if (!text.empty() && text.back() == '.') { text.pop_back(); }
		}
		if (text == "-0") { text = "0"; }
		return text;
	}

private:
	static inline constexpr std::size_t MaxCharsSize = 1 << 20; // ToChars が広げる上限 (1MB)

	static CharsRead Result(std::string_view s, std::from_chars_result r) {
		CharsRead read;
		if (r.ec == std::errc{}) { read.used = static_cast<std::size_t>(r.ptr - s.data()); }
		else { read.error = r.ec; }
		return read;
	}
};

} // namespace tmg
