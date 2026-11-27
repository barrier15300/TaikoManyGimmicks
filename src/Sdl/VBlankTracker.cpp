// 画面の垂直同期 (VSync) の時刻を、別のスレッドで待って測る (Windows。FastInput の描く時刻を画面の更新に合わせるため。sys::LastVBlank)
//
// DWM の合成の時刻 (DwmGetCompositionTimingInfo) は、ほかの画面 (仮想ディスプレイなど) があると、その分も混ざった合成の間隔になり、
// このウィンドウの画面の更新と合わないことがある (120Hz の画面と 60Hz の仮想ディスプレイのある環境で、約 181Hz と出た)。
// そこで、ウィンドウのある画面の VSync を D3DKMTWaitForVerticalBlankEvent で待ち (Chromium の VSync の取り方と同じ)、
// 待ち終えた時刻から周期と位相を求める:
//   - 同じ VSync で 2 回起きることがある (0〜0.25ms 後にもう 1 回): 前に受けてから 1ms (と周期の 4 割) たたないものは捨てる
//   - スレッドが起きるのが遅れることがある (数 ms): 直近の合図に番号を付けて、時刻 = 位相 + 番号 × 周期 を最小二乗で当て、
//     外れたものを除いて当て直す。合図の間隔の中央値と合わない・外れが多いときは使わない
//   - 周期は、当てはめた直線の位置を測り始めの位置と比べ、間の VSync の数で割ったもの (長い間の平均) にする
//     (直近 4 秒の当てはめの周期は ±0.1μs ほど揺れる。FrameCountTimer は 1/120 秒との差 (0.25μs ほど) の向きを使うので、それより細かく要る。
//     10 秒で数 ns。画面の周期が変わった (当てはめの周期と 0.1% 以上違う) ら、そこから測り直す)
#include "Sdl/Internal.h"
#include "Sdl/System.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <deque>
#include <mutex>
#include <thread>
#include <vector>

