#include "kadoka/test_time/test_time_budget.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>
#include <string>
#include <string_view>

namespace {

// 浮動小数で正確に扱える整数の上限（2^53）。予算はこれを超えると端数が失われるため拒否する
constexpr std::uint64_t max_exact_units = std::uint64_t{1} << 53;

// 二分探索の反復回数。固定にして同じ入力から同じ結果を得る
constexpr int bisection_iterations = 200;

/*
{
  "責務": "任意の指標が提供されていれば有限かつ非負であることを検証する",
  "処理": ["値が提供されていれば有限性と非負を確認する"],
  "引数": { "value": "検査対象の値", "name": "エラーへ含める指標名" },
  "戻り値": "なし",
  "エラー": "無効な値は std::invalid_argument"
}
*/
void require_finite_nonnegative(const std::optional<double>& value, const std::string_view name) {
    if (value && (!std::isfinite(*value) || *value < 0.0))
        throw std::invalid_argument(std::string(name) + " must be finite and nonnegative");
}

/*
{
  "責務": "任意の正規化指標が提供されていれば 0 から 1 の範囲であることを検証する",
  "処理": ["値が提供されていれば有限性と範囲 [0, 1] を確認する"],
  "引数": { "value": "検査対象の値", "name": "エラーへ含める指標名" },
  "戻り値": "なし",
  "エラー": "無効な値は std::invalid_argument"
}
*/
void require_probability(const std::optional<double>& value, const std::string_view name) {
    if (value && (!std::isfinite(*value) || *value < 0.0 || *value > 1.0))
        throw std::invalid_argument(std::string(name) + " must be within [0, 1]");
}

/*
{
  "責務": "配分規則が使える値か検証する",
  "処理": [
    "重みは有限で正であることを確認する",
    "上限は 0 より大きく、下限は上限以下であることを確認する"
  ],
  "引数": { "policy": "検査対象の配分規則" },
  "戻り値": "なし",
  "エラー": "使えない値は std::invalid_argument"
}
*/
void require_valid_policy(const kadoka::test_time::BudgetPolicy& policy) {
    if (!std::isfinite(policy.easy_weight) || !std::isfinite(policy.hard_weight) || policy.easy_weight <= 0.0 ||
        policy.hard_weight <= 0.0)
        throw std::invalid_argument("easy_weight and hard_weight must be finite and positive");
    if (policy.max_units == 0 || policy.min_units > policy.max_units)
        throw std::invalid_argument("min_units must not exceed max_units, and max_units must be positive");
}

/*
{
  "責務": "重みに比例した配分量を、上限と下限で挟んだ値として求める",
  "処理": [
    "λ に対する総量を二分探索し、総量が予算に届く λ を求める",
    "各局面の量は λ * 重み を下限と上限で挟んだ値とする"
  ],
  "引数": {
    "weights": "局面ごとの正の重み",
    "total": "予算（上限の合計以下であること）",
    "lower": "1局面の下限",
    "upper": "1局面の上限"
  },
  "戻り値": "局面ごとの実数の配分量（入力と同じ順序）",
  "副作用": "なし",
  "エラー": "なし（呼び出し側で範囲を検証済みとする）",
  "補足": ["総量 f(λ) は λ に対して単調非減少なので二分探索で求まる"]
}
*/
std::vector<double> fractional_shares(const std::vector<double>& weights, const double total, const double lower,
                                      const double upper) {
    const auto total_at = [&](const double lambda) {
        double sum = 0.0;
        for (const double w : weights)
            sum += std::clamp(lambda * w, lower, upper);
        return sum;
    };

    // λ を上げると各局面の量は上限へ届くため、上限への到達を探索の上端にする
    double lambda_hi = 0.0;
    for (const double w : weights)
        lambda_hi = std::max(lambda_hi, upper / w);
    double lambda_lo = 0.0;
    for (int i = 0; i < bisection_iterations; ++i) {
        const double mid = 0.5 * (lambda_lo + lambda_hi);
        if (total_at(mid) < total)
            lambda_lo = mid;
        else
            lambda_hi = mid;
    }

    std::vector<double> shares;
    shares.reserve(weights.size());
    for (const double w : weights)
        shares.push_back(std::clamp(lambda_hi * w, lower, upper));
    return shares;
}

} // namespace

