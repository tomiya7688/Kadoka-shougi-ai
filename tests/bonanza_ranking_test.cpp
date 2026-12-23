#include "kadoka/bonanza_ranking/ranking_loss.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::bonanza_ranking::kDefaultL2;
using kadoka::bonanza_ranking::kDefaultTau;
using kadoka::bonanza_ranking::linear_evaluate;
using kadoka::bonanza_ranking::pairwise_objective;
using kadoka::bonanza_ranking::pairwise_ranking_loss;
using kadoka::bonanza_ranking::pairwise_slope;
using kadoka::bonanza_ranking::pairwise_weight_gradient;
using kadoka::bonanza_ranking::sigmoid;
using kadoka::bonanza_ranking::softplus;

/* {
  "責務": "条件が偽なら失敗理由を付けて例外を送出する（Releaseでも検査する）",
  "処理": ["1: 条件が偽なら runtime_error を送出する"],
  "引数": {"condition": "期待する条件", "message": "失敗理由"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "条件が偽なら runtime_error"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "2つの実数が許容誤差内で等しいかを判定する",
  "処理": ["1: 差の絶対値を許容誤差と比べる"],
  "引数": {"a": "比較する値", "b": "比較する値", "tolerance": "許容誤差"},
  "戻り値": "許容誤差内なら true",
  "副作用": "なし",
  "エラー": "なし"
} */
bool near(const double a, const double b, const double tolerance) {
    return std::fabs(a - b) <= tolerance;
}

/* {
  "責務": "例外が送出されることを確かめる",
  "処理": ["1: 関数を実行し、invalid_argument が出なければ失敗とする"],
  "引数": {"action": "実行する処理", "message": "失敗理由"},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "例外が出なければ runtime_error"
} */
template <typename Action> void require_invalid(Action action, const std::string& message) {
    bool thrown = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, message);
}

/* {
  "責務": "softplus と sigmoid の基本値と、大きい値・小さい値での有限性を検証する",
  "処理": ["1: 0での既知の値を確かめる", "2: 大きい値と小さい値で溢れず有限であることを確かめる", "3: 非有限入力を拒否する"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "検証に失敗すると runtime_error"
} */
void test_softplus_and_sigmoid() {
    require(near(softplus(0.0), std::log(2.0), 1e-12), "softplus(0) must be log 2");
    require(near(sigmoid(0.0), 0.5, 1e-12), "sigmoid(0) must be 0.5");
    require(near(softplus(1000.0), 1000.0, 1e-9), "softplus must be finite for large x");
    require(std::isfinite(softplus(-1000.0)) && softplus(-1000.0) >= 0.0,
            "softplus must stay non-negative for small x");
    require(near(sigmoid(1000.0), 1.0, 1e-12), "sigmoid must saturate at 1");
    require(std::isfinite(sigmoid(-1000.0)) && near(sigmoid(-1000.0), 0.0, 1e-12),
            "sigmoid must stay finite for small x");
    require_invalid([] { static_cast<void>(softplus(std::numeric_limits<double>::quiet_NaN())); },
                    "softplus must reject NaN");
    require_invalid([] { static_cast<void>(sigmoid(std::numeric_limits<double>::infinity())); },
                    "sigmoid must reject infinity");
}

/* {
  "責務": "順位損失が教師手の評価の高さに対して単調で、勾配係数が数値微分と一致することを検証する",
  "処理": ["1: 教師手が高い時の損失が低い時より小さいことを確かめる", "2: 勾配係数を数値微分と比べる", "3: 0での値と無効な tau を確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "検証に失敗すると runtime_error"
} */
void test_pairwise_loss_and_slope() {
    const double tau = kDefaultTau;
    require(pairwise_ranking_loss(1.0, 0.0, tau) < pairwise_ranking_loss(0.0, 1.0, tau),
            "teacher higher than alternative must give smaller loss");
    require(near(pairwise_ranking_loss(0.0, 0.0, tau), std::log(2.0), 1e-12), "equal values must give log 2");
    require(near(pairwise_slope(0.0, 0.0, tau), 0.5 / tau, 1e-12), "slope at equal values must be 0.5 / tau");

    /* 代替手側の勾配係数を数値微分と比べる。 */
    const double alt = 0.3;
    const double teacher = -0.2;
    const double h = 1e-6;
    const double numeric =
        (pairwise_ranking_loss(teacher, alt + h, 0.5) - pairwise_ranking_loss(teacher, alt - h, 0.5)) / (2.0 * h);
    require(near(numeric, pairwise_slope(teacher, alt, 0.5), 1e-6), "slope must match numeric derivative");

    require_invalid([] { static_cast<void>(pairwise_ranking_loss(0.0, 0.0, 0.0)); }, "tau 0 must be rejected");
    require_invalid([] { static_cast<void>(pairwise_slope(0.0, 0.0, -1.0)); }, "negative tau must be rejected");
}

