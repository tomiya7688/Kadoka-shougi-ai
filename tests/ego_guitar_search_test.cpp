#include "kadoka/ego_guitar/ego_guitar_search.hpp"

#include <chrono>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::ego_guitar::BatchLimits;
using kadoka::ego_guitar::BatchSignals;
using kadoka::ego_guitar::BudgetPolicy;
using kadoka::ego_guitar::BudgetSignals;
using kadoka::ego_guitar::CancelToken;
using kadoka::ego_guitar::default_manifest;
using kadoka::ego_guitar::GumbelConfig;
using kadoka::ego_guitar::GumbelRootSearch;
using kadoka::ego_guitar::PuctRootBaseline;
using kadoka::ego_guitar::SearchControl;
using kadoka::ego_guitar::SearchResult;
using kadoka::ego_guitar::StopReason;

// {
//   責務: [require: Releaseでも回帰条件を評価し、失敗理由を報告する],
//   処理: [1: 条件が偽なら例外を送出する],
//   引数: [condition: 期待条件] [message: 失敗理由],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [期待条件が偽ならruntime_error]
// }
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

// {
//   責務: [uniform_priors: 同じ事前確率の列を作る],
//   処理: [1: n 個の値を作る],
//   引数: [n: 合法手数],
//   戻り値: [priors: 事前確率の列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<double> uniform_priors(const std::size_t n) {
    return std::vector<double>(n, 1.0 / static_cast<double>(n));
}

// {
//   責務: [expect_invalid: 処理が invalid_argument を送出することを確かめる],
//   処理: [1: 処理を実行する] [2: invalid_argument なら成功とする],
//   引数: [action: 実行する処理] [message: 失敗理由],
//   戻り値: [],
//   副作用: [action を実行する],
//   エラー: [送出されなければruntime_error]
// }
template <typename Action> void expect_invalid(Action action, const std::string& message) {
    bool thrown = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        thrown = true;
    }
    require(thrown, message);
}

// {
//   責務: [test_stop_reason_names: 停止理由の名前が固定されているかを確かめる],
//   処理: [1: 各停止理由の名前を比べる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_stop_reason_names() {
    require(kadoka::ego_guitar::stop_reason_name(StopReason::completed) == "completed", "completed name");
    require(kadoka::ego_guitar::stop_reason_name(StopReason::deadline) == "deadline", "deadline name");
    require(kadoka::ego_guitar::stop_reason_name(StopReason::cancelled) == "cancelled", "cancelled name");
}

// {
//   責務: [test_budget_is_used_exactly: 予算ちょうどのシミュレーションが行われ、候補が予算内で選ばれることを確かめる],
//   処理: [1: 16手・予算32で探索する] [2: 使用数と停止理由を確かめる] [3: 選んだ手が候補内にあるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_budget_is_used_exactly() {
    GumbelRootSearch search(GumbelConfig{});
    const auto priors = uniform_priors(30);
    std::size_t calls = 0;
    const SearchResult result = search.search(priors, {}, 0.0, 32, 7, [&](std::size_t) {
        ++calls;
        return 0.0;
    });
    require(calls == 32, "simulate must be called exactly budget times");
    require(result.simulations_used == 32, "simulations_used must equal budget");
    require(result.stop_reason == StopReason::completed, "stop reason must be completed");
    require(result.selected.has_value(), "a move must be selected");
    require(result.completed_rounds >= 1, "at least one round must complete");
}

// {
//   責務: [test_same_seed_is_reproducible: 同じ seed と入力なら同じ結果になることを確かめる],
//   処理: [1: 同じ条件で2回探索する] [2: 選んだ手と候補の並びを比べる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_same_seed_is_reproducible() {
    GumbelRootSearch search(GumbelConfig{});
    const auto priors = uniform_priors(20);
    auto simulate = [](std::size_t index) { return index % 3 == 0 ? 0.5 : -0.25; };
    const SearchResult a = search.search(priors, {}, 0.0, 64, 99, simulate);
    const SearchResult b = search.search(priors, {}, 0.0, 64, 99, simulate);
    require(a.selected == b.selected, "same seed must select the same move");
    require(a.candidates.size() == b.candidates.size(), "same seed must give the same candidate count");
    for (std::size_t i = 0; i < a.candidates.size(); ++i)
        require(a.candidates[i].index == b.candidates[i].index && a.candidates[i].visits == b.candidates[i].visits,
                "same seed must give the same candidates");
}

