#pragma once
// BPM 推定の候補の選び方の、学習した重み (tools/TrainTempoModel.py が書いたもの。手で書き換えない)
// 特徴の順: log_correlation, log_beat_fit, log_sixteenth_fit, log_contrast, rhythm, rejected, octave, octave_sq, log_intervals, share_0, share_1, share_2, share_3, share_4, share_5, share_6, share_7, share_8, share_9
// 学習した曲: 18 曲・5217 窓

namespace tmg::TempoModel {

inline constexpr int FeatureCount = 19;
inline constexpr double OctaveCenter = 150;
inline constexpr double Mean[FeatureCount] = { -1.68877778, 0.850192066, 0.327681657, 0.541306972, 0.27901288, 0.797057632, -0.462815762, 0.606516359, 4.03449125, 3.82899043e-05, 0.000197041424, 0.00114714678, 0.0065016289, 0.0142290715, 0.038165633, 0.058371371, 0.0743969619, 0.116933158, 0.138719849 };
inline constexpr double Scale[FeatureCount] = { 0.945573387, 0.372687203, 0.243927893, 0.64395874, 0.165179833, 0.402189959, 0.626352879, 0.5252133, 0.286365012, 0.00219541595, 0.00373507755, 0.0119996417, 0.0320756337, 0.0573442291, 0.102449551, 0.109404395, 0.113359796, 0.123605174, 0.132605635 };
inline constexpr double Weight[FeatureCount] = { 1.09969985, 0.75215196, 0.139387543, 0.426510721, 0.428831054, 0.152681942, 1.28768281, -0.493618166, -0.00374481851, -0.0731703008, -0.0945041451, 0.0152608488, 0.0692336294, 0.0125822486, 0.389400341, 0.26483696, 0.207597798, -0.208566017, 0.130599963 };

} // namespace tmg::TempoModel
