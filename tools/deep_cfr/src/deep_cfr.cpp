#include "kadoka/deep_cfr/deep_cfr.hpp"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <stdexcept>

namespace kadoka::deep_cfr {
namespace {

/* {
  "責務": "require_finite: 値が有限であることを確かめ、そうでなければ例外を送出する",
  "処理": ["1: 値が NaN または無限大なら例外", "2: それ以外は何もしない"],
  "引数": {"value": "検査する値", "message": "例外の文言"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "有限でなければ std::invalid_argument"
} */
void require_finite(const double value, const char* message) {
    if (!std::isfinite(value))
        throw std::invalid_argument(message);
}

/* {
  "責務": "require_same_size: 2つの列の長さが一致することを確かめる",
  "処理": ["1: 長さが異なれば例外", "2: 一致すれば何もしない"],
  "引数": {"lhs": "左の列の長さ", "rhs": "右の列の長さ", "message": "例外の文言"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "長さが異なれば std::invalid_argument"
} */
void require_same_size(const std::size_t lhs, const std::size_t rhs, const char* message) {
    if (lhs != rhs)
        throw std::invalid_argument(message);
}

/* {
  "責務": "normalize_or_uniform: 非負の重みを合計で割って確率にする。合計が0なら一様分布にする",
  "処理": ["1: 合計を求める", "2: 合計が正なら各要素を合計で割る", "3: 合計が0なら各要素を 1/n にする"],
  "引数": {"weights": "非負の重み（空でないこと）"},
  "戻り値": "確率（合計1）",
  "副作用": "なし",
  "エラー": "なし（呼び出し側が空でないことを保証する）"
} */
std::vector<double> normalize_or_uniform(const std::vector<double>& weights) {
    const double total = std::accumulate(weights.begin(), weights.end(), 0.0);
    std::vector<double> result(weights.size(), 1.0 / static_cast<double>(weights.size()));
    if (total > 0.0) {
        for (std::size_t i = 0; i < weights.size(); ++i)
            result[i] = weights[i] / total;
    }
    return result;
}

} /* namespace */

/* {
  "責務": "InfoSetAccumulator の行動数指定コンストラクタ。累積量を0で確保する",
  "処理": ["1: action_count が0なら例外", "2: regret_sum と strategy_sum を action_count 個の0にする"],
  "引数": {"action_count": "行動数（1以上）"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "action_count が0なら std::invalid_argument"
} */
InfoSetAccumulator::InfoSetAccumulator(const std::size_t action_count)
    : regret_sum(action_count, 0.0), strategy_sum(action_count, 0.0) {
    if (action_count == 0)
        throw std::invalid_argument("InfoSetAccumulator: 行動数は1以上が必要です");
}

/* {
  "責務": "regret_matching: 正の後悔に比例した戦略を作る。正の後悔が無ければ一様にする",
  "処理": [
    "1: 空、または非有限の値があれば例外",
    "2: max(R(a), 0) を集める",
    "3: normalize_or_uniform で確率にする"
  ],
  "引数": {"regrets": "行動ごとの累積後悔"},
  "戻り値": "行動ごとの確率（合計1）",
  "副作用": "なし",
  "エラー": "空、または NaN・無限大を含むなら std::invalid_argument"
} */
std::vector<double> regret_matching(const std::span<const double> regrets) {
    if (regrets.empty())
        throw std::invalid_argument("regret_matching: 行動が1つも無い");
    std::vector<double> positive(regrets.size(), 0.0);
    for (std::size_t i = 0; i < regrets.size(); ++i) {
        require_finite(regrets[i], "regret_matching: 後悔が有限ではない");
        positive[i] = std::max(regrets[i], 0.0);
    }
    return normalize_or_uniform(positive);
}

/* {
  "責務": "add_regret: 行動ごとの瞬間後悔 reach * (v(a) - v_node) を累積後悔に加える",
  "処理": [
    "1: 値の数と行動数の不一致、reach の負・非有限、値の非有限を検査する",
    "2: 各行動について regret_sum[a] += reach * (action_values[a] - node_value)"
  ],
  "引数": {
    "acc": "累積先の情報集合",
    "action_values": "行動ごとの価値",
    "node_value": "局面の価値",
    "reach": "counterfactual reach（0以上）"
  },
  "戻り値": "なし",
  "副作用": "acc.regret_sum を書き換える",
  "エラー": "サイズ不一致・負または非有限の reach・非有限の値なら std::invalid_argument"
} */
void add_regret(InfoSetAccumulator& acc, const std::span<const double> action_values, const double node_value,
                const double reach) {
    require_same_size(acc.regret_sum.size(), action_values.size(), "add_regret: 行動数と価値の数が一致しない");
    require_finite(node_value, "add_regret: 局面の価値が有限ではない");
    require_finite(reach, "add_regret: reach が有限ではない");
    if (reach < 0.0)
        throw std::invalid_argument("add_regret: reach は0以上が必要");
    for (std::size_t i = 0; i < action_values.size(); ++i) {
        require_finite(action_values[i], "add_regret: 行動の価値が有限ではない");
        acc.regret_sum[i] += reach * (action_values[i] - node_value);
    }
}

/* {
  "責務": "add_strategy: 現在の戦略を weight 倍して平均戦略の累積に加える",
  "処理": [
    "1: 戦略の長さの不一致、weight の負・非有限、戦略の非有限を検査する",
    "2: 各行動について strategy_sum[a] += weight * strategy[a]"
  ],
  "引数": {
    "acc": "累積先の情報集合",
    "strategy": "現在の戦略",
    "weight": "反復の重み（0以上）"
  },
  "戻り値": "なし",
  "副作用": "acc.strategy_sum を書き換える",
  "エラー": "サイズ不一致・負または非有限の weight・非有限の戦略なら std::invalid_argument"
} */
void add_strategy(InfoSetAccumulator& acc, const std::span<const double> strategy, const double weight) {
    require_same_size(acc.strategy_sum.size(), strategy.size(), "add_strategy: 行動数と戦略の長さが一致しない");
    require_finite(weight, "add_strategy: weight が有限ではない");
    if (weight < 0.0)
        throw std::invalid_argument("add_strategy: weight は0以上が必要");
    for (std::size_t i = 0; i < strategy.size(); ++i) {
        require_finite(strategy[i], "add_strategy: 戦略の値が有限ではない");
        acc.strategy_sum[i] += weight * strategy[i];
    }
}

/* {
  "責務": "average_strategy: 重み付き平均戦略 S(a) / sum S を返す",
  "処理": ["1: strategy_sum を normalize_or_uniform で確率にする（合計0なら一様）"],
  "引数": {"acc": "情報集合の累積量"},
  "戻り値": "行動ごとの平均戦略（合計1）",
  "副作用": "なし",
  "エラー": "なし"
} */
std::vector<double> average_strategy(const InfoSetAccumulator& acc) {
    return normalize_or_uniform(acc.strategy_sum);
}

/* {
  "責務": "expected_value: 戦略と行動価値の内積から局面の価値を求める",
  "処理": ["1: 長さが一致しなければ例外", "2: sum_a sigma(a) v(a) を計算して返す"],
  "引数": {"strategy": "行動ごとの確率", "action_values": "行動ごとの価値"},
  "戻り値": "期待価値",
  "副作用": "なし",
  "エラー": "サイズ不一致なら std::invalid_argument"
} */
double expected_value(const std::span<const double> strategy, const std::span<const double> action_values) {
    require_same_size(strategy.size(), action_values.size(), "expected_value: 戦略と価値の長さが一致しない");
    double value = 0.0;
    for (std::size_t i = 0; i < strategy.size(); ++i)
        value += strategy[i] * action_values[i];
    return value;
}

/* {
  "責務": "linear_iteration_weight: linear averaging の重み t（反復番号）を返す",
  "処理": ["1: iteration が1未満なら例外", "2: iteration を double にして返す"],
  "引数": {"iteration": "1から始まる反復番号"},
  "戻り値": "重み（反復番号と同じ値）",
  "副作用": "なし",
  "エラー": "iteration が1未満なら std::invalid_argument"
} */
double linear_iteration_weight(const std::int64_t iteration) {
    if (iteration < 1)
        throw std::invalid_argument("linear_iteration_weight: 反復番号は1以上が必要");
    return static_cast<double>(iteration);
}

} /* namespace kadoka::deep_cfr */
