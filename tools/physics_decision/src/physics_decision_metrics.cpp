#include "kadoka/physics/physics_decision_metrics.hpp"

#include <map>
#include <stdexcept>

namespace kadoka::physics {

/* {
  "責務": { "require_same_nonempty": "2つの決定の列が空でなく同じ長さであることを検査する" },
  "処理": ["長さが0、または一致しなければ invalid_argument を送出する"],
  "引数": {
    "physics": "物理の決定の列",
    "evaluator": "直接評価の決定の列"
  },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "長さが0、または一致しない" }
} */
namespace {
void require_same_nonempty(const std::vector<std::size_t>& physics, const std::vector<std::size_t>& evaluator) {
    if (physics.empty() || physics.size() != evaluator.size())
        throw std::invalid_argument("決定の列は空でなく、同じ長さである必要があります");
}
} // namespace

std::size_t choose_move_index(const PhysicsObservation& observation) {
    if (observation.move_mass.empty() || observation.move_mass.size() != observation.arrival_time.size())
        throw std::invalid_argument("move_mass と arrival_time は空でなく、同じ長さである必要があります");

    std::size_t best = kNoDecision;
    for (std::size_t i = 0; i < observation.move_mass.size(); ++i) {
        // 質量が0の穴は捕獲されていないため、決定の候補にしない
        if (observation.move_mass[i] <= 0.0)
            continue;
        if (best == kNoDecision) {
            best = i;
            continue;
        }
        const double mass = observation.move_mass[i];
        const double best_mass = observation.move_mass[best];
        // 質量が多い方を優先し、同じなら先に到達した方、それも同じなら添字の小さい方を選ぶ
        if (mass > best_mass || (mass == best_mass && observation.arrival_time[i] < observation.arrival_time[best]))
            best = i;
    }
    return best;
}

double seed_sensitivity(const std::vector<std::size_t>& decisions) {
    if (decisions.empty())
        throw std::invalid_argument("decisions は1件以上必要です");

    // 決定ごとの件数を数え、最多の件数を求める
    std::map<std::size_t, std::size_t> counts;
    std::size_t most = 0;
    for (const std::size_t decision : decisions) {
        const std::size_t count = ++counts[decision];
        if (count > most)
            most = count;
    }
    return 1.0 - static_cast<double>(most) / static_cast<double>(decisions.size());
}

double direct_agreement(const std::vector<std::size_t>& physics, const std::vector<std::size_t>& evaluator) {
    require_same_nonempty(physics, evaluator);

    std::size_t matches = 0;
    for (std::size_t i = 0; i < physics.size(); ++i) {
        // kNoDecision 同士は、どちらも決められなかったため一致とみなさない
        if (physics[i] != kNoDecision && physics[i] == evaluator[i])
            ++matches;
    }
    return static_cast<double>(matches) / static_cast<double>(physics.size());
}

double physics_contribution(const std::vector<std::size_t>& physics, const std::vector<std::size_t>& evaluator) {
    return 1.0 - direct_agreement(physics, evaluator);
}

} // namespace kadoka::physics
