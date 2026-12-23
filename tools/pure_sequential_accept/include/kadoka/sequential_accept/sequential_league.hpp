#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/runtime/headless_match.hpp"
#include "kadoka/sequential_accept/sequential_accept.hpp"
#include "kadoka/sequential_accept/sequential_engine.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::shogi::sequential_accept {

/*
{
  "責務": { "make_sequential_participant": "設定から ParticipantRegistry に登録する競技個体を作る" },
  "処理": [
    "family と model_id に Registry ID を入れ、種別 classical・層 raw にする",
    "順序・閾値・周回・質問数の上限を search_config_hash に入れる",
    "orchestrator と時間設定の hash を作り、個体 ID を生成する"
  ],
  "引数": { "config": "個体の順序・閾値・上限の設定" },
  "戻り値": { "participant": "config hash と ID を設定した個体" },
  "補足": ["学習を持たないため classical とする（#322 の純粋基準）"]
}
*/
[[nodiscard]] best::Participant make_sequential_participant(const SequentialConfig& config = {});

/*
{
  "責務": { "register_sequential_participant": "個体を作って共通 ParticipantRegistry へ登録する" },
  "引数": { "registry": "登録先の共通 Registry", "config": "個体の設定" },
  "戻り値": { "participant": "登録した個体" },
  "副作用": { "registry": "個体が追加される" },
  "エラー": { "std::invalid_argument": "同じ ID が登録済み、または個体が不正" }
}
*/
best::Participant register_sequential_participant(best::ParticipantRegistry& registry,
                                                  const SequentialConfig& config = {});

/*
{
  "責務": { "SequentialLeagueEntrant": "対局ハーネスへ渡す個体と、その Engine の組" },
  "フィールド": { "participant": "Registry へ登録する個体", "engine": "対局に使う Engine（寿命は呼び出し側が保証する）" }
}
*/
struct SequentialLeagueEntrant {
    best::Participant participant{};
    Engine* engine{nullptr};
};

/*
{
  "責務": { "SequentialLeagueGameLog": "1 局の記録を保持する" },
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
struct SequentialLeagueGameLog {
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
  "責務": { "SequentialLeagueRun": "対局の保存形式と全局の記録をまとめる" },
  "フィールド": {
    "registry_text": "Registry の保存形式",
    "games": "対局ごとの記録"
  }
}
*/
struct SequentialLeagueRun {
    std::string registry_text;
    std::vector<SequentialLeagueGameLog> games;
};

/*
{
  "責務": { "run_sequential_league": "個体を ParticipantRegistry へ登録し、ai_league の計画どおりに headless 対局する" },
  "処理": [
    "2 個体未満なら std::invalid_argument を投げる",
    "個体を Registry へ登録し、league::create_schedule の計画を作る",
    "計画どおりに runtime::run_headless_match で対局し、結果を記録する"
  ],
  "引数": {
    "entrants": "個体と Engine",
    "options": "対局計画の方式と seed",
    "limits": "共通の対局上限",
    "opening": "全局共通の開始局面"
  },
  "戻り値": { "run": "Registry の保存形式と対局ログ" },
  "エラー": { "std::invalid_argument": "個体が 2 未満、または Engine が空" }
}
*/
SequentialLeagueRun run_sequential_league(const std::vector<SequentialLeagueEntrant>& entrants,
                                          const league::SchedulerOptions& options, const runtime::MatchLimits& limits,
                                          const Position& opening);

} /* namespace kadoka::shogi::sequential_accept */
