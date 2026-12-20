#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/random_forest/random_forest_engine.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::random_forest {

// Registry 上の識別子。Issue #477 の Registry ID として固定する。
inline constexpr std::string_view kRandomForestRegistryId = "pure_random_forest";

// {
//   責務: [make_random_forest_participant: Registry に登録する pure_random_forest の競技個体を作る],
//   処理: [
//     1: family・層・種別・モデル参照を設定する
//     2: 学習と予算の設定から search_config_hash を作る
//     3: orchestrator と時間設定の hash を作り、個体 ID を生成する
//   ],
//   引数: [config: 個体の学習と予算の設定],
//   戻り値: [participant: 設定 hash と ID を設定した個体],
//   副作用: [なし],
//   エラー: [なし]
// }
[[nodiscard]] best::Participant make_random_forest_participant(const RandomForestConfig& config = {});

// {
//   責務: [register_random_forest_participant: 個体を作って共通 ParticipantRegistry へ登録する],
//   引数: [registry: 登録先の共通 Registry] [config: 個体の設定],
//   戻り値: [participant: 登録した個体],
//   副作用: [registry に個体が追加される],
//   エラー: [同じ ID が登録済み、または個体が不正なら std::invalid_argument]
// }
best::Participant register_random_forest_participant(best::ParticipantRegistry& registry,
                                                     const RandomForestConfig& config = {});

/*
{
  "責務": { "LeagueEntrant": "対局ハーネスへ渡す個体と、その Engine の組" },
  "フィールド": { "participant": "Registry へ登録する個体", "engine": "対局に使う Engine（寿命は呼び出し側が保証する）" }
}
*/
struct LeagueEntrant {
    best::Participant participant{};
    Engine* engine{nullptr};
};

/*
{
  "責務": { "LeagueGameLog": "1 局の記録を保持する" },
  "フィールド": {
    "match_id": "対局 ID",
    "black_id": "先手の個体 ID",
    "white_id": "後手の個体 ID",
    "seed": "対局の seed",
    "result": "結果名（black_win・white_win・draw など）",
    "plies": "指した手数",
    "black_illegal": "先手の不正出力の回数",
    "white_illegal": "後手の不正出力の回数"
  }
}
*/
struct LeagueGameLog {
    std::string match_id;
    std::string black_id;
    std::string white_id;
    std::uint64_t seed{0};
    std::string result;
    std::size_t plies{0};
    std::uint32_t black_illegal{0};
    std::uint32_t white_illegal{0};
};

/*
{
  "責務": { "LeagueRun": "対局ハーネスの結果を保持する" },
  "フィールド": { "registry_text": "ParticipantRegistry の保存形式", "games": "対局ログ" }
}
*/
struct LeagueRun {
    std::string registry_text;
    std::vector<LeagueGameLog> games;
};

// {
//   責務: [run_random_forest_league: 個体を ParticipantRegistry へ登録し、ai_league の計画どおりに headless 対局する],
//   処理: [
//     1: 個体数と Engine を検証し、Registry へ登録する
//     2: create_schedule で先後バランス済みの総当たりを作る
//     3: 各局を開始局面から run_headless_match で対局し、ログを作る
//   ],
//   引数: [entrants: 個体と Engine（2 件以上）] [options: 対局計画の方式と seed] [limits: 共通の対局上限] [opening: 全局共通の開始局面],
//   戻り値: [run: Registry の保存形式と対局ログ],
//   副作用: [Engine の search が呼ばれる],
//   エラー: [個体が 2 件未満、Engine が空、個体が不正なら std::invalid_argument]
// }
[[nodiscard]] LeagueRun run_random_forest_league(const std::vector<LeagueEntrant>& entrants,
                                                 const league::SchedulerOptions& options,
                                                 const runtime::MatchLimits& limits, const Position& opening);

} // namespace kadoka::shogi::random_forest
