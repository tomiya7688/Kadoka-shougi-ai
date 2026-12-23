#include "kadoka/regret_decomposition/regret_decomposition.hpp"

#include "kadoka/minimax_regret/minimax_regret.hpp"

#include <cmath>
#include <stdexcept>
#include <string>
#include <unordered_set>

namespace kadoka::regret_decomposition {

namespace {

/* {
  "責務": "値が有限かつ0以上かを判定する",
  "処理": [
    "有限性を確かめる",
    "負でないことを確かめる"
  ],
  "引数": {
    "value": "判定する値"
  },
  "戻り値": {
    "ok": "有限かつ0以上ならtrue"
  },
  "副作用": [],
  "エラー": []
} */
bool is_finite_non_negative(const double value) {
    // 非有限値（NaN・無限大）は比較が不定になるため先に除く。
    return std::isfinite(value) && value >= 0.0;
}

} // namespace

/* {
  "責務": "実際に指した手の悪手の損失（後悔）を、後知恵の最善との差として求める",
  "処理": [
    "realized_regret で差を求める",
    "差が負なら拒否する"
  ],
  "引数": {
    "hindsight_best_value": "後知恵の最善の評価値",
    "played_value": "実際に指した手の評価値"
  },
  "戻り値": {
    "loss": "損失"
  },
  "副作用": [],
  "エラー": [
    "非有限の値、または差が負なら std::invalid_argument"
  ]
} */
double total_loss_of_move(const double hindsight_best_value, const double played_value) {
    const double loss = kadoka::minimax_regret::realized_regret(hindsight_best_value, played_value);
    // 損失は0以上の値として扱う。負の差は後知恵の最善の定義と矛盾するため拒否する。
    if (loss < 0.0)
        throw std::invalid_argument("loss must be non-negative");
    return loss;
}

/* {
  "責務": "寄与の一覧が分解の契約を満たすか検査する",
  "処理": [
    "損失と許容誤差を確かめる",
    "各寄与の名前と値を確かめる",
    "寄与の合計と損失の差を許容誤差と比べる"
  ],
  "引数": {
    "total_loss": "分解する損失",
    "contributions": "要因ごとの寄与",
    "config": "許容誤差"
  },
  "戻り値": {},
  "副作用": [],
  "エラー": [
    "契約違反なら std::invalid_argument"
  ]
} */
void validate_decomposition(const double total_loss, const std::span<const FactorContribution> contributions,
                            const DecompositionConfig& config) {
    if (!is_finite_non_negative(total_loss))
        throw std::invalid_argument("total loss must be finite and non-negative");
    if (!is_finite_non_negative(config.tolerance))
        throw std::invalid_argument("tolerance must be finite and non-negative");

    // 同じ名前の寄与が2つあると割合の対応が曖昧になるため、名前の重複を拒否する。
    std::unordered_set<std::string> names;
    double sum = 0.0;
    for (const FactorContribution& contribution : contributions) {
        if (contribution.factor.empty())
            throw std::invalid_argument("factor name must not be empty");
        if (!names.insert(contribution.factor).second)
            throw std::invalid_argument("factor name must be unique");
        if (!is_finite_non_negative(contribution.value))
            throw std::invalid_argument("contribution value must be finite and non-negative");
        sum += contribution.value;
    }

    // 寄与の合計が損失と許容誤差の範囲で一致することを確かめる。
    if (std::abs(sum - total_loss) > config.tolerance)
        throw std::invalid_argument("sum of contributions must match total loss");
}

/* {
  "責務": "損失全体に占める各要因の割合を求める",
  "処理": [
    "寄与を検査する",
    "寄与の合計が0なら空を返す",
    "各寄与を寄与の合計で割る"
  ],
  "引数": {
    "total_loss": "分解する損失",
    "contributions": "要因ごとの寄与",
    "config": "許容誤差"
  },
  "戻り値": {
    "shares": "要因ごとの割合（入力と同じ順序）"
  },
  "副作用": [],
  "エラー": [
    "契約違反なら std::invalid_argument"
  ]
} */
std::vector<FactorShare> compute_shares(const double total_loss,
                                        const std::span<const FactorContribution> contributions,
                                        const DecompositionConfig& config) {
    validate_decomposition(total_loss, contributions, config);

    double sum = 0.0;
    for (const FactorContribution& contribution : contributions)
        sum += contribution.value;

    // 寄与が全て0なら割合を定義できないため、空の結果を返す。
    if (sum == 0.0)
        return {};

    // 割合は寄与の合計で割るため、許容誤差内の差があっても合計は1になる。
    std::vector<FactorShare> shares;
    shares.reserve(contributions.size());
    for (const FactorContribution& contribution : contributions)
        shares.push_back(FactorShare{contribution.factor, contribution.value / sum});
    return shares;
}

} // namespace kadoka::regret_decomposition
