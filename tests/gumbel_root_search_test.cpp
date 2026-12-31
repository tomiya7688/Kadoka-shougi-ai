#include "kadoka/gumbel_root/gumbel_root_search.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {

using kadoka::gumbel_root::RootSearchConfig;
using kadoka::gumbel_root::RootSearchResult;
using kadoka::gumbel_root::search_root;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [uniform_logits: 同じ対数確率の合法手を作る],
//   処理: [1: 指定数の要素を同じ値で埋める],
//   引数: [count: 合法手数] [value: 各手の対数確率],
//   戻り値: [logits: 対数確率の一覧],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<double> uniform_logits(std::size_t count, double value) {
    return std::vector<double>(count, value);
}

// {
//   責務: [test_empty_candidates_returns_nullopt: 合法手が無い時に着手を返さないことを確かめる],
//   処理: [1: 空の対数確率で探索する] [2: nulloptが返ることを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_empty_candidates_returns_nullopt() {
    RootSearchConfig config;
    config.budget = 8;
    config.initial_candidates = 4;
    const std::vector<double> none;
    const auto result = search_root(none, config, [](std::size_t) { return 0.0; });
    require(!result.has_value(), "empty candidates must return nullopt");
}

// {
//   責務: [test_invalid_inputs_are_rejected: 不正な固定条件と入力が拒否されることを確かめる],
//   処理: [1: 予算0・初期候補0・負のvalue_scale・非有限のlogitを順に試す] [2: 非有限の評価値を試す],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [拒否されない時はruntime_error]
// }
void test_invalid_inputs_are_rejected() {
    const auto zero_value = [](std::size_t) { return 0.0; };
    const std::vector<double> logits = uniform_logits(3, 0.0);

    RootSearchConfig zero_budget;
    zero_budget.budget = 0;
    zero_budget.initial_candidates = 2;
    bool thrown = false;
    try {
        (void)search_root(logits, zero_budget, zero_value);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "budget 0 must be rejected");

    RootSearchConfig zero_initial;
    zero_initial.budget = 4;
    zero_initial.initial_candidates = 0;
    thrown = false;
    try {
        (void)search_root(logits, zero_initial, zero_value);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "initial_candidates 0 must be rejected");

    RootSearchConfig negative_scale;
    negative_scale.budget = 4;
    negative_scale.initial_candidates = 2;
    negative_scale.value_scale = -1.0;
    thrown = false;
    try {
        (void)search_root(logits, negative_scale, zero_value);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "negative value_scale must be rejected");

    RootSearchConfig ok;
    ok.budget = 4;
    ok.initial_candidates = 2;
    const std::vector<double> bad_logits = {0.0, std::numeric_limits<double>::quiet_NaN(), 0.0};
    thrown = false;
    try {
        (void)search_root(bad_logits, ok, zero_value);
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "non-finite logit must be rejected");

    thrown = false;
    try {
        (void)search_root(logits, ok, [](std::size_t) { return std::numeric_limits<double>::infinity(); });
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, "non-finite value must be rejected");
}

// {
//   責務: [test_single_candidate_needs_no_evaluation: 合法手が1つなら評価せずにその手を返すことを確かめる],
//   処理: [1: 合法手1つで探索する] [2: その手が返り評価回数が0であることを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_single_candidate_needs_no_evaluation() {
    RootSearchConfig config;
    config.budget = 16;
    config.initial_candidates = 8;
    std::size_t calls = 0;
    const auto result = search_root(uniform_logits(1, 0.0), config, [&](std::size_t) {
        calls += 1;
        return 0.0;
    });
    require(result.has_value(), "single candidate must return a move");
    require(result->action == 0, "single candidate must be action 0");
    require(result->evaluations == 0 && calls == 0, "single candidate must not be evaluated");
}

// {
//   責務: [test_budget_is_never_exceeded_and_is_deterministic: 評価回数が予算を超えず、同じ入力で同じ結果になることを確かめる],
//   処理: [1: 複数の予算と候補数で探索する] [2: 評価回数が予算以下であることを確かめる] [3: 同じ入力を2回探索して結果が一致することを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_budget_is_never_exceeded_and_is_deterministic() {
    const std::vector<std::uint32_t> budgets = {1, 3, 4, 10, 16, 33, 64, 128, 256};
    for (const std::uint32_t budget : budgets) {
        RootSearchConfig config;
        config.seed = 12345;
        config.budget = budget;
        config.initial_candidates = 16;
        std::vector<double> logits(30);
        for (std::size_t i = 0; i < logits.size(); ++i)
            logits[i] = 0.1 * static_cast<double>(i % 7);
        const auto value = [](std::size_t a) { return std::sin(static_cast<double>(a)); };
        const auto first = search_root(logits, config, value);
        const auto second = search_root(logits, config, value);
        require(first.has_value() && second.has_value(), "search must return a move");
        require(first->evaluations <= budget, "evaluations must not exceed budget");
        require(first->action == second->action && first->evaluations == second->evaluations &&
                    first->rounds_completed == second->rounds_completed,
                "same input and seed must give the same result");
        require(first->action < logits.size(), "action must be a legal index");
    }
}

