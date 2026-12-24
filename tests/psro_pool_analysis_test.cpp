#include "kadoka/psro/pool_analysis.hpp"

#include <algorithm>
#include <cmath>
#include <iostream>
#include <numeric>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::psro::assign_match_pairs;
using kadoka::psro::build_win_rate_matrix;
using kadoka::psro::exploitability;
using kadoka::psro::hall_of_fame;
using kadoka::psro::normalize_weights;
using kadoka::psro::PairTally;
using kadoka::psro::redundancy_representatives;
using kadoka::psro::response_targets;
using kadoka::psro::solve_meta_strategy;
using kadoka::psro::specialist_candidates;
using kadoka::psro::WinRateMatrix;

/* {
  "責務": {
    "require": "条件が偽なら検証失敗を例外で報告する"
  },
  "処理": [
    "条件が偽なら std::runtime_error を投げる"
  ],
  "引数": {
    "condition": "期待条件",
    "message": "失敗理由"
  },
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "期待条件が偽なら std::runtime_error"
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
    "rhs": "比較値",
    "tolerance": "許容誤差"
  },
  "戻り値": {
    "same": "許容誤差内ならtrue"
  },
  "副作用": [],
  "エラー": []
} */
bool near(const double lhs, const double rhs, const double tolerance) {
    return std::abs(lhs - rhs) <= tolerance;
}

/* {
  "責務": {
    "rock_paper_scissors": "じゃんけんの勝率行列（0:グー、1:チョキ、2:パー）を作る"
  },
  "処理": [
    "勝ち負けを勝率1と0で置き、対角を0.5にする"
  ],
  "引数": [],
  "戻り値": {
    "matrix": "じゃんけんの勝率行列"
  },
  "副作用": [],
  "エラー": []
} */
WinRateMatrix rock_paper_scissors() {
    return WinRateMatrix({
        {0.5, 0.0, 1.0},
        {1.0, 0.5, 0.0},
        {0.0, 1.0, 0.5},
    });
}

/* {
  "責務": {
    "pool_with_specialist": "苦手な相手の一部に強く、全体では弱い AI を含む4件の勝率行列を作る"
  },
  "処理": [
    "0番は混合戦略の代表、3番だけが1番に強く、全体では弱い"
  ],
  "引数": [],
  "戻り値": {
    "matrix": "特化候補を含む勝率行列"
  },
  "副作用": [],
  "エラー": []
} */
WinRateMatrix pool_with_specialist() {
    return WinRateMatrix({
        {0.5, 0.2, 0.2, 0.9},
        {0.8, 0.5, 0.5, 0.1},
        {0.8, 0.5, 0.5, 0.7},
        {0.1, 0.9, 0.3, 0.5},
    });
}