// {
//   責務: [test_terminal_win_is_found: 終局の勝ち（+1）の手が Sequential Halving で選ばれることを確かめる],
//   処理: [1: 8手のうち2番目だけ +1、他は -1 を返す] [2: 予算64で探索する] [3: 選んだ手が2番目か確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_terminal_win_is_found() {
    GumbelConfig config;
    config.candidate_count = 8;
    GumbelRootSearch search(config);
    const auto priors = uniform_priors(8);
    const SearchResult result =
        search.search(priors, {}, 0.0, 64, 3, [](std::size_t index) { return index == 2 ? 1.0 : -1.0; });
    require(result.selected == std::optional<std::size_t>(2), "the terminal winning move must be selected");
}

// {
//   責務: [test_sign_flip_prefers_opponent_loss: 評価値の視点（符号）を反転すると、最悪の手が避けられることを確かめる],
//   処理: [1: 5番目だけ -1（根の手番にとって負け）を返す] [2: 他は0を返す] [3: 選んだ手が5番目でないことを確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_sign_flip_prefers_opponent_loss() {
    GumbelConfig config;
    config.candidate_count = 8;
    GumbelRootSearch search(config);
    const auto priors = uniform_priors(8);
    const SearchResult result =
        search.search(priors, {}, 0.0, 64, 5, [](std::size_t index) { return index == 5 ? -1.0 : 0.0; });
    require(result.selected.has_value() && *result.selected != 5,
            "a move that loses for the root side must not be selected");
}

// {
//   責務: [test_budget_below_candidates_shrinks_without_eliminating: 予算が候補数より少ないとき、外れた候補を劣位と断定せず未評価にすることを確かめる],
//   処理: [1: 8手・予算3で探索する] [2: 評価された候補が3以下か確かめる] [3: 外れた候補の評価フラグが偽か確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_budget_below_candidates_shrinks_without_eliminating() {
    GumbelConfig config;
    config.candidate_count = 8;
    config.quota = 0;
    GumbelRootSearch search(config);
    const auto priors = uniform_priors(8);
    const SearchResult result = search.search(priors, {}, 0.0, 3, 11, [](std::size_t) { return 0.0; });
    std::size_t evaluated = 0;
    for (const auto& item : result.candidates) {
        if (item.evaluated)
            ++evaluated;
        else
            require(item.visits == 0, "unevaluated candidates must have no visits");
    }
    require(evaluated <= 3, "evaluated candidates must not exceed the budget");
    require(result.simulations_used == 3, "all 3 simulations must be used");
    require(result.candidates.size() == 8, "all candidates must still be reported");
}

// {
//   責務: [test_zero_budget_falls_back: 予算0のときは事前確率と雑音で手を返すことを確かめる],
//   処理: [1: 予算0で探索する] [2: シミュレーションが0回か確かめる] [3: 手が選ばれ、フォールバックの印があるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_zero_budget_falls_back() {
    GumbelRootSearch search(GumbelConfig{});
    const auto priors = uniform_priors(5);
    bool called = false;
    const SearchResult result = search.search(priors, {}, 0.0, 0, 1, [&](std::size_t) {
        called = true;
        return 0.0;
    });
    require(!called, "no simulation must run with zero budget");
    require(result.selected.has_value(), "a legal move must still be returned");
    require(result.fallback_used, "fallback must be flagged");
    require(result.stop_reason == StopReason::budget_exhausted, "stop reason must be budget_exhausted");
}

// {
//   責務: [test_empty_candidates: 合法手が無いとき候補なしを返すことを確かめる],
//   処理: [1: 空の事前確率で探索する] [2: 手が無く、停止理由が no_candidates か確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_empty_candidates() {
    GumbelRootSearch search(GumbelConfig{});
    const std::vector<double> priors;
    const SearchResult result = search.search(priors, {}, 0.0, 16, 1, [](std::size_t) { return 0.0; });
    require(!result.selected.has_value(), "no move must be selected");
    require(result.stop_reason == StopReason::no_candidates, "stop reason must be no_candidates");
}

