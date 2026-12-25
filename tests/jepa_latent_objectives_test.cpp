#include "kadoka/jepa_latent/latent_objectives.hpp"

#include <cmath>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::jepa_latent::collapse_statistics;
using kadoka::jepa_latent::CollapseStats;
using kadoka::jepa_latent::ema_update;
using kadoka::jepa_latent::kVarianceEpsilon;
using kadoka::jepa_latent::prediction_loss;

/* {"責務": "require: 試験の条件が偽なら失敗理由を報告する", "処理": ["1: 条件が偽なら例外を送出する"], "引数": {"condition": "期待条件", "message": "失敗理由"}, "戻り値": {}, "副作用": "なし", "エラー": "期待条件が偽なら runtime_error"} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {"責務": "near: 2つの実数が許容誤差内で等しいかを判定する", "処理": ["1: 差の絶対値が tol 以下か調べる"], "引数": {"a": "値", "b": "値", "tol": "許容誤差"}, "戻り値": {"near": "許容誤差内ならtrue"}, "副作用": "なし", "エラー": "なし"} */
bool near(const double a, const double b, const double tol = 1e-9) {
    return std::fabs(a - b) <= tol;
}

/* {"責務": "expect_throw: 例外が送出されることを検査する", "処理": ["1: 関数を呼び、std::invalid_argument が出るか調べる"], "引数": {"fn": "呼び出す処理", "message": "失敗理由"}, "戻り値": {}, "副作用": "なし", "エラー": "例外が出なければ runtime_error"} */
template <typename Fn> void expect_throw(Fn fn, const std::string& message) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* {"責務": "test_ema_update: EMA更新の式、境界の減衰率、不正入力を検証する", "処理": ["1: 0.5 の減衰で中間値を確かめる", "2: 減衰率 1 と 0 の境界を確かめる", "3: 長さ違いと範囲外の減衰率で例外を確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "条件が偽なら runtime_error"} */
void test_ema_update() {
    std::vector<double> target{0.0, 10.0};
    const std::vector<double> online{1.0, 2.0};
    ema_update(target, online, 0.5);
    require(near(target[0], 0.5) && near(target[1], 6.0), "ema_update: 中間値が式と一致しない");

    std::vector<double> keep{3.0, -4.0};
    ema_update(keep, online, 1.0);
    require(near(keep[0], 3.0) && near(keep[1], -4.0), "ema_update: decay=1 で教師が変わった");

    std::vector<double> copy{3.0, -4.0};
    ema_update(copy, online, 0.0);
    require(near(copy[0], 1.0) && near(copy[1], 2.0), "ema_update: decay=0 で online の値に一致しない");

    std::vector<double> short_target{0.0};
    expect_throw([&] { ema_update(short_target, online, 0.5); }, "ema_update: 長さ違いを検出しない");
    expect_throw([&] { ema_update(target, online, 1.5); }, "ema_update: decay > 1 を検出しない");
    expect_throw([&] { ema_update(target, online, -0.1); }, "ema_update: decay < 0 を検出しない");
    expect_throw([&] { ema_update(target, online, std::nan("")); }, "ema_update: NaN の decay を検出しない");
}

/* {"責務": "test_prediction_loss: 二乗誤差の和と長さ違いを検証する", "処理": ["1: 既知の値で和を確かめる", "2: 長さ違いで例外を確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "条件が偽なら runtime_error"} */
void test_prediction_loss() {
    const std::vector<double> predicted{1.0, 2.0};
    const std::vector<double> target{0.0, 0.0};
    require(near(prediction_loss(predicted, target), 5.0), "prediction_loss: 二乗誤差の和が一致しない");
    require(near(prediction_loss(target, target), 0.0), "prediction_loss: 同一入力で0にならない");
    expect_throw([&] { (void)prediction_loss(predicted, std::vector<double>{0.0}); },
                 "prediction_loss: 長さ違いを検出しない");
}

/* {"責務": "test_collapse_constant: 全行が同じ値の崩壊した表現で、分散の違反量が最大になることを検証する", "処理": ["1: 標準偏差が sqrt(kVarianceEpsilon) になることを確かめる", "2: 分散の違反量が gamma - sqrt(eps) になることを確かめる", "3: 共分散の罰則が0になることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "条件が偽なら runtime_error"} */
void test_collapse_constant() {
    const std::vector<std::vector<double>> batch{{2.0, -1.0}, {2.0, -1.0}, {2.0, -1.0}};
    const CollapseStats stats = collapse_statistics(batch, 1.0);
    const double expected_std = std::sqrt(kVarianceEpsilon);
    require(stats.stddev.size() == 2 && near(stats.stddev[0], expected_std) && near(stats.stddev[1], expected_std),
            "collapse: 定数入力の標準偏差が一致しない");
    require(near(stats.variance_hinge, 1.0 - expected_std), "collapse: 分散の違反量が一致しない");
    require(near(stats.covariance_penalty, 0.0), "collapse: 定数入力の共分散罰則が0でない");
}

/* {"責務": "test_collapse_decorrelated: 無相関で分散が十分な入力では両方の罰則が0になることを検証する", "処理": ["1: 単位ベクトルの対称な組で共分散が0になることを確かめる", "2: 分散が gamma 以上なら分散の違反量が0になることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "条件が偽なら runtime_error"} */
void test_collapse_decorrelated() {
    const std::vector<std::vector<double>> batch{{1.0, 0.0}, {-1.0, 0.0}, {0.0, 1.0}, {0.0, -1.0}};
    // 分散は 2/3 なので gamma = 0.5 なら違反はない
    const CollapseStats stats = collapse_statistics(batch, 0.5);
    require(near(stats.covariance_penalty, 0.0), "collapse: 無相関の入力で共分散罰則が0でない");
    require(near(stats.variance_hinge, 0.0, 1e-3), "collapse: 分散が十分なのに違反量が出た");
}

/* {"責務": "test_collapse_correlated: 完全相関の入力で共分散の罰則が既知の値になることを検証する", "処理": ["1: 2行の [1,1]、[-1,-1] で不偏共分散を計算し、非対角の二乗和を次元数で割った値を確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "条件が偽なら runtime_error"} */
void test_collapse_correlated() {
    const std::vector<std::vector<double>> batch{{1.0, 1.0}, {-1.0, -1.0}};
    // 不偏分散 = 2、共分散 = 2。非対角は 2 つ、二乗和 8、次元数 2 で割って 4
    const CollapseStats stats = collapse_statistics(batch, 1.0);
    require(near(stats.covariance_penalty, 4.0), "collapse: 完全相関の共分散罰則が一致しない");
}

/* {"責務": "test_collapse_invalid: 不正な入力（行数不足、次元0、長さ違い、非有限値、負の gamma）で例外になることを検証する", "処理": ["1: 各不正入力で std::invalid_argument が出ることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "例外が出なければ runtime_error"} */
void test_collapse_invalid() {
    expect_throw([] { (void)collapse_statistics({{1.0, 2.0}}, 1.0); }, "collapse: 行数1を検出しない");
    expect_throw([] { (void)collapse_statistics({{}, {}}, 1.0); }, "collapse: 次元0を検出しない");
    expect_throw([] { (void)collapse_statistics({{1.0, 2.0}, {1.0}}, 1.0); }, "collapse: 長さ違いを検出しない");
    expect_throw([] { (void)collapse_statistics({{1.0, std::nan("")}, {1.0, 2.0}}, 1.0); },
                 "collapse: NaN を検出しない");
    expect_throw([] { (void)collapse_statistics({{1.0}, {2.0}}, -1.0); }, "collapse: 負の gamma を検出しない");
}

} // namespace

/* {"責務": "main: 潜在表現の数式部品（EMA更新、予測損失、表現崩壊の統計）の試験を順に実行し、結果を終了コードで返す", "処理": ["1: 各試験を実行する", "2: 失敗があれば理由を標準エラーに出し、非0を返す"], "引数": {}, "戻り値": {"exit_code": "全試験が成功なら0、失敗なら1"}, "副作用": "失敗理由を標準エラーへ出力する", "エラー": "試験の失敗は捕捉して終了コードで報告する"} */
int main() {
    try {
        test_ema_update();
        test_prediction_loss();
        test_collapse_constant();
        test_collapse_decorrelated();
        test_collapse_correlated();
        test_collapse_invalid();
    } catch (const std::exception& e) {
        std::cerr << "jepa_latent_objectives_test failed: " << e.what() << '\n';
        return 1;
    }
    std::cout << "jepa_latent_objectives_test passed\n";
    return 0;
}
