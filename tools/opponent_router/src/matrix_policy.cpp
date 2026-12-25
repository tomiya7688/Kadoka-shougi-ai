#include "kadoka/opponent/matrix_policy.hpp"

#include <cmath>
#include <stdexcept>
#include <string>

namespace kadoka::opponent {

namespace {

/*
{
  "責務": { "require_finite": "値が有限であることを検証する" },
  "処理": ["値が NaN または無限大でないことを確かめ、違えば例外にする"],
  "引数": { "value": "検査する値", "name": "エラーへ含める入力名" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "値が有限でない" }
}
*/
void require_finite(const double value, const char* name) {
    if (!std::isfinite(value))
        throw std::invalid_argument(std::string(name) + " は有限値でなければなりません");
}

/*
{
  "責務": { "validate_distribution": "相手の推定分布が確率分布として妥当かを検証する" },
  "処理": [
    "分布が空でないことを確かめる",
    "各値が有限かつ0以上であることを確かめる",
    "合計が1に許容誤差 1e-9 以内で一致することを確かめる"
  ],
  "引数": { "distribution": "検査する推定分布", "category_count": "利得表の列数（期待する長さ）" },
  "戻り値": {},
  "エラー": { "std::invalid_argument": "長さ不一致、負値、非有限値、合計が1でない" }
}
*/
void validate_distribution(const std::vector<double>& distribution, const std::size_t category_count) {
    if (distribution.size() != category_count)
        throw std::invalid_argument("推定分布の長さが利得表の列数と一致しません");
    double sum = 0.0;
    for (const double probability : distribution) {
        require_finite(probability, "推定確率");
        if (probability < 0.0)
            throw std::invalid_argument("推定確率は0以上でなければなりません");
        sum += probability;
    }
    if (std::fabs(sum - 1.0) > 1e-9)
        throw std::invalid_argument("推定分布の合計は1でなければなりません");
}

} /* namespace */

/*
{
  "責務": { "choose_matrix_policy": "自分の行動と相手の行動カテゴリの利得表から、robust 手と搾取手を純粋関数として求める。手の生成や対局は行わない" },
  "処理": [
    "利得表の形（行数1以上、各行の列数がカテゴリ数と一致）と有限性を検証する",
    "推定分布の長さ、各値の非負・有限、合計が1（許容誤差 1e-9）であることを検証する",
    "各行動について最悪利得 min_c U[a][c] を求め、最大の行動を robust 手とする（同値は小さい番号）",
    "各行動について期待利得 sum_c p[c] * U[a][c] を求め、最大の行動を搾取手とする（同値は小さい番号）"
  ],
  "引数": {
    "payoff": "payoff[a][c] は自分の行動 a を相手のカテゴリ c に対して行った時の自分の利得",
    "opponent_distribution": "相手のカテゴリの推定確率"
  },
  "戻り値": { "MatrixPolicyChoice": "robust 手と搾取手の番号と評価値" },
  "エラー": { "std::invalid_argument": "利得表が空、行の長さ不一致、非有限値、分布の長さ・値・合計が不正" }
}
*/
MatrixPolicyChoice choose_matrix_policy(const std::vector<std::vector<double>>& payoff,
                                        const std::vector<double>& opponent_distribution) {
    if (payoff.empty())
        throw std::invalid_argument("利得表には行動が1つ以上必要です");
    const std::size_t category_count = payoff.front().size();
    if (category_count == 0)
        throw std::invalid_argument("利得表には相手のカテゴリが1つ以上必要です");
    for (const auto& row : payoff) {
        if (row.size() != category_count)
            throw std::invalid_argument("利得表の各行の列数が一致しません");
        for (const double value : row)
            require_finite(value, "利得");
    }
    validate_distribution(opponent_distribution, category_count);

    MatrixPolicyChoice choice;
    bool first = true;
    for (std::size_t action = 0; action < payoff.size(); ++action) {
        double worst = payoff[action][0];
        double expected = 0.0;
        for (std::size_t category = 0; category < category_count; ++category) {
            const double value = payoff[action][category];
            if (value < worst)
                worst = value;
            expected += opponent_distribution[category] * value;
        }
        // 同値の時は先に見た（小さい番号の）行動を残す。
        if (first || worst > choice.robust_value) {
            choice.robust_action = action;
            choice.robust_value = worst;
        }
        if (first || expected > choice.exploit_value) {
            choice.exploit_action = action;
            choice.exploit_value = expected;
        }
        first = false;
    }
    return choice;
}

} /* namespace kadoka::opponent */
