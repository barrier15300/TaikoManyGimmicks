#include "Editor/LineDiff.h"

namespace tmg {

namespace {

constexpr size_t kLookAhead = 400; // 違うところの後で、また同じになるところを探す行の数

} // namespace

std::vector<LineDiff::Row> LineDiff::Make(const std::vector<std::string>& before, const std::vector<std::string>& after, int context) {
	// 違う行の並びと、その間の同じ行の並びを順に見る。同じ行は、違う行の前後 context 行だけを残す
	std::vector<Row> rows;
	auto same = [&](size_t a, size_t b) { return a < before.size() && b < after.size() && before[a] == after[b]; };
	size_t i = 0, j = 0;
	const auto keep = (size_t)(std::max)(context, 0);
	while (i < before.size() || j < after.size()) {
		// 同じ行の並び
		size_t run = 0;
		while (same(i + run, j + run)) { ++run; }
		const bool last = i + run >= before.size() && j + run >= after.size();
		const size_t head = rows.empty() ? 0 : (std::min)(keep, run); // (前の違う行の後ろに残す分)
		const size_t tail = last ? 0 : (std::min)(keep, run - head);  // (次の違う行の前に残す分)
		for (size_t k = 0; k < head; ++k) { rows.push_back({ Kind::Same, (int)(i + k), (int)(j + k), before[i + k] }); }
		if (head + tail < run && !rows.empty() && !last) { rows.push_back({ Kind::Gap, -1, -1, {} }); }
		for (size_t k = run - tail; k < run; ++k) { rows.push_back({ Kind::Same, (int)(i + k), (int)(j + k), before[i + k] }); }
		i += run;
		j += run;
		if (last) { break; }
		// 違う行: 一番近い、また同じになるところまで (2 行続けて同じところ。文の終わりは 1 行でよい)
		size_t removed = before.size() - i, added = after.size() - j;
		bool found = false;
		for (size_t total = 1; total <= kLookAhead && !found; ++total) {
			for (size_t r = 0; r <= total; ++r) {
				const size_t a = i + r, b = j + (total - r);
				if (!same(a, b)) { continue; }
				const bool end = a + 1 >= before.size() || b + 1 >= after.size();
				if (!end && !same(a + 1, b + 1)) { continue; }
				removed = r;
				added = total - r;
				found = true;
				break;
			}
		}
		for (size_t k = 0; k < removed; ++k) { rows.push_back({ Kind::Removed, (int)(i + k), -1, before[i + k] }); }
		for (size_t k = 0; k < added; ++k) { rows.push_back({ Kind::Added, -1, (int)(j + k), after[j + k] }); }
		i += removed;
		j += added;
	}
	return rows;
}

} // namespace tmg