/* {
  "責務": {
    "test_validation": "勝率行列と重みの不正な入力が例外になることを検証する"
  },
  "処理": [
    "非正方・範囲外・対角不正・相補不成立・重みの不正を例外として確認する"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "期待に反すれば std::runtime_error"
  ]
} */
void test_validation() {
    auto rejects = [](auto make) {
        try {
            make();
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    require(rejects([] { WinRateMatrix({{0.5, 0.5}}); }), "非正方を拒否する");
    require(rejects([] { WinRateMatrix({{0.5, 1.5}, {-0.5, 0.5}}); }), "範囲外を拒否する");
    require(rejects([] { WinRateMatrix({{0.4, 0.6}, {0.4, 0.6}}); }), "対角が0.5でない行列を拒否する");
    require(rejects([] { WinRateMatrix({{0.5, 0.7}, {0.7, 0.5}}); }), "相補関係を満たさない行列を拒否する");
    require(rejects([] { WinRateMatrix(std::vector<std::vector<double>>{}); }), "空の行列を拒否する");
    const auto matrix = rock_paper_scissors();
    require(rejects([&] { normalize_weights(matrix, {1.0, 1.0}); }), "重みの数が違えば拒否する");
    require(rejects([&] { normalize_weights(matrix, {0.0, 0.0, 0.0}); }), "合計0の重みを拒否する");
    require(rejects([&] { normalize_weights(matrix, {1.0, -1.0, 1.0}); }), "負の重みを拒否する");
    require(rejects([&] { solve_meta_strategy(matrix, 0); }), "反復回数0を拒否する");
    require(rejects([&] { hall_of_fame(matrix, 0); }), "選ぶ件数0を拒否する");
    require(rejects([&] { response_targets(matrix, {1.0, 0.0, 0.0}, 0); }), "返す件数0を拒否する");
    require(rejects([&] { redundancy_representatives(matrix, 1.5); }), "閾値の範囲外を拒否する");
}

/* {
  "責務": {
    "test_meta_strategy": "じゃんけんのメタ戦略が一様分布に近づき、幅が狭くなることを検証する"
  },
  "処理": [
    "fictitious play を3000回回し、重みと幅を確認する"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "期待に反すれば std::runtime_error"
  ]
} */
void test_meta_strategy() {
    const auto solution = solve_meta_strategy(rock_paper_scissors(), 3000);
    require(solution.weights.size() == 3, "重みは AI の数と同じ長さ");
    for (const double weight : solution.weights)
        require(near(weight, 1.0 / 3.0, 0.05), "じゃんけんの重みは約1/3");
    require(near(std::accumulate(solution.weights.begin(), solution.weights.end(), 0.0), 1.0, 1e-9), "重みの合計は1");
    require(solution.value_lower <= solution.value_upper + 1e-12, "下界は上界以下");
    require(solution.gap < 0.05, "幅が十分に狭い");
    require(near(solution.value_lower, 0.0, 0.05) && near(solution.value_upper, 0.0, 0.05), "じゃんけんの値は0付近");
    const auto again = solve_meta_strategy(rock_paper_scissors(), 3000);
    require(again.weights == solution.weights, "結果は決定的");
}

/* {
  "責務": {
    "test_exploitability": "混合戦略の搾取されやすさが、純戦略と一様分布で正しく変わることを検証する"
  },
  "処理": [
    "グー一択は紙に0.5、一様分布は0と評価される"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "期待に反すれば std::runtime_error"
  ]
} */
void test_exploitability() {
    const auto matrix = rock_paper_scissors();
    require(near(exploitability(matrix, {1.0, 0.0, 0.0}), 0.5, 1e-9), "グー一択は0.5搾取される");
    require(near(exploitability(matrix, {1.0, 1.0, 1.0}), 0.0, 1e-9), "一様分布は搾取されない");
}

/* {
  "責務": {
    "test_response_targets": "混合戦略が苦手な相手を、勝率の低い順に返すことを検証する"
  },
  "処理": [
    "グー一択の苦手はパーで、件数の上限と同点の順序も確認する"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "期待に反すれば std::runtime_error"
  ]
} */
void test_response_targets() {
    const auto matrix = pool_with_specialist();
    const auto one = response_targets(matrix, {1.0, 0.0, 0.0, 0.0}, 1);
    require(one.size() == 1 && one[0].opponent == 1, "最も苦手な相手は1番（同点は番号順）");
    require(near(one[0].mixture_win_rate, 0.2, 1e-9), "苦手な相手への勝率は0.2");
    const auto all = response_targets(matrix, {1.0, 0.0, 0.0, 0.0}, 10);
    require(all.size() == 4, "件数は AI の数で切り詰める");
    require(all[2].opponent == 0 || all[2].opponent == 3, "残りは勝率の高い順");
}

/* {
  "責務": {
    "test_redundancy": "プロファイルが同じ AI を1つにまとめ、比較できない2件は重複としないことを検証する"
  },
  "処理": [
    "同じ行の AI を代表に寄せ、異なる AI は代表のままにする"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "期待に反すれば std::runtime_error"
  ]
} */
void test_redundancy() {
    const WinRateMatrix matrix({
        {0.5, 0.2, 0.9, 0.2},
        {0.8, 0.5, 0.3, 0.2},
        {0.1, 0.7, 0.5, 0.7},
        {0.8, 0.8, 0.3, 0.5},
    });
    const auto representatives = redundancy_representatives(matrix, 0.0);
    require(representatives == std::vector<std::size_t>({0, 1, 2, 1}), "完全一致の AI は代表1番へ寄せる");
    const WinRateMatrix two({{0.5, 0.3}, {0.7, 0.5}});
    require(redundancy_representatives(two, 1.0) == std::vector<std::size_t>({0, 1}),
            "比較できる相手がいない場合は重複としない");
}

/* {
  "責務": {
    "test_hall_of_fame": "負かせる相手を広げる順に Hall of Fame を選ぶことを検証する"
  },
  "処理": [
    "じゃんけんでは3件すべて選び、件数超過は切り詰める"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "期待に反すれば std::runtime_error"
  ]
} */
void test_hall_of_fame() {
    const auto matrix = rock_paper_scissors();
    require(hall_of_fame(matrix, 3) == std::vector<std::size_t>({0, 1, 2}), "じゃんけんは3件すべて選ぶ");
    require(hall_of_fame(matrix, 10).size() == 3, "件数は AI の数で切り詰める");
    const WinRateMatrix flat({{0.5, 0.5}, {0.5, 0.5}});
    require(hall_of_fame(flat, 2).empty(), "負かせる相手がいなければ選ばない");
}

/* {
  "責務": {
    "test_specialists": "苦手な相手に強く、全体では弱い AI だけを特化候補にすることを検証する"
  },
  "処理": [
    "3番だけが1番に0.9で勝ち、全体平均は0.5未満で、特化候補として残る"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "期待に反すれば std::runtime_error"
  ]
} */
void test_specialists() {
    const auto candidates = specialist_candidates(pool_with_specialist(), {1.0, 0.0, 0.0, 0.0}, 0.3);
    require(candidates.size() == 1, "特化候補は3番だけ");
    require(candidates[0].member == 3, "特化候補の番号は3");
    require(candidates[0].niche_size == 1, "苦手な相手のうち1件に強く勝つ");
    require(candidates[0].hard_count == 2, "苦手な相手は2件");
    require(near(candidates[0].overall_win_rate, 0.45, 1e-9), "全体の平均勝率は0.45");
    require(specialist_candidates(pool_with_specialist(), {1.0, 0.0, 0.0, 0.0}, 0.5).empty(),
            "margin が大きすぎれば候補は無い");
}

/* {
  "責務": {
    "expect_invalid": "関数が std::invalid_argument を送出するかを判定する"
  },
  "処理": [
    "関数を呼び、std::invalid_argument が送出されれば true を返す"
  ],
  "引数": {
    "action": "呼び出す処理"
  },
  "戻り値": {
    "rejected": "std::invalid_argument が送出されたら true"
  },
  "副作用": [],
  "エラー": [
    "std::invalid_argument 以外の例外は呼び出し元へ伝播する"
  ]
} */
template <typename Action> bool expect_invalid(Action action) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return true;
    }
    return false;
}

