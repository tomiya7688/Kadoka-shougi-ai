#include "kadoka/distribution_shift/heldout_families.hpp"
#include "kadoka/distribution_shift/robust_loss.hpp"
#include "kadoka/distribution_shift/tv_ball.hpp"

#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::distribution_shift::Aggregate;
using kadoka::distribution_shift::aggregate_losses;
using kadoka::distribution_shift::Distribution;
using kadoka::distribution_shift::expected_losses;
using kadoka::distribution_shift::find_heldout_leaks;
using kadoka::distribution_shift::HeldOutSplit;
using kadoka::distribution_shift::LossTable;
using kadoka::distribution_shift::select_robust;
using kadoka::distribution_shift::select_training_indices;
using kadoka::distribution_shift::validate_heldout_split;
using kadoka::distribution_shift::worst_case_tv_ball;

/* {
  "責務": {
    "require": "Releaseでも回帰条件を評価し、失敗理由を報告する"
  },
  "処理": [
    "条件が偽なら例外を送出する"
  ],
  "引数": {
    "condition": "期待条件",
    "message": "失敗理由"
  },
  "戻り値": [],
  "エラー": [
    "期待条件が偽ならruntime_error"
  ]
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": {
    "near": "2つの浮動小数が許容誤差内で等しいかを判定する"
  },
  "処理": [
    "差の絶対値が1e-9以下なら真を返す"
  ],
  "引数": {
    "a": "一方の値",
    "b": "他方の値"
  },
  "戻り値": {
    "equal": "許容誤差内で等しければ真"
  },
  "副作用": [],
  "エラー": []
} */
bool near(const double a, const double b) {
    return std::abs(a - b) <= 1e-9;
}

