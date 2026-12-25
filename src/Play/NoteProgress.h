#pragma once
#include "Platform.h"
#include "Play/NoteIndex.h"

namespace tmg {

class GameConfig;
class PlaySession;

// 時間経過によるノーツ状態の更新 (旧 ChartSubProc と PlayingProcess 内の BMSCROLL 処理)
//   - 判定幅を過ぎたノーツを「不可」にする
//   - 連打・風船の有効/終了を切り替え、有効数を数える
//   - (TJA の BMSCROLL/HBSCROLL) BPM 変化の見え方を切り替える
//
// 演奏中は全ノーツを毎ティック見るのをやめ、「このティックで状態が変わりうるノーツ」だけを処理する
// (NoteIndex の時刻順の一覧で、前のティックから今までに時刻を過ぎたもの・判定幅を過ぎたもの + 連打・風船すべて)。
// 集めたノーツは配列の順に並べ直してから、旧実装と同じ 1 ノーツ分の処理 (AdvanceNote) を行う。
// それ以外のノーツは旧実装でも何も変わらない (同じ処理を全ノーツに行った場合と結果が一致する)。
// 次のときは旧実装どおり全ノーツを処理し直す: 演奏を始めた最初のティック、分岐が決まった後、譜面制作モードから再生したとき。
class NoteProgress {
public:
	NoteProgress(PlaySession& session, const GameConfig& config) : session_(session), config_(config) {}

	// editMode: 譜面制作モードで停止中か
	//   停止中は判定 (見逃しの不可など) を行わず、ノーツの状態を毎回はじめから決め直す (カーソルを戻せば元に戻る):
	//     - 判定済みかどうか: カーソルの小節 (cursorTime) より前のノーツは判定済み、以降は未判定
	//     - BMSCROLL/HBSCROLL の見え方: 表示している時刻 (chart.NowTime) まで通過したものとして作り直す。
	//       表示時刻ちょうどのノーツも通過済みにする (小節の頭の BPM 変化が、その小節を表示した時点で効くように)
	// 演奏中は、同じ時刻でもう 1 度呼んでもよい (段が変わった後に、連打・風船の始まりを決め直す。PlayingScene::AdvanceStep)
	void Update(bool editMode, double cursorTime = 0);

	// 演奏中: これから進める分を、オートが叩くか (ゲーム処理ごとに、Update より先に呼ぶ)。
	// オートが叩く音符は見逃しにしない: 見逃しはオートより先に判定するので、ゲーム処理が不可の幅より長く止まると、オートが叩く前に不可になってしまう
	void SetAutoPlay(bool autoPlay);

	// 精度 (Rate / BranchRate) を再計算する (分岐を決める前に呼ぶ)
	void UpdateRates();

	// 次の演奏のティックで全ノーツを処理し直す (演奏画面に入ったとき・譜面制作モードから再生するとき。chart.NowTime から始まる)
	void Restart();

private:
	template<class Note> void UpdatePlay(std::vector<Note>& notes, int& activeRolls, int& activeBalloons);
	// 1 ノーツ分 (旧実装のループの中身)
	template<class Note> void AdvanceNote(Note& note, int& activeRolls, int& activeBalloons);
	// 始まりを過ぎた連打・風船が、もう終わったか
	template<class Note> bool RollEnded(const Note& roll) const;
	// この時刻より前の、まだ叩いていない音符を見逃しにする: 今の時刻 - 不可の幅。
	// オートの間は、オートを始めた時刻 - 不可の幅 のまま (その後の音符は、どれだけ遅れてもオートが叩く)。太鼓さん大次郎の再現では、オートも遅れた音符は
	// 叩かない (AutoPlayer::TooLate) ので、いつも今の時刻で決める
	double MissLine() const;
	template<class Note> void ApplyEditBoundary(std::vector<Note>& notes, double cursorTime, double displayTime);

	// TJA の BMSCROLL/HBSCROLL: 通過した BPMCHANGE が負 BPM (逆走) へ切り替わる区間かを判定し BpmSpawnFlag を付ける
	// (演奏中は NoteTimeline::UpdateBpmSpawn が描画の時刻で行う。ここは譜面制作モードで停止中のときだけ)
	// 譜面制作モード: BpmchangeFlag は下ろさず、displayTime までに通過した BPMCHANGE をはじめから処理し直す
	void RebuildBpmSpawnForEdit(double displayTime);
	void RebuildLaneBpmSpawn(const NoteIndex::FlowLane& lane, double displayTime);

	PlaySession& session_;
	const GameConfig& config_;

	// ---- 演奏中の差分処理 ----
	bool needFullPass_ = true;
	int indexRevision_ = -1;      // NoteIndex を作り直したら全ノーツを処理し直す
	size_t passCursor_ = 0;       // 時刻順で「時刻 < 現在時刻」を処理し終えた数
	size_t missCursor_ = 0;       // 時刻順で「時刻 < MissLine()」を処理し終えた数
	double lastMissLine_ = -DBL_MAX; // 前のティックの MissLine()
	std::optional<double> autoSince_; // オートを始めた時刻 (演奏の始まりからなら、その時刻。手で叩いている間は無い)
	double missFloor_ = -DBL_MAX;    // この時刻より前のノーツは見逃しにしない (太鼓さん大次郎で、分岐が決まった後の見直し)
	double now_ = 0;                 // このティックの現在時刻
	double lastNow_ = 0;             // 前のティックの現在時刻 (最初のティックでは、始めた時刻。太鼓さん大次郎の連打・風船)
	std::vector<int> events_;     // このティックに処理するノーツ (使い回す)

	// RebuildBpmSpawnForEdit の作業用 (毎ティック使うので、確保した領域を使い回す)
	struct SpawnRewrite {
		int from = 0;         // この変化点 (j) から後ろを書き換える
		bool reverse = false; // j が逆走 (BPM * 拍子 < 0) か
	};
	std::vector<int> bpmChanges_;
	std::vector<SpawnRewrite> spawnRewrites_;
};

} // namespace tmg
