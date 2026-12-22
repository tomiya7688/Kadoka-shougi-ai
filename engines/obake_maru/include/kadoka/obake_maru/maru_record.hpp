#pragma once

/* {"責務": "maru_record: まる由来の対局データを provenance 付きで TrainingRecord と拒否行動の sidecar に変換する", "依存": ["kadoka_shogi_runtime（TrainingRecord schema v1）", "obake_maru.hpp（設定・版・設定ハッシュ）"], "補足": "拒否された行動は canonical な行動列へ入れず、別の記録（MaruRejectedAction）として持つ"} */

#include "kadoka/obake_maru/obake_maru.hpp"
#include "kadoka/runtime/player_api.hpp"
#include "kadoka/runtime/training_record.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace kadoka::obake_maru {

/* {"責務": "MaruRejectedAction: Runtime が拒否したまるの提案を、canonical 履歴の外で記録する sidecar", "フィールド": {"game_id": "対局 ID（canonical ULID）", "ply": "提案された局面の手数", "proposed": "拒否された提案手", "retry_index": "同じ局面での再試行の番号（0始まり）", "model_id": "版（kAlgorithmVersion）", "config_hash": "設定のハッシュ"}, "補足": "TrainingRecord schema v1 には拒否の欄が無いため、別の記録にする"} */
struct MaruRejectedAction {
    std::string game_id{};
    std::uint64_t ply = 0;
    shogi::Move proposed{};
    std::uint32_t retry_index = 0;
    std::string model_id{};
    std::string config_hash{};
};

/* {"責務": "make_training_record: まるの1手を provenance 付きの TrainingRecord にする", "処理": ["1: source を（obake_maru, layer）にする", "2: provenance に版と設定ハッシュを入れる", "3: 受理された行動だけを observed_action にする"], "引数": {"game_id": "対局 ID", "ply": "手数", "layer": "由来の層（self_play・league・external のいずれか）", "config": "まるの設定", "accepted_action": "Runtime が受理した行動（拒否なら空）"}, "戻り値": {"record": "学習レコード"}, "副作用": "なし", "エラー": "なし（検証は serialize_training_record が行う）"} */
shogi::runtime::TrainingRecord make_training_record(const std::string& game_id, std::uint64_t ply,
                                                    std::string_view layer, const MaruConfig& config,
                                                    const std::optional<shogi::runtime::PlayerAction>& accepted_action);

/* {"責務": "make_rejected_action: Runtime が拒否したまるの提案を sidecar にする", "処理": ["1: 対局・手数・提案手・再試行番号を入れる", "2: 版と設定ハッシュを入れる"], "引数": {"game_id": "対局 ID", "ply": "手数", "proposed": "拒否された提案手", "retry_index": "再試行番号", "config": "まるの設定"}, "戻り値": {"rejected": "拒否記録"}, "副作用": "なし", "エラー": "なし"} */
MaruRejectedAction make_rejected_action(const std::string& game_id, std::uint64_t ply, const shogi::Move& proposed,
                                        std::uint32_t retry_index, const MaruConfig& config);

} // namespace kadoka::obake_maru
