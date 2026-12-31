#include "kadoka/ai_package/exploration_policy.hpp"

#include <cmath>
#include <cstddef>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::ai_package {

ExplorationPolicy::ExplorationPolicy(ExplorationConfig config) : config_(config), rng_state_(config.seed) {
    if (!std::isfinite(config_.epsilon) || config_.epsilon < 0.0 || config_.epsilon > 1.0) {
        throw std::invalid_argument("epsilonは0以上1以下の有限値である必要があります");
    }
    if (!std::isfinite(config_.ucb_c) || config_.ucb_c < 0.0) {
        throw std::invalid_argument("ucb_cは0以上の有限値である必要があります");
    }
}

double ExplorationPolicy::next_unit() {
    // splitmix64: 同じ種からは処理系に依らず同じ列が出る
    rng_state_ += 0x9E3779B97F4A7C15ULL;
    std::uint64_t z = rng_state_;
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    z ^= z >> 31;
    // 上位53bitを使い、[0, 1) の一様な実数にする
    return static_cast<double>(z >> 11) * (1.0 / 9007199254740992.0);
}

SelectionTrace ExplorationPolicy::select(const ExperienceStore& store, const PositionKey& key,
                                         const std::vector<std::string>& legal_actions) {
    // 空と重複を確認する（先頭の手は合法手に含まれるので選択手の検査も通る）
    if (legal_actions.empty()) {
        throw std::invalid_argument("合法手が空の局面では手を選べません");
    }
    validate_visit_input(legal_actions, legal_actions.front());

    const PositionStats* stats = store.find(key);
    const std::uint64_t position_visits = stats == nullptr ? 0 : stats->visit_count;

    SelectionTrace trace;
    trace.position_key = key.value();
    trace.learning_version = store.learning_version();
    trace.visit_count = position_visits;

    // 各候補の内訳を集める。未知の手は N=0、Q=0 として扱う
    std::size_t greedy = 0;
    for (std::size_t i = 0; i < legal_actions.size(); ++i) {
        CandidateTrace candidate;
        candidate.action = legal_actions[i];
        if (stats != nullptr) {
            const auto found = stats->actions.find(legal_actions[i]);
            if (found != stats->actions.end()) {
                candidate.visit_count = found->second.visit_count;
                candidate.q_value = found->second.q_value;
            }
        }
        candidate.uncertainty = 1.0 / std::sqrt(static_cast<double>(candidate.visit_count) + 1.0);
        if (config_.kind == ExplorationKind::ucb) {
            candidate.exploration_bonus =
                config_.ucb_c * std::sqrt(std::log(static_cast<double>(position_visits) + 1.0) /
                                          (static_cast<double>(candidate.visit_count) + 1.0));
        }
        trace.candidates.push_back(std::move(candidate));
        if (trace.candidates[i].q_value > trace.candidates[greedy].q_value) {
            greedy = i;
        }
    }

    std::size_t chosen = greedy;
    switch (config_.kind) {
    case ExplorationKind::exploit:
        break;
    case ExplorationKind::epsilon_greedy: {
        // 確率 epsilon で一様ランダムに選ぶ
        if (next_unit() < config_.epsilon) {
            chosen = static_cast<std::size_t>(next_unit() * static_cast<double>(legal_actions.size()));
            if (chosen >= legal_actions.size()) {
                chosen = legal_actions.size() - 1;
            }
        }
        break;
    }
    case ExplorationKind::ucb: {
        // Q + 探索項が最大の手（同点は先に並ぶ手）
        chosen = 0;
        double best = trace.candidates[0].q_value + trace.candidates[0].exploration_bonus;
        for (std::size_t i = 1; i < trace.candidates.size(); ++i) {
            const double score = trace.candidates[i].q_value + trace.candidates[i].exploration_bonus;
            if (score > best) {
                best = score;
                chosen = i;
            }
        }
        break;
    }
    }

    trace.selected_action = legal_actions[chosen];
    trace.selection_reason = chosen == greedy ? "exploit" : "explore";
    return trace;
}

} // namespace kadoka::shogi::ai_package
