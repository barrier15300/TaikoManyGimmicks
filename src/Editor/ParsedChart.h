#pragma once
#include "Platform.h"
#include "Chart/ChartData.h"
#include "Chart/ChartReadOptions.h"
#include "Editor/ChartLines.h"
#include "Editor/ChartSourceMap.h"
#include <atomic>
#include <map>
#include <memory>
#include <thread>

namespace tmg {

class Localization;

// 譜面の文 (#INCLUDE を展開した行) と、その文から読んだ譜面との対応。
// いつも組で作り、作ったら変えない (行の番号を、違う文に当てはめないように)
class ChartText {
public:
	ChartLines source;
	ChartSourceMap map;
};

// 譜面エディターが読んだ譜面 (ゲームが読んだものとは別に、保存していない文・変えている値を書いた文を読んだもの)
class ParsedChart {
public:
	int version = -1;                      // どの文を読んだか (頼んだ側の数え方)
	bool ok = false;                       // 読めた
	std::string error;                     // 読めなかった理由
	std::shared_ptr<const ChartText> text; // 文と対応 (読めなかったら無い)
	ChartData chart;                       // (曲の前の空白は、頼まれた長さに合わせてある)

	// 読めて、文と対応が付いた
	bool Mapped() const { return ok && text->map.Valid(); }
};

// 裏のスレッドで、譜面の文を読む (1 つずつ)
class ChartReadJob {
public:
	class Request {
	public:
		int version = -1;
		std::string path;                         // 譜面のファイル (形式と、#INCLUDE の元の場所を決める)
		std::string text;                         // その文
		std::map<std::string, std::string> texts; // 取り込むファイルのうち、ファイルの中身の代わりに使う文 (ChartSource::PathKey ごと)
		ChartReadOptions options;
		int course = 0;
		unsigned int seed = 0;
		double blank = 0;                         // 曲の前の空白 (ゲームは読み込むときに足すことがあるので、ゲームの譜面に合わせる)
	};

	~ChartReadJob() { Join(); }
	bool Running() const { return worker_.joinable(); } // (読み終えて、まだ受け取っていないときも)
	void Start(Request request, const Localization& lang);
	std::unique_ptr<ParsedChart> Take();  // 読み終えていれば受け取る (まだ・捨てたものなら nullptr)
	void Discard() { discard_ = Running(); } // 今読んでいるものは、読み終えても渡さない
	void Join();                          // 読み終えるのを待って捨てる

private:
	std::thread worker_;
	std::atomic<bool> done_ = false;
	bool discard_ = false;
	std::unique_ptr<ParsedChart> result_; // (done_ になるまで、裏のスレッドだけが触る)
};

} // namespace tmg
