#include "kadoka/specialty/fear_components.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace kadoka::specialty {
namespace {

// {
//   責務: [require_finite_values: 評価の列が全て有限であることを確かめる],
//   処理: [1: 各評価が有限かを調べる] [2: 非有限が1つでもあれば例外を送出する],
//   引数: [values: 評価の列] [caller: 例外メッセージに使う関数名],
//   戻り値: [なし],
//   副作用: [なし],
//   エラー: [非有限の評価があればinvalid_argument]
// }
void require_finite_values(std::span<const double> values, const char* caller) {
    for (const double value : values) {
        if (!std::isfinite(value))
            throw std::invalid_argument(std::string(caller) + ": replies must be finite");
    }
}

} // namespace

// {
//   責務: [unknown_fear: 応手評価の母標準偏差から不確かさ由来の恐れ（UnknownFear）を求める],
//   処理: [1: 応手が空なら 0.0 を返す] [2: 応手が全て有限かを確かめる] [3: 逐次加算で平均を求める（件数で割ってから加算し、オーバーフローを避ける）] [4: 各値と平均の差の二乗を件数で割って逐次加算し、母分散を求める] [5: 母分散の平方根と 1.0 の小さい方を返す],
//   引数: [replies: 応手ごとの評価の列（手番側から見て高いほど良い、範囲は [-1, 1] を想定）],
//   戻り値: [fear: UnknownFear（0以上1.0以下）],
//   副作用: [なし],
//   エラー: [非有限の応手評価があればinvalid_argument]
// }
double unknown_fear(std::span<const double> replies) {
    if (replies.empty())
        return 0.0;
    require_finite_values(replies, "unknown_fear");

    // 件数で割ってから加算し、大きな値でも和が inf にならないようにする
    const auto count = static_cast<double>(replies.size());
    double mean = 0.0;
    for (const double value : replies)
        mean += value / count;

    // 母分散は各値と平均の差の二乗の平均
    double variance = 0.0;
    for (const double value : replies) {
        const double diff = value - mean;
        variance += (diff * diff) / count;
    }

    // 母標準偏差を 1.0 で頭打ちにする（非常に大きい分散は inf になっても 1.0 になる）
    return std::min(1.0, std::sqrt(variance));
}

// {
//   責務: [catastrophe_penalty: 客観的な危険度が閾値を超えた分を、破滅のペナルティとして二乗で求める],
//   処理: [1: threshold が [0, 1) の有限値かを否定形で確かめる] [2: objective_risk が有限かを確かめる] [3: excess を objective_risk - threshold と 0 の大きい方にする] [4: range を 1 - threshold にする] [5: (excess / range) の二乗と 1.0 の小さい方を返す],
//   引数: [objective_risk: 客観的な危険度（平均評価から危険度を引いた非負の差を想定）] [threshold: 破滅とみなし始める閾値（[0, 1)）],
//   戻り値: [penalty: 破滅のペナルティ（0以上1.0以下）。objective_risk が threshold 以下なら 0.0],
//   副作用: [なし],
//   エラー: [threshold が [0, 1) の外または非有限ならinvalid_argument] [objective_risk が非有限ならinvalid_argument]
// }
double catastrophe_penalty(const double objective_risk, const double threshold) {
    // 否定形で書き、NaN も範囲外として扱う
    if (!(threshold >= 0.0 && threshold < 1.0) || !std::isfinite(threshold))
        throw std::invalid_argument("catastrophe_penalty: threshold must be in [0, 1)");
    if (!std::isfinite(objective_risk))
        throw std::invalid_argument("catastrophe_penalty: objective_risk must be finite");

    // 閾値以下の危険度は破滅とみなさない
    const double excess = std::max(0.0, objective_risk - threshold);
    const double range = 1.0 - threshold;
    const double ratio = excess / range;
    return std::min(1.0, ratio * ratio);
}

// {
//   責務: [escape_value: 応手のうち安全とみなせる評価の割合（EscapeValue）を求める],
//   処理: [1: safe_threshold が [-1, 1] の有限値かを否定形で確かめる] [2: 応手が空なら 0.0 を返す] [3: 応手が全て有限かを確かめる] [4: safe_threshold 以上の応手の数を数える] [5: 数を応手の数で割った値を返す],
//   引数: [replies: 応手ごとの評価の列（手番側から見て高いほど良い、範囲は [-1, 1] を想定）] [safe_threshold: 安全とみなす評価の下限（[-1, 1]）],
//   戻り値: [value: 安全な応手の割合（0.0以上1.0以下）],
//   副作用: [なし],
//   エラー: [safe_threshold が [-1, 1] の外または非有限ならinvalid_argument] [非有限の応手評価があればinvalid_argument]
// }
double escape_value(std::span<const double> replies, const double safe_threshold) {
    // 否定形で書き、NaN も範囲外として扱う
    if (!(safe_threshold >= -1.0 && safe_threshold <= 1.0) || !std::isfinite(safe_threshold))
        throw std::invalid_argument("escape_value: safe_threshold must be in [-1, 1]");
    if (replies.empty())
        return 0.0;
    require_finite_values(replies, "escape_value");

    const auto safe_count = static_cast<double>(std::count_if(
        replies.begin(), replies.end(), [safe_threshold](const double value) { return value >= safe_threshold; }));
    return safe_count / static_cast<double>(replies.size());
}

} // namespace kadoka::specialty
