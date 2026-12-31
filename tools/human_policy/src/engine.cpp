#include "kadoka/human_policy/engine.hpp"

#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <sstream>
#include <stdexcept>
#include <utility>

namespace kadoka::human_policy {
namespace {

/* {
  "責務": { "validate_config": "着手の設定を検査する" },
  "引数": { "config": "着手の設定" },
  "エラー": { "std::invalid_argument": "方式が未知、使う温度が不正、使う k が0の場合" }
} */
void validate_config(const HumanEngineConfig& config) {
    if (config.choice == MoveChoice::argmax)
        return;
    if (config.choice != MoveChoice::temperature && config.choice != MoveChoice::top_k)
        throw std::invalid_argument("unknown move choice");
    if (!std::isfinite(config.temperature) || config.temperature <= 0.0)
        throw std::invalid_argument("temperature must be finite and greater than 0");
    if (config.choice == MoveChoice::top_k && config.top_k == 0)
        throw std::invalid_argument("top_k must be 1 or more");
}

} // namespace

HumanPolicyEngine::HumanPolicyEngine(HumanPolicy policy, const HumanEngineConfig& config)
    : policy_(std::move(policy)), config_(config) {
    validate_config(config_);
    if (config_.choice == MoveChoice::argmax)
        selector_ = std::make_unique<move_selector::ArgmaxSelector>();
    else
        selector_ = std::make_unique<TemperatureSelector>(config_.temperature, config_.seed);
}

std::string HumanPolicyEngine::name() const {
    return "shougi_man_lv" + std::to_string(policy_.level() + 1);
}

shogi::SearchResult HumanPolicyEngine::search(const shogi::Position& position, const shogi::SearchLimits&) {
    auto scored = policy_.score(position);
    shogi::SearchResult result;
    result.nodes = scored.size();
    if (scored.empty()) {
        result.action = shogi::EngineAction::Resign;
        result.info = "no legal move";
        return result;
    }
    const auto probabilities = policy_.probabilities(position);
    std::vector<move_selector::ScoredMove> candidates = scored;
    if (config_.choice == MoveChoice::top_k && candidates.size() > config_.top_k) {
        // 上位k手の中でも学習した比率を保つ（一様抽選の TopKSelector は使わない）。
        std::stable_sort(candidates.begin(), candidates.end(),
                         [](const auto& a, const auto& b) { return a.score > b.score; });
        candidates.resize(config_.top_k);
    }
    result.best_move = selector_->select(candidates).value();
    result.depth = 1;

    const auto selected = shogi::move_to_usi(result.best_move);
    for (std::size_t i = 0; i < scored.size(); ++i) {
        if (shogi::move_to_usi(scored[i].move) == selected) {
            result.info = "dataset=" + policy_.dataset_version() + " probability=" + std::to_string(probabilities[i]);
            break;
        }
    }
    return result;
}

best::Participant make_human_policy_participant(const HumanPolicy& policy, const HumanEngineConfig& config) {
    validate_config(config);
    // 使わない項目は hash に入れない（同じ挙動の個体が別IDにならないようにする）。
    std::map<std::string, std::string> search{{"checkpoint", policy.serialize()}, {"choice", "argmax"}};
    if (config.choice != MoveChoice::argmax) {
        std::ostringstream temperature;
        temperature.precision(17);
        temperature << config.temperature;
        search["choice"] = config.choice == MoveChoice::top_k ? "top_k" : "temperature";
        search["temperature"] = temperature.str();
        search["seed"] = std::to_string(config.seed);
        if (config.choice == MoveChoice::top_k)
            search["top_k"] = std::to_string(config.top_k);
    }

    const auto level = std::to_string(policy.level() + 1);
    best::Participant participant;
    participant.kind = best::ParticipantKind::experimental;
    participant.family = "shougi_man";
    participant.layer = best::LayerType::raw;
    participant.model_id = "pure_human_move_policy_lv" + level + "_v1";
    participant.model_version = policy.dataset_version();
    participant.search_config_hash = best::compute_config_hash(search);
    participant.orchestrator_config_hash = best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = best::compute_config_hash({{"limit", "single_inference"}});
    participant.id = best::participant_id(participant);
    return participant;
}

} // namespace kadoka::human_policy
