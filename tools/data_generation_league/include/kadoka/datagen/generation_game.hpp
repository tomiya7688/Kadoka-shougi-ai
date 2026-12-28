#pragma once

#include "kadoka/datagen/game_job_plan.hpp"
#include "kadoka/datagen/move_decision.hpp"

#include <cstdint>
#include <functional>
#include <optional>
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
  "責務": "ChosenMove: 対局者が1局面で選んだ手と、保存する記録を保持する",
  "フィールド": {
    "move": "選んだ合法手",
    "record": "保存する1手分の記録",
    "opening_source_id": "定跡の手を使った時の出所ID。それ以外は空"
  }
} */
struct ChosenMove {
    shogi::Move move{};
    MoveRecord record;
    std::string opening_source_id;
};

/* {
  "責務": "MoveChooser: 局面と対局 seed から1手を選ぶ対局者の接続口を表す",
  "引数": "position: 局面 / seed: その対局者の seed",
  "戻り値": "選んだ手。std::nullopt は投了",
  "補足": "対照の RandomAvoid（#207、未接続）はこの口へ渡す（#500）"
} */
using MoveChooser = std::function<std::optional<ChosenMove>(const shogi::Position&, std::uint64_t)>;

/* {
  "責務": "play_chosen_game: 対局者の接続口2つを、平手初期局面から既存のヘッドレス対局で実行する",
  "引数": "job: 生成ジョブ（ID と seed） / black: 先手の対局者 / white: 後手の対局者 / config_hash: 両者の設定hash / max_plies: 手数の予算",
  "戻り値": "validate_game_record を通る生成局",
  "処理": "run_headless_match で指し、停止理由・結果・CPU 時間を記録の区分へ写す。手数の予算切れは未観測にする"
} */
[[nodiscard]] GeneratedGame play_chosen_game(const GameJob& job, const MoveChooser& black, const MoveChooser& white,
                                             const std::string& config_hash, std::uint32_t max_plies);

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
