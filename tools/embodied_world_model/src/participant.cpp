#include "kadoka/embodied/participant.hpp"

#include <cstdio>
#include <stdexcept>
#include <string>

namespace kadoka::embodied {

namespace {

// {
//   責務: [format_double: 倍精度値を往復誤差なしの文字列にする]
//   引数: [value: 変換する値]
//   戻り値: [%.17g の文字列]
//   処理: [1: 17桁の有効数字で書式化する]
// }
std::string format_double(double value) {
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%.17g", value);
    return std::string(buffer);
}

} // namespace

// {
//   責務: [embodied_config_map: ModelConfig の再現に必要な項目を hash 計算用の正規化 map にする]
//   引数: [config: モデルの設定]
//   戻り値: [キーと値の文字列 map]
//   処理: [1: 寸法・学習率・seed・profile の上限を文字列にして map へ入れる]
// }
std::map<std::string, std::string> embodied_config_map(const ModelConfig& config) {
    return {
        {"observation_dim", std::to_string(config.observation_dim)},
        {"action_count", std::to_string(config.action_count)},
        {"learning_rate", format_double(config.learning_rate)},
        {"seed", std::to_string(config.seed)},
        {"profile_name", config.profile.name},
        {"latent_dim", std::to_string(config.profile.latent_dim)},
        {"max_rollout", std::to_string(config.profile.max_rollout)},
        {"max_batch", std::to_string(config.profile.max_batch)},
        {"ensemble_size", std::to_string(config.profile.ensemble_size)},
        {"top_k_actions", std::to_string(config.profile.top_k_actions)},
    };
}

// {
//   責務: [make_embodied_participant: 危ない筋肉のモデル設定と spec から検証済みの競技個体を作る]
//   引数: [config: モデルの設定] [spec: モデル外から決める項目]
//   戻り値: [id 付きの競技個体]
//   処理: [1: 寸法を検査する 2: 固定の model_id と experimental を設定する 3: 設定 hash を search_config_hash にする 4: participant_id で id を作る]
// }
best::Participant make_embodied_participant(const ModelConfig& config, const EmbodiedParticipantSpec& spec) {
    if (config.observation_dim == 0 || config.action_count == 0)
        throw std::invalid_argument("observation_dim and action_count must be positive");
    best::Participant participant;
    participant.kind = best::ParticipantKind::experimental;
    participant.family = spec.family;
    participant.layer = spec.layer;
    // 固定の model_id。学習済み重みの版は model_version で区別する（v1 の識別子）
    participant.model_id = "embodied_world_model_v1";
    participant.model_version = spec.model_version;
    participant.search_config_hash = best::compute_config_hash(embodied_config_map(config));
    participant.orchestrator_config_hash = spec.orchestrator_config_hash;
    participant.time_control_config_hash = spec.time_control_config_hash;
    participant.id = best::participant_id(participant);
    return participant;
}

} // namespace kadoka::embodied
