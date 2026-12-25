#include "kadoka/game_discovery/active_discovery.hpp"

#include <cmath>
#include <stdexcept>
#include <string>

namespace kadoka::game_discovery {

namespace {

// 学習中の情報利得の重み。既知ルールを捨てず探索するため0.5とする。#328
constexpr double kTrainingBeta = 0.5;
// 対局時は既知ルールを優先するため情報利得の重みを0にする。#328
constexpr double kTournamentBeta = 0.0;

/* {
  "責務": {"require_finite": "値が有限であることを検査する"},
  "処理": ["NaNと無限大を拒否する"],
  "引数": {"value": "検査する値", "name": "エラー文に書く項目名"},
  "戻り値": {},
  "エラー": {"std::invalid_argument": "値が有限でない場合"}
} */
void require_finite(double value, const char* name) {
    if (!std::isfinite(value))
        throw std::invalid_argument(std::string(name) + "は有限値である必要があります");
}

/* {
  "責務": {"require_unit_interval": "値が有限で0以上1以下であることを検査する"},
  "処理": ["有限性を確かめる", "0以上1以下かを確かめる"],
  "引数": {"value": "検査する値", "name": "エラー文に書く項目名"},
  "戻り値": {},
  "エラー": {"std::invalid_argument": "有限でない、または0から1の外の場合"}
} */
void require_unit_interval(double value, const char* name) {
    require_finite(value, name);
    if (value < 0.0 || value > 1.0)
        throw std::invalid_argument(std::string(name) + "は0から1の範囲である必要があります");
}

} // namespace

double exploration_beta(DiscoveryMode mode) noexcept {
    return mode == DiscoveryMode::Training ? kTrainingBeta : kTournamentBeta;
}

double score_action(const ActionValueInputs& inputs, DiscoveryMode mode) {
    // 全入力を検証してから式を計算する。
    require_finite(inputs.win_value, "win_value");
    require_finite(inputs.information_gain, "information_gain");
    if (inputs.information_gain < 0.0)
        throw std::invalid_argument("information_gainは0以上である必要があります");
    require_unit_interval(inputs.illegal_risk, "illegal_risk");
    require_unit_interval(inputs.catastrophic_risk, "catastrophic_risk");

    // WinValue + beta * InformationGain - IllegalRisk - CatastrophicRisk
    return inputs.win_value + exploration_beta(mode) * inputs.information_gain - inputs.illegal_risk -
           inputs.catastrophic_risk;
}

double rule_query_value(const RuleQueryInputs& inputs) {
    require_finite(inputs.strategic_value, "strategic_value");
    require_finite(inputs.interaction_cost, "interaction_cost");
    require_finite(inputs.compute_cost, "compute_cost");
    if (inputs.strategic_value < 0.0 || inputs.interaction_cost < 0.0 || inputs.compute_cost < 0.0)
        throw std::invalid_argument("戦略価値と費用は0以上である必要があります");

    // 費用の和が0だと価値が無限大になるため、拒否する。
    const double cost = inputs.interaction_cost + inputs.compute_cost;
    require_finite(cost, "費用の和");
    if (cost <= 0.0)
        throw std::invalid_argument("相互作用費用と計算費用の和は正である必要があります");
    return inputs.strategic_value / cost;
}

std::optional<std::size_t> select_rule_to_query(const std::vector<RuleQueryInputs>& candidates) {
    if (candidates.empty())
        return std::nullopt;

    // 全候補を先に検証してから比べる。同点は厳密な大小比較で先頭を残す。
    std::size_t best = 0;
    double best_value = rule_query_value(candidates[0]);
    for (std::size_t i = 1; i < candidates.size(); ++i) {
        const double value = rule_query_value(candidates[i]);
        if (value > best_value) {
            best = i;
            best_value = value;
        }
    }
    return best;
}

std::optional<std::size_t> interactions_to_recover(const std::vector<double>& accuracy_after_change, double threshold) {
    if (!std::isfinite(threshold) || threshold <= 0.0 || threshold > 1.0)
        throw std::invalid_argument("回復の閾値は0より大きく1以下である必要があります");
    // 途中で見つかっても、全要素の範囲を検査してから結果を返す。
    for (const double accuracy : accuracy_after_change)
        require_unit_interval(accuracy, "正解率");

    for (std::size_t i = 0; i < accuracy_after_change.size(); ++i) {
        // 先頭の要素は1回目の相互作用後の正解率なので、回数は i + 1 になる。
        if (accuracy_after_change[i] >= threshold)
            return i + 1;
    }
    return std::nullopt;
}

} // namespace kadoka::game_discovery
