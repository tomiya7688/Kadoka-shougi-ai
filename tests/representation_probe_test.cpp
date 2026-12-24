#include "kadoka/representation_probe/linear_probe.hpp"

#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::representation_probe::assign_group_fold_ids;
using kadoka::representation_probe::cross_validate_grouped_probe;
using kadoka::representation_probe::DiagnosisThresholds;
using kadoka::representation_probe::evaluate_held_out_probe;
using kadoka::representation_probe::evaluate_linear_probe;
using kadoka::representation_probe::judge_probe_transfer;
using kadoka::representation_probe::prediction_variance_ratio;
using kadoka::representation_probe::ProbeDiagnosis;
using kadoka::representation_probe::ProbeResult;
using kadoka::representation_probe::ProbeSample;
using kadoka::representation_probe::ProbeScore;
using kadoka::representation_probe::verify_probe_result;

/* {
  "責務": {
    "require": "条件が偽なら例外を投げ、テストを失敗させる"
  },
  "処理": [
    "条件を検査する"
  ],
  "引数": {
    "condition": "満たすべき条件",
    "message": "失敗時の理由"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "条件が偽なら runtime_error"
  ]
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": {
    "near": "2つの実数がおおよそ等しいかを判定する"
  },
  "処理": [
    "差の絶対値が許容差以下かを判定する"
  ],
  "引数": {
    "actual": "実際の値",
    "expected": "期待する値",
    "tolerance": "許容差"
  },
  "戻り値": {
    "close": "許容差以内なら true"
  },
  "副作用": [],
  "エラー": []
} */
bool near(const double actual, const double expected, const double tolerance = 1e-9) {
    return std::abs(actual - expected) <= tolerance;
}

/* {
  "責務": {
    "expect_invalid": "関数が invalid_argument を投げることを確かめる"
  },
  "処理": [
    "関数を実行し、invalid_argument を捕まえる"
  ],
  "引数": {
    "action": "実行する処理"
  },
  "戻り値": {
    "thrown": "invalid_argument が投げられたら true"
  },
  "副作用": [],
  "エラー": []
} */
template <typename Action> bool expect_invalid(Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    } catch (const std::exception&) {
        return false;
    }
    return false;
}

/* {
  "責務": {
    "check_exact_linear_target": "線形の目標（切片2・重み3・-1）を完全に復元し、決定係数と正答率が1になることを検証する"
  },
  "処理": [
    "特徴2つの線形な正解を作る",
    "評価して重みと決定係数と正答率を確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "検証に失敗したら runtime_error"
  ]
} */
void check_exact_linear_target() {
    std::vector<ProbeSample> samples;
    for (int a = 0; a < 4; ++a)
        for (int b = 0; b < 3; ++b) {
            const double x1 = a;
            const double x2 = b;
            samples.push_back({{x1, x2}, 2.0 + 3.0 * x1 - x2});
        }
    const ProbeResult result = evaluate_linear_probe(samples);
    require(result.weights.size() == 3, "weight count must be feature count plus intercept");
    require(near(result.weights[0], 2.0) && near(result.weights[1], 3.0) && near(result.weights[2], -1.0),
            "exact linear target must be recovered");
    require(near(result.r_squared, 1.0), "exact fit must have r_squared 1");
    require(near(result.accuracy, 1.0), "exact fit must have accuracy 1");
}

/* {
  "責務": {
    "check_small_known_fit": "手で求めた最小二乗の解（傾き0.4・切片-0.1・決定係数0.8・正答率1）を検証する"
  },
  "処理": [
    "特徴0,1,2,3と正解0,0,1,1を評価する",
    "重みと決定係数と正答率を確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "検証に失敗したら runtime_error"
  ]
} */
void check_small_known_fit() {
    const std::vector<ProbeSample> samples = {{{0.0}, 0.0}, {{1.0}, 0.0}, {{2.0}, 1.0}, {{3.0}, 1.0}};
    const ProbeResult result = evaluate_linear_probe(samples);
    require(near(result.weights[0], -0.1) && near(result.weights[1], 0.4), "least squares weights must match");
    require(near(result.r_squared, 0.8), "r_squared must be 0.8");
    require(near(result.accuracy, 1.0), "rounded predictions must match labels");
    require(result.predictions.size() == samples.size(), "prediction count must match sample count");
}

