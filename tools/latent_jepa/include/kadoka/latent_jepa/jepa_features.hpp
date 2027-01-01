#pragma once

/* {
  "責務": {"jepa_features": "Core の局面と合法手から、JEPA型予測器の観測（局面）と行動（手）の特徴ベクトルを作る"},
  "依存": ["kadoka_shogi_core（局面・合法手生成）"]
} */

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <cstddef>
#include <vector>

namespace kadoka::latent_jepa {

/* {
  "責務": {"観測特徴の次元": "盤面 81 マスの駒種（先後・駒種の one-hot）と、持ち駒の枚数（先後・歩から飛までの 14 件）を並べた次元数"},
  "補足": [
    "盤面は 81 × 28 = 2268 件。配置は『マス番号 × 28 + 先後 × 14 + (駒種 − 1)』で、マス番号は (rank − 1) × 9 + (file − 1)",
    "持ち駒は先手の 7 件、後手の 7 件の順。値は枚数をそのまま使う（正規化は行わない）",
    "値の決め方は doc/ai/JEPA_LATENT_PREDICTION_V1.md の『特徴量』の節に従う"
  ]
} */
inline constexpr std::size_t kBoardFeatureDim = 81 * 28;
inline constexpr std::size_t kHandFeatureDim = 2 * 7;
inline constexpr std::size_t kObservationFeatureDim = kBoardFeatureDim + kHandFeatureDim;

/* {
  "責務": {"行動特徴の次元": "移動元 81 件、移動先 81 件、打つ駒の種類 7 件（歩から飛）、成りの有無 1 件を並べた次元数"},
  "補足": [
    "打ち駒では移動元の 81 件はすべて 0。通常の手では打つ駒の 7 件はすべて 0",
    "移動元・移動先のマス番号は観測と同じ (rank − 1) × 9 + (file − 1)"
  ]
} */
inline constexpr std::size_t kActionFeatureDim = 81 + 81 + 7 + 1;

/* {
  "責務": {"observation_features": "局面を観測特徴ベクトル（kObservationFeatureDim 件）に変換する"},
  "処理": [
    "1: 盤面の各マスについて、駒が無ければ 0、有れば先後と駒種の位置を 1 にする",
    "2: 持ち駒の枚数を先手・後手の順に並べる"
  ],
  "引数": {"position": "変換する局面（手番情報は含めない）"},
  "戻り値": {"features": "観測特徴ベクトル（double）"},
  "副作用": {"なし": "純粋関数（局面を変更しない）"},
  "エラー": {"なし": "局面の値は Core が保証する前提で、例外は送出しない"}
} */
[[nodiscard]] std::vector<double> observation_features(const shogi::Position& position);

/* {
  "責務": {"action_features": "局面の合法手を行動特徴ベクトル（kActionFeatureDim 件）に変換する"},
  "処理": [
    "1: 手が局面の合法手生成（generate_legal_moves）に含まれるかを確かめる",
    "2: 移動元（打ち駒では無し）、移動先、打つ駒の種類、成りの有無を one-hot または 0/1 にする"
  ],
  "引数": {
    "position": "手を指す前の局面",
    "move": "合法手であること"
  },
  "戻り値": {"features": "行動特徴ベクトル（double）"},
  "副作用": {"なし": "純粋関数（局面と手を変更しない）"},
  "エラー": {"invalid_argument": "手が局面の合法手に含まれない場合（擬似的な手や不正な手を観測に入れない）"}
} */
[[nodiscard]] std::vector<double> action_features(const shogi::Position& position, const shogi::Move& move);

} // namespace kadoka::latent_jepa
