#include "Util/NumberParse.h"
#include "Chart/TjaToTmgConverter.h"
#include "Chart/ChartInfo.h"
#include "Chart/PlainTjaConverter.h"
#include "Chart/ChartSyntax.h"
#include "Util/Text.h"
#include "Util/MathEx.h"

namespace tmg {

bool TjaToTmgConverter::IsOldTmgCommand(std::string_view line) {
	constexpr std::string_view commands[] = {
		"#DUMMYSTART", "#DUMMYEND", "#NOTESPAWN", "#JUDGEDELAY", "#GRADATION", "#ANGLE",
		"#COLOR", "#SIZE", "#BARLINESIZE", "#RESETCOMMAND", "#HISPEED", "#ROTATE",
	};
	return std::any_of(std::begin(commands), std::end(commands), [line](std::string_view command) { return line.starts_with(command); });
}

std::optional<std::string> TjaToTmgConverter::Convert(const std::vector<std::string_view>& rawLines) {
	// コメントと前後の空白を除いた行と、除いたコメント。
	// (コメントを除くと WAVEURL: の "https://" の後ろも切れてしまうので、その行だけ元の行から読む)
	std::vector<std::string> lines;
	std::vector<std::string_view> comments;
	lines.reserve(rawLines.size());
	comments.reserve(rawLines.size());
	bool old = false;
	for (const std::string_view raw : rawLines) {
		const std::string_view text = Text::RemoveCommentView(raw);
		std::string line(Text::TrimView(text));
		std::string_view comment = Text::TrimView(raw.substr((std::min)(text.size(), raw.size())));
		if (line.starts_with("WAVEURL:")) {
			line = "WAVEURL:" + ChartInfoReader::UrlValue(raw);
			comment = {};
		}
		old = old || IsOldTmgCommand(line);
		lines.push_back(std::move(line));
		comments.push_back(comment);
	}

	std::vector<std::string> out;
	out.reserve(lines.size());
	*this = TjaToTmgConverter();
	lines_ = &lines;
	PlainTjaConverter plain;
	for (int i = 0; i < (int)lines.size(); ++i) {
		const size_t before = out.size();
		try {
			lineIndex_ = i;
			if (old) { ConvertLine(lines[i], out); }
			else { plain.Convert(lines[i], out); }
		}
		catch (...) {
			errorLine_ = i + 1;
			lines_ = nullptr;
			return std::nullopt;
		}
		if (comments[(size_t)i].empty()) { continue; }
		if (out.size() == before) { out.emplace_back(); } // (書かない命令の行も、コメントは残す)
		std::string& last = out.back();
		if (!last.empty()) { last += ' '; }
		last += comments[(size_t)i];
	}
	lines_ = nullptr;
	std::string text;
	for (const std::string& line : out) {
		text += line;
		text += '\n';
	}
	return text;
}

// ------------------------------------------------------------
// 旧版と同じ引数の読み方
// ------------------------------------------------------------

// 命令名を取り除き、先頭の空白を 1 つだけ取り除く (旧 VL.list[i].Remove(...); if (IndexOf(" ") == 0) Remove(0, 1);)
std::string TjaToTmgConverter::OldArgument(const std::string& line, size_t nameLength) {
	std::string text = line.size() > nameLength ? line.substr(nameLength) : "";
	if (!text.empty() && text[0] == ' ') { text.erase(0, 1); }
	return text;
}

// C# の string.Split と同じく、空の要素も残す
std::vector<std::string> TjaToTmgConverter::OldSplit(const std::string& text, char delimiter) {
	std::vector<std::string> result(1);
	for (char c : text) {
		if (c == delimiter) { result.emplace_back(); }
		else { result.back() += c; }
	}
	return result;
}

// C# の float.TryParse: 前後の空白は許し、読めなければ 0
double TjaToTmgConverter::TryFloat(const std::string& text) {
	const std::string trimmed = Text::Trim(text);
	if (trimmed.empty()) { return 0; }
    double value = 0;
    return NumberParse::TryDouble(trimmed,value) ? value : 0;
}

std::optional<int> TjaToTmgConverter::TryInt(const std::string& text) {
	const std::string trimmed = Text::Trim(text);
	if (trimmed.empty()) { return std::nullopt; }
    int value = 0;
    return NumberParse::TryInt(trimmed,value) ? std::optional<int>(value) : std::nullopt;
}

// C# の float.Parse: 読めなければ例外 (旧版は読み込み自体が失敗していた)
double TjaToTmgConverter::ParseFloat(const std::string& text) {
	const std::string trimmed = Text::Trim(text);
    return NumberParse::Double(trimmed);
}

// .tmg の数式として読める形 (指数表記は "1e-05" の '-' が引き算になるので使わない)。
// 桁は自動で決める (自動丸め): 誤差が値の大きさの 1e-10 倍 (1 未満の値は 1e-10) 以下になる、いちばん少ない小数の桁。
// 前は小数 10 桁で固定だったので、大きい値ほど桁が多すぎ、0.30000000000000004 のような値も 10 桁で書いていた。
// 読み直すとちょうど同じ double になる書き方 (最大 17 桁) にすると、旧版の見え方はほぼ変わらずに大きさが 1.6 倍になったので、この誤差で止める
std::string TjaToTmgConverter::Number(double value) {
	if (std::fabs(value) < 1e-12 || !std::isfinite(value)) { return "0"; }
	const double tolerance = NumberTolerance * (std::max)(1.0, std::fabs(value));
	std::string text;
	for (int digits = 0; digits <= 17; ++digits) {
		text = NumberParse::ToFixed(value, digits);
		double parsed = 0;
		if (NumberParse::TryDouble(text, parsed) && std::fabs(parsed - value) <= tolerance) { break; }
	}
	if (text.find('.') != std::string::npos) {
		while (!text.empty() && text.back() == '0') { text.pop_back(); }
		if (!text.empty() && text.back() == '.') { text.pop_back(); }
	}
	return text == "-0" ? "0" : text;
}

std::string TjaToTmgConverter::Range(double from, double to) {
	return Number(from) + "~" + Number(to);
}

// 旧版の type1 は 0:In 1:Out 2:InOut、type2 は 0:直線 1:Sine … 10:Bounce (EaseCurve と同じ並び)。
// 旧版 (GetEasingRate) はどれにも当てはまらない組み合わせ (type1 が 3 以上・負、type2 が 11 以上・負) を直線にしていた
std::string TjaToTmgConverter::EaseArguments(int mode, int curve) {
	if (mode < 0 || mode > 2 || curve < 1 || curve > 10) { return "In, Linear"; }
	return std::string(Easing::ModeNames[mode]) + ", " + Easing::CurveNames[curve];
}

// ------------------------------------------------------------
// 1 行
// ------------------------------------------------------------

void TjaToTmgConverter::ConvertLine(const std::string& line, std::vector<std::string>& out) {
	if (line.find('#') != 0) {
		// ノーツ行なら、置く前に GRADATION を確定させる (旧版はノーツ 1 個目に GRADATION の状態を写していた)
		const bool hasNote = std::any_of(line.begin(), line.end(), [](char c) { return c >= '0' && c <= '9'; });
		if (started_ && (hasNote || line.find(',') == 0)) {
			// 旧版の時刻 (float で足していた分の誤差) に合わせる
			const double drift = (double)oldMs_ / 1000 - time_;
			// 1µs (1 フレームのずっと下) に満たないずれは書かない (0.0000000174 のような 0 に見える #DELAY が並ばないように)。
			// time_ は書いた分だけ進めるので、ずれはたまらず、いつも 1µs 未満に収まる
			if (std::fabs(drift) >= DriftThreshold) {
				const std::string text = Number(drift);
				out.push_back("#DELAY(" + text + ")");
				time_ += NumberParse::Double(text);
			}
			BeforeNote(out, time_);
		}
		out.push_back(line);
		if (started_) { AdvanceTime(line); }
		else if (Text::StartsWith(line, "BPM:")) {
			headerBpm_ = bpm_ = TryFloat(OldArgument(line, 4));
			oldBpm_ = (float)bpm_;
		}
		return;
	}

	if (Text::StartsWith(line, "#GRADATION")) {
		ConvertGradationCommand(line, out);
		return;
	}
	if (auto assignment = ReadAssignment(line)) {
		ApplyAssignment(*assignment, out);
		return;
	}
	if (auto converted = ConvertSimpleCommand(line)) {
		for (const auto& item : OldSplit(*converted, '\n')) {
			if (!item.empty()) { out.push_back(item); }
		}
		return;
	}
	// 分岐 (#N/#E/#M) は命令を足すことがあるので別に扱う
	// 命令名全体で見分ける (#NMSCROLL・#NEXTSONG・#MOVIEOFFSET などを分岐の印にしない)
	if (ChartSyntax::IsCommand(line, "#N")) { ConvertBranchCommand('N', out); return; }
	if (ChartSyntax::IsCommand(line, "#E")) { ConvertBranchCommand('E', out); return; }
	if (ChartSyntax::IsCommand(line, "#M")) { ConvertBranchCommand('M', out); return; }

	out.push_back(line); // 知らない命令はそのまま (.tmg でも無視される)
}

// ------------------------------------------------------------
// GRADATION の対象にならない命令
// ------------------------------------------------------------

std::optional<std::string> TjaToTmgConverter::ConvertSimpleCommand(const std::string& line) {
	auto starts = [&line](const char* name) { return Text::StartsWith(line, name); };
	auto arg = [&line](size_t nameLength) { return OldArgument(line, nameLength); };

	if (starts("#HBSCROLL")) { return std::string("#HBSCROLL()"); }
	if (starts("#BMSCROLL")) { return std::string("#BMSCROLL()"); }
	if (starts("#START")) {
		// コースごとに「今の値」と時刻を初期状態から読み直す
		const int error = errorLine_;
		const auto* lines = lines_;
		const int index = lineIndex_;
		const double bpm = headerBpm_;
		*this = TjaToTmgConverter();
		errorLine_ = error;
		lines_ = lines;
		lineIndex_ = index;
		headerBpm_ = bpm_ = bpm;
		oldBpm_ = (float)bpm;
		started_ = true;
		return std::string("#START()");
	}
	if (starts("#END")) { started_ = false; return std::string("#END()"); }
	if (starts("#GOGOSTART")) { return std::string("#GOGOSTART()"); }
	if (starts("#GOGOEND")) { return std::string("#GOGOEND()"); }
	if (starts("#DUMMYSTART")) { return std::string("#DUMMYSTART()"); }
	if (starts("#DUMMYEND")) { return std::string("#DUMMYEND()"); }
	if (starts("#BARLINESIZE")) {
		const std::string text = arg(12);
		if (text.empty()) { return std::string(); }
		const auto a = OldSplit(text, ' ');
		// 負の値は既定の大きさ (旧版は太さ・長さを別々に既定に戻していた)
		const double w = TryFloat(a.at(0));
		const double h = TryFloat(a.at(1));
		now_.barlineW = w < 0 ? DefaultBarlineW : w;
		now_.barlineH = h < 0 ? DefaultBarlineH : h;
		return BarlineCommand(now_);
	}
	if (starts("#BARLINEON")) { return std::string("#BARLINEON()"); }
	if (starts("#BARLINEOFF")) { return std::string("#BARLINEOFF()"); }
	if (starts("#BRANCHSTART")) {
		const auto a = OldSplit(arg(12), ',');
		inBranch_ = true;
		branchCount_ = 0;
		return "#BRANCHSTART(" + Text::Trim(a.at(0)) + ", " + Number(TryFloat(a.at(1))) + ", " + Number(TryFloat(a.at(2))) + ")";
	}
	if (starts("#BRANCHEND")) {
		inBranch_ = false;
		branchCount_ = 0;
		return std::string("#BRANCHEND()");
	}
	if (starts("#LEVELHOLD")) { return std::string("#LEVELHOLD()"); }
	if (starts("#SECTION")) { return std::string("#SECTION()"); }
	if (starts("#BPMCHANGE")) {
		bpm_ = TryFloat(arg(10));
		oldBpm_ = (float)bpm_;
		return "#BPMCHANGE(" + Number(bpm_) + ")";
	}
	if (starts("#MEASURE")) {
		const std::string text = arg(8);
		if (text.empty()) { return std::string(); }
		const auto measure = OldSplit(text, '/');
		const double left = TryFloat(measure.at(0));
		const double right = TryFloat(measure.at(1));
		const double value = left / right;
		if (!std::isfinite(value)) { return std::string(); } // 0 除算 (旧版でも譜面が壊れる)
		measure_ = value;
		oldMeasure_ = (float)left / (float)right;
		// 割り算のまま書く (小数にすると 1/3 などが丸まって時刻がずれる)
		return "#MEASURE(" + Number(left) + "/" + Number(right) + ")";
	}
	if (starts("#DELAY")) {
		const std::string text = arg(6);
		if (text.empty()) { return std::string(); }
		// 旧版の "(秒)" 形式は時刻を壊すだけだったので無視する
		time_ += TryFloat(text);
		oldMs_ += (float)TryFloat(text) * 1000.f;
		return "#DELAY(" + Number(TryFloat(text)) + ")";
	}
	if (starts("#NOTESPAWN")) {
		const std::string text = arg(10);
		if (text.empty()) { return std::string(); }
		const auto a = OldSplit(text, ' ');
		const auto type = TryInt(a.at(0));
		if (!type) { return std::string(); }
		if (*type == 0) { return std::string("#NOTESPAWN(Init)"); }
		if (*type == 1) { return "#NOTESPAWN(Spawn, " + Number(TryFloat(a.at(1))) + ")"; }
		if (*type == 2) { return "#NOTESPAWN(Vanish, " + Number(TryFloat(a.at(1))) + ")"; }
		return std::string();
	}
	if (starts("#LYRIC")) {
		const std::string text = arg(6);
		if (text.empty()) { return std::string(); }
		return "#LYRIC(" + text + ")";
	}
	if (starts("#ROTATE")) {
		// .tmg に同じ命令が無い (旧版でも表示には使われていなかった)
		return "//" + line;
	}
	if (starts("#SUDDEN")) {
		const std::string text = arg(7);
		if (text.empty()) { return std::string(); }
		const auto a = OldSplit(text, ' ');
		const double spawn = TryFloat(a.at(0));
		const double motion = TryFloat(a.at(1));
		// 旧版は出現時間が 0 のときだけ無効にしていた
		if (spawn == 0) { return std::string("#SUDDEN(0)"); }
		return "#SUDDEN(" + Number(spawn) + ", " + Number(motion) + ")";
	}
	if (starts("#JPOSSCROLL")) {
		const std::string text = arg(11);
		if (text.empty()) { return std::string(); }
		const auto a = OldSplit(text, ' ');
		const double seconds = TryFloat(a.at(0));
		const std::string distance = a.at(1);
		const int direction = a.size() > 2 ? TryInt(a[2]).value_or(0) : 0;
		const double sign = direction == 0 ? -1 : 1; // 旧版: 0 なら左、それ以外は右
		if (Text::EqualsIgnoreCase(distance, "default")) {
			return "#JPOSSCROLL(" + Number(seconds) + ", Default)";
		}
		if (distance.find('/') != std::string::npos) {
			// 分数はスクロール枠の幅に対する割合
			const auto fraction = OldSplit(distance, '/');
			const double rate = TryFloat(fraction.at(0)) / TryFloat(fraction.at(1));
			if (!std::isfinite(rate) || rate == 0) { return std::string(); }
			return "#JPOSSCROLL(" + Number(seconds) + ", SCROLLFIELD.width * " + Number(rate * sign) + ")";
		}
		const double px = TryFloat(distance);
		if (px == 0) { return std::string(); } // 旧版は移動量 0 なら何もしない
		return "#JPOSSCROLL(" + Number(seconds) + ", " + Number(px * sign) + ")";
	}
	if (starts("#RESETCOMMAND")) {
		// すべての値を初期状態に戻す。GRADATION も止まる (.tmg も同じ)
		now_ = Values();
		gradation_ = GradationState();
		active_ = ActiveGradation();
		bpm_ = headerBpm_;
		measure_ = 1;
		oldBpm_ = (float)headerBpm_;
		oldMeasure_ = 1;
		gradation_.state = 3;
		std::fill(std::begin(lastGradationGroups_), std::end(lastGradationGroups_), false);
		return std::string("#RESETCOMMAND()");
	}
	if (starts("#HISPEED")) { return "#HISPEED(" + Text::Trim(arg(8)) + ")"; }
	return std::nullopt;
}

// ------------------------------------------------------------
// GRADATION の対象になる命令
// ------------------------------------------------------------

std::optional<TjaToTmgConverter::Assignment> TjaToTmgConverter::ReadAssignment(const std::string& line) const {
	using P = GradationParamType;
	Assignment result;
	result.values = now_;
	Values& v = result.values;
	auto mark = [&result](std::initializer_list<P> params) {
		for (P p : params) { result.flags[(int)p] = true; }
	};

	if (Text::StartsWith(line, "#SCROLL")) {
		result.group = GroupScroll;
		std::string text = OldArgument(line, 7);
		if (text.find('i') != std::string::npos) {
			// 複素数 "a+bi" / "a-bi" / "-a+bi" … (旧版の分解をそのまま再現)
			double sign = 1;
			if (text.find('-') == 0) {
				text.erase(0, 1);
				sign = -1;
			}
			bool assigned = false;
			if (text.find('+') != std::string::npos) {
				const auto a = OldSplit(text, '+');
				v.scroll = ParseFloat(a.at(0)) * sign;
				std::string imag = a.at(1);
				if (imag.find('i') == 0) { v.scrolli = -1; }
				else {
					imag.erase(imag.find('i'), 1);
					v.scrolli = ParseFloat(imag) * -1;
				}
				assigned = true;
			}
			if (text.find('-') != std::string::npos) {
				const auto a = OldSplit(text, '-');
				v.scroll = ParseFloat(a.at(0)) * sign;
				std::string imag = a.at(1);
				if (imag.find('i') == 0) { v.scrolli = 1; }
				else {
					imag.erase(imag.find('i'), 1);
					v.scrolli = ParseFloat(imag);
				}
				assigned = true;
			}
			if (assigned) { mark({ P::Scroll, P::Scrolli }); }
			else {
				// 実部と虚部の区切りが無いと旧版は値を変えなかった (GRADATION の対象にはなる)
				result.flags[(int)P::Scroll] = true;
				result.flags[(int)P::Scrolli] = true;
			}
		}
		else if (text.find(',') != std::string::npos) {
			// 極座標 "半径,分割数,角度"
			const auto a = OldSplit(text, ',');
			const double radius = ParseFloat(a.at(0));
			// 旧版の円周率は float (3.14159274…) で、結果も float に丸めていた。
			// 実部が 0 に近い向き (90°・270° など) では、この誤差で実部の符号 (向きの補正。Flipped) が変わる
			constexpr double oldPi = (double)3.14159265359897323846f;
			const double angle = oldPi / (ParseFloat(a.at(1)) / 2) * ParseFloat(a.at(2));
			v.scroll = (float)(radius * std::cos(angle));
			v.scrolli = (float)(radius * std::sin(-angle));
			mark({ P::Scroll, P::Scrolli });
		}
		else {
			v.scroll = TryFloat(text);
			v.scrolli = 0;
			mark({ P::Scroll, P::Scrolli });
		}
		return result;
	}

	if (Text::StartsWith(line, "#JUDGEDELAY")) {
		result.group = GroupJudgeDelay;
		const std::string text = OldArgument(line, 11);
		if (text.empty()) { return std::nullopt; }
		const auto a = OldSplit(text, ' ');
		const auto mode = TryInt(a.at(0));
		if (mode == 0) {
			v.judgeSec = 0; v.judgeX = 0; v.judgeY = 0;
		}
		if (mode == 1) {
			v.judgeSec = TryFloat(a.at(1)); v.judgeX = 0; v.judgeY = 0;
			mark({ P::JudgeDelaySec });
		}
		if (mode == 2) {
			v.judgeSec = 0; v.judgeX = TryFloat(a.at(1)); v.judgeY = TryFloat(a.at(2));
			mark({ P::JudgeDelayX, P::JudgeDelayY });
		}
		if (mode == 3) {
			v.judgeSec = TryFloat(a.at(1)); v.judgeX = TryFloat(a.at(2)); v.judgeY = TryFloat(a.at(3));
			mark({ P::JudgeDelaySec, P::JudgeDelayX, P::JudgeDelayY });
		}
		return result;
	}

	if (Text::StartsWith(line, "#SIZE")) {
		result.group = GroupSize;
		const std::string text = OldArgument(line, 5);
		if (text.empty()) { return std::nullopt; }
		v.size = TryFloat(text);
		mark({ P::Size });
		return result;
	}

	if (Text::StartsWith(line, "#COLOR")) {
		result.group = GroupColor;
		const std::string text = OldArgument(line, 6);
		if (text.empty()) { return std::nullopt; }
		const auto a = OldSplit(text, ' ');
		v.r = TryFloat(a.at(0));
		v.g = TryFloat(a.at(1));
		v.b = TryFloat(a.at(2));
		v.a = TryFloat(a.at(3));
		mark({ P::ColorR, P::ColorG, P::ColorB, P::Alpha });
		return result;
	}

	if (Text::StartsWith(line, "#ANGLE")) {
		result.group = GroupAngle;
		const std::string text = OldArgument(line, 6);
		if (text.empty()) { return std::nullopt; }
		v.angle = TryFloat(text);
		mark({ P::Angle });
		return result;
	}
	return std::nullopt;
}

void TjaToTmgConverter::ApplyAssignment(const Assignment& assignment, std::vector<std::string>& out) {
	const bool gradationTarget = gradation_.state == 2 && gradation_.group[assignment.group];
	if (!gradationTarget) {
		// 普通に設定する (GRADATION start の後なら、それが変化前の値になる)
		const bool flipped = Flipped(now_);
		now_ = assignment.values;
		for (const auto& command : CommandsFor(assignment.group, now_)) { out.push_back(command); }
		// スクロールの実部の符号が変わったら、向きの補正 (ShownAngle) も書き直す
		if (assignment.group == GroupScroll && Flipped(now_) != flipped) {
			for (const auto& command : CommandsFor(GroupAngle, now_)) { out.push_back(command); }
		}
		if (gradation_.state == 4) { gradation_.group[assignment.group] = true; }
		return;
	}

	// GRADATION end の後: 変化後の値として覚えるだけ
	for (int p = 0; p < (int)GradationParamType::Count; ++p) {
		if (!assignment.flags[p]) { continue; }
		double* target = Slot(gradation_.to, (GradationParamType)p);
		const double* source = Slot(const_cast<Values&>(assignment.values), (GradationParamType)p);
		if (target == nullptr || source == nullptr) { continue; }
		gradation_.flags[p] = true;
		*target = *source;
	}
}

double* TjaToTmgConverter::Slot(Values& values, GradationParamType param) {
	using P = GradationParamType;
	switch (param) {
	case P::Scroll: return &values.scroll;
	case P::Scrolli: return &values.scrolli;
	case P::JudgeDelaySec: return &values.judgeSec;
	case P::JudgeDelayX: return &values.judgeX;
	case P::JudgeDelayY: return &values.judgeY;
	case P::ColorR: return &values.r;
	case P::ColorG: return &values.g;
	case P::ColorB: return &values.b;
	case P::Alpha: return &values.a;
	case P::Size: return &values.size;
	case P::Angle: return &values.angle;
	default: return nullptr; // 旧版の .tja には無い (極座標の各値・小節線の大きさ)
	}
}

// 旧版はスクロールの実部が負のとき、ノーツの四隅を反転していた (スクロールの向き + 180°)。
// .tmg はスクロールの向きだけ回すので、負なら #ANGLE に 180° を足して旧版と同じ向きにする (小節線は 180° 回しても同じ)
bool TjaToTmgConverter::Flipped(const Values& v) {
	return v.scroll < 0;
}

double TjaToTmgConverter::ShownAngle(const Values& v) {
	return v.angle + (Flipped(v) ? 180 : 0);
}

std::string TjaToTmgConverter::BarlineCommand(const Values& v) {
	// SIZE が 0 だと割れない (.tmg では小節線も消える)
	const double scale = v.size != 0 && std::isfinite(v.size) ? v.size : 1;
	return "#BARLINESIZE(" + Number(v.barlineW / scale) + ", " + Number(v.barlineH / scale) + ")";
}

std::vector<std::string> TjaToTmgConverter::CommandsFor(Group group, const Values& v) const {
	switch (group) {
	case GroupScroll:
		// .tmg の #SCROLL(実部, 虚部) の虚部は譜面の表記 (上が正) なので、scrolli (画面座標の y の向き) の符号を反転して書く
		return { v.scrolli == 0 ? "#SCROLL(" + Number(v.scroll) + ")" : "#SCROLL(" + Number(v.scroll) + ", " + Number(-v.scrolli) + ")" };
	case GroupJudgeDelay:
		return { "#JUDGEDELAY(Sec_Pos, " + Number(v.judgeSec) + ", " + Number(v.judgeX) + ", " + Number(v.judgeY) + ")" };
	case GroupSize:
		return { "#SIZE(" + Number(v.size) + ")", BarlineCommand(v) };
	case GroupColor:
		return { "#COLOR(" + Number(v.r) + ", " + Number(v.g) + ", " + Number(v.b) + ")", "#ALPHA(" + Number(v.a) + ")" };
	case GroupAngle:
		return { "#ANGLE(" + Number(ShownAngle(v)) + ")" };
	default:
		return {};
	}
}

// ------------------------------------------------------------
// GRADATION
// ------------------------------------------------------------

void TjaToTmgConverter::ConvertGradationCommand(const std::string& line, std::vector<std::string>& out) {
	const std::string text = OldArgument(line, 10);
	if (text.empty()) { return; }
	const auto a = OldSplit(text, ' ');
	if (Text::EqualsIgnoreCase(a.at(0), "start")) {
		gradation_.state = 4;
		gradation_.seconds = TryFloat(a.at(1));
		gradation_.mode = TryInt(a.at(2)).value_or(0);
		gradation_.curve = TryInt(a.at(3)).value_or(0);
	}
	if (Text::EqualsIgnoreCase(a.at(0), "end")) {
		gradation_.state = 2;
	}
	if (Text::EqualsIgnoreCase(a.at(0), "init")) {
		// ここで GRADATION の効果を止める。.tmg の End は値を変化後に揃えるが、
		// 旧版は変化前の値 (今の値) のままだったので、命令を足して戻す
		gradation_.state = 3;
		active_.on = false;
		out.push_back("#GRADATION(End)");
		for (int group = 0; group < GroupCount; ++group) {
			if (!lastGradationGroups_[group]) { continue; }
			for (const auto& command : CommandsFor((Group)group, now_)) { out.push_back(command); }
		}
	}
}

void TjaToTmgConverter::BeforeNote(std::vector<std::string>& out, double noteTime) {
	using P = GradationParamType;
	if (gradation_.state == 2) {
		// このノーツの時刻の「秒」前から、このノーツの時刻までに 変化前 → 変化後 へ
		ActiveGradation g;
		g.on = true;
		g.from = now_;
		g.seconds = gradation_.seconds;
		g.mode = gradation_.mode;
		g.curve = gradation_.curve;
		g.startTime = noteTime;
		for (int p = 0; p < (int)P::Count; ++p) {
			if (!gradation_.flags[p]) { continue; }
			double* d = Slot(g.delta, (P)p);
			if (d == nullptr) { continue; }
			g.flags[p] = true;
			*d = *Slot(gradation_.to, (P)p) - *Slot(now_, (P)p);
		}
		g.final = now_;
		for (int p = 0; p < (int)P::Count; ++p) {
			if (g.flags[p]) { *Slot(g.final, (P)p) = *Slot(gradation_.to, (P)p); }
		}
		active_ = g;
		WriteGradation(active_, now_, active_.seconds, out);
	}
	else if (active_.on) {
		// 旧版はこのノーツにも同じ変化量を足していた。値が今の .tmg の範囲と違うなら、このノーツから掛け直す
		bool differs = false;
		for (int p = 0; p < (int)P::Count; ++p) {
			if (active_.flags[p] && *Slot(now_, (P)p) != *Slot(active_.from, (P)p)) { differs = true; }
		}
		if (differs) {
			active_.from = now_;
			WriteGradation(active_, now_, active_.seconds + (noteTime - active_.startTime), out);
		}
	}
	// 旧版はノーツを置くたびに GRADATION の状態をすべて戻していた
	gradation_ = GradationState();
}

void TjaToTmgConverter::WriteGradation(const ActiveGradation& g, const Values& from, double offset, std::vector<std::string>& out) {
	using P = GradationParamType;
	Values to = from;
	for (int p = 0; p < (int)P::Count; ++p) {
		if (g.flags[p]) { *Slot(to, (P)p) = *Slot(from, (P)p) + *Slot(g.delta, (P)p); }
	}
	auto has = [&g](P p) { return g.flags[(int)p]; };

	// 次のときは区切った直線で書く
	//   - 旧版は変化中、変化前のスクロールの向きで回していた (スクロールの向きが変わると .tmg とずれる)
	//   - 旧版は変化し終えると範囲の全ノーツを開始ノーツの変化後の値にしていた (値の違うノーツは最後に値が飛ぶ)
	//   - .tmg と旧版でイージングの式が違う (InOut の Back・Elastic)
	Values fin = from;
	bool snap = false;
	for (int p = 0; p < (int)P::Count; ++p) {
		if (!g.flags[p]) { continue; }
		*Slot(fin, (P)p) = *Slot(g.final, (P)p);
		if (*Slot(fin, (P)p) != *Slot(to, (P)p)) { snap = true; }
	}
	const bool scrolls = has(P::Scroll) || has(P::Scrolli);
	const bool rotates = scrolls && (std::atan2(from.scrolli, from.scroll) != std::atan2(to.scrolli, to.scroll) || Flipped(from) != Flipped(fin));
	const bool easeDiffers = g.mode == 2 && (g.curve == 8 || g.curve == 9);
	// Back・Elastic・Bounce はイージングの値が 0〜1 の外に出る・途中で 1 になるので、「1 になったら変化し終えた」と見分けられない (区切った直線で書く)
	// (Bounce も途中でちょうど 1 になる (t = 1/2.75 など) ので除く)
	const bool overshoots = g.mode >= 0 && g.mode <= 2 && (g.curve == 8 || g.curve == 9 || g.curve == 10);
	if ((snap || rotates) && !easeDiffers && !overshoots) {
		if (!progressDefined_) {
			out.push_back(std::string("#VARIABLE(Define, ") + ProgressVariable + " in double, 0)");
			progressDefined_ = true;
		}
		out.push_back("#GRADATION(Set, " + EaseArguments(g.mode, g.curve) + ", " + Number(offset) + ", " + Number(g.seconds) + ")");
		WriteFormulaGradation(g, from, out);
		return;
	}
	if (snap || rotates || easeDiffers) {
		WriteSampledGradation(g, from, offset, snap || rotates, out);
		return;
	}

	out.push_back("#GRADATION(Set, " + EaseArguments(g.mode, g.curve) + ", " + Number(offset) + ", " + Number(g.seconds) + ")");
	std::fill(std::begin(lastGradationGroups_), std::end(lastGradationGroups_), false);
	if (has(P::Scroll) || has(P::Scrolli)) {
		out.push_back("#SCROLL(" + Range(from.scroll, to.scroll) + ", " + Range(-from.scrolli, -to.scrolli) + ")");
		lastGradationGroups_[GroupScroll] = true;
	}
	const bool ms = has(P::JudgeDelaySec);
	const bool xy = has(P::JudgeDelayX) || has(P::JudgeDelayY);
	if (ms && xy) {
		out.push_back("#JUDGEDELAY(Sec_Pos, " + Range(from.judgeSec, to.judgeSec) + ", " + Range(from.judgeX, to.judgeX) + ", " + Range(from.judgeY, to.judgeY) + ")");
	}
	else if (ms) {
		out.push_back("#JUDGEDELAY(Sec, " + Range(from.judgeSec, to.judgeSec) + ")");
	}
	else if (xy) {
		out.push_back("#JUDGEDELAY(Pos, " + Range(from.judgeX, to.judgeX) + ", " + Range(from.judgeY, to.judgeY) + ")");
	}
	if (ms || xy) { lastGradationGroups_[GroupJudgeDelay] = true; }
	if (has(P::Size)) {
		out.push_back("#SIZE(" + Range(from.size, to.size) + ")");
		// 小節線の大きさは変化の両端で旧版と同じになる (途中は SIZE の変化に合わせて少し変わる)
		auto per = [](double length, double size) { return size != 0 && std::isfinite(size) ? length / size : length; };
		out.push_back("#BARLINESIZE(" + Range(per(from.barlineW, from.size), per(from.barlineW, to.size)) + ", " + Range(per(from.barlineH, from.size), per(from.barlineH, to.size)) + ")");
		lastGradationGroups_[GroupSize] = true;
	}
	if (has(P::ColorR) || has(P::ColorG) || has(P::ColorB)) {
		out.push_back("#COLOR(" + Range(from.r, to.r) + ", " + Range(from.g, to.g) + ", " + Range(from.b, to.b) + ")");
		lastGradationGroups_[GroupColor] = true;
	}
	if (has(P::Alpha)) {
		out.push_back("#ALPHA(" + Range(from.a, to.a) + ")");
		lastGradationGroups_[GroupColor] = true;
	}
	// 向きの補正は、変化中は変化前のスクロール、変化後は変化後のスクロールで決まる (旧版)。
	// スクロールの符号が変わるなら、ANGLE を変化させなくても補正を変化後に合わせる
	if (has(P::Angle) || Flipped(from) != Flipped(to)) {
		out.push_back("#ANGLE(" + Range(ShownAngle(from), ShownAngle(to)) + ")");
		lastGradationGroups_[GroupAngle] = true;
	}
	out.push_back("#GRADATION(Start)");
}

// 区切りの数 (GRADATION ごと)
//   終わりに値・向きが飛ぶもの: 最後の 1 区切りで変化し終えた値へ飛ぶので (旧版は変化し終えたフレームで値を書き換えていた)、
//                                 最後の区切りが 1 フレーム (1/60 秒) 以内になる数
//   飛ばないもの (イージングの式が .tmg と違うだけ): 直線でつないだ誤差が、イージングの値で MaxEaseError 以下になる最小の数
int TjaToTmgConverter::SegmentsFor(const ActiveGradation& g, bool jumps) {
	constexpr int minimum = 2, maximum = 1024;
	if (jumps) {
		const double frames = g.seconds * 60;
		return std::isfinite(frames) ? std::clamp((int)std::ceil(frames - 1e-9), minimum, maximum) : minimum;
	}
	constexpr double MaxEaseError = 0.002;
	constexpr int fallback = 64;
	for (int n = minimum; n <= fallback; ++n) {
		double worst = 0;
		for (int k = 0; k < n; ++k) {
			const double a = OldEaseRate((double)k / n, g.mode, g.curve);
			const double b = OldEaseRate((double)(k + 1) / n, g.mode, g.curve);
			for (int i = 1; i < 16; ++i) {
				const double u = (k + i / 16.0) / n;
				worst = (std::max)(worst, std::abs(OldEaseRate(u, g.mode, g.curve) - (a + (b - a) * (i / 16.0))));
			}
		}
		if (worst <= MaxEaseError) { return n; }
	}
	return fallback;
}

// 変化中は「変化前 + 変化量 × e」、変化し終えたら (e がちょうど 1) 旧版の変化し終えた値。e は .tmg がイージングした進み。
// 旧版の向き (変化中は変化前のスクロールの向きで回す) は、Math.atan2 でその時点のスクロールの向きを引いて #ANGLE に足す
void TjaToTmgConverter::WriteFormulaGradation(const ActiveGradation& g, const Values& from, std::vector<std::string>& out) {
	using P = GradationParamType;
	auto has = [&g](P p) { return g.flags[(int)p]; };
	const std::string e = ProgressVariable;
	const std::string end = "Math.floor(" + e + ")"; // 変化し終えたときだけ 1
	auto num = [](double value) { return "(" + Number(value) + ")"; };
	// 変化中の値の式 (変化しない種類なら変化前の値)
	auto during = [&](P p) {
		const double base = *Slot(from, p);
		if (!has(p)) { return num(base); }
		return "(" + num(base) + " + " + num(*Slot(g.delta, p)) + " * " + e + ")";
	};
	auto finalOf = [&](P p) { return has(p) ? *Slot(g.final, p) : *Slot(from, p); };
	// 「変化中の式」と「変化し終えた値」を合わせた式 (終わりに飛ばないなら a~b の並び)
	auto value = [&](P p, double scale) {
		const double base = *Slot(from, p), last = finalOf(p);
		if (!has(p)) { return Number(base * scale); }
		if (base + *Slot(g.delta, p) == last) { return Number(base * scale) + "~" + Number(last * scale); }
		return "((1 - " + end + ") * " + during(p) + " * " + num(scale) + " + " + end + " * " + num(last * scale) + ")";
	};

	std::fill(std::begin(lastGradationGroups_), std::end(lastGradationGroups_), false);
	out.push_back(std::string("#VARIABLE(Write, ") + e + ", 0~1)");
	if (has(P::Scroll) || has(P::Scrolli)) {
		out.push_back("#SCROLL(" + value(P::Scroll, 1) + ", " + value(P::Scrolli, -1) + ")");
		lastGradationGroups_[GroupScroll] = true;
	}
	const bool ms = has(P::JudgeDelaySec);
	const bool xy = has(P::JudgeDelayX) || has(P::JudgeDelayY);
	if (ms && xy) { out.push_back("#JUDGEDELAY(Sec_Pos, " + value(P::JudgeDelaySec, 1) + ", " + value(P::JudgeDelayX, 1) + ", " + value(P::JudgeDelayY, 1) + ")"); }
	else if (ms) { out.push_back("#JUDGEDELAY(Sec, " + value(P::JudgeDelaySec, 1) + ")"); }
	else if (xy) { out.push_back("#JUDGEDELAY(Pos, " + value(P::JudgeDelayX, 1) + ", " + value(P::JudgeDelayY, 1) + ")"); }
	if (ms || xy) { lastGradationGroups_[GroupJudgeDelay] = true; }
	if (has(P::Size)) {
		out.push_back("#SIZE(" + value(P::Size, 1) + ")");
		// 小節線の大きさ: 旧版は SIZE で拡大しないので、.tmg ではその時点の SIZE で割る
		auto barline = [&](double length) {
			const double last = finalOf(P::Size);
			const std::string now = "(" + num(length) + " / " + during(P::Size) + ")";
			const double after = last != 0 && std::isfinite(last) ? length / last : length;
			return "((1 - " + end + ") * " + now + " + " + end + " * " + num(after) + ")";
		};
		out.push_back("#BARLINESIZE(" + barline(from.barlineW) + ", " + barline(from.barlineH) + ")");
		lastGradationGroups_[GroupSize] = true;
	}
	if (has(P::ColorR) || has(P::ColorG) || has(P::ColorB)) {
		out.push_back("#COLOR(" + value(P::ColorR, 1) + ", " + value(P::ColorG, 1) + ", " + value(P::ColorB, 1) + ")");
		lastGradationGroups_[GroupColor] = true;
	}
	if (has(P::Alpha)) {
		out.push_back("#ALPHA(" + value(P::Alpha, 1) + ")");
		lastGradationGroups_[GroupColor] = true;
	}
	if (has(P::Angle) || has(P::Scroll) || has(P::Scrolli)) {
		constexpr double toDeg = 180 / std::numbers::pi;
		Values fin = from;
		for (int p = 0; p < (int)P::Count; ++p) { if (has((P)p)) { *Slot(fin, (P)p) = finalOf((P)p); } }
		// 変化中: 変化前の向き + 角度 + (変化前が負なら 180) - その時点のスクロールの向き
		const double baseDir = std::atan2(from.scrolli, from.scroll) * toDeg + (Flipped(from) ? 180 : 0);
		const std::string now = "(" + num(baseDir) + " + " + during(P::Angle) + " - Math.atan2(" + during(P::Scrolli) + ", " + during(P::Scroll) + ") * " + num(toDeg) + ")";
		// 変化し終えた: 変化後の角度 + (変化後が負なら 180) (旧版も .tmg も変化後のスクロールの向きで回す)
		const double after = fin.angle + (Flipped(fin) ? 180 : 0);
		out.push_back("#ANGLE(((1 - " + end + ") * " + now + " + " + end + " * " + num(after) + "))");
		lastGradationGroups_[GroupAngle] = true;
	}
	out.push_back("#GRADATION(Start)");
}

void TjaToTmgConverter::WriteSampledGradation(const ActiveGradation& g, const Values& from, double offset, bool jumps, std::vector<std::string>& out) {
	using P = GradationParamType;
	auto has = [&g](P p) { return g.flags[(int)p]; };
	const int segments = SegmentsFor(g, jumps);
	// 区切りごとの値。k < segments は旧版の変化中の値 (変化前 + 変化量 × イージング)、最後は変化し終えた値
	std::vector<Values> v((size_t)segments + 1, from);
	for (int k = 0; k <= segments; ++k) {
		const double e = OldEaseRate((double)k / segments, g.mode, g.curve);
		for (int p = 0; p < (int)P::Count; ++p) {
			if (!g.flags[p]) { continue; }
			*Slot(v[(size_t)k], (P)p) = k < segments ? *Slot(from, (P)p) + *Slot(g.delta, (P)p) * e : *Slot(g.final, (P)p);
		}
	}
	auto list = [&v](auto value) {
		std::string text;
		for (size_t k = 0; k < v.size(); ++k) { text += (k ? "~" : "") + Number(value(v[k])); }
		return text;
	};

	out.push_back("#GRADATION(Set, In, Linear, " + Number(offset) + ", " + Number(g.seconds) + ")");
	std::fill(std::begin(lastGradationGroups_), std::end(lastGradationGroups_), false);
	if (has(P::Scroll) || has(P::Scrolli)) {
		out.push_back("#SCROLL(" + list([](const Values& x) { return x.scroll; }) + ", " + list([](const Values& x) { return -x.scrolli; }) + ")");
		lastGradationGroups_[GroupScroll] = true;
	}
	const bool ms = has(P::JudgeDelaySec);
	const bool xy = has(P::JudgeDelayX) || has(P::JudgeDelayY);
	const std::string sec = list([](const Values& x) { return x.judgeSec; });
	const std::string px = list([](const Values& x) { return x.judgeX; });
	const std::string py = list([](const Values& x) { return x.judgeY; });
	if (ms && xy) { out.push_back("#JUDGEDELAY(Sec_Pos, " + sec + ", " + px + ", " + py + ")"); }
	else if (ms) { out.push_back("#JUDGEDELAY(Sec, " + sec + ")"); }
	else if (xy) { out.push_back("#JUDGEDELAY(Pos, " + px + ", " + py + ")"); }
	if (ms || xy) { lastGradationGroups_[GroupJudgeDelay] = true; }
	if (has(P::Size)) {
		auto per = [](double length, double size) { return size != 0 && std::isfinite(size) ? length / size : length; };
		out.push_back("#SIZE(" + list([](const Values& x) { return x.size; }) + ")");
		out.push_back("#BARLINESIZE(" + list([&](const Values& x) { return per(from.barlineW, x.size); }) + ", " + list([&](const Values& x) { return per(from.barlineH, x.size); }) + ")");
		lastGradationGroups_[GroupSize] = true;
	}
	if (has(P::ColorR) || has(P::ColorG) || has(P::ColorB)) {
		out.push_back("#COLOR(" + list([](const Values& x) { return x.r; }) + ", " + list([](const Values& x) { return x.g; }) + ", " + list([](const Values& x) { return x.b; }) + ")");
		lastGradationGroups_[GroupColor] = true;
	}
	if (has(P::Alpha)) {
		out.push_back("#ALPHA(" + list([](const Values& x) { return x.a; }) + ")");
		lastGradationGroups_[GroupColor] = true;
	}
	if (has(P::Angle) || has(P::Scroll) || has(P::Scrolli)) {
		// 旧版の向き: 変化中は「変化前のスクロールの向き + 角度」、変化し終えたら「変化後のスクロールの向き + 角度」。
		// .tmg はその時点のスクロールの向きで回すので、その差を #ANGLE に足す (隣どうしで 360° 飛ばないようにつなぐ)
		constexpr double toDeg = 180 / std::numbers::pi;
		const double baseDir = std::atan2(from.scrolli, from.scroll) * toDeg;
		std::vector<double> angles(v.size());
		for (size_t k = 0; k < v.size(); ++k) {
			const bool last = k + 1 == v.size();
			const double oldDir = last ? std::atan2(v[k].scrolli, v[k].scroll) * toDeg : baseDir;
			const double flip = Flipped(last ? v[k] : from) ? 180 : 0;
			double a = oldDir + v[k].angle + flip - std::atan2(v[k].scrolli, v[k].scroll) * toDeg;
			if (k > 0) {
				// 隣との差を ±180° の中に収める。1 周ずつ足し引きすると、差がとても大きい・数でないときに終わらないので、周の数を一度に求める
				const double difference = a - angles[k - 1];
				if (std::isfinite(difference)) {
					if (difference > 180) { a -= 360 * std::ceil((difference - 180) / 360); }
					else if (difference < -180) { a += 360 * std::ceil((-difference - 180) / 360); }
				}
			}
			angles[k] = a;
		}
		std::string text;
		for (size_t k = 0; k < angles.size(); ++k) { text += (k ? "~" : "") + Number(angles[k]); }
		out.push_back("#ANGLE(" + text + ")");
		lastGradationGroups_[GroupAngle] = true;
	}
	out.push_back("#GRADATION(Start)");
}

double TjaToTmgConverter::OldEaseRate(double x, int mode, int curve) {
	if (mode < 0 || mode > 2 || curve < 1 || curve > 10) { return x; }
	// InOut の Back・Elastic だけ .tmg (Easing::Rate) と式が違う
	if (mode == 2 && curve == 8) {
		const double c1 = 1.70158;
		const double c2 = c1 * 1.525;
		return x < 0.5
			? std::pow(2 * x, 2) * ((c2 + 1) * 2 * x - c2) / 2
			: (std::pow(2 * x - 2, 2) * ((c2 + 1) * (x * 2 - 2) + c2) + 2) / 2;
	}
	if (mode == 2 && curve == 9) {
		const double c5 = 2 * std::numbers::pi / 4.5;
		return x == 0 ? 0 : x == 1 ? 1 : x < 0.5
			? -(std::pow(2, 20 * x - 10) * std::sin((20 * x - 11.125) * c5)) / 2
			: std::pow(2, -20 * x + 10) * std::sin((20 * x - 11.125) * c5) / 2 + 1;
	}
	return Easing::Rate(x, (EaseMode)mode, (EaseCurve)curve);
}

// ------------------------------------------------------------
// 時刻 (旧版の nowabstime と同じ進め方)
// ------------------------------------------------------------

int TjaToTmgConverter::CountBarNotes() const {
	int count = 0;
	for (int o = lineIndex_; o < (int)lines_->size(); ++o) {
		const std::string& line = (*lines_)[o];
		if (line.find('#') != std::string::npos) { continue; }
		for (char c : line) {
			if (c >= '0' && c <= '9') { ++count; }
			else if (c == ',') { return count; }
		}
	}
	return count;
}

void TjaToTmgConverter::AdvanceTime(const std::string& line) {
	if (!inBar_) {
		barNotes_ = CountBarNotes();
		inBar_ = true;
	}
	for (char c : line) {
		if (c >= '0' && c <= '9') {
			time_ += 240 / bpm_ * measure_ / barNotes_; // (.tmg と同じ順で計算する)
			// 旧版: t = 240000 / nowbpm / bar * nowmeasure (float); nowabstime += t
			float t = 240000.f / oldBpm_;
			t = t / (float)barNotes_;
			t = t * oldMeasure_;
			oldMs_ = oldMs_ + t;
		}
		else if (c == ',') {
			// 空の小節 (行頭の ',') は 1 小節分進む
			if (line.find(',') == 0 && barNotes_ == 0) {
				time_ += 240 / bpm_ * measure_;
				float t = 240000.f / oldBpm_;
				t = t * oldMeasure_;
				oldMs_ = oldMs_ + t;
			}
			inBar_ = false;
			barNotes_ = 0;
		}
	}
}

// ------------------------------------------------------------
// 譜面分岐
// ------------------------------------------------------------

void TjaToTmgConverter::ConvertBranchCommand(char branch, std::vector<std::string>& out) {
	out.push_back(std::string("#") + branch + "()");
	if (!inBranch_) { return; }
	if (branchCount_ == 0) {
		branchBase_ = now_;
		branchTime_ = time_;
		branchBpm_ = bpm_;
		branchMeasure_ = measure_;
		branchOldMs_ = oldMs_;
		branchOldBpm_ = oldBpm_;
		branchOldMeasure_ = oldMeasure_;
	}
	else {
		// 旧版は SCROLL を分岐の開始時点に戻し、それ以外 (JUDGEDELAY・SIZE・COLOR・ANGLE) は前の分岐の終わりの値のままだった。
		// .tmg はすべて開始時点に戻すので、違うものだけ命令を足す
		time_ = branchTime_; // 旧版は時刻・BPM・拍子も分岐の開始時点に戻していた
		bpm_ = branchBpm_;
		measure_ = branchMeasure_;
		oldMs_ = branchOldMs_;
		oldBpm_ = branchOldBpm_;
		oldMeasure_ = branchOldMeasure_;
		now_.scroll = branchBase_.scroll;
		now_.scrolli = branchBase_.scrolli;
		const Values& base = branchBase_;
		const bool differs[GroupCount] = {
			false,
			now_.judgeSec != base.judgeSec || now_.judgeX != base.judgeX || now_.judgeY != base.judgeY,
			now_.size != base.size || now_.barlineW != base.barlineW || now_.barlineH != base.barlineH,
			now_.r != base.r || now_.g != base.g || now_.b != base.b || now_.a != base.a,
			ShownAngle(now_) != ShownAngle(base),
		};
		for (int group = 0; group < GroupCount; ++group) {
			if (!differs[group]) { continue; }
			for (const auto& command : CommandsFor((Group)group, now_)) { out.push_back(command); }
		}
	}
	++branchCount_;
}

} // namespace tmg
