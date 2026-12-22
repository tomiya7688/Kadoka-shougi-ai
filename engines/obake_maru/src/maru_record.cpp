/* {"責務": "maru_record の実装。TrainingRecord と拒否 sidecar の組み立て", "依存": ["maru_record.hpp"]} */

#include "kadoka/obake_maru/maru_record.hpp"

namespace kadoka::obake_maru {

/* {"責務": "make_training_record の実装: 参加者・provenance・受理行動を組み立てる", "処理": ["1: 参加者を（obake_maru, layer）にする", "2: 版と設定ハッシュを provenance に入れる", "3: 受理行動を observed_action に入れる。教師（training_target）は空のまま"], "引数": {"game_id": "対局 ID", "ply": "手数", "layer": "由来の層", "config": "設定", "accepted_action": "受理行動（無ければ空）"}, "戻り値": {"record": "学習レコード"}, "副作用": "なし", "エラー": "なし"} */
shogi::runtime::TrainingRecord
make_training_record(const std::string& game_id, std::uint64_t ply, std::string_view layer, const MaruConfig& config,
                     const std::optional<shogi::runtime::PlayerAction>& accepted_action) {
    shogi::runtime::TrainingRecord record{};
    record.game_id = game_id;
    record.ply = ply;
    record.source = shogi::runtime::TrainingParticipant{"obake_maru", std::string(layer)};
    record.observed_action = accepted_action;
    record.provenance.model_id = std::string(kAlgorithmVersion);
    record.provenance.config_hash = config_hash(config);
    return record;
}

/* {"責務": "make_rejected_action の実装: 拒否記録を組み立てる", "処理": ["1: 入力と版・設定ハッシュを入れる"], "引数": {"game_id": "対局 ID", "ply": "手数", "proposed": "提案手", "retry_index": "再試行番号", "config": "設定"}, "戻り値": {"rejected": "拒否記録"}, "副作用": "なし", "エラー": "なし"} */
MaruRejectedAction make_rejected_action(const std::string& game_id, std::uint64_t ply, const shogi::Move& proposed,
                                        std::uint32_t retry_index, const MaruConfig& config) {
    MaruRejectedAction rejected{};
    rejected.game_id = game_id;
    rejected.ply = ply;
    rejected.proposed = proposed;
    rejected.retry_index = retry_index;
    rejected.model_id = std::string(kAlgorithmVersion);
    rejected.config_hash = config_hash(config);
    return rejected;
}

} // namespace kadoka::obake_maru
