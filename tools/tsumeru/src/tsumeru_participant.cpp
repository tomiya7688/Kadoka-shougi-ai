#include "kadoka/tsumeru/tsumeru_participant.hpp"

#include "kadoka/dataset/dataset_transformer.hpp"

#include <stdexcept>
#include <string>
#include <vector>

namespace kadoka::tsumeru {

/* {
  "責務": { "make_tsumeru_participant": "つめるやつの設定から、共通 Registry に登録する個体を作る" },
  "処理": [
    "設定を正規化した文字列を作り、SHA-256 の接頭辞つきハッシュにする",
    "種別 experimental、系統 tsumeru、層 raw、モデル tsumeru（版 tsumeru-v1）として個体を組み立てる",
    "個体の検査（validate_participant）が空でなければ失敗する"
  ],
  "引数": { "config": "つめるやつの設定" },
  "戻り値": { "participant": "登録できる個体" },
  "副作用": "なし",
  "エラー": { "std::invalid_argument": "個体の検査に失敗した" }
} */
best::Participant make_tsumeru_participant(const TsumeruEngineConfig& config) {
    // 設定の正規化された文字列（順序と書式を固定する）
    const std::string settings = "version=" + config.version + ";seed=" + std::to_string(config.seed) +
                                 ";mate_moves=" + std::to_string(config.mate_moves) +
                                 ";node_limit=" + std::to_string(config.node_limit) +
                                 ";proof_node_limit=" + std::to_string(config.proof_budget.node_limit);
    best::Participant participant;
    participant.kind = best::ParticipantKind::experimental;
    participant.family = "tsumeru";
    participant.layer = best::LayerType::raw;
    participant.model_id = "tsumeru";
    participant.model_version = config.version;
    participant.search_config_hash = "sha256:" + dataset::sha256_hex(settings);
    // 単一の探索のため、統合（orchestrator）と時間管理の設定は固定の名前のハッシュにする
    participant.orchestrator_config_hash = "sha256:" + dataset::sha256_hex("orchestrator=none");
    participant.time_control_config_hash = "sha256:" + dataset::sha256_hex("time_control=node_and_movetime");
    participant.id = best::participant_id(participant);
    const std::vector<std::string> errors = best::validate_participant(participant);
    if (!errors.empty()) {
        throw std::invalid_argument("tsumeru participant is invalid: " + errors.front());
    }
    return participant;
}

} // namespace kadoka::tsumeru
