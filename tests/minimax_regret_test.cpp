#include "kadoka/minimax_regret/minimax_regret.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::minimax_regret::anytime_minimax_regret;
using kadoka::minimax_regret::calibrate_regret;
using kadoka::minimax_regret::CvarRegretCriterion;
using kadoka::minimax_regret::ExpectedRegretCriterion;
using kadoka::minimax_regret::hindsight_best;
using kadoka::minimax_regret::MinimaxRegretCriterion;
using kadoka::minimax_regret::plausible_only;
using kadoka::minimax_regret::realized_regret;
using kadoka::minimax_regret::RegretInterval;
using kadoka::minimax_regret::RegretMatrix;
using kadoka::minimax_regret::RobustRegretCriterion;
using kadoka::minimax_regret::Scenario;
using kadoka::minimax_regret::select_regret;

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
    "差の絶対値を許容誤差と比べる"
  ],
  "引数": {
    "lhs": "比較値",
    "rhs": "比較値"
  },
  "戻り値": {
    "same": "許容誤差内ならtrue"
  },
  "副作用": [],
  "エラー": [
    "なし"
  ]
} */
bool near(const double lhs, const double rhs) {
    return std::abs(lhs - rhs) < 1e-9;
}

/* {
  "責務": {
    "make_scenarios": "確率と有効性つきの場合の一覧を作る"
  },
  "処理": [
    "指定した件数の Scenario を順に作る"
  ],
  "引数": {
    "probabilities": "場合ごとの確率",
    "plausible": "場合ごとのもっともらしさ"
  },
  "戻り値": {
    "scenarios": "場合の一覧"
  },
  "副作用": [],
  "エラー": [
    "なし"
  ]
} */
std::vector<Scenario> make_scenarios(const std::vector<double>& probabilities, const std::vector<bool>& plausible) {
    std::vector<Scenario> scenarios;
    for (std::size_t i = 0; i < probabilities.size(); ++i)
        scenarios.push_back(Scenario{"s" + std::to_string(i + 1), probabilities[i], plausible[i]});
    return scenarios;
}

/* {
  "責務": "0,120,30; 40,20,50; 300,0,0",
  "処理": [
    "場合ごとの後知恵最善を決め、後悔に対応する評価値を設定する"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": {
    "matrix": "3候補・3場合の行列（場合の確率は等しい）"
  },
  "副作用": [],
  "エラー": [
    "なし"
  ]
} */
RegretMatrix issue_matrix() {
    RegretMatrix matrix(3, make_scenarios({1.0, 1.0, 1.0}, {true, true, true}));
    // 場合1: 後知恵最善は 300（A）。後悔は A=0, B=40, C=300。
    matrix.set_value(0, 0, 300.0);
    matrix.set_value(1, 0, 260.0);
    matrix.set_value(2, 0, 0.0);
    // 場合2: 後知恵最善は 200（C）。後悔は A=120, B=20, C=0。
    matrix.set_value(0, 1, 80.0);
    matrix.set_value(1, 1, 180.0);
    matrix.set_value(2, 1, 200.0);
    // 場合3: 後知恵最善は 100（C）。後悔は A=30, B=50, C=0。
    matrix.set_value(0, 2, 70.0);
    matrix.set_value(1, 2, 50.0);
    matrix.set_value(2, 2, 100.0);
    return matrix;
}

/* {
  "責務": {
    "check_hindsight_and_regret": "後知恵最善と後悔のセル値が期待どおりかを検査する"
  },
  "処理": [
    "場合ごとの最善を比べる",
    "代表セルの後悔を比べる"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "不一致ならruntime_error"
  ]
} */
void check_hindsight_and_regret() {
    const RegretMatrix matrix = issue_matrix();
    require(near(*hindsight_best(matrix, 0), 300.0), "hindsight best of scenario 1 must be 300");
    require(near(*hindsight_best(matrix, 1), 200.0), "hindsight best of scenario 2 must be 200");
    require(near(*hindsight_best(matrix, 2), 100.0), "hindsight best of scenario 3 must be 100");
    require(near(*kadoka::minimax_regret::regret(matrix, 0, 1), 120.0), "regret of A in scenario 2 must be 120");
    require(near(*kadoka::minimax_regret::regret(matrix, 1, 0), 40.0), "regret of B in scenario 1 must be 40");
}

