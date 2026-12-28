#pragma once

// {
//   責務: [かたいやつの1手を USI の指し手文字列として返し、USI の bestmove へ接続できるようにする],
//   依存: [kadoka_shogi_katai（choose_katai_move）] [kadoka_shogi_bad_move_evaluator（悪手評価I/F）] [kadoka_shogi_core（Position・合法手生成・move_to_usi）]
// }

#include "kadoka/bad_move/bad_move_evaluator.hpp"
#include "kadoka/position.hpp"

#include <string>

namespace kadoka::katai {

// {
//   責務: [choose_katai_usi_move: 局面の合法手から、かたいやつの安全な手を USI の文字列で返す],
//   処理: [1: 合法手を生成する] [2: 合法手が無ければ resign を返す（指せる手が無い終局の表現）]
//         [3: choose_katai_move で安全手を選ぶ（全危険時は least-bad）] [4: 選んだ手を move_to_usi で文字列にする],
//   引数: [position: 現在の局面（変更しない）] [evaluator: 悪手評価器] [config: 安全手選択の閾値と信頼度の下限],
//   戻り値: [text: bestmove に続ける USI の文字列。合法手が無い時だけ "resign"],
//   副作用: [なし。評価器を呼ぶ],
//   エラー: [評価の契約違反や設定の不正は std::invalid_argument を送出する],
//   補足: [返す手は必ず合法手の中の1手。投了は指せる手が無い場合に限る]
// }
[[nodiscard]] std::string choose_katai_usi_move(const shogi::Position& position,
                                                const bad_move::BadMoveEvaluator& evaluator,
                                                const bad_move::SafetySelectionConfig& config);

} // namespace kadoka::katai