namespace kadoka::test_time {

/*
{
  "責務": "局面の難しさの未加工指標を 0 から 1 の難しさへ変換する",
  "処理": [
    "各指標の有限性と範囲を検証する",
    "candidate_gap_cp は 100 / (gap + 100) へ変換する",
    "policy_entropy と engine_disagreement はそのまま使う",
    "提供された要素の単純平均を返す。要素がなければ 0.5"
  ],
  "引数": { "indicators": "難しさの未加工指標" },
  "戻り値": "0 から 1 の難しさ（1 が最も難しい）",
  "副作用": "なし",
  "エラー": "非有限値、負の gap、範囲外の正規化値は std::invalid_argument",
  "補足": ["100 cp は confidence scorer の candidate_gap 基準と同じ"]
}
*/
double estimate_difficulty(const DifficultyIndicators& indicators) {
    require_finite_nonnegative(indicators.candidate_gap_cp, "candidate_gap_cp");
    require_probability(indicators.policy_entropy, "policy_entropy");
    require_probability(indicators.engine_disagreement, "engine_disagreement");

    std::vector<double> terms;
    if (indicators.candidate_gap_cp) {
        const double gap = *indicators.candidate_gap_cp;
        terms.push_back(100.0 / (gap + 100.0));
    }
    if (indicators.policy_entropy)
        terms.push_back(*indicators.policy_entropy);
    if (indicators.engine_disagreement)
        terms.push_back(*indicators.engine_disagreement);

    // 根拠がない局面は難しさを決められないため、中立値を返す
    if (terms.empty())
        return 0.5;
    const double sum = std::accumulate(terms.begin(), terms.end(), 0.0);
    return sum / static_cast<double>(terms.size());
}

/*
{
  "責務": "難しさから探索量の重みを線形に求める",
  "処理": [
    "規則と難しさを検証する",
    "easy_weight + (hard_weight - easy_weight) * difficulty を返す"
  ],
  "引数": {
    "difficulty": "0 から 1 の局面の難しさ",
    "policy": "重みの範囲を持つ配分規則"
  },
  "戻り値": "正の重み",
  "副作用": "なし",
  "エラー": "難しさの範囲外や非有限値、重みが正でない場合は std::invalid_argument"
}
*/
double difficulty_weight(const double difficulty, const BudgetPolicy& policy) {
    if (!std::isfinite(difficulty) || difficulty < 0.0 || difficulty > 1.0)
        throw std::invalid_argument("difficulty must be within [0, 1]");
    require_valid_policy(policy);
    return policy.easy_weight + (policy.hard_weight - policy.easy_weight) * difficulty;
}

/*
{
  "責務": "合計予算を局面ごとの重みに比例して配分し、下限と上限の範囲に収める",
  "処理": [
    "方針と入力を検証し、下限の合計が予算を超えれば拒否する",
    "λ を二分探索し、各局面の量を λ * 重み を下限と上限で挟んだ値にする",
    "小数の量を切り捨て、残りを小数部の大きい順（同順位は入力順）に 1 単位ずつ配る。上限に達した局面へは配らない",
    "切り捨て後の下限引き上げで合計が予算を超えた分は、下限を上回る局面から入力の後ろ順に減らす"
  ],
  "引数": {
    "difficulties": "局面ごとの難しさ（0 から 1）",
    "total_units": "全局面の合計予算（node数または ms）",
    "policy": "配分規則"
  },
  "戻り値": "入力順の配分量と合計",
  "副作用": "なし。同じ入力から同じ結果を返す",
  "エラー": "局面が空、方針が不正、難しさが範囲外、予算が 2^53 を超える、または下限の合計が total_units を超える場合は std::invalid_argument",
  "補足": [
    "上限の合計が total_units に届かない場合は予算を使い切らず、allocated_total が小さくなる",
    "浮動小数の誤差は整数化の段階で吸収する"
  ]
}
*/
BudgetAllocation allocate_budget(const std::vector<double>& difficulties, const std::uint64_t total_units,
                                 const BudgetPolicy& policy) {
    if (difficulties.empty())
        throw std::invalid_argument("difficulties must not be empty");
    require_valid_policy(policy);
    if (total_units > max_exact_units)
        throw std::invalid_argument("total_units must not exceed 2^53");

    const std::size_t count = difficulties.size();
    // 下限の合計が予算を超えると配分できないため、拒否する（count * min_units > total_units と同値）
    if (policy.min_units > total_units / count)
        throw std::invalid_argument("sum of min_units exceeds total_units");

    std::vector<double> weights;
    weights.reserve(count);
    for (const double difficulty : difficulties)
        weights.push_back(difficulty_weight(difficulty, policy));

    const auto lower = static_cast<double>(policy.min_units);
    const auto upper = static_cast<double>(policy.max_units);
    const auto total = static_cast<double>(total_units);
    const std::vector<double> shares = fractional_shares(weights, total, lower, upper);

    // 切り捨てした整数量。下限と上限の範囲に収める
    BudgetAllocation result;
    result.units.reserve(count);
    std::vector<double> fractions;
    fractions.reserve(count);
    for (const double share : shares) {
        const double floored = std::floor(share);
        const double clamped = std::clamp(floored, lower, upper);
        result.units.push_back(static_cast<std::uint64_t>(clamped));
        fractions.push_back(share - floored);
    }

    std::uint64_t sum = std::accumulate(result.units.begin(), result.units.end(), std::uint64_t{0});

    // 下限の切り上げで予算を超えた分は、下限より多く持つ局面から後ろの入力順に減らす
    for (std::size_t i = count; sum > total_units && i-- > 0;) {
        const std::uint64_t excess = sum - total_units;
        const std::uint64_t spare = result.units[i] > policy.min_units ? result.units[i] - policy.min_units : 0;
        const std::uint64_t cut = std::min(excess, spare);
        result.units[i] -= cut;
        sum -= cut;
    }

    // 残りは小数部の大きい順（同順位は入力順）に 1 単位ずつ配り、上限を超えない局面へだけ配る
    std::vector<std::size_t> order(count);
    for (std::size_t i = 0; i < count; ++i)
        order[i] = i;
    std::stable_sort(order.begin(), order.end(),
                     [&](const std::size_t lhs, const std::size_t rhs) { return fractions[lhs] > fractions[rhs]; });
    bool granted = true;
    while (sum < total_units && granted) {
        granted = false;
        for (const std::size_t i : order) {
            if (sum >= total_units)
                break;
            if (result.units[i] < policy.max_units) {
                ++result.units[i];
                ++sum;
                granted = true;
            }
        }
    }

    result.allocated_total = sum;
    return result;
}

} // namespace kadoka::test_time
