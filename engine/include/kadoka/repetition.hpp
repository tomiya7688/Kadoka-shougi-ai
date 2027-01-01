#pragma once

#include "kadoka/position.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace kadoka::shogi {

enum class RepetitionStatus : std::uint8_t {
    None,
    Draw,
    BlackLosesPerpetualCheck,
    WhiteLosesPerpetualCheck,
};

struct RepetitionResult {
    RepetitionStatus status{RepetitionStatus::None};
    // Indices in the supplied history that bound the four-occurrence sequence.
    std::size_t first_occurrence{0};
    std::size_t fourth_occurrence{0};
};

// 2 つの局面が千日手の同一局面（盤面・持駒・手番）かを返す。手数は無視する。
/*
{
  "責務": { "same_repetition_identity": "千日手の局面同一性を判定する" },
  "処理": ["盤面の駒種・色、両者の持駒、手番が一致するかを比べる", "手数は比べない"],
  "引数": {
    "lhs": "比較する一方の局面",
    "rhs": "比較するもう一方の局面"
  },
  "戻り値": { "same": "同一局面なら true" },
  "補足": ["adjudicate_repetition と同じ判定を使う（判定の正本は一つ）"]
}
*/
[[nodiscard]] bool same_repetition_identity(const Position& lhs, const Position& rhs);

// `history` must contain the initial position followed by every accepted legal
// post-move position in chronological order. The latest position is adjudicated.
// Repetition identity is board + both hands + side to move; ply is ignored.
[[nodiscard]] RepetitionResult adjudicate_repetition(std::span<const Position> history);

} // namespace kadoka::shogi
