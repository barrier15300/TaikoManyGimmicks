#include "Util/MathEx.h"

namespace tmg {

double Easing::Rate(double x, EaseMode mode, EaseCurve curve) {
	switch (mode) {
	case EaseMode::In:
		return In(x, curve);
	case EaseMode::Out:
		return Out(x, curve);
	case EaseMode::InOut: // 前半 In / 後半 Out
		return x < 0.5 ?
			In(x / 0.5, curve) / 2 :
			0.5 + (Out((x - 0.5) / 0.5, curve) / 2);
	case EaseMode::OutIn: // 前半 Out / 後半 In
		return x < 0.5 ?
			Out(x / 0.5, curve) / 2 :
			0.5 + (In((x - 0.5) / 0.5, curve) / 2);
	}
	return x;
}

double Easing::In(double x, EaseCurve curve) {
	switch (curve) {
	case EaseCurve::Linear:  return x;
	case EaseCurve::Sine:    return 1 - std::cos(x * std::numbers::pi / 2);
	case EaseCurve::Quad:    return x * x;
	case EaseCurve::Cubic:   return x * x * x;
	case EaseCurve::Quart:   return x * x * x * x;
	case EaseCurve::Quint:   return x * x * x * x * x;
	case EaseCurve::Expo:    return x == 0 ? 0 : std::pow(2, 10 * x - 10);
	case EaseCurve::Circ:    return 1 - std::sqrt(1 - std::pow(x, 2));
	case EaseCurve::Back: {
		const double c1 = 1.70158;
		const double c3 = c1 + 1;
		return c3 * x * x * x - c1 * x * x;
	}
	case EaseCurve::Elastic: {
		const double c4 = 2 * std::numbers::pi / 3;
		return x == 0 ? 0 : x == 1 ? 1 : -std::pow(2, 10 * x - 10) * std::sin((x * 10 - 10.75) * c4);
	}
	case EaseCurve::Bounce:  return 1 - Out(1 - x, EaseCurve::Bounce);
	}
	return x;
}

double Easing::Out(double x, EaseCurve curve) {
	switch (curve) {
	case EaseCurve::Linear:  return x;
	case EaseCurve::Sine:    return std::sin(x * std::numbers::pi / 2);
	case EaseCurve::Quad:    return 1 - (1 - x) * (1 - x);
	case EaseCurve::Cubic:   return 1 - std::pow(1 - x, 3);
	case EaseCurve::Quart:   return 1 - std::pow(1 - x, 4);
	case EaseCurve::Quint:   return 1 - std::pow(1 - x, 5);
	case EaseCurve::Expo:    return x == 1 ? 1 : 1 - std::pow(2, -10 * x);
	case EaseCurve::Circ:    return std::sqrt(1 - std::pow(x - 1, 2));
	case EaseCurve::Back: {
		const double c1 = 1.70158;
		const double c3 = c1 + 1;
		return 1 + c3 * std::pow(x - 1, 3) + c1 * std::pow(x - 1, 2);
	}
	case EaseCurve::Elastic: {
		const double c4 = 2 * std::numbers::pi / 3;
		return x == 0 ? 0 : x == 1 ? 1 : std::pow(2, -10 * x) * std::sin((x * 10 - 0.75) * c4) + 1;
	}
	case EaseCurve::Bounce: {
		const double n1 = 7.5625;
		const double d1 = 2.75;
		// (easings.net の n1 * (x -= a) * x と同じ値。C++ では同じ式の中で x を書き換えて読む順序が決まらないので、先に引いておく)
		if (x < 1 / d1) { return n1 * x * x; }
		if (x < 2 / d1) {
			const double t = x - 1.5 / d1;
			return n1 * t * t + 0.75;
		}
		if (x < 2.5 / d1) {
			const double t = x - 2.25 / d1;
			return n1 * t * t + 0.9375;
		}
		const double t = x - 2.625 / d1;
		return n1 * t * t + 0.984375;
	}
	}
	return x;
}

} // namespace tmg
