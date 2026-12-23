#include "kadoka/gumbel/gumbel_search.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

/*
{
  "責務": "expect: 失敗した契約検証を例外にしてテスト失敗へ変換する",
  "引数": { "condition": "成立を期待する条件", "message": "失敗理由" },
  "処理": ["条件が偽なら std::runtime_error を送出する"],
  "戻り値": "なし"
}
*/
void expect(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

/*
{
  "責務": "near: 2つの実数が許容差の内で等しいかを調べる",
  "引数": { "lhs": "一方の値", "rhs": "もう一方の値", "tolerance": "許容差" },
  "戻り値": "差が許容差以下なら true"
}
*/
bool near(double lhs, double rhs, double tolerance = 1e-9) {
    return std::fabs(lhs - rhs) <= tolerance;
}

/*
{
  "責務": "test_noise_is_deterministic: 同じseedで同じ雑音、別seedで別の雑音になることを検証する",
  "処理": ["同seedの2回の結果を比べ、異seedと比べる", "有限値であることを確かめる"]
}
*/
void test_noise_is_deterministic() {
    const auto first = kadoka::gumbel::gumbel_noise(8, 42);
    const auto second = kadoka::gumbel::gumbel_noise(8, 42);
    const auto other = kadoka::gumbel::gumbel_noise(8, 43);
    expect(first.size() == 8, "雑音の個数が要求と一致しない");
    expect(first == second, "同じseedで雑音が一致しない");
    expect(first != other, "異なるseedで雑音が同じになった");
    for (double value : first) {
        expect(std::isfinite(value), "雑音が有限値でない");
    }
}

/*
{
  "責務": "test_top_k_order_and_ties: 降順・同点の添字順・k超過の扱いを検証する",
  "処理": ["同点2件の添字が小さい方から並ぶことを確かめる", "k が要素数を超えたら全件になることを確かめる"]
}
*/
void test_top_k_order_and_ties() {
    const std::vector<double> scores{0.5, 2.0, 2.0, -1.0};
    const auto top2 = kadoka::gumbel::top_k_indices(scores, 2);
    expect(top2 == std::vector<std::size_t>({1, 2}), "同点の添字順が正しくない");
    const auto all = kadoka::gumbel::top_k_indices(scores, 10);
    expect(all == std::vector<std::size_t>({1, 2, 0, 3}), "k超過時の全件並びが正しくない");
}

/*
{
  "責務": "test_halving_plan: 段数・候補数の半減・段ごとの評価回数を検証する",
  "処理": ["m=8 予算16 では3段で候補 8,4,2 になり、1段の予算は約5であることを確かめる", "m=1 は1段で予算を全部使うことを確かめる", "候補0は空を返す"]
}
*/
void test_halving_plan() {
    const auto plan = kadoka::gumbel::plan_sequential_halving(8, 16);
    expect(plan.size() == 3, "段数が ceil(log2(8)) と一致しない");
    expect(plan[0].candidates == 8 && plan[1].candidates == 4 && plan[2].candidates == 2, "候補数が半分ずつ減らない");
    expect(plan[0].visits_per_candidate == 1, "8候補の段の評価回数が正しくない");
    expect(plan[1].visits_per_candidate == 1, "4候補の段の評価回数が正しくない");
    expect(plan[2].visits_per_candidate == 2, "2候補の段の評価回数が正しくない");

    const auto single = kadoka::gumbel::plan_sequential_halving(1, 9);
    expect(single.size() == 1 && single[0].candidates == 1 && single[0].visits_per_candidate == 9,
           "候補1件の計画が正しくない");
    expect(kadoka::gumbel::plan_sequential_halving(0, 9).empty(), "候補0で空の計画を返さない");
}

/*
{
  "責務": "test_mixed_value_formula: 混合価値の式と未評価時の戻り値を検証する",
  "処理": ["評価が無ければ根の value を返す", "2手のうち1手を2回評価した例で (0 + 2/0.5*0.5)/3 = 2/3 になることを確かめる"]
}
*/
void test_mixed_value_formula() {
    const std::vector<double> policy{0.5, 0.5};
    const std::vector<double> q{1.0, 0.0};
    expect(near(kadoka::gumbel::mixed_value(0.3, policy, {0, 0}, q), 0.3), "評価が無い時に根の value を返さない");
    const double mixed = kadoka::gumbel::mixed_value(0.0, policy, {2, 0}, q);
    expect(near(mixed, 2.0 / 3.0), "混合価値の式が一致しない");
}

/*
{
  "責務": "test_sigma_and_softmax: sigma変換の式と softmax の和・順序を検証する",
  "処理": ["sigma(q)=(c_visit+max)*c_scale*q を確かめる", "softmax の和が1で、値の大きい方が確率も大きいことを確かめる", "空の入力では空を返す"]
}
*/
void test_sigma_and_softmax() {
    kadoka::gumbel::GumbelConfig config;
    config.c_visit = 50.0;
    config.c_scale = 0.5;
    expect(near(kadoka::gumbel::sigma_transform(0.4, 10, config), 60.0 * 0.5 * 0.4), "sigma の式が一致しない");

    const auto probs = kadoka::gumbel::softmax({1.0, 3.0, -2.0});
    double total = 0.0;
    for (double p : probs) {
        total += p;
    }
    expect(near(total, 1.0), "softmax の和が1にならない");
    expect(probs[1] > probs[0] && probs[0] > probs[2], "softmax の順序が値の順と一致しない");
    expect(kadoka::gumbel::softmax({}).empty(), "空の入力で空を返さない");
}

/*
{
  "責務": "test_budget_zero_returns_top1: 予算0では評価せず、Gumbel top-1 を選び、評価を呼ばないことを検証する",
  "処理": ["simulate が1回も呼ばれないことを確かめる", "停止理由が BudgetExhausted になることを確かめる"]
}
*/
void test_budget_zero_returns_top1() {
    kadoka::gumbel::GumbelConfig config;
    config.simulation_budget = 0;
    std::size_t calls = 0;
    kadoka::gumbel::GumbelProblem problem;
    problem.logits = {0.0, 0.0, 0.0};
    problem.root_value = 0.0;
    problem.simulate = [&calls](std::size_t) -> std::optional<double> {
        ++calls;
        return 0.0;
    };
    const auto result = kadoka::gumbel::run_gumbel_search(config, problem);
    expect(calls == 0, "予算0で評価が呼ばれた");
    expect(result.stop == kadoka::gumbel::GumbelStopReason::BudgetExhausted, "予算0の停止理由が正しくない");
    expect(result.selected_action.has_value(), "予算0で手が選ばれない");
    expect(result.simulations_used == 0, "予算0で評価数が0でない");
}

/*
{
  "責務": "test_no_actions: 合法手が0件なら手を選ばず NoActions を返すことを検証する",
  "処理": ["logits が空で selected_action が空、停止理由が NoActions になることを確かめる"]
}
*/
void test_no_actions() {
    kadoka::gumbel::GumbelConfig config;
    kadoka::gumbel::GumbelProblem problem;
    problem.simulate = [](std::size_t) -> std::optional<double> { return 0.0; };
    const auto result = kadoka::gumbel::run_gumbel_search(config, problem);
    expect(!result.selected_action.has_value(), "合法手0件で手が選ばれた");
    expect(result.stop == kadoka::gumbel::GumbelStopReason::NoActions, "合法手0件の停止理由が正しくない");
}

/*
{
  "責務": "test_selects_best_under_small_budget: 少ない予算でも、明確に最良の手が選ばれ、予算を超えないことを検証する",
  "処理": [
    "4手の真の価値を [0.1, 0.9, -0.5, 0.2] とし、予算64・候補数4で探索する",
    "選んだ手が最良の手（番号1）になることを確かめる",
    "評価数が予算以下で、評価回数の総和と一致することを確かめる",
    "改善後の方策が和1で、最良の手の確率が最大になることを確かめる"
  ]
}
*/
void test_selects_best_under_small_budget() {
    const std::vector<double> truth{0.1, 0.9, -0.5, 0.2};
    kadoka::gumbel::GumbelConfig config;
    config.seed = 7;
    config.simulation_budget = 64;
    config.max_considered_actions = 4;
    kadoka::gumbel::GumbelProblem problem;
    problem.logits = {0.0, 0.0, 0.0, 0.0};
    problem.root_value = 0.0;
    problem.simulate = [&truth](std::size_t a) -> std::optional<double> { return truth[a]; };

    const auto result = kadoka::gumbel::run_gumbel_search(config, problem);
    expect(result.selected_action == std::optional<std::size_t>(1), "最良の手が選ばれない");
    expect(result.simulations_used <= config.simulation_budget, "評価数が予算を超えた");
    std::size_t total = 0;
    for (std::size_t v : result.visit_counts) {
        total += v;
    }
    expect(total == result.simulations_used, "評価回数の総和と評価数が一致しない");
    double sum = 0.0;
    for (double p : result.improved_policy) {
        sum += p;
    }
    expect(near(sum, 1.0), "改善後の方策の和が1にならない");
    for (std::size_t a = 0; a < 4; ++a) {
        if (a != 1) {
            expect(result.improved_policy[1] > result.improved_policy[a], "最良の手の確率が最大でない");
        }
    }
    expect(result.stop == kadoka::gumbel::GumbelStopReason::Completed, "予算内の完了で停止理由が Completed にならない");
}

/*
{
  "責務": "test_budget_limit_and_nullopt: simulate が途中で nullopt を返した時に止まり、予算を超えないことを検証する",
  "処理": ["3回目で nullopt を返す simulate を使い、simulations_used が2であることを確かめる", "停止理由が BudgetExhausted になることを確かめる"]
}
*/
void test_budget_limit_and_nullopt() {
    kadoka::gumbel::GumbelConfig config;
    config.simulation_budget = 16;
    config.max_considered_actions = 4;
    std::size_t calls = 0;
    kadoka::gumbel::GumbelProblem problem;
    problem.logits = {0.0, 0.0, 0.0, 0.0};
    problem.simulate = [&calls](std::size_t) -> std::optional<double> {
        ++calls;
        if (calls > 2) {
            return std::nullopt;
        }
        return 0.0;
    };
    const auto result = kadoka::gumbel::run_gumbel_search(config, problem);
    expect(result.simulations_used == 2, "nullopt の前の評価数が一致しない");
    expect(result.stop == kadoka::gumbel::GumbelStopReason::BudgetExhausted, "nullopt の停止理由が正しくない");
    expect(result.selected_action.has_value(), "途中停止でも手が選ばれない");
}

/*
{
  "責務": "test_deterministic_for_same_seed: 同じseedと同じ評価なら結果が完全に一致することを検証する",
  "処理": ["同じ設定で2回実行し、選んだ手・評価回数・方策を比べる"]
}
*/
void test_deterministic_for_same_seed() {
    kadoka::gumbel::GumbelConfig config;
    config.seed = 99;
    config.simulation_budget = 24;
    config.max_considered_actions = 6;
    const std::vector<double> truth{0.3, -0.1, 0.6, 0.0, -0.4, 0.2};
    const auto run = [&]() {
        kadoka::gumbel::GumbelProblem problem;
        problem.logits = {0.1, 0.5, -0.2, 0.0, 0.3, -1.0};
        problem.root_value = 0.1;
        problem.simulate = [&truth](std::size_t a) -> std::optional<double> { return truth[a]; };
        return kadoka::gumbel::run_gumbel_search(config, problem);
    };
    const auto first = run();
    const auto second = run();
    expect(first.selected_action == second.selected_action, "同seedで選んだ手が異なる");
    expect(first.visit_counts == second.visit_counts, "同seedで評価回数が異なる");
    expect(first.improved_policy == second.improved_policy, "同seedで方策が異なる");
}

/*
{
  "責務": "test_invalid_config_throws: max_considered_actions が0の時に例外になることを検証する",
  "処理": ["max_considered_actions=0 で run_gumbel_search を呼び、std::invalid_argument を確かめる"]
}
*/
void test_invalid_config_throws() {
    kadoka::gumbel::GumbelConfig config;
    config.max_considered_actions = 0;
    kadoka::gumbel::GumbelProblem problem;
    problem.logits = {0.0};
    problem.simulate = [](std::size_t) -> std::optional<double> { return 0.0; };
    bool thrown = false;
    try {
        kadoka::gumbel::run_gumbel_search(config, problem);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    expect(thrown, "max_considered_actions=0 で例外が出ない");
}

} // namespace

/*
{
  "責務": "main: Gumbel探索の全テストを順に実行し、結果を表示する",
  "戻り値": "全て成功すれば0、失敗があれば1"
}
*/
int main() {
    const std::vector<std::pair<std::string, void (*)()>> tests{
        {"noise_is_deterministic", test_noise_is_deterministic},
        {"top_k_order_and_ties", test_top_k_order_and_ties},
        {"halving_plan", test_halving_plan},
        {"mixed_value_formula", test_mixed_value_formula},
        {"sigma_and_softmax", test_sigma_and_softmax},
        {"budget_zero_returns_top1", test_budget_zero_returns_top1},
        {"no_actions", test_no_actions},
        {"selects_best_under_small_budget", test_selects_best_under_small_budget},
        {"budget_limit_and_nullopt", test_budget_limit_and_nullopt},
        {"deterministic_for_same_seed", test_deterministic_for_same_seed},
        {"invalid_config_throws", test_invalid_config_throws},
    };
    int failures = 0;
    for (const auto& [name, test] : tests) {
        try {
            test();
            std::cout << "ok " << name << '\n';
        } catch (const std::exception& error) {
            ++failures;
            std::cout << "FAILED " << name << ": " << error.what() << '\n';
        }
    }
    return failures == 0 ? 0 : 1;
}
