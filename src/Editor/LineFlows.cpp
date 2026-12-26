#include "Editor/LineFlows.h"
#include "Editor/NoteEditing.h"
#include <algorithm>

namespace tmg {

LineFlows::LineFlows(const std::vector<std::string>& lines) {
	places_.reserve(lines.size());
	std::vector<Place> now;
	auto inside = [&](bool branch) { return !now.empty() && blocks_[(size_t)now.back().block].branch == branch; };
	auto open = [&](bool branch) {
		now.push_back(Place{ (int)blocks_.size(), branch ? kBefore : 0 });
		blocks_.push_back(Block{ branch, 0 });
	};
	for (const std::string& line : lines) {
		const std::string_view name = NoteEditing::CommandNameOf(line);
		// (段の印の行は新しい段に、ほかの印の行は前の範囲に入れる)
		if ((name == "#N" || name == "#E" || name == "#M") && inside(true)) { blocks_[(size_t)now.back().block].exit = ++now.back().section; }
		else if (name == "#BRANCHSTART" && inside(true)) { now.pop_back(); } // (#BRANCHEND の無い分岐は、次の #BRANCHSTART で閉じる)
		places_.push_back(now);
		if (name == "#LAYERSTART") { open(false); }
		else if (name == "#LAYERAND" && inside(false)) { ++now.back().section; }
		else if (name == "#LAYEREND" && inside(false)) { now.pop_back(); }
		else if (name == "#BRANCHSTART") { open(true); }
		else if (name == "#BRANCHEND" && inside(true)) { now.pop_back(); }
	}
}

int LineFlows::SectionOf(int line, int block) const {
	const std::vector<Place>& places = places_[(size_t)line];
	const auto it = std::find_if(places.begin(), places.end(), [block](const Place& place) { return place.block == block; });
	return it != places.end() ? it->section : kOutside;
}

bool LineFlows::Reaches(int from, int to) const {
	return std::all_of(places_[(size_t)from].begin(), places_[(size_t)from].end(), [&](const Place& place) {
		const int section = SectionOf(to, place.block);
		return place.section == kBefore || section == place.section || (section == kOutside && place.section == blocks_[(size_t)place.block].exit);
	});
}

bool LineFlows::On(int line, int from, int to) const {
	return std::all_of(places_[(size_t)line].begin(), places_[(size_t)line].end(), [&](const Place& place) {
		if (place.section == kBefore) { return true; }
		// (囲みの中へ入るか、中から出るなら、その範囲・段。通り過ぎるなら、後ろへ続く範囲・段)
		int section = SectionOf(to, place.block);
		if (section == kOutside) { section = SectionOf(from, place.block); }
		if (section == kOutside) { section = blocks_[(size_t)place.block].exit; }
		return section == place.section;
	});
}

} // namespace tmg
