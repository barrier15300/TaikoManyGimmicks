#pragma once
#include "Platform.h"
#include <bit>

namespace tmg {

// 太鼓さん次郎の環境の再現 (EnvironmentMode = Taikojiro) で使う値と丸め
//
// BMSCROLL/HBSCROLL の位置:
//   太鼓さん次郎は論理画面 (幅 512px) の上で、BPMCHANGE で区切った区間ごとに長さを px 単位で 0 の方へ切り捨てて積み上げる
//   (譜面はこのずれが溜まった状態で作られているので、切り捨てないと逆走式ダミーなどの位置が合わない)。
//     区間の長さ (px) = 区間の時間 (秒。1ms 単位にした時刻の差) × BPM × 420 / 240 × そのノーツのスクロール
//     ノーツの位置 = 区切りまでの区間の (切り捨てた) 長さの合計 + 最後の区切りからノーツまでの (切り捨てない) 長さ
//   1 小節は 420px (太鼓さん次郎の表示の設定 Notedist=2 のとき。このゲームのスキンの 1 小節 = SCROLLFIELD_BG の幅にあたる)。
//   区間の途中の位置・今の位置 (流れている途中) は切り捨てない。
//   確かめた方法: 太鼓さん次郎 Ver.2.92 で、区間の数・長さ・スクロールを変えた譜面のノーツの間隔を測った
//     (1/48 小節 8.75px × 24 区間 → 297px = 105 + 24 × 8。区切りが無ければ 315px のまま。負の長さ -0.105px → 0px。
//      ms にした時間から求める: BPM100 の 1/7 小節 342ms → 59.85px → 59px。スクロール 1.3 → 区間ごとに 11.19px → 11px)
class JiroEnvironment {
public:
	// 1 小節の長さ (太鼓さん次郎の論理画面の px)
	static inline constexpr double MeasurePx = 420;
	// BPM 1 で 1 秒進む長さ (px)
	static inline constexpr double PxPerBpmSec = MeasurePx / 240;
	static inline constexpr double PixelLimit = 2147483648.0; // 32bit 符号付き座標の正側の上限 (含まない)

	// #BPMCHANGE と #MEASURE の行は先頭の 18 文字まで、#DELAY の行は先頭の 16 文字まで読む。
	//   確かめた方法: "#MEASURE -2/2000000" (19 文字) は -2/200000 として、"#MEASURE 9/2000000" (18 文字) はそのまま効く。
	//   空白を詰めて 19 文字にした "#MEASURE       1/40" は 1/4、"#BPMCHANGE      240" は 24 になる
	//   (次郎で作った譜面は、この読み方で見え方を合わせてある。例: "#MEASURE -0.0001/32" は -0.0001/3 として効く)
	static inline constexpr size_t CommandLineChars = 18;
	static inline constexpr size_t DelayLineChars = 16;

	// value の小数部を 0 の方へ切り捨てた整数。10 進では割り切れる値が 2 進の誤差で 1000.9999… のようになることがあるので、
	// ごく近い整数があればそれとみなす
	static double Truncate(double value) {
		if (!std::isfinite(value)) { return value; }
		const double nearest = std::nearbyint(value);
		return std::abs(value - nearest) <= 1e-9 * (std::max)(1.0, std::abs(value)) ? nearest : std::trunc(value);
	}

	// 秒 seconds を 1ms 単位に 0 の方へ切り捨てる (Truncate と同じく、ごく近い 1ms の倍数があればそれとみなす)
	static double TruncateToMs(double seconds) { return Truncate(seconds * 1000) / 1000; }

	// 次郎の整数座標。範囲外の浮動小数点変換は INT32_MIN、加算は 32bit で折り返す。
	static std::uint32_t PixelSpan(double seconds, double bpm, double scroll) {
		const double px = Truncate(seconds * bpm * PxPerBpmSec * scroll);
		if (!(px >= -PixelLimit && px < PixelLimit)) { return 0x80000000u; }
		return static_cast<std::uint32_t>(static_cast<std::int32_t>(px));
	}

	static double OffsetFromPixels(std::uint32_t pixels) {
		return std::bit_cast<std::int32_t>(pixels) / MeasurePx;
	}

	// 長さ lengthPx (スクロール 1) の区間を、スクロール scroll のノーツから見て切り捨てたときのずれ (小節)
	static double ScrollRounding(double lengthPx, double scroll) {
		const double px = lengthPx * scroll;
		return (Truncate(px) - px) / MeasurePx;
	}
};

} // namespace tmg
