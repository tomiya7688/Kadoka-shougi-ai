#pragma once

/*
{
  "責務": "酒酔いアメーバの公式版・Pure版・参照版を ParticipantRegistry へ登録し、ai_league の計画どおりに headless 対局して失敗類型と詳細 telemetry を集計する",
  "依存": ["kadoka_shogi_sakeyoi_amoeba（Engine・個体数・分析）", "kadoka_shogi_runtime（headless 対局）", "kadoka_shogi_league_scheduler（対局計画）", "kadoka_shogi_best_manifest（Registry）"]
}
*/

#include "kadoka/amoeba/amoeba_engine.hpp"
#include "kadoka/amoeba/game_analysis.hpp"
#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::amoeba {

/*
{
  "責務": { "AmoebaLeagueEntrant": "対局ハーネスへ渡す個体と、その Engine の組" },
  "フィールド": {
    "participant": "Registry へ登録する個体",
    "engine": "対局に使う Engine（寿命は呼び出し側が保証する）"
  }
}
*/
struct AmoebaLeagueEntrant {
    best::Participant participant{};
    shogi::Engine* engine{nullptr};
};

/*
{
  "責務": { "AmoebaLeagueGame": "1局の記録と、両側の詳細 telemetry・失敗類型を保持する" },
  "フィールド": {
    "match_id": "対局 ID",
    "black_id": "先手の個体 ID",
    "white_id": "後手の個体 ID",
    "seed": "対局の seed",
    "result": "結果名（black_win・white_win・draw など）",
    "plies": "受理された手数",
    "black": "先手の詳細 telemetry",
    "white": "後手の詳細 telemetry",
    "black_failures": "先手の失敗類型（自動判定）",
    "white_failures": "後手の失敗類型（自動判定）"
  }
}
*/
struct AmoebaLeagueGame {
    std::string match_id;
    std::string black_id;
    std::string white_id;
    std::uint64_t seed = 0;
    std::string result;
    std::size_t plies = 0;
    SideTelemetry black{};
    SideTelemetry white{};
    std::vector<FailureKind> black_failures;
    std::vector<FailureKind> white_failures;
};

/*
{
  "責務": { "AmoebaLeagueRun": "対局ハーネスの結果を保持する" },
  "フィールド": {
    "registry_text": "ParticipantRegistry の保存形式",
    "games": "対局ごとの記録"
  }
}
*/
struct AmoebaLeagueRun {
    std::string registry_text;
    std::vector<AmoebaLeagueGame> games;
};

/*
{
  "責務": { "make_sakeyoi_amoeba_family": "公式版・Pure版・参照版の競技個体を作る" },
  "処理": [
    "公式版は既定の AmoebaOptions（sakeyoi_amoeba_v1）",
    "Pure 版は pure_population_options（pure_piece_population_maximizer_v1）",
    "参照版は pure_capture_growth_options（pure_capture_growth_search_v1）"
  ],
  "戻り値": { "participants": "公式版・Pure版・参照版の順の個体一覧" },
  "副作用": { "なし": "純粋関数" },
  "エラー": { "なし": "例外を投げない" }
}
*/
[[nodiscard]] std::vector<best::Participant> make_sakeyoi_amoeba_family();

/*
{
  "責務": { "register_sakeyoi_amoeba_family": "公式版・Pure版・参照版を共通 ParticipantRegistry へ登録する" },
  "引数": { "registry": "登録先の共通 Registry" },
  "副作用": { "registry": "3個体が追加される" },
  "エラー": { "std::invalid_argument": "同じ ID が登録済み、または個体が不正" }
}
*/
void register_sakeyoi_amoeba_family(best::ParticipantRegistry& registry);

/*
{
  "責務": { "run_sakeyoi_amoeba_league": "個体を ParticipantRegistry へ登録し、ai_league の計画どおりに headless 対局して失敗類型を集計する" },
  "処理": [
    "個体数と Engine を検証し、Registry へ登録する",
    "create_schedule で先後バランス済みの総当たりを作る",
    "各局を開始局面から run_headless_match で対局し、両側の記録を replay_side で作って telemetry と失敗類型を求める"
  ],
  "引数": {
    "entrants": "個体と Engine（2つ以上）",
    "options": "対局計画の方式と seed",
    "limits": "共通の対局上限",
    "opening": "全局共通の開始局面"
  },
  "戻り値": { "run": "Registry の保存形式と対局ごとの記録" },
  "副作用": { "Engine": "探索状態が変わる" },
  "エラー": { "std::invalid_argument": "個体が2未満、または Engine が null、または ID が重複" }
}
*/
[[nodiscard]] AmoebaLeagueRun run_sakeyoi_amoeba_league(const std::vector<AmoebaLeagueEntrant>& entrants,
                                                        const league::SchedulerOptions& options,
                                                        const shogi::runtime::MatchLimits& limits,
                                                        const shogi::Position& opening);

} // namespace kadoka::amoeba
