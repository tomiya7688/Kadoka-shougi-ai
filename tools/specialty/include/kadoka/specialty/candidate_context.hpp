#pragma once

// {
//   責務: [Specialty AIが1手の候補を評価するための文脈（手前の局面・指し手・手後の局面・基準評価）を表す],
//   依存: [kadoka_shogi_core（Position・Move）]
// }

#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <optional>

namespace kadoka::specialty {

// {
//   責務: [CandidateContext: 合法手1つについて、評価に必要な局面と手と基準評価をまとめる],
//   フィールド: [before: 指す前の局面（所有しない。呼び出し側が評価中の間有効であること）]
//              [move: 評価する指し手]
//              [after: 指した後の局面（Position::after_move の結果を値で持つ）]
//              [base_score_cp: 既存評価（探索）の評価値（センチポーン）。無ければ nullopt],
//   副作用: [なし],
//   エラー: [なし]
// }
struct CandidateContext {
    const shogi::Position* before{nullptr};
    shogi::Move move{};
    shogi::Position after{};
    std::optional<int> base_score_cp{};
};

} // namespace kadoka::specialty