/* {
  "責務": {
    "check_constant_label": "正解が全件同じ場合の決定係数を検証する"
  },
  "処理": [
    "全件の正解を5にして評価する",
    "決定係数と正答率が1になることを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "検証に失敗したら runtime_error"
  ]
} */
void check_constant_label() {
    const std::vector<ProbeSample> samples = {{{0.0}, 5.0}, {{1.0}, 5.0}, {{2.0}, 5.0}};
    const ProbeResult result = evaluate_linear_probe(samples);
    require(near(result.r_squared, 1.0), "constant label with exact fit must have r_squared 1");
    require(near(result.accuracy, 1.0), "constant label with exact fit must have accuracy 1");
}

/* {
  "責務": {
    "check_rejections": "不正な入力と特異な入力を拒否することを検証する"
  },
  "処理": [
    "空、特徴0、特徴の数の不一致、非有限値を invalid_argument で拒否する",
    "共線な特徴を runtime_error で拒否する"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "検証に失敗したら runtime_error"
  ]
} */
void check_rejections() {
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const std::vector<ProbeSample> empty;
    require(expect_invalid([&] { static_cast<void>(evaluate_linear_probe(empty)); }), "empty samples must be rejected");
    const std::vector<ProbeSample> no_feature = {{{}, 1.0}, {{}, 2.0}};
    require(expect_invalid([&] { static_cast<void>(evaluate_linear_probe(no_feature)); }),
            "zero features must be rejected");
    const std::vector<ProbeSample> mismatch = {{{1.0}, 1.0}, {{1.0, 2.0}, 2.0}};
    require(expect_invalid([&] { static_cast<void>(evaluate_linear_probe(mismatch)); }),
            "feature count mismatch must be rejected");
    const std::vector<ProbeSample> nan_feature = {{{nan}, 1.0}, {{2.0}, 2.0}};
    require(expect_invalid([&] { static_cast<void>(evaluate_linear_probe(nan_feature)); }),
            "non-finite feature must be rejected");
    const std::vector<ProbeSample> nan_label = {{{1.0}, nan}, {{2.0}, 2.0}};
    require(expect_invalid([&] { static_cast<void>(evaluate_linear_probe(nan_label)); }),
            "non-finite label must be rejected");

    // 2つ目の特徴が1つ目の2倍なので、正規方程式は特異になる。
    const std::vector<ProbeSample> collinear = {{{1.0, 2.0}, 1.0}, {{2.0, 4.0}, 2.0}, {{3.0, 6.0}, 3.0}};
    bool singular = false;
    try {
        static_cast<void>(evaluate_linear_probe(collinear));
    } catch (const std::runtime_error&) {
        singular = true;
    }
    require(singular, "collinear features must be rejected as singular");
}

/* {
  "責務": {
    "check_verify_result": "診断結果の件数一致・有限値・正答率の範囲を検査できることを検証する"
  },
  "処理": [
    "正しい結果が通ることを確かめる",
    "件数の不一致・非有限値・範囲外の正答率を拒否する"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "検証に失敗したら runtime_error"
  ]
} */
void check_verify_result() {
    const std::vector<ProbeSample> samples = {{{0.0}, 0.0}, {{1.0}, 1.0}, {{2.0}, 2.0}};
    const ProbeResult result = evaluate_linear_probe(samples);
    verify_probe_result(result, samples.size());
    require(expect_invalid([&] { verify_probe_result(result, samples.size() + 1); }),
            "prediction count mismatch must be rejected");
    ProbeResult broken = result;
    broken.weights[0] = std::numeric_limits<double>::infinity();
    require(expect_invalid([&] { verify_probe_result(broken, samples.size()); }), "non-finite weight must be rejected");
    ProbeResult out_of_range = result;
    out_of_range.accuracy = 1.5;
    require(expect_invalid([&] { verify_probe_result(out_of_range, samples.size()); }),
            "accuracy above 1 must be rejected");
}

