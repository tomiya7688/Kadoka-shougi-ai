#pragma once

/* {"責務": "maru_record: まる由来の対局データを provenance 付きで TrainingRecord と拒否行動の sidecar に変換する", "依存": ["kadoka_shogi_runtime（TrainingRecord schema v1）", "obake_maru.hpp（設定・版・設定ハッシュ）"], "補足": "拒否された行動は canonical な行動列へ入れず、別の記録（MaruRejectedAction）として持つ"} */

#include "kadoka/obake_maru/obake_maru.hpp"
#include "kadoka/runtime/game_outcome.hpp"
#include "kadoka/runtime/player_api.hpp"
#include "kadoka/runtime/training_record.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::obake_maru {

/* {"責務": "kRejectedActionSchema: 拒否 sidecar の JSON の schema 名と版", "補足": "版が違う行は読まない（kadoka.obake_maru.rejected_action の version 1）"} */
inline constexpr std::string_view kRejectedActionSchema = "kadoka.obake_maru.rejected_action";
inline constexpr int kRejectedActionVersion = 1;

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

/* {"責務": "serialize_rejected_action: 拒否 sidecar を1行の JSON にする", "処理": ["1: schema と version を先頭に置く", "2: 提案手を USI 文字列にする（違法手も表せる形式）", "3: 文字列は JSON の規則どおりにエスケープする"], "引数": {"rejected": "拒否記録"}, "戻り値": {"json": "1行の JSON 文字列（改行を含まない）"}, "副作用": "なし", "エラー": "提案手の升が盤外なら std::invalid_argument"} */
std::string serialize_rejected_action(const MaruRejectedAction& rejected);

/* {"責務": "deserialize_rejected_action: 1行の JSON から拒否 sidecar を復元する", "処理": ["1: 構文と上限を kadoka::shogi::json で検査する", "2: schema と version を確かめる", "3: 各欄の型を確かめ、提案手を USI から復元する"], "引数": {"json": "serialize_rejected_action の出力"}, "戻り値": {"rejected": "復元した拒否記録"}, "副作用": "なし", "エラー": "構文違反は json::ParseError、schema・型・欄の違反は std::invalid_argument"} */
MaruRejectedAction deserialize_rejected_action(std::string_view json);

/* {"責務": "append_rejected_actions_jsonl: 拒否 sidecar を JSONL ファイルの末尾へ追記する（1行1件）", "処理": ["1: ファイルを追記モードで開く", "2: 各記録を1行ずつ書く", "3: 閉じる前に書き込みの失敗を確かめる"], "引数": {"path": "追記先のファイル", "rejected": "追記する拒否記録の列"}, "戻り値": {}, "副作用": "ファイルを作成または追記する", "エラー": "開けない・書けない時は std::runtime_error"} */
void append_rejected_actions_jsonl(const std::string& path, std::span<const MaruRejectedAction> rejected);

/* {"責務": "load_rejected_actions_jsonl: JSONL ファイルから拒否 sidecar の列を読む", "処理": ["1: ファイルが無ければ空の列を返す", "2: 空行を飛ばし、各行を deserialize_rejected_action で復元する", "3: 行の順序を保つ"], "引数": {"path": "読む JSONL ファイル"}, "戻り値": {"rejected": "復元した拒否記録の列"}, "副作用": "なし", "エラー": "読めない時は std::runtime_error、行の不正は deserialize_rejected_action と同じ"} */
std::vector<MaruRejectedAction> load_rejected_actions_jsonl(const std::string& path);

/* {"責務": "character_event_from_outcome: 対局の結果から、まるの表示用の勝ち・負けの出来事を作る。presentation 側の hook であり、decision には使わない", "処理": ["1: 勝者がまるなら Win を返す", "2: 敗者がまるなら Loss を返す", "3: どちらでもなければ（引き分け・未終局・投了前など）空を返す"], "引数": {"outcome": "対局の結果", "maru_color": "まるの手番の色"}, "戻り値": {"event": "勝ち・負けの時だけ値を持つ"}, "副作用": "なし", "エラー": "なし", "補足": "駒損失（OwnPieceTaken）は own_piece_taken_event で判定する。未終局（Unresolved）は勝者も敗者も無いので空になる"} */
std::optional<CharacterEvent> character_event_from_outcome(const shogi::runtime::GameOutcome& outcome,
                                                           Color maru_color);

} // namespace kadoka::obake_maru
