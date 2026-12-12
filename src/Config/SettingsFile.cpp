#include "Config/SettingsFile.h"
#include "Util/FileIo.h"
#include "Util/Encoding.h"
#include "Util/Localization.h"
#include "Util/NumberParse.h"
#include <chrono>
#include <iterator>
#include <random>
#include <nlohmann/json.hpp>

namespace tmg {

namespace {

using Json = nlohmann::ordered_json;

// 読んだ文字数を数える入力 (sax_parse に渡す)。値を読んだ時点で、文字列のどこまで読んだかを知るために使う
class CountingIterator {
public:
	using iterator_category = std::forward_iterator_tag;
	using value_type = char;
	using difference_type = std::ptrdiff_t;
	using pointer = const char*;
	using reference = const char&;

	CountingIterator() = default;
	CountingIterator(const char* p, const char* base, std::size_t* count) : p_(p), base_(base), count_(count) {}
	reference operator*() const { return *p_; }
	CountingIterator& operator++() {
		++p_;
		if (count_ != nullptr) { *count_ = (std::size_t)(p_ - base_); }
		return *this;
	}
	CountingIterator operator++(int) {
		CountingIterator old = *this;
		++*this;
		return old;
	}
	bool operator==(const CountingIterator& other) const { return p_ == other.p_; }

private:
	const char* p_ = nullptr;
	const char* base_ = nullptr;
	std::size_t* count_ = nullptr;
};

// JSON を読めたところまで組み立てる SAX (nlohmann::json::sax_parse に渡す)。
// 書き間違いがあると sax_parse はそこで止まるが、それまでに読んだ値は root に残る
class PartialJsonBuilder {
public:
	PartialJsonBuilder(const std::string& text, const std::size_t& readCount) : text_(text), readCount_(readCount) {}

	Json root;
	bool failed = false;
	std::string errorText;

	bool null() { Put(Json(nullptr), Glued(false)); return true; }
	bool boolean(bool value) { Put(Json(value), Glued(false)); return true; }
	bool number_integer(Json::number_integer_t value) { Put(Json(value), Glued(true)); return true; }
	bool number_unsigned(Json::number_unsigned_t value) { Put(Json(value), Glued(true)); return true; }
	bool number_float(Json::number_float_t value, const Json::string_t&) { Put(Json(value), Glued(true)); return true; }
	bool string(Json::string_t& value) { Put(Json(value), Glued(false)); return true; }
	bool binary(Json::binary_t& value) { Put(Json(value), Glued(false)); return true; }
	bool start_object(std::size_t) { stack_.push_back(Put(Json::object(), false, false)); return true; }
	bool end_object() { stack_.pop_back(); lastScalar_ = false; return true; }
	bool start_array(std::size_t) { stack_.push_back(Put(Json::array(), false, false)); return true; }
	bool end_array() { stack_.pop_back(); lastScalar_ = false; return true; }
	bool key(Json::string_t& name) {
		key_ = name;
		lastScalar_ = false;
		return true;
	}
	bool parse_error(std::size_t, const std::string&, const nlohmann::json::exception& error) {
		failed = true;
		errorText = error.what();
		// "JudgeGood": 3x の 3 や、途中で切れたファイルの最後の数のように、書き間違いとつながっていた値は、
		// 途中までしか読めていないかもしれないので使わない
		if (lastScalar_ && lastGlued_ && !stack_.empty()) {
			Json& parent = *stack_.back();
			if (parent.is_object()) { parent.erase(lastKey_); }
			else if (parent.is_array() && !parent.empty()) { parent.erase(parent.size() - 1); }
		}
		return false;
	}

private:
	// 今読んだ値のすぐ後ろが、空白・区切り (, ] } とコメントの /) でないか。
	// 数は、終わりを知るために次の 1 文字 (ファイルの終わりなら無し) まで読んでから届くので、最後に読んだ文字を見る。
	// 文字列・true などは最後の文字まで読んで届くので、次の文字を見る (ファイルの終わりなら、値は全部読めている)
	bool Glued(bool number) const {
		if (number) {
			if (readCount_ == 0) { return true; }
			const char last = text_[readCount_ - 1];
			// 最後に読んだ文字が数の一部なら、ファイルの終わりで切れている (かつながっている)
			return std::string_view(" \t\r\n,]}/").find(last) == std::string_view::npos;
		}
		if (readCount_ >= text_.size()) { return false; }
		return std::string_view(" \t\r\n,]}/").find(text_[readCount_]) == std::string_view::npos;
	}