/* {
  "責務": {
    "check_held_out_probe": "学習に含めないデータへの汎化の決定係数と正答率を検証する"
  },
  "処理": [
    "線形の目標を学習し、学習に含めない件で完全に当たることを確かめる",
    "学習の外れた予測では正答率と決定係数が下がることを確かめる",
    "評価データの件数0・特徴の数の不一致を拒否することを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "検証に失敗したら runtime_error"
  ]
} */
void check_held_out_probe() {
    const std::vector<ProbeSample> train = {{{0.0}, 1.0}, {{1.0}, 3.0}, {{2.0}, 5.0}, {{3.0}, 7.0}, {{4.0}, 9.0}};
    const std::vector<ProbeSample> good_test = {{{5.0}, 11.0}, {{6.0}, 13.0}};
    const ProbeResult exact = evaluate_held_out_probe(train, good_test);
    require(near(exact.r_squared, 1.0), "held-out fit on a linear target must have r_squared 1");
    require(near(exact.accuracy, 1.0), "held-out fit on a linear target must have accuracy 1");
    require(exact.predictions.size() == good_test.size(), "held-out predictions must match the test count");

    // 学習の直線から外れた評価データは、正答率と決定係数が下がる。
    const std::vector<ProbeSample> bad_test = {{{4.0}, 0.0}, {{5.0}, 0.0}};
    const ProbeResult off = evaluate_held_out_probe(train, bad_test);
    require(near(off.accuracy, 0.0), "wrong held-out labels must have accuracy 0");
    require(near(off.r_squared, 0.0), "constant wrong held-out labels must have r_squared 0");

    const std::vector<ProbeSample> empty;
    require(expect_invalid([&] { static_cast<void>(evaluate_held_out_probe(train, empty)); }),
            "empty held-out data must be rejected");
    const std::vector<ProbeSample> wide_test = {{{1.0, 2.0}, 3.0}};
    require(expect_invalid([&] { static_cast<void>(evaluate_held_out_probe(train, wide_test)); }),
            "held-out feature count mismatch must be rejected");
}

/* {
  "責務": {
    "check_cross_validation": "分割の番号の割り当てと、交差検証の平均・分割数の拒否を検証する"
  },
  "処理": [
    "件数と分割数から循環する分割番号を確かめる",
    "線形の目標では、すべての分割で決定係数と正答率が1になることを確かめる",
    "分割数が2未満・件数超過・0を拒否することを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "検証に失敗したら runtime_error"
  ]
} */
void check_cross_validation() {
    const std::vector<std::size_t> ids = kadoka::representation_probe::assign_fold_ids(5, 2);
    require(ids == std::vector<std::size_t>({0, 1, 0, 1, 0}), "fold ids must cycle in sample order");

    std::vector<ProbeSample> samples;
    for (int i = 0; i < 6; ++i)
        samples.push_back({{static_cast<double>(i)}, 2.0 * i + 1.0});
    const kadoka::representation_probe::CrossValidationResult cv =
        kadoka::representation_probe::cross_validate_linear_probe(samples, 3);
    require(cv.folds.size() == 3, "cross validation must return one score per fold");
    require(near(cv.mean_r_squared, 1.0), "linear target must have mean r_squared 1");
    require(near(cv.mean_accuracy, 1.0), "linear target must have mean accuracy 1");

    require(expect_invalid(
                [&] { static_cast<void>(kadoka::representation_probe::cross_validate_linear_probe(samples, 1)); }),
            "fold count below 2 must be rejected");
    require(expect_invalid(
                [&] { static_cast<void>(kadoka::representation_probe::cross_validate_linear_probe(samples, 7)); }),
            "fold count above the sample count must be rejected");
    require(expect_invalid([&] { static_cast<void>(kadoka::representation_probe::assign_fold_ids(5, 0)); }),
            "zero folds must be rejected");
}

/* {
  "責務": {
    "check_group_fold_ids": "同じ群が同じ分割に入り、群の出現順で分割番号が決まることを検証する"
  },
  "処理": [
    "既知の鍵の列で分割番号を求め、期待値と比べる",
    "分割数0が拒否されることを確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "不一致があれば runtime_error"
  ]
} */
void check_group_fold_ids() {
    const std::vector<std::uint64_t> keys{7, 7, 9, 4, 9, 4};
    const std::vector<std::size_t> folds = assign_group_fold_ids(keys, 2);
    // 群の出現順は 7, 9, 4 なので、分割番号は 0, 0, 1, 0, 1, 0 になる。
    require(folds == std::vector<std::size_t>({0, 0, 1, 0, 1, 0}), "group fold ids must follow first appearance");
    bool rejected = false;
    try {
        (void)assign_group_fold_ids(keys, 0);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "zero fold count must be rejected");
}

