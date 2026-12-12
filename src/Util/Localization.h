#pragma once
#include "PlatformBase.h"

namespace tmg {

// 訳す文の目印 (何もしない)。設定の表のように、文を一度変数に入れてから画面に出すところで Tr を通すものに付けておくと、
// tools/UpdateLanguageKeys.py が訳す文として拾う (Tr("…")・Format("…", …) に直接書いた文は付けなくても拾う)
constexpr const char* TrKey(const char* text) { return text; }

// 画面に出す言葉の訳 (Languages/<言語>.json)
//
// 鍵は日本語の文そのもの (コードに書いてある文)。訳が無ければ鍵 (日本語) をそのまま返すので、訳は少しずつ足していける。
// 文を組み合わせるところは、穴あきの文 ("{0} を {1} にしました") を鍵にして Format で埋める (言葉によって語順が変わるため)。
// 設定の表 (GameConfig::Settings) などの文は日本語のまま持ち、画面に出すところで Tr を通す。
//
// ファイル (UTF-8 の JSON):
//   { "Name": "English", "Strings": { "日本語の文": "訳", … } }
//   ja.json は訳を持たない (全部の鍵を並べた、ほかの言語を作るときのひな形。tools/UpdateLanguageKeys.py が作る)
// スレッド: どのスレッドから Tr・Format を呼んでもよい (譜面を読むスレッド・譜面エディターの裏のスレッドも使う)。
//   Load は訳の表を作り終えてから入れ替えるので、ほかのスレッドが Tr を呼んでいる間に言語を変えてもよい (Load とCode はメインスレッドから)
class Localization {
public:
	// 言語のファイルを置くフォルダ (作業フォルダからの相対)
	static inline const std::filesystem::path Folder = L"Languages";
	// 既定の言語 (コードに書いてある言葉。ファイルが無くても使える)
	static inline constexpr std::string_view DefaultCode = "ja";

	// code (ファイル名の拡張子を除いた部分。"en" など) の訳を読む。読めなければ false (error に理由。訳は空になり、日本語のまま出る)
	bool Load(const std::string& code, std::string& error);
	const std::string& Code() const { return code_; }

	// 訳 (無ければ text のまま)
	std::string Tr(std::string_view text) const;
	// 穴あきの文の訳に、{0}・{1}… の順に args を入れる ({{ と }} は { と })
	template<class... Args>
	std::string Format(std::string_view text, const Args&... args) const {
		const std::array<std::string, sizeof...(Args)> values{ ToText(args)... };
		return Fill(Tr(text), values.data(), values.size());
	}

	// Format と同じ。args を並びで渡す (文と値を先に作っておき、画面に出すところで訳すとき。ChartDiagnosis など)
	std::string FormatList(std::string_view text, const std::vector<std::string>& args) const {
		return Fill(Tr(text), args.data(), args.size());
	}

	// Languages フォルダにある言語 (コードと、ファイルに書いてある名前)。ja は無くても入れる
	class Available {
	public:
		std::string code;
		std::string name;
	};
	static std::vector<Available> List();

private:
	static std::string ToText(const std::string& value) { return value; }
	static std::string ToText(std::string_view value) { return std::string(value); }
	static std::string ToText(const char* value) { return value != nullptr ? std::string(value) : std::string(); }
	template<class T>
	static std::string ToText(const T& value) requires std::is_arithmetic_v<T> {
		if constexpr (std::is_floating_point_v<T>) { return std::format("{}", value); }
		else { return std::to_string(value); }
	}
	static std::string Fill(const std::string& pattern, const std::string* values, size_t count);

	using Table = std::unordered_map<std::string, std::string>;

	std::string code_{ DefaultCode };
	std::atomic<std::shared_ptr<const Table>> strings_; // 訳の表 (無ければ日本語のまま)。作り終えたものを入れ替える
};

} // namespace tmg
