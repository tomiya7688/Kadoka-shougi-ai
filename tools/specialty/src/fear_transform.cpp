#include "kadoka/specialty/fear_transform.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kadoka::specialty {
namespace {

// {
//   責務: [require_finite_replies: 応手評価が全て有限であることを確かめる],
//   処理: [1: 各評価が有限かを調べる] [2: 非有限が1つでもあれば例外を送出する],
//   引数: [replies: 応手ごとの評価の列],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [非有限の評価があればinvalid_argument]
// }
void require_finite_replies(std::span<const double> replies) {
    for (const double value : replies) {
        if (!std::isfinite(value))
            throw std::invalid_argument("fear_from_risk: replies must be finite");
    }
}

} // namespace

// {
//   責務: [fear_from_risk: 応手評価の列と危険度の方式から FearResult を求める],
//   処理: [1: 応手が空なら nullopt を返す] [2: paranoia が有限かつ0以上かを確かめる] [3: 応手評価が全て有限かを確かめる] [4: 方式で危険度を集約し、集約できなければ nullopt を返す] [5: 平均から危険度を引いた差を objective_risk にする] [6: paranoia を掛けて1.0で頭打ちにし fear にする] [7: 最小値の添字を scariest_index にする],
//   引数: [replies: 応手ごとの評価の列（手番側から見て高いほど良い）] [strategy: 危険度を集約する方式] [paranoia: 恐れの強さ（有限で0以上）],
//   戻り値: [result: 変換の結果。応手が空または方式が値を返さない時は nullopt],
//   副作用: [なし],
//   エラー: [paranoia が非有限または負ならinvalid_argument] [非有限の応手評価があればinvalid_argument]
// }
std::optional<FearResult> fear_from_risk(std::span<const double> replies,
                                         const risk_search::RiskSearchStrategy& strategy, const double paranoia) {
    if (replies.empty())
        return std::nullopt;
    if (!std::isfinite(paranoia) || paranoia < 0.0)
        throw std::invalid_argument("fear_from_risk: paranoia must be finite and non-negative");
    require_finite_replies(replies);

    const std::optional<double> risk_value = strategy.aggregate(replies);
    if (!risk_value)
        return std::nullopt;

    double sum = 0.0;
    for (const double value : replies)
        sum += value;
    const double mean = sum / static_cast<double>(replies.size());

    FearResult result;
    // 平均より危険度が低い分は危険とみなさず、0以上に丸める
    result.objective_risk = std::max(0.0, mean - *risk_value);
    result.fear = std::min(1.0, paranoia * result.objective_risk);

    // 最小値の添字を先頭から探す（同値なら先頭が残る）
    const auto smallest = std::min_element(replies.begin(), replies.end());
    result.scariest_index = static_cast<std::size_t>(std::distance(replies.begin(), smallest));
    return result;
}

// {
//   責務: [fear_adjusted_score: 局面評価から恐れの重みを引いた調整後の評価を求める],
//   処理: [1: lambda が有限かつ0以上か、fear が [0,1] の範囲かを確かめる] [2: board_value が有限かを確かめる] [3: board_value - lambda * fear を返す],
//   引数: [board_value: 局面評価（手番側から見て高いほど良い）] [fear: 恐れ（0以上1.0以下）] [lambda: 恐れの重み（有限で0以上）],
//   戻り値: [score: 調整後の評価],
//   副作用: [なし],
//   エラー: [lambda が非有限または負、fear が [0,1] の外、board_value が非有限ならinvalid_argument]
// }
double fear_adjusted_score(const double board_value, const double fear, const double lambda) {
    if (!std::isfinite(lambda) || lambda < 0.0)
        throw std::invalid_argument("fear_adjusted_score: lambda must be finite and non-negative");
    // 否定形で書き、NaN も範囲外として扱う
    if (!(fear >= 0.0 && fear <= 1.0))
        throw std::invalid_argument("fear_adjusted_score: fear must be in [0, 1]");
    if (!std::isfinite(board_value))
        throw std::invalid_argument("fear_adjusted_score: board_value must be finite");
    return board_value - lambda * fear;
}

} // namespace kadoka::specialty