// {
//   責務: [test_best_value_wins_with_enough_budget: 評価が明らかに高い手が十分な予算で選ばれることを確かめる],
//   処理: [1: 対数確率を全て同じにする] [2: 手3だけ評価を高くする] [3: 予算64で探索する] [4: 手3が選ばれることを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_best_value_wins_with_enough_budget() {
    RootSearchConfig config;
    config.seed = 7;
    config.budget = 64;
    config.initial_candidates = 8;
    const auto result = search_root(uniform_logits(8, 0.0), config, [](std::size_t a) { return a == 3 ? 1.0 : -1.0; });
    require(result.has_value(), "search must return a move");
    require(result->action == 3, "clearly best move must be selected");
    require(result->rounds_completed >= 1, "at least one round must complete");
}

// {
//   責務: [test_every_initial_candidate_is_visited_in_first_round: 予算が候補数以上なら初期候補が全て一度は評価されることを確かめる],
//   処理: [1: 候補10・初期候補4・予算8で探索する] [2: 評価された手の集合を集める] [3: 初期候補の4件が全て評価されたことを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_every_initial_candidate_is_visited_in_first_round() {
    RootSearchConfig config;
    config.seed = 99;
    config.budget = 8;
    config.initial_candidates = 4;
    std::set<std::size_t> seen;
    const auto result = search_root(uniform_logits(10, 0.0), config, [&](std::size_t a) {
        seen.insert(a);
        return 0.0;
    });
    require(result.has_value(), "search must return a move");
    require(seen.size() >= 4, "all initial candidates must be evaluated at least once");
}

// {
//   責務: [test_budget_smaller_than_candidates_shrinks_candidates: 予算が初期候補数より少ない時に予算以内で止まることを確かめる],
//   処理: [1: 初期候補8・予算3で探索する] [2: 評価回数が3以下であることを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_budget_smaller_than_candidates_shrinks_candidates() {
    RootSearchConfig config;
    config.seed = 1;
    config.budget = 3;
    config.initial_candidates = 8;
    const auto result = search_root(uniform_logits(8, 0.0), config, [](std::size_t) { return 0.5; });
    require(result.has_value(), "search must return a move");
    require(result->evaluations <= 3, "evaluations must fit the budget");
}

// {
//   責務: [test_cancel_before_start_returns_prior_best: 開始前に取消されたら事前スコアの最良手を返すことを確かめる],
//   処理: [1: 常に取消を返す関数で探索する] [2: 評価が0回で取消フラグが立つことを確かめる] [3: 事前スコアの最良と同じ手であることを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_cancel_before_start_returns_prior_best() {
    RootSearchConfig config;
    config.seed = 5;
    config.budget = 32;
    config.initial_candidates = 4;
    std::vector<double> logits = uniform_logits(6, -5.0);
    logits[4] = 5.0;
    const auto result = search_root(logits, config, [](std::size_t) { return 0.0; }, [] { return true; });
    require(result.has_value(), "cancelled search must still return a move");
    require(result->cancelled, "cancelled flag must be set");
    require(result->evaluations == 0, "no evaluation must run after cancel at start");
    require(result->action == 4, "prior best must be returned when nothing was evaluated");
}

// {
//   責務: [test_cancel_midway_stops_within_evaluations: 途中で取消されたら評価をその時点で止めることを確かめる],
//   処理: [1: 3回目の判定で取消す] [2: 評価回数が2以下で取消フラグが立つことを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_cancel_midway_stops_within_evaluations() {
    RootSearchConfig config;
    config.seed = 3;
    config.budget = 64;
    config.initial_candidates = 8;
    std::size_t checks = 0;
    const auto result = search_root(
        uniform_logits(8, 0.0), config, [](std::size_t) { return 0.0; },
        [&] {
            checks += 1;
            return checks > 2;
        });
    require(result.has_value(), "cancelled search must still return a move");
    require(result->cancelled, "cancelled flag must be set");
    require(result->evaluations <= 2, "evaluations must stop at cancel");
}

} // namespace

int main() {
    const std::vector<std::pair<std::string, void (*)()>> tests = {
        {"empty_candidates_returns_nullopt", test_empty_candidates_returns_nullopt},
        {"invalid_inputs_are_rejected", test_invalid_inputs_are_rejected},
        {"single_candidate_needs_no_evaluation", test_single_candidate_needs_no_evaluation},
        {"budget_is_never_exceeded_and_is_deterministic", test_budget_is_never_exceeded_and_is_deterministic},
        {"best_value_wins_with_enough_budget", test_best_value_wins_with_enough_budget},
        {"every_initial_candidate_is_visited_in_first_round", test_every_initial_candidate_is_visited_in_first_round},
        {"budget_smaller_than_candidates_shrinks_candidates", test_budget_smaller_than_candidates_shrinks_candidates},
        {"cancel_before_start_returns_prior_best", test_cancel_before_start_returns_prior_best},
        {"cancel_midway_stops_within_evaluations", test_cancel_midway_stops_within_evaluations},
    };
    int failures = 0;
    for (const auto& [name, fn] : tests) {
        try {
            fn();
            std::cout << "PASS " << name << '\n';
        } catch (const std::exception& e) {
            failures += 1;
            std::cout << "FAIL " << name << ": " << e.what() << '\n';
        }
    }
    return failures == 0 ? 0 : 1;
}
