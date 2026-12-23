#include "kadoka/policy_distillation/policy_distillation.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::policy_distillation::build_soft_target;
using kadoka::policy_distillation::soft_cross_entropy;
using kadoka::policy_distillation::soft_cross_entropy_gradient;
using kadoka::policy_distillation::SoftTarget;
using kadoka::policy_distillation::TeacherPolicy;

/* {
  "責務": "[require: Releaseでも回帰条件を評価し、失敗理由を報告する]",
  "処理": "[1: 条件が偽なら例外を送出する]",
  "引数": "[condition: 期待条件] [message: 失敗理由]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[期待条件が偽なら runtime_error]"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "[near: 2つの浮動小数が許容誤差内で等しいかを判定する]",
  "処理": "[1: 差の絶対値を許容誤差と比べる]",
  "引数": "[lhs: 比較値] [rhs: 比較値] [tolerance: 許容誤差]",
  "戻り値": "[same: 許容誤差内なら true]",
  "副作用": "[なし]",
  "エラー": "[なし]"
} */
bool near(const double lhs, const double rhs, const double tolerance = 1e-12) {
    return std::abs(lhs - rhs) < tolerance;
}

/* {
  "責務": "[expect_invalid_target: 不正な teacher の列が invalid_argument で拒否されることを確かめる]",
  "処理": "[1: build_soft_target を呼ぶ] [2: invalid_argument が送出されるか確かめる]",
  "引数": "[teachers: 不正な teacher の列] [message: 失敗理由]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[拒否されなければ runtime_error]"
} */
void expect_invalid_target(const std::vector<TeacherPolicy>& teachers, const std::string& message) {
    bool rejected = false;
    try {
        (void)build_soft_target(teachers);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, message);
}

/* {
  "責務": "[test_identical_teachers_have_zero_disagreement: 全員が同じ分布なら不一致度が0になることを確かめる]",
  "処理": "[1: 同じ分布の2teacherを統合する] [2: 統合分布が元と同じで、不一致度が0になるか確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[不一致ならruntime_error]"
} */
void test_identical_teachers_have_zero_disagreement() {
    const std::vector<TeacherPolicy> teachers{
        {"full", {0.2, 0.8}, 1.0, 1.0},
        {"integrated", {0.2, 0.8}, 2.0, 0.5},
    };
    const auto target = build_soft_target(teachers);
    require(target.has_value(), "identical teachers must produce a target");
    require(near(target->distribution[0], 0.2) && near(target->distribution[1], 0.8),
            "identical mixture must equal the teacher");
    require(near(target->disagreement, 0.0, 1e-9), "identical teachers must have zero disagreement");
}

/* {
  "責務": "[test_disagreement_is_kept_and_measured: 正反対の teacher で不一致度が log 2 になり、寄与が残ることを確かめる]",
  "処理": "[1: 完全に反対の2teacherを等しい重みで統合する] [2: 統合分布が0.5ずつになり、不一致度が log 2 か確かめる] [3: teacherの元の分布と名前が寄与に残るか確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[不一致ならruntime_error]"
} */
void test_disagreement_is_kept_and_measured() {
    const std::vector<TeacherPolicy> teachers{
        {"full", {1.0, 0.0}, 1.0, 1.0},
        {"external", {0.0, 1.0}, 1.0, 1.0},
    };
    const auto target = build_soft_target(teachers);
    require(target.has_value(), "opposite teachers must produce a target");
    require(near(target->distribution[0], 0.5) && near(target->distribution[1], 0.5),
            "equal weights must average the distributions");
    require(near(target->disagreement, std::log(2.0), 1e-12), "opposite teachers must have disagreement log 2");
    require(target->contributions.size() == 2, "every teacher must be kept as a contribution");
    require(target->contributions[0].name == "full" && near(target->contributions[0].weight, 0.5),
            "first contribution must keep name and weight");
    require(target->contributions[1].name == "external" && target->contributions[1].probabilities[1] == 1.0,
            "second contribution must keep its original distribution");
}