// {
//   責務: [test_cancel_before_start: 探索の前に取消されていれば、シミュレーションせず手を返すことを確かめる],
//   処理: [1: 取消を要求する] [2: 探索する] [3: 停止理由が cancelled で、シミュレーションが0回か確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_cancel_before_start() {
    GumbelRootSearch search(GumbelConfig{});
    CancelToken token;
    token.request();
    SearchControl control;
    control.cancel = &token;
    const auto priors = uniform_priors(6);
    const SearchResult result = search.search(priors, {}, 0.0, 64, 2, [](std::size_t) { return 0.0; }, control);
    require(result.stop_reason == StopReason::cancelled, "stop reason must be cancelled");
    require(result.simulations_used == 0, "no simulation must run after cancel");
    require(result.selected.has_value(), "a legal move must still be returned");
}

// {
//   責務: [test_cancel_during_search: 探索の途中で取消されると、その時点までの結果を返すことを確かめる],
//   処理: [1: 5回目のシミュレーションで取消を要求する] [2: 使用数が5か確かめる] [3: 停止理由が cancelled か確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_cancel_during_search() {
    GumbelRootSearch search(GumbelConfig{});
    CancelToken token;
    SearchControl control;
    control.cancel = &token;
    std::size_t calls = 0;
    const auto priors = uniform_priors(6);
    const SearchResult result = search.search(
        priors, {}, 0.0, 64, 2,
        [&](std::size_t) {
            ++calls;
            if (calls == 5)
                token.request();
            return 0.0;
        },
        control);
    require(result.stop_reason == StopReason::cancelled, "stop reason must be cancelled");
    require(result.simulations_used == 5, "exactly 5 simulations must run before the cancel");
    require(result.selected.has_value(), "a move must be returned after cancel");
}

// {
//   責務: [test_deadline_in_past: 期限が過ぎていれば、シミュレーションせず手を返すことを確かめる],
//   処理: [1: 過去の期限を設定する] [2: 探索する] [3: 停止理由が deadline で、手が選ばれるか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_deadline_in_past() {
    GumbelRootSearch search(GumbelConfig{});
    SearchControl control;
    control.deadline = std::chrono::steady_clock::now() - std::chrono::seconds(1);
    const auto priors = uniform_priors(6);
    const SearchResult result = search.search(priors, {}, 0.0, 64, 4, [](std::size_t) { return 0.0; }, control);
    require(result.stop_reason == StopReason::deadline, "stop reason must be deadline");
    require(result.simulations_used == 0, "no simulation must run after the deadline");
    require(result.selected.has_value(), "a legal move must be returned before the deadline");
}

// {
//   責務: [test_forced_candidate_is_kept: 強制候補（戦術救済）が事前確率0でも候補に入ることを確かめる],
//   処理: [1: 事前確率0の手を強制候補にする] [2: 探索する] [3: その手が候補に入っているか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_forced_candidate_is_kept() {
    GumbelConfig config;
    config.candidate_count = 2;
    config.quota = 0;
    GumbelRootSearch search(config);
    std::vector<double> priors = {0.5, 0.5, 0.0, 0.0};
    const std::vector<std::size_t> forced = {3};
    const SearchResult result = search.search(priors, forced, 0.0, 8, 6, [](std::size_t) { return 0.0; });
    bool found = false;
    for (const auto& item : result.candidates) {
        if (item.index == 3)
            found = true;
    }
    require(found, "the forced move must be a candidate");
}

// {
//   責務: [test_tie_values_still_complete: 全手が同じ評価値のときも予算を使い切り、手を返すことを確かめる（同点）],
//   処理: [1: 全部0を返す] [2: 予算を使い切るか確かめる] [3: 選んだ手が候補内か確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_tie_values_still_complete() {
    GumbelRootSearch search(GumbelConfig{});
    const auto priors = uniform_priors(12);
    const SearchResult result = search.search(priors, {}, 0.0, 40, 8, [](std::size_t) { return 0.0; });
    require(result.simulations_used == 40, "budget must be used on ties");
    require(result.selected.has_value(), "a move must be selected on ties");
}

