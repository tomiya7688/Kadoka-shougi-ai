#include "kadoka/pareto_selection/pareto_selection.hpp"

#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::pareto_selection::Direction;
using kadoka::pareto_selection::dominates;
using kadoka::pareto_selection::pareto_front;

/* {
  "責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する",
  "処理": "1: 条件が偽なら例外を送出する",
  "引数": "condition: 期待条件 / message: 失敗理由",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待条件が偽なら runtime_error"
} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {
  "責務": "test_dominance_rules: 全指標で劣らず1つ以上で優る場合だけ支配と判定することを検証する",
  "処理": "1: 全指標で優る場合を確かめる 2: 同じ値は支配しないことを確かめる 3: 一部だけ劣る場合は支配しないことを確かめる",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば runtime_error"
} */
void test_dominance_rules() {
    const std::vector<Direction> maximize{Direction::Maximize, Direction::Maximize};
    const std::vector<double> base{2.0, 3.0};
    require(dominates(std::vector<double>{2.0, 4.0}, base, maximize),
            "a better in one and equal in the rest must dominate");
    require(dominates(std::vector<double>{3.0, 4.0}, base, maximize), "a better in all metrics must dominate");
    require(!dominates(base, base, maximize), "identical candidates must not dominate each other");
    require(!dominates(std::vector<double>{3.0, 2.0}, base, maximize), "a trade-off must not dominate");
    require(!dominates(std::vector<double>{1.0, 9.0}, base, maximize), "a worse metric must prevent dominance");
}

/* {
  "責務": "test_minimize_direction: 最小化の指標では値が小さいほど優ることを検証する",
  "処理": "1: 最小化の指標で小さい値が支配することを確かめる 2: 大きい値は支配しないことを確かめる 3: 最大化と混在しても向きを守ることを確かめる",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば runtime_error"
} */
void test_minimize_direction() {
    const std::vector<Direction> minimize{Direction::Minimize};
    require(dominates(std::vector<double>{1.0}, std::vector<double>{5.0}, minimize),
            "smaller value must dominate when minimizing");
    require(!dominates(std::vector<double>{5.0}, std::vector<double>{1.0}, minimize),
            "larger value must not dominate when minimizing");

    // 強さ（最大化）と速度の時間（最小化）を同時に見る。
    const std::vector<Direction> mixed{Direction::Maximize, Direction::Minimize};
    require(dominates(std::vector<double>{10.0, 100.0}, std::vector<double>{9.0, 200.0}, mixed),
            "higher strength and lower latency must dominate");
    require(!dominates(std::vector<double>{10.0, 300.0}, std::vector<double>{9.0, 200.0}, mixed),
            "higher strength with higher latency must not dominate");
}

/* {
  "責務": "test_front_keeps_input_order: パレート前線が支配されない候補を入力順に残すことを検証する",
  "処理": "1: 支配される候補を除く 2: 残った添字が入力順になることを確かめる 3: 同じ値の候補は両方残ることを確かめる",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば runtime_error"
} */
void test_front_keeps_input_order() {
    const std::vector<Direction> directions{Direction::Maximize, Direction::Maximize};
    const std::vector<std::vector<double>> candidates{
        {1.0, 5.0}, // 0: 強さは小さいが多様性は大きい（前線）
        {2.0, 2.0}, // 1: 0 と 3 に支配される
        {5.0, 1.0}, // 2: 前線
        {3.0, 3.0}, // 3: 前線
        {3.0, 3.0}, // 4: 3 と同じ値。支配し合わないので前線
    };
    const std::vector<std::size_t> expected{0, 2, 3, 4};
    require(pareto_front(candidates, directions) == expected,
            "front must keep non-dominated candidates in input order");
}

