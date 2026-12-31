#pragma once

// {
//   責務: [新幹線トビウオのリーグ対局ハーネス: 個体を ParticipantRegistry へ登録し、ai_league の計画どおりに headless 対局する（Issue #327）],
//   依存: [kadoka_shogi_shinkansen_tobiuo] [kadoka_shogi_runtime] [kadoka_shogi_best_manifest] [kadoka_shogi_league_scheduler]
// }

#include "kadoka/engine.hpp"
#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/runtime/headless_match.hpp"
#include "kadoka/tobiuo/shinkansen_tobiuo.hpp"
#include "kadoka/tobiuo/shinkansen_tobiuo_telemetry.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::tobiuo {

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
    kadoka::best::Participant participant{};
    shogi::Engine* engine{nullptr};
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
    "white_illegal": "後手の不正出力の回数",
    "black_think": "先手の探索ごとの消費",
    "white_think": "後手の探索ごとの消費",
    "black_trace": "先手が新幹線トビウオの時の判断の記録（他の Engine は空）",
    "white_trace": "後手が新幹線トビウオの時の判断の記録（他の Engine は空）",
    "black_failures": "先手の記録から分類した失敗類型",
    "white_failures": "後手の記録から分類した失敗類型"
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
    std::vector<ThinkSample> black_think{};
    std::vector<ThinkSample> white_think{};
    std::vector<MoveTrace> black_trace{};
    std::vector<MoveTrace> white_trace{};
    std::vector<TobiuoFailure> black_failures{};
    std::vector<TobiuoFailure> white_failures{};
};

/*
{
  "責務": { "LeagueRun": "対局ハーネスの結果を保持する" },
  "フィールド": {
    "registry_text": "ParticipantRegistry の保存形式",
    "games": "対局ログ"
  }
}
*/
struct LeagueRun {
    std::string registry_text;
    std::vector<LeagueGameLog> games;
};

/*
{
  "責務": { "run_shinkansen_tobiuo_league": "個体を ParticipantRegistry へ登録し、ai_league の計画どおりに headless 対局する" },
  "処理": [
    "個体数と Engine を検証し、Registry へ登録する",
    "create_schedule で先後バランス済みの総当たりを作る",
    "各局の前に新幹線トビウオの状態を初期化し、開始局面から run_headless_match で対局する",
    "消費・判断の記録と失敗類型をログへ入れる"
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
[[nodiscard]] LeagueRun run_shinkansen_tobiuo_league(const std::vector<LeagueEntrant>& entrants,
                                                     const league::SchedulerOptions& options,
                                                     const shogi::runtime::MatchLimits& limits,
                                                     const shogi::Position& opening);

/*
{
  "責務": { "tobiuo_timeline_tsv": "League GUI（#323）が読む時系列（消費・銀行・自己複雑さ・候補幅・臨界の投資）を TSV にする" },
  "処理": ["見出し行を書く", "対局・先後・手番ごとに 1 行を書く。判断の記録が無い Engine の列は - とする"],
  "引数": { "run": "対局の結果" },
  "戻り値": { "tsv": "タブ区切りの文字列" },
  "副作用": {},
  "エラー": {},
  "補足": ["GUI への接続は #323 が未実装のため行わない"]
}
*/
[[nodiscard]] std::string tobiuo_timeline_tsv(const LeagueRun& run);

} // namespace kadoka::tobiuo
