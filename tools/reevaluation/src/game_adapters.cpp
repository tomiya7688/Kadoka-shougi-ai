#include "kadoka/reevaluation/game_adapters.hpp"

#include "kadoka/reevaluation/uncertainty.hpp"

#include <algorithm>
#include <cmath>
#include <functional>
#include <stdexcept>

namespace kadoka::reevaluation {

namespace {

/*
{
  "責務": "top_two_gap: 値の上位2件の差を返す。2件未満なら根拠が無いためnulloptを返す",
  "処理": [
    "1: 全値が有限であることを検証する",
    "2: 2件未満ならnulloptを返す",
    "3: 降順に並べ、先頭と2番目の差を返す"
  ],
  "引数": ["values: 比較する値（高いほど良い）"],
  "戻り値": "0以上の差、または根拠が無ければnullopt",
  "エラー": "非有限の値は std::invalid_argument"
}
*/
std::optional<double> top_two_gap(std::vector<double> values) {
    for (const double value : values) {
        if (!std::isfinite(value))
            throw std::invalid_argument("score must be finite");
    }
    if (values.size() < 2)
        return std::nullopt;
    std::sort(values.begin(), values.end(), std::greater<double>());
    return values[0] - values[1];
}

/*
{
  "責務": "points_to_cp: 点数差を100 cp相当へ換算する",
  "処理": [
    "1: referenceが正の有限値、gapが0以上の有限値であることを検証する",
    "2: 100 * gap / reference を返す"
  ],
  "引数": ["gap: 点数差（0以上）", "reference: 100 cp相当の点数差（正）"],
  "戻り値": "cp相当の差",
  "エラー": "範囲外・非有限は std::invalid_argument"
}
*/
double points_to_cp(const double gap, const double reference) {
    if (!std::isfinite(reference) || reference <= 0.0)
        throw std::invalid_argument("reference points must be a positive finite value");
    if (!std::isfinite(gap) || gap < 0.0)
        throw std::invalid_argument("points gap must be a finite non-negative value");
    return 100.0 * gap / reference;
}

/*
{
  "責務": "entropy_evidence: 方策確率が2件以上あるときだけ正規化エントロピーを根拠にする",
  "処理": ["1: 要素数が2未満ならnulloptを返す", "2: 2件以上なら normalized_entropy を返す"],
  "引数": ["probabilities: 方策確率"],
  "戻り値": "0から1の正規化エントロピー、または根拠が無ければnullopt",
  "エラー": "不正な確率は std::invalid_argument"
}
*/
std::optional<double> entropy_evidence(const std::vector<double>& probabilities) {
    if (probabilities.size() < 2)
        return std::nullopt;
    return normalized_entropy(probabilities);
}

/*
{
  "責務": "action_evidence: 最善手が2件以上あるときだけ不一致度を根拠にする",
  "処理": ["1: 要素数が2未満ならnulloptを返す", "2: 2件以上なら action_disagreement を返す"],
  "引数": ["actions: 評価ごとの最善手"],
  "戻り値": "0から1の不一致度、または根拠が無ければnullopt",
  "エラー": "なし（空入力はnulloptで扱う）"
}
*/
std::optional<double> action_evidence(const std::vector<std::string>& actions) {
    if (actions.size() < 2)
        return std::nullopt;
    return action_disagreement(actions);
}

/*
{
  "責務": "spread_evidence: 推定値が2件以上あるときだけ散らばりを不一致度として根拠にする",
  "処理": ["1: 要素数が2未満ならnulloptを返す", "2: 2件以上なら value_disagreement を基準幅つきで返す"],
  "引数": ["values: 推定値", "scale: 基準幅（正）"],
  "戻り値": "0以上1未満の不一致度、または根拠が無ければnullopt",
  "エラー": "不正な基準幅・値は std::invalid_argument"
}
*/
std::optional<double> spread_evidence(const std::vector<double>& values, const double scale) {
    if (values.size() < 2)
        return std::nullopt;
    return value_disagreement(values, scale);
}

} // namespace

namespace shogi {

confidence::ConfidenceInputs to_confidence_inputs(const SearchObservation& observation) {
    confidence::ConfidenceInputs inputs;
    inputs.search_depth = observation.search_depth;
    inputs.search_nodes = observation.search_nodes;
    inputs.search_time_ms = observation.search_time_ms;
    if (observation.best_score_cp && observation.second_score_cp) {
        /* 次点が最善を上回る入力は、順序の取り違えとして拒否する。 */
        if (*observation.second_score_cp > *observation.best_score_cp)
            throw std::invalid_argument("second score must not exceed best score");
        inputs.candidate_gap_cp =
            static_cast<double>(*observation.best_score_cp) - static_cast<double>(*observation.second_score_cp);
    }
    inputs.policy_entropy = entropy_evidence(observation.policy_probabilities);
    inputs.engine_disagreement = action_evidence(observation.engine_best_moves);
    inputs.source_rating = observation.source_rating;
    inputs.source_uncertainty = observation.source_uncertainty;
    inputs.result_consistency = observation.result_consistency;
    return inputs;
}

} // namespace shogi

namespace tetris {

confidence::ConfidenceInputs to_confidence_inputs(const PlacementObservation& observation) {
    if (!std::isfinite(observation.reference_points) || observation.reference_points <= 0.0)
        throw std::invalid_argument("reference points must be a positive finite value");
    confidence::ConfidenceInputs inputs;
    if (const auto gap = top_two_gap(observation.placement_scores))
        inputs.candidate_gap_cp = points_to_cp(*gap, observation.reference_points);
    inputs.engine_disagreement = spread_evidence(observation.rollout_scores, observation.reference_points);
    inputs.source_rating = observation.source_rating;
    inputs.source_uncertainty = observation.source_uncertainty;
    return inputs;
}

} // namespace tetris

namespace mahjong {

confidence::ConfidenceInputs to_confidence_inputs(const DecisionObservation& observation) {
    if (!std::isfinite(observation.reference_points) || observation.reference_points <= 0.0)
        throw std::invalid_argument("reference points must be a positive finite value");
    confidence::ConfidenceInputs inputs;
    inputs.policy_entropy = entropy_evidence(observation.action_probabilities);
    if (const auto gap = top_two_gap(observation.expected_points))
        inputs.candidate_gap_cp = points_to_cp(*gap, observation.reference_points);
    inputs.engine_disagreement = action_evidence(observation.sampled_world_best_actions);
    inputs.source_rating = observation.source_rating;
    inputs.source_uncertainty = observation.source_uncertainty;
    return inputs;
}

} // namespace mahjong

} // namespace kadoka::reevaluation
