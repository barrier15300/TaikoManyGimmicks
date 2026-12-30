#include "Suites.h"
#include "Util/Encoding.h"
#include "Util/FileIo.h"
#include "Util/Formula.h"
#include "Util/Localization.h"
#include "Util/NumberParse.h"
#include "Util/Sha256.h"
#include "Util/Spring.h"
#include "Util/Text.h"
#include "Util/TextFileReader.h"
#include "Util/TextLines.h"

namespace tmg::tests {
namespace {

void Numbers(TestRun& run) {
	run.Begin("数の読み書き");
	int i = -1;
	run.Check(NumberParse::TryInt(" +12 ", i) && i == 12, "前後の空白と先頭の + は許す");
	run.Check(!NumberParse::TryInt("12a", i) && i == 12, "途中までの数は読まず、値も変えない");
	run.Check(!NumberParse::TryInt("+-1", i), "符号は 1 つ");
	run.Check(!NumberParse::TryInt("99999999999", i), "範囲の外");
	double d = 0;
	run.Check(NumberParse::TryDouble("1e3", d) && d == 1000, "指数");
	run.Check(!NumberParse::TryDouble("inf", d) && !NumberParse::TryDouble("nan", d) && !NumberParse::TryDouble("1e999", d), "有限の数だけ");
	run.Equal(NumberParse::PrefixFloat("2.5s", d), 3u, "先頭の数の長さ");
	run.Equal(NumberParse::Leading<int>(" 12abc"), 12, "先頭の数だけ");
	run.Equal(NumberParse::ToTrimmed(1.50, 6), "1.5", "終わりの 0 を取る");
	run.Equal(NumberParse::ToTrimmed(-0.0000001, 6), "0", "-0 は 0");
	run.Equal(NumberParse::ToFixed(1.0, 2), "1.00", "桁数を決めて書く");
	for (const double value : { 0.1, 1.0 / 3, 174.99999999999997, 1e-7, -2.5e10 }) {
		run.Check(NumberParse::TryDouble(NumberParse::ToString(value), d) && d == value, "書いた数を読むと元に戻る");
	}
}

void Strings(TestRun& run) {
	run.Begin("文字列");
	run.Equal(Text::RemoveComment("1111, // メモ"), "1111, ", "コメント");
	run.Equal(Text::TrimView("\t a b \t"), "a b", "前後の空白とタブ");
	run.Equal(Text::Split("a,,b,", ',').size(), 2u, "空の要素は捨てる");
	run.Equal(Text::ExtractNumber("x-1.5秒"), "-1.5", "数の文字だけ");
	run.Equal(Text::AfterColon("WAVE:a:b.ogg"), "a:b.ogg", "最初の : の後ろ");
	run.Check(Text::ParseBool("True", true, false) == true && !Text::ParseBool("True", false, false), "真偽 (大文字小文字)");
	run.Check(Text::ParseBool("1", false, true) == true && !Text::ParseBool("1", false, false), "真偽 (数字)");
}

void Encodings(TestRun& run) {
	run.Begin("文字コード");
	const std::string title = "TITLE:夏祭り\n#START\n"; // (Shift-JIS にして読み戻す)
	const std::optional<std::string> sjis = Encoding::Encode(title, TextEncoding::ShiftJis);
	if (run.Check(sjis && *sjis != title, "Shift-JIS にできる")) {
		const Encoding::Detection detected = Encoding::Detect(*sjis);
		run.Check(detected.encoding == TextEncoding::ShiftJis && detected.basis == Encoding::Basis::Title, "TITLE から Shift-JIS と分かる");
		run.Equal(Encoding::ToUtf8(*sjis), title, "Shift-JIS から UTF-8");
	}
	run.Check(Encoding::Detect(title).encoding == TextEncoding::Utf8, "TITLE から UTF-8 と分かる");
	run.Equal(Encoding::ToUtf8("\xEF\xBB\xBF" + title), title, "BOM は除く");
	run.Check(!Encoding::Encode("😀", TextEncoding::ShiftJis), "Shift-JIS に無い文字");
	run.Check(Encoding::Detect("TITLE:a\n", TextEncoding::ShiftJis).encoding == TextEncoding::ShiftJis, "決められなければ取り込んだ元のもの");
	run.Check(!Encoding::IsValidUtf8("\xE3\x81") && Encoding::IsValidUtf8("あ"), "UTF-8 として正しいか");
}

void Lines(TestRun& run) {
	run.Begin("行の索引");
	TextFileReader reader;
	reader.Assign("a\r\n\nb\rc\nd\n");
	if (run.Equal(reader.LineCount(), 4u, "行の数 (終わりの改行の後ろに行を作らない)")) {
		run.Equal(reader.Line(0), "a", "行末の \\r は除く");
		run.Equal(reader.Line(1), "", "空の行");
		run.Equal(reader.Line(2), "b\rc", "途中の \\r では分けない");
	}
	const TextFileReader moved = std::move(reader);
	run.Equal(moved.Line(3), "d", "ムーブしても行が読める");

	// 画面に出す文 (終わりの改行の後ろも 1 行) と、ファイルの行 (数えない)
	const auto joined = [](std::string_view text, TextLines::Tail tail) {
		std::string all;
		for (const std::string_view line : TextLines(text, tail)) { all += "[" + std::string(line) + "]"; }
		return all;
	};
	run.Equal(joined("a\r\n\nb\n", TextLines::Tail::Count), "[a][][b][]", "終わりの空の行も数える");
	run.Equal(joined("a\r\n\nb\n", TextLines::Tail::Ignore), "[a][][b]", "終わりの空の行は数えない");
	run.Equal(joined("a\n\n", TextLines::Tail::Ignore), "[a][]", "数えないのは最後の 1 つだけ");
	run.Equal(joined("", TextLines::Tail::Count), "[]", "空の文は空の 1 行");
	run.Equal(joined("", TextLines::Tail::Ignore), "", "空のファイルは 0 行");
	run.Equal(joined("a\r", TextLines::Tail::Ignore), "[a]", "改行の無い最後の行");
}

void Formulas(TestRun& run) {
	run.Begin("数式");
	const Localization lang;
	const auto value = [&](const std::string& text) { return Formula::Evaluate(text, lang); };
	run.Near(value("1 + 2 * 3"), 7, "掛け算が先");
	run.Near(value("(1 + 2) * -3"), -9, "括弧と符号");
	run.Near(value("2 ^ 10"), 1024, "べき乗");
	run.Near(value("7 % 4"), 3, "剰余");
	run.Near(value("Math.sin(PI / 2)"), 1, "関数と定数");
	for (const char* bad : { "1 / 0", "1 +", "(1", "nothing", "1e999", "Math.sqrt(-1)" }) {
		run.Throws<FormulaError>([&] { value(bad); }, bad);
	}

	FormulaScope scope(lang);
	run.Check(!scope.HasDefinitions(), "初めは何も定義していない");
	scope.DefineVariable("a", FormulaScope::ValueType::Int, 2.9);
	run.Near(scope.Evaluate("a * 2"), 4, "int の変数は 0 の方へ切り捨てる");
	run.Throws<FormulaError>([&] { scope.DefineVariable("a", FormulaScope::ValueType::Double, 0); }, "同じ名前の変数");
	scope.DefineFunction("f", { { "x" } }, FormulaScope::ValueType::Double, "x * a");
	scope.WriteVariable("a", 10);
	run.Near(scope.Evaluate("f(3)"), 30, "関数の中の変数は、呼んだときの値");
}

void Springs(TestRun& run) {
	run.Begin("目標へ寄せる値");
	Spring once(0.25), often(0.25);
	for (Spring* spring : { &once, &often }) {
		spring->Jump(100);
		spring->Follow(200);
	}
	run.Near(once.Value(), 100, "すぐには動かない");
	double previous = 100, fastest = 0;
	bool forward = true;
	for (int i = 0; i < 25; ++i) {
		often.Step(0.01);
		forward = forward && often.Value() > previous && often.Value() < 200;
		if (i == 0) { fastest = often.Value() - previous; }
		else { fastest = (std::max)(fastest, often.Value() - previous); }
		previous = often.Value();
	}
	once.Step(0.25);
	run.Check(forward, "戻らず、行き過ぎない");
	run.Check(std::abs(once.Value() - often.Value()) < 1e-6, "分けて進めても、同じ所にいる");
	run.Check(std::abs(once.Value() - 199) < 0.01, "決めた時間で、残りが 1% になる");
	Spring first(0.25);
	first.Follow(100);
	first.Step(0.01);
	run.Check(first.Value() < fastest / 2, "ゆっくり動き出す");
	often.Jump(5);
	often.Step(1);
	run.Near(often.Value(), 5, "Jump した所に止まる");
}

void Files(TestRun& run) {
	run.Begin("ファイルの名前と中身");
	for (const char* good : { "a.txt", "Skins/Default/a.png" }) { run.Check(FileIo::IsSafeRelative(Encoding::ToPath(good)), good); }
	for (const char* bad : { "", "../a", "a/../b", "/a", "C:/a", "a:b" }) { run.Check(!FileIo::IsSafeRelative(Encoding::ToPath(bad)), std::format("\"{}\" は使えない", bad)); }
	Sha256 hash;
	hash.Update(std::as_bytes(std::span(std::string_view("abc"))));
	run.Equal(hash.FinishHex(), "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad", "SHA-256 (FIPS 180-4 の例)");
}

} // namespace

void UtilTests::Run(TestRun& run) {
	Numbers(run);
	Strings(run);
	Encodings(run);
	Lines(run);
	Formulas(run);
	Springs(run);
	Files(run);
}

} // namespace tmg::tests
