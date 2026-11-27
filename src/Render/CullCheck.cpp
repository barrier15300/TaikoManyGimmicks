#include "Render/CullCheck.h"
#include "Util/NumberParse.h"

namespace tmg {

void CullCheck::Reset(int chartRevision) {
	revision_ = chartRevision;
	frames_ = 0;
	misses_ = 0;
	visibleMisses_ = 0;
	missFrames_ = 0;
	lastFrameMisses_ = 0;
	lastMiss_ = -1;
	logged_ = 0;
	pending_.clear();
	FixedText<128> header;
	header.Format("==== chart revision %d ====\n", chartRevision);
	pending_ += header.c_str();
}

bool CullCheck::Visible(const NoteSprite& sprite, double ox, double oy, double w, double h) const {
	std::array<NoteRenderer::Quad, 4> quads;
	const int count = renderer_.Footprint(sprite, ox, oy, quads);
	for (int i = 0; i < count; ++i) {
		if (Overlaps(quads[i], w, h)) { return true; }
	}
	return false;
}

// 凸四角形 quad が画面 [0, w] × [0, h] と重なるか (分離軸定理: 画面の 2 軸と四角形の 4 辺の法線で調べる)
bool CullCheck::Overlaps(const NoteRenderer::Quad& quad, double w, double h) {
	for (const auto& p : quad) {
		if (!std::isfinite(p.real()) || !std::isfinite(p.imag())) { return false; } // 位置が有限でなければ描かれない
	}
	const std::array<std::complex<double>, 4> screen = { { { 0, 0 }, { w, 0 }, { w, h }, { 0, h } } };
	auto separated = [&](std::complex<double> axis) {
		auto dot = [&](std::complex<double> p) { return p.real() * axis.real() + p.imag() * axis.imag(); };
		double qLo = dot(quad[0]), qHi = qLo;
		double sLo = dot(screen[0]), sHi = sLo;
		for (int i = 1; i < 4; ++i) {
			qLo = (std::min)(qLo, dot(quad[i])); qHi = (std::max)(qHi, dot(quad[i]));
			sLo = (std::min)(sLo, dot(screen[i])); sHi = (std::max)(sHi, dot(screen[i]));
		}
		return qHi < sLo || sHi < qLo;
	};
	if (separated({ 1, 0 }) || separated({ 0, 1 })) { return false; }
	for (int i = 0; i < 4; ++i) {
		const std::complex<double> edge = quad[(i + 1) % 4] - quad[i];
		if (edge == std::complex<double>(0, 0)) { continue; }
		if (separated({ -edge.imag(), edge.real() })) { return false; }
	}
	return true;
}

void CullCheck::WriteMiss(double nowTime, int note, const Planned& planned, bool visible, const char* description) {
	FixedText<768> line;
	line.Format("[frame %lld t=%s] note #%d type=%c barline=%d pos=(%s, %s) visible=%d screenCulled=%d | %s\n",
		frames_, NumberParse::ToFixed(nowTime, 3).c_str(), note, planned.sprite.type, planned.sprite.barline ? 1 : 0,
		NumberParse::ToFixed(planned.x, 2).c_str(), NumberParse::ToFixed(planned.y, 2).c_str(),
		visible ? 1 : 0, planned.screenCulled ? 1 : 0, description);
	pending_ += line.c_str();
	++logged_;
	if (logged_ == kMaxLogLines) { pending_ += "(これ以降の漏れはログに書かない)\n"; }
}

// どこまで確かめたか (漏れが無くても書く)
void CullCheck::WriteProgress(double nowTime) {
	FixedText<256> line;
	line.Format("[frame %lld t=%s] checked: miss %lld (visible %lld) in %lld frames\n", frames_, NumberParse::ToFixed(nowTime, 3).c_str(), misses_, visibleMisses_, missFrames_);
	pending_ += line.c_str();
}

void CullCheck::Flush() {
	if (pending_.empty()) { return; }
	std::ofstream ofs(LogPath, std::ios::out | std::ios::app | std::ios::binary);
	ofs << pending_;
	pending_.clear();
}

} // namespace tmg
