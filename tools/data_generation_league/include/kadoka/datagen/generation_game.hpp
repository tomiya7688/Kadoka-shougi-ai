#pragma once

#include "kadoka/datagen/game_job_plan.hpp"
#include "kadoka/datagen/move_decision.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace kadoka::datagen {

/* {
  "責務": "GeneratedGame: 生成した1局の記録・指し手・局面 cell を保持する",
  "フィールド": {
    "record": "保存する生成局の記録",
    "usi_moves": "初期局面からの指し手列（restore_history で復元できる）",
    "cells": "着手前の各局面の cell_descriptor"
  }
} */
struct GeneratedGame {
    GameRecord record;
    std::vector<std::string> usi_moves;
    std::vector<std::string> cells;
};

/* {
  "責務": "play_generation_game: 生成ジョブ1件を、平手初期局面から既存のヘッドレス対局で実行する",
  "引数": "job: 生成ジョブ / black: 先手の設定 / white: 後手の設定 / context: 判断の条件 / max_plies: 手数の予算",
  "戻り値": "validate_game_record を通る生成局",
  "処理": "両者の設定を Engine にして run_headless_match で指し、停止理由と結果を記録の区分へ写す。手数の予算切れは未観測にする",
  "エラー": "設定の ID がジョブの参加者 ID と一致しない場合は std::invalid_argument"
} */
[[nodiscard]] GeneratedGame play_generation_game(const GameJob& job, const LeagueParticipantConfig& black,
                                                 const LeagueParticipantConfig& white, const DecisionContext& context,
                                                 std::uint32_t max_plies);

} // namespace kadoka::datagen
