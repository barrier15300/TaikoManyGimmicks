#include "Render/PlayField.h"
#include "Chart/ChartData.h"
#include "Chart/DaijiroEnvironment.h"
#include "Config/GameConfig.h"
#include "Skin/Skin.h"

namespace tmg {

void PlayField::Initialize(const Skin& skin, const GameConfig& config) {
	chartScale_ = skin.ChartScale();
	rangeL_ = (skin.ScreenX / 2.f) - config.DrawRangeWidth * chartScale_;
	rangeR_ = (skin.ScreenX / 2.f) + config.DrawRangeWidth * chartScale_;
	rangeU_ = (skin.ScreenY / 2.f) - config.DrawRangeHeight * chartScale_;
	rangeD_ = (skin.ScreenY / 2.f) + config.DrawRangeHeight * chartScale_;
	noteDrawRate_ = skin.Lane.width;
}

void PlayField::UpdateOrigin(const Skin& skin, const ChartData& chart) {
	const SkinLane& lane = skin.Lane;
	chartScale_ = skin.ChartScale();
	// (JPOSSCROLL の移動量は譜面の px)
	originX_ = lane.Left() + lane.judge + chart.Note_addx * chartScale_;
	originY_ = lane.y + chart.Note_addy * chartScale_;
	// 1 小節の長さ: スクロール枠の幅。太鼓さん大次郎の再現では、それに大次郎の側で掛かる倍速を掛ける (DaijiroEnvironment)
	noteDrawRate_ = chart.Daijiro() ? lane.width * DaijiroEnvironment::NoteDistribution : lane.width;
	daijiroVanishTravel_ = skin.ScreenX / noteDrawRate_;
}

double PlayField::NotePosition(const TJANoteData& data, const NoteMotion& motion, const ChartData& chart, double nowtime) {
	if (chart.ScrollType == SCROLLType::Normal) {
		return (data.AbsTime - nowtime) / (240 / data.BPM);
	}
	if ((chart.ScrollType == SCROLLType::BMScroll || chart.ScrollType == SCROLLType::HBScroll) && !data.JiroTimedPosition) {
		return motion.position;
	}
	return 0;
}

std::pair<double, double> PlayField::NoteOffsets(const TJANoteData& data, const NoteMotion& motion, const ChartData& chart, double nowtime) const {
	const double pos = NotePosition(data, motion, chart, nowtime);
	double posX = pos;
	double posY = pos;
	// 太鼓さん次郎の環境の、区間ごとの切り捨てによる位置のずれ (小節。スクロール込み。NoteTimeline::RebuildBmPositions)
	double jiroX = 0;
	double jiroY = 0;
	if (chart.ScrollType == SCROLLType::BMScroll || chart.ScrollType == SCROLLType::HBScroll) {
		jiroX = motion.jiroX;
		jiroY = motion.jiroY;
	}

	if (motion.Stopped()) {
		// SUDDEN で止まっている間は、動き出す位置に置く。
		// TJAPlayer3 では虚部の向きの移動は止まらない (実部の向きだけ止まる)
		const double stopped = data.SuddenMotionSec / (240 / data.BPM);
		posX = stopped;
		if (chart.Environment != GameEnvironment::TJAPlayer) { posY = stopped; }
		jiroX = 0;
		jiroY = 0;
	}

	const bool bmScroll = chart.ScrollType == SCROLLType::BMScroll;
	const auto [scrollX, scrollY] = chart.ScrollOf(data);
	const double x = posX * (noteDrawRate_ * (!bmScroll ? scrollX : 1)) + jiroX * noteDrawRate_;
	const double y = posY * (noteDrawRate_ * (!bmScroll ? scrollY : 0)) + jiroY * noteDrawRate_;
	return { x, y };
}

std::pair<double, double> PlayField::NoteOffsets(const TMGNoteData& data, const TMGNoteParams& params, const NoteMotion& motion, const ChartData& chart, double nowtime) const {
	double pos = 0;

	if (chart.ScrollType == SCROLLType::Normal) {
		pos = (((data.AbsTime + params.JudgeDelaySec) - nowtime) / (240 / data.BPM));
	}
	else if (chart.ScrollType == SCROLLType::BMScroll || chart.ScrollType == SCROLLType::HBScroll) {
		// 判定枠を過ぎたノーツ (NoteMotion::passed) は自分の速さ (BPM × HISPEED) で流れる。まだのノーツは、基準のノーツ (anchorTime) が今の速さで流れた先の、
		// 道のり (distance) のところ。JUDGEDELAY は自分の BPM の道のり。速さで割らないので、HISPEED が 0 (止まる) でもそのまま求まる。
		// #LAYERSTART で重ねたノーツは、過ぎた後も元の流れに合わせて流れる (その分も anchorTime・distance に入っている。NoteTimeline::RebuildTmgPositions)
		const bool passed = motion.passed && !data.Overlay();
		const double speed = passed ? data.BPM * data.HiSpeed : chart.NowBPM * chart.NowHiSpeed;
		pos = (((passed ? data.AbsTime : motion.anchorTime) - nowtime) * speed + (passed ? 0 : motion.distance) + params.JudgeDelaySec * data.BPM) / 240;
	}

	if (motion.Stopped()) {
		pos = (data.SuddenMotionSec / (240 / data.BPM));
	}

	const bool bmScroll = chart.ScrollType == SCROLLType::BMScroll;
	double x = 0;
	double y = 0;
	if (data.ScrollPolarFlag) {
		const std::complex<double> polar = MathEx::Polar(params.ScrollRadius, ((2 * std::numbers::pi) / params.ScrollDivValue) * params.ScrollTheta);
		x = pos * (noteDrawRate_ * (!bmScroll ? polar.real() : 1));
		y = pos * (noteDrawRate_ * (!bmScroll ? (polar.imag() * -1) : 0));
	}
	else {
		x = pos * (noteDrawRate_ * (!bmScroll ? params.Scroll : 1));
		y = pos * (noteDrawRate_ * (!bmScroll ? params.Scrolli : 0));
	}

	// (JUDGEDELAY の位置は譜面の px)
	x += params.JudgeDelayX * chartScale_;
	y += params.JudgeDelayY * chartScale_;
	return { x, y };
}

} // namespace tmg
