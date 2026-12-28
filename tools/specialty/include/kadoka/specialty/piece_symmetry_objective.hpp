#pragma once

// {
//   責務: [シーソー（左右対称の駒配置）の参照実装PieceSymmetryObjectiveを提供する],
//   依存: [kadoka_shogi_specialty（SpecialtyObjective）]
// }

#include "kadoka/specialty/objective.hpp"

#include <string_view>

namespace kadoka::specialty {

// 評価関数の識別子と版（config と telemetry で使う）
inline constexpr std::string_view kPieceSymmetryObjectiveId = "lr_piece_symmetry";
inline constexpr int kPieceSymmetryObjectiveVersion = 1;

// {
//   責務: [PieceSymmetryObjective: 1手先の局面が左右対称（筋 f と 10-f の駒配置の一致）に近いほど高く評価する（stateless・1-ply）],
//   処理: [1: 手先の局面の全81マスについて筋 f と 10-f の駒（種類・手番）を比べる] [2: 一致率を求める] [3: 一致率を 2*一致率-1 で [-1,1] に写す],
//   フィールド: [なし（状態を持たない）],
//   副作用: [なし],
//   エラー: [なし]
// }
class PieceSymmetryObjective final : public SpecialtyObjective {
  public:
    // {
    //   責務: [evaluate: 候補の手先の局面の左右対称度を評価する],
    //   引数: [candidate: 候補の文脈（after を使う）] [episode: 対局状態（使わない）],
    //   戻り値: [result: score は [-1,1]、confidence は 1.0、metrics に symmetry（一致率 [0,1]）を持つ],
    //   副作用: [なし],
    //   エラー: [結果が範囲外なら invalid_argument]
    // }
    [[nodiscard]] ObjectiveResult evaluate(const CandidateContext& candidate,
                                           const EpisodeState& episode) const override;
};

} // namespace kadoka::specialty
