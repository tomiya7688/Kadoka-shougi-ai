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

// `history` must contain the initial position followed by every accepted legal
// post-move position in chronological order. The latest position is adjudicated.
// Repetition identity is board + both hands + side to move; ply is ignored.
[[nodiscard]] RepetitionResult adjudicate_repetition(std::span<const Position> history);

/*
{
  "責務": { "adjudicate_repetition_prefix_path": "探索開始前の履歴 prefix と探索中の local_path を連結した仮想の履歴を裁定する（#217）" },
  "処理": ["連結した列に adjudicate_repetition と同じ規則を当てる。コピーはしない"],
  "引数": {
    "prefix": "探索開始前の履歴。読み取りのみ",
    "local_path": "探索中の局面列。末尾を裁定する"
  },
  "戻り値": { "result": "裁定結果。添字は連結後の位置" },
  "補足": ["両方が空なら None を返す", "探索統合（#16、#205 の依存）の前段の純粋関数"]
}
*/
[[nodiscard]] RepetitionResult adjudicate_repetition_prefix_path(std::span<const Position> prefix,
                                                                 std::span<const Position> local_path);

} // namespace kadoka::shogi
