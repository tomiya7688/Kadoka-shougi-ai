#include "kadoka/rule_belief/robust_move.hpp"

#include <algorithm>
#include <cmath>
#include <set>
#include <stdexcept>

namespace kadoka::rule_belief {

namespace {

/*
{
  "責務": { "validate_worlds": "worldの一覧が頑健性の評価に使える形かを検査する" },
  "処理": [
    "一覧が空でないかを検査する",
    "仮説IDが一意かを検査する",
    "全worldが同じ行動集合を持ち、評価値が全て有限かを検査する"
  ],
  "引数": { "worlds": "競合仮説ごとの評価値の一覧" },
  "エラー": { "std::invalid_argument": "検査に違反した場合" }
}
*/
void validate_worlds(const std::vector<WorldScores>& worlds) {
    if (worlds.empty()) {
        throw std::invalid_argument("worlds must not be empty");
    }
    std::set<std::string> hypothesis_ids;
    const auto& first_actions = worlds.front().value_by_action;
    for (const auto& world : worlds) {
        if (!hypothesis_ids.insert(world.hypothesis_id).second) {
            throw std::invalid_argument("hypothesis_id must be unique: " + world.hypothesis_id);
        }
        if (world.value_by_action.size() != first_actions.size()) {
            throw std::invalid_argument("every world must have the same action set");
        }
        for (const auto& [action_key, value] : world.value_by_action) {
            if (first_actions.find(action_key) == first_actions.end()) {
                throw std::invalid_argument("every world must have the same action set");
            }
            if (!std::isfinite(value)) {
                throw std::invalid_argument("value must be finite: " + action_key);
            }
        }
    }
}

} /* namespace */

/*
{
  "責務": { "evaluate_move_robustness": "競合する仮説ごとの評価から、頑健な手と仮説に敏感な手を区別する" },
  "処理": [
    "worldが空でないこと、仮説IDが一意なこと、行動集合が全worldで同じことを検査する",
    "評価値が全て有限であること、閾値が有限かつ0以上であることを検査する",
    "行動ごとに最悪値、平均、ばらつき（最大と最小の差）を求める",
    "ばらつきが閾値を超える行動を仮説に敏感な手として印を付ける",
    "最悪値の降順、同値は行動ID昇順で並べる"
  ],
  "引数": {
    "worlds": "競合仮説ごとの評価値の一覧",
    "sensitivity_threshold": "仮説に敏感と判定するばらつきの閾値（有限かつ0以上）"
  },
  "戻り値": { "ranked": "行動ごとの頑健性の一覧（最悪値の高い手が先頭）" },
  "エラー": { "std::invalid_argument": "worldが空、仮説IDの重複、行動集合の不一致、非有限値、負または非有限の閾値" }
}
*/
std::vector<MoveRobustness> evaluate_move_robustness(const std::vector<WorldScores>& worlds,
                                                     const double sensitivity_threshold) {
    validate_worlds(worlds);
    if (!std::isfinite(sensitivity_threshold) || sensitivity_threshold < 0.0) {
        throw std::invalid_argument("sensitivity_threshold must be finite and non-negative");
    }

    std::vector<MoveRobustness> ranked;
    for (const auto& [action_key, unused] : worlds.front().value_by_action) {
        double worst = 0.0;
        double best = 0.0;
        double sum = 0.0;
        bool first = true;
        for (const auto& world : worlds) {
            const double value = world.value_by_action.at(action_key);
            if (first) {
                worst = value;
                best = value;
                first = false;
            } else {
                worst = std::min(worst, value);
                best = std::max(best, value);
            }
            sum += value;
        }
        MoveRobustness entry;
        entry.action_key = action_key;
        entry.worst_value = worst;
        entry.mean_value = sum / static_cast<double>(worlds.size());
        entry.spread = best - worst;
        entry.hypothesis_sensitive = entry.spread > sensitivity_threshold;
        ranked.push_back(entry);
    }

    std::stable_sort(ranked.begin(), ranked.end(), [](const MoveRobustness& lhs, const MoveRobustness& rhs) {
        if (lhs.worst_value != rhs.worst_value) {
            return lhs.worst_value > rhs.worst_value;
        }
        return lhs.action_key < rhs.action_key;
    });
    return ranked;
}

} /* namespace kadoka::rule_belief */
