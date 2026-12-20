#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/last_maiden/last_maiden_engine.hpp"
#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::shogi::last_maiden {

/*
{
  "責務": { "make_last_maiden_participant": "設定と頻度表から ParticipantRegistry に登録する競技個体を作る" },
  "処理": [
    "family と model_id に Registry ID を入れ、種別 classical・層 raw にする",
    "seed・preset・再解析の深さ・ノード上限・平滑化・閾値を search_config_hash に入れる",
    "頻度表の指紋を入れ、割当データが変わると個体 ID が変わるようにする",
    "orchestrator と時間設定の hash を作り、個体 ID を生成する"
  ],
  "引数": { "options": "設定", "table": "割当データの頻度表" },
  "戻り値": { "participant": "hash と ID を設定した個体" },
  "補足": ["学習はしないため classical・raw とする（#350、#488 と同じ判断）"]
}
*/
[[nodiscard]] best::Participant make_last_maiden_participant(const LastMaidenOptions& options,
                                                             const FrequencyTable& table);

/*
{
  "責務": { "register_last_maiden_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": { "registry": "登録先", "options": "設定", "table": "割当データの頻度表" },
  "戻り値": { "participant": "登録した個体" },
  "副作用": { "registry": "個体が追加される" },
  "エラー": { "std::invalid_argument": "同じ ID が登録済み、または個体が不正" }
}
*/
best::Participant register_last_maiden_participant(best::ParticipantRegistry& registry,
                                                   const LastMaidenOptions& options, const FrequencyTable& table);

/*
{
  "責務": { "LeagueEntrant": "対局ハーネスへ渡す個体と Engine の組" },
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
    "result": "結果名",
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
  "責務": { "run_last_maiden_league": "個体を登録し、ai_league の計画どおりに headless 対局する" },
  "処理": [
    "個体数と Engine を検証し、Registry へ登録する",
    "create_schedule で総当たりを作り、各局を開始局面から run_headless_match で対局する",
    "各局の結果と不正出力をログにする"
  ],
  "引数": {
    "entrants": "個体と Engine（2 件以上）",
    "options": "対局計画の方式と seed",
    "limits": "共通の対局上限",
    "opening": "全局共通の開始局面"
  },
  "戻り値": { "run": "Registry の保存形式と対局ログ" },
  "副作用": { "Engine": "search が呼ばれる" },
  "エラー": { "std::invalid_argument": "個体が2件未満、Engine が空、または個体が不正" }
}
*/
[[nodiscard]] LeagueRun run_last_maiden_league(const std::vector<LeagueEntrant>& entrants,
                                               const league::SchedulerOptions& options,
                                               const runtime::MatchLimits& limits, const Position& opening);

} // namespace kadoka::shogi::last_maiden
