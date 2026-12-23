#include "kadoka/evolution/evolution_strategy.hpp"

#include <cmath>
#include <cstddef>
#include <functional>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <vector>

namespace {

using kadoka::evolution::EsConfig;
using kadoka::evolution::EsState;
using kadoka::evolution::StopReason;

/*
{
  "責務": { "expect": "成立を期待する条件が偽のとき、失敗理由を付けてテストを失敗させる" },
  "引数": { "condition": "成立を期待する条件", "message": "失敗理由" },
  "処理": ["条件が偽なら std::runtime_error を送出する"],
  "戻り値": { "なし": "値を返さない" },
  "副作用": [],
  "エラー": { "std::runtime_error": "条件が偽のとき" },
  "補足": []
}
*/
void expect(bool condition, const char* message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": { "expect_throws_invalid": "処理が std::invalid_argument を送出することを確かめる" },
  "引数": { "action": "実行する処理", "message": "失敗理由" },
  "処理": ["action を実行し、invalid_argument が出なければ失敗とする"],
  "戻り値": { "なし": "値を返さない" },
  "副作用": ["action の副作用が起きる"],
  "エラー": { "std::runtime_error": "invalid_argument が送出されなかった時" },
  "補足": []
}
*/
void expect_throws_invalid(const std::function<void()>& action, const char* message) {
    try {
        action();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/*
{
  "責務": { "sphere_fitness": "各次元の値の二乗和の負をとる適応度（0が最良）を返すテスト用の関数" },
  "引数": { "genes": "候補の次元ごとの値" },
  "戻り値": { "fitness": "負の二乗和" },
  "副作用": [],
  "エラー": {},
  "補足": ["テストで収束を確かめるための単純な目的関数"]
}
*/
std::optional<double> sphere_fitness(const std::vector<double>& genes) {
    double sum = 0.0;
    for (double value : genes) {
        sum += value * value;
    }
    return -sum;
}

/*
{
  "責務": { "test_config_validation": "範囲外の設定が invalid_argument になることを確かめる" },
  "処理": ["集団サイズ0、親の数0、親の数が集団より多い、標準偏差が0、学習率が範囲外の各設定を与える"],
  "引数": {},
  "戻り値": { "なし": "値を返さない" },
  "副作用": [],
  "エラー": { "std::runtime_error": "期待した例外が出ない時" },
  "補足": []
}
*/
void test_config_validation() {
    const std::vector<double> mean{0.0, 1.0};
    EsConfig base;
    base.seed = 1;

    EsConfig zero_population = base;
    zero_population.population_size = 0;
    expect_throws_invalid([&] { static_cast<void>(kadoka::evolution::make_initial_state(mean, zero_population)); },
                          "population_size 0 が拒否されない");

    EsConfig zero_parents = base;
    zero_parents.parent_count = 0;
    expect_throws_invalid([&] { static_cast<void>(kadoka::evolution::make_initial_state(mean, zero_parents)); },
                          "parent_count 0 が拒否されない");

    EsConfig too_many_parents = base;
    too_many_parents.parent_count = base.population_size + 1;
    expect_throws_invalid([&] { static_cast<void>(kadoka::evolution::make_initial_state(mean, too_many_parents)); },
                          "親が集団より多い設定が拒否されない");

    EsConfig zero_sigma = base;
    zero_sigma.initial_sigma = 0.0;
    expect_throws_invalid([&] { static_cast<void>(kadoka::evolution::make_initial_state(mean, zero_sigma)); },
                          "initial_sigma 0 が拒否されない");

    EsConfig bad_rate = base;
    bad_rate.variance_learning_rate = 1.5;
    expect_throws_invalid([&] { static_cast<void>(kadoka::evolution::make_initial_state(mean, bad_rate)); },
                          "学習率 1.5 が拒否されない");

    expect_throws_invalid([&] { static_cast<void>(kadoka::evolution::make_initial_state({}, base)); },
                          "次元0の初期平均が拒否されない");
}

/*
{
  "責務": { "test_initial_state": "初期分布が initial_sigma の2乗の分散を持ち、min_sigma の下限で底上げされることを確かめる" },
  "処理": ["通常の初期標準偏差を与えて分散を確かめる", "initial_sigma が min_sigma より小さい時に下限へ揃うことを確かめる"],
  "引数": {},
  "戻り値": { "なし": "値を返さない" },
  "副作用": [],
  "エラー": { "std::runtime_error": "期待と異なる時" },
  "補足": []
}
*/
void test_initial_state() {
    EsConfig config;
    config.initial_sigma = 0.5;
    const EsState state = kadoka::evolution::make_initial_state({1.0, -2.0, 3.0}, config);
    expect(state.generation == 0, "初期世代は0");
    expect(state.mean.size() == 3 && state.variance.size() == 3, "次元数が揃う");
    for (double variance : state.variance) {
        expect(std::abs(variance - 0.25) < 1e-12, "初期分散は initial_sigma の2乗");
    }

    EsConfig small = config;
    small.initial_sigma = 1e-6;
    small.min_sigma = 1e-3;
    const EsState floored = kadoka::evolution::make_initial_state({0.0}, small);
    expect(std::abs(floored.variance[0] - 1e-6) < 1e-15, "下限 min_sigma の2乗へ底上げされる");
}

/*
{
  "責務": { "test_sampling_is_deterministic": "同じ分布と設定から同じ候補が作られ、世代が変わると別の候補になることを確かめる" },
  "処理": ["同じ入力で2回生成して一致を確かめる", "世代を1つ進めた分布から生成して不一致を確かめる", "候補の数と次元数を確かめる"],
  "引数": {},
  "戻り値": { "なし": "値を返さない" },
  "副作用": [],
  "エラー": { "std::runtime_error": "期待と異なる時" },
  "補足": []
}
*/
void test_sampling_is_deterministic() {
    EsConfig config;
    config.seed = 42;
    config.population_size = 10;
    const EsState state = kadoka::evolution::make_initial_state({0.5, -0.5}, config);
    const auto first = kadoka::evolution::sample_population(state, config);
    const auto second = kadoka::evolution::sample_population(state, config);
    expect(first.size() == 10, "候補数は population_size");
    for (const auto& candidate : first) {
        expect(candidate.size() == 2, "候補の次元数は分布と同じ");
    }
    expect(first == second, "同じ入力から同じ候補が生成される");

    EsState next_generation = state;
    next_generation.generation = 1;
    const auto shifted = kadoka::evolution::sample_population(next_generation, config);
    expect(first != shifted, "世代が変わると別の乱数列になる");

    EsConfig other_seed = config;
    other_seed.seed = 43;
    expect(first != kadoka::evolution::sample_population(state, other_seed), "seed が変わると候補が変わる");
}

/*
{
  "責務": { "test_ranking": "適応度の大きい順に番号が並び、同点は番号の小さい方が先になり、有限でない値を拒否することを確かめる" },
  "処理": ["順位を確かめる", "同点の順を確かめる", "NaN を拒否することを確かめる"],
  "引数": {},
  "戻り値": { "なし": "値を返さない" },
  "副作用": [],
  "エラー": { "std::runtime_error": "期待と異なる時" },
  "補足": []
}
*/
void test_ranking() {
    const auto ranking = kadoka::evolution::rank_by_fitness({1.0, 3.0, 2.0, 3.0});
    const std::vector<std::size_t> expected{1, 3, 2, 0};
    expect(ranking == expected, "大きい順に並び、同点は番号の小さい方が先");

    expect_throws_invalid([] { static_cast<void>(kadoka::evolution::rank_by_fitness({1.0, std::nan("")})); },
                          "NaN の適応度が拒否されない");
}

/*
{
  "責務": { "test_update_moves_toward_best": "単一の親では平均が親に一致し、分散が下限を下回らず、世代が進むことを確かめる" },
  "処理": ["親が1つの設定で、最良の候補と平均が一致することを確かめる", "分散が min_sigma の2乗以上であることを確かめる", "次元の不一致が拒否されることを確かめる"],
  "引数": {},
  "戻り値": { "なし": "値を返さない" },
  "副作用": [],
  "エラー": { "std::runtime_error": "期待と異なる時" },
  "補足": []
}
*/
void test_update_moves_toward_best() {
    EsConfig config;
    config.population_size = 3;
    config.parent_count = 1;
    const EsState state = kadoka::evolution::make_initial_state({0.0, 0.0}, config);
    const std::vector<std::vector<double>> population{{1.0, 1.0}, {4.0, -2.0}, {-3.0, 0.5}};
    const std::vector<double> fitness{0.5, 2.0, 1.0};
    const EsState next = kadoka::evolution::update_distribution(state, config, population, fitness);
    expect(next.generation == 1, "更新で世代が1進む");
    expect(std::abs(next.mean[0] - 4.0) < 1e-12 && std::abs(next.mean[1] + 2.0) < 1e-12,
           "親が1つなら平均は最良の候補に一致する");
    for (double variance : next.variance) {
        expect(variance >= config.min_sigma * config.min_sigma, "分散は min_sigma の2乗以上");
    }

    expect_throws_invalid(
        [&] {
            static_cast<void>(kadoka::evolution::update_distribution(state, config, {{1.0}, {2.0}, {3.0}}, fitness));
        },
        "候補の次元が分布と違うと拒否される");
    expect_throws_invalid(
        [&] { static_cast<void>(kadoka::evolution::update_distribution(state, config, population, {1.0, 2.0})); },
        "候補と適応度の長さが違うと拒否される");
}

/*
{
  "責務": { "test_run_converges_and_is_reproducible": "目的関数の最適点へ近づくこと、最良の記録が単調であること、同じseedで再現することを確かめる" },
  "処理": ["同じseedで2回走らせて結果を比べる", "最良の適応度が0へ近づくことを確かめる", "最良の記録が減らないことを確かめる"],
  "引数": {},
  "戻り値": { "なし": "値を返さない" },
  "副作用": [],
  "エラー": { "std::runtime_error": "期待と異なる時" },
  "補足": []
}
*/
void test_run_converges_and_is_reproducible() {
    EsConfig config;
    config.seed = 7;
    config.generations = 60;
    const std::vector<double> start{3.0, -2.0};
    const auto first = kadoka::evolution::run_evolution_strategy(start, config, sphere_fitness);
    const auto second = kadoka::evolution::run_evolution_strategy(start, config, sphere_fitness);

    expect(first.stop == StopReason::GenerationLimit, "世代上限で止まる");
    expect(first.generations == 60, "全世代を完了する");
    expect(first.evaluations == 60 * config.population_size, "評価数は世代数と集団サイズの積");
    expect(first.best_genes.has_value() && *first.best_genes == *second.best_genes, "同じseedで同じ最良候補");
    expect(first.best_fitness == second.best_fitness, "同じseedで同じ最良評価");
    expect(first.best_fitness > -0.05, "最適点（原点）の近くへ収束する");
    expect(first.best_history.size() == 60, "世代ごとの最良記録は世代数と同じ");
    for (std::size_t i = 1; i < first.best_history.size(); ++i) {
        expect(first.best_history[i] >= first.best_history[i - 1], "最良の記録は減らない");
    }
}

/*
{
  "責務": { "test_budget_and_zero_generations": "予算切れで更新せず止まること、世代0では評価しないことを確かめる" },
  "処理": ["3回目の評価で予算切れを返し、停止理由と評価数と最終分布を確かめる", "世代数0で評価せず止まることを確かめる"],
  "引数": {},
  "戻り値": { "なし": "値を返さない" },
  "副作用": [],
  "エラー": { "std::runtime_error": "期待と異なる時" },
  "補足": []
}
*/
void test_budget_and_zero_generations() {
    EsConfig config;
    config.seed = 3;
    config.population_size = 4;
    config.parent_count = 2;
    config.generations = 10;
    std::size_t calls = 0;
    const auto budgeted = kadoka::evolution::run_evolution_strategy(
        {1.0}, config, [&calls](const std::vector<double>&) -> std::optional<double> {
            ++calls;
            if (calls == 3) {
                return std::nullopt;
            }
            return 0.0;
        });
    expect(budgeted.stop == StopReason::BudgetExhausted, "予算切れで止まる");
    expect(budgeted.generations == 0, "予算切れの世代は更新されない");
    expect(budgeted.final_state.generation == 0, "予算切れの世代は分布が進まない");
    expect(budgeted.evaluations == 3, "予算切れの1回を含めて評価数を数える");
    expect(budgeted.best_history.empty(), "完了した世代が無ければ最良の記録も無い");

    config.generations = 0;
    const auto none = kadoka::evolution::run_evolution_strategy({1.0}, config, sphere_fitness);
    expect(none.evaluations == 0 && none.stop == StopReason::GenerationLimit, "世代0では評価しない");
}

} // namespace

int main() {
    try {
        test_config_validation();
        test_initial_state();
        test_sampling_is_deterministic();
        test_ranking();
        test_update_moves_toward_best();
        test_run_converges_and_is_reproducible();
        test_budget_and_zero_generations();
    } catch (const std::exception& error) {
        std::cerr << "evolution_strategy_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "evolution_strategy_test: 成功\n";
    return 0;
}
