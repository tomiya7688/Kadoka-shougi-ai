#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/league_database_go/league_database_go.hpp"
#include "kadoka/relabel/relabeler.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace kadoka::shogi::league_db_go {

/*
{
  "責務": { "make_league_database_go_participant": "構成要素・重み・snapshot から ParticipantRegistry に登録する個体を作る" },
  "処理": [
    "family と model_id に構成要素の名前を入れ、種別 classical・層 raw にする",
    "構成要素・固定方法・重み・snapshot の checksum と ID を search_config_hash に入れる",
    "orchestrator と時間設定の hash を作り、個体 ID を生成する"
  ],
  "引数": {
    "config": "構成要素と重み",
    "snapshot": "個体が参照する snapshot。snapshot_id を identity に含める"
  },
  "戻り値": { "participant": "設定と ID を入れた個体" }
}
*/
[[nodiscard]] best::Participant make_league_database_go_participant(const LeagueDatabaseGoConfig& config,
                                                                    const LeagueDBSnapshot& snapshot);

/*
{
  "責務": { "register_league_database_go_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": {
    "registry": "登録先の共通 Registry",
    "config": "構成要素と重み",
    "snapshot": "参照する snapshot"
  },
  "戻り値": { "participant": "登録した個体" },
  "副作用": { "registry": "個体が追加される" },
  "エラー": { "std::invalid_argument": "同じ ID が登録済み、または個体が不正" }
}
*/
best::Participant register_league_database_go_participant(best::ParticipantRegistry& registry,
                                                          const LeagueDatabaseGoConfig& config,
                                                          const LeagueDBSnapshot& snapshot);

/*
{
  "責務": { "LeagueEntrant": "対局ハーネスへ渡す個体と、その Engine の組" },
  "フィールド": {
    "participant": "Registry へ登録する個体",
    "engine": "対局に使う Engine（寿命は呼び出し側が保証する）"
  }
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

/*
{
  "責務": { "run_league_database_go_league": "個体を ParticipantRegistry へ登録し、ai_league の計画どおりに headless 対局する" },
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
  "副作用": { "Engine": "search と decide が呼ばれる" },
  "エラー": { "std::invalid_argument": "個体が 2 件未満・Engine が空" }
}
*/
[[nodiscard]] LeagueRun run_league_database_go_league(const std::vector<LeagueEntrant>& entrants,
                                                      const league::SchedulerOptions& options,
                                                      const runtime::MatchLimits& limits, const Position& opening);

/*
{
  "責務": { "reanalysis_entries_from_relabel": "relabeler の再評価記録を snapshot へ取り込む形にする" },
  "処理": ["成功して指し手を返した評価だけを、最善手・評価値・深さ・ノード数・評価個体の組にする"],
  "引数": {
    "record": "再評価の記録",
    "timestamp": "再評価した時刻（記録は時刻を持たないため呼び出し側が渡す）",
    "game_id": "局面の元の対局 ID。0 は不明"
  },
  "戻り値": { "entries": "SnapshotBuildOptions::reanalysis へ渡す列" }
}
*/
[[nodiscard]] std::vector<ReanalysisEntry> reanalysis_entries_from_relabel(const relabel::RelabelRecord& record,
                                                                           std::int64_t timestamp,
                                                                           std::uint64_t game_id = 0);

} // namespace kadoka::shogi::league_db_go