/* {
  "責務": "test_front_edge_cases: 空の候補、単一候補、全候補が前線になる場合を検証する",
  "処理": "1: 空の候補で空を返すことを確かめる 2: 単一候補がそのまま残ることを確かめる 3: 互いに支配しない候補が全て残ることを確かめる",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば runtime_error"
} */
void test_front_edge_cases() {
    const std::vector<Direction> directions{Direction::Maximize, Direction::Minimize};
    require(pareto_front(std::vector<std::vector<double>>{}, directions).empty(),
            "empty candidates must give an empty front");
    require(pareto_front(std::vector<std::vector<double>>{{1.0, 2.0}}, directions) == std::vector<std::size_t>{0},
            "single candidate must be on the front");
    const std::vector<std::vector<double>> trade_off{{1.0, 1.0}, {2.0, 2.0}, {3.0, 3.0}};
    require(pareto_front(trade_off, directions) == (std::vector<std::size_t>{0, 1, 2}),
            "mutually non-dominated candidates must all remain");
}

/* {
  "責務": "test_weak_cheap_candidate_kept: 強さは弱いが遅さ・消費が小さい候補が、強い候補に支配されず前線に残ることを検証する",
  "処理": "1: 強さ（最大化）と消費（最小化）の2指標で候補を作る 2: 弱く安い候補が前線に残ることを確かめる 3: 強く高い候補も残り、両方に劣る候補だけ除かれることを確かめる",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "期待と異なれば runtime_error"
} */
void test_weak_cheap_candidate_kept() {
    const std::vector<Direction> directions{Direction::Maximize, Direction::Minimize};
    const std::vector<std::vector<double>> candidates{
        {10.0, 100.0}, // 0: 強いが高い（前線）
        {2.0, 1.0},    // 1: 弱いが非常に安い（強い候補に支配されないので前線）
        {1.0, 200.0},  // 2: 0 にも 1 にも劣るので除かれる
    };
    require(pareto_front(candidates, directions) == (std::vector<std::size_t>{0, 1}),
            "weak but cheap candidate must stay on the front as dataset asset");
}

/* {
  "責務": "test_invalid_inputs_rejected: 空の向き・指標数の不一致・非有限値を拒否することを検証する",
  "処理": "1: 空の向きを拒否する 2: 指標数の不一致を拒否する 3: NaN と無限大を拒否する 4: 前線計算でも同じ検査が効くことを確かめる",
  "引数": "なし",
  "戻り値": "なし",
  "副作用": "なし",
  "エラー": "拒否されなければ runtime_error"
} */
void test_invalid_inputs_rejected() {
    const std::vector<Direction> directions{Direction::Maximize, Direction::Maximize};
    const std::vector<double> ok{1.0, 2.0};
    const double nan = std::numeric_limits<double>::quiet_NaN();
    const double inf = std::numeric_limits<double>::infinity();

    bool thrown = false;
    try {
        static_cast<void>(dominates(ok, ok, std::vector<Direction>{}));
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "empty directions must be rejected");

    thrown = false;
    try {
        static_cast<void>(dominates(std::vector<double>{1.0}, ok, directions));
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "metric count mismatch must be rejected");

    thrown = false;
    try {
        static_cast<void>(dominates(std::vector<double>{nan, 1.0}, ok, directions));
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "NaN metric must be rejected");

    thrown = false;
    try {
        static_cast<void>(pareto_front(std::vector<std::vector<double>>{ok, {inf, 1.0}}, directions));
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "infinite metric in any candidate must be rejected by pareto_front");

    thrown = false;
    try {
        static_cast<void>(pareto_front(std::vector<std::vector<double>>{ok, {1.0, 2.0, 3.0}}, directions));
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "a candidate with the wrong metric count must be rejected by pareto_front");
}

} // namespace

int main() {
    try {
        test_dominance_rules();
        test_minimize_direction();
        test_front_keeps_input_order();
        test_front_edge_cases();
        test_weak_cheap_candidate_kept();
        test_invalid_inputs_rejected();
    } catch (const std::exception& error) {
        std::cerr << "pareto_selection_test failed: " << error.what() << '\n';
        return 1;
    }
    return 0;
}
