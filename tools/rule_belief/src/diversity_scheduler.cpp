#include "kadoka/rule_belief/diversity_scheduler.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kadoka::rule_belief {

namespace {

/*
{
  "責務": { "is_unit_interval": "値が有限で[0,1]に入るかを判定する" },
  "引数": { "value": "検査する値" },
  "戻り値": { "ok": "条件を満たせばtrue" }
}
*/
bool is_unit_interval(const double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

/*
{
  "責務": { "validate_weights": "重みが有限で非負、合計が正かを検査する" },
  "処理": [
    "各重みを検査する",
    "合計が正かを検査する"
  ],
  "引数": { "weights": "重み" },
  "戻り値": { "total": "重みの合計" },
  "エラー": { "std::invalid_argument": "不正な重み" }
}
*/
double validate_weights(const DiversityWeights& weights) {
    const double values[] = {weights.rule_novelty,         weights.state_novelty,
                             weights.action_novelty,       weights.hypothesis_disagreement,
                             weights.rare_rule_activation, weights.strategic_usefulness,
                             weights.style_diversity};
    double total = 0.0;
    for (const double value : values) {
        if (!std::isfinite(value) || value < 0.0)
            throw std::invalid_argument("diversity weight must be finite and non-negative");
        total += value;
    }
    if (total <= 0.0)
        throw std::invalid_argument("sum of diversity weights must be positive");
    return total;
}

} /* namespace */

/*
{
  "責務": { "diversity_score": "指標の重み付き平均を返す" },
  "処理": [
    "重みを検査する",
    "各指標の範囲を検査する",
    "重み付き和を合計で割る"
  ],
  "引数": {
    "candidate": "相手候補",
    "weights": "指標の重み"
  },
  "戻り値": { "score": "[0,1] の多様性スコア" },
  "エラー": { "std::invalid_argument": "指標・重みの不正" }
}
*/
double diversity_score(const OpponentCandidate& candidate, const DiversityWeights& weights) {
    const double total = validate_weights(weights);
    const std::pair<double, double> terms[] = {{candidate.rule_novelty, weights.rule_novelty},
                                               {candidate.state_novelty, weights.state_novelty},
                                               {candidate.action_novelty, weights.action_novelty},
                                               {candidate.hypothesis_disagreement, weights.hypothesis_disagreement},
                                               {candidate.rare_rule_activation, weights.rare_rule_activation},
                                               {candidate.strategic_usefulness, weights.strategic_usefulness},
                                               {candidate.style_diversity, weights.style_diversity}};
    double sum = 0.0;
    for (const auto& [value, weight] : terms) {
        if (!is_unit_interval(value))
            throw std::invalid_argument("diversity metric must be in [0,1]: " + candidate.id);
        sum += value * weight;
    }
    return sum / total;
}

/*
{
  "責務": { "schedule_opponents": "held_out以外の相手を多様性スコア順に選ぶ" },
  "処理": [
    "countを検査する",
    "全候補のスコアを求め、held_out以外を集める",
    "スコア降順、同値はID昇順で並べる",
    "先頭count件のIDを返す"
  ],
  "引数": {
    "candidates": "相手候補一覧",
    "weights": "指標の重み",
    "count": "選ぶ件数"
  },
  "戻り値": { "ids": "選ばれた相手ID" },
  "エラー": { "std::invalid_argument": "countが0、または指標・重みが不正" }
}
*/
std::vector<std::string> schedule_opponents(const std::vector<OpponentCandidate>& candidates,
                                            const DiversityWeights& weights, const std::size_t count) {
    if (count == 0)
        throw std::invalid_argument("count must be positive");
    std::vector<std::pair<double, std::string>> pool;
    for (const auto& candidate : candidates) {
        const double score = diversity_score(candidate, weights);
        if (!candidate.held_out)
            pool.emplace_back(score, candidate.id);
    }
    std::sort(pool.begin(), pool.end(), [](const auto& left, const auto& right) {
        if (left.first != right.first)
            return left.first > right.first;
        return left.second < right.second;
    });
    std::vector<std::string> selected;
    for (std::size_t i = 0; i < pool.size() && i < count; ++i)
        selected.push_back(pool[i].second);
    return selected;
}

} /* namespace kadoka::rule_belief */
