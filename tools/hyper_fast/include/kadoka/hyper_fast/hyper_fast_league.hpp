#pragma once

#include "kadoka/best/participant_registry.hpp"
#include "kadoka/engine.hpp"
#include "kadoka/hyper_fast/hyper_fast.hpp"
#include "kadoka/league/match_scheduler.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::shogi::hyper_fast {

/*
{
  "責務": { "make_hyper_fast_participant": "設定から ParticipantRegistry に登録する競技個体を作る" },
  "処理": [
    "family と model_id に Registry ID を入れ、種別 classical・層 raw にする",
    "preset・予算・C core version を search_config_hash に入れる",
    "ai_id=hyper_fast・primary_class=search・backend=c・history_aware=true などの属性も hash に入れる",
    "time-control と hardware profile を time_control_config_hash に入れ、個体 ID を生成する"
  ],
  "引数": { "config": "個体の設定" },
  "戻り値": { "participant": "config hash と ID を設定した個体" },
  "補足": ["config・時間設定・ハードウェアが変わると ID が変わる"]
}
*/
[[nodiscard]] best::Participant make_hyper_fast_participant(const HyperFastConfig& config = {});

/*
{
  "責務": { "register_hyper_fast_participant": "個体を作って共通 ParticipantRegistry へ登録する（公式 League 登録）" },
  "引数": { "registry": "登録先", "config": "個体の設定" },
  "戻り値": { "participant": "登録した個体" },
  "エラー": { "std::invalid_argument": "同じ ID が登録済み、または個体が不正" }
}
*/
best::Participant register_hyper_fast_participant(best::ParticipantRegistry& registry,
                                                  const HyperFastConfig& config = {});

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
    "match_id": "対局 ID", "black_id": "先手の個体 ID", "white_id": "後手の個体 ID", "seed": "対局の seed",
    "result": "結果名", "plies": "指した手数", "black_illegal": "先手の不正出力の回数", "white_illegal": "後手の不正出力の回数"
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
  "フィールド": {
    "registry_text": "ParticipantRegistry の保存形式",
    "games": "対局ログ",
    "trajectories": "data-generation League のときだけ。判断ごとの candidate trajectory（final_result 入り）"
  }
}
*/
struct LeagueRun {
    std::string registry_text;
    std::vector<LeagueGameLog> games;
    std::vector<DecisionTrajectory> trajectories;
};

/*
{
  "責務": { "run_hyper_fast_league": "個体を登録し、ai_league の計画どおりに headless 対局する（公式 League）" },
  "処理": ["個体数と Engine を検証し Registry へ登録する", "create_schedule の総当たりを開始局面から対局する"],
  "引数": { "entrants": "個体と Engine（2 件以上）", "options": "対局計画", "limits": "共通の対局上限", "opening": "開始局面" },
  "戻り値": { "run": "Registry の保存形式と対局ログ" },
  "エラー": { "std::invalid_argument": "個体が 2 件未満・Engine が空・個体が不正" }
}
*/
[[nodiscard]] LeagueRun run_hyper_fast_league(const std::vector<LeagueEntrant>& entrants,
                                              const league::SchedulerOptions& options,
                                              const runtime::MatchLimits& limits, const Position& opening);

/*
{
  "責務": { "run_hyper_fast_data_generation_league": "data-generation League。対局しながら Hyper Fast の candidate trajectory を集め、対局結果を final_result へ埋める" },
  "処理": [
    "公式 League と同じ計画で対局する",
    "Hyper Fast の Engine は record_trajectory が有効なものだけ記録を持つ",
    "対局後、Hyper Fast の手番ごとに win・loss・draw を final_result へ書く",
    "相手は RandomAvoid・評価関数型・Pure AI・specialist・過去の Hyper Fast checkpoint など任意の Engine"
  ],
  "引数": { "entrants": "個体と Engine（2 件以上。Hyper Fast を 1 つ以上含む）", "options": "対局計画", "limits": "共通の対局上限", "opening": "開始局面" },
  "戻り値": { "run": "対局ログと trajectories" },
  "エラー": { "std::invalid_argument": "個体が 2 件未満・Engine が空" }
}
*/
[[nodiscard]] LeagueRun run_hyper_fast_data_generation_league(const std::vector<LeagueEntrant>& entrants,
                                                              const league::SchedulerOptions& options,
                                                              const runtime::MatchLimits& limits,
                                                              const Position& opening);

} // namespace kadoka::shogi::hyper_fast
