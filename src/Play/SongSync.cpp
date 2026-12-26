#include "Play/SongSync.h"
#include "Chart/ChartData.h"

namespace tmg {

bool SongSync::Playable(const ChartData& chart) {
	return chart.Song.sound.IsValid() && chart.Song.frequency > 0 && chart.Song.sound.TotalSamples() > 0;
}

void SongSync::PlayFrom(ChartData& chart, double elapsed) {
	const Sound& song = chart.Song.sound;
	const double frequency = chart.Song.frequency; // 再生速度を掛ける前の周波数
	const double target = elapsed * frequency;
	const long long total = song.TotalSamples();
	song.Stop(); // 鳴っていると再生位置を変えられないので、止めてから動かす
	started_ = true;
	if (!(target < (double)total)) { // 時計の位置に曲が無い (終わった後)
		ended_ = true;
		return;
	}
	song.SetPositionSample((long long)(std::max)(target, 0.0));
	song.PlayBackAt(chart.NowClock.RealTimeOf((std::max)(chart.NowTime, chart.BlankTime)));
	if (!song.IsPlaying()) { failed_ = true; } // 鳴らせなかった (音声の出力が無いなど)。譜面の時刻で終わる
	sinceCheck_.Start();
	settling_ = true;
}

double SongSync::SongLength(const ChartData& chart) {
	return (double)chart.Song.sound.TotalSamples() / chart.Song.frequency;
}

void SongSync::Update(ChartData& chart, double playSpeed, double threshold) {
	if (playSpeed > 0) { playSpeed_ = playSpeed; }
	if (ended_ || failed_ || !Playable(chart)) { return; }
	const Sound& song = chart.Song.sound;
	const int frequency = chart.Song.frequency;
	const double elapsed = chart.NowTime - chart.BlankTime; // 曲の頭からの譜面上の時刻

	// 鳴らし始め: 曲の頭の少し前になったら、曲の頭の時刻に鳴るように。過ぎていれば、どれだけ遅れていても時計の位置から
	if (!started_) {
		if (!(elapsed > -kAhead * playSpeed_)) { return; } // まだ曲の頭より前 (NaN もここ)
		startDelay_ = (std::max)(elapsed, 0.0);
		PlayFrom(chart, elapsed);
		return;
	}

	if (!song.IsPlaying()) {
		// 止まった: 時計が曲の終わりの近くなら、終わりまで鳴った。まだ途中なら (音声の出力が途切れたなど)、時計の位置から鳴らし直す
		// (曲が時計より進んでいると、時計が曲の終わりに着く前に鳴り終わるので、kEndTolerance だけ手前から「終わり」とみなす)
		if (elapsed >= SongLength(chart) - kEndTolerance * playSpeed_) { ended_ = true; }
		else { PlayFrom(chart, elapsed); }
		return;
	}
	if (playSpeed <= 0) { return; }
	if (!sinceCheck_.IsRunning()) { sinceCheck_.Start(); }
	if (sinceCheck_.Elapsed() < (settling_ ? kSettle : kCheckInterval)) { return; }
	sinceCheck_.Start();
	settling_ = false;

	const long long position = song.PositionSample();
	if (position < 0) { return; }
	const double songTime = chart.BlankTime + position / (double)frequency;
	drift_ = (chart.NowTime - songTime) / playSpeed;
	measured_ = true;
	if (threshold <= 0 || !(std::abs(drift_) > threshold)) {
		suspected_ = false;
		return;
	}
	// 音の装置が一瞬遅れただけのことがあるので、続けて 2 回ずれていたら合わせる
	if (!std::exchange(suspected_, true)) { return; }
	suspected_ = false;

	// 時計の位置へ曲を動かす
	lastCorrection_ = drift_;
	++corrections_;
	if (!(elapsed > 0)) {
		// 時計の位置が曲の頭より前 (演奏中は時計が戻らないので、普通は起きない): 止めて、曲の頭が近づいたら鳴らし直す
		song.Stop();
		started_ = false;
		return;
	}
	PlayFrom(chart, elapsed); // (曲の終わりを過ぎていれば止めたまま。演奏が終わる)
}

bool SongSync::Finished(const ChartData& chart, double silentEndTime) const {
	if (!Playable(chart)) { return chart.NowTime >= silentEndTime; } // 曲を鳴らせない: 譜面の時刻で終わる
	if (failed_) { return chart.NowTime >= silentEndTime; }        // 鳴らせなかった: 譜面の時刻で終わる
	if (!started_) { return false; }
	if (ended_) { return true; } // 曲の終わりまで鳴った (Update が止まったのを見つけた)
	// 鳴っていることになっているのに、時計が曲の終わりを大きく過ぎた (音声の出力が無いなど)
	return chart.NowTime >= chart.BlankTime + SongLength(chart) + kEndMargin * playSpeed_;
}

} // namespace tmg
