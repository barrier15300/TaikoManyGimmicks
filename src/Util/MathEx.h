#pragma once
#include "PlatformBase.h"

namespace tmg {

// 複素数(2D座標)と符号まわりの小物 (旧 ExLib の PolarPosToComplexPos / GetMagnitude / GetTheta / LTZF / ZF)
class MathEx {
public:
	MathEx() = delete;

	// 極座標 -> 直交座標 (画面座標は y が下向きなので、theta の正の向きは画面上で時計回り)
	static std::complex<double> Polar(double magnitude, double theta) {
		return std::complex<double>(magnitude * std::cos(theta), magnitude * std::sin(theta));
	}
	static double Magnitude(std::complex<double> pos) {
		return std::sqrt(std::pow(pos.real(), 2) + std::pow(pos.imag(), 2));
	}
	static double Theta(std::complex<double> pos) {
		return std::atan2(pos.imag(), pos.real());
	}

	// 負なら -1、それ以外は 1 (旧 LTZF)
	static int SignOrOne(double x) { return x < 0 ? -1 : 1; }
	// 0 なら 0、それ以外は 1 (旧 ZF)
	static int NonZero(double x) { return x == 0 ? 0 : 1; }
};

// イージングの掛け方 (旧 EasingType1)
enum class EaseMode {
	In,
	Out,
	InOut,
	OutIn
};

// イージングカーブの種類 (旧 EasingType2)
enum class EaseCurve {
	Linear,
	Sine,
	Quad,
	Cubic,
	Quart,
	Quint,
	Expo,
	Circ,
	Back,
	Elastic,
	Bounce
};

// 0..1 の進捗 x をイージング後の値に変換する (旧 GetEasingRate)
class Easing {
public:
	Easing() = delete;
	// 譜面 (#GRADATION) に書く名前 (EaseMode・EaseCurve の並び)
	static inline constexpr const char* ModeNames[] = { "In", "Out", "InOut", "OutIn" };
	static inline constexpr const char* CurveNames[] = { "Linear", "Sine", "Quad", "Cubic", "Quart", "Quint", "Expo", "Circ", "Back", "Elastic", "Bounce" };

	static double Rate(double x, EaseMode mode, EaseCurve curve);
	// ゆっくり始まる動き in と、ゆっくり終わる動き out (どちらも 0..1 → 値の割合) を、掛け方 mode で組み合わせる
	template<class In, class Out>
	static double Combine(double x, EaseMode mode, In&& in, Out&& out) {
		switch (mode) {
		case EaseMode::In: return in(x);
		case EaseMode::Out: return out(x);
		case EaseMode::InOut: // 前半 In / 後半 Out
			return x < 0.5 ? in(x / 0.5) / 2 : 0.5 + (out((x - 0.5) / 0.5) / 2);
		case EaseMode::OutIn: // 前半 Out / 後半 In
			return x < 0.5 ? out(x / 0.5) / 2 : 0.5 + (in((x - 0.5) / 0.5) / 2);
		}
		return x;
	}

private:
	static double In(double x, EaseCurve curve);
	static double Out(double x, EaseCurve curve);
};

} // namespace tmg
