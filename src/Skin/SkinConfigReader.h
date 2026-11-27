#pragma once
#include "Platform.h"
#include <nlohmann/json.hpp>

namespace tmg {

class Localization;

// skinconfig.json を読む
//
// 名前ごとの読み方 (Field) を並べて Object に渡す。読めない値・知らない名前は、知らせる文を warnings に足して、入れる先は変えない (落とさない)。
// 作った読み方 (Read) は、この SkinConfigReader と入れる先が生きている間だけ使う。
class SkinConfigReader {
public:
	using Json = nlohmann::ordered_json;
	// 1 つの値を読む (where: 知らせに出す場所。"Playing.Image.NOTE" など。全体なら空)
	using Read = std::function<void(const Json& value, const std::string& where)>;
	class Field {
	public:
		std::string name;
		Read read;
	};
	using Fields = std::vector<Field>;

	SkinConfigReader(const Localization& lang, std::string path, std::vector<std::string>& warnings)
		: lang_(lang), path_(std::move(path)), warnings_(warnings) {}

	// ファイルを読む (UTF-8。// と /* */ のコメントを書ける)。無い・JSON として読めないなら、知らせて nullopt
	std::optional<Json> Parse() const;

	// { … }: 中の名前ごとに読む
	Read Object(Fields fields) const;
	// { … } か、single の値だけ
	Read ObjectOr(std::string single, Fields fields) const;

	Read Text(std::string& dst) const;
	// 範囲の外・数でない値は不正 (Integer は小数を切り捨てる)
	Read Integer(int& dst, int minimum, int maximum) const;
	Read Number(double& dst, double minimum = -DBL_MAX) const;
	// [ "名前", … ]
	Read Names(std::optional<std::vector<std::string>>& dst) const;

	// 知らせる (「ファイル の where: message」の形で warnings に足す。message は訳した文)
	void Warn(const std::string& where, const std::string& message) const;
	// 知らせる文の訳
	const Localization& Lang() const { return lang_; }
	// 有限の数 (数でなければ nullopt)
	static std::optional<double> AsNumber(const Json& value);

private:
	static std::string Join(const std::string& where, const std::string& name) { return where.empty() ? name : where + "." + name; }
	void ReadFields(const Fields& fields, const Json& object, const std::string& where) const;
	// 値が不正: 初めの値 (fallback) を使う、と知らせる
	void Reject(const Json& value, const std::string& where, double fallback) const;

	const Localization& lang_;
	std::string path_;
	std::vector<std::string>& warnings_;
};

} // namespace tmg
