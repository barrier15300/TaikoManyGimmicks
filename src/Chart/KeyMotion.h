#pragma once
#include "Platform.h"
#include "Util/BezierCurve.h"
#include "Util/MathEx.h"

namespace tmg {

// 値と値の間の動き方 1 つ: 進み方 (In・Out・InOut・OutIn) と曲線
class GradationEase {
public:
	EaseMode mode = EaseMode::In;
	EaseCurve curve = EaseCurve::Linear;
	std::shared_ptr<const BezierCurve> custom; // #CURVE で作った曲線 (あれば、curve の代わりに使う)

	double Rate(double x) const {
		if (!custom) { return Easing::Rate(x, mode, curve); }
		return Easing::Combine(x, mode, [this](double t) { return custom->Rate(t); }, [this](double t) { return 1 - custom->Rate(1 - t); });
	}
	std::string CurveName() const { return custom ? custom->Name() : std::string(Easing::CurveNames[(size_t)curve]); }
	bool operator==(const GradationEase& other) const {
		const bool sameCustom = custom == other.custom || (custom && other.custom && *custom == *other.custom);
		return mode == other.mode && sameCustom && (custom || curve == other.curve);
	}
};

// 値 (キー) の並び a~b~c を、進み 0〜1 で順にたどる動き方 (#GRADATION・#TEMPOSTART・#JPOSSTART で共通)。
// 値の並びは、使う側が持つ
class KeyMotion {
public:
	GradationEase Ease;
	std::vector<GradationEase> Eases; // 区間 (値と値の間) ごとの動き方 (値の数 - 1 個。空なら、どの区間も Ease)
	const GradationEase& EaseOf(int segment) const { return Eases.empty() ? Ease : Eases[(size_t)std::clamp(segment, 0, (int)Eases.size() - 1)]; }
	// 値の並びの数が決まっていれば、その数 (決まっていなければ 0)
	size_t KeyCount() const { return Eases.empty() ? KeyTimes.size() : Eases.size() + 1; }
	// 値 (キー) の時刻 (全体を 1 とした割合。始めが 0、終わりが 1)。空なら等しい間隔。値の数が同じ並びにだけ効く
	std::vector<double> KeyTimes;
	bool operator==(const KeyMotion&) const = default;

	// キーの時刻 times の、進み x (0〜1) がどの区間 (0 から) の中か。local: その区間の中の進み (0〜1)
	static int KeySegment(const std::vector<double>& times, double x, double& local) {
		const int segments = (int)times.size() - 1;
		int k = 0;
		while (k < segments - 1 && x >= times[(size_t)k + 1]) { ++k; }
		const double span = times[(size_t)k + 1] - times[(size_t)k];
		local = span > 0 ? std::clamp((x - times[(size_t)k]) / span, 0.0, 1.0) : 1.0;
		return k;
	}

	// count 個の値の並びの、進み x での値 (valueOf(k) が k 番目の値)。終わりの後 (x が 1 以上か NaN) は、最後の値
	template<class ValueOf>
	double ValueAt(size_t count, double x, ValueOf&& valueOf) const {
		const int segments = (int)count - 1;
		if (segments < 1) { return count == 1 ? valueOf(0) : 0; }
		int phase = segments - 1; // 今の区間 (必ず 0〜segments - 1)
		double rate = 1;          // 区間の中の進み (動き方を掛けたもの)
		if (x < 1) {
			double local = 0;
			if (KeyTimes.size() == count) { phase = KeySegment(KeyTimes, x, local); }
			else {
				const double progress = x * segments; // 何区間目か (小数部が区間内の進み)
				phase = std::clamp((int)std::floor(progress), 0, segments - 1);
				local = progress - phase;
			}
			rate = EaseOf(phase).Rate(local);
		}
		const double from = valueOf((size_t)phase);
		const double to = valueOf((size_t)phase + 1);
		return from + (to - from) * rate;
	}
	double ValueAt(const std::vector<double>& values, double x) const { return ValueAt(values.size(), x, [&](size_t k) { return values[k]; }); }
};

} // namespace tmg
