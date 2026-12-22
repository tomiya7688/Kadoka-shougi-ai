#pragma once

// {
//   責務: [かたいやつの着手選択の核として、悪手評価・安全手選択・least-bad fallback を一続きで実行する],
//   依存: [kadoka_shogi_bad_move_evaluator（悪手評価I/F・安全手選択）] [kadoka_shogi_core（Move・Position）]
// }

#include "kadoka/bad_move/bad_move_evaluator.hpp"
#include "kadoka/position.hpp"
#include "kadoka/types.hpp"

#include <optional>
#include <span>
#include <string>

namespace kadoka::katai {

using shogi::Move;

// {
//   責務: [KataiChoice: かたいやつが選んだ1手と、その選択の根拠],
//   処理: [1: 選んだ手の badness と評価器名を保持する] [2: 全手が unsafe_threshold 以上の危険だったかを記録する],
//   フィールド: [move: 選んだ合法手] [badness: 選んだ手の悪さ（[0, 1]）] [evaluator_name: 使った評価器の表示名]
//              [least_bad: 全候補が危険で least-bad の手を選んだ場合 true]
// }
struct KataiChoice {
    Move move{};
    double badness = 0.0;
    std::string evaluator_name{};
    bool least_bad = false;
};

// {
//   責務: [choose_katai_move: 合法手の列から悪手評価を経て、安全な手（全危険時は least-bad）を決定的に選ぶ],
//   処理: [1: 評価器で合法手ごとの評価を求める] [2: 評価の契約（件数・順序・値域）を検査する]
//         [3: select_safe_move で安全手を選ぶ] [4: 選んだ手の badness が閾値以上なら least_bad とする],
//   引数: [position: 評価の基準となる局面（変更しない）] [legal_moves: 合法手の列（空なら選べない）]
//         [evaluator: 悪手評価器] [config: 安全手選択の閾値と信頼度の下限],
//   戻り値: [choice: 選んだ手と根拠。有効な候補が無い場合は nullopt],
//   副作用: [なし],
//   エラー: [評価の契約違反や設定の不正は std::invalid_argument を送出する]
// }
[[nodiscard]] std::optional<KataiChoice> choose_katai_move(const shogi::Position& position,
                                                           std::span<const Move> legal_moves,
                                                           const bad_move::BadMoveEvaluator& evaluator,
                                                           const bad_move::SafetySelectionConfig& config);

} // namespace kadoka::katai