namespace tmg::sdl {

#ifdef _WIN32
namespace {

// (d3dkmthk.h の同じ名前の構造体。gdi32.dll の関数を GetProcAddress で使う)
struct D3dkmtOpenAdapterFromHdc {
	HDC hDc = nullptr;
	UINT hAdapter = 0;
	LUID adapterLuid{};
	UINT vidPnSourceId = 0;
};
struct D3dkmtWaitForVerticalBlankEvent {
	UINT hAdapter = 0;
	UINT hDevice = 0;
	UINT vidPnSourceId = 0;
};
struct D3dkmtCloseAdapter {
	UINT hAdapter = 0;
};
using OpenAdapterFromHdcFn = LONG(APIENTRY*)(D3dkmtOpenAdapterFromHdc*);
using WaitForVerticalBlankEventFn = LONG(APIENTRY*)(const D3dkmtWaitForVerticalBlankEvent*);
using CloseAdapterFn = LONG(APIENTRY*)(const D3dkmtCloseAdapter*);

constexpr size_t kKeep = 480;                    // 当てはめに使う直近の VSync の数 (120Hz で 4 秒)
constexpr int kFitEvery = 30;                    // 何回の VSync ごとに当てはめ直すか
constexpr size_t kMinEvents = 60;                // 当てはめに要る数
constexpr std::int64_t kDuplicateNs = 1'000'000; // これより短い間隔の合図は、同じ VSync でもう 1 回起きたもの
constexpr double kInlierNs = 500'000;            // 当てはめた直線からこれより離れた合図は、起きるのが遅れたものとして除く
constexpr std::int64_t kStaleNs = 1'000'000'000; // 当てはめてからこれより時間がたったら使わない (VSync が来ていない)
constexpr double kMinLongFrames = 240;            // 長い間の平均の周期を使うのに要る VSync の数 (それまでは直近の当てはめの周期)

// 測った結果 (スレッドが書き、メインスレッドが読む)
struct Shared {
	std::mutex mutex;
	bool valid = false;
	std::int64_t vblankNs = 0;  // 当てはめた直線の上の、直近の VSync の時刻 (NowNs の時計)
	std::int64_t periodNs = 0;
	std::int64_t fittedAtNs = 0;
	std::atomic<bool> stop = false;
	std::atomic<std::int64_t> lastEventNs = 0; // 最後に VSync を受けた時刻 (終わるときに、待ちから戻るかの目安)
};

struct TrackerState {
	std::shared_ptr<Shared> shared;
	std::thread thread;
	bool started = false;
};

TrackerState& Tracker() {
	static TrackerState state;
	return state;
}

// times (古い順) に、時刻 = 位相 + 番号 × 周期 を当てる。使えれば true
bool Fit(const std::deque<std::int64_t>& times, std::int64_t& vblankNs, std::int64_t& periodNs) {
	if (times.size() < kMinEvents) { return false; }
	// 周期の見当: 間隔の中央値 (起きるのが遅れた合図の前後の間隔は、長いものと短いものが対になるので、中央値は動かない)
	std::vector<std::int64_t> gaps;
	gaps.reserve(times.size());
	for (size_t i = 1; i < times.size(); ++i) { gaps.push_back(times[i] - times[i - 1]); }
	std::nth_element(gaps.begin(), gaps.begin() + gaps.size() / 2, gaps.end());
	const double guess = (double)gaps[gaps.size() / 2];
	if (guess <= 0) { return false; }
	const std::int64_t last = times.back();
	double period = guess, offset = 0;
	size_t used = 0;
	double spread = 0;
	for (int pass = 0; pass < 3; ++pass) {
		// 番号は直近の合図を 0 として、今の直線で一番近いもの。最初は周期の 1/4、後は kInlierNs より離れたものを除く
		const double limit = pass == 0 ? period / 4 : kInlierNs;
		double sn = 0, st = 0, snn = 0, snt = 0;
		used = 0;
		for (const std::int64_t time : times) {
			const double t = (double)(time - last);
			const double n = std::round((t - offset) / period);
			if (std::abs(t - offset - n * period) > limit) { continue; }
			sn += n; st += t; snn += n * n; snt += n * t;
			++used;
		}
		if (used < kMinEvents / 2) { return false; }
		const double denominator = used * snn - sn * sn;
		if (denominator <= 0) { return false; }
		period = (used * snt - sn * st) / denominator;
		offset = (st - period * sn) / used;
		if (!(period > guess * 0.98 && period < guess * 1.02)) { return false; }
	}
	// 外れが多い・残りのばらつきが大きいなら使わない
	double sum2 = 0;
	for (const std::int64_t time : times) {
		const double t = (double)(time - last);
		const double r = t - offset - std::round((t - offset) / period) * period;
		if (std::abs(r) <= kInlierNs) { sum2 += r * r; }
	}
	spread = std::sqrt(sum2 / (double)used);
	if (used * 2 < times.size() || spread > kInlierNs / 2) { return false; }
	vblankNs = last + (std::int64_t)std::llround(offset);
	periodNs = (std::int64_t)std::llround(period);
	return periodNs > 0;
}

void Run(std::shared_ptr<Shared> shared, HWND window) {
	SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_HIGHEST); // (起きるのが遅れにくいように)
	const HMODULE gdi = GetModuleHandleW(L"gdi32.dll");
	if (gdi == nullptr) { return; }
	const auto openAdapter = reinterpret_cast<OpenAdapterFromHdcFn>(GetProcAddress(gdi, "D3DKMTOpenAdapterFromHdc"));
	const auto waitVBlank = reinterpret_cast<WaitForVerticalBlankEventFn>(GetProcAddress(gdi, "D3DKMTWaitForVerticalBlankEvent"));
	const auto closeAdapter = reinterpret_cast<CloseAdapterFn>(GetProcAddress(gdi, "D3DKMTCloseAdapter"));
	if (openAdapter == nullptr || waitVBlank == nullptr || closeAdapter == nullptr) { return; }

