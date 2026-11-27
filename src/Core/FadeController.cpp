#include "Core/FadeController.h"
#include "Core/Clock.h"

namespace tmg {

void FadeController::Start(Direction direction, double duration) {
	if (duration <= 0) { duration = 0.0001; }
	direction_ = direction;
	duration_ = duration;
	startNs_ = Clock::NowNs();
	active_ = true;
}

bool FadeController::IsActive() const {
	return active_ && Elapsed() < duration_;
}

double FadeController::Alpha() const {
	if (!active_) { return 0; }
	if (!IsActive()) { return direction_ == Direction::ToBlack ? 255 : 0; }
	const double rate = Elapsed() / duration_;
	return direction_ == Direction::ToBlack ? 255 * rate : 255 * (1 - rate);
}

double FadeController::Elapsed() const {
	return (Clock::NowNs() - startNs_) / 1e9;
}

} // namespace tmg