/* {
  "責務": {
    "check_minimax_selects_least_worst_regret": "最大後悔を最小化する手（B）が選ばれ、期待値の最善とは異なることを検査する"
  },
  "処理": [
    "Minimax Regret で選ぶ",
    "最大後悔が A=120, B=50, C=300 であることを確かめる",
    "同じ行列で期待後悔の選択を比べる"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "不一致ならruntime_error"
  ]
} */
void check_minimax_selects_least_worst_regret() {
    // 後悔の行列を直接作ると、B は最大後悔 50 で最小になる。
    RegretMatrix matrix(3, make_scenarios({1.0, 1.0, 1.0}, {true, true, true}));
    const double regrets[3][3] = {{0.0, 120.0, 30.0}, {40.0, 20.0, 50.0}, {300.0, 0.0, 0.0}};
    for (std::size_t c = 0; c < 3; ++c) {
        for (std::size_t s = 0; s < 3; ++s) {
            // 後知恵最善を 1000 と置き、評価値 = 1000 - 後悔 とする。
            matrix.set_value(c, s, 1000.0 - regrets[c][s]);
        }
    }
    // 場合ごとの最善は 1000 で、後悔が上の表と一致する。
    const auto chosen = select_regret(MinimaxRegretCriterion{}, matrix);
    require(chosen.has_value() && *chosen == 1, "minimax regret must choose move B");

    // 期待後悔では A（平均 50）が B（平均 36.7）より悪く、平均だけなら B が選ばれる。
    const auto expected = select_regret(ExpectedRegretCriterion{}, matrix);
    require(expected.has_value() && *expected == 1, "expected regret must choose move B in this matrix");
}

/* {
  "責務": {
    "check_minimax_differs_from_expected": "最大後悔と期待後悔で選択が分かれる行列を検査する"
  },
  "処理": [
    "後知恵最善が各場合で一意に決まる3候補の行列を作る",
    "最大後悔で X、等確率の期待後悔で Y が選ばれることを確かめる",
    "確率を偏らせると Z が選ばれることを確かめる"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "不一致ならruntime_error"
  ]
} */
void check_minimax_differs_from_expected() {
    // 評価値の行（候補 X, Y, Z）。後悔は X=[10,10,10] Y=[0,0,25] Z=[50,50,0]。
    const double values[3][3] = {{90.0, 90.0, 90.0}, {100.0, 100.0, 75.0}, {50.0, 50.0, 100.0}};
    RegretMatrix matrix(3, make_scenarios({1.0, 1.0, 1.0}, {true, true, true}));
    for (std::size_t c = 0; c < 3; ++c)
        for (std::size_t s = 0; s < 3; ++s)
            matrix.set_value(c, s, values[c][s]);
    // 最大後悔は X=10, Y=25, Z=50 なので X。平均は X=10, Y=8.33, Z=33.3 なので Y。
    require(select_regret(MinimaxRegretCriterion{}, matrix) == std::optional<std::size_t>(0),
            "minimax regret must choose X (max 10)");
    require(select_regret(ExpectedRegretCriterion{}, matrix) == std::optional<std::size_t>(1),
            "expected regret must choose Y (mean 8.33)");

    // 確率を最後の場合に偏らせると、その場合で後悔が0のZが期待後悔で選ばれる。
    RegretMatrix skewed(3, make_scenarios({0.0001, 0.0001, 1.0}, {true, true, true}));
    for (std::size_t c = 0; c < 3; ++c)
        for (std::size_t s = 0; s < 3; ++s)
            skewed.set_value(c, s, values[c][s]);
    require(select_regret(ExpectedRegretCriterion{}, skewed) == std::optional<std::size_t>(2),
            "expected regret must follow the probability weights");
}

/* {
  "責務": {
    "check_missing_values_are_not_zero_filled": "欠損を0で補わず、欠損のある候補手を選ばないことを検査する"
  },
  "処理": [
    "欠損のある列を作る",
    "欠損のある列では後知恵最善が未定になり、どの候補手も選ばれないことを確かめる",
    "全候補が欠損なら nullopt を返すことを確かめる"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "不一致ならruntime_error"
  ]
} */
void check_missing_values_are_not_zero_filled() {
    RegretMatrix matrix(2, make_scenarios({1.0, 1.0}, {true, true}));
    // 候補0は場合1だけ設定（欠損あり）。候補1は完全。
    matrix.set_value(0, 0, 5.0);
    matrix.set_value(1, 0, 3.0);
    matrix.set_value(1, 1, 4.0);
    require(!matrix.value(0, 1).has_value(), "unset cell must stay missing");
    require(!kadoka::minimax_regret::regret(matrix, 0, 1).has_value(), "missing cell must have no regret");
    // 場合2の列に欠損があるので、後知恵最善は未定。候補1の後悔も定まらず、どの候補も選ばれない。
    require(!kadoka::minimax_regret::hindsight_best(matrix, 1).has_value(),
            "a column with a missing cell must have no hindsight best");
    require(!select_regret(MinimaxRegretCriterion{}, matrix).has_value(),
            "a column with a missing cell must leave every candidate unselected");

    RegretMatrix empty(2, make_scenarios({1.0}, {true}));
    require(!select_regret(MinimaxRegretCriterion{}, empty).has_value(), "all-missing matrix must select nothing");
    require(!select_regret(MinimaxRegretCriterion{}, RegretMatrix(2, {})).has_value(),
            "matrix without scenarios must select nothing");
}

