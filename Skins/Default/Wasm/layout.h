// いくつかの要素が使う位置 (Elements/layout.lua と同じ値にする)
#pragma once

namespace layout {
inline constexpr double kSoulX = 1226, kSoulY = 174; // 魂 (叩いた音符が飛んでいく先)
inline constexpr double kScoreX = 165, kScoreY = 210; // スコアの 1 の位
inline constexpr double kFlight = 0.5;               // 叩いた音符が魂まで飛ぶ秒
} // namespace layout
