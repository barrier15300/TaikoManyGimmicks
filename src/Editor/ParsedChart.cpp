#include "Editor/ParsedChart.h"
#include "Chart/ChartLint.h"
#include "Util/Localization.h"
#include "Util/WorkerThread.h"

namespace tmg {

void ChartReadJob::Start(Request request, const Localization& lang) {
	Join();
	done_ = false;
	result_ = std::make_unique<ParsedChart>();
	result_->version = request.version;
	worker_ = WorkerThread::Start([this, &lang, request = std::move(request)]() mutable {
		ParsedChart& out = *result_;
		auto text = std::make_shared<ChartText>();
		text->source = ChartLines::Expand(request.path, request.text, request.texts);
		const ChartResult<void> read = ChartLint::ParseCourse(request.path, std::move(request.text), request.options, lang, request.course, out.chart, request.seed, &request.texts);
		if (read) {
			// (対応は、空白を合わせた後の時刻で作る)
			out.chart.ShiftTimes(request.blank - out.chart.BlankTime);
			text->map.Build(out.chart, text->source);
			out.text = std::move(text);
			out.ok = true;
		}
		else {
			const std::string reason = read.Error().Reason(lang);
			out.error = read.Error().line > 0 ? lang.Format("{0} 行目: {1}", read.Error().line, reason) : reason;
			out.chart = ChartData();
		}
		done_.store(true, std::memory_order_release);
	}, [this](const std::string& reason) { // (メモリが足りないときなど: 読めなかったことにする)
		result_->ok = false;
		result_->error = reason;
		done_.store(true, std::memory_order_release);
	});
}

std::unique_ptr<ParsedChart> ChartReadJob::Take() {
	if (!Running() || !done_.load(std::memory_order_acquire)) { return nullptr; }
	worker_.join();
	std::unique_ptr<ParsedChart> result = std::move(result_);
	return std::exchange(discard_, false) ? nullptr : std::move(result);
}

void ChartReadJob::Join() {
	if (worker_.joinable()) { worker_.join(); }
	discard_ = false;
	result_.reset();
}

} // namespace tmg
