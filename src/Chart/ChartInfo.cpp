#include "Util/NumberParse.h"
#include "Chart/ChartInfo.h"
#include "Chart/ChartSyntax.h"
#include "Util/Text.h"

namespace tmg {

const CourseInfo* ChartInfo::FindCourse(int course) const {
	const CourseInfo* found = nullptr;
	for (const auto& item : courses) {
		if (item.course == course) { found = &item; }
	}
	return found;
}

ChartInfoReader::ChartInfoReader() {
	headerHandlers_ = {
		{ "TITLE", &ChartInfoReader::Title },
		{ "SUBTITLE", &ChartInfoReader::SubTitle },
		{ "WAVE", &ChartInfoReader::Wave },
		{ "WAVEURL", &ChartInfoReader::WaveUrl },
		{ "BPM", &ChartInfoReader::Bpm },
		{ "OFFSET", &ChartInfoReader::Offset },
		{ "TMGVERSION", &ChartInfoReader::TmgVersion },
		{ "SONGVOL", &ChartInfoReader::SongVolume },
		{ "DEMOSTART", &ChartInfoReader::DemoStart },
		{ "TOTAL", &ChartInfoReader::Total },
		{ "SEVOL", &ChartInfoReader::SeVolume },
		{ "SKIN", &ChartInfoReader::SkinName },
	};
	courseHandlers_ = {
		{ "COURSE", &ChartInfoReader::Course },
		{ "LEVEL", &ChartInfoReader::Level },
		{ "BALLOON", &ChartInfoReader::Balloon },
		{ "SCOREINIT", &ChartInfoReader::ScoreInit },
		{ "SCOREDIFF", &ChartInfoReader::ScoreDiff },
		{ "SCOREMODE", &ChartInfoReader::ScoreMode },
	};
}

ChartResult<ChartInfo> ChartInfoReader::Read(const ChartSource& source) const {
	ChartInfo info;
	CourseInfo pending; // 次の "#START" に付くコース情報
	bool inside = false;

	for (int i = 0; i < source.LineCount(); ++i) {
		const std::string_view line = Text::TrimView(source.Line(i)); // (文字列を作らない)

		if (inside) {
			// 譜面本体は読み飛ばし、終わりだけ探す
			if (source.IsEnd(line)) {
				pending.endLine = i;
				info.courses.push_back(pending);
				// COURSE:・LEVEL:・SCOREMODE: は引き継ぎ、コース固有の値は戻す
				pending.balloon.clear();
				const auto scoreMode = pending.score.mode;
				pending.score = ScoreHeader();
				pending.score.mode = scoreMode;
				pending.scrollType = SCROLLType::Normal;
				inside = false;
			}
			continue;
		}

		if (source.IsStart(line)) {
			pending.startLine = i;
			inside = true;
			continue;
		}
		if (ChartSyntax::IsCommand(line, "#BMSCROLL")) { pending.scrollType = SCROLLType::BMScroll; continue; }
		if (ChartSyntax::IsCommand(line, "#HBSCROLL")) { pending.scrollType = SCROLLType::HBScroll; continue; }

		const size_t colon = line.find(':');
		if (colon == std::string::npos) { continue; }
		const std::string key(Text::TrimView(line.substr(0, colon)));
		const std::string value = key == "WAVEURL" ? UrlValue(source.RawLine(i)) : std::string(Text::TrimView(line.substr(colon + 1)));
		const ChartDiagnosis at = source.Diagnose(ChartError::ParseError, i, colon + 1);

		ChartResult<void> result;
		if (auto it = headerHandlers_.find(key); it != headerHandlers_.end()) {
			result = (this->*(it->second))(value, info, at);
		}
		else if (auto it = courseHandlers_.find(key); it != courseHandlers_.end()) {
			result = (this->*(it->second))(value, pending, at);
		}
		if (!result) { return result.Error(); }
	}

	// "#END" が無いまま終わったら最後まで
	if (inside) {
		pending.endLine = source.LineCount();
		info.courses.push_back(pending);
	}
	// 知らないコース (COURSE:Tower など) は Oni として読む。Oni がほかに書いてあれば、取り違えないように外す
	const bool hasDefault = info.FindCourse(CourseInfo::kDefaultCourse) != nullptr;
	std::erase_if(info.courses, [&](const CourseInfo& course) { return hasDefault && course.course == CourseInfo::kUnknownCourse; });
	for (CourseInfo& course : info.courses) {
		if (course.course == CourseInfo::kUnknownCourse) { course.course = CourseInfo::kDefaultCourse; }
	}
	return info;
}

ChartResult<ChartInfo> ChartInfoReader::ReadFile(const std::string& path, ChartFormat format) const {
	const auto header = ChartSource::LoadHeader(path, format);
	if (!header) { return header.Error(); }
	auto info = Read(*header);
	if (info) { return info; }
	// (書き方の間違いは、元のファイルの行の番号で知らせる)
	const auto whole = ChartSource::Load(path, format, ChartSource::Includes::Skip);
	if (!whole) { return whole.Error(); }
	return Read(*whole);
}

std::string ChartInfoReader::UrlValue(std::string_view rawLine) {
	const size_t colon = rawLine.find(':');
	if (colon == std::string_view::npos) { return std::string(); }
	std::string_view value = rawLine.substr(colon + 1);
	for (size_t pos = value.find("//"); pos != std::string_view::npos; pos = value.find("//", pos + 2)) {
		if (pos == 0 || value[pos - 1] == ' ' || value[pos - 1] == '\t') {
			value = value.substr(0, pos);
			break;
		}
	}
	return std::string(Text::TrimView(value));
}

ChartResult<std::optional<double>> ChartInfoReader::Number(const std::string& value, const ChartDiagnosis& at) {
	if (value.empty()) { return std::optional<double>(); }
	try {
		return std::optional<double>(NumberParse::Double(value));
	}
	catch (...) {
		return ChartDiagnosis(at).Message(TrKey("数値ではありません: {0}"), { value });
	}
}

// ------------------------------------------------------------
// ヘッダ
// ------------------------------------------------------------

ChartResult<void> ChartInfoReader::Title(const std::string& value, ChartInfo& info, const ChartDiagnosis&) const {
	info.title = value;
	return {};
}

ChartResult<void> ChartInfoReader::SkinName(const std::string& value, ChartInfo& info, const ChartDiagnosis&) const {
	info.skin = value;
	return {};
}

ChartResult<void> ChartInfoReader::SubTitle(const std::string& value, ChartInfo& info, const ChartDiagnosis&) const {
	info.subtitle = value;
	return {};
}

ChartResult<void> ChartInfoReader::Wave(const std::string& value, ChartInfo& info, const ChartDiagnosis&) const {
	info.wave = value;
	return {};
}

ChartResult<void> ChartInfoReader::WaveUrl(const std::string& value, ChartInfo& info, const ChartDiagnosis&) const {
	info.waveUrl = value;
	return {};
}

ChartResult<void> ChartInfoReader::Bpm(const std::string& value, ChartInfo& info, const ChartDiagnosis& at) const {
	auto number = Number(value, at);
	if (!number) { return number.Error(); }
	if (*number) { info.bpm = **number; }
	return {};
}

ChartResult<void> ChartInfoReader::Offset(const std::string& value, ChartInfo& info, const ChartDiagnosis& at) const {
	auto number = Number(value, at);
	if (!number) { return number.Error(); }
	if (*number) { info.offset = **number; }
	return {};
}

ChartResult<void> ChartInfoReader::TmgVersion(const std::string& value, ChartInfo& info, const ChartDiagnosis& at) const {
	auto number = Number(value, at);
	if (!number) { return number.Error(); }
	if (*number) { info.tmgVersion = **number; }
	return {};
}

ChartResult<void> ChartInfoReader::SongVolume(const std::string& value, ChartInfo& info, const ChartDiagnosis& at) const {
	auto number = Number(value, at);
	if (!number) { return number.Error(); }
	if (*number) { info.songVolume = **number; }
	return {};
}

// 試聴の位置だけに使うので、読めない値は 0 (曲の頭) にする (譜面は読める)
// TOTAL: 魂ゲージの増え方 (百分率。100 で普通、200 なら 2 倍ずつ増える)。読めない値・0 以下は 100 (譜面の読み込みは止めない)
ChartResult<void> ChartInfoReader::Total(const std::string& value, ChartInfo& info, const ChartDiagnosis&) const {
	double percent = 0;
	info.total = NumberParse::TryDouble(Text::Trim(value), percent) && std::isfinite(percent) && percent > 0 ? percent : 100;
	return {};
}

ChartResult<void> ChartInfoReader::DemoStart(const std::string& value, ChartInfo& info, const ChartDiagnosis&) const {
	double seconds = 0;
	info.demoStart = NumberParse::TryDouble(Text::Trim(value), seconds) && std::isfinite(seconds) && seconds > 0 ? seconds : 0;
	return {};
}

ChartResult<void> ChartInfoReader::SeVolume(const std::string& value, ChartInfo& info, const ChartDiagnosis& at) const {
	auto number = Number(value, at);
	if (!number) { return number.Error(); }
	if (*number) { info.seVolume = **number; }
	return {};
}

// ------------------------------------------------------------
// コース
// ------------------------------------------------------------

// 数字 (0..4) か名前 (Easy/Normal/Hard/Oni/Edit、大文字小文字は問わない)。
// それ以外 (Tower や Dan など) は対応していないので無視する
int CourseInfo::Parse(std::string_view value) {
	constexpr int count = (int)std::size(kNames);
	if (!value.empty() && value[0] >= '0' && value[0] <= '9') {
		int index = -1;
		return NumberParse::TryInt(std::string(value), index) && index >= 0 && index < count ? index : kUnknownCourse;
	}
	for (int i = 0; i < count; ++i) {
		if (Text::EqualsIgnoreCase(std::string(value), kNames[i])) { return i; }
	}
	return kUnknownCourse;
}

ChartResult<void> ChartInfoReader::Course(const std::string& value, CourseInfo& course, const ChartDiagnosis&) const {
	if (!value.empty()) { course.course = CourseInfo::Parse(value); }
	return {};
}

ChartResult<void> ChartInfoReader::Level(const std::string& value, CourseInfo& course, const ChartDiagnosis& at) const {
	auto number = Number(value, at);
	if (!number) { return number.Error(); }
	if (*number && **number >= 0 && **number <= 100) { course.level = (int)**number; } // (8.9 なら 8)
	return {};
}

// "SCOREINIT:1000" ("SCOREINIT:1000,1200" のこともある)
ChartResult<void> ChartInfoReader::ScoreInit(const std::string& value, CourseInfo& course, const ChartDiagnosis&) const {
	course.score.initLine = true;
	course.score.init = LeadingNumber(value);
	return {};
}

ChartResult<void> ChartInfoReader::ScoreDiff(const std::string& value, CourseInfo& course, const ChartDiagnosis&) const {
	course.score.diff = LeadingNumber(value);
	return {};
}

ChartResult<void> ChartInfoReader::ScoreMode(const std::string& value, CourseInfo& course, const ChartDiagnosis&) const {
	const auto mode = LeadingNumber(value);
	course.score.mode = mode && (*mode == 0 || *mode == 1 || *mode == 2) ? std::optional((int)*mode) : std::nullopt;
	return {};
}

std::optional<double> ChartInfoReader::LeadingNumber(std::string_view value) {
	double number = 0;
	return NumberParse::PrefixFloat(value, number) > 0 ? std::optional(number) : std::nullopt;
}

// "BALLOON:5,10,8" (空の項目は飛ばす)
ChartResult<void> ChartInfoReader::Balloon(const std::string& value, CourseInfo& course, const ChartDiagnosis& at) const {
	course.balloon.clear();
	for (const auto& item : Text::Split(value, ',')) {
		auto number = Number(Text::Trim(item), at);
		if (!number) { return number.Error(); }
		if (*number && **number >= 0 && **number <= INT32_MAX && std::floor(**number) == **number) { course.balloon.push_back((int)**number); }
	}
	return {};
}

} // namespace tmg
