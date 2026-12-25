#pragma once

/*
{
  "責務": "Median-Band Random 個体の Registry 登録と ai_league 対局ハーネスを提供する（Issue #354）",
  "依存": ["kadoka_shogi_median_band", "kadoka_shogi_runtime", "kadoka_shogi_best_manifest", "kadoka_shogi_league_scheduler"]
}
*/

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/median_band/median_band.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::shogi::median_band {

/*
{
  "責務": "make_median_band_participant: 設定から ParticipantRegistry に登録する競技個体を作る",
  "処理": [
    "family と model_id に registry_id_for の ID を入れ、種別 classical・層 raw にする",
    "深さ・1手の node 上限・全体の node 上限・K・中心・SAFE・seed を search_config_hash に入れる",
    "個体 ID を生成する"
  ],
  "引数": { "options": "個体の予算・帯・乱数の設定" },
  "戻り値": { "participant": "config hash と ID を設定した個体" },
  "副作用": "なし",
  "エラー": "なし",
  "補足": ["時間上限は time_control_config_hash に入る。総 node 上限は設定値のみを hash にする"]
}
*/
[[nodiscard]] best::Participant make_median_band_participant(const MedianBandOptions& options = {});

/*
{
  "責務": "register_median_band_participant: 個体を作って共通 ParticipantRegistry へ登録する",
  "引数": { "registry": "登録先の共通 Registry", "options": "個体の設定" },
  "戻り値": { "participant": "登録した個体" },
  "副作用": { "registry": "個体が追加される" },
  "エラー": { "std::invalid_argument": "同じ ID が登録済み、または個体が不正" }
}
*/
best::Participant register_median_band_participant(best::ParticipantRegistry& registry,
                                                   const MedianBandOptions& options = {});

/*
{
  "責務": "LeagueEntrant: 対局ハーネスへ渡す個体と、その Engine の組",
  "フィールド": { "participant": "Registry へ登録する個体", "engine": "対局に使う Engine（寿命は呼び出し側が保証する）" }
}
*/
struct LeagueEntrant {
    best::Participant participant{};
    Engine* engine{nullptr};
};

/*
{
  "責務": "LeagueGameLog: 1 局の記録を保持する",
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
  "責務": "LeagueRun: 対局ハーネスの結果を保持する",
  "フィールド": { "registry_text": "ParticipantRegistry の保存形式", "games": "対局ログ" }
}
*/
struct LeagueRun {
    std::string registry_text;
    std::vector<LeagueGameLog> games;
};

/*
{
  "責務": "run_median_band_league: 個体を ParticipantRegistry へ登録し、ai_league の計画どおりに headless 対局する",
  "処理": [
    "個体数と Engine を検証し、Registry へ登録する",
    "create_schedule で先後バランス済みの総当たりを作る",
    "各局を開始局面から run_headless_match で対局し、ログを作る"
  ],
  "引数": {
    "entrants": "個体と Engine（2 件以上）",
    "options": "対局計画の方式と seed",
    "limits": "共通の対局上限",
    "opening": "全局共通の開始局面"
  },
  "戻り値": { "run": "Registry の保存形式と対局ログ" },
  "副作用": { "Engine": "search が呼ばれる" },
  "エラー": { "std::invalid_argument": "個体が 2 件未満・Engine が空・個体が不正" }
}
*/
[[nodiscard]] LeagueRun run_median_band_league(const std::vector<LeagueEntrant>& entrants,
                                               const league::SchedulerOptions& options,
                                               const runtime::MatchLimits& limits, const Position& opening);

} /* namespace kadoka::shogi::median_band */