/* {
  "責務": "線形評価が内積と一致し、長さの違いを拒否することを検証する",
  "処理": ["1: 既知の値の内積を確かめる", "2: 長さの違いを拒否する"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "検証に失敗すると runtime_error"
} */
void test_linear_evaluate() {
    const std::vector<double> w{1.0, -2.0, 0.5};
    const std::vector<double> phi{3.0, 1.0, 4.0};
    require(near(linear_evaluate(w, phi), 3.0 - 2.0 + 2.0, 1e-12), "linear evaluation must be the dot product");
    const std::vector<double> short_phi{1.0};
    require_invalid([&] { static_cast<void>(linear_evaluate(w, short_phi)); }, "length mismatch must be rejected");
}

/* {
  "責務": "重みの勾配が目的関数の数値微分と一致し、勾配降下で目的関数が下がることを検証する",
  "処理": ["1: 各重みについて中心差分と比べる", "2: 小さい歩で降下すると目的関数が下がることを確かめる", "3: 教師と代替の入替で損失が増えることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "検証に失敗すると runtime_error"
} */
void test_weight_gradient() {
    const std::vector<double> w{0.4, -0.1, 0.25};
    const std::vector<double> teacher{1.0, 0.0, -1.0};
    const std::vector<double> alternative{0.5, 1.0, 0.5};
    const double tau = 0.7;
    const double l2 = 0.01;

    const std::vector<double> grad = pairwise_weight_gradient(w, teacher, alternative, tau, l2);
    require(grad.size() == w.size(), "gradient must have the weight length");
    const double h = 1e-6;
    for (std::size_t i = 0; i < w.size(); ++i) {
        std::vector<double> plus = w;
        std::vector<double> minus = w;
        plus[i] += h;
        minus[i] -= h;
        const double numeric = (pairwise_objective(plus, teacher, alternative, tau, l2) -
                                pairwise_objective(minus, teacher, alternative, tau, l2)) /
                               (2.0 * h);
        require(near(grad[i], numeric, 1e-6), "gradient must match numeric derivative at index " + std::to_string(i));
    }

    /* 小さい勾配降下で目的関数が下がることを確かめる。 */
    std::vector<double> stepped = w;
    for (std::size_t i = 0; i < w.size(); ++i)
        stepped[i] -= 0.05 * grad[i];
    require(pairwise_objective(stepped, teacher, alternative, tau, l2) <
                pairwise_objective(w, teacher, alternative, tau, l2),
            "a descent step must lower the objective");

    /* 現在は代替手の評価が高いので、入れ替えて高い側を教師にすると損失は下がる（符号の検査）。 */
    require(pairwise_objective(w, alternative, teacher, tau, 0.0) <
                pairwise_objective(w, teacher, alternative, tau, 0.0),
            "putting the higher-valued side as teacher must lower the loss");

    require_invalid([&] { static_cast<void>(pairwise_weight_gradient(w, teacher, alternative, tau, -1.0)); },
                    "negative l2 must be rejected");
    require_invalid([&] { static_cast<void>(pairwise_objective(w, teacher, alternative, 0.0, l2)); },
                    "tau 0 must be rejected");
    const std::vector<double> nan_features{1.0, std::numeric_limits<double>::quiet_NaN(), 0.0};
    require_invalid([&] { static_cast<void>(pairwise_objective(w, nan_features, alternative, tau, l2)); },
                    "NaN feature must be rejected");
}

/* {
  "責務": "既定値が学習レシピの既定と一致することを検証する",
  "処理": ["1: tau の既定が1であることを確かめる", "2: L2係数の既定が1e-4であることを確かめる"],
  "引数": {},
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "検証に失敗すると runtime_error"
} */
void test_defaults() {
    require(near(kDefaultTau, 1.0, 0.0), "default tau must be 1");
    require(near(kDefaultL2, 1e-4, 0.0), "default l2 must be 1e-4");
}

} // namespace

/* {
  "責務": "桐川南の順位損失と線形評価の勾配を検証するテストを実行する",
  "処理": ["1: 各検証を順に実行する", "2: 失敗があれば理由を表示して非0で終わる"],
  "引数": {},
  "戻り値": "終了コード（成功0、失敗1）",
  "副作用": "失敗理由を標準エラーへ出す",
  "エラー": "例外は捕まえて失敗として扱う"
} */
int main() {
    try {
        test_softplus_and_sigmoid();
        test_pairwise_loss_and_slope();
        test_linear_evaluate();
        test_weight_gradient();
        test_defaults();
    } catch (const std::exception& error) {
        std::cerr << "bonanza_ranking_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "bonanza_ranking_test passed\n";
    return 0;
}