/* {
  "責務": {
    "check_cancelled_column_does_not_pick_complete_candidate": "途中キャンセルで欠損のある列を持つ行列で、欠損を除いた最大による誤った後悔0の選択をしないことを検査する"
  },
  "処理": [
    "候補0を完全、候補1を場合2だけ欠損にした行列を作る",
    "場合2の後知恵最善が未定であることを確かめる",
    "候補0の場合2の後悔が定まらないことを確かめる",
    "最小後悔の選択が nullopt であることを確かめる"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "不一致ならruntime_error"
  ]
} */
void check_cancelled_column_does_not_pick_complete_candidate() {
    // 欠損を除いて最大を取ると、場合2の最善が候補0の50になり、候補0の後悔が0に見えてしまう。
    RegretMatrix matrix(2, make_scenarios({1.0, 1.0}, {true, true}));
    matrix.set_value(0, 0, 50.0);
    matrix.set_value(0, 1, 50.0);
    matrix.set_value(1, 0, 100.0);
    require(!hindsight_best(matrix, 1).has_value(), "a cancelled column must have no hindsight best");
    require(!kadoka::minimax_regret::regret(matrix, 0, 1).has_value(),
            "a complete candidate must have no regret in a column with a missing cell");
    require(!select_regret(MinimaxRegretCriterion{}, matrix).has_value(),
            "a cancelled matrix must not select a candidate from a wrong hindsight best");
}

/* {
  "責務": {
    "check_zero_total_probability_selects_nothing": "確率の合計が0の期待後悔は例外にせず nullopt を返し、他の方式は影響を受けないことを検査する"
  },
  "処理": [
    "確率が全て0の場合を作る",
    "期待後悔の選択が nullopt であることを確かめる",
    "最大後悔の選択は影響を受けないことを確かめる"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "不一致ならruntime_error"
  ]
} */
void check_zero_total_probability_selects_nothing() {
    RegretMatrix matrix(2, make_scenarios({0.0, 0.0}, {true, true}));
    matrix.set_value(0, 0, 1.0);
    matrix.set_value(0, 1, 2.0);
    matrix.set_value(1, 0, 3.0);
    matrix.set_value(1, 1, 1.0);
    // 後悔は候補0が [2, 0]、候補1が [0, 1]。最大後悔は候補1（1）が候補0（2）より小さい。
    require(!select_regret(ExpectedRegretCriterion{}, matrix).has_value(),
            "expected regret with zero total probability must select nothing");
    require(select_regret(MinimaxRegretCriterion{}, matrix) == std::optional<std::size_t>(1),
            "minimax regret must not depend on the probabilities");
}

/* {
  "責務": {
    "check_ties_keep_first": "同点のとき先の候補手が残ることを検査する"
  },
  "処理": [
    "同じ後悔の2候補を作る",
    "先の候補が選ばれることを確かめる"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "不一致ならruntime_error"
  ]
} */
void check_ties_keep_first() {
    RegretMatrix matrix(2, make_scenarios({1.0, 1.0}, {true, true}));
    for (std::size_t c = 0; c < 2; ++c)
        for (std::size_t s = 0; s < 2; ++s)
            matrix.set_value(c, s, 7.0);
    require(select_regret(MinimaxRegretCriterion{}, matrix) == std::optional<std::size_t>(0),
            "tie must keep the earlier candidate");
}

