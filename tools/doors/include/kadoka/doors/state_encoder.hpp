#pragma once

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace kadoka::doors {

/* {
  "責務": [
    "Doors の低水準入力: 盤81マス・持駒14要素・手番1要素を固定長の整数トークンとして保持する"
  ],
  "フィールド": [
    "board: 盤の各マスの駒。0は空、1〜14は先手の駒種、15〜28は後手の駒種（成り駒を含む）",
    "hand: 色7種×駒種7種の持駒枚数。先手7要素の後に後手7要素。枚数をそのまま格納する",
    "side_to_move: 手番。0は先手、1は後手"
  ],
  "補足": [
    "意味付きの特徴（駒価値・王の安全・利きなど）は含めない。入力条件は doc/ai/DOORS_WELCOME_V1.md に従う（#320）"
  ]
} */
struct DoorsStateTokens {
    std::array<std::uint8_t, 81> board{};
    std::array<std::uint8_t, 14> hand{};
    std::uint8_t side_to_move{0};
};

/* {
  "責務": [
    "Doors の行動空間の総数を示す定数: 盤上の移動13122種と駒打ち567種の合計"
  ]
} */
inline constexpr std::size_t kPolicyActionCount = 13689;

/* {
  "責務": [
    "駒トークンの種類数: 空を含む先後の駒種の値域の上限を示す"
  ]
} */
inline constexpr std::uint8_t kPieceTokenLimit = 29;

/* {
  "責務": [
    "局面を Doors の低水準トークンへ変換し、意味付きの評価を加えない"
  ],
  "処理": [
    "盤の81マスを順に読み、駒種と色をトークン化する",
    "持駒を色と駒種の順に並べる",
    "手番を0か1で記録する"
  ],
  "引数": [
    "position: 変換する局面（読み取りのみ）"
  ],
  "戻り値": [
    "盤・持駒・手番の固定長トークン"
  ],
  "副作用": [
    "なし"
  ]
} */
[[nodiscard]] DoorsStateTokens encode_state(const shogi::Position& position);

/* {
  "責務": [
    "合法手1つを行動空間の番号へ変換する"
  ],
  "処理": [
    "盤上の手は、移動元・移動先・成りの有無から番号を作る",
    "駒打ちは、移動先と持駒の駒種から番号を作る"
  ],
  "引数": [
    "move: 変換する手（合法手であること）"
  ],
  "戻り値": [
    "0以上 kPolicyActionCount 未満の行動番号"
  ],
  "副作用": [
    "なし"
  ],
  "エラー": [
    "駒打ちで持駒にできない駒種（王・成り駒など）を渡すと std::invalid_argument"
  ]
} */
[[nodiscard]] std::size_t move_to_action_index(const shogi::Move& move);

/* {
  "責務": [
    "局面の合法手を、行動空間上の合法マスクとして返す（ゲームの正しさの基盤。評価知識ではない）"
  ],
  "処理": [
    "generate_legal_moves で合法手を得る",
    "各手を行動番号へ変換し、該当番号に1を立てる"
  ],
  "引数": [
    "position: 対象局面（読み取りのみ）"
  ],
  "戻り値": [
    "kPolicyActionCount 要素の配列。合法手の番号が1、それ以外は0。合法手が無い局面は全て0"
  ],
  "副作用": [
    "なし"
  ]
} */
[[nodiscard]] std::vector<std::uint8_t> legal_action_mask(const shogi::Position& position);

} // namespace kadoka::doors
