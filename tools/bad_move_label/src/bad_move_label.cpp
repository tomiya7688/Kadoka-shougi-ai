#include "kadoka/training/bad_move_label.hpp"

#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::shogi::training {

namespace {

// {
//   責務: [is_non_negative_finite: 閾値として使える値かを判定する],
//   処理: [1: 有限かを確認する 2: 負でないかを確認する],
//   引数: [value: 判定する値],
//   戻り値: [bool: 有限かつ0以上ならtrue]
// }
bool is_non_negative_finite(const double value) {
    return std::isfinite(value) && value >= 0.0;
}

// {
//   責務: [is_valid_confidence: 信頼度が有限かつ[0,1]の範囲にあるかを判定する],
//   処理: [1: 有限かを確認する 2: 0以上1以下かを確認する],
//   引数: [value: 判定する信頼度],
//   戻り値: [bool: 有限かつ[0,1]ならtrue]
// }
bool is_valid_confidence(const double value) {
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

} // namespace

// {
//   責務: [validate_thresholds: 閾値が悪手判定に使える値か検査する],
//   処理: [1: 3つの閾値をそれぞれ負でなく有限か確認する 2: 違反があれば例外を投げる 3: 問題なければ入力を返す],
//   引数: [thresholds: 検査する閾値],
//   戻り値: [BadMoveThresholds: 検査を通った閾値],
//   エラー: [std::invalid_argument: 閾値が負または非有限の場合]
// }
BadMoveThresholds validate_thresholds(const BadMoveThresholds& thresholds) {
    if (!is_non_negative_finite(thresholds.eval_drop_threshold_cp))
        throw std::invalid_argument("eval_drop_threshold_cp must be finite and non-negative");
    if (!is_non_negative_finite(thresholds.material_loss_threshold))
        throw std::invalid_argument("material_loss_threshold must be finite and non-negative");
    if (!is_non_negative_finite(thresholds.king_safety_drop_threshold_cp))
        throw std::invalid_argument("king_safety_drop_threshold_cp must be finite and non-negative");
    return thresholds;
}

// {
//   責務: [generate_bad_move_labels: 悪手候補の入力から教師候補を生成する],
//   処理: [1: 閾値を検査する 2: 全入力の評価値・駒損・玉の安全度低下の有限性と信頼度を検査する 3: 急落量・駒損・玉の安全度低下の各条件を判定する 4: いずれかを満たす入力だけをラベル化し入力順を保つ],
//   引数: [inputs: 悪手候補の入力一覧] [thresholds: 悪手判定の閾値],
//   戻り値: [std::vector<BadMoveLabel>: 候補になった局面のラベル一覧（入力順）],
//   エラー: [std::invalid_argument: 閾値が負または非有限、評価値・駒損・玉の安全度低下が非有限、評価の急落量（着手前−着手後）が非有限、または信頼度が不正の場合]
// }
std::vector<BadMoveLabel> generate_bad_move_labels(const std::vector<BadMoveCandidateInput>& inputs,
                                                   const BadMoveThresholds& thresholds) {
    const BadMoveThresholds checked = validate_thresholds(thresholds);

    // 数値の不正は、候補かどうかに関係なく全入力で拒否する。
    for (const BadMoveCandidateInput& input : inputs) {
        if (!std::isfinite(input.eval_before_cp) || !std::isfinite(input.eval_after_cp))
            throw std::invalid_argument("eval_before_cp and eval_after_cp must be finite");
        if (!std::isfinite(input.material_loss))
            throw std::invalid_argument("material_loss must be finite");
        if (!std::isfinite(input.king_safety_drop_cp))
            throw std::invalid_argument("king_safety_drop_cp must be finite");
        if (!is_valid_confidence(input.confidence))
            throw std::invalid_argument("confidence must be finite and within [0, 1]");
    }

    std::vector<BadMoveLabel> labels;
    for (const BadMoveCandidateInput& input : inputs) {
        // 評価の急落量は着手前から着手後を引いた値とする（手番の向きは入力側で揃える）。
        const double eval_drop_cp = input.eval_before_cp - input.eval_after_cp;
        // 有限な評価値同士の差でも桁あふれで無限大になりうるため、差分も検査する。
        if (!std::isfinite(eval_drop_cp))
            throw std::invalid_argument("eval drop must be finite");

        std::vector<std::string> reasons;
        if (eval_drop_cp >= checked.eval_drop_threshold_cp)
            reasons.emplace_back("eval_drop");
        if (input.material_loss >= checked.material_loss_threshold)
            reasons.emplace_back("material_loss");
        if (input.king_safety_drop_cp >= checked.king_safety_drop_threshold_cp)
            reasons.emplace_back("king_safety_drop");

        // どの条件も満たさない局面は候補にしない。
        if (reasons.empty())
            continue;

        BadMoveLabel label;
        label.game_id = input.game_id;
        label.ply = input.ply;
        label.reasons = std::move(reasons);
        label.confidence = input.confidence;
        label.provenance = input.provenance;
        labels.push_back(std::move(label));
    }
    return labels;
}

} // namespace kadoka::shogi::training