/* {
  "責務": "[test_strength_and_confidence_weight_the_mixture: 強さと信頼度が重みに掛かることを確かめる]",
  "処理": "[1: 強さ3・信頼度1と、強さ1・信頼度1の teacher を統合する] [2: 重みが 0.75 と 0.25 になるか確かめる] [3: 信頼度0の teacher は統合に効かず、重み0で残ることを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[不一致ならruntime_error]"
} */
void test_strength_and_confidence_weight_the_mixture() {
    const std::vector<TeacherPolicy> strong{
        {"strong", {1.0, 0.0}, 3.0, 1.0},
        {"weak", {0.0, 1.0}, 1.0, 1.0},
    };
    const auto target = build_soft_target(strong);
    require(target.has_value(), "weighted teachers must produce a target");
    require(near(target->distribution[0], 0.75) && near(target->distribution[1], 0.25),
            "strength must weight the mixture 0.75 / 0.25");
    const double expected_entropy = -(0.75 * std::log(0.75) + 0.25 * std::log(0.25));
    require(near(target->disagreement, expected_entropy, 1e-12),
            "disagreement must be entropy of the mixture minus mean entropy (0)");

    const std::vector<TeacherPolicy> unsure{
        {"confident", {1.0, 0.0}, 1.0, 1.0},
        {"unsure", {0.0, 1.0}, 1.0, 0.0},
    };
    const auto ignored = build_soft_target(unsure);
    require(ignored.has_value(), "a zero-confidence teacher must not invalidate the target");
    require(near(ignored->distribution[0], 1.0) && near(ignored->distribution[1], 0.0),
            "zero confidence must not affect the mixture");
    require(ignored->contributions[1].weight == 0.0, "zero-weight teacher must stay as a contribution with weight 0");
    require(near(ignored->disagreement, 0.0), "a teacher with zero weight must not add disagreement");
}

/* {
  "責務": "[test_no_usable_weight_returns_nullopt: 有効重みの合計が0なら統合結果を作らないことを確かめる]",
  "処理": "[1: 全員の信頼度を0にして統合する] [2: nullopt になるか確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[不一致ならruntime_error]"
} */
void test_no_usable_weight_returns_nullopt() {
    const std::vector<TeacherPolicy> teachers{
        {"full", {1.0, 0.0}, 1.0, 0.0},
        {"external", {0.0, 1.0}, 0.0, 1.0},
    };
    require(!build_soft_target(teachers).has_value(), "zero total weight must return nullopt");
}

/* {
  "責務": "[test_invalid_teachers_are_rejected: 不正な teacher が拒否されることを確かめる]",
  "処理": "[1: 空の列、名前が空、行動数の不一致、負の確率、合計が1でない分布、負の強さ、範囲外の信頼度を順に与える] [2: いずれも invalid_argument になるか確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[拒否されなければ runtime_error]"
} */
void test_invalid_teachers_are_rejected() {
    expect_invalid_target({}, "empty teacher list must be rejected");
    expect_invalid_target({{"", {0.5, 0.5}, 1.0, 1.0}}, "empty name must be rejected");
    expect_invalid_target({{"a", {0.5, 0.5}, 1.0, 1.0}, {"b", {1.0}, 1.0, 1.0}},
                          "mismatched action counts must be rejected");
    expect_invalid_target({{"a", {-0.5, 1.5}, 1.0, 1.0}}, "negative probability must be rejected");
    expect_invalid_target({{"a", {0.2, 0.2}, 1.0, 1.0}}, "distribution not summing to 1 must be rejected");
    expect_invalid_target({{"a", {0.5, 0.5}, -1.0, 1.0}}, "negative strength must be rejected");
    expect_invalid_target({{"a", {0.5, 0.5}, 1.0, 1.5}}, "confidence above 1 must be rejected");
    expect_invalid_target({{"a", {0.5, 0.5}, 1.0, 1.0}, {"b", {0.5, std::nan("")}, 1.0, 1.0}},
                          "NaN probability must be rejected");
}

/* {
  "責務": "[test_soft_target_loss_matches_closed_form: 一様な logits と soft target で交差エントロピーと勾配を確かめる]",
  "処理": "[1: logits が0のとき、loss が log 2 になるか確かめる] [2: 勾配が (0.5 - target) になるか確かめる] [3: one-hot ではない soft target の勾配が -0.2 と 0.2 になるか確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[不一致ならruntime_error]"
} */
void test_soft_target_loss_matches_closed_form() {
    const std::vector<double> soft{0.7, 0.3};
    const std::vector<double> flat{0.0, 0.0};
    require(near(soft_cross_entropy(soft, flat, 1.0), std::log(2.0)), "uniform prediction must have loss log 2");
    const auto gradient = soft_cross_entropy_gradient(soft, flat, 1.0);
    require(near(gradient[0], -0.2) && near(gradient[1], 0.2), "gradient must be softmax minus soft target");
}

