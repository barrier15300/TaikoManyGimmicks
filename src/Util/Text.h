#pragma once
#include "PlatformBase.h"

namespace tmg {

// 文字列ユーティリティ (旧 ExLib の removecommentout / strtrim / split / getnumstring / stob / double_to_string)
class Text {
public:
	Text() = delete;

	// "//" 以降を取り除く
	static std::string RemoveComment(std::string str);
	// RemoveComment / Trim と同じだが、文字列を作らずに元の文字列の一部分を返す
	static std::string_view RemoveCommentView(std::string_view str);
	static std::string_view TrimView(std::string_view str);

	// 前後の半角スペースとタブを取り除く
	static std::string Trim(std::string str);

	// 大文字小文字を問わずに比べる・小文字にする (std::tolower。setlocale(".UTF-8") の下で 1 バイトずつ)
	static bool EqualsIgnoreCase(std::string_view a, std::string_view b);
	static bool StartsWithIgnoreCase(std::string_view text, std::string_view prefix);
	// needle が text の中で最初に現れる位置 (大文字小文字を問わない。無ければ npos。needle が空なら 0)
	static size_t FindIgnoreCase(std::string_view text, std::string_view needle);
	static std::string ToLower(std::string_view text);

	// delim で分割する。空要素は捨てる
	static std::vector<std::string> Split(const std::string& s, char delim);

	// 数字・'.'・'+'・'-' だけを抜き出す
	static std::string ExtractNumber(const std::string& str);

	// "true" / "false" / "1" / "0" のときだけ out を書き換える (それ以外は何もしない)
	static void ParseBoolInto(bool& out, const std::string& str);
	// "true" / "false" (ignoreCase なら大文字小文字を問わない)、acceptDigits なら "1" / "0" も読む。ほかは nullopt (前後の空白は取らない)
	// (読む場所ごとに決まりが違うので、呼ぶ側が選ぶ: 設定は大文字小文字を問わず 1 / 0 も、スキンは小文字の true / false だけ)
	static std::optional<bool> ParseBool(std::string_view text, bool ignoreCase, bool acceptDigits);

	// 固定小数点で digit 桁まで文字列化する
	static std::string FromDouble(double d, int digit = 32);

	// str が prefix で始まるか (旧コードの str.find(prefix) == 0 と同じ判定)
	static bool StartsWith(const std::string& str, std::string_view prefix);

	// "Key:Value" 形式の行から最初の ':' より後ろ / 前を取り出す (':' が無い場合は行全体)
	static std::string AfterColon(const std::string& line);
	static std::string BeforeColon(const std::string& line);
};

} // namespace tmg
