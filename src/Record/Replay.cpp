#include "Record/Replay.h"
#include "Config/GameConfig.h"
#include "Util/Encoding.h"
#include "Util/FileIo.h"
#include "Util/Localization.h"
#include "Util/NumberParse.h"
#include "Util/Text.h"
#include "Util/TextFileReader.h"

namespace tmg {

namespace {

// rest の頭から数を 1 つ読み (前の空白は飛ばす。数はロケールに依らない NumberParse で読む)、その後ろへ進める。読めなければ false
template <class Number>
bool TakeNumber(std::string_view& rest, Number& value) {
	while (!rest.empty() && (rest.front() == ' ' || rest.front() == '\t')) { rest.remove_prefix(1); }
	size_t length = 0;
	if constexpr (std::is_floating_point_v<Number>) { length = NumberParse::PrefixFloat(rest, value); }
	else { length = NumberParse::PrefixInteger(rest, value); }
	rest.remove_prefix(length);
	return length > 0;
}

} // namespace

std::string Replay::Result::Describe(const Localization& lang) const {
	return lang.Format("良{0} 可{1} 不可{2} 連打{3}", good, ok, bad, roll) + (maxCombo >= 0 ? lang.Format(" 最大コンボ{0}", maxCombo) : std::string()) +
		lang.Format(" スコア{0}", score);
}

bool Replay::HasPlayerInput() const {
	if (!autoAtStart) { return true; }
	return std::any_of(events.begin(), events.end(), [](const Event& e) { return e.kind == Event::Kind::AutoOff; });
}

std::vector<std::pair<std::string, std::string>> Replay::SettingsOf(const GameConfig& config, GameEnvironment environment) {
	std::vector<std::pair<std::string, std::string>> settings;
	for (const std::string_view name : SettingNames) {
		if (name == "EnvironmentMode") { settings.emplace_back(name, GameConfig::EnvironmentName(environment)); }
		else if (auto value = config.ValueOf(std::string(name))) { settings.emplace_back(name, *value); }
	}
	return settings;
}

std::string Replay::HashOf(const std::string& path) {
	std::ifstream in(Encoding::ToPath(path), std::ios::binary);
	if (!in) { return ""; }
	uint64_t hash = 14695981039346656037ull;
	char buffer[65536];
	while (in) {
		in.read(buffer, sizeof(buffer));
		const std::streamsize count = in.gcount();
		for (std::streamsize i = 0; i < count; ++i) {
			hash ^= (unsigned char)buffer[i];
			hash *= 1099511628211ull;
		}
	}
	return std::format("{:016x}", hash);
}

std::string Replay::SafeFileName(const std::string& name) {
	std::string result;
	int characters = 0;
	for (size_t i = 0; i < name.size() && characters < 60;) {
		const unsigned char lead = (unsigned char)name[i];
		const size_t length = lead < 0x80 ? 1 : (lead >> 5) == 0x6 ? 2 : (lead >> 4) == 0xE ? 3 : (lead >> 3) == 0x1E ? 4 : 1;
		if (length == 1) {
			const char c = name[i];
			result += (lead < 0x20 || std::strchr("\\/:*?\"<>|", c) != nullptr) ? '_' : c;
		}
		else {
			result.append(name, i, length);
		}
		i += length;
		++characters;
	}
	while (!result.empty() && (result.back() == ' ' || result.back() == '.')) { result.pop_back(); }
	while (!result.empty() && result.front() == ' ') { result.erase(0, 1); }
	return result.empty() ? std::string("replay") : result;
}

std::string Replay::Now(const char* format) {
	char text[64]{};
	const std::time_t now = std::time(nullptr);
	std::tm local{};
#ifdef _WIN32
	localtime_s(&local, &now);
#else
	localtime_r(&now, &local);
#endif
	std::strftime(text, sizeof(text), format, &local);
	return text;
}

bool Replay::IsReplayPath(const std::filesystem::path& path) {
	std::wstring extension = path.extension().wstring();
	for (wchar_t& c : extension) {
		if (c >= L'A' && c <= L'Z') { c = (wchar_t)(c - L'A' + L'a'); }
	}
	return extension == Extension;
}

std::filesystem::path Replay::PathFor(const std::string& nameOrPath) {
	const std::filesystem::path path = Encoding::ToPath(nameOrPath);
	if (path.extension() == Extension || path.has_parent_path()) { return path; }
	return Folder / Encoding::ToPath(SafeFileName(nameOrPath) + Encoding::FromPath(Extension));
}

// ------------------------------------------------------------
// ファイル
// ------------------------------------------------------------
//   TMGREPLAY 2            … 版 (1 は時刻が ms。読めるが書かない)
//   Title=… / Chart=… / FromDrag=0 / Course=3 / Seed=… / ChartHash=… / Date=… / AutoAtStart=0
//   Setting SongPlaySpeed=1 (SettingNames の数だけ)
//   Result Score=… Good=… Ok=… Bad=… Roll=… Combo=… MaxCombo=… (MaxCombo は無いこともある)
//   Events=<数>
//   H <時刻 (秒)> <打面 0..3>   … 叩いた (0: 左ドン 1: 右ドン 2: 左カ 3: 右カ)
//   A <時刻 (秒)> <1|0>     … オート演奏の切り替え
//   Mouse=<数>
//   M <時刻 (秒)> <x> <y>   … マウスの位置 (ゲームの画面の座標。この行を知らない版は読み飛ばす)
//   Keys=<数>
//   K <時刻 (秒)> <番号> <1|0> … キー・マウスのボタンを押した・離した (番号は FrameInput。キーコードと、256 左・257 右・258 中ボタン。この行・番号を知らない版は読み飛ばす)

bool Replay::Save(const std::filesystem::path& path, std::string& error, const Localization& lang) const {
	std::error_code fsError;
	if (path.has_parent_path()) { std::filesystem::create_directories(path.parent_path(), fsError); }
	// 書きかけのファイルを残さないよう、一時ファイルに書いてから置き換える
	std::filesystem::path temp = path;
	temp += L".tmp";
	std::ostringstream out;
	{
		// (数はロケールに依らない NumberParse で書く。時刻は double を元に戻せる最短の表記)
		auto ToString = [](auto value) { return NumberParse::ToString(value); };
		out << "TMGREPLAY 2\n";
		out << "Title=" << title << "\n";
		out << "Chart=" << chartPath << "\n";
		out << "FromDrag=" << (fromDrag ? "1" : "0") << "\n";
		out << "Course=" << ToString(course) << "\n";
		out << "Seed=" << ToString(seed) << "\n";
		out << "ChartHash=" << chartHash << "\n";
		out << "Date=" << date << "\n";
		out << "AutoAtStart=" << (autoAtStart ? "1" : "0") << "\n";
		for (const auto& [name, value] : settings) { out << "Setting " << name << "=" << value << "\n"; }
		out << "Result Score=" << ToString(result.score) << " Good=" << ToString(result.good) << " Ok=" << ToString(result.ok)
			<< " Bad=" << ToString(result.bad) << " Roll=" << ToString(result.roll) << " Combo=" << ToString(result.combo);
		if (result.maxCombo >= 0) { out << " MaxCombo=" << ToString(result.maxCombo); }
		out << "\n";
		out << "Events=" << ToString(events.size()) << "\n";
		for (const Event& e : events) {
			const int value = e.kind == Event::Kind::Hit ? (int)e.pad : e.kind == Event::Kind::AutoOn ? 1 : 0;
			out << (e.kind == Event::Kind::Hit ? "H " : "A ") << ToString(e.time) << " " << ToString(value) << "\n";
		}
		out << "Mouse=" << ToString(mouse.size()) << "\n";
		for (const MouseMove& m : mouse) { out << "M " << ToString(m.time) << " " << ToString(m.x) << " " << ToString(m.y) << "\n"; }
		out << "Keys=" << ToString(keys.size()) << "\n";
		for (const KeyChange& k : keys) { out << "K " << ToString(k.time) << " " << ToString(k.index) << (k.down ? " 1\n" : " 0\n"); }
	}
	// (書き込み・置き換えのどこで失敗しても一時ファイルは消える)
	if (!FileIo::WriteFileAtomic(path, out.str(), temp)) {
		error = lang.Format("演奏データを保存できませんでした: {0}", Encoding::FromPath(path));
		return false;
	}
	return true;
}

std::optional<Replay> Replay::Load(const std::filesystem::path& path, std::string& error, const Localization& lang) {
	// (書いたときのまま UTF-8 なので、文字コードは変えずに読む。行の終わりの '\r' は TextFileReader が除く)
	const std::optional<std::string> bytes = FileIo::ReadFileBytes(path);
	if (!bytes) {
		error = lang.Format("演奏データがありません: {0}", Encoding::FromPath(path));
		return std::nullopt;
	}
	TextFileReader reader;
	reader.Assign(*bytes);
	Replay replay;
	bool header = false;
	double timeScale = 1; // 版 1 は ms
	bool broken = false;
	for (const std::string_view line : reader.LineViews()) {
		if (!header) {
			header = line == "TMGREPLAY 2" || line == "TMGREPLAY 1";
			if (line == "TMGREPLAY 1") { timeScale = 0.001; }
			if (!header) { break; }
			continue;
		}
		if (line.size() > 2 && (line[0] == 'H' || line[0] == 'A') && line[1] == ' ') {
			// "<時刻> <値>" (後ろの余りは見ない)
			Event e;
			std::string_view rest = line.substr(2);
			double time = 0;
			long value = 0;
			const bool read = TakeNumber(rest, time) && TakeNumber(rest, value);
			e.time = time * timeScale;
			if (!read || !std::isfinite(e.time)) { broken = true; continue; }
			if (line[0] == 'H') {
				if (value < 0 || value > 3) { broken = true; continue; }
				e.kind = Event::Kind::Hit;
				e.pad = (DrumPad)value;
			}
			else {
				e.kind = value != 0 ? Event::Kind::AutoOn : Event::Kind::AutoOff;
			}
			replay.events.push_back(e);
			continue;
		}
		if (line.size() > 2 && line[0] == 'M' && line[1] == ' ') {
			// "<時刻> <x> <y>" (マウスの位置)
			std::string_view rest = line.substr(2);
			MouseMove m;
			double time = 0;
			const bool read = TakeNumber(rest, time) && TakeNumber(rest, m.x) && TakeNumber(rest, m.y);
			m.time = time * timeScale;
			if (!read || !std::isfinite(m.time)) { broken = true; continue; }
			replay.mouse.push_back(m);
			continue;
		}
		if (line.size() > 2 && line[0] == 'K' && line[1] == ' ') {
			// "<時刻> <番号> <1|0>" (キー・マウスのボタン)
			std::string_view rest = line.substr(2);
			KeyChange k;
			int down = 0;
			const bool read = TakeNumber(rest, k.time) && TakeNumber(rest, k.index) && TakeNumber(rest, down);
			if (!read || !std::isfinite(k.time)) { broken = true; continue; }
			if (k.index <= 0 || k.index >= FrameInput::Count) { continue; } // (この版の知らない番号。見た目にしか使わないので、読み飛ばす)
			k.down = down != 0;
			replay.keys.push_back(k);
			continue;
		}
		if (line.starts_with("Setting ")) {
			const std::string body(line.substr(8));
			const size_t equal = body.find('=');
			if (equal != std::string::npos) {
				std::string name = body.substr(0, equal);
				std::string value = body.substr(equal + 1);
				// 旧版の演奏データ: TaikojiroEnvironmentFlag=true/false は EnvironmentMode=Taikojiro/Default にあたる
				// (それ以外の値は無効のまま: 適用するときに Assign が受け付けない)
				if (name == "TaikojiroEnvironmentFlag") {
					name = "EnvironmentMode";
					if (value == "true" || value == "1") { value = "Taikojiro"; }
					else if (value == "false" || value == "0") { value = "Default"; }
				}
				replay.settings.emplace_back(std::move(name), std::move(value));
			}
			continue;
		}
		if (line.starts_with("Result ")) {
			for (const auto& item : Text::Split(std::string(line.substr(7)), ' ')) {
				const size_t equal = item.find('=');
				if (equal == std::string::npos) { continue; }
				const std::string key = item.substr(0, equal);
				long value = 0; // (読めなければ 0)
				NumberParse::PrefixInteger(NumberParse::Trim(std::string_view(item).substr(equal + 1)), value);
				if (key == "Score") { replay.result.score = value; }
				else if (key == "Good") { replay.result.good = value; }
				else if (key == "Ok") { replay.result.ok = value; }
				else if (key == "Bad") { replay.result.bad = value; }
				else if (key == "Roll") { replay.result.roll = value; }
				else if (key == "Combo") { replay.result.combo = value; }
				else if (key == "MaxCombo") { replay.result.maxCombo = value; }
			}
			continue;
		}
		const size_t equal = line.find('=');
		if (equal == std::string_view::npos) { continue; }
		const std::string key(line.substr(0, equal));
		const std::string value(line.substr(equal + 1));
		if (key == "Title") { replay.title = value; }
		else if (key == "Chart") { replay.chartPath = value; }
		else if (key == "FromDrag") { replay.fromDrag = value == "1"; }
		else if (key == "Course") {
			int course = 0; // (読めなければ 0)
			NumberParse::PrefixInteger(NumberParse::Trim(value), course);
			replay.course = course;
		}
		else if (key == "Seed") {
			unsigned int seed = 0;
			NumberParse::PrefixInteger(NumberParse::Trim(value), seed);
			replay.seed = seed;
		}
		else if (key == "ChartHash") { replay.chartHash = value; }
		else if (key == "Date") { replay.date = value; }
		else if (key == "AutoAtStart") { replay.autoAtStart = value == "1"; }
	}
	if (!header || replay.chartPath.empty()) {
		error = lang.Format("演奏データのファイルではありません: {0}", Encoding::FromPath(path));
		return std::nullopt;
	}
	if (broken) {
		error = lang.Format("演奏データが壊れています: {0}", Encoding::FromPath(path));
		return std::nullopt;
	}
	// 時刻順 (同じ時刻は書いた順) に並べておく
	std::stable_sort(replay.events.begin(), replay.events.end(), [](const Event& a, const Event& b) { return a.time < b.time; });
	std::stable_sort(replay.mouse.begin(), replay.mouse.end(), [](const MouseMove& a, const MouseMove& b) { return a.time < b.time; });
	std::stable_sort(replay.keys.begin(), replay.keys.end(), [](const KeyChange& a, const KeyChange& b) { return a.time < b.time; });
	return replay;
}

} // namespace tmg