/* {
  "責務": "[test_gradient_matches_finite_difference: 勾配が損失の数値微分と一致し、温度が効くことを確かめる]",
  "処理": "[1: 任意の logits で各成分を少し動かした損失差から数値微分を求める] [2: 解析勾配と比べる] [3: 温度2の損失が logits を半分にした温度1の損失と一致することを確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[不一致ならruntime_error]"
} */
void test_gradient_matches_finite_difference() {
    const std::vector<double> target{0.1, 0.6, 0.3};
    std::vector<double> logits{0.4, -1.2, 0.9};
    const double temperature = 2.0;
    const auto gradient = soft_cross_entropy_gradient(target, logits, temperature);
    const double step = 1e-6;
    for (std::size_t index = 0; index < logits.size(); ++index) {
        auto plus = logits;
        auto minus = logits;
        plus[index] += step;
        minus[index] -= step;
        const double numeric =
            (soft_cross_entropy(target, plus, temperature) - soft_cross_entropy(target, minus, temperature)) /
            (2.0 * step);
        require(near(gradient[index], numeric, 1e-6), "analytic gradient must match finite difference");
    }
    const std::vector<double> halved{logits[0] / 2.0, logits[1] / 2.0, logits[2] / 2.0};
    require(near(soft_cross_entropy(target, logits, temperature), soft_cross_entropy(target, halved, 1.0), 1e-12),
            "temperature t must act as logits divided by t");
}

/* {
  "責務": "[test_large_logits_stay_finite: 大きな logits でも損失と勾配が有限のままになることを確かめる]",
  "処理": "[1: logits を1000とし、正解の one-hot に対する損失と勾配を求める] [2: 有限で、損失がほぼ0になるか確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[不一致ならruntime_error]"
} */
void test_large_logits_stay_finite() {
    const std::vector<double> target{1.0, 0.0};
    const std::vector<double> logits{1000.0, 0.0};
    const double loss = soft_cross_entropy(target, logits, 1.0);
    require(std::isfinite(loss) && near(loss, 0.0, 1e-12), "large logits must give a finite near-zero loss");
    const auto gradient = soft_cross_entropy_gradient(target, logits, 1.0);
    require(std::isfinite(gradient[0]) && std::isfinite(gradient[1]), "gradient must stay finite");
}

/* {
  "責務": "[test_invalid_loss_inputs_are_rejected: 損失の不正入力が拒否されることを確かめる]",
  "処理": "[1: 温度0、負の温度、長さ不一致、target が分布でない場合、非有限の logits を与える] [2: いずれも invalid_argument になるか確かめる]",
  "引数": "[なし]",
  "戻り値": "[なし]",
  "副作用": "[なし]",
  "エラー": "[拒否されなければ runtime_error]"
} */
void test_invalid_loss_inputs_are_rejected() {
    const std::vector<double> target{0.5, 0.5};
    const std::vector<double> logits{0.0, 0.0};
    const std::vector<double> short_logits{0.0};
    const std::vector<double> not_distribution{0.5, 0.4};
    const std::vector<double> infinite_logits{std::numeric_limits<double>::infinity(), 0.0};
    const auto rejects = [&](const std::span<const double> t, const std::span<const double> z,
                             const double temperature) {
        try {
            (void)soft_cross_entropy(t, z, temperature);
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    require(rejects(target, logits, 0.0), "zero temperature must be rejected");
    require(rejects(target, logits, -1.0), "negative temperature must be rejected");
    require(rejects(target, short_logits, 1.0), "length mismatch must be rejected");
    require(rejects(not_distribution, logits, 1.0), "target not summing to 1 must be rejected");
    require(rejects(target, infinite_logits, 1.0), "non-finite logits must be rejected");
}

} // namespace

int main() {
    try {
        test_identical_teachers_have_zero_disagreement();
        test_disagreement_is_kept_and_measured();
        test_strength_and_confidence_weight_the_mixture();
        test_no_usable_weight_returns_nullopt();
        test_invalid_teachers_are_rejected();
        test_soft_target_loss_matches_closed_form();
        test_gradient_matches_finite_difference();
        test_large_logits_stay_finite();
        test_invalid_loss_inputs_are_rejected();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
