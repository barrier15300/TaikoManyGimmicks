#pragma once
#include "Platform.h"

namespace tmg {

class Localization;

// ファイルの文字コード
enum class TextEncoding {
	Utf8,
	Utf16LE, // BOM があるときだけ
	Utf16BE, // BOM があるときだけ
	ShiftJis, // CP932
};

// 文字コード変換
//
// このプログラムの中の文字列はすべて UTF-8 で扱う (SDL3 も UTF-8)。
// ファイルから読んだ文字列は ToUtf8() で UTF-8 にそろえる。文字コードは Detect() で決める:
//   1. BOM があればそれ (UTF-8 / UTF-16 LE / UTF-16 BE)
//   2. TITLE ヘッダー (行頭の "TITLE:" の値。// 以降のコメントは除く) に ASCII 以外の文字があれば、
//      その値が UTF-8 として正しいかで UTF-8 / Shift-JIS (譜面ファイル。ASCII だけのタイトルでは決められない)
//   3. parent があればそれ (#INCLUDE 先: 読み込み元のファイルが TITLE で決めた文字コードを引き継ぐ)
//   4. ファイル全体が UTF-8 として正しいかで UTF-8 / Shift-JIS
// UTF-8 と決まったのに UTF-8 として正しくないところがあれば、そこだけ U+FFFD (置換文字) にする。
// ("TITLE:" や ":" "//" "\n" は Shift-JIS の 2 バイト文字の 2 バイト目には現れないので、変換前のバイト列のまま探せる)
class Encoding {
public:
	Encoding() = delete;

	// どれで文字コードを決めたか
	enum class Basis {
		Bom,
		Title,
		Parent,
		Content,
	};
	class Detection {
	public:
		TextEncoding encoding = TextEncoding::Utf8;
		Basis basis = Basis::Content;
		// TITLE で決めたか、それを引き継いだか (#INCLUDE 先に引き継ぐ)
		bool FromTitle() const { return basis == Basis::Title || basis == Basis::Parent; }
	};

	static Detection Detect(std::string_view bytes, std::optional<TextEncoding> parent = std::nullopt);
	// bytes を encoding として UTF-8 にする (BOM は除く)
	static std::string Decode(const std::string& bytes, TextEncoding encoding);
	static std::string ToUtf8(const std::string& bytes) { return Decode(bytes, Detect(bytes).encoding); }
	// Decode の逆: UTF-8 の text を encoding のバイト列にする (BOM は付けない)。
	// その文字コードで書けない文字があれば (Shift-JIS に無い文字など。変換して戻すと元に戻らなければ) nullopt
	static std::optional<std::string> Encode(const std::string& text, TextEncoding encoding);
	// bytes の先頭の BOM (UTF-8 / UTF-16 LE / UTF-16 BE) のバイト数 (無ければ 0)
	static size_t BomLength(std::string_view bytes);
	// TITLE ヘッダーの値 (変換前のバイト列のまま。前後の空白とコメントは除く)。#START より前に無ければ nullopt
	static std::optional<std::string_view> TitleValue(std::string_view bytes);

	static bool IsValidUtf8(std::string_view bytes);

	static std::wstring Utf8ToWide(const std::string& utf8);
	static std::string WideToUtf8(const std::wstring& wide);

	// UTF-8 文字列 ⇔ std::filesystem::path
	// (std::filesystem::path(std::string) は ANSI コードページとして解釈してしまうため、必ずこちらを使う)
	static std::filesystem::path ToPath(const std::string& utf8);
	static std::string FromPath(const std::filesystem::path& path);
	// file (UTF-8) と同じフォルダにある relative (譜面の WAVE: や #INCLUDE の値) のパス (UTF-8)。
	// "\\" で連結せず std::filesystem::path で組み立てる。譜面は Windows で書かれていることが多いので、
	// Windows 以外では relative の '\\' もフォルダの区切りとして扱う (Linux ではファイル名の一部になってしまうため)
	static std::string SiblingPath(const std::string& file, const std::string& relative);

private:
	static std::string FromCodePage(const std::string& bytes, unsigned int codePage);
	// UTF-8 → コードページ (書けない文字があれば nullopt。Windows は WideCharToMultiByte、ほかは iconv)
	static std::optional<std::string> ToCodePage(const std::string& utf8, unsigned int codePage);
};

// 知らせ・確かめのダイアログを出す (ゲームの画面の中に描く。sys::ShowMessage など。選ぶまで戻らない。メインスレッドから)
class Dialog {
public:
	Dialog() = delete;
	enum class Icon { Information, Warning, Error };
	static void Show(const std::string& text, const std::string& caption, Icon icon = Icon::Information);
	// 知らせ (警告)。止めずに画面の下に出す (sys::PostNotice)。quiet なら出さずに、ログにだけ書く (コマンドラインから録画するとき)
	static void Notify(const std::string& text, const std::string& caption, bool quiet);
	// OK / キャンセルを選ばせる。OK なら true (lang: ボタンの文字の訳)
	static bool Confirm(const std::string& text, const std::string& caption, const Localization& lang);
	// エラーを出して、再試行するか (再試行 / 戻る) を選ばせる。再試行なら true (lang: ボタンの文字の訳)
	static bool AskRetry(const std::string& text, const std::string& caption, const Localization& lang);
};

} // namespace tmg
