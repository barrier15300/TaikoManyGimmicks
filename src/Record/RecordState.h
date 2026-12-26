#pragma once
#include "Platform.h"
#include "Record/Replay.h"

namespace tmg {

class GameConfig;

// 演奏データの記録と、録画 (書き出し) の予約 (GameContext が持つ)
//
// 演奏データ (Replay):
//   演奏画面は普通の演奏のたびに、叩いた打面と時刻・オート演奏の切り替え・マウスの位置・押したキーとマウスのボタンを記録し (譜面制作モードを除く)、曲が終わったら
//   結果と一緒に Replays/last.tmgreplay に保存する (最初から最後までオート演奏だったときは保存しない)。
//   /SaveReplay 名前 で、最後の演奏データに名前を付けて残せる。
// 録画 (RecordSession。演奏画面を 1 フレームずつ描いて ffmpeg で動画にする):
//   /Record         … 最後の演奏データを書き出す
//   /Record 名前    … 名前を付けて残した演奏データを書き出す (.tmgreplay のファイルをドロップしても同じ)
//   /Record auto    … 次の演奏を、オート演奏でその場で書き出す
//   /Record ignore  … 次の演奏を、何も叩かずにその場で書き出す (音符は叩かれずに流れていき、不可になる)
//   演奏データを書き出すときは、譜面を同じ乱数の種で読み直し、解析・判定に効く設定を演奏したときの値にして
//   (終わったら元に戻す)、記録した入力を同じ時刻に与える。判定・分岐・スコアが演奏どおりに再現される。
//   マウスの位置と、押しているキー・マウスのボタンも、その時刻のものにする (スキンの game.mouse_x・key_down など)。
class RecordState {
public:
	// ---- /Record auto・/Record ignore (次の演奏を、その場で書き出す予約) ----
	enum class Reservation {
		None,
		Auto,   // オート演奏で叩く
		Ignore, // 何も叩かない (音符は叩かれずに流れていき、不可になる)
	};
	void Reserve(Reservation reservation) { reservation_ = reservation; }
	Reservation TakeReservation() { return std::exchange(reservation_, Reservation::None); }

	// ---- 演奏データの記録 (演奏画面) ----
	// header: 譜面・設定などを入れた演奏データ (出来事と結果は空)。held: 始めるときに、もう押しているキー・マウスのボタン (時刻 0 に入れる)
	void BeginCapture(Replay header, const FrameInput::States& held) {
		capture_ = std::move(header);
		capture_.events.clear();
		capture_.mouse.clear();
		capture_.keys.clear();
		captureKeys_.reset();
		captureAuto_ = capture_.autoAtStart;
		autoTime_ = 0;
		capturing_ = true;
		CaptureKeys(0, held);
		resultNote.clear();
	}
	bool IsCapturing() const { return capturing_; }
	void CaptureHit(double time, DrumPad pad) {
		if (capturing_) { capture_.events.push_back(Replay::Event{ time, Replay::Event::Kind::Hit, pad }); }
	}
	// オート演奏の設定を毎ティック渡す (切り替わったら記録する)
	void CaptureAutoPlay(double time, bool autoPlay) {
		if (!capturing_) { return; }
		const double before = std::exchange(autoTime_, time);
		if (autoPlay == captureAuto_) { return; }
		captureAuto_ = autoPlay;
		// (切ったときは、前のティックの時刻: オートが叩いたのはそこまで。その後の音符は、書き出しでも叩かせない)
		capture_.events.push_back(autoPlay ? Replay::Event{ time, Replay::Event::Kind::AutoOn } : Replay::Event{ before, Replay::Event::Kind::AutoOff });
	}
	// マウスの位置を毎ティック渡す (前に記録した位置から動いていて、MouseInterval 秒以上たっていれば記録する。
	// 止まったときの位置は、間隔を過ぎた次のティックで記録される)
	void CaptureMouse(double time, int x, int y) {
		if (!capturing_) { return; }
		if (!capture_.mouse.empty()) {
			const Replay::MouseMove& last = capture_.mouse.back();
			if ((last.x == x && last.y == y) || time - last.time < MouseInterval) { return; }
		}
		capture_.mouse.push_back(Replay::MouseMove{ time, x, y });
	}
	// マウスの位置を記録する最短の間隔 (秒。動かし続けても 1 秒に 240 回まで。ファイルが大きくなりすぎないように)
	static inline constexpr double MouseInterval = 1.0 / 240;
	// 押しているキー・マウスのボタンを毎ティック渡す (前に渡したときと変わったものを記録する。一時停止の間に変わった分は、続けたときにまとめて)
	void CaptureKeys(double time, const FrameInput::States& held) {
		if (!capturing_ || held == captureKeys_) { return; }
		const FrameInput::States changed = held ^ captureKeys_;
		for (int i = 0; i < FrameInput::Count; ++i) {
			if (changed[(size_t)i]) { capture_.keys.push_back(Replay::KeyChange{ time, i, held[(size_t)i] }); }
		}
		captureKeys_ = held;
	}
	void CancelCapture() { capturing_ = false; }
	// 曲が終わった: 結果を付けて Replays/last.tmgreplay に保存する (オート演奏だけなら保存しない)
	void FinishCapture(const Replay::Result& result, const Localization& lang);

	// ---- 演奏データの書き出し ----
	// replay を書き出す準備をする: 設定を演奏したときの値にし (元の値は覚えておく)、譜面の読み直しを予約する。
	// この後、読み込み画面へ移ればよい
	void RequestExport(Replay replay, GameConfig& config);
	bool ExportPending() const { return exportReplay_.has_value(); }
	// 書き出しのために設定を演奏したときの値にしている間 (RequestExport から RestoreSettings まで) か。
	// この間は設定を変えたり config.json に保存したりしない (演奏データの値が残ってしまうため)
	bool OverridesSettings() const { return exportReplay_.has_value() || !savedSettings_.empty(); }
	// 読み直す譜面 (ChartLoader が使う)
	class Reload {
	public:
		std::string path;
		bool fromDrag = false;
		int course = 3;
		unsigned int seed = 0;
	};
	std::optional<Reload> TakeReload() { return std::exchange(reload_, std::nullopt); }
	// 書き出す演奏データを取り出す (演奏画面に入ったとき)。読み込んだ譜面が演奏データと違う (同じファイル・同じ乱数の種で
	// ない) なら取り消して nullopt
	std::optional<Replay> TakeExport(const std::string& chartPath, unsigned int seed);
	// 書き出しが終わった・やめた (演奏画面と読み込み画面以外へ移った): 設定を元に戻す。戻したら true
	bool RestoreSettings(GameConfig& config);

	// 直近の結果 (/ Record で表示する)
	std::string lastResult;
	// 結果画面に出す一言 (演奏データを保存した・書き出した結果)
	std::string resultNote;

private:
	Reservation reservation_ = Reservation::None;

	Replay capture_;
	bool capturing_ = false;
	bool captureAuto_ = false;
	double autoTime_ = 0; // CaptureAutoPlay に最後に渡した時刻
	FrameInput::States captureKeys_; // 記録した分までの、押しているもの

	std::optional<Replay> exportReplay_;
	std::optional<Reload> reload_;
	std::vector<std::pair<std::string, std::string>> savedSettings_; // 書き出しの間だけ変えた設定の元の値
};

} // namespace tmg