/* {
  "責務": {
    "throws": "関数が invalid_argument を送出するかを判定する"
  },
  "処理": [
    "呼び出しを行い、invalid_argument なら真を返す"
  ],
  "引数": {
    "action": "呼び出す処理"
  },
  "戻り値": {
    "thrown": "invalid_argument が送出されれば真"
  },
  "副作用": [
    "action の副作用を起こす"
  ],
  "エラー": []
} */
template <typename Action> bool throws(Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/* {
  "責務": {
    "make_table": "候補手2・区分3の損失表を作る"
  },
  "処理": [
    "候補手0の損失を 1, 4, 2 に、候補手1の損失を 3, 3, 3 に設定する"
  ],
  "引数": [],
  "戻り値": {
    "table": "作った損失表"
  },
  "副作用": [],
  "エラー": []
} */
LossTable make_table() {
    LossTable table(2, 3);
    table.set_loss(0, 0, 1.0);
    table.set_loss(0, 1, 4.0);
    table.set_loss(0, 2, 2.0);
    table.set_loss(1, 0, 3.0);
    table.set_loss(1, 1, 3.0);
    table.set_loss(1, 2, 3.0);
    return table;
}

/* {
  "責務": {
    "point": "1区分に全確率を置く点分布を作る"
  },
  "処理": [
    "指定区分の確率を1、他を0にする"
  ],
  "引数": {
    "id": "識別子",
    "outcome": "区分の添字",
    "outcome_count": "区分数"
  },
  "戻り値": {
    "distribution": "作った点分布"
  },
  "副作用": [],
  "エラー": []
} */
Distribution point(const std::string& id, std::size_t outcome, std::size_t outcome_count) {
    Distribution distribution;
    distribution.id = id;
    distribution.probabilities.assign(outcome_count, 0.0);
    distribution.probabilities[outcome] = 1.0;
    return distribution;
}

void test_expected_losses() {
    const LossTable table = make_table();
    Distribution uniform{"uniform", 1.0, {1.0 / 3.0, 1.0 / 3.0, 1.0 / 3.0}};
    const std::vector<double> losses = expected_losses(table, uniform);
    require(near(losses[0], 7.0 / 3.0), "candidate 0 expected loss");
    require(near(losses[1], 3.0), "candidate 1 expected loss");
}

void test_point_mass_matches_column() {
    const LossTable table = make_table();
    const Distribution second = point("second", 1, 3);
    const std::vector<double> losses = expected_losses(table, second);
    require(near(losses[0], 4.0) && near(losses[1], 3.0), "point mass equals the loss column");
}

void test_worst_and_mean() {
    const LossTable table = make_table();
    const std::vector<Distribution> set = {
        point("first", 0, 3),
        Distribution{"mixed", 3.0, {0.0, 0.5, 0.5}},
    };
    // 候補0: 点分布 1.0、混合 3.0 → 最悪 3.0。候補1: 両方 3.0。
    const std::vector<double> worst = aggregate_losses(table, set, Aggregate::kWorst);
    require(near(worst[0], 3.0) && near(worst[1], 3.0), "worst case is the maximum over the set");
    // 平均は重み 1:3。候補0 = (1.0*1 + 3.0*3)/4 = 2.5、候補1 = 3.0。
    const std::vector<double> mean = aggregate_losses(table, set, Aggregate::kMean);
    require(near(mean[0], 2.5) && near(mean[1], 3.0), "mean is the weighted average");
}

void test_zero_weight_counts_in_worst_only() {
    const LossTable table = make_table();
    const std::vector<Distribution> set = {
        point("normal", 0, 3),
        Distribution{"zero_weight_bad", 0.0, {0.0, 1.0, 0.0}},
    };
    // 重み0の分布は最悪には入る（候補0の最悪は4.0）、平均には入らない（候補0の平均は1.0）。
    const std::vector<double> worst = aggregate_losses(table, set, Aggregate::kWorst);
    require(near(worst[0], 4.0), "zero-weight member is included in the worst case");
    const std::vector<double> mean = aggregate_losses(table, set, Aggregate::kMean);
    require(near(mean[0], 1.0), "zero-weight member is excluded from the mean");
}

void test_select_robust_picks_minimum_worst() {
    const LossTable table = make_table();
    // 候補0 は区分1 で悪化（最悪 4.0）、候補1 は一定（最悪 3.0）。ロバスト目的では候補1を選ぶ。
    const std::vector<Distribution> set = {point("a", 0, 3), point("b", 1, 3)};
    const auto robust = select_robust(table, set);
    require(robust.has_value() && *robust == 1, "robust selection minimizes the worst-case loss");
    // 平均だけなら候補0（平均 (1+4)/2=2.5 < 3）を選ぶ。目的の違いを確かめる。
    const auto mean = select_robust(table, set, Aggregate::kMean);
    require(mean.has_value() && *mean == 0, "mean selection differs from robust selection");
}

void test_point_set_matches_plain_minimum() {
    const LossTable table = make_table();
    // 点分布1つの集合は、その区分の損失の最小を選ぶ。区分0では候補0（1.0）が最小。
    const std::vector<Distribution> set = {point("only", 0, 3)};
    const auto chosen = select_robust(table, set);
    require(chosen.has_value() && *chosen == 0, "single point set selects the plain minimum");
}

void test_tie_prefers_smaller_index() {
    LossTable table(3, 1);
    table.set_loss(0, 0, 2.0);
    table.set_loss(1, 0, 1.0);
    table.set_loss(2, 0, 1.0);
    const std::vector<Distribution> set = {point("only", 0, 1)};
    const auto chosen = select_robust(table, set);
    require(chosen.has_value() && *chosen == 1, "tie selects the smaller index");
}

void test_no_candidates_returns_nullopt() {
    const LossTable table(0, 2);
    const std::vector<Distribution> set = {point("only", 0, 2)};
    require(!select_robust(table, set).has_value(), "no candidates gives nullopt");
}

void test_invalid_inputs_are_rejected() {
    const LossTable table = make_table();
    require(throws([&] { (void)expected_losses(table, Distribution{"short", 1.0, {1.0}}); }),
            "wrong probability count is rejected");
    require(throws([&] { (void)expected_losses(table, Distribution{"sum", 1.0, {0.5, 0.4, 0.0}}); }),
            "probabilities that do not sum to 1 are rejected");
    require(throws([&] { (void)expected_losses(table, Distribution{"neg", 1.0, {1.5, -0.5, 0.0}}); }),
            "negative probability is rejected");
    require(throws([&] { (void)aggregate_losses(table, std::span<const Distribution>{}, Aggregate::kWorst); }),
            "empty set is rejected");
    const std::vector<Distribution> valid_set = {point("z", 0, 3)};
    const std::vector<Distribution> zero_weight = {
        Distribution{"w", 0.0, {1.0, 0.0, 0.0}},
    };
    require(throws([&] { (void)aggregate_losses(table, zero_weight, Aggregate::kMean); }),
            "zero total weight is rejected for mean");
    require(!throws([&] { (void)aggregate_losses(table, valid_set, Aggregate::kWorst); }),
            "a valid set is accepted for worst");
    require(throws([&] {
                const std::vector<Distribution> negative_weight = {
                    Distribution{"n", -1.0, {1.0, 0.0, 0.0}},
                };
                (void)aggregate_losses(table, negative_weight, Aggregate::kWorst);
            }),
            "negative weight is rejected");
}

void test_table_rejects_bad_values_and_missing_cells() {
    require(throws([] { (void)LossTable(2, 0); }), "zero outcome count is rejected");
    LossTable table(2, 2);
    require(throws([&] { table.set_loss(0, 0, std::numeric_limits<double>::quiet_NaN()); }), "NaN loss is rejected");
    require(throws([&] { table.set_loss(2, 0, 1.0); }), "candidate index out of range is rejected");
    require(throws([&] { (void)table.loss(0, 0); }), "missing loss is not filled with zero");
    const std::vector<Distribution> set = {point("p", 0, 2)};
    require(throws([&] { (void)select_robust(table, set); }), "selection over missing cells is rejected");
}

/* {
  "責務": "held-out 系統の分割の検査と、学習入力への混入の検出を確かめる（Issue #287）",
  "処理": [
    "妥当な分割が通ることを確かめる",
    "held-out が空・重複・空文字・学習との重なりを拒否することを確かめる",
    "混入の検出が重複なしで辞書順に返すことを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "期待と違えば runtime_error"
  ]
} */
void test_heldout_split() {
    const HeldOutSplit good{{"ai_a", "ai_b"}, {"ai_c"}};
    require(!throws([&] { validate_heldout_split(good); }), "valid split is accepted");
    require(throws([] { validate_heldout_split(HeldOutSplit{{"ai_a"}, {}}); }), "empty held-out list is rejected");
    require(throws([] { validate_heldout_split(HeldOutSplit{{"ai_a", "ai_a"}, {"ai_c"}}); }),
            "duplicate training id is rejected");
    require(throws([] { validate_heldout_split(HeldOutSplit{{"ai_a"}, {"ai_c", "ai_c"}}); }),
            "duplicate held-out id is rejected");
    require(throws([] { validate_heldout_split(HeldOutSplit{{""}, {"ai_c"}}); }), "empty family id is rejected");
    require(throws([] { validate_heldout_split(HeldOutSplit{{"ai_a", "ai_c"}, {"ai_c"}}); }),
            "overlap between train and held-out is rejected");
    const std::vector<std::string> training = {"ai_c", "ai_a", "ai_c", "ai_b"};
    const std::vector<std::string> heldout = {"ai_c", "ai_d"};
    const std::vector<std::string> leaks = find_heldout_leaks(training, heldout);
    require(leaks == std::vector<std::string>{"ai_c"}, "leak is reported once");
    require(find_heldout_leaks(std::vector<std::string>{"ai_a"}, heldout).empty(),
            "no leak when training avoids held-out");
}

/* {
  "責務": "held-out 系統のサンプルを学習候補から外す純粋関数の挙動を確かめる",
  "処理": [
    "held-out が無ければ全添字を返す",
    "held-out 系統の添字を除き、残りを昇順で返す",
    "空の系統の識別子は例外にする",
    "全て held-out なら空を返す"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "空の系統の識別子で invalid_argument を送出することを確かめる"
  ]
} */
void test_select_training_indices() {
    const std::vector<std::string> samples = {"ai_c", "ai_a", "ai_d", "ai_b", "ai_c"};
    const std::vector<std::string> heldout = {"ai_c", "ai_d"};
    require(select_training_indices(samples, heldout) == std::vector<std::size_t>{1, 3},
            "held-out samples are removed and the rest keep ascending order");
    require(select_training_indices(samples, std::vector<std::string>{"ai_z"}) ==
                std::vector<std::size_t>{0, 1, 2, 3, 4},
            "no held-out family keeps every sample");
    require(select_training_indices(std::vector<std::string>{"ai_c"}, heldout).empty(),
            "all held-out samples leave no training index");
    require(throws([&] { select_training_indices(std::vector<std::string>{"ai_a", ""}, heldout); }),
            "empty family id is rejected");
}

} // namespace

