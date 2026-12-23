#include "kadoka/deep_cfr/deep_cfr.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::deep_cfr::add_regret;
using kadoka::deep_cfr::add_strategy;
using kadoka::deep_cfr::average_strategy;
using kadoka::deep_cfr::expected_value;
using kadoka::deep_cfr::InfoSetAccumulator;
using kadoka::deep_cfr::linear_iteration_weight;
using kadoka::deep_cfr::regret_matching;
using kadoka::deep_cfr::ReservoirSampler;

/* {"責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する", "処理": ["1: 条件が偽なら例外を送出する"], "引数": {"condition": "期待条件", "message": "失敗理由"}, "戻り値": {}, "副作用": "なし", "エラー": "期待条件が偽ならruntime_error"} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {"責務": "near: 2つの実数が許容誤差内で等しいかを判定する", "処理": ["1: 差の絶対値が tol 以下なら true を返す"], "引数": {"a": "左の値", "b": "右の値", "tol": "許容誤差"}, "戻り値": "許容誤差内ならtrue", "副作用": "なし", "エラー": "なし"} */
bool near(const double a, const double b, const double tol = 1e-12) {
    return std::abs(a - b) <= tol;
}

/* {"責務": "require_vector_near: 2つの確率列が各要素で許容誤差内に一致することを検証する", "処理": ["1: 長さを比べる", "2: 各要素の差を tol と比べる"], "引数": {"actual": "実際の値", "expected": "期待値", "tol": "許容誤差", "label": "失敗時の名前"}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void require_vector_near(const std::vector<double>& actual, const std::vector<double>& expected, const double tol,
                         const std::string& label) {
    require(actual.size() == expected.size(), label + ": 長さが一致しない");
    for (std::size_t i = 0; i < actual.size(); ++i)
        require(near(actual[i], expected[i], tol), label + ": 要素 " + std::to_string(i) + " が一致しない");
}

/* {"責務": "expect_throw: 関数が std::invalid_argument を投げることを検証する", "処理": ["1: 関数を実行する", "2: invalid_argument なら成功", "3: それ以外は失敗"], "引数": {"fn": "検査する処理", "label": "失敗時の名前"}, "戻り値": {}, "副作用": "なし", "エラー": "投げなければ runtime_error"} */
template <typename Fn> void expect_throw(Fn fn, const std::string& label) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(label + ": invalid_argument が投げられなかった");
}

/* {"責務": "test_regret_matching: 正の後悔に比例する戦略、全非正の一様fallback、不正入力の拒否を検証する", "処理": ["1: [1,-1,3] は [0.25,0,0.75] になる", "2: 全て非正なら一様になる", "3: 空・NaN は例外になる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "失敗時は runtime_error"} */
void test_regret_matching() {
    require_vector_near(regret_matching(std::vector<double>{1.0, -1.0, 3.0}), {0.25, 0.0, 0.75}, 1e-12,
                        "regret_matching 正の後悔");
    require_vector_near(regret_matching(std::vector<double>{-2.0, 0.0, -0.5}), {1.0 / 3, 1.0 / 3, 1.0 / 3}, 1e-12,
                        "regret_matching 全非正");
    expect_throw([] { regret_matching(std::vector<double>{}); }, "regret_matching 空");
    expect_throw([] { regret_matching(std::vector<double>{0.0, std::nan("")}); }, "regret_matching NaN");
}

/* {"責務": "test_regret_accumulation: 反実仮想後悔の式 reach*(v(a)-v_node) と期待価値を検証する", "処理": ["1: 一様戦略の期待価値を求める", "2: reach 0.5 で後悔を累積し期待値と一致するかを見る", "3: 不正な reach とサイズ不一致は例外になる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "失敗時は runtime_error"} */
void test_regret_accumulation() {
    const std::vector<double> sigma{0.5, 0.5};
    const std::vector<double> values{1.0, 3.0};
    const double node_value = expected_value(sigma, values);
    require(near(node_value, 2.0), "expected_value の値");

    InfoSetAccumulator acc(2);
    add_regret(acc, values, node_value, 0.5);
    require_vector_near(acc.regret_sum, {-0.5, 0.5}, 1e-12, "add_regret 累積");

    add_regret(acc, values, node_value, 0.5);
    require_vector_near(acc.regret_sum, {-1.0, 1.0}, 1e-12, "add_regret 2回目の累積");

    expect_throw([&] { add_regret(acc, values, node_value, -0.1); }, "add_regret 負の reach");
    expect_throw([&] { add_regret(acc, std::vector<double>{1.0}, node_value, 1.0); }, "add_regret サイズ不一致");
    expect_throw([&] { expected_value(sigma, std::vector<double>{1.0}); }, "expected_value サイズ不一致");
}

