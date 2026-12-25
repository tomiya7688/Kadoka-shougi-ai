#pragma once

#include "kadoka/best/participant_registry.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace kadoka::league {

// {
//   責務: [ScheduleMode: 全組合せの順序を固定またはseed付きで無作為化する]
// }
enum class ScheduleMode { round_robin, random };

// {
//   責務: [MatchLimitPolicy: リーグ全体で共通の管理上の対局上限（手数・再試行・実行時間・500手規則）を保持する]
//   フィールド: [max_plies: 管理上の手数上限。空は無制限、0は対局を開始しない（#548）]
//   フィールド: [max_engine_attempts_per_turn: 1手番の探索回数上限。空は無制限、0は直ちに停止（#548）]
//   フィールド: [admin_time_limit_ms: 管理上の実行時間（ミリ秒）。空は無制限、0は手番を始めない。公式時計とは独立（#548）]
//   フィールド: [jsa500_moves_rule: JSA500手規則の有効・無効。手数上限の有無とは独立（#548）]
//   補足: [既定値は公式リーグの規定（上限は無制限、500手規則は有効）。データ生成とbenchmarkは benchmark_match_limit_policy 等で明示する]
//   補足: [個別の参加者（AI）はこの値を上書きできない（#548）]
// }
struct MatchLimitPolicy {
    std::optional<std::uint32_t> max_plies{};
    std::optional<std::uint32_t> max_engine_attempts_per_turn{};
    std::optional<std::uint64_t> admin_time_limit_ms{};
    bool jsa500_moves_rule{true};
};

// {
//   責務: [official_match_limit_policy: 公式リーグの管理上の上限を返す（手数・再試行・実行時間は無制限、500手規則は有効）]
//   戻り値: [公式リーグ既定のMatchLimitPolicy（#548）]
//   補足: [無制限を既定にするのは、長期戦のAIを管理上の上限で打ち切って評価を歪めないため（#548）]
// }
[[nodiscard]] MatchLimitPolicy official_match_limit_policy();

// {
//   責務: [benchmark_match_limit_policy: 従来の安全上限を明示したbenchmark用の方針を返す]
//   戻り値: [手数512、1手番3回、実行時間無制限、500手規則有効のMatchLimitPolicy（#548）]
//   補足: [runtime の従来の既定値と同じ有限値を明示し、既存の benchmark 安全設定との互換を保つ（#548）]
// }
[[nodiscard]] MatchLimitPolicy benchmark_match_limit_policy();

// {
//   責務: [describe_match_limit_policy: 管理上の上限を保存できる正規化文字列にする]
//   処理: [1: 空の上限は unlimited、有限値は整数で書く（実行時間はミリ秒）] [2: 500手規則は enabled または disabled で書く]
//   引数: [policy: 記録する管理上の上限]
//   戻り値: [schema league_match_limit_policy.v1 を含む JSON 風の正規化文字列]
//   補足: [同じ実効値からは常に同じ文字列になる。0 は unlimited と区別して書く（#548）]
// }
[[nodiscard]] std::string describe_match_limit_policy(const MatchLimitPolicy& policy);

// {
//   責務: [match_limit_policy_hash: 正規化文字列から管理上の上限の識別子を作る]
//   処理: [1: describe_match_limit_policy の結果をFNV-1a 64bitで畳み込む] [2: fnv1a64:と16桁の16進数で返す]
//   引数: [policy: 識別子を作る管理上の上限]
//   戻り値: [fnv1a64:<16桁の16進数>]
//   補足: [識別のための値であり、暗号学的な改ざん検出ではない（#548）]
// }
[[nodiscard]] std::string match_limit_policy_hash(const MatchLimitPolicy& policy);

// {
//   責務: [SchedulerOptions: 対局カード生成方式、再現用seed、リーグ共通の管理上の上限を保持する]
// }
struct SchedulerOptions {
    ScheduleMode mode = ScheduleMode::round_robin;
    std::uint64_t seed = 0;
    // リーグ共通の上限。既定は公式リーグの規定（#548）
    MatchLimitPolicy limits{official_match_limit_policy()};
};

// {
//   責務: [MatchConfig: 1局の両参加者、先後、個別時間設定、再現用seed、リーグ共通の管理上の上限の記録を保持する]
//   フィールド: [limit_policy_text: 対局に使った管理上の上限の正規化文字列（#548）] [limit_policy_hash: その識別子（#548）]
// }
struct MatchConfig {
    std::string match_id;
    best::ParticipantId black;
    best::ParticipantId white;
    std::string black_time_control_config_hash;
    std::string white_time_control_config_hash;
    std::uint64_t seed = 0;
    std::string limit_policy_text;
    std::string limit_policy_hash;
};

// {
//   責務: [create_schedule: Registryから先後バランス済みの総当たり対局カードを生成する]
//   引数: [registry: 対局候補の参加者Registry] [options: 方式とseed]
//   戻り値: [各組合せを先後入替えで含む決定論的な対局設定一覧]
// }
[[nodiscard]] std::vector<MatchConfig> create_schedule(const best::ParticipantRegistry& registry,
                                                       const SchedulerOptions& options);

} // namespace kadoka::league
