#include "kadoka/minimax_regret/scenario_generator.hpp"

#include <cmath>
#include <set>
#include <stdexcept>
#include <utility>

namespace kadoka::minimax_regret {
namespace {

/* {
  "責務": {
    "require_weight": "重みが0以上の有限値であることを確かめる"
  },
  "処理": [
    "有限性を検証する",
    "負でないことを検証する"
  ],
  "引数": {
    "weight": "検査する重み",
    "message": "失敗時の理由"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "非有限または負ならinvalid_argument"
  ]
} */
void require_weight(const double weight, const char* message) {
    if (!std::isfinite(weight) || weight < 0.0)
        throw std::invalid_argument(message);
}

} // namespace

std::string opponent_policy_name(const OpponentPolicy policy) {
    switch (policy) {
    case OpponentPolicy::NoReply:
        return "no_reply";
    case OpponentPolicy::AdversarialReply:
        return "adversarial_reply";
    }
    throw std::invalid_argument("unknown opponent policy");
}

ScenarioGenerator::ScenarioGenerator(std::vector<ScenarioFactor> evaluators, std::vector<OpponentFactor> opponents)
    : evaluators_(std::move(evaluators)), opponents_(std::move(opponents)) {
    if (evaluators_.empty() || opponents_.empty())
        throw std::invalid_argument("evaluator and opponent factors must not be empty");

    // 評価器の名前は場合の識別子に使うため、一意でなければならない。
    std::set<std::string> names;
    for (const ScenarioFactor& evaluator : evaluators_) {
        if (evaluator.name.empty() || !names.insert(evaluator.name).second)
            throw std::invalid_argument("evaluator names must be non-empty and unique");
        require_weight(evaluator.weight, "evaluator weight must be finite and not negative");
    }

    // 相手方策は種類ごとに1つだけ置く（同じ方策の重複は重みを二重に数えるため）。
    std::set<OpponentPolicy> policies;
    for (const OpponentFactor& opponent : opponents_) {
        if (!policies.insert(opponent.policy).second)
            throw std::invalid_argument("opponent policies must be unique");
        require_weight(opponent.weight, "opponent weight must be finite and not negative");
    }
}

std::vector<ScenarioCombo> ScenarioGenerator::generate() const {
    // 組の重みの積を先に作り、合計で割って確率にする。
    double total = 0.0;
    for (const ScenarioFactor& evaluator : evaluators_)
        for (const OpponentFactor& opponent : opponents_)
            total += evaluator.weight * opponent.weight;
    if (total <= 0.0)
        throw std::invalid_argument("total scenario weight must be positive");

    std::vector<ScenarioCombo> combos;
    combos.reserve(evaluators_.size() * opponents_.size());
    for (std::size_t e = 0; e < evaluators_.size(); ++e) {
        const ScenarioFactor& evaluator = evaluators_[e];
        for (const OpponentFactor& opponent : opponents_) {
            ScenarioCombo combo;
            combo.scenario.id = "evaluator=" + evaluator.name + "/opponent=" + opponent_policy_name(opponent.policy);
            combo.scenario.probability = evaluator.weight * opponent.weight / total;
            // 両方の因子が plausible のときだけ、この場合を計画に含める。
            combo.scenario.plausible = evaluator.plausible && opponent.plausible;
            combo.evaluator_index = e;
            combo.opponent = opponent.policy;
            combos.push_back(std::move(combo));
        }
    }
    return combos;
}

} // namespace kadoka::minimax_regret