/* {
  "責務": {
    "check_grouped_cross_validation": "群単位の交差検証が正しく分割し、群数を超える分割数と件数の不一致を拒否することを検証する"
  },
  "処理": [
    "y = 2x + 1 の完全な関係で、群ごとに分割して決定係数が1になることを確かめる",
    "群の数超過と鍵の件数不一致が拒否されることを確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "不一致があれば runtime_error"
  ]
} */
void check_grouped_cross_validation() {
    std::vector<ProbeSample> samples;
    for (int x = 0; x < 6; ++x)
        samples.push_back(ProbeSample{{static_cast<double>(x)}, 2.0 * x + 1.0});
    const std::vector<std::uint64_t> keys{0, 0, 1, 1, 2, 2};
    const auto result = cross_validate_grouped_probe(samples, keys, 3);
    require(result.folds.size() == 3, "grouped CV must have one fold per group subset");
    require(std::abs(result.mean_r_squared - 1.0) < 1e-9, "grouped CV on an exact target must give R2 of 1");
    require(std::abs(result.mean_accuracy - 1.0) < 1e-9, "grouped CV on an exact target must give accuracy of 1");

    bool too_many_folds = false;
    try {
        (void)cross_validate_grouped_probe(samples, keys, 4);
    } catch (const std::invalid_argument&) {
        too_many_folds = true;
    }
    require(too_many_folds, "fold count above the group count must be rejected");

    bool size_mismatch = false;
    try {
        (void)cross_validate_grouped_probe(samples, std::vector<std::uint64_t>{0, 1}, 2);
    } catch (const std::invalid_argument&) {
        size_mismatch = true;
    }
    require(size_mismatch, "group key count must match the sample count");
}

/* {
  "責務": {
    "check_diagnosis": "予測値のばらつきの比と、世代間の診断（崩壊・negative transfer・問題なし）の判定を検証する"
  },
  "処理": [
    "ばらつきの比の既知の値（同じ・平坦・正解が一定）を確かめる",
    "崩壊を優先し、次に決定係数の下がりで判定することを確かめる",
    "負のしきい値が拒否されることを確かめる"
  ],
  "引数": {},
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "不一致があれば runtime_error"
  ]
} */
void check_diagnosis() {
    const std::vector<double> labels{1.0, 2.0, 3.0};
    require(std::abs(prediction_variance_ratio(labels, labels) - 1.0) < 1e-12, "same spread must give ratio 1");
    require(std::abs(prediction_variance_ratio(std::vector<double>{2.0, 2.0, 2.0}, labels)) < 1e-12,
            "flat predictions must give ratio 0");
    require(prediction_variance_ratio(std::vector<double>{0.1, 0.9, 0.5}, std::vector<double>{5.0, 5.0, 5.0}) == 1.0,
            "constant labels must give ratio 1");

    const DiagnosisThresholds thresholds{};
    const ProbeScore previous{0.9, 1.0};
    require(judge_probe_transfer(previous, ProbeScore{0.5, 1.0}, 1.0, thresholds) == ProbeDiagnosis::NegativeTransfer,
            "a large drop must be negative transfer");
    require(judge_probe_transfer(previous, ProbeScore{0.89, 1.0}, 1.0, thresholds) == ProbeDiagnosis::Stable,
            "a small drop must be stable");
    require(judge_probe_transfer(previous, ProbeScore{0.5, 1.0}, 0.001, thresholds) == ProbeDiagnosis::FeatureCollapse,
            "collapse must take priority over the drop");

    bool rejected = false;
    try {
        (void)judge_probe_transfer(previous, previous, 1.0, DiagnosisThresholds{-0.1, 0.01});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "negative threshold must be rejected");
}

} // namespace

int main() {
    try {
        check_exact_linear_target();
        check_small_known_fit();
        check_constant_label();
        check_rejections();
        check_verify_result();
        check_held_out_probe();
        check_cross_validation();
        check_group_fold_ids();
        check_grouped_cross_validation();
        check_diagnosis();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_representation_probe_test failed: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
    std::cout << "kadoka_representation_probe_test passed\n";
    return EXIT_SUCCESS;
}