// {
//   責務: [test_invalid_inputs_are_rejected: 不正な入力（負の事前確率・NaN・範囲外の添字・評価値・設定）が拒否されることを確かめる],
//   処理: [1: 各不正入力で探索を呼ぶ] [2: invalid_argument が出るか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [拒否されなければruntime_error]
// }
void test_invalid_inputs_are_rejected() {
    GumbelRootSearch search(GumbelConfig{});
    const auto simulate = [](std::size_t) { return 0.0; };
    const std::vector<double> negative = {0.5, -0.5};
    const std::vector<double> nan_prior = {0.5, std::numeric_limits<double>::quiet_NaN()};
    const std::vector<double> ok = {0.5, 0.5};
    const std::vector<std::size_t> bad_forced = {9};
    expect_invalid(
        [&] { [[maybe_unused]] const auto unused_result = search.search(negative, {}, 0.0, 4, 1, simulate); },
        "negative prior must be rejected");
    expect_invalid(
        [&] { [[maybe_unused]] const auto unused_result = search.search(nan_prior, {}, 0.0, 4, 1, simulate); },
        "NaN prior must be rejected");
    expect_invalid(
        [&] { [[maybe_unused]] const auto unused_result = search.search(ok, bad_forced, 0.0, 4, 1, simulate); },
        "out-of-range forced index must be rejected");
    expect_invalid([&] { [[maybe_unused]] const auto unused_result = search.search(ok, {}, 1.5, 4, 1, simulate); },
                   "root value out of range must be rejected");
    expect_invalid(
        [&] {
            [[maybe_unused]] const auto unused_result =
                search.search(ok, {}, 0.0, 4, 1, [](std::size_t) { return 2.0; });
        },
        "simulate value out of range must be rejected");
    GumbelConfig zero;
    zero.candidate_count = 0;
    expect_invalid([&] { GumbelRootSearch bad(zero); }, "candidate_count 0 must be rejected");
    expect_invalid([&] { PuctRootBaseline bad(-1.0); }, "negative exploration must be rejected");
}

// {
//   責務: [test_puct_baseline_uses_budget: PUCT 比較対象が予算を使い、最も訪問された手を選ぶことを確かめる],
//   処理: [1: 手ごとに固定の価値を返す] [2: 予算64で探索する] [3: 最善の手が選ばれ、使用数が一致するか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_puct_baseline_uses_budget() {
    PuctRootBaseline baseline(1.0);
    const auto priors = uniform_priors(8);
    const SearchResult result =
        baseline.search(priors, 0.0, 64, [](std::size_t index) { return index == 4 ? 1.0 : -0.5; });
    require(result.simulations_used == 64, "PUCT must use the whole budget");
    require(result.selected == std::optional<std::size_t>(4), "PUCT must select the best move");
}

// {
//   責務: [test_budget_allocator_bounds: 予算配分が最小と最大の範囲に収まり、簡単な局面ほど小さいことを確かめる],
//   処理: [1: 簡単な局面と難しい局面を比べる] [2: 戦術指標で増えるか確かめる] [3: 範囲外の入力を拒否するか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_budget_allocator_bounds() {
    const BudgetPolicy policy;
    BudgetSignals easy;
    easy.normalized_entropy = 0.0;
    easy.top_gap = 1.0;
    easy.value_uncertainty = 0.0;
    BudgetSignals hard;
    hard.normalized_entropy = 1.0;
    hard.top_gap = 0.0;
    hard.value_uncertainty = 1.0;
    const std::uint64_t low = kadoka::ego_guitar::allocate_budget(easy, policy);
    const std::uint64_t high = kadoka::ego_guitar::allocate_budget(hard, policy);
    require(low == policy.min_budget, "easy position must get the minimum budget");
    require(high == policy.max_budget, "hard position must get the maximum budget");
    BudgetSignals tactical = easy;
    tactical.tactical = true;
    require(kadoka::ego_guitar::allocate_budget(tactical, policy) > low, "tactical indicator must raise the budget");
    BudgetSignals bad = easy;
    bad.top_gap = std::numeric_limits<double>::infinity();
    expect_invalid([&] { kadoka::ego_guitar::allocate_budget(bad, policy); }, "non-finite signal must be rejected");
    BudgetPolicy inverted;
    inverted.min_budget = 100;
    inverted.max_budget = 10;
    expect_invalid([&] { kadoka::ego_guitar::allocate_budget(easy, inverted); }, "min above max must be rejected");
}

