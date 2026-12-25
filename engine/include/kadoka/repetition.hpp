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
  "責務": { "adjudicate_search_path": "探索開始前の履歴（prefix）と探索中の子局面列（local_path）を連結し、千日手・連続王手を既存の裁定で判定する" },
  "処理": [
    "prefix の後ろに local_path を順に連結した履歴を作る",
    "連結した履歴に adjudicate_repetition を適用する"
  ],
  "引数": {
    "prefix": "探索開始前の履歴。末尾は探索の根の局面と一致する",
    "local_path": "根の次から探索中に辿った子局面の列。根の局面は含めない"
  },
  "戻り値": { "result": "連結した履歴に対する裁定。indices は連結後の履歴上の位置を指す" },
  "副作用": { "なし": "引数の局面列を変更しない。連結のため一時的にメモリを確保する" },
  "補足": [
    "参照実装であり、探索のノードごとに呼ぶ前提ではない（#217 の段階4）",
    "探索ノードごとの増分化は後続の段階で扱う（#217）"
  ]
}
*/
[[nodiscard]] RepetitionResult adjudicate_search_path(std::span<const Position> prefix,
                                                      std::span<const Position> local_path);

} // namespace kadoka::shogi
