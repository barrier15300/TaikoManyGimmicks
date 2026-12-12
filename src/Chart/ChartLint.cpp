#include "Chart/ChartLint.h"
#include "Chart/ChartInfo.h"
#include "Chart/ChartSource.h"
#include "Chart/TjaChartParser.h"
#include "Chart/TmgChartParser.h"
#include "Util/Encoding.h"

namespace tmg {

std::optional<ChartDiagnosis> ChartLint::Check(const std::string& path, std::string text, const ChartReadOptions& options, const Localization& lang, std::optional<std::vector<Course>>* courses, const std::map<std::string, std::string>* texts) {
	try {
		const ChartFormat format = ChartFormatOf(Encoding::ToPath(path)).value_or(ChartFormat::Tmg);
		// (#INCLUDE は、演奏と同じく、パーサーがその行に来たときに読む。取り込むファイルの文も texts から)
		auto source = ChartSource::LoadText(path, std::move(text), format, texts, ChartSource::Includes::Defer);
		if (!source) { return source.Error(); }
		auto info = ChartInfoReader().Read(*source);
		if (!info) { return info.Error(); }
		if (courses != nullptr) {
			courses->emplace();
			auto lineOf = [&](int index) {
				const ChartDiagnosis at = source->Diagnose(ChartError::ParseError, (std::min)(index, source->LineCount() - 1));
				return at.path == path ? at.line - 1 : -1;
			};
			for (const CourseInfo& course : info->courses) { (*courses)->push_back({ course.course, course.DisplayLevel(), lineOf(course.startLine), lineOf(course.endLine) }); }
		}
		if (format == ChartFormat::Tja && TjaChartParser::RequiresTmgConversion(*source)) { return std::nullopt; }
		// (コースごとに読む。乱数の種は決めておく)
		for (const CourseInfo& course : info->courses) {
			ChartData chart;
			chart.TJAChartFlag = format == ChartFormat::Tja;
			chart.TMGChartFlag = format == ChartFormat::Tmg;
			ChartResult<void> result;
			if (format == ChartFormat::Tja) {
				TjaChartParser parser(options, chart, 0);
				result = parser.Parse(*source, *info, course);
			}
			else {
				TmgChartParser parser(options, chart, 0, lang);
				result = parser.Parse(*source, *info, course);
			}
			if (!result) { return result.Error(); }
		}
		return std::nullopt;
	}
	catch (const std::exception& error) {
		return ChartDiagnosis(ChartError::ParseError, path).Message(error.what());
	}
}

ChartResult<void> ChartLint::ParseCourse(const std::string& path, std::string text, const ChartReadOptions& options, const Localization& lang, int course, ChartData& chart, unsigned int seed, const std::map<std::string, std::string>* texts) {
	try {
		const ChartFormat format = ChartFormatOf(Encoding::ToPath(path)).value_or(ChartFormat::Tmg);
		auto source = ChartSource::LoadText(path, std::move(text), format, texts, ChartSource::Includes::Defer);
		if (!source) { return source.Error(); }
		auto info = ChartInfoReader().Read(*source);
		if (!info) { return info.Error(); }
		if (format == ChartFormat::Tja && TjaChartParser::RequiresTmgConversion(*source)) {
			return ChartDiagnosis(ChartError::ParseError, path).Message(lang.Tr(".tmg に書き換えて読む .tja です"));
		}
		const CourseInfo* selected = info->FindCourse(course);
		if (selected == nullptr && !info->courses.empty()) { selected = &info->courses.back(); }
		if (selected == nullptr) { return ChartDiagnosis(ChartError::CourseNotFound, path); }
		chart.TJAChartFlag = format == ChartFormat::Tja;
		chart.TMGChartFlag = format == ChartFormat::Tmg;
		if (format == ChartFormat::Tja) {
			TjaChartParser parser(options, chart, seed);
			return parser.Parse(*source, *info, *selected);
		}
		TmgChartParser parser(options, chart, seed, lang);
		return parser.Parse(*source, *info, *selected);
	}
	catch (const std::exception& error) {
		return ChartDiagnosis(ChartError::ParseError, path).Message(error.what());
	}
}

} // namespace tmg
