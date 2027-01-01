#include "kadoka/katai/katai_engine.hpp"

#include <cstddef>

namespace kadoka::katai {

// {
//   責務: [choose_katai_move: 合法手の列から悪手評価を経て、安全な手（全危険時は least-bad）を決定的に選ぶ],
//   処理: [1: 評価器で合法手ごとの評価を求める] [2: 評価の契約を検査する] [3: select_safe_move で安全手を選ぶ]
//         [4: 選んだ手の badness が閾値以上なら least_bad とする],
//   引数: [position: 評価の基準となる局面] [legal_moves: 合法手の列] [evaluator: 悪手評価器] [config: 安全手選択の設定],
//   戻り値: [choice: 選んだ手と根拠。有効な候補が無ければ nullopt],
//   副作用: [なし],
//   エラー: [契約違反・設定の不正は std::invalid_argument]
// }
std::optional<KataiChoice> choose_katai_move(const shogi::Position& position, std::span<const Move> legal_moves,
                                             const bad_move::BadMoveEvaluator& evaluator,
                                             const bad_move::SafetySelectionConfig& config) {
    // 合法手が無ければ評価も選択もできないため、評価器を呼ばずに nullopt を返す。
    if (legal_moves.empty())
        return std::nullopt;

    const bad_move::BadMoveEvaluation evaluation = evaluator.evaluate(position, legal_moves);
    bad_move::validate_evaluation(legal_moves, evaluation);

    const std::optional<Move> selected = bad_move::select_safe_move(evaluation, config);
    if (!selected)
        return std::nullopt;

    // 選ばれた手の評価を探す。validate_evaluation 済みなので必ず見つかる。
    KataiChoice choice{};
    choice.move = *selected;
    choice.evaluator_name = std::string(evaluator.name());
    for (std::size_t index = 0; index < evaluation.moves.size(); ++index) {
        if (bad_move::same_move(evaluation.moves[index].move, *selected)) {
            choice.badness = evaluation.moves[index].badness;
            break;
        }
    }
    // 安全手が無ければ select_safe_move は least-bad を返すため、閾値以上の badness は全候補危険を意味する。
    choice.least_bad = choice.badness >= config.unsafe_threshold;
    return choice;
}

} // namespace kadoka::katai
