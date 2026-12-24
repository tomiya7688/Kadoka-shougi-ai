#pragma once

/* {
  "責務": ["特急レモン号の Registry 登録と ai_league 対局ハーネス: 特急レモン号の個体を共通 Registry へ登録し、計画どおりに headless 対局する（Issue #343）"],
  "依存": ["kadoka_shogi_express_lemon（個体の作成）", "kadoka_shogi_runtime（headless 対局）", "kadoka_shogi_league_scheduler（対局カード）"]
} */

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/express_lemon/express_lemon.hpp"
#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/position.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::express_lemon {

/* {
  "責務": ["register_express_lemon_participant: 設定から特急レモン号の個体を作り、共通 ParticipantRegistry へ登録する"],
  "引数": ["registry: 登録先の共通 Registry", "options: 個体の設定（mode で Registry ID が決まる）"],
  "戻り値": ["participant: 登録した個体"],
  "副作用": ["registry に個体が追加される"],
  "エラー": ["同じ ID が登録済みなら std::invalid_argument"]
} */
kadoka::best::Participant register_express_lemon_participant(kadoka::best::ParticipantRegistry& registry,
                                                             const ExpressOptions& options = {});

/* {
  "責務": ["ExpressLeagueEntrant: 対局ハーネスへ渡す個体と、その Engine の組"],
  "フィールド": {
    "participant": "Registry へ登録する個体",
    "engine": "対局に使う Engine（寿命は呼び出し側が保証する）"
  }
} */
struct ExpressLeagueEntrant {
    kadoka::best::Participant participant{};
    shogi::Engine* engine{nullptr};
};

/* {
  "責務": ["ExpressLeagueGameLog: 1 局の記録を保持する"],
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
} */
struct ExpressLeagueGameLog {
    std::string match_id;
    std::string black_id;
    std::string white_id;
    std::uint64_t seed{0};
    std::string result;
    std::size_t plies{0};
    std::uint32_t black_illegal{0};
    std::uint32_t white_illegal{0};
};

/* {
  "責務": ["ExpressLeagueRun: 対局ハーネスの結果を保持する"],
  "フィールド": {
    "registry_text": "ParticipantRegistry の保存形式",
    "games": "対局ログ"
  }
} */
struct ExpressLeagueRun {
    std::string registry_text;
    std::vector<ExpressLeagueGameLog> games;
};

/* {
  "責務": ["run_express_lemon_league: 個体を ParticipantRegistry へ登録し、ai_league の計画どおりに headless 対局する"],
  "処理": [
    "1: 個体が 2 件以上で、Engine が空でないことを検証する",
    "2: 個体を Registry へ登録する",
    "3: create_schedule で先後バランス済みの総当たりを作る",
    "4: 各局を開始局面から run_headless_match で対局し、ログを作る"
  ],
  "引数": {
    "entrants": "個体と Engine（2 件以上）",
    "options": "対局計画の方式と seed",
    "limits": "共通の対局上限",
    "opening": "全局共通の開始局面"
  },
  "戻り値": ["run: Registry の保存形式と対局ログ"],
  "副作用": ["Engine の search が呼ばれる"],
  "エラー": ["std::invalid_argument: 個体が 2 件未満、Engine が空、個体が不正"]
} */
[[nodiscard]] ExpressLeagueRun run_express_lemon_league(const std::vector<ExpressLeagueEntrant>& entrants,
                                                        const league::SchedulerOptions& options,
                                                        const shogi::runtime::MatchLimits& limits,
                                                        const shogi::Position& opening);

} // namespace kadoka::express_lemon
