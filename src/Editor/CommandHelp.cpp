#include "Editor/CommandHelp.h"
#if TMG_EDITOR

#include "Chart/ChartCommand.h"
#include "Util/Localization.h"

#include <algorithm>

namespace tmg {

namespace {

constexpr CommandHelp kCommands[] = {
	// 始まり・終わり
	{ "#START", TrKey("#START()"), TrKey("#START"), TrKey("譜面の始まり") },
	{ "#END", TrKey("#END()"), TrKey("#END"), TrKey("譜面の終わり") },
	// 時間・拍子
	{ "#BPMCHANGE", TrKey("#BPMCHANGE(bpm)"), TrKey("#BPMCHANGE bpm"), TrKey("BPM を変える") },
	{ "#TEMPOSTART", TrKey("#TEMPOSTART(進み方, 曲線, BPM の並び[, キーの時刻])"), nullptr,
		TrKey("ここから #TEMPOEND まで、BPM を少しずつ変える (例 In, Linear, 120~60)。拍に沿って変わり、音符の時刻もそれに合わせて決まる。進み方・曲線・キーの時刻の書き方は #GRADATION と同じ (キーの時刻は、区間の拍の長さを 1 とした割合)") },
	{ "#TEMPOEND", TrKey("#TEMPOEND()"), nullptr, TrKey("BPM が少しずつ変わる区間の終わり (次の音符から、BPM は並びの最後の値のまま)") },
	{ "#MEASURE", TrKey("#MEASURE(拍子)"), TrKey("#MEASURE 分子/分母"), TrKey("拍子を変える (4/4 なら 1、3/4 なら 0.75。0/1 で長さ 0 の小節)") },
	{ "#DELAY", TrKey("#DELAY(秒)"), TrKey("#DELAY 秒"), TrKey("譜面の時刻を秒だけ進める (負の値で戻す)") },
	{ "#HISPEED", TrKey("#HISPEED(倍率)"), TrKey("#HISPEED 倍率"), TrKey("#BMSCROLL・#HBSCROLL のときの流れる速さの倍率 (0 で止まる。負なら逆へ流れる)") },
	// スクロール
	{ "#SCROLL", TrKey("#SCROLL(x)  /  #SCROLL(実部, 虚部)  /  #SCROLL(半径, 分割数, 角度)"), TrKey("#SCROLL x"),
		TrKey("流れる速さと向き (1 が普通の速さで右から左へ。虚部は上が正。極座標の向きは 2π ÷ 分割数 × 角度)。#GRADATION の Set の間は a~b~c で値の並び") },
	{ "#BMSCROLL", TrKey("#BMSCROLL()"), TrKey("#BMSCROLL"), TrKey("スクロールの方式: 今の BPM で全部の音符が流れる (#SCROLL は効かない)") },
	{ "#HBSCROLL", TrKey("#HBSCROLL()"), TrKey("#HBSCROLL"), TrKey("スクロールの方式: 今の BPM で流れ、#SCROLL も効く") },
	// 判定の位置・見た目
	{ "#JUDGEDELAY", TrKey("#JUDGEDELAY(Init)  /  (Sec, 秒)  /  (Pos, x, y)  /  (Sec_Pos, 秒, x, y)"), TrKey("#JUDGEDELAY 種類 (0〜3) 秒 x y"),
		TrKey("判定の位置に着く時刻 (見た目だけ。判定の時刻は変わらない) と位置をずらす。種類は 0〜3 でも書ける") },
	{ "#ANGLE", TrKey("#ANGLE(度)"), TrKey("#ANGLE 度"), TrKey("音符の向きを回す。#GRADATION の Set の間は a~b~c で値の並び") },
	{ "#SIZE", TrKey("#SIZE(倍率)"), TrKey("#SIZE 倍率"), TrKey("音符・小節線の大きさ。#GRADATION の Set の間は a~b~c で値の並び") },
	{ "#COLOR", TrKey("#COLOR(r, g, b)"), TrKey("#COLOR r g b a"), TrKey("色 (0〜255。255 で元の色)。#GRADATION の Set の間は a~b~c で値の並び") },
	{ "#ALPHA", TrKey("#ALPHA(a)"), nullptr, TrKey("不透明度 (0〜255)。#GRADATION の Set の間は a~b~c で値の並び") },
	{ "#BARLINESIZE", TrKey("#BARLINESIZE(太さ, 長さ)"), TrKey("#BARLINESIZE 太さ 長さ"), TrKey("小節線の太さと長さ (px。負の値でスキンの既定)") },
	{ "#BARLINEOFF", TrKey("#BARLINEOFF()"), TrKey("#BARLINEOFF"), TrKey("小節線を出さない") },
	{ "#BARLINEON", TrKey("#BARLINEON()"), TrKey("#BARLINEON"), TrKey("小節線を出す") },
	// 出る・消える
	{ "#NOTESPAWN", TrKey("#NOTESPAWN(Init)  /  (Spawn, 秒)  /  (Vanish, 秒)"), TrKey("#NOTESPAWN 種類 (0〜2) 秒"),
		TrKey("以降の音符を、判定の秒前に出す (Spawn)・消す (Vanish)。Init で元に戻す") },
	{ "#SUDDEN", TrKey("#SUDDEN(出る秒, 動く秒)"), TrKey("#SUDDEN 出る秒 動く秒"), TrKey("判定の「出る秒」前に出て、「動く秒」前まで止まってから動く (両方 0 以下でやめる)") },
	// 判定枠を動かす
	{ "#JPOSSCROLL", TrKey("#JPOSSCROLL(秒, x)  /  #JPOSSCROLL(秒, x, y)"), TrKey("#JPOSSCROLL 秒 距離 向き (0 左・1 右)"),
		TrKey("判定枠を、秒かけて動かす (どちらかの軸に Default と書くと、両方の軸が元の位置へ戻る)") },
	{ "#JPOSSTART", TrKey("#JPOSSTART(進み方, 曲線, x の並び[, y の並び[, キーの時刻]])"), nullptr,
		TrKey("ここから #JPOSEND まで、判定枠を動かす (例 InOut, Sine, 0~200)。x・y は、区間の始めの位置からの px (y は下が正) で、Default は元の位置。0 とだけ書いた軸は動かない。進み方・曲線・キーの時刻の書き方は #GRADATION と同じ (キーの時刻は、区間の時間を 1 とした割合)") },
	{ "#JPOSEND", TrKey("#JPOSEND()"), nullptr, TrKey("判定枠を動かす区間の終わり (判定枠は、並びの最後の位置のまま)") },
	// 譜面分岐
	{ "#BRANCHSTART", TrKey("#BRANCHSTART(条件, 玄人, 達人)"), TrKey("#BRANCHSTART 条件,玄人,達人"),
		TrKey("分岐の始まり。条件は p 精度 (%)・r 連打の数・s スコア。値以上でその段になる") },
	{ "#N", TrKey("#N()"), TrKey("#N"), TrKey("普通の段の始まり") },
	{ "#E", TrKey("#E()"), TrKey("#E"), TrKey("玄人の段の始まり") },
	{ "#M", TrKey("#M()"), TrKey("#M"), TrKey("達人の段の始まり") },
	{ "#BRANCHEND", TrKey("#BRANCHEND()"), TrKey("#BRANCHEND"), TrKey("分岐の終わり") },
	{ "#SECTION", TrKey("#SECTION()"), TrKey("#SECTION"), TrKey("分岐の判定のための数え直し") },
	{ "#LEVELHOLD", TrKey("#LEVELHOLD()"), TrKey("#LEVELHOLD"), TrKey("今の段から動かなくする") },
	// 重ねる (.tmg)
	{ "#LAYERSTART", TrKey("#LAYERSTART(そろえる側)"), nullptr,
		TrKey("ここから #LAYEREND までの、#LAYERAND で区切った範囲を、時間を重ねて流す。小節が初めに書かれた範囲が元の流れで、#LAYEREND の後ろはそこから続く。そろえる側は Start (始まり。省いたとき) か End (終わり)") },
	{ "#LAYERAND", TrKey("#LAYERAND()"), nullptr, TrKey("重ねる次の範囲の始まり (時刻も BPM・スクロールなどの状態も、#LAYERSTART の所に戻る)") },
	{ "#LAYEREND", TrKey("#LAYEREND()"), nullptr, TrKey("重ねる範囲の終わり") },
	// そのほか
	{ "#GOGOSTART", TrKey("#GOGOSTART()"), TrKey("#GOGOSTART"), TrKey("ゴーゴータイムの始まり") },
	{ "#GOGOEND", TrKey("#GOGOEND()"), TrKey("#GOGOEND"), TrKey("ゴーゴータイムの終わり") },
	{ "#LYRIC", TrKey("#LYRIC(文)"), TrKey("#LYRIC 文"), TrKey("歌詞を出す") },
	{ "#DUMMYSTART", TrKey("#DUMMYSTART()"), TrKey("#DUMMYSTART"), TrKey("ここから #DUMMYEND までの音符をダミーにする (判定しない・不可にならない・オートも叩かない)") },
	{ "#DUMMYEND", TrKey("#DUMMYEND()"), TrKey("#DUMMYEND"), TrKey("ダミーの音符の終わり") },
	{ "#RESETCOMMAND", TrKey("#RESETCOMMAND()"), TrKey("#RESETCOMMAND"), TrKey("見た目・判定・スクロールなどを始めの状態に戻し、歌詞を消す (時刻はそのまま、BPM はヘッダーの値)") },
	{ "#CHANGESEVOL", TrKey("#CHANGESEVOL(音量)"), nullptr, TrKey("次の音符の時刻から、効果音の音量を変える (ヘッダーの SEVOL と同じ百分率。設定の効果音の音量に掛ける)") },
	{ "#FORCEEND", TrKey("#FORCEEND()"), nullptr, TrKey("次の音符の時刻で演奏を終える (曲も止めて結果の画面へ。譜面制作モードでは再生を止める)") },
	// 時間で値を変える・変数・関数・取り込み (.tmg)
	{ "#GRADATION", TrKey("#GRADATION(Set, 進み方, 曲線, 始める秒数, 掛ける秒数[, キーの時刻])  /  (Start)  /  (End)"), TrKey("#GRADATION (旧 TMG の書き方)"),
		TrKey("Set〜Start の間に書いた a~b~c の値の並びへ、Start〜End の間の音符の値を時間とともに変える。進み方・曲線は、値と値の間ごとに In~Out~In のようにも書ける (値の並びより 1 つ少ない数)。キーの時刻は、掛ける秒数を 1 とした割合の並び (例 0~0.25~1。値の並びと同じ数。省くと等しい間隔)") },
	{ "#CURVE", TrKey("#CURVE(Define, 名前, x1, y1, x2, y2[, x, y, x1, y1, x2, y2]…)  /  (Undef, 名前)"), nullptr,
		TrKey("変化の曲線を作る・消す。(0, 0) から (1, 1) までをベジェで結ぶ曲線の、間の点を並べる (x は進み、y は値の割合)。作った名前は、#GRADATION・#TEMPOSTART・#JPOSSTART の曲線に書ける") },
	{ "#VARIABLE", TrKey("#VARIABLE(Define, 名前 in 型, 初めの値)  /  (Write, 名前, 式)  /  (Undef, 名前)"), nullptr,
		TrKey("変数を作る・値を入れる・消す (型は int・double・bool。省くと double)") },
	{ "#FUNCTION", TrKey("#FUNCTION(Define, 名前(引数 in 型, …) -> 型, 式)  /  (Undef, 名前)"), nullptr,
		TrKey("関数を作る・消す (引数の数か型が違えば、同じ名前でいくつも作れる)") },
	{ "#INCLUDE", TrKey("#INCLUDE(パス)"), nullptr, TrKey("ほかのファイルの中身を、この行に取り込む (パスはこのファイルのフォルダから)") },
	// 読み込みのときに、読む行を決める (.tmg)
	{ "#IF", TrKey("#IF(条件)"), nullptr, TrKey("条件が真なら、#ELSEIF・#ELSE・#IFEND までを読む (条件: 数式と == != < <= > >= && || !。0 でなければ真)") },
	{ "#ELSEIF", TrKey("#ELSEIF(条件)"), nullptr, TrKey("前の #IF・#ELSEIF が偽で、この条件が真なら、次の #ELSEIF・#ELSE・#IFEND までを読む") },
	{ "#ELSE", TrKey("#ELSE()"), nullptr, TrKey("前の #IF・#ELSEIF がどれも偽なら、#IFEND までを読む") },
	{ "#IFEND", TrKey("#IFEND()"), nullptr, TrKey("#IF のまとまりの終わり") },
	{ "#LOOP", TrKey("#LOOP(回数[, 名前])"), nullptr, TrKey("#LOOPEND までを、回数だけくり返して読む。名前を書くと、その中で何回目か (0 から) を表す整数として使える") },
	{ "#LOOPEND", TrKey("#LOOPEND()"), nullptr, TrKey("#LOOP のまとまりの終わり") },
};

// 説明と、命令の表 (ChartCommand) が合っているか: どちらにも同じ命令があり、TJA での書き方は .tja で使えるものだけにある
constexpr bool MatchesCommands() {
	for (const CommandHelp& help : kCommands) {
		const ChartCommand* command = ChartCommand::Find(help.name);
		if (command == nullptr || (help.tja != nullptr) != (command->ReadBy(ChartCommand::Tja) || command->ReadBy(ChartCommand::OldTja))) { return false; }
	}
	return std::size(kCommands) == ChartCommand::All().size();
}
static_assert(MatchesCommands(), "CommandHelp の一覧と ChartCommand の表が違います");

} // namespace

std::span<const CommandHelp> CommandHelp::All() { return kCommands; }

const CommandHelp* CommandHelp::Find(std::string_view name) {
	const auto it = std::find_if(std::begin(kCommands), std::end(kCommands), [name](const CommandHelp& help) { return name == help.name; });
	return it != std::end(kCommands) ? &*it : nullptr;
}

} // namespace tmg
#endif
