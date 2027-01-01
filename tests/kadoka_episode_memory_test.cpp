#include "kadoka/memory/episode_memory.hpp"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

using kadoka::memory::Episode;
using kadoka::memory::EpisodeMemory;
using kadoka::memory::MemoryConfig;
using kadoka::memory::Query;

namespace {

/* 条件が偽なら失敗として例外を投げる。 */
void check(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* 2つの実数が許容誤差内で等しいことを検証する。 */
void check_near(const double actual, const double expected, const std::string& message) {
    check(std::fabs(actual - expected) < 1e-9, message);
}

/* 不正な入力を invalid_argument で拒否することを検証する。 */
template <typename Fn> void expect_invalid(Fn fn, const std::string& message) {
    try {
        fn();
    } catch (const std::invalid_argument&) {
        return;
    }
    throw std::runtime_error(message);
}

/* 指定した特徴量・着手・結果を持つエピソードを作る。 */
Episode make_episode(const std::vector<double>& key, const std::uint32_t action, const double outcome,
                     const std::string& opponent = "") {
    Episode episode;
    episode.key = key;
    episode.ruleset = "standard";
    episode.opponent_family = opponent;
    episode.action = action;
    episode.outcome = outcome;
    return episode;
}

/* 同じ局面・既知の相手を表す検索条件を作る。 */
Query make_query(const std::vector<double>& key, const std::string& opponent = "") {
    return Query{key, "standard", opponent};
}

/* 類似度の検索と上限・ルール一致の除外を検証する。 */
void test_retrieval_similarity_and_applicability() {
    EpisodeMemory memory;
    const auto same = memory.record(make_episode({0.0, 0.0}, 7, -1.0));
    memory.record(make_episode({100.0, 100.0}, 8, 1.0));
    Episode other_rule = make_episode({0.0, 0.0}, 9, 1.0);
    other_rule.ruleset = "variant";
    memory.record(other_rule);

    const auto results = memory.retrieve(make_query({0.0, 0.0}, "known"));
    check(results.size() == 1, "only the same-ruleset near entry should be retrieved");
    check(results[0].entry_id == same, "the identical key should be retrieved");
    check_near(results[0].similarity, 1.0, "identical keys should have similarity 1");
    check(results[0].action == 7, "retrieval should report the recorded action");
    check(!memory.retrieve(make_query({0.0, 0.0})).empty(), "generic memory should stay retrievable");
}

/* 未知相手で寄与が下がり、相手系統の一致した記憶だけが使われることを検証する。 */
void test_opponent_gate() {
    MemoryConfig config;
    config.unknown_opponent_factor = 0.5;
    EpisodeMemory memory(config);
    const auto generic = memory.record(make_episode({0.0}, 1, 0.5));
    memory.record(make_episode({0.0}, 2, 0.5, "family_a"));

    const auto known = memory.retrieve(make_query({0.0}, "family_a"));
    check(known.size() == 2, "a known matching family should see both memories");

    const auto unknown = memory.retrieve(make_query({0.0}));
    check(unknown.size() == 1, "an unknown opponent must not see family-specific memories");
    check(unknown[0].entry_id == generic, "the generic memory should remain for an unknown opponent");
    /* 類似度1、有用度0.5、未知相手係数0.5の積は0.25になる。 */
    check_near(unknown[0].gate, 0.25, "unknown opponent should scale the gate by the factor");
}

/* 結果の報告で有用度が指数移動平均として更新されることを検証する。 */
void test_outcome_updates_usefulness() {
    EpisodeMemory memory;
    const auto id = memory.record(make_episode({0.0}, 3, 1.0));
    check(memory.report_outcome(id, 1.0), "reporting an existing entry should succeed");
    const auto entry = memory.find(id);
    check(entry.has_value(), "the entry should still exist");
    /* 有用度 0.5 に報告値 1.0（0から1へ写して1）を率0.2で混ぜると0.6になる。 */
    check_near(entry->usefulness, 0.6, "usefulness should move toward the reward");
    check(entry->uses == 1, "reporting should count one use");
    check(!memory.report_outcome(999, 0.0), "an unknown identifier should not be updated");
}

/* 再評価の値が検索結果の結果として使われることを検証する。 */
void test_reevaluation_replaces_outcome() {
    EpisodeMemory memory;
    const auto id = memory.record(make_episode({0.0}, 4, -1.0));
    check(memory.reevaluate(id, 0.5), "reevaluating an existing entry should succeed");
    const auto results = memory.retrieve(make_query({0.0}));
    check(results.size() == 1, "the reevaluated entry should be retrieved");
    check_near(results[0].outcome, 0.5, "the reevaluated value should replace the outcome");
}

/* 反例で無効化された記憶が検索から外れることを検証する。 */
void test_counterexample_invalidates() {
    EpisodeMemory memory;
    const auto id = memory.record(make_episode({0.0}, 5, -1.0));
    check(memory.invalidate_by_counterexample(id), "invalidating an existing entry should succeed");
    check(memory.retrieve(make_query({0.0})).empty(), "an invalidated entry must not be retrieved");
    check(memory.size() == 1, "invalidation should not delete the entry immediately");
}

/* 着手ごとの寄与が重みの和と重みつき平均で集約されることを検証する。 */
void test_contributions_aggregate_by_action() {
    EpisodeMemory memory;
    memory.record(make_episode({0.0}, 10, 1.0));
    memory.record(make_episode({0.0}, 10, 0.0));
    memory.record(make_episode({0.0}, 11, -1.0));
    const auto contributions = memory.contributions(make_query({0.0}, "known"));
    check(contributions.size() == 2, "two actions should produce two contributions");
    check(contributions[0].action == 10, "the action with the larger weight should come first");
    check_near(contributions[0].weight, 1.0, "the weight should be the sum of the gates");
    /* 両記憶の重みは同じ0.5なので、平均は結果1.0と0.0の中間の0.5になる。 */
    check_near(contributions[0].mean_outcome, 0.5, "the mean outcome should be weighted");
    check_near(contributions[1].mean_outcome, -1.0, "a failure should show a negative mean");
}

/* top_k の上限と、重みが min_gate 未満の記憶の除外を検証する。 */
void test_top_k_and_min_gate() {
    MemoryConfig config;
    config.top_k = 2;
    config.min_gate = 0.1;
    EpisodeMemory memory(config);
    for (std::uint32_t i = 0; i < 4; ++i)
        memory.record(make_episode({0.0}, i, 0.0));
    check(memory.retrieve(make_query({0.0})).size() == 2, "top_k should limit the number of results");

    /* 有用度を下げた記憶は、重みが min_gate 未満になれば検索されない。 */
    EpisodeMemory low(config);
    const auto id = low.record(make_episode({0.0}, 1, 0.0));
    for (int i = 0; i < 20; ++i)
        low.report_outcome(id, -1.0);
    check(low.retrieve(make_query({0.0})).empty(), "a low-usefulness entry below min_gate should be excluded");
}

/* 短期記憶の上限で有用度の最も低い記憶が捨てられることを検証する。 */
void test_short_term_capacity_evicts_lowest() {
    MemoryConfig config;
    config.short_term_capacity = 2;
    EpisodeMemory memory(config);
    const auto first = memory.record(make_episode({0.0}, 1, 0.0));
    const auto second = memory.record(make_episode({1.0}, 2, 0.0));
    memory.report_outcome(second, 1.0);
    const auto third = memory.record(make_episode({2.0}, 3, 0.0));
    check(memory.size() == 2, "the short-term capacity should be respected");
    check(!memory.find(first).has_value(), "the lowest-usefulness entry should be evicted");
    check(memory.find(second).has_value() && memory.find(third).has_value(), "the others should remain");
}

/* 終了時に有用な記憶だけが長期へ昇格し、短期記憶が消えることを検証する。 */
void test_end_session_promotes_and_clears() {
    EpisodeMemory memory;
    const auto useful = memory.record(make_episode({0.0}, 1, 1.0));
    const auto useless = memory.record(make_episode({0.0}, 2, -1.0));
    memory.report_outcome(useful, 1.0);
    memory.report_outcome(useful, 1.0);
    const auto promoted = memory.end_session();
    check(promoted == 1, "only the useful short-term entry should be promoted");
    check(memory.find(useful).has_value(), "the promoted entry should survive the session");
    check(!memory.find(useless).has_value(), "the unpromoted short-term entry should be cleared");
    check(memory.size() == 1, "only the long-term entry should remain");
    check(memory.find(useful)->tier == kadoka::memory::MemoryTier::long_term, "the entry should be long-term");

    /* 長期記憶が反例を受けたら、次の終了時に削除される。 */
    memory.invalidate_by_counterexample(useful);
    memory.end_session();
    check(memory.size() == 0, "an invalidated long-term entry should be pruned at session end");
}

/* 不正な入力を拒否することを検証する。 */
void test_invalid_inputs_are_rejected() {
    EpisodeMemory memory;
    expect_invalid([&] { memory.record(make_episode({}, 1, 0.0)); }, "an empty key should be rejected");
    expect_invalid([&] { memory.record(make_episode({std::numeric_limits<double>::quiet_NaN()}, 1, 0.0)); },
                   "a non-finite key should be rejected");
    expect_invalid([&] { memory.record(make_episode({0.0}, 1, 1.5)); }, "an outcome above 1 should be rejected");
    Episode no_rule = make_episode({0.0}, 1, 0.0);
    no_rule.ruleset.clear();
    expect_invalid([&] { memory.record(no_rule); }, "an empty ruleset should be rejected");
    expect_invalid([&] { (void)memory.retrieve(make_query({std::numeric_limits<double>::infinity()})); },
                   "a non-finite query key should be rejected");
    expect_invalid([&] { memory.reevaluate(1, 2.0); }, "a reevaluation outside [-1, 1] should be rejected");
    expect_invalid(
        [] {
            MemoryConfig bad;
            bad.top_k = 0;
            EpisodeMemory invalid(bad);
        },
        "top_k of zero should be rejected");
}

} /* namespace */

/* 責務は、各検証関数を順に実行し、失敗があれば終了コードへ反映することである。 */
int main() {
    try {
        test_retrieval_similarity_and_applicability();
        test_opponent_gate();
        test_outcome_updates_usefulness();
        test_reevaluation_replaces_outcome();
        test_counterexample_invalidates();
        test_contributions_aggregate_by_action();
        test_top_k_and_min_gate();
        test_short_term_capacity_evicts_lowest();
        test_end_session_promotes_and_clears();
        test_invalid_inputs_are_rejected();
    } catch (const std::exception& error) {
        std::cerr << error.what() << "\n";
        return 1;
    }
    return 0;
}