/* {"責務": "test_average_strategy: linear averaging の重み付き平均と、累積0の一様fallbackを検証する", "処理": ["1: t=1,2 の重み付きで戦略を累積する", "2: 平均は重みに従う", "3: 累積が無ければ一様、重み不正は例外"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "失敗時は runtime_error"} */
void test_average_strategy() {
    InfoSetAccumulator empty(3);
    require_vector_near(average_strategy(empty), {1.0 / 3, 1.0 / 3, 1.0 / 3}, 1e-12, "average_strategy 累積なし");

    InfoSetAccumulator acc(2);
    add_strategy(acc, std::vector<double>{1.0, 0.0}, linear_iteration_weight(1));
    add_strategy(acc, std::vector<double>{0.0, 1.0}, linear_iteration_weight(3));
    /* 重み 1 と 3 なので平均は (1/4, 3/4) */
    require_vector_near(acc.strategy_sum, {1.0, 3.0}, 1e-12, "add_strategy 累積");
    require_vector_near(average_strategy(acc), {0.25, 0.75}, 1e-12, "average_strategy 重み付き平均");

    expect_throw([&] { add_strategy(acc, std::vector<double>{0.5, 0.5}, -1.0); }, "add_strategy 負の重み");
    expect_throw([&] { add_strategy(acc, std::vector<double>{0.5}, 1.0); }, "add_strategy サイズ不一致");
    expect_throw([] { InfoSetAccumulator zero(0); }, "InfoSetAccumulator 行動数0");
}

/* {"責務": "test_linear_weight: 反復の重み t の値と不正な反復番号の拒否を検証する", "処理": ["1: 反復番号 5 の重みは 5", "2: 0 は例外"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "失敗時は runtime_error"} */
void test_linear_weight() {
    require(near(linear_iteration_weight(5), 5.0), "linear_iteration_weight 値");
    expect_throw([] { linear_iteration_weight(0); }, "linear_iteration_weight 0");
}

/* {"責務": "test_reservoir: 容量の上限、総件数、seed による再現性、一様性の概算を検証する", "処理": ["1: 容量3に10件入れると保持は3件・総数は10", "2: 同じ seed と入力は同じ内容になる", "3: 容量1で4件を多数seedで試すと各件がおおむね同じ確率で残る", "4: 容量0は例外"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "失敗時は runtime_error"} */
void test_reservoir() {
    ReservoirSampler<int> a(3, 42);
    ReservoirSampler<int> b(3, 42);
    for (int i = 0; i < 10; ++i) {
        a.add(i);
        b.add(i);
    }
    require(a.size() == 3, "reservoir 保持件数");
    require(a.seen() == 10, "reservoir 総件数");
    require(a.items() == b.items(), "reservoir 同じ seed で同じ内容");
    for (const int v : a.items())
        require(v >= 0 && v < 10, "reservoir 入力由来の値");

    std::vector<int> kept(4, 0);
    const int trials = 4000;
    for (int s = 0; s < trials; ++s) {
        ReservoirSampler<int> r(1, static_cast<std::uint64_t>(s) + 1);
        for (int i = 0; i < 4; ++i)
            r.add(i);
        kept[static_cast<std::size_t>(r.items().front())] += 1;
    }
    /* 理想値は各 1000 回。大きく偏らないことだけを確かめる */
    for (const int count : kept)
        require(count > 800 && count < 1200, "reservoir の一様性（概算）");

    expect_throw([] { ReservoirSampler<int> z(0, 1); }, "reservoir 容量0");
}

/* {"責務": "test_rps_self_play: 純粋な regret matching と平均戦略で、じゃんけんの自己対戦が均衡（一様）へ収束することを検証する", "処理": ["1: 両者が regret matching で戦略を決め、反実仮想後悔と重み付き平均戦略を累積する", "2: 平均戦略が各1/3に近づくことを見る"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "失敗時は runtime_error"} */
void test_rps_self_play() {
    /* 利得: 行が手番側の手、列が相手の手。0=グー 1=チョキ 2=パー として 勝ち+1 負け-1 引き分け0 の零和 */
    const double payoff[3][3] = {{0.0, 1.0, -1.0}, {-1.0, 0.0, 1.0}, {1.0, -1.0, 0.0}};
    InfoSetAccumulator acc[2] = {InfoSetAccumulator(3), InfoSetAccumulator(3)};
    const std::int64_t iterations = 20000;

    for (std::int64_t t = 1; t <= iterations; ++t) {
        std::vector<double> sigma[2];
        for (int p = 0; p < 2; ++p)
            sigma[p] = regret_matching(acc[p].regret_sum);

        for (int p = 0; p < 2; ++p) {
            const int opponent = 1 - p;
            std::vector<double> values(3, 0.0);
            for (int a = 0; a < 3; ++a) {
                for (int b = 0; b < 3; ++b) {
                    /* 手番 p の利得（p=1 は符号を反転） */
                    const double u = (p == 0) ? payoff[a][b] : -payoff[b][a];
                    values[static_cast<std::size_t>(a)] += sigma[opponent][static_cast<std::size_t>(b)] * u;
                }
            }
            const double node_value = expected_value(sigma[p], values);
            add_regret(acc[p], values, node_value, 1.0);
            add_strategy(acc[p], sigma[p], linear_iteration_weight(t));
        }
    }

    for (int p = 0; p < 2; ++p) {
        const std::vector<double> avg = average_strategy(acc[p]);
        require_vector_near(avg, {1.0 / 3, 1.0 / 3, 1.0 / 3}, 0.02, "じゃんけん平均戦略の収束");
    }
}

} /* namespace */

int main() {
    try {
        test_regret_matching();
        test_regret_accumulation();
        test_average_strategy();
        test_linear_weight();
        test_reservoir();
        test_rps_self_play();
    } catch (const std::exception& e) {
        std::cerr << "deep_cfr_test 失敗: " << e.what() << '\n';
        return 1;
    }
    std::cout << "deep_cfr_test: 成功\n";
    return 0;
}