	HMONITOR monitor = nullptr;
	D3dkmtWaitForVerticalBlankEvent wait{};
	bool open = false;
	std::deque<std::int64_t> times;
	int sinceFit = 0;
	std::int64_t knownPeriod = 0; // 最後に当てはめた周期 (同じ VSync でもう 1 回起きたものを見分ける)
	std::int64_t baseVBlank = 0;  // 長い間の平均の周期を測り始めた VSync の時刻 (0 なら、まだ)
	double longPeriod = 0;        // 長い間の平均の周期 (ns)
	auto invalidate = [&] {
		std::lock_guard lock(shared->mutex);
		shared->valid = false;
	};
	auto close = [&] {
		if (open) {
			const D3dkmtCloseAdapter request{ wait.hAdapter };
			closeAdapter(&request);
		}
		open = false;
		times.clear();
		knownPeriod = 0;
		baseVBlank = 0;
		invalidate();
	};
	while (!shared->stop.load()) {
		// ウィンドウのある画面のアダプターを開く (画面を移ったら開き直す。確かめるのは当てはめるときと、開けていないとき)
		if (!open || sinceFit == 0) {
			const HMONITOR current = MonitorFromWindow(window, MONITOR_DEFAULTTONEAREST);
			if (current != monitor || !open) {
				close();
				monitor = current;
				MONITORINFOEXW info{};
				info.cbSize = sizeof(info);
				if (current != nullptr && GetMonitorInfoW(current, &info)) {
					if (HDC dc = CreateDCW(info.szDevice, info.szDevice, nullptr, nullptr)) {
						D3dkmtOpenAdapterFromHdc request{};
						request.hDc = dc;
						if (openAdapter(&request) == 0) {
							wait.hAdapter = request.hAdapter;
							wait.hDevice = 0;
							wait.vidPnSourceId = request.vidPnSourceId;
							open = true;
						}
						DeleteDC(dc);
					}
				}
				if (!open) {
					Sleep(200);
					continue;
				}
			}
		}
		if (waitVBlank(&wait) != 0) {
			// (画面が切れた・リモートデスクトップなど) 少し待って開き直す
			close();
			monitor = nullptr;
			Sleep(200);
			continue;
		}
		const std::int64_t now = sys::NowNs();
		shared->lastEventNs.store(now);
		if (!times.empty() && now - times.back() < (std::max)(kDuplicateNs, knownPeriod * 4 / 10)) { continue; }
		times.push_back(now);
		if (times.size() > kKeep) { times.pop_front(); }
		if (++sinceFit < kFitEvery) { continue; }
		sinceFit = 0;
		std::int64_t vblankNs = 0, periodNs = 0;
		const bool ok = Fit(times, vblankNs, periodNs);
		std::int64_t publishedPeriod = periodNs;
		if (ok) {
			knownPeriod = periodNs;
			if (baseVBlank == 0 || std::abs((double)periodNs - longPeriod) > longPeriod / 1000) {
				baseVBlank = vblankNs;
				longPeriod = (double)periodNs;
			}
			else {
				const double frames = std::round((double)(vblankNs - baseVBlank) / longPeriod);
				if (frames >= kMinLongFrames) {
					longPeriod = (double)(vblankNs - baseVBlank) / frames;
					publishedPeriod = (std::int64_t)std::llround(longPeriod);
				}
			}
		}
		std::lock_guard lock(shared->mutex);
		shared->valid = ok;
		if (ok) {
			shared->vblankNs = vblankNs;
			shared->periodNs = publishedPeriod;
			shared->fittedAtNs = now;
		}
	}
	close();
}

} // namespace

bool TrackedVBlank(void* nativeWindow, std::int64_t& vblankNs, std::int64_t& periodNs) {
	TrackerState& tracker = Tracker();
	if (!tracker.started) {
		if (nativeWindow == nullptr) { return false; }
		tracker.started = true;
		tracker.shared = std::make_shared<Shared>();
		tracker.thread = std::thread(Run, tracker.shared, (HWND)nativeWindow);
	}
	Shared& shared = *tracker.shared;
	std::lock_guard lock(shared.mutex);
	if (!shared.valid || sys::NowNs() - shared.fittedAtNs > kStaleNs) { return false; }
	vblankNs = shared.vblankNs;
	periodNs = shared.periodNs;
	return true;
}

void VBlankTrackerShutdown() {
	TrackerState& tracker = Tracker();
	if (!tracker.started) { return; }
	tracker.shared->stop.store(true);
	// VSync が来ていれば、次の VSync で待ちから戻るので終わるのを待つ。来ていない (画面が消えているなど) なら、待ちから戻らないことがあるので待たない
	// (スレッドは測った結果を shared_ptr で持っているので、ここで放しても困らない)
	const bool arriving = sys::NowNs() - tracker.shared->lastEventNs.load() < 100'000'000;
	if (arriving) { tracker.thread.join(); }
	else { tracker.thread.detach(); }
	tracker.started = false;
	tracker.shared.reset();
}

#else

bool TrackedVBlank(void*, std::int64_t&, std::int64_t&) { return false; }
void VBlankTrackerShutdown() {}

#endif

} // namespace tmg::sdl