/* {
  "責務": {
    "test_build_matrix": "対局集計から勝率行列を作る規則（引き分け0.5勝、逆順の集計、不正な入力の拒否）を検証する"
  },
  "処理": [
    "3 AI の集計から各セルの勝率を確認する",
    "不正な集計（欠落、重複、対局数0、範囲外、同一AI、AI数0）は std::invalid_argument で拒否されることを確認する"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "期待に反すれば std::runtime_error"
  ]
} */
void test_build_matrix() {
    // 0対1: 3勝1分0敗 -> 0.875、0対2: 1勝1分1敗 -> 0.5（逆順で集計）、1対2: 0勝0分4敗 -> 0
    const std::vector<PairTally> tallies = {
        {0, 1, 3, 1, 0},
        {2, 0, 1, 0, 1},
        {1, 2, 0, 0, 4},
    };
    const WinRateMatrix matrix = build_win_rate_matrix(3, tallies);
    require(matrix.size() == 3, "行列の大きさは3");
    require(near(matrix.at(0, 1), 0.875, 1e-9), "0対1の勝率は0.875");
    require(near(matrix.at(1, 0), 0.125, 1e-9), "1対0の勝率は0.125");
    require(near(matrix.at(0, 2), 0.5, 1e-9), "0対2の勝率は0.5（逆順の集計でも同じ）");
    require(near(matrix.at(2, 0), 0.5, 1e-9), "2対0の勝率は0.5");
    require(near(matrix.at(1, 2), 0.0, 1e-9), "1対2の勝率は0");
    require(near(matrix.at(2, 1), 1.0, 1e-9), "2対1の勝率は1");
    require(near(matrix.at(1, 1), 0.5, 1e-9), "対角は0.5");

    const std::vector<PairTally> complete = {{0, 1, 1, 0, 0}, {0, 2, 1, 0, 0}, {1, 2, 1, 0, 0}};
    require(build_win_rate_matrix(1, {}).size() == 1, "AI が1つなら集計は不要");

    require(expect_invalid([] { build_win_rate_matrix(0, {}); }), "AI 数0は拒否");
    require(expect_invalid([&] { build_win_rate_matrix(3, {{0, 1, 1, 0, 0}, {0, 2, 1, 0, 0}}); }),
            "集計されていない組は拒否（未対局は仕様不足）");
    require(expect_invalid([&] {
                build_win_rate_matrix(3, {{0, 1, 1, 0, 0}, {1, 0, 1, 0, 0}, {0, 2, 1, 0, 0}, {1, 2, 1, 0, 0}});
            }),
            "同じ組の重複は拒否");
    require(expect_invalid([] { build_win_rate_matrix(2, {{0, 1, 0, 0, 0}}); }), "対局数0の組は拒否");
    require(expect_invalid([] { build_win_rate_matrix(2, {{0, 2, 1, 0, 0}}); }), "範囲外の番号は拒否");
    require(expect_invalid([] { build_win_rate_matrix(2, {{1, 1, 1, 0, 0}}); }), "同一AI同士は拒否");
    require(build_win_rate_matrix(3, complete).at(0, 2) == 1.0, "完全な集計は拒否されない");
}

