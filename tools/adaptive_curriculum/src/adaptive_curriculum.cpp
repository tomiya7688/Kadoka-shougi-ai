#include "kadoka/curriculum/adaptive_curriculum.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace kadoka::curriculum {

namespace {

// 浮動小数の比較の許容誤差（下限の判定と合計の正規化に使う）。
constexpr double kTolerance = 1e-9;

/* {
  "責務": "[require_finite: 値が有限であることを確認する]",
  "処理": ["1: 有限でなければ例外にする"],
  "引数": {"value": "検査する値", "what": "エラー文に載せる名前"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "有限でない場合は std::invalid_argument",
  "補足": "NaN と無限大を入力段階で弾き、配分の合計が壊れないようにする"
} */
void require_finite(const double value, const char* what) {
    if (!std::isfinite(value))
        throw std::invalid_argument(std::string(what) + " は有限値です");
}

/* {
  "責務": "[validate_policy: 配分の方針が範囲内かを確認する]",
  "処理": ["1: 下限が 0 以上で、分布数を掛けた値が 1 以下か確認する", "2: 慣性が 0 から 1 の範囲か確認する"],
  "引数": {"policy": "検査する方針", "source_count": "分布数"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "範囲外なら std::invalid_argument",
  "補足": "下限の合計が 1 を超えると配分が作れないため拒否する"
} */
void validate_policy(const CurriculumPolicy& policy, const std::size_t source_count) {
    require_finite(policy.min_share, "min_share");
    require_finite(policy.inertia, "inertia");
    if (policy.min_share < 0.0)
        throw std::invalid_argument("min_share は 0 以上です");
    if (policy.min_share * static_cast<double>(source_count) > 1.0 + kTolerance)
        throw std::invalid_argument("min_share × 分布数 は 1 以下です");
    if (policy.inertia < 0.0 || policy.inertia > 1.0)
        throw std::invalid_argument("inertia は 0 以上 1 以下です");
}

} // namespace

/* {
  "責務": "[aggregate_gains: 観測の改善量を分布ごとに平均し、観測数と合わせて返す]",
  "処理": [
    "1: source_count を 1 以上と確認し、各観測の添字と改善量を検証する",
    "2: 分布ごとに改善量の合計と観測数を数える",
    "3: 観測がある分布は平均を、無い分布は 0 を返す"
  ],
  "引数": {
    "observations": "観測の列（空でよい）",
    "source_count": "分布の数"
  },
  "戻り値": {"gains": "分布の添字順の集計結果（要素数は source_count）"},
  "副作用": "なし",
  "エラー": "source_count が 0、添字が範囲外、改善量が有限でない場合は std::invalid_argument",
  "補足": "同じ入力なら同じ結果を返す。観測が無い分布は改善量 0 と数えるため、効きが確認できていない分布は改善量の正の分布より多く配分されない"
} */
std::vector<SourceGain> aggregate_gains(std::span<const GainObservation> observations, const std::size_t source_count) {
    if (source_count == 0)
        throw std::invalid_argument("分布数は 1 以上です");
    std::vector<double> sums(source_count, 0.0);
    std::vector<SourceGain> gains(source_count);
    for (const GainObservation& observation : observations) {
        if (observation.source >= source_count)
            throw std::invalid_argument("観測の分布の添字が範囲外です");
        require_finite(observation.improvement, "improvement");
        sums[observation.source] += observation.improvement;
        gains[observation.source].observations += 1;
    }
    for (std::size_t i = 0; i < source_count; ++i) {
        if (gains[i].observations > 0)
            gains[i].mean_improvement = sums[i] / static_cast<double>(gains[i].observations);
    }
    return gains;
}

/* {
  "責務": "[allocate_shares: 分布ごとの集計結果から、次に学ぶ割合（合計 1）を下限付きで配分する]",
  "処理": [
    "1: 方針と集計結果を検証する（分布数 1 以上、下限×分布数 が 1 以下、慣性が 0 から 1）",
    "2: 各分布の効きとして平均改善量の正の部分を使う（観測が無い分布は 0）",
    "3: 全分布へ下限を配り、残りを効きの比例で配る（効きの合計が 0 なら均等に配る）",
    "4: 前回配分が与えられていれば、前回配分と慣性で混ぜる（下限は保たれる）"
  ],
  "引数": {
    "gains": "aggregate_gains の結果（分布の添字順）",
    "policy": "配分の下限と慣性",
    "previous_shares": "前回の配分（空なら慣性を使わない。与える場合は gains と同じ要素数で、各要素が下限以上の有限値）"
  },
  "戻り値": {"shares": "分布の添字順の割合。各要素は下限以上で、合計は 1"},
  "副作用": "なし",
  "エラー": "分布数が 0、方針が範囲外、集計や前回配分が不正（要素数違い・有限でない・下限未満）の場合は std::invalid_argument",
  "補足": "下限により、一時的に効いた分布へ全量を振ることはない。配分の判断は学習の実行結果に依存せず、同じ入力なら同じ配分を返す"
} */
std::vector<double> allocate_shares(std::span<const SourceGain> gains, const CurriculumPolicy& policy,
                                    std::span<const double> previous_shares) {
    const std::size_t n = gains.size();
    if (n == 0)
        throw std::invalid_argument("分布数は 1 以上です");
    validate_policy(policy, n);

    // 効きは正の平均改善量だけを使う。観測が無い分布は効き 0 として扱う。
    std::vector<double> effect(n, 0.0);
    double effect_total = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        require_finite(gains[i].mean_improvement, "mean_improvement");
        if (gains[i].observations > 0)
            effect[i] = std::max(0.0, gains[i].mean_improvement);
        effect_total += effect[i];
    }

    // 全分布へ下限を配り、残りを効きに比例して配る。効きが無ければ残りも均等に配る。
    const double floor_share = policy.min_share;
    const double remainder = std::max(0.0, 1.0 - floor_share * static_cast<double>(n));
    std::vector<double> proposed(n, 0.0);
    for (std::size_t i = 0; i < n; ++i) {
        const double extra =
            effect_total > 0.0 ? remainder * effect[i] / effect_total : remainder / static_cast<double>(n);
        proposed[i] = floor_share + extra;
    }

    if (previous_shares.empty())
        return proposed;

    // 前回配分との慣性で混ぜ、急な偏りを抑える。前回配分も下限以上でなければ拒否する。
    if (previous_shares.size() != n)
        throw std::invalid_argument("前回配分の要素数は分布数と同じにします");
    double previous_total = 0.0;
    for (const double share : previous_shares) {
        require_finite(share, "previous_shares");
        if (share < 0.0)
            throw std::invalid_argument("前回配分は 0 以上です");
        previous_total += share;
    }
    if (previous_total <= 0.0)
        throw std::invalid_argument("前回配分の合計は正の値です");

    std::vector<double> shares(n, 0.0);
    for (std::size_t i = 0; i < n; ++i) {
        const double previous = previous_shares[i] / previous_total;
        if (previous + kTolerance < floor_share)
            throw std::invalid_argument("前回配分が下限を下回っています");
        shares[i] = (1.0 - policy.inertia) * proposed[i] + policy.inertia * previous;
    }
    return shares;
}

} // namespace kadoka::curriculum
