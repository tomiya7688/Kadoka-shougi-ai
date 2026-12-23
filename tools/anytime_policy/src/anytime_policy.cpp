#include "kadoka/anytime_policy/anytime_policy.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::anytime_policy {

std::vector<StageSpec> default_schedule() {
    // 1000 は pure_best_first_search の既定 expansion_budget と同じ桁。以降は10倍刻み。
    return {
        {"fast_policy", 1000},
        {"cheap_value_verification", 10000},
        {"candidate_expansion", 100000},
        {"deeper_search", 1000000},
    };
}

void validate_schedule(std::span<const StageSpec> stages) {
    if (stages.empty()) {
        throw std::invalid_argument("段階が1つもない");
    }
    for (std::size_t i = 0; i < stages.size(); ++i) {
        if (stages[i].name.empty()) {
            throw std::invalid_argument("段階の名前が空");
        }
        if (stages[i].node_limit == 0) {
            throw std::invalid_argument("段階の上限が0");
        }
        // 深い段階ほど大きい予算を持つことを求める（同じ上限の段階は区別できないため）。
        if (i > 0 && stages[i].node_limit <= stages[i - 1].node_limit) {
            throw std::invalid_argument("段階の上限が単調増加ではない");
        }
    }
}

std::vector<StageCap> plan_caps(std::span<const StageSpec> stages, std::uint64_t total_budget) {
    validate_schedule(stages);
    std::vector<StageCap> caps;
    std::uint64_t remaining = total_budget;
    for (std::size_t i = 0; i < stages.size() && remaining > 0; ++i) {
        const std::uint64_t cap = std::min(stages[i].node_limit, remaining);
        caps.push_back({i, cap});
        remaining -= cap;
    }
    return caps;
}

bool should_replace(const BestKnown& current, std::size_t stage, bool complete) {
    // 完了状態を先に、段階を後に比べる辞書式順序。新しい結果が厳密に大きい時だけ置き換える。
    const int current_complete = current.complete ? 1 : 0;
    const int new_complete = complete ? 1 : 0;
    if (new_complete != current_complete) {
        return new_complete > current_complete;
    }
    return stage > current.stage;
}

AnytimeRun run_anytime(std::span<const StageSpec> stages, std::uint64_t total_budget, const StageSearch& search) {
    validate_schedule(stages);
    if (!search) {
        throw std::invalid_argument("探索関数が空");
    }

    AnytimeRun run;
    std::uint64_t remaining = total_budget;
    for (std::size_t i = 0; i < stages.size() && remaining > 0; ++i) {
        const std::uint64_t cap = std::min(stages[i].node_limit, remaining);
        std::optional<StageOutcome> outcome = search(i, cap);
        if (!outcome.has_value()) {
            // 結果が出ない段階の後は深い段階も結果を出せないとみなし、実行を終える。
            break;
        }
        if (outcome->nodes_used > cap) {
            throw std::invalid_argument("探索が上限を超えるノードを使った");
        }
        if (!std::isfinite(outcome->value)) {
            throw std::invalid_argument("評価値が有限でない");
        }
        if (outcome->move.empty()) {
            throw std::invalid_argument("最善手が空");
        }

        // 早く終わった段階の余りは後の段階に回すため、使った分だけ残り予算から引く。
        remaining -= outcome->nodes_used;
        run.nodes_used += outcome->nodes_used;

        const bool adopted = !run.best.has_value() || should_replace(*run.best, i, outcome->complete);
        if (adopted) {
            if (run.best.has_value() && run.best->move != outcome->move) {
                ++run.flips;
            }
            run.best = BestKnown{i, outcome->complete, outcome->move, outcome->value};
        }
        run.trace.push_back(TraceEntry{i, cap, outcome->nodes_used, outcome->complete, adopted, outcome->move});
    }
    return run;
}

} // namespace kadoka::anytime_policy
