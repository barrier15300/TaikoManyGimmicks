#pragma once
#include "Platform.h"
#include "Chart/ChartReadOptions.h"
#include "Chart/ChartResult.h"

namespace tmg {

class Localization;

// 譜面エディター: .tmg の #JPOSSCROLL(秒, x, y) を、#JPOSSTART(…)〜#JPOSEND() に書き直す。
//
// #JPOSSCROLL は、音符から決めた秒数だけ動く (終わりは音符と関係なく、次の動きと重なれば足される)。#JPOSSTART〜#JPOSEND は、
// 音符から音符まで動く。そこで、1 つの #JPOSSCROLL を、次の #JPOSSCROLL が始まるまでの区間 1 つにし、
// 動き終わりが音符の間なら、キーの時刻で表す (Times::Keep) か、近い方の音符にそろえる (Times::Snap)。
// 重なっていた分は、足した位置をキーに並べる (直線の動きどうしなので、ずれない)。
// ファイルに書いてある全部の難易度に掛ける。書き直せないものは、そのまま残して理由を返す
class JposScrollConverter {
public:
	enum class Times {
		Keep, // 動き終わりの時刻を保つ
		Snap, // 動き終わりを、近い方の音符 (0 を含む) の時刻にそろえる
	};
	// 書き直さなかった #JPOSSCROLL
	class Left {
	public:
		int line = 0; // 行 (書き直した後の文の、0 から)
		std::string reason;
	};
	class Result {
	public:
		std::string text;       // 書き直した文
		int converted = 0;      // 書き直した #JPOSSCROLL の数 (行の数)
		std::vector<Left> left; // 残したもの (行の順)
	};

	JposScrollConverter(const ChartReadOptions& options, const Localization& lang) : options_(options), lang_(lang) {}
	// path の文 text を書き直す (texts: 取り込むファイルのうち、ファイルの代わりに読む文。ChartLint と同じ)。譜面を読めなければ、そのエラー
	ChartResult<Result> Convert(const std::string& path, const std::string& text, Times times, const std::map<std::string, std::string>& texts = {}) const;
	// 文に #JPOSSCROLL の行があるか
	static bool Uses(const std::vector<std::string>& lines);

private:
	ChartReadOptions options_;
	const Localization& lang_;
};

} // namespace tmg
