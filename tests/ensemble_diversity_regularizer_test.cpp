#include "kadoka/ensemble/diversity_regularizer.hpp"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <vector>

// {
//   責務: [check: 条件がfalseならテストを失敗させる],
//   処理: [1: 失敗理由を例外で通知する],
//   引数: [condition: 検証条件] [message: 失敗理由],
//   戻り値: []
// }
void check(const bool condition, const char* message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [near: 2つの浮動小数点数が許容誤差内で一致するかを判定する],
//   処理: [1: 差の絶対値を許容誤差と比べる],
//   引数: [a: 比較値] [b: 比較値] [tolerance: 許容誤差],
//   戻り値: [一致すればtrue]
// }
bool near(const double a, const double b, const double tolerance = 1e-12) {
    return std::abs(a - b) <= tolerance;
}

// {
//   責務: [expect_invalid_predictions: 不正な予測入力がinvalid_argumentで拒否されることを検証する],
//   処理: [1: measure_disagreementを呼び、invalid_argumentが出ることを確認する],
//   引数: [predictions: 不正な予測ラベル],
//   戻り値: []
// }
void expect_invalid_predictions(const std::vector<std::vector<std::uint32_t>>& predictions) {
    try {
        (void)kadoka::ensemble::measure_disagreement(predictions);
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("invalid predictions should be rejected");
}

// {
//   責務: [expect_invalid_loss: 不正な損失入力がinvalid_argumentで拒否されることを検証する],
//   処理: [1: compute_diversity_regularized_lossを呼び、invalid_argumentが出ることを確認する],
//   引数: [accuracy_loss: 精度の損失] [report: 不一致の集計] [coefficient: 係数],
//   戻り値: []
// }
void expect_invalid_loss(const double accuracy_loss, const kadoka::ensemble::DisagreementReport& report,
                         const double coefficient) {
    try {
        (void)kadoka::ensemble::compute_diversity_regularized_loss(
            accuracy_loss, report, kadoka::ensemble::DiversityRegularizerOptions{coefficient});
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error("invalid loss input should be rejected");
}

// {
//   責務: [main: 不一致率の計算、多様性を入れた損失、係数と入力の検査を確認する],
//   処理: [
//     1: 3メンバー4サンプルのgolden値で組ごとの不一致率と平均を確認する,
//     2: 係数0では精度の損失と一致し、係数>0で報酬が引かれることを確認する,
//     3: 一致するメンバーや不一致が無い場合の境界を確認する,
//     4: 不正な入力と係数範囲外がinvalid_argumentで拒否されることを確認する
//   ],
//   引数: [],
//   戻り値: [終了コード0]
// }
int main() {
    using kadoka::ensemble::compute_diversity_regularized_loss;
    using kadoka::ensemble::DiversityRegularizerOptions;
    using kadoka::ensemble::measure_disagreement;

    // 1. golden値: m0 と m1 は1/4、m0 と m2 は2/4、m1 と m2 は1/4。平均は1/3
    const std::vector<std::vector<std::uint32_t>> predictions = {
        {1, 2, 3, 4},
        {1, 2, 3, 5},
        {1, 9, 3, 5},
    };
    const auto report = measure_disagreement(predictions);
    check(report.member_count == 3, "member_count");
    check(report.sample_count == 4, "sample_count");
    check(report.pairs.size() == 3, "pair count must be n(n-1)/2");
    check(report.pairs[0].left == 0 && report.pairs[0].right == 1, "pair order 0-1");
    check(report.pairs[1].left == 0 && report.pairs[1].right == 2, "pair order 0-2");
    check(report.pairs[2].left == 1 && report.pairs[2].right == 2, "pair order 1-2");
    check(near(report.pairs[0].rate, 0.25), "rate 0-1");
    check(near(report.pairs[1].rate, 0.5), "rate 0-2");
    check(near(report.pairs[2].rate, 0.25), "rate 1-2");
    check(near(report.mean_disagreement, 1.0 / 3.0), "mean disagreement");

    // 2. 係数0は精度の損失そのもの。係数0.3なら 0.8 - 0.3 * (1/3) = 0.7
    const auto unregularized = compute_diversity_regularized_loss(0.8, report, DiversityRegularizerOptions{0.0});
    check(near(unregularized.loss, 0.8), "coefficient 0 keeps accuracy loss");
    const auto regularized = compute_diversity_regularized_loss(0.8, report, DiversityRegularizerOptions{0.3});
    check(near(regularized.loss, 0.7), "diversity reward subtracted from accuracy loss");
    check(near(regularized.accuracy_loss, 0.8), "accuracy_loss kept");
    check(near(regularized.mean_disagreement, 1.0 / 3.0), "mean_disagreement kept");
    check(near(regularized.coefficient, 0.3), "coefficient kept");

    // 3. 全メンバーが一致すれば報酬は0、係数1でも損失は変わらない
    const auto same = measure_disagreement({{7, 8}, {7, 8}});
    check(same.pairs.size() == 1 && near(same.pairs[0].rate, 0.0), "identical members have zero disagreement");
    check(near(same.mean_disagreement, 0.0), "zero mean disagreement");
    check(near(compute_diversity_regularized_loss(0.5, same, DiversityRegularizerOptions{1.0}).loss, 0.5),
          "no reward when members agree");

    // 全く不一致なら不一致率は1、係数1で報酬は1
    const auto all_differ = measure_disagreement({{1, 2}, {3, 4}});
    check(near(all_differ.mean_disagreement, 1.0), "full disagreement");
    check(near(compute_diversity_regularized_loss(0.5, all_differ, DiversityRegularizerOptions{1.0}).loss, -0.5),
          "maximum reward is coefficient times mean disagreement");

    // 4. 不正入力と係数範囲外は拒否する
    expect_invalid_predictions({{1, 2}});      // メンバー1人
    expect_invalid_predictions({});            // メンバー0人
    expect_invalid_predictions({{}, {}});      // サンプル0
    expect_invalid_predictions({{1, 2}, {1}}); // サンプル数の不一致
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();
    expect_invalid_loss(-0.1, report, 0.1);  // 精度の損失が負
    expect_invalid_loss(nan, report, 0.1);   // 精度の損失が非有限
    expect_invalid_loss(inf, report, 0.1);   // 精度の損失が非有限
    expect_invalid_loss(0.8, report, -0.01); // 係数が負
    expect_invalid_loss(0.8, report, 1.01);  // 係数が1超
    expect_invalid_loss(0.8, report, nan);   // 係数が非有限
    expect_invalid_loss(0.8, report, inf);   // 係数が非有限

    // 境界値は受け入れる
    (void)compute_diversity_regularized_loss(0.0, report, DiversityRegularizerOptions{0.0});
    (void)compute_diversity_regularized_loss(0.0, report, DiversityRegularizerOptions{1.0});

    std::cout << "ensemble_diversity_regularizer_test passed\n";
    return 0;
}