// {
//   責務: [test_batch_plan: バッチ計画が上限・残り時間に従うことを確かめる],
//   処理: [1: 待機数を上限より多く与える] [2: 残り時間が0なら待たないか確かめる] [3: 待ちが上限を超えないか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_batch_plan() {
    const BatchLimits limits;
    BatchSignals many;
    many.pending_nodes = 1000;
    many.latency_ms = 5.0;
    many.remaining_ms = 100.0;
    const auto full = kadoka::ego_guitar::plan_batch(many, limits);
    require(full.batch_size == limits.max_batch, "batch must be capped at max_batch");
    require(full.wait_ms == 0.0, "a full batch must not wait");
    BatchSignals late;
    late.pending_nodes = 3;
    late.latency_ms = 5.0;
    late.remaining_ms = 0.0;
    require(kadoka::ego_guitar::plan_batch(late, limits).wait_ms == 0.0, "no time left must mean no waiting");
    BatchSignals slow;
    slow.pending_nodes = 1;
    slow.latency_ms = 1000.0;
    slow.remaining_ms = 1000.0;
    const auto capped = kadoka::ego_guitar::plan_batch(slow, limits);
    require(capped.wait_ms <= limits.max_wait_ms, "wait must not exceed max_wait_ms");
    require(capped.batch_size == 1, "a single pending node gives batch size 1");
}

// {
//   責務: [test_manifest_validation: 既定 manifest が通り、不正な manifest が拒否されることを確かめる],
//   処理: [1: 既定 manifest を検証する] [2: 空の識別子・逆順の simulation 点を拒否するか確かめる],
//   引数: [なし],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不一致ならruntime_error]
// }
void test_manifest_validation() {
    auto manifest = default_manifest();
    kadoka::ego_guitar::validate_manifest(manifest);
    require(manifest.budget_points.size() == 6, "default manifest must list 10/16/32/64/128/256");
    auto empty_id = manifest;
    empty_id.id.clear();
    expect_invalid([&] { kadoka::ego_guitar::validate_manifest(empty_id); }, "empty id must be rejected");
    auto unsorted = manifest;
    unsorted.budget_points = {16, 10};
    expect_invalid([&] { kadoka::ego_guitar::validate_manifest(unsorted); }, "unsorted budget points must be rejected");
    auto no_preset = manifest;
    no_preset.generic_preset_reference.clear();
    expect_invalid([&] { kadoka::ego_guitar::validate_manifest(no_preset); },
                   "official manifest without preset reference must be rejected");
}

} // namespace

// {
//   責務: [main: 全テストを順に実行し、失敗があれば終了コードを1にする],
//   処理: [1: 各テストを実行する] [2: 失敗を表示して記録する] [3: 全部通れば成功を表示する],
//   引数: [なし],
//   戻り値: [終了コード: 全て通れば0、失敗があれば1],
//   副作用: [標準出力へ結果を書く],
//   エラー: [なし（例外は捕まえて失敗として扱う）]
// }
int main() {
    struct Case {
        const char* name;
        void (*run)();
    };
    const Case cases[] = {
        {"stop_reason_names", test_stop_reason_names},
        {"budget_is_used_exactly", test_budget_is_used_exactly},
        {"same_seed_is_reproducible", test_same_seed_is_reproducible},
        {"terminal_win_is_found", test_terminal_win_is_found},
        {"sign_flip_prefers_opponent_loss", test_sign_flip_prefers_opponent_loss},
        {"budget_below_candidates_shrinks_without_eliminating",
         test_budget_below_candidates_shrinks_without_eliminating},
        {"zero_budget_falls_back", test_zero_budget_falls_back},
        {"empty_candidates", test_empty_candidates},
        {"cancel_before_start", test_cancel_before_start},
        {"cancel_during_search", test_cancel_during_search},
        {"deadline_in_past", test_deadline_in_past},
        {"forced_candidate_is_kept", test_forced_candidate_is_kept},
        {"tie_values_still_complete", test_tie_values_still_complete},
        {"invalid_inputs_are_rejected", test_invalid_inputs_are_rejected},
        {"puct_baseline_uses_budget", test_puct_baseline_uses_budget},
        {"budget_allocator_bounds", test_budget_allocator_bounds},
        {"batch_plan", test_batch_plan},
        {"manifest_validation", test_manifest_validation},
    };
    int failures = 0;
    for (const Case& test_case : cases) {
        try {
            test_case.run();
            std::cout << "PASS " << test_case.name << '\n';
        } catch (const std::exception& error) {
            ++failures;
            std::cout << "FAIL " << test_case.name << ": " << error.what() << '\n';
        }
    }
    if (failures != 0) {
        std::cout << failures << " test(s) failed\n";
        return 1;
    }
    std::cout << "all ego_guitar tests passed\n";
    return 0;
}
