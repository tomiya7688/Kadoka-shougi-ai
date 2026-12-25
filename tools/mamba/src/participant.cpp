#include "kadoka/mamba/participant.hpp"

#include <string>

namespace kadoka::mamba {

// {
//   責務: [make_mamba_participant: 翡翠山の秘水の設定から Registry 登録用の実験 AI 個体を作る],
//   処理: [1: 設定の妥当性を MambaModel の構築で確かめる] [2: 種別・層・family・model を設定する] [3: 設定 hash と ID を計算する],
//   引数: [config: 登録する MambaModel の設定],
//   戻り値: [participant: 設定 hash と ID を設定した個体],
//   副作用: [なし],
//   エラー: [invalid_argument: 設定が不正な時]
// }
kadoka::best::Participant make_mamba_participant(const MambaConfig& config) {
    // 設定が不正なら MambaModel の構築が invalid_argument を投げる
    const MambaModel model(config);
    const MambaConfig& checked = model.config();

    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::experimental;
    participant.family = kMambaFamilyId;
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = kMambaFamilyId;
    // 重みは固定シードの仮の値で、学習していない（#550）
    participant.model_version = "v0";
    participant.search_config_hash = kadoka::best::compute_config_hash({
        {"channels", std::to_string(checked.channels)},
        {"state_dim", std::to_string(checked.state_dim)},
        {"seed", std::to_string(checked.seed)},
        {"cp_scale", std::to_string(checked.cp_scale)},
    });
    // 探索は1回の順伝播で、探索ノードと時間制御の設定を持たない
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"limit", "single_forward"}});
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

} // namespace kadoka::mamba