/* {
  "責務": {
    "test_match_assignment": "対局割当の優先順位（重みの積÷（対局数+1））と入力の検証を確認する"
  },
  "処理": [
    "重みが一様な3件で、対局数の少ない組が先に並ぶことを確認する",
    "重みが0の AI を含む組の優先度が0になり、後ろに並ぶことを確認する",
    "件数の切り詰めと、不正な件数・集計が拒否されることを確認する"
  ],
  "引数": [],
  "戻り値": [],
  "副作用": [],
  "エラー": [
    "期待と異なる場合は検証失敗を例外で報告する"
  ]
} */
void test_match_assignment() {
    const WinRateMatrix matrix = rock_paper_scissors();
    // 組 (0,1) は4局済み。未対局の (0,2)(1,2) は同じ優先度で、番号順に並ぶ。
    const std::vector<PairTally> played = {{0, 1, 2, 0, 2}};
    const auto order = assign_match_pairs(matrix, {1.0, 1.0, 1.0}, played, 3);
    require(order.size() == 3, "件数3の割当は3件返す");
    require(order[0].first == 0 && order[0].second == 2, "未対局の組のうち番号の小さい組が先頭");
    require(order[1].first == 1 && order[1].second == 2, "同点の次は番号順");
    require(order[2].first == 0 && order[2].second == 1, "対局済みの組は最後");
    require(near(order[2].priority, (1.0 / 9.0) / 5.0, 1e-12), "優先度は重みの積を対局数+1で割った値");

    // 重み0の AI 0 を含む組は優先度0。非0の組 (1,2) が先頭になる。
    const auto zero = assign_match_pairs(matrix, {0.0, 1.0, 1.0}, {}, 10);
    require(zero.size() == 3, "組の総数を超える件数は切り詰め、3件返す");
    require(zero[0].first == 1 && zero[0].second == 2, "重みの積が大きい組が先頭");
    require(near(zero[1].priority, 0.0, 1e-12) && near(zero[2].priority, 0.0, 1e-12), "重み0の AI を含む組の優先度は0");

    require(assign_match_pairs(matrix, {1.0, 1.0, 1.0}, {}, 2).size() == 2, "件数2で2件に切り詰める");
    require(expect_invalid([&] { assign_match_pairs(matrix, {1.0, 1.0, 1.0}, {}, 0); }), "件数0は拒否");
    require(expect_invalid([&] { assign_match_pairs(matrix, {1.0, 1.0, 1.0}, {{0, 3, 1, 0, 0}}, 1); }),
            "範囲外の番号は拒否");
    require(expect_invalid([&] { assign_match_pairs(matrix, {1.0, 1.0, 1.0}, {{1, 1, 1, 0, 0}}, 1); }),
            "同一AI同士は拒否");
    require(expect_invalid([&] { assign_match_pairs(matrix, {1.0, 1.0, 1.0}, {{0, 1, 1, 0, 0}, {1, 0, 1, 0, 0}}, 1); }),
            "同じ組の重複は拒否");
    require(expect_invalid([&] { assign_match_pairs(matrix, {1.0, 1.0}, {}, 1); }), "重みの長さ不一致は拒否");
}

} /* namespace */

int main() {
    try {
        test_validation();
        test_meta_strategy();
        test_exploitability();
        test_response_targets();
        test_redundancy();
        test_hall_of_fame();
        test_specialists();
        test_build_matrix();
        test_match_assignment();
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    return 0;
}