/* {
  "責務": {
    "check_plausibility_filter": "もっともらしくない場合や確率の低い場合を除き、その結果で選択が変わることを検査する"
  },
  "処理": [
    "低確率の場合で最悪になる候補を作る",
    "絞り込み前後で選択が変わることを確かめる",
    "絞り込み後の件数を確かめる"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "不一致ならruntime_error"
  ]
} */
void check_plausibility_filter() {
    // 場合3（確率0.01、もっともらしくない扱い）でだけ A の後悔が大きい。
    RegretMatrix matrix(2, make_scenarios({1.0, 1.0, 0.01}, {true, true, false}));
    const double values[2][3] = {{100.0, 100.0, 0.0}, {90.0, 90.0, 90.0}};
    for (std::size_t c = 0; c < 2; ++c)
        for (std::size_t s = 0; s < 3; ++s)
            matrix.set_value(c, s, values[c][s]);
    // 絞り込みなしでは A の最大後悔が 90、B は 10 なので B が選ばれる。
    require(select_regret(MinimaxRegretCriterion{}, matrix) == std::optional<std::size_t>(1),
            "without filter the minimax choice must be B");

    // もっともらしくない場合を除くと、A の最大後悔は 0 になるので A が選ばれる。
    const RegretMatrix filtered = plausible_only(matrix, 0.0);
    require(filtered.scenario_count() == 2, "implausible scenario must be removed");
    require(select_regret(MinimaxRegretCriterion{}, filtered) == std::optional<std::size_t>(0),
            "after filtering the tie must keep A");

    // 確率の下限で除く場合も同じ件数になる。
    require(plausible_only(matrix, 0.5).scenario_count() == 2, "low-probability scenario must be removed");
    bool rejected = false;
    try {
        (void)plausible_only(matrix, -0.1);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "negative minimum probability must be rejected");
}

/* {
  "責務": {
    "check_cvar_and_robust_variants": "CVaR（上側の平均）と頑健な後悔（平均 + λ標準偏差）の値を検査する"
  },
  "処理": [
    "CVaR の alpha=1 が平均と一致することを確かめる",
    "alpha が小さいとき上側の平均になることを確かめる",
    "lambda=0 が平均と一致することを確かめる"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "不一致ならruntime_error"
  ]
} */
void check_cvar_and_robust_variants() {
    const std::vector<double> regrets{1.0, 2.0, 3.0, 4.0, 10.0};
    const std::vector<double> weights{1.0, 1.0, 1.0, 1.0, 1.0};
    require(near(CvarRegretCriterion(1.0).aggregate(regrets, weights), 4.0), "CVaR alpha=1 must be the mean");
    // alpha=0.4 は件数 ceil(2.0)=2 なので上位2件 (10, 4) の平均 7。
    require(near(CvarRegretCriterion(0.4).aggregate(regrets, weights), 7.0), "CVaR alpha=0.4 must average top two");
    // alpha が極小でも少なくとも1件を使う。
    require(near(CvarRegretCriterion(0.01).aggregate(regrets, weights), 10.0), "CVaR must use at least one case");
    require(near(RobustRegretCriterion(0.0).aggregate(regrets, weights), 4.0), "lambda=0 must be the mean");
    // 母標準偏差は sqrt(((3^2)+(2^2)+(1^2)+0+(6^2))/5) = sqrt(10)。
    require(near(RobustRegretCriterion(1.0).aggregate(regrets, weights), 4.0 + std::sqrt(10.0)),
            "robust regret must add lambda times the population deviation");
}

/* {
  "責務": {
    "check_invalid_inputs_are_rejected": "不正な入力を例外で拒否することを検査する"
  },
  "処理": [
    "非有限の評価値、負の確率、範囲外の添字、不正な alpha と lambda、確率合計0の期待後悔を試す"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "拒否されなければruntime_error"
  ]
} */
void check_invalid_inputs_are_rejected() {
    const auto expect_throw = [](auto&& action, const std::string& message) {
        bool thrown = false;
        try {
            action();
        } catch (const std::exception&) {
            thrown = true;
        }
        require(thrown, message);
    };
    RegretMatrix matrix(2, make_scenarios({1.0, 1.0}, {true, true}));
    expect_throw([&] { matrix.set_value(0, 0, std::numeric_limits<double>::infinity()); },
                 "non-finite value must be rejected");
    expect_throw([&] { matrix.set_value(5, 0, 1.0); }, "out-of-range candidate must be rejected");
    expect_throw([&] { (void)matrix.value(0, 9); }, "out-of-range scenario must be rejected");
    expect_throw([] { RegretMatrix bad(1, make_scenarios({-1.0}, {true})); }, "negative probability must be rejected");
    expect_throw([] { (void)CvarRegretCriterion(0.0); }, "CVaR alpha of 0 must be rejected");
    expect_throw([] { (void)CvarRegretCriterion(1.5); }, "CVaR alpha above 1 must be rejected");
    expect_throw([] { (void)RobustRegretCriterion(-0.1); }, "negative lambda must be rejected");
    expect_throw([] { (void)MinimaxRegretCriterion{}.aggregate({}, {}); }, "empty regrets must be rejected");
    expect_throw(
        [] {
            const std::vector<double> regrets{1.0};
            const std::vector<double> weights{0.0};
            (void)ExpectedRegretCriterion{}.aggregate(regrets, weights);
        },
        "zero total probability must be rejected");
}

