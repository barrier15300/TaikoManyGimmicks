#include "Editor/CurveCommand.h"

#if TMG_EDITOR

#include "Chart/ChartSyntax.h"
#include "Editor/ChartSourceMap.h"
#include "Editor/NoteTransform.h"
#include "Util/Formula.h"
#include "Util/Localization.h"
#include "Util/Text.h"

namespace tmg {

namespace {

constexpr std::string_view kCurve = "#CURVE";

} // namespace

std::vector<CurveCommand> CurveCommand::ReadAll(const std::vector<std::string>& lines, const Localization& lang) {
	std::vector<CurveCommand> curves;
	for (int i = 0; i < (int)lines.size(); ++i) {
		if (ChartSyntax::LineCommand(lines[(size_t)i]) != kCurve) { continue; }
		CurveCommand curve;
		curve.line = i;
		curve.endLine = ChartSourceMap::CommandEndLine(lines, i);
		std::string text;
		for (int next = i; next <= curve.endLine; ++next) { text += Text::Trim(Text::RemoveComment(lines[(size_t)next])); }
		i = curve.endLine;
		const std::vector<std::string> args = ChartSyntax::Arguments(text);
		if (args.size() < 2 || (args[0] != "Define" && args[0] != "1")) { continue; }
		curve.name = Text::Trim(args[1]);
		try {
			std::vector<double> values;
			for (size_t a = 2; a < args.size(); ++a) { values.push_back(Formula::Evaluate(Text::Trim(args[a]), lang)); }
			for (size_t a = 0; a + 1 < values.size(); a += 2) { curve.between.push_back({ values[a], values[a + 1] }); }
			curve.readable = values.size() % 2 == 0 && BezierCurve::Check(curve.between) == BezierCurve::Problem::None;
		}
		catch (const FormulaError&) {} // (読めない: readable は false のまま)
		curves.push_back(std::move(curve));
	}
	return curves;
}

std::string CurveCommand::TextOf(const std::string& name, std::span<const BezierCurve::Point> between) {
	std::string text = std::string(kCurve) + "(Define, " + name;
	for (const BezierCurve::Point& point : between) { text += ", " + TransformWriter::Number(point.x) + ", " + TransformWriter::Number(point.y); }
	return text + ")";
}

std::vector<std::string> CurveCommand::Written(const std::vector<std::string>& lines, int line, const std::string& name, std::span<const BezierCurve::Point> between, const Localization& lang, int& written) {
	const auto isCommand = [&](int i, std::string_view command) { return ChartSyntax::LineCommand(lines[(size_t)i]) == command; };
	const int count = (int)lines.size();
	// line 行目のある難易度: その行か前の、一番近い #START (無ければ、後ろの最初のもの)
	int start = -1;
	for (int i = 0; i < count; ++i) {
		if (!isCommand(i, "#START")) { continue; }
		if (i <= line || start < 0) { start = i; }
	}
	int end = start < 0 ? count - 1 : start;
	while (end + 1 < count && !isCommand(end, "#END")) { ++end; }

	std::vector<std::string> out = lines;
	const std::string text = TextOf(name, between);
	for (const CurveCommand& curve : ReadAll(lines, lang)) {
		if (curve.name != name || curve.line < start || curve.line > end) { continue; }
		// (字下げと、行の終わりのコメントは残す)
		const std::string& first = lines[(size_t)curve.line];
		const std::string& last = lines[(size_t)curve.endLine];
		const std::string comment = last.substr(Text::RemoveCommentView(last).size());
		out.erase(out.begin() + curve.line + 1, out.begin() + curve.endLine + 1);
		out[(size_t)curve.line] = first.substr(0, first.find('#')) + text + (comment.empty() ? "" : " " + comment);
		written = curve.line;
		return out;
	}
	int at = start + 1;
	while (at < count && isCommand(at, kCurve)) { at = ChartSourceMap::CommandEndLine(lines, at) + 1; }
	out.insert(out.begin() + at, text);
	written = at;
	return out;
}

} // namespace tmg

#endif
