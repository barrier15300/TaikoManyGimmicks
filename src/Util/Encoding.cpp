#include "Util/Encoding.h"
#include "Util/Localization.h"
#include "Util/NumberParse.h"
#ifndef _WIN32
#include <cerrno>
#include <iconv.h>
#endif

namespace tmg {

#ifndef _WIN32
namespace {
constexpr unsigned int CP_UTF8 = 65001; // (Windows のコードページ番号。FromCodePage の引数に使う)
}
#endif

bool Encoding::IsValidUtf8(std::string_view bytes) {
	size_t i = 0;
	while (i < bytes.size()) {
		const unsigned char c = (unsigned char)bytes[i];
		int follow = 0;
		unsigned int codePoint = 0;
		if (c < 0x80) { ++i; continue; }
		else if ((c & 0xE0) == 0xC0) { follow = 1; codePoint = c & 0x1F; }
		else if ((c & 0xF0) == 0xE0) { follow = 2; codePoint = c & 0x0F; }
		else if ((c & 0xF8) == 0xF0) { follow = 3; codePoint = c & 0x07; }
		else { return false; }

		if (i + follow >= bytes.size()) { return false; } // 途中で切れている
		for (int k = 1; k <= follow; ++k) {
			const unsigned char next = (unsigned char)bytes[i + k];
			if ((next & 0xC0) != 0x80) { return false; }
			codePoint = (codePoint << 6) | (next & 0x3F);
		}
		// 冗長な表現・サロゲート・範囲外は不正
		if ((follow == 1 && codePoint < 0x80) ||
			(follow == 2 && (codePoint < 0x800 || (codePoint >= 0xD800 && codePoint <= 0xDFFF))) ||
			(follow == 3 && (codePoint < 0x10000 || codePoint > 0x10FFFF))) {
			return false;
		}
		i += follow + 1;
	}
	return true;
}

std::optional<std::string_view> Encoding::TitleValue(std::string_view bytes) {
	auto trim = [](std::string_view s) {
		while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) { s.remove_prefix(1); }
		while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) { s.remove_suffix(1); }
		return s;
	};
	size_t begin = 0;
	while (begin < bytes.size()) {
		size_t end = bytes.find('\n', begin);
		if (end == std::string_view::npos) { end = bytes.size(); }
		const std::string_view line = trim(bytes.substr(begin, end - begin));
		begin = end + 1;
		if (line.starts_with("#START")) { break; } // ヘッダーはここまで
		if (!line.starts_with("TITLE")) { continue; }
		const size_t colon = line.find(':');
		if (colon == std::string_view::npos || trim(line.substr(0, colon)) != "TITLE") { continue; } // SUBTITLE・TITLEEN などは別
		std::string_view value = line.substr(colon + 1);
		if (const size_t comment = value.find("//"); comment != std::string_view::npos) { value = value.substr(0, comment); }
		return trim(value);
	}
	return std::nullopt;
}

Encoding::Detection Encoding::Detect(std::string_view bytes, std::optional<TextEncoding> parent) {
	auto startsWith = [&bytes](std::initializer_list<unsigned char> bom) {
		if (bytes.size() < bom.size()) { return false; }
		size_t i = 0;
		for (unsigned char b : bom) {
			if ((unsigned char)bytes[i++] != b) { return false; }
		}
		return true;
	};
	if (startsWith({ 0xEF, 0xBB, 0xBF })) { return Detection{ TextEncoding::Utf8, Basis::Bom }; }
	if (startsWith({ 0xFF, 0xFE })) { return Detection{ TextEncoding::Utf16LE, Basis::Bom }; }
	if (startsWith({ 0xFE, 0xFF })) { return Detection{ TextEncoding::Utf16BE, Basis::Bom }; }

	// TITLE の値に ASCII 以外の文字があれば、それで決める
	if (const auto title = TitleValue(bytes)) {
		const bool ascii = std::all_of(title->begin(), title->end(), [](char c) { return (unsigned char)c < 0x80; });
		if (!ascii) {
			return Detection{ IsValidUtf8(*title) ? TextEncoding::Utf8 : TextEncoding::ShiftJis, Basis::Title };
		}
	}
	if (parent) { return Detection{ *parent, Basis::Parent }; }
	return Detection{ IsValidUtf8(bytes) ? TextEncoding::Utf8 : TextEncoding::ShiftJis, Basis::Content };
}