/* {
  "責務": {
    "check_anytime_bounds": "途中打ち切りの区間で、他より確実に悪い候補を除き、確定できるかを検査する"
  },
  "処理": [
    "明らかに悪い候補を含む区間を作る",
    "除外と最良候補の確定を確かめる",
    "区間が重なるときは確定しないことを確かめる"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "不一致ならruntime_error"
  ]
} */
void check_anytime_bounds() {
    // 候補0は最大後悔が [1,2] と確実に小さい。候補1は下限が 5 で、候補0の上限 2 より大きいので除かれる。
    const std::vector<std::vector<RegretInterval>> settled{
        {{0.5, 1.0}, {1.0, 2.0}},
        {{5.0, 6.0}, {0.0, 1.0}},
    };
    const auto result = anytime_minimax_regret(settled);
    require(result.best == std::optional<std::size_t>(0), "anytime best must be candidate 0");
    require(result.remaining == std::vector<std::size_t>{0}, "dominated candidate must be dropped");
    require(result.settled, "non-overlapping bounds must settle the choice");

    // 候補0と1の区間が重なるときは、確定せず両方が残る。
    const std::vector<std::vector<RegretInterval>> overlapping{
        {{0.0, 10.0}},
        {{1.0, 8.0}},
    };
    const auto open = anytime_minimax_regret(overlapping);
    require(open.best == std::optional<std::size_t>(1), "anytime best must be the smaller upper bound");
    require(open.remaining.size() == 2, "overlapping candidates must both remain");
    require(!open.settled, "overlapping bounds must not be settled");

    // 場合が無い候補は除かれ、全候補が無ければ best は nullopt になる。
    const std::vector<std::vector<RegretInterval>> none{{}, {}};
    const auto empty = anytime_minimax_regret(none);
    require(!empty.best.has_value() && empty.remaining.empty() && !empty.settled,
            "no scenarios must yield no selection");

    bool rejected = false;
    try {
        const std::vector<std::vector<RegretInterval>> invalid{{{2.0, 1.0}}};
        (void)anytime_minimax_regret(invalid);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "lower bound above upper bound must be rejected");
}

/* {
  "責務": {
    "check_realized_regret_and_calibration": "対局後の実現後悔と較正の要約を検査する"
  },
  "処理": [
    "後知恵最善と指した手の差を求める",
    "予測と実現の平均・平均絶対誤差を確かめる",
    "件数不一致を拒否する"
  ],
  "引数": [
    "なし"
  ],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "不一致ならruntime_error"
  ]
} */
void check_realized_regret_and_calibration() {
    require(near(realized_regret(100.0, 70.0), 30.0), "realized regret must be hindsight minus played");
    const std::vector<double> predicted{10.0, 20.0};
    const std::vector<double> realized{12.0, 17.0};
    const auto summary = calibrate_regret(predicted, realized);
    require(summary.count == 2, "calibration count must be 2");
    require(near(summary.mean_predicted, 15.0), "mean predicted must be 15");
    require(near(summary.mean_realized, 14.5), "mean realized must be 14.5");
    require(near(summary.mean_absolute_error, 2.5), "mean absolute error must be 2.5");

    bool rejected = false;
    try {
        const std::vector<double> short_list{1.0};
        (void)calibrate_regret(predicted, short_list);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "mismatched calibration counts must be rejected");
}

} // namespace

int main() {
    try {
        check_hindsight_and_regret();
        check_minimax_selects_least_worst_regret();
        check_minimax_differs_from_expected();
        check_missing_values_are_not_zero_filled();
        check_cancelled_column_does_not_pick_complete_candidate();
        check_zero_total_probability_selects_nothing();
        check_ties_keep_first();
        check_plausibility_filter();
        check_cvar_and_robust_variants();
        check_invalid_inputs_are_rejected();
        check_anytime_bounds();
        check_realized_regret_and_calibration();
    } catch (const std::exception& error) {
        std::cerr << "kadoka_minimax_regret_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "kadoka_minimax_regret_test passed\n";
    return 0;
}
