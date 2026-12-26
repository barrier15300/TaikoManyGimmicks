#pragma once
#include "Platform.h"
#include "Util/Localization.h"
#include "Util/NumberParse.h"

namespace tmg {

// 譜面読み込みのエラーの種類 (BaseTaikoProject の error_code に相当)
enum class ChartError {
	ReadError,      // ファイルを開けない
	ParseError,     // 値や命令の書き方がおかしい
	CourseNotFound, // 選んだコースが譜面に無い
	Canceled,       // 読み込みを途中で止めた (終了するとき・読み込み画面の Esc。ダイアログは出さない)
};

// 譜面読み込みのエラー内容 (BaseTaikoProject の diagnosis に相当)
//   どのファイルの何行目・何文字目で、何が起きたか
class ChartDiagnosis {
public:
	ChartDiagnosis() = default;
	ChartDiagnosis(ChartError code, std::string path, int line = 0, int column = 0)
		: code(code), path(std::move(path)), line(line), column(column) {}

	// 何が起きたか。text は訳した文か、訳す文 (TrKey。{0}… に args を入れる。訳は Describe で)
	ChartDiagnosis& Message(std::string text, std::vector<std::string> args = {}) {
		message = std::move(text);
		messageArgs = std::move(args);
		return *this;
	}

	// 何が起きたかだけの文 (場所は入れない。譜面エディターの行の印に出す)
	std::string Reason(const Localization& lang) const {
		if (!message.empty()) { return messageArgs.empty() ? lang.Tr(message) : lang.FormatList(message, messageArgs); }
		switch (code) {
		case ChartError::ReadError:      return lang.Tr("読み込むことができませんでした");
		case ChartError::CourseNotFound: return lang.Tr("選んだコースがありません");
		case ChartError::Canceled:       return lang.Tr("譜面の読み込みを止めました");
		default:                         return lang.Tr("よろしくない書き方をしています");
		}
	}

	// ダイアログに出す文章
	std::string Describe(const Localization& lang) const {
		std::string where = path;
		if (line > 0) {
			where = column > 0 ? lang.Format("{0}\nの {1}行目 {2}文字目", path, line, column) : lang.Format("{0}\nの {1}行目", path, line);
		}
		std::string text;
		switch (code) {
		case ChartError::ReadError:      text = lang.Format("{0}\nを読み込むことができませんでした", where); break;
		case ChartError::ParseError:     text = lang.Format("{0}\nでよろしくない書き方をしています", where); break;
		case ChartError::CourseNotFound: text = lang.Format("{0}\nに選んだコースがありません", where); break;
		case ChartError::Canceled:       text = lang.Tr("譜面の読み込みを止めました"); break;
		}
		// (訳した後の文は鍵に無いので Tr を通してもそのまま。{ を含むかもしれないので、args が無ければ埋めない)
		if (!message.empty()) { text += "\n(" + (messageArgs.empty() ? lang.Tr(message) : lang.FormatList(message, messageArgs)) + ")"; }
		return text;
	}

	ChartError code = ChartError::ParseError;
	std::string path;
	int line = 0;   // 1 から。0 は行に関係しないエラー
	int column = 0; // 1 から。0 は不明
	std::string message;
	std::vector<std::string> messageArgs;
};

// 読めたが、書き間違いかもしれない所 (知らない命令など。譜面エディターの書き方の確かめだけが使う。演奏では何も出さない)。
// 同じ行を何度読んでも (#LOOP・取り込んだファイル・コースごとの読み込み) 1 つにまとめる
class ChartNotices {
public:
	void Add(ChartDiagnosis notice) {
		std::pair<std::string, int> at(notice.path, notice.line);
		items_.try_emplace(std::move(at), std::move(notice));
	}
	const std::map<std::pair<std::string, int>, ChartDiagnosis>& Items() const { return items_; } // (ファイルと行の順)

private:
	std::map<std::pair<std::string, int>, ChartDiagnosis> items_;
};

// 値またはエラー (BaseTaikoProject の Result<T, diagnosis> に相当)
template<class T>
class ChartResult {
public:
	ChartResult(T value) : data_(std::move(value)) {}
	ChartResult(ChartDiagnosis error) : data_(std::move(error)) {}

	bool IsOk() const { return std::holds_alternative<T>(data_); }
	explicit operator bool() const { return IsOk(); }

	T& Value() { return std::get<T>(data_); }
	const T& Value() const { return std::get<T>(data_); }
	T& operator*() { return Value(); }
	const T& operator*() const { return Value(); }
	T* operator->() { return &Value(); }
	const T* operator->() const { return &Value(); }

	const ChartDiagnosis& Error() const { return std::get<ChartDiagnosis>(data_); }

private:
	std::variant<T, ChartDiagnosis> data_;
};

// 値を持たない版 (成功かエラーか)
template<>
class ChartResult<void> {
public:
	ChartResult() = default; // 成功
	ChartResult(ChartDiagnosis error) : error_(std::move(error)) {}

	bool IsOk() const { return !error_.has_value(); }
	explicit operator bool() const { return IsOk(); }
	const ChartDiagnosis& Error() const { return *error_; }

private:
	std::optional<ChartDiagnosis> error_;
};

} // namespace tmg
