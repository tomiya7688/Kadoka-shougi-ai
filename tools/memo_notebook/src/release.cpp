#include "kadoka/memo/release.hpp"

#include "kadoka/dataset/dataset_transformer.hpp"

#include <stdexcept>

namespace kadoka::memo {

ChampionSlot::ChampionSlot(best::ArtifactReference model, MemoPolicy policy) {
    versions_.emplace_back(std::move(model), std::move(policy));
}

bool ChampionSlot::promote(const best::GateInput& input, MemoPolicy policy) {
    if (input.champion.model.id != model().id || input.champion.model.version != model().version)
        throw std::invalid_argument("gate champion does not match the current champion");
    const auto evaluation = best::evaluate_champion_gate(input);
    if (!evaluation.decision)
        throw std::invalid_argument("invalid champion gate input");
    if (evaluation.decision->decision != best::GateDecisionKind::promote)
        return false;
    versions_.emplace_back(input.candidate.model, std::move(policy));
    return true;
}

bool ChampionSlot::rollback() noexcept {
    if (versions_.size() < 2)
        return false;
    versions_.pop_back();
    return true;
}

model_registry::ModelManifest make_package_manifest(const best::ArtifactReference& model, const MemoPolicy& policy,
                                                    const std::string& license) {
    model_registry::ModelManifest manifest;
    manifest.model_id = model.id;
    manifest.model_version = model.version;
    manifest.model_type = "policy_table";
    manifest.artifact_format = "kadoka.memo_policy";
    manifest.artifact_sha256 = dataset::sha256_hex(policy.serialize());
    manifest.source_kind = "user_trained";
    manifest.source_reference = "kadoka.memo_notebook";
    manifest.license = license;
    manifest.runtime_id = "kadoka_shogi_runtime";
    manifest.min_memory_mb = 64; // 仮の値 (#441)
    model_registry::validate_manifest(manifest);
    return manifest;
}

best::Participant make_participant(const best::ArtifactReference& model, const MemoPolicy& policy) {
    best::Participant participant;
    participant.kind = best::ParticipantKind::experimental;
    participant.family = "memo_notebook";
    participant.layer = best::LayerType::raw;
    participant.model_id = model.id;
    participant.model_version = model.version;
    participant.search_config_hash = "sha256:" + dataset::sha256_hex(policy.serialize());
    participant.orchestrator_config_hash = "sha256:" + dataset::sha256_hex("memo_notebook.orchestrator.none");
    participant.time_control_config_hash = "sha256:" + dataset::sha256_hex("memo_notebook.time.one_ply");
    participant.id = best::participant_id(participant);
    return participant;
}

} // namespace kadoka::memo
