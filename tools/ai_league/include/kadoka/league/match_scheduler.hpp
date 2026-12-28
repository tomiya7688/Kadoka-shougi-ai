#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/league/league_config.hpp"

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
//   責務: [SchedulerOptions: 対局カード生成方式、再現用seed、リーグ規則を保持する]
// }
struct SchedulerOptions {
    ScheduleMode mode = ScheduleMode::round_robin;
    std::uint64_t seed = 0;
    std::optional<LeagueConfig> league{};
};

// {
//   責務: [MatchConfig: 1局の両参加者、先後、個別時間設定、再現用seed、リーグ規則を保持する]
// }
struct MatchConfig {
    std::string match_id;
    best::ParticipantId black;
    best::ParticipantId white;
    std::string black_time_control_config_hash;
    std::string white_time_control_config_hash;
    std::uint64_t seed = 0;
    std::optional<LeagueConfig> league{};
};

// {
//   "責務": {"LeagueMatchLog": "1局の結果と、使った規則の記録を組にする"},
//   "フィールド": {"result": "対局結果", "match_rules": "実効値の正規化文字列", "match_rules_hash": "その識別子"}
// }
struct LeagueMatchLog {
    shogi::runtime::MatchResult result{};
    std::string match_rules{};
    std::string match_rules_hash{};
};

// {
//   "責務": {"run_league_match": "対局設定のリーグ規則で1局を実行する"},
//   "処理": ["1: 規則から対局上限を作る", "2: 実効値と識別子を記録する", "3: 探索予算と停止要求を足して runtime で対局する"],
//   "引数": {
//     "match": "league を持つ対局設定", "black": "先手の Engine", "white": "後手の Engine", "position": "開始局面",
//     "black_search": "先手の探索予算", "white_search": "後手の探索予算", "cancel_requested": "管理上の停止要求"
//   },
//   "戻り値": {"log": "結果と規則の記録"},
//   "副作用": ["Engine を呼び出す"],
//   "エラー": {"std::invalid_argument": "match に league が無い時"}
// }
[[nodiscard]] LeagueMatchLog run_league_match(const MatchConfig& match, shogi::Engine& black, shogi::Engine& white,
                                              const shogi::Position& position,
                                              const shogi::SearchLimits& black_search = {},
                                              const shogi::SearchLimits& white_search = {},
                                              std::function<bool()> cancel_requested = {});

// {
//   責務: [create_schedule: Registryから先後バランス済みの総当たり対局カードを生成する]
//   引数: [registry: 対局候補の参加者Registry] [options: 方式とseed]
//   戻り値: [各組合せを先後入替えで含む決定論的な対局設定一覧]
// }
[[nodiscard]] std::vector<MatchConfig> create_schedule(const best::ParticipantRegistry& registry,
                                                       const SchedulerOptions& options);

} // namespace kadoka::league
