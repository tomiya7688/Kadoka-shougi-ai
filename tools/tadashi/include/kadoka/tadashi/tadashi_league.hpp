#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::shogi::tadashi {

/*
{
  "責務": { "TadashiLeagueEntrant": "対局ハーネスへ渡す個体と、その Engine の組" },
  "フィールド": {
    "participant": "Registry へ登録する個体",
    "engine": "対局に使う Engine（寿命は呼び出し側が保証する）"
  }
}
*/
struct TadashiLeagueEntrant {
    best::Participant participant{};
    Engine* engine{nullptr};
};

/*
{
  "責務": { "TadashiLeagueGame": "1局の記録を保持する。違法出力は個体ごとに数える（raw proposal の監査用）" },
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
struct TadashiLeagueGame {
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
  "責務": { "TadashiLeagueRun": "League 実行の結果（Registry の保存形式と対局ログ）を保持する" },
  "フィールド": { "registry_text": "Registry の保存形式", "games": "対局ログの列" }
}
*/
struct TadashiLeagueRun {
    std::string registry_text;
    std::vector<TadashiLeagueGame> games;
};

/*
{
  "責務": { "run_tadashi_league": "個体を Registry へ登録し、ai_league の計画どおりに headless 対局する" },
  "処理": [
    "個体数と Engine を検証して Registry へ登録する",
    "create_schedule で先後バランス済みの対局計画を作る",
    "各局を開始局面から run_headless_match で指し、不正出力の数を記録する"
  ],
  "引数": {
    "entrants": "個体と Engine の組（2体以上）",
    "options": "対局計画の方式と seed",
    "limits": "共通の対局上限",
    "opening": "全局共通の開始局面"
  },
  "戻り値": { "run": "Registry の保存形式と対局ログ" },
  "エラー": { "std::invalid_argument": "個体が2体未満、または Engine が null" }
}
*/
[[nodiscard]] TadashiLeagueRun run_tadashi_league(const std::vector<TadashiLeagueEntrant>& entrants,
                                                  const league::SchedulerOptions& options,
                                                  const runtime::MatchLimits& limits, const Position& opening);

} // namespace kadoka::shogi::tadashi
