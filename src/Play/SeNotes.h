#pragma once
#include "Platform.h"

namespace tmg {

class ChartData;

// 音符の名前 (レーンの下に出す「ドン」「ド」「コ」「カッ」…。スキンの要素が notes() の 5 つ目の値で読む)
//
// 番号はスキンの画像 (senote.png) のコマの順。
// 面・縁は、同じ分岐の並びの前後の間隔 (16 分音符を 1 とする拍。手前の音符の BPM で測る) で決める
// (TJAPlayer3・OpenTaiko の tSenotes_Core_V2 の動きにそろえ、連打の前と、16 分より細かい「ドコドン」を足した):
//   - 後ろが 8 分音符まで詰まっていれば短く「ド」「カ」、まとまりの最後は「ドン」「カッ」
//     (詰まった続きの後ろが空く・8 分空けて 16 分が来る・後ろが大音符か連打・BPM 120 未満の 8 分音符なら最後とみなす)
//   - 「コ」は前後が空いた形だけ: 16 分音符以内の 3 連「ドコドン」・5 連「ドコドコドン」、8 分音符の 3 連「ドコドン」(BPM 120 以上)。
//     ほかの続きは「ドドドドン」
//   - 同じ時刻に重ねた音符 (#LAYERSTART・#DELAY) は、まとめて 1 つに数える (間隔 0 の続きとは読まない)
// ダミーの音符・連打の終わりには名前を付けない (-1)。
class SeNotes {
public:
	SeNotes() = delete;

	enum Name : std::int8_t {
		None = -1,
		Don = 0, Do = 1, Ko = 2, Katsu = 3, Ka = 4, BigDon = 5, BigKatsu = 6,
		Roll = 7, BigRoll = 8, RollLine = 9, Balloon = 10, Kusudama = 11,
	};

	// ノーツの番号ごとの名前 (Name)。読み込み画面の終わり (ChartLoader::Finish) と譜面を入れ替えたときに作る
	static std::vector<std::int8_t> Build(const ChartData& chart);
};

} // namespace tmg