std::string Encoding::Decode(const std::string& bytes, TextEncoding encoding) {
	switch (encoding) {
	case TextEncoding::Utf16LE:
	case TextEncoding::Utf16BE: {
		const bool bigEndian = encoding == TextEncoding::Utf16BE;
		const size_t start = bytes.size() >= 2 ? 2 : bytes.size(); // BOM
		std::wstring wide;
		wide.reserve(bytes.size() / 2);
		for (size_t i = start; i + 1 < bytes.size(); i += 2) {
			const unsigned char lo = (unsigned char)bytes[bigEndian ? i + 1 : i];
			const unsigned char hi = (unsigned char)bytes[bigEndian ? i : i + 1];
			wide.push_back((wchar_t)((hi << 8) | lo));
		}
		return WideToUtf8(wide);
	}
	case TextEncoding::ShiftJis:
		return FromCodePage(bytes, 932);
	case TextEncoding::Utf8:
	default: {
		const bool bom = bytes.size() >= 3 && (unsigned char)bytes[0] == 0xEF && (unsigned char)bytes[1] == 0xBB && (unsigned char)bytes[2] == 0xBF;
		std::string text = bom ? bytes.substr(3) : bytes;
		// UTF-8 として正しくないところは U+FFFD にする (MultiByteToWideChar が置き換える)
		if (!IsValidUtf8(text)) { text = FromCodePage(text, CP_UTF8); }
		return text;
	}
	}
}

size_t Encoding::BomLength(std::string_view bytes) {
	auto startsWith = [&bytes](std::string_view bom) { return bytes.substr(0, bom.size()) == bom; };
	if (startsWith("\xEF\xBB\xBF")) { return 3; }
	if (startsWith("\xFF\xFE") || startsWith("\xFE\xFF")) { return 2; }
	return 0;
}

std::optional<std::string> Encoding::Encode(const std::string& text, TextEncoding encoding) {
	switch (encoding) {
	case TextEncoding::Utf16LE:
	case TextEncoding::Utf16BE: {
		// (UTF-16 はどの文字も書ける。Windows 以外の wchar_t は UTF-32 なので、BMP の外はサロゲートペアに分ける)
		const bool bigEndian = encoding == TextEncoding::Utf16BE;
		std::string out;
		auto put = [&](unsigned int unit) {
			const char hi = (char)((unit >> 8) & 0xFF), lo = (char)(unit & 0xFF);
			out += bigEndian ? hi : lo;
			out += bigEndian ? lo : hi;
		};
		for (wchar_t c : Utf8ToWide(text)) {
			const auto cp = (unsigned int)c;
			if (cp > 0xFFFF) {
				put(0xD800 + ((cp - 0x10000) >> 10));
				put(0xDC00 + ((cp - 0x10000) & 0x3FF));
			}
			else { put(cp); }
		}
		return out;
	}
	case TextEncoding::ShiftJis: {
		std::optional<std::string> bytes = ToCodePage(text, 932);
		// 変換して戻すと元の文に戻るか (Windows は書けない文字を「?」や似た文字にしてしまうので、戻して比べる)
		if (!bytes || FromCodePage(*bytes, 932) != text) { return std::nullopt; }
		return bytes;
	}
	case TextEncoding::Utf8:
	default:
		return text;
	}
}

