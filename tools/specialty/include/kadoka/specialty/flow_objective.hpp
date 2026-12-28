#pragma once

// {
//   責務: [流砂の番人の評価FlowObjectiveを提供する（FlowStateV0の連続駒取りを、候補が駒取りの時の手番側の有利度として評価する）],
//   依存: [kadoka_shogi_specialty（SpecialtyObjective・FlowStateV0）]
// }

#include "kadoka/specialty/objective.hpp"

namespace kadoka::specialty {

// {
//   責務: [FlowObjective: 候補手が駒取りの時に、手番側の連続駒取りを手番側の視点の score にする（stateless・評価は状態を読むだけ）],
//   処理: [1: episode を FlowStateV0 として読む（別種なら情報なしの結果を返す）] [2: 候補が駒取りか判定する]
//         [3: 駒取りなら連続回数を手番側の視点にし、5 で割って [-1,1] に収める] [4: 信頼度を |連続回数|/5 の [0,1] にする],
//   フィールド: [なし（状態を持たない）],
//   副作用: [なし],
//   エラー: [candidate.before が空なら invalid_argument。結果が範囲外なら invalid_argument]
// }
class FlowObjective final : public SpecialtyObjective {
  public:
    // {
    //   責務: [evaluate: 候補1手を流れの観点で評価する],
    //   引数: [candidate: 候補の文脈（before と move を使う）] [episode: 対局状態（FlowStateV0 として読む。変更しない）],
    //   戻り値: [result: score は駒取り時のみ手番側視点の値（それ以外は0）、confidence は |連続回数|/5、metrics に capture_streak（連続回数）を持つ],
    //   副作用: [なし],
    //   エラー: [candidate.before が空、または結果が範囲外なら invalid_argument]
    // }
    [[nodiscard]] ObjectiveResult evaluate(const CandidateContext& candidate,
                                           const EpisodeState& episode) const override;
};

} // namespace kadoka::specialty
