#pragma once
#include "Platform.h"
#include "Chart/ChartSource.h"

namespace tmg {

class ChartLines;

// 譜面エディター: 行の範囲から命令を消して、残った音符の行を整える (メニューの「編集」→「選んだ範囲の命令を消して整える...」)
//   - 途中に命令があって分かれていた小節は、間の命令が無くなれば 1 行につなぐ
//   - 範囲の後ろの音符が変わらないように、消した命令の最後の値を範囲のすぐ後ろに書ける (keepAfter)
//   - 譜面の形を決める命令 (#START・譜面分岐・重ねる範囲・#IF・#LOOP・#INCLUDE) は消さない
//   - #GRADATION は、値を変える命令が中に 1 つも残らないものを消す。#VARIABLE・#FUNCTION・#CURVE は、どこからも使わなくなったものを消せる (unusedNames)
//   - 始まりと終わりで 1 組のもの (#GRADATION・#TEMPOSTART・#JPOSSTART) が範囲からはみ出していれば、組のまま残す
class CommandRemover {
public:
	CommandRemover() = delete;

	// 消せる命令の種類 (2 つで 1 組の命令は 1 つにまとめる)
	class Kind {
	public:
		std::string key;   // 初めの命令の名前 ("#BARLINEOFF")。ゲームが知らない命令をまとめたものは空
		std::string label; // "#BARLINEOFF・#BARLINEON"
		bool look = false; // 見た目・流れ方だけの命令 (音符の時刻・遊び方は変わらない)
		int count = 0;     // 範囲の中の数
	};
	class Options {
	public:
		std::set<std::string> kinds; // 消す種類 (Kind::key)
		bool keepAfter = true;       // 消した命令の最後の値を、範囲のすぐ後ろに書く (後ろの音符に効いていたものだけ)
		bool unusedNames = true;     // どこからも使わなくなった #VARIABLE・#FUNCTION・#CURVE も消す
		bool shorten = false;        // 小節の文字を、音符の時刻が変わらない一番少ない数にする
	};
	class Result {
	public:
		std::vector<std::string> lines; // 文の全部の行
		int first = 0, last = -1;       // 整えた範囲の行 (後ろに書いた値の行も含む。空なら last < first)
		int removed = 0;                // 消した命令
		int joined = 0;                 // つないだ所
		int shortened = 0;              // 文字を減らした小節
		int restored = 0;               // 範囲の後ろに書いた値
		int kept = 0;                   // 消す種類だが、範囲からはみ出す組なので残した命令
		int lost = 0;                   // 範囲の後ろに書けなかった値 (#LOOP の中でだけ使える名前を使うもの・#IF で決まるもの・取り込むファイルの中に書くしかないもの)
	};

	// 行 [first, last] にある、消せる命令の種類 (見た目の命令が先。どちらも表の順)
	static std::vector<Kind> Find(const std::vector<std::string>& lines, ChartFormat format, int first, int last);
	// 行 [first, last] を整える。expanded: lines の #INCLUDE を展開したもの (取り込むファイルの中の命令・名前も調べる)
	static Result Remove(const std::vector<std::string>& lines, ChartFormat format, int first, int last, const Options& options, const ChartLines* expanded = nullptr);
};

} // namespace tmg
