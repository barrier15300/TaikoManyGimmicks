#include "Editor/CommandLerp.h"
#include "Editor/CommandHelp.h"
#include "Editor/NoteEditing.h"
#include "Editor/NoteTransform.h"
#include "Util/Formula.h"
#include "Util/Localization.h"
#include "Util/NumberParse.h"
#include "Util/Text.h"

#if TMG_EDITOR

namespace tmg {

namespace {

// 音符ごとに書けない命令 (譜面の構造を変えるもの)
constexpr std::string_view kRefused[] = { "#START", "#END", "#BRANCHSTART", "#BRANCHEND", "#N", "#E", "#M", "#GRADATION", "#INCLUDE", "#VARIABLE", "#FUNCTION", "#RESETCOMMAND",
	"#LAYERSTART", "#LAYERAND", "#LAYEREND" };

// 一番外の区切りで分ける (括弧の中の区切りでは分けない)
std::vector<std::string> SplitTop(std::string_view text, char delimiter) {
	std::vector<std::string> parts(1);
	int depth = 0;
	for (char c : text) {
		if (c == '(') { ++depth; }
		else if (c == ')') { --depth; }
		if (c == delimiter && depth == 0) { parts.emplace_back(); }
		else { parts.back() += c; }
	}
	return parts;
}

// text[at] から始まる数の長さ (符号・小数点も。数でなければ 0)
size_t NumberLength(std::string_view text, size_t at) {
	size_t p = at;
	if (p < text.size() && (text[p] == '+' || text[p] == '-')) { ++p; }
	size_t digits = 0;
	auto skipDigits = [&] { while (p < text.size() && text[p] >= '0' && text[p] <= '9') { ++p; ++digits; } };
	skipDigits();
	if (p < text.size() && text[p] == '.') {
		++p;
		skipDigits();
	}
	return digits > 0 ? p - at : 0;
}

} // namespace

std::optional<CommandLerp> CommandLerp::Parse(std::string_view source, bool tmg, const Localization& lang, std::string& error) {
	const std::string line = Text::Trim(std::string(source));
	const std::string_view name = NoteEditing::CommandNameOf(line);
	if (name.empty()) {
		error = lang.Format("「{0}」は命令ではありません (#SCROLL のように書いてください)", line);
		return std::nullopt;
	}
	if (std::find(std::begin(kRefused), std::end(kRefused), name) != std::end(kRefused)) {
		error = lang.Format("{0} は、音符ごとに書けません", std::string(name));
		return std::nullopt;
	}
	const CommandHelp* help = CommandHelp::Find(name);
	if (help == nullptr || (!tmg && help->tja == nullptr)) {
		error = lang.Format(help == nullptr ? TrKey("{0} という命令はありません") : TrKey("{0} は .tja には書けません"), std::string(name));
		return std::nullopt;
	}
	CommandLerp lerp;
	if (!tmg) { ReadTja(line, lerp.pieces_); }
	else if (!ReadTmg(line, lang, lerp.pieces_, error)) { return std::nullopt; }
	return lerp;
}

bool CommandLerp::ReadTmg(std::string_view line, const Localization& lang, std::vector<Piece>& pieces, std::string& error) {
	const size_t open = line.find('('), close = line.rfind(')');
	if (open == std::string_view::npos || close == std::string_view::npos || close < open) {
		error = lang.Format("「{0}」の括弧がありません", std::string(line));
		return false;
	}
	pieces.push_back({ std::string(line.substr(0, open + 1)), {}, false });
	const std::vector<std::string> args = SplitTop(line.substr(open + 1, close - open - 1), ',');
	for (size_t i = 0; i < args.size(); ++i) {
		if (i > 0) { pieces.push_back({ ", ", {}, false }); }
		const std::string arg = Text::Trim(args[i]);
		const std::vector<std::string> parts = SplitTop(arg, '~');
		if (parts.size() < 2) {
			pieces.push_back({ arg, {}, false });
			continue;
		}
		Piece piece;
		try {
			for (const std::string& part : parts) { piece.values.push_back(Formula::Evaluate(Text::Trim(part), lang)); }
		}
		catch (const std::exception& failure) {
			error = failure.what();
			return false;
		}
		pieces.push_back(std::move(piece));
	}
	pieces.push_back({ ")", {}, false });
	return true;
}

void CommandLerp::ReadTja(std::string_view line, std::vector<Piece>& pieces) {
	const size_t nameEnd = NoteEditing::CommandNameOf(line).size();
	pieces.push_back({ std::string(line.substr(0, nameEnd)), {}, false });
	for (size_t p = nameEnd; p < line.size();) {
		const size_t length = NumberLength(line, p);
		if (length > 0 && p + length < line.size() && line[p + length] == '~') {
			Piece piece;
			// (虚部: すぐ前が値で、符号の付いた数。0 以上なら '+' を付けて書く)
			piece.plus = !pieces.back().values.empty() && (line[p] == '+' || line[p] == '-');
			size_t at = p, next = length;
			for (;;) {
				const size_t sign = line[at] == '+' ? 1 : 0; // (NumberParse は先頭の '+' を読まない)
				piece.values.push_back(NumberParse::Double(line.substr(at + sign, next - sign)));
				at += next;
				next = at < line.size() && line[at] == '~' ? NumberLength(line, at + 1) : 0;
				if (next == 0) { break; }
				++at;
			}
			pieces.push_back(std::move(piece));
			p = at;
			continue;
		}
		const size_t step = (std::max)(length, (size_t)1);
		if (!pieces.back().values.empty()) { pieces.emplace_back(); }
		pieces.back().text += line.substr(p, step);
		p += step;
	}
}

std::string CommandLerp::At(double rate, EaseMode mode, EaseCurve curve) const {
	std::string text;
	for (const Piece& piece : pieces_) {
		if (piece.values.empty()) {
			text += piece.text;
			continue;
		}
		const double segments = (double)piece.values.size() - 1;
		const double position = std::clamp(rate, 0.0, 1.0) * segments;
		const auto k = (std::min)((size_t)position, piece.values.size() - 2);
		const double local = position - (double)k;
		// (端の値は、曲線の計算の誤差を入れずにそのまま)
		const double eased = local <= 0 ? 0 : local >= 1 ? 1 : Easing::Rate(local, mode, curve);
		const double value = piece.values[k] + (piece.values[k + 1] - piece.values[k]) * eased;
		const std::string number = TransformWriter::Number(value);
		text += (piece.plus && !number.starts_with('-') ? "+" : "") + number;
	}
	return text;
}

} // namespace tmg

#endif