/* {
  "責務": {
    "test_tv_ball_worst_case": "全変動距離の球の内側の最悪の期待損失と、その分布を確かめる"
  },
  "処理": [
    "半径0で基準分布の期待損失に一致することを確かめる",
    "半径が十分大きいと損失の最大区分に全確率が移ることを確かめる",
    "小さい半径では損失の小さい区分から移すことを確かめる",
    "点分布の基準では半径によらず変わらないことを確かめる",
    "半径の増加に対して最悪値が下がらないことを確かめる",
    "不正な入力を拒否することを確かめる"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "期待と違えば runtime_error"
  ]
} */
void test_tv_ball_worst_case() {
    const std::vector<double> losses = {1.0, 5.0, 3.0};
    const std::vector<double> base = {0.5, 0.25, 0.25};

    const auto none = worst_case_tv_ball(losses, base, 0.0);
    require(near(none.value, 2.5), "radius 0 gives the base expected loss");
    require(none.distribution == base, "radius 0 keeps the base distribution");

    const auto all = worst_case_tv_ball(losses, base, 1.0);
    require(near(all.value, 5.0), "radius 1 moves all mass to the largest loss");
    require(near(all.distribution[1], 1.0) && near(all.distribution[0], 0.0) &&
                near(all.distribution[2], 0.0),
            "radius 1 gives the point mass on the largest-loss outcome");

    const auto small = worst_case_tv_ball(losses, base, 0.1);
    require(near(small.value, 2.9), "radius 0.1 moves mass from the smallest loss outcome");
    require(near(small.distribution[0], 0.4) && near(small.distribution[1], 0.35) &&
                near(small.distribution[2], 0.25),
            "radius 0.1 removes only from the lowest-loss outcome first");

    const std::vector<double> point = {0.0, 1.0, 0.0};
    require(near(worst_case_tv_ball(losses, point, 0.3).value, 5.0),
            "point mass on the largest loss stays unchanged");

    double previous = worst_case_tv_ball(losses, base, 0.0).value;
    for (const double radius : {0.05, 0.2, 0.4, 0.6, 0.8, 1.0}) {
        const double value = worst_case_tv_ball(losses, base, radius).value;
        require(value + 1e-12 >= previous, "worst value does not decrease as radius grows");
        previous = value;
    }

    const std::vector<double> tie = {4.0, 4.0};
    require(near(worst_case_tv_ball(tie, std::vector<double>{0.5, 0.5}, 0.2).distribution[0], 0.7),
            "tie moves mass to the smaller index among the largest losses");

    require(throws([&] { worst_case_tv_ball(std::vector<double>{}, std::vector<double>{}, 0.1); }),
            "empty outcome set is rejected");
    require(throws([&] { worst_case_tv_ball(losses, std::vector<double>{0.5, 0.5}, 0.1); }),
            "size mismatch is rejected");
    require(throws([&] { worst_case_tv_ball(losses, std::vector<double>{0.5, 0.25, 0.2}, 0.1); }),
            "base not summing to 1 is rejected");
    require(throws([&] { worst_case_tv_ball(losses, std::vector<double>{1.5, -0.25, -0.25}, 0.1); }),
            "negative base probability is rejected");
    require(throws([&] { worst_case_tv_ball(losses, base, -0.1); }), "negative radius is rejected");
    require(throws([&] { worst_case_tv_ball(losses, base, 1.5); }), "radius above 1 is rejected");
    require(throws([&] { worst_case_tv_ball(std::vector<double>{1.0, std::numeric_limits<double>::infinity(), 0.0}, base, 0.1); }),
            "non-finite loss is rejected");
}

int main() {
    try {
        test_expected_losses();
        test_point_mass_matches_column();
        test_worst_and_mean();
        test_zero_weight_counts_in_worst_only();
        test_select_robust_picks_minimum_worst();
        test_point_set_matches_plain_minimum();
        test_tie_prefers_smaller_index();
        test_no_candidates_returns_nullopt();
        test_invalid_inputs_are_rejected();
        test_table_rejects_bad_values_and_missing_cells();
        test_heldout_split();
        test_select_training_indices();
        test_tv_ball_worst_case();
    } catch (const std::exception& error) {
        std::cerr << "distribution_shift_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "distribution_shift_test passed\n";
    return 0;
}
