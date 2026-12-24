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
	const bool daijiro = chart.Environment == GameEnvironment::Taikodaijiro && chart.TJAChartFlag;
	noteDrawRate_ = daijiro ? lane.width * DaijiroEnvironment::NoteDistribution : lane.width;
	daijiroVanishTravel_ = skin.ScreenX / noteDrawRate_;
}

double PlayField::NotePosition(const TJANoteData& data, const ChartData& chart, double nowtime, double nowbpm) {
	if (chart.ScrollType == SCROLLType::Normal) {
		return (data.AbsTime - nowtime) / (240 / data.BPM);
	}
	if ((chart.ScrollType == SCROLLType::BMScroll || chart.ScrollType == SCROLLType::HBScroll) && !data.JiroTimedPosition) {
		// 判定枠を過ぎたノーツ (BMFlag) は自分の BPM で流れる。
		// TJAPlayer3 では過ぎた後も今の BPM で流れる (BMTime は NoteTimeline::RebuildBmTime が今の BPM でつなぐ)
		const bool passed = data.BMFlag && chart.Environment != GameEnvironment::TJAPlayer;
		const bool ownBpm = passed || data.BpmSpawnFlag;
		const double bpm = ownBpm ? data.BPM : nowbpm;
		return ((ownBpm ? data.AbsTime : data.BMTime) - nowtime) / (240 / bpm);
	}
	return 0;
}

std::pair<double, double> PlayField::NoteOffsets(const TJANoteData& data, const ChartData& chart, double nowtime, double nowbpm) const {
	const double pos = NotePosition(data, chart, nowtime, nowbpm);
	double posX = pos;
	double posY = pos;
	// 太鼓さん次郎の環境の、区間ごとの切り捨てによる位置のずれ (小節。スクロール込み。NoteTimeline::RebuildBmTime)
	double jiroX = 0;
	double jiroY = 0;
	if (chart.ScrollType == SCROLLType::BMScroll || chart.ScrollType == SCROLLType::HBScroll) {
		jiroX = data.JiroOffsetX;
		jiroY = data.JiroOffsetY;
	}

	if (data.SuddenFlag == 1) {
		// SUDDEN で止まっている間は、動き出す位置に置く。
		// TJAPlayer3 では虚部の向きの移動は止まらない (実部の向きだけ止まる)
		const double stopped = data.SuddenMotionSec / (240 / data.BPM);
		posX = stopped;
		if (chart.Environment != GameEnvironment::TJAPlayer) { posY = stopped; }
		jiroX = 0;
		jiroY = 0;
	}

	const bool bmScroll = chart.ScrollType == SCROLLType::BMScroll;
	const double x = posX * (noteDrawRate_ * (!bmScroll ? data.Scroll : 1)) + jiroX * noteDrawRate_;
	const double y = posY * (noteDrawRate_ * (!bmScroll ? data.Scrolli : 0)) + jiroY * noteDrawRate_;
	return { x, y };
}

double PlayField::NoteTravel(const TJANoteData& data, const ChartData& chart, double nowtime, double nowbpm) {
	const double pos = NotePosition(data, chart, nowtime, nowbpm);
	const double speed = chart.ScrollType == SCROLLType::BMScroll ? 1 : std::hypot(data.Scroll, data.Scrolli);
	return pos * speed;
}

std::pair<double, double> PlayField::NoteOffsets(const TMGNoteData& data, const ChartData& chart, double nowtime, double nowbpm, double nowhispeed) const {
	double pos = 0;

	if (chart.ScrollType == SCROLLType::Normal) {
		pos = (((data.AbsTime + data.JudgeDelaySec) - nowtime) / (240 / data.BPM));
	}
	else if (chart.ScrollType == SCROLLType::BMScroll || chart.ScrollType == SCROLLType::HBScroll) {
		// 判定枠を過ぎたノーツ (BMFlag) は自分の速さ (BPM × HISPEED) で流れる。まだのノーツは、基準のノーツ (BMTime) が今の速さで流れた先の、
		// 道のり (BMDistance) のところ。JUDGEDELAY は自分の BPM の道のり。速さで割らないので、HISPEED が 0 (止まる) でもそのまま求まる。
		// #LAYERSTART で重ねたノーツは、過ぎた後も元の流れに合わせて流れる (その分も BMTime・BMDistance に入っている。PlayingRenderer::PlanTmgNotes)
		const bool passed = data.BMFlag && !data.Overlay();
		const double speed = passed ? data.BPM * data.HiSpeed : nowbpm * nowhispeed;
		pos = (((passed ? data.AbsTime : data.BMTime) - nowtime) * speed + (passed ? 0 : data.BMDistance) + data.JudgeDelaySec * data.BPM) / 240;
	}

	if (data.SuddenFlag == 1) {
		pos = (data.SuddenMotionSec / (240 / data.BPM));
	}

	const bool bmScroll = chart.ScrollType == SCROLLType::BMScroll;
	double x = 0;
	double y = 0;
	if (data.ScrollPolarFlag) {
		const std::complex<double> polar = MathEx::Polar(data.ScrollRadius, ((2 * std::numbers::pi) / data.ScrollDivValue) * data.ScrollTheta);
		x = pos * (noteDrawRate_ * (!bmScroll ? polar.real() : 1));
		y = pos * (noteDrawRate_ * (!bmScroll ? (polar.imag() * -1) : 0));
	}
	else {
		x = pos * (noteDrawRate_ * (!bmScroll ? data.Scroll : 1));
		y = pos * (noteDrawRate_ * (!bmScroll ? data.Scrolli : 0));
	}

	// (JUDGEDELAY の位置は譜面の px)
	x += data.JudgeDelayX * chartScale_;
	y += data.JudgeDelayY * chartScale_;
	return { x, y };
}

} // namespace tmg
