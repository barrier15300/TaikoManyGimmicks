#pragma once
#include "Platform.h"

namespace tmg {

// 譜面の文の、行ごとの「流れ」: #LAYERSTART で重ねる範囲と、分岐 (#BRANCHSTART) の段 (#N・#E・#M) の、どの中にあるか。
//
// 値を変える命令 (#SCROLL など) は、書いた所から同じ流れの後ろへ続く。重ねる範囲・段の始まりには、その囲みの始まりの状態が続き、
// 囲みを閉じた後ろには、重ねる範囲なら元の範囲 (#LAYERSTART のすぐ後ろ)、分岐なら最後に書いた段の、終わりの状態が続く
// (読み込みと同じ。Chart/TmgChartParser・TjaChartParser)。
// 譜面エディターが、音符の前に書いた命令が後ろのどの音符まで効くかを決めるのに使う
class LineFlows {
public:
	explicit LineFlows(const std::vector<std::string>& lines);
	// 行 a と行 b が、同じ流れにあるか
	bool Same(int a, int b) const { return places_[(size_t)a] == places_[(size_t)b]; }
	// 行 from の状態が、後ろの行 to へ続くか (間で決め直されなければ)
	bool Reaches(int from, int to) const;
	// 行 from から行 to へ続く流れの途中に、行 line があるか (その行の命令が、to に効くか)
	bool On(int line, int from, int to) const;

private:
	// 囲み 1 つの中の場所
	class Place {
	public:
		int block = 0;   // 囲みの番号 (blocks_)
		int section = 0; // 何番目の範囲・段か (kBefore: #BRANCHSTART と最初の段の間)
		bool operator==(const Place&) const = default;
	};
	// 囲み 1 つ (#LAYERSTART〜#LAYEREND か、#BRANCHSTART〜#BRANCHEND)
	class Block {
	public:
		bool branch = false;
		int exit = 0; // 閉じた後ろへ続く範囲・段
	};
	static constexpr int kBefore = -1;
	static constexpr int kOutside = -2;
	// 行 line は、囲み block の何番目の範囲・段か (囲みの外なら kOutside)
	int SectionOf(int line, int block) const;

	std::vector<Block> blocks_;
	std::vector<std::vector<Place>> places_; // 行ごとの、入っている囲み (外から順に)
};

} // namespace tmg
