#include "kadoka/obake_kadoka/kadoka_league_link.hpp"

#include "kadoka/dataset/dataset_transformer.hpp"
#include "kadoka/obake_kadoka/kadoka_random_baseline.hpp"

namespace kadoka::shogi::obake_kadoka {
namespace {

/* {
  "責務": { "headless_settings_hash": "headless 対局の固定条件（最大手数・試行上限・時計なし）の識別値を作る" },
  "処理": ["固定条件を文字列にして SHA-256 を取る"],
  "戻り値": { "hash": "小文字16進64桁" }
} */
std::string headless_settings_hash() {
    return dataset::sha256_hex("headless_match:max_plies=512,max_engine_attempts_per_turn=3,no_clock,no_search_limit");
}

/* {
  "責務": { "prefixed_hash": "Participant の設定 hash の表記（sha256: 接頭辞つき）を作る" },
  "引数": { "text": "ハッシュする正規化済みの文字列" },
  "戻り値": { "hash": "sha256:接頭辞と小文字16進64桁" }
} */
std::string prefixed_hash(const std::string& text) {
    return "sha256:" + dataset::sha256_hex(text);
}

} // namespace

std::string kadoka_config_hash(const KadokaConfig& config) {
    std::string text;
    for (const auto& [key, value] : kadoka_provenance_entries(config)) {
        text += key + "=" + value + ";";
    }
    return dataset::sha256_hex(text);
}

best::Participant make_kadoka_participant(const KadokaConfig& config) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::experimental;
    participant.family = "obake_kadoka";
    participant.layer = best::LayerType::raw;
    participant.model_id = "obake_kadoka";
    participant.model_version = kKadokaVersion;
    participant.search_config_hash = "sha256:" + kadoka_config_hash(config);
    participant.orchestrator_config_hash = "sha256:" + headless_settings_hash();
    participant.time_control_config_hash = prefixed_hash("no_clock");
    participant.id = best::participant_id(participant);
    return participant;
}

best::Participant make_random_baseline_participant() {
    best::Participant participant;
    participant.kind = best::ParticipantKind::classical;
    participant.family = "random_baseline";
    participant.layer = best::LayerType::raw;
    participant.model_id = "random_baseline";
    participant.model_version = "v1";
    participant.search_config_hash = prefixed_hash("random_baseline:legal_uniform");
    participant.orchestrator_config_hash = "sha256:" + headless_settings_hash();
    participant.time_control_config_hash = prefixed_hash("no_clock");
    participant.id = best::participant_id(participant);
    return participant;
}

dataset::DatasetMetadata make_kadoka_dataset_metadata(const KadokaConfig& config, std::string dataset_id,
                                                      std::string created_at) {
    dataset::DatasetMetadata metadata;
    metadata.dataset_id = std::move(dataset_id);
    metadata.source_type = "self_play";
    metadata.generator_model_id = "obake_kadoka";
    metadata.generator_model_version = kKadokaVersion;
    metadata.search_config_hash = kadoka_config_hash(config);
    metadata.created_at = std::move(created_at);
    metadata.license = "project-internal";
    metadata.role = dataset::DatasetRole::training;
    return metadata;
}

} // namespace kadoka::shogi::obake_kadoka