	// 値を今の入れ物 (オブジェクトなら直前の名前、配列なら末尾) に置き、置いた場所を返す。
	// 入れ物の中の場所は、その入れ物に次の値を置くまで (= 子を読み終えるまで) 変わらない
	Json* Put(Json value, bool glued, bool scalar = true) {
		lastScalar_ = scalar;
		lastGlued_ = glued;
		if (stack_.empty()) {
			root = std::move(value);
			return &root;
		}
		Json& parent = *stack_.back();
		if (parent.is_object()) {
			lastKey_ = key_;
			Json& slot = parent[key_];
			slot = std::move(value);
			return &slot;
		}
		parent.push_back(std::move(value));
		return &parent.back();
	}

	const std::string& text_;
	const std::size_t& readCount_;
	std::vector<Json*> stack_;
	std::string key_;
	std::string lastKey_;
	bool lastScalar_ = false;
	bool lastGlued_ = false;
};

// 読めないところの一覧 (表示用。長すぎるとダイアログに収まらないので、先頭の 20 件まで)
std::string ProblemList(const std::vector<std::string>& problems, const Localization& lang) {
	constexpr size_t kMaxShown = 20;
	std::string text;
	for (size_t i = 0; i < problems.size() && i < kMaxShown; ++i) { text += "\n- " + problems[i]; }
	if (problems.size() > kMaxShown) { text += "\n- " + lang.Format("ほか {0} 件", problems.size() - kMaxShown); }
	return text;
}

} // namespace

std::string SettingsFile::Load(GameConfig& config, KeyConfig& keys, const Localization& lang, const std::string& path) {
	backupPending_.clear();
	const std::filesystem::path file = Encoding::ToPath(path);
	std::error_code error;
	if (!std::filesystem::exists(file, error)) {
		// 初めての起動か、旧版からの移行: 旧ファイルがあれば読んでから config.json を作る
		config.LoadLegacyIni(LegacyConfigPath);
		keys.LoadLegacyIni(LegacyKeyConfigPath);
		Save(config, keys, lang, path);
		return "";
	}

	std::vector<std::string> problems;
	if (!Read(file, config, keys, lang, problems)) {
		backupPending_ = path; // 読めなかった中身を上書きで失わないように
		return lang.Format("{0} を開けませんでした (既定の設定で起動します。保存するときは、先に元のファイルの写しを残します)", path);
	}
	if (problems.empty()) { return ""; }

	backupPending_ = path;
	return lang.Format("{0} に読めないところがありました。読めた設定を使い、読めなかったところは既定値にします。\n"
		"設定を保存するときは、先に元のファイルを {0}.bak などに写して残します。\n", path) + ProblemList(problems, lang);
}

std::string SettingsFile::Reload(GameConfig& config, KeyConfig& keys, const Localization& lang, const std::string& path) {
	const std::filesystem::path file = Encoding::ToPath(path);
	std::error_code error;
	if (!std::filesystem::exists(file, error)) { return lang.Format("{0} がありません", path); }
	std::vector<std::string> problems;
	if (!Read(file, config, keys, lang, problems)) { return lang.Format("{0} を開けませんでした", path); }
	if (problems.empty()) {
		backupPending_.clear(); // (起動したときに読めなかったファイルでも、直してあれば写さずに上書きしてよい)
		return "";
	}
	backupPending_ = path; // (今の設定を保存するときに、直している途中のファイルを失わないように)
	return lang.Format("{0} に読めないところがあったので、読み直しませんでした (今の設定のまま)。\n"
		"設定を保存するときは、先に元のファイルを {0}.bak などに写して残します。\n", path) + ProblemList(problems, lang);
}

bool SettingsFile::Read(const std::filesystem::path& file, GameConfig& config, KeyConfig& keys, const Localization& lang, std::vector<std::string>& problems) {
	const std::optional<std::string> read = FileIo::ReadFileBytes(file);
	if (!read) { return false; }
	const std::string& text = *read;

	// コメント (// と /* */) を許す。先頭の UTF-8 の BOM は nlohmann::json が読み飛ばす
	std::size_t readCount = 0;
	PartialJsonBuilder builder(text, readCount);
	Json::sax_parse(CountingIterator(text.data(), text.data(), &readCount), CountingIterator(text.data() + text.size(), text.data(), nullptr),
		&builder, Json::input_format_t::json, true, true);

	if (builder.failed) {
		problems.push_back(lang.Format("JSON の書き間違いがあります (そこより後ろは読めません):\n  {0}", builder.errorText));
	}
	const Json& root = builder.root;
	if (root.is_object()) {
		for (const auto& [name, value] : root.items()) {
			if (name == "Config") { config.FromJson(value, lang, &problems); }
			else if (name == "KeyConfig") { keys.FromJson(value, lang, &problems); }
			else if (name == "SkinSettings") { config.SkinSettingsFromJson(value, lang, &problems); }
			else { problems.push_back(lang.Format("{0}: 知らない名前です", name)); }
		}
	}
	else if (!builder.failed || !root.is_null()) {
		problems.push_back(lang.Tr("中身がオブジェクト ({ … }) ではありません"));
	}
	return true;
}

std::filesystem::path SettingsFile::Backup(const std::filesystem::path& target) {
	// 前の写しは上書きしない: config.json.bak、config.json.bak-2、config.json.bak-3、…
	std::error_code error;
	for (int i = 1; i <= 1000; ++i) {
		std::filesystem::path backup = target;
		backup += i == 1 ? std::string(".bak") : ".bak-" + NumberParse::ToString(i);
		if (std::filesystem::exists(backup, error)) { continue; }
		if (std::filesystem::copy_file(target, backup, std::filesystem::copy_options::none, error) && !error) { return backup; }
		return {};
	}
	return {};
}

bool SettingsFile::Save(const GameConfig& config, const KeyConfig& keys, const Localization& lang, const std::string& path, std::string* notice) {
	if (notice != nullptr) { notice->clear(); }
	nlohmann::ordered_json root = nlohmann::ordered_json::object();
	root["Config"] = config.ToJson();
	root["KeyConfig"] = keys.ToJson();
	if (!config.SkinSettings.empty()) { root["SkinSettings"] = config.SkinSettingsToJson(); }
	// 文字列に UTF-8 として正しくないところがあれば U+FFFD にして書く (dump は例外を投げない)
	const std::string text = root.dump(2, ' ', false, nlohmann::ordered_json::error_handler_t::replace) + "\n";

	const std::filesystem::path target = Encoding::ToPath(path);
	std::error_code error;
	// 読めないところがあった元のファイルは、上書きする前に写しを残す
	if (!backupPending_.empty() && backupPending_ == path && std::filesystem::exists(target, error)) {
		const std::filesystem::path backup = Backup(target);
		if (backup.empty()) {
			if (notice != nullptr) { *notice = lang.Format("{0} の写しを残せなかったので、上書きしませんでした", path); }
			return false;
		}
		backupPending_.clear();
		if (notice != nullptr) { *notice = lang.Format("読めないところがあった元の {0} を {1} に残しました", path, Encoding::FromPath(backup.filename())); }
	}

	// 一時ファイルに書いてから置き換える (途中で失敗しても元のファイルを壊さない)
	std::filesystem::path temporary = target;
	temporary += ".tmp-" + NumberParse::ToString((long long)std::chrono::steady_clock::now().time_since_epoch().count()) +
		"-" + NumberParse::ToString(std::random_device{}());
	return FileIo::WriteFileAtomic(target, text, temporary);
}

} // namespace tmg
