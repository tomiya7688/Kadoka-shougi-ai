#pragma once

// {
//   責務: [Specialty AIの最終スコア（基準評価と Specialty の score の合成）を、score_fusion の WeightedFusion で作る],
//   依存: [kadoka_shogi_specialty（CandidateContext・ObjectiveResult・SpecialtyConfig）] [kadoka_shogi_score_fusion]
// }

#include "kadoka/specialty/candidate_context.hpp"
#include "kadoka/specialty/objective.hpp"
#include "kadoka/specialty/specialty_config.hpp"

#include <optional>

namespace kadoka::specialty {

// {
//   責務: [kBaseScaleCp: 基準評価（センチポーン）を [-1,1] へ正規化するときの尺度（1000cp = 1.0）],
//   値: [1000.0],
//   副作用: [なし],
//   エラー: [なし]
// }
inline constexpr double kBaseScaleCp = 1000.0;

// {
//   責務: [final_score: 候補1手の最終スコアを、基準評価と Specialty の score の加重統合で求める],
//   処理: [1: specialty の範囲を検査する] [2: config.weight が負なら拒否する]
//         [3: 基準 cp を正規化する（欠損なら基準成分を欠損にする）] [4: preset により基準の重みを決める（Pure は 0、Integrated は 1）]
//         [5: specialty 成分を config.weight と confidence で重み付けする] [6: WeightedFusion で統合する],
//   引数: [candidate: 基準評価 base_score_cp を含む候補の文脈] [specialty: Objective の評価結果] [config: Specialty設定（preset・weight）],
//   戻り値: [score: 統合した最終スコア。使える成分が無ければ nullopt],
//   副作用: [なし],
//   エラー: [specialty の範囲外・NaN、または config.weight が負なら invalid_argument]
// }
std::optional<double> final_score(const CandidateContext& candidate, const ObjectiveResult& specialty,
                                  const SpecialtyConfig& config);

} // namespace kadoka::specialty
