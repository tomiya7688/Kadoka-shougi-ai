#include "kadoka/trainer_v1/path_adoption_gate.hpp"

#include <cmath>
#include <stdexcept>

namespace kadoka::trainer_v1 {

namespace {

// {
//   責務: [require_finite: 測定値や閾値が有限の数であることを確かめる],
//   処理: [NaN または無限大なら例外にする]
//   引数: [value: 検査する値] [name: エラー文に出す項目名]
//   戻り値: []
//   副作用: [なし]
//   エラー: [std::invalid_argument: value が有限でない場合]
// }
void require_finite(double value, const char* name) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(std::string(name) + " は有限の数である必要があります");
    }
}

} // namespace

// {
//   責務: [judge_path_adoption: 採用判定の規則を順に当てはめる],
//   処理: [1 非学習型は not_applicable、2 既存制約違反は reject、3 sample不足は undecided、
//          4 未測定は undecided、5 経路寄与の差が閾値超えかつ棋力差が閾値以上なら adopt、6 それ以外は reject]
//   引数: [input: 測定値と状態] [thresholds: 判定の閾値]
//   戻り値: [PathAdoptionResult: 判定結果と理由]
//   副作用: [なし]
//   エラー: [std::invalid_argument: 測定値または閾値が NaN・無限大の場合]
// }
PathAdoptionResult judge_path_adoption(const PathAdoptionInput& input, const PathAdoptionThresholds& thresholds) {
    if (input.strength_gain.has_value()) {
        require_finite(*input.strength_gain, "strength_gain");
    }
    if (input.path_contribution_gain.has_value()) {
        require_finite(*input.path_contribution_gain, "path_contribution_gain");
    }
    require_finite(thresholds.min_path_contribution_gain, "min_path_contribution_gain");
    require_finite(thresholds.min_strength_gain, "min_strength_gain");

    if (!input.learning_model) {
        return {AdoptionVerdict::not_applicable, "非学習型のため経路付き学習の判定対象外です"};
    }
    if (!input.constraints_satisfied) {
        return {AdoptionVerdict::reject, "既存制約を満たしません"};
    }
    if (input.sample_count < thresholds.min_sample_count) {
        return {AdoptionVerdict::undecided, "sample件数が最小件数に届かないため判断を保留します"};
    }
    if (!input.path_contribution_gain.has_value() || !input.strength_gain.has_value()) {
        return {AdoptionVerdict::undecided, "経路寄与または棋力が未測定のため判断を保留します"};
    }
    if (*input.path_contribution_gain > thresholds.min_path_contribution_gain &&
        *input.strength_gain >= thresholds.min_strength_gain) {
        return {AdoptionVerdict::adopt, "経路寄与と棋力が閾値を満たします"};
    }
    return {AdoptionVerdict::reject, "経路寄与または棋力が閾値を満たしません"};
}

} // namespace kadoka::trainer_v1
