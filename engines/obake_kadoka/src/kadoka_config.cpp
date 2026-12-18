#include "kadoka/obake_kadoka/kadoka_config.hpp"

#include <stdexcept>
#include <string>

namespace kadoka::shogi::obake_kadoka {

void validate_kadoka_config(const KadokaConfig& config) {
    // 確率は1万分率なので、10000 を超えると意味を持たない
    if (config.distraction_rate_per_10000 > 10000U || config.occlusion_miss_per_10000 > 10000U ||
        config.exploration_per_10000 > 10000U) {
        throw std::invalid_argument("確率は1万分率で 10000 以下にしてください");
    }
    if (config.candidate_limit == 0U) {
        throw std::invalid_argument("candidate_limit は1以上にしてください");
    }
    if (config.noise_amplitude < 0 || config.capture_weight < 0 || config.mobility_weight < 0 ||
        config.memory_weight < 0 || config.check_bonus < 0 || config.king_exposure_penalty < 0 ||
        config.uchifuzume_penalty < 0 || config.material_weight < 0 || config.king_guard_weight < 0) {
        throw std::invalid_argument("係数と振れ幅は0以上にしてください");
    }
}

std::vector<std::pair<std::string, std::string>> kadoka_provenance_entries(const KadokaConfig& config) {
    auto flag = [](bool value) { return std::string(value ? "1" : "0"); };
    return {
        {"engine_version", kKadokaVersion},
        {"seed", std::to_string(config.seed)},
        {"distraction_enabled", flag(config.distraction_enabled)},
        {"distraction_rate_per_10000", std::to_string(config.distraction_rate_per_10000)},
        {"presentation_enabled", flag(config.presentation_enabled)},
        {"episode_memory_enabled", flag(config.episode_memory_enabled)},
        {"occlusion_miss_per_10000", std::to_string(config.occlusion_miss_per_10000)},
        {"exploration_per_10000", std::to_string(config.exploration_per_10000)},
        {"exploration_budget", std::to_string(config.exploration_budget)},
        {"candidate_limit", std::to_string(config.candidate_limit)},
        {"check_awareness_enabled", flag(config.check_awareness_enabled)},
        {"check_bonus", std::to_string(config.check_bonus)},
        {"king_exposure_penalty", std::to_string(config.king_exposure_penalty)},
        {"uchifuzume_penalty", std::to_string(config.uchifuzume_penalty)},
        {"material_weight", std::to_string(config.material_weight)},
        {"king_guard_weight", std::to_string(config.king_guard_weight)},
    };
}

} // namespace kadoka::shogi::obake_kadoka
