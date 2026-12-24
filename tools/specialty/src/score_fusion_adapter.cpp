#include "kadoka/specialty/score_fusion_adapter.hpp"

#include "kadoka/score_fusion/score_fusion.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>

namespace kadoka::specialty {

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
                                  const SpecialtyConfig& config) {
    validate_objective_result(specialty);
    if (!std::isfinite(config.weight) || config.weight < 0.0)
        throw std::invalid_argument("specialty config weight must be finite and non-negative");

    // 基準 cp は正規化して [-1,1] に収める。基準が無ければ欠損として扱う
    std::optional<double> normalized_base;
    if (candidate.base_score_cp.has_value()) {
        const double base = static_cast<double>(*candidate.base_score_cp) / kBaseScaleCp;
        normalized_base = std::clamp(base, -1.0, 1.0);
    }

    // Pure は基準の重みを0にして specialty だけで決める。Integrated は基準と specialty を等しい基準重みで合成する
    const double base_weight = config.preset == SpecialtyPreset::Pure ? 0.0 : 1.0;

    const std::array<score_fusion::FusionInput, 2> inputs{
        // 基準成分（値は正規化済みのため尺度は 1.0）
        score_fusion::FusionInput{normalized_base, 1.0, base_weight, 1.0},
        // Specialty 成分（score は [-1,1]、信頼度は objective の confidence）
        score_fusion::FusionInput{specialty.score, 1.0, config.weight, specialty.confidence},
    };

    const score_fusion::WeightedFusion fusion;
    return fusion.fuse(inputs);
}

} // namespace kadoka::specialty
