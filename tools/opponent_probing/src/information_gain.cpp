#include "kadoka/opponent_probing/information_gain.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kadoka::opponent_probing {
namespace {

// 確率の総和の許容誤差（Issue #286。丸めを許すための値で、性能の仕様ではない）
constexpr double kSumTolerance = 1e-9;

/*
{
  "責務": { "is_probability": "値が [0,1] の有限値かを判定する" },
  "処理": ["NaN と無限大は偽にする", "0 以上 1 以下の範囲に入るかを肯定の形で比べる"],
  "引数": { "value": "判定する値" },
  "戻り値": { "probability": "[0,1] の有限値なら true" },
  "副作用": { "状態": "なし" },
  "エラー": {},
  "補足": ["NaN との比較は偽になるため、範囲内の肯定で書く"]
}
*/
bool is_probability(double value) {
    // 有限かつ範囲内の値だけを真とする
    return std::isfinite(value) && value >= 0.0 && value <= 1.0;
}

/*
{
  "責務": { "entropy": "離散分布のエントロピー（nat）を返す" },
  "処理": ["各確率 p について、p が正のときだけ -p ln p を足し合わせる"],
  "引数": { "distribution": "確率の列（各値は [0,1]、総和は 1 とみなす）" },
  "戻り値": { "entropy": "エントロピー（nat）。0 以上" },
  "副作用": { "状態": "なし" },
  "エラー": {},
  "補足": ["p = 0 の項は 0 とみなす（0 ln 0 の極限）"]
}
*/
double entropy(const std::vector<double>& distribution) {
    // 正の確率だけを足す（0 ln 0 は 0 とする）
    double h = 0.0;
    for (double p : distribution) {
        if (p > 0.0) {
            h -= p * std::log(p);
        }
    }
    return h;
}

} // namespace

void validate_reaction_model(const ReactionModel& model) {
    // 型が無いと分布が作れないため空は拒否する
    if (model.prior.empty()) {
        throw std::invalid_argument("prior must not be empty");
    }
    double prior_sum = 0.0;
    for (double p : model.prior) {
        if (!is_probability(p)) {
            throw std::invalid_argument("prior must contain finite values in [0, 1]");
        }
        prior_sum += p;
    }
    if (!(std::fabs(prior_sum - 1.0) <= kSumTolerance)) {
        throw std::invalid_argument("prior must sum to 1");
    }

    // 反応が無いと尤度の列が作れないため空は拒否する
    if (model.likelihood.empty()) {
        throw std::invalid_argument("likelihood must not be empty");
    }
    std::vector<double> column_sum(model.prior.size(), 0.0);
    for (const std::vector<double>& row : model.likelihood) {
        if (row.size() != model.prior.size()) {
            throw std::invalid_argument("each likelihood row must match the number of types");
        }
        for (std::size_t t = 0; t < row.size(); ++t) {
            if (!is_probability(row[t])) {
                throw std::invalid_argument("likelihood must contain finite values in [0, 1]");
            }
            column_sum[t] += row[t];
        }
    }
    // 各型について、どの反応かで確率の総和が 1 になる必要がある
    for (double sum : column_sum) {
        if (!(std::fabs(sum - 1.0) <= kSumTolerance)) {
            throw std::invalid_argument("each type's likelihood over reactions must sum to 1");
        }
    }
}

double information_value(const ReactionModel& model) {
    // 入力の形を先に確かめる
    validate_reaction_model(model);

    const std::size_t type_count = model.prior.size();
    // 型が 1 つだけなら不確かさが無く、探る意味も無い
    if (type_count == 1) {
        return 0.0;
    }

    // 反応ごとの周辺確率と事後分布を求め、事後エントロピーの期待値を得る
    double expected_posterior_entropy = 0.0;
    for (const std::vector<double>& row : model.likelihood) {
        double marginal = 0.0;
        for (std::size_t t = 0; t < type_count; ++t) {
            marginal += model.prior[t] * row[t];
        }
        // 起こらない反応は事後分布を作れないため、寄与を 0 とする
        if (!(marginal > 0.0)) {
            continue;
        }
        std::vector<double> posterior(type_count, 0.0);
        for (std::size_t t = 0; t < type_count; ++t) {
            posterior[t] = model.prior[t] * row[t] / marginal;
        }
        expected_posterior_entropy += marginal * entropy(posterior);
    }

    // 情報量 = 事前エントロピー - 事後エントロピーの期待値（相互情報量）
    const double information = entropy(model.prior) - expected_posterior_entropy;
    // 丸めによる微小な負値・超過を、範囲 [0, ln(K)] に収める
    const double max_information = std::log(static_cast<double>(type_count));
    const double clamped = std::min(std::max(information, 0.0), max_information);
    // ln(K) で割って [0,1] に正規化する
    return clamped / max_information;
}

} // namespace kadoka::opponent_probing