#ifndef _WIN32
// ---- Windows 以外: MultiByteToWideChar などの代わり ----
// wchar_t は 32bit (UTF-32)。Shift-JIS (CP932) は iconv で変換する。
// 変換できないところは U+FFFD (置換文字) にする (MultiByteToWideChar と同じ)。
namespace {

void AppendUtf8(std::string& out, char32_t cp) {
	if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) { cp = 0xFFFD; }
	if (cp < 0x80) { out += (char)cp; }
	else if (cp < 0x800) { out += (char)(0xC0 | (cp >> 6)); out += (char)(0x80 | (cp & 0x3F)); }
	else if (cp < 0x10000) { out += (char)(0xE0 | (cp >> 12)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
	else { out += (char)(0xF0 | (cp >> 18)); out += (char)(0x80 | ((cp >> 12) & 0x3F)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
}

// UTF-8 を 1 文字ずつ読む。正しくないバイトは U+FFFD にして 1 バイト進める
std::u32string DecodeUtf8(std::string_view bytes) {
	std::u32string out;
	out.reserve(bytes.size());
	size_t i = 0;
	while (i < bytes.size()) {
		const unsigned char c = (unsigned char)bytes[i];
		int follow = 0;
		char32_t cp = 0;
		if (c < 0x80) { out += c; ++i; continue; }
		if ((c & 0xE0) == 0xC0) { follow = 1; cp = c & 0x1F; }
		else if ((c & 0xF0) == 0xE0) { follow = 2; cp = c & 0x0F; }
		else if ((c & 0xF8) == 0xF0) { follow = 3; cp = c & 0x07; }
		else { out += 0xFFFD; ++i; continue; }
		bool ok = i + follow < bytes.size(); // 途中で切れていない
		for (int k = 1; ok && k <= follow; ++k) {
			const unsigned char next = (unsigned char)bytes[i + k];
			if ((next & 0xC0) != 0x80) { ok = false; break; }
			cp = (cp << 6) | (next & 0x3F);
		}
		if (ok && ((follow == 1 && cp < 0x80) || (follow == 2 && (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF))) ||
			(follow == 3 && (cp < 0x10000 || cp > 0x10FFFF)))) {
			ok = false;
		}
		if (!ok) { out += 0xFFFD; ++i; continue; }
		out += cp;
		i += follow + 1;
	}
	return out;
}

} // namespace

std::string Encoding::FromCodePage(const std::string& bytes, unsigned int codePage) {
	if (bytes.empty()) { return ""; }
	if (codePage == CP_UTF8) {
		std::string out;
		for (char32_t cp : DecodeUtf8(bytes)) { AppendUtf8(out, cp); }
		return out;
	}
	const std::string from = codePage == 932 ? "CP932" : "CP" + NumberParse::ToString(codePage);
	iconv_t cd = iconv_open("UTF-8", from.c_str());
	if (cd == (iconv_t)-1) { return FromCodePage(bytes, CP_UTF8); }
	std::string out;
	std::vector<char> buffer(bytes.size() * 4 + 16);
	char* in = const_cast<char*>(bytes.data());
	size_t inLeft = bytes.size();
	while (inLeft > 0) {
		char* outPtr = buffer.data();
		size_t outLeft = buffer.size();
		const size_t result = iconv(cd, &in, &inLeft, &outPtr, &outLeft);
		out.append(buffer.data(), buffer.size() - outLeft);
		if (result == (size_t)-1) {
			if (errno == E2BIG) { continue; }
			// 変換できないバイト (EILSEQ) と途中で切れた文字 (EINVAL) は U+FFFD にして 1 バイト進める
			AppendUtf8(out, 0xFFFD);
			++in;
			--inLeft;
		}
	}
	iconv_close(cd);
	return out;
}

std::optional<std::string> Encoding::ToCodePage(const std::string& utf8, unsigned int codePage) {
	if (utf8.empty()) { return std::string(); }
	const std::string to = codePage == 932 ? "CP932" : "CP" + NumberParse::ToString(codePage);
	iconv_t cd = iconv_open(to.c_str(), "UTF-8");
	if (cd == (iconv_t)-1) { return std::nullopt; }
	std::string out;
	std::vector<char> buffer(utf8.size() * 2 + 16);
	char* in = const_cast<char*>(utf8.data());
	size_t inLeft = utf8.size();
	bool ok = true;
	while (inLeft > 0) {
		char* outPtr = buffer.data();
		size_t outLeft = buffer.size();
		const size_t result = iconv(cd, &in, &inLeft, &outPtr, &outLeft);
		out.append(buffer.data(), buffer.size() - outLeft);
		if (result == (size_t)-1) {
			if (errno == E2BIG) { continue; }
			ok = false; // 書けない文字 (EILSEQ) か、途中で切れた文字 (EINVAL)
			break;
		}
	}
	iconv_close(cd);
	if (!ok) { return std::nullopt; }
	return out;
}

std::wstring Encoding::Utf8ToWide(const std::string& utf8) {
	std::wstring wide;
	for (char32_t cp : DecodeUtf8(utf8)) { wide += (wchar_t)cp; }
	return wide;
}

std::string Encoding::WideToUtf8(const std::wstring& wide) {
	std::string utf8;
	for (size_t i = 0; i < wide.size(); ++i) {
		char32_t cp = (char32_t)wide[i];
		// UTF-16 のサロゲートペア (Decode の UTF-16 は 16bit ずつ入れてくる) は 1 文字にまとめる
		if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < wide.size()) {
			const char32_t low = (char32_t)wide[i + 1];
			if (low >= 0xDC00 && low <= 0xDFFF) {
				cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
				++i;
			}
		}
		AppendUtf8(utf8, cp);
	}
	return utf8;
}

std::filesystem::path Encoding::ToPath(const std::string& utf8) {
	return std::filesystem::path(utf8); // Windows 以外のパスはバイト列 (UTF-8) のまま
}

std::string Encoding::FromPath(const std::filesystem::path& path) {
	return path.string();
}

#else
std::string Encoding::FromCodePage(const std::string& bytes, unsigned int codePage) {
	if (bytes.empty()) { return ""; }
	const int length = MultiByteToWideChar(codePage, 0, bytes.data(), (int)bytes.size(), nullptr, 0);
	std::wstring wide(length, L'\0');
	MultiByteToWideChar(codePage, 0, bytes.data(), (int)bytes.size(), wide.data(), length);
	return WideToUtf8(wide);
}

std::optional<std::string> Encoding::ToCodePage(const std::string& utf8, unsigned int codePage) {
	if (utf8.empty()) { return std::string(); }
	const std::wstring wide = Utf8ToWide(utf8);
	BOOL usedDefault = FALSE;
	const int length = WideCharToMultiByte(codePage, WC_NO_BEST_FIT_CHARS, wide.data(), (int)wide.size(), nullptr, 0, nullptr, &usedDefault);
	if (length <= 0) { return std::nullopt; }
	std::string bytes((size_t)length, '\0');
	WideCharToMultiByte(codePage, WC_NO_BEST_FIT_CHARS, wide.data(), (int)wide.size(), bytes.data(), length, nullptr, &usedDefault);
	if (usedDefault) { return std::nullopt; } // 書けない文字があった (既定の文字 "?" にした)
	return bytes;
}

std::wstring Encoding::Utf8ToWide(const std::string& utf8) {
	if (utf8.empty()) { return L""; }
	const int length = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), (int)utf8.size(), nullptr, 0);
	std::wstring wide(length, L'\0');
	MultiByteToWideChar(CP_UTF8, 0, utf8.data(), (int)utf8.size(), wide.data(), length);
	return wide;
}

