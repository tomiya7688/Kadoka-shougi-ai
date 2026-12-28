#pragma once

// {
//   責務: [Specialty Objectiveの共通I/F（候補1手の評価結果と、その範囲検査）を提供する],
//   依存: [kadoka_shogi_specialty（CandidateContext・EpisodeState）]
// }

#include "kadoka/specialty/candidate_context.hpp"
#include "kadoka/specialty/episode_state.hpp"

#include <string>
#include <vector>

namespace kadoka::specialty {

// {
//   責務: [Metric: 評価の内訳を1項目ずつ表す],
//   フィールド: [key: 項目名（空でない）] [value: 値（有限値）],
//   副作用: [なし],
//   エラー: [なし]
// }
struct Metric {
    std::string key;
    double value{0.0};
};

// {
//   責務: [ObjectiveResult: 候補1手に対するObjectiveの評価結果を表す],
//   フィールド: [score: 正規化したスコア（[-1,1]）] [confidence: 信頼度（[0,1]）] [metrics: 内訳],
//   副作用: [なし],
//   エラー: [なし（範囲の検査は validate_objective_result が行う）]
// }
struct ObjectiveResult {
    double score{0.0};
    double confidence{0.0};
    std::vector<Metric> metrics{};
};

// {
//   責務: [validate_objective_result: 評価結果が共通の範囲（有限・score [-1,1]・confidence [0,1]・項目名が空でない）に収まるかを検査する],
//   処理: [1: score が有限かつ [-1,1] か確かめる] [2: confidence が有限かつ [0,1] か確かめる] [3: 各 metric の key が空でなく value が有限か確かめる],
//   引数: [result: 検査する評価結果],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [範囲外・NaN・Inf・空の項目名があれば invalid_argument]
// }
void validate_objective_result(const ObjectiveResult& result);

// {
//   責務: [SpecialtyObjective: 候補手を特殊目的の観点で評価する共通インターフェース],
//   処理: [1: 候補と対局状態を受け取る] [2: 範囲内のスコア・信頼度・内訳を返す],
//   補足: [評価は状態を変更しない（const）。同じ入力には同じ結果を返すこと]
// }
class SpecialtyObjective {
  public:
    // {
    //   責務: [~SpecialtyObjective: 派生クラスを基底ポインタ経由で安全に破棄する],
    //   副作用: [なし]
    // }
    virtual ~SpecialtyObjective() = default;

    // {
    //   責務: [evaluate: 候補1手を評価する],
    //   引数: [candidate: 評価する候補の文脈] [episode: 対局状態（変更しない）],
    //   戻り値: [result: score・confidence・metrics を持つ評価結果（validate_objective_result を通過していること）],
    //   副作用: [なし],
    //   エラー: [派生クラスの定義に従う（範囲外の結果は invalid_argument）]
    // }
    [[nodiscard]] virtual ObjectiveResult evaluate(const CandidateContext& candidate,
                                                   const EpisodeState& episode) const = 0;
};

} // namespace kadoka::specialty
