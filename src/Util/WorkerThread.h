#pragma once
#include "PlatformBase.h"
#include <exception>
#include <string>
#include <thread>
#include <utility>

namespace tmg {

// 裏のスレッドの始め方。例外 (メモリが足りないときなど) がスレッドの外へ出るとゲームごと落ちるので、中で受けて、理由を failed に渡す
class WorkerThread {
public:
	WorkerThread() = delete;
	// body: スレッドでする処理。failed: 例外で終わったときに、同じスレッドで呼ぶ (理由の文を受け取る。ここから例外を出さないこと)
	template<class Body, class Failed>
	static std::thread Start(Body body, Failed failed) {
		return std::thread([body = std::move(body), failed = std::move(failed)]() mutable {
			try { body(); }
			catch (const std::exception& error) { failed(std::string(error.what())); }
		});
	}
};

} // namespace tmg