std::string Encoding::WideToUtf8(const std::wstring& wide) {
	if (wide.empty()) { return ""; }
	const int length = WideCharToMultiByte(CP_UTF8, 0, wide.data(), (int)wide.size(), nullptr, 0, nullptr, nullptr);
	std::string utf8(length, '\0');
	WideCharToMultiByte(CP_UTF8, 0, wide.data(), (int)wide.size(), utf8.data(), length, nullptr, nullptr);
	return utf8;
}

std::filesystem::path Encoding::ToPath(const std::string& utf8) {
	return std::filesystem::path(Utf8ToWide(utf8));
}

std::string Encoding::FromPath(const std::filesystem::path& path) {
	return WideToUtf8(path.wstring());
}

#endif

void Dialog::Show(const std::string& text, const std::string& caption, Icon icon) {
	const sys::MessageKind kind = icon == Icon::Error ? sys::MessageKind::Error
		: icon == Icon::Warning ? sys::MessageKind::Warning : sys::MessageKind::Information;
	sys::ShowMessage(text, caption, kind);
}

void Dialog::Notify(const std::string& text, const std::string& caption, bool quiet) {
	if (quiet) { sys::Log("notice [" + caption + "] " + text); }
	else { sys::PostNotice(text, caption, sys::MessageKind::Warning); }
}

bool Dialog::Confirm(const std::string& text, const std::string& caption, const Localization& lang) {
	return sys::Confirm(text, caption, lang.Tr("キャンセル"));
}

bool Dialog::AskRetry(const std::string& text, const std::string& caption, const Localization& lang) {
	return sys::AskRetry(text, caption, lang.Tr("再試行"), lang.Tr("戻る"));
}

std::string Encoding::SiblingPath(const std::string& file, const std::string& relative) {
#ifndef _WIN32
	std::string normalized = relative;
	std::replace(normalized.begin(), normalized.end(), '\\', '/');
#else
	const std::string& normalized = relative;
#endif
	return FromPath(ToPath(file).parent_path() / ToPath(normalized));
}

} // namespace tmg
