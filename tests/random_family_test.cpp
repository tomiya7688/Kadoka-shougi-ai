#include "kadoka/movegen.hpp"
#include "kadoka/random_family/random_family.hpp"
#include "kadoka/random_family/random_family_analysis.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::random_family::AvoidPreset;
using kadoka::random_family::DecisionTrace;
using kadoka::random_family::Family;
using kadoka::random_family::FamilyBenchmarkRow;
using kadoka::random_family::GamePhase;
using kadoka::random_family::RandomFamilyConfig;
using kadoka::random_family::RandomFamilySelector;
using kadoka::random_family::RandomnessBudget;
using kadoka::random_family::SelectionResult;
using kadoka::shogi::Position;

const char kStartSfen[] = "lnsgkgsnl/1r5b1/ppppppppp/9/9/9/PPPPPPPPP/1B5R1/LNSGKGSNL b - 1";
const char kKingsSfen[] = "k8/9/9/9/9/9/9/9/K8 b - 1";

/* {"責務": "require: Releaseでも回帰条件を評価し、失敗理由を報告する", "処理": ["1: 条件が偽なら例外を送出する"], "引数": {"condition": "期待条件", "message": "失敗理由"}, "戻り値": {}, "副作用": "なし", "エラー": "期待条件が偽ならruntime_error"} */
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/* {"責務": "near: 2つの実数が誤差の範囲で等しいかを判定する", "処理": ["1: 差の絶対値が許容誤差以下か調べる"], "引数": {"a": "実数", "b": "実数", "tolerance": "許容誤差"}, "戻り値": {"near": "等しければtrue"}, "副作用": "なし", "エラー": "なし"} */
bool near(double a, double b, double tolerance = 1e-9) {
    return std::fabs(a - b) <= tolerance;
}

/* {"責務": "base_config: テスト用の既定の設定（探索は深さ1で速くする）を作る", "処理": ["1: 方式を指定して既定値に深さ1を入れる"], "引数": {"family": "方式"}, "戻り値": {"config": "設定"}, "副作用": "なし", "エラー": "なし"} */
RandomFamilyConfig base_config(Family family) {
    RandomFamilyConfig config;
    config.family = family;
    config.global_seed = 20261220;
    config.participant_id = 7;
    config.game_id = 3;
    config.child_depth = 1;
    return config;
}

/* {"責務": "check_distribution: 確率分布が有効（非負・和が1）で、候補数と同じ長さかを検査する", "処理": ["1: 各確率が0以上かを調べる", "2: 和が1かを調べる", "3: 長さが候補数と一致するかを調べる"], "引数": {"trace": "記録"}, "戻り値": {}, "副作用": "なし", "エラー": "不正なら runtime_error"} */
void check_distribution(const DecisionTrace& trace) {
    require(trace.probabilities.size() == trace.candidates.size(), "probability size must match candidates");
    double total = 0.0;
    for (const double p : trace.probabilities) {
        require(p >= 0.0, "probability must not be negative");
        total += p;
    }
    require(near(total, 1.0, 1e-9), "probabilities must sum to 1");
}

/* {"責務": "best_indices: 確定した候補のうち最大評価の添字を集める", "処理": ["1: 確定した候補の最大評価を求める", "2: 最大評価と同じ添字を集める"], "引数": {"trace": "記録"}, "戻り値": {"indices": "最善の添字"}, "副作用": "なし", "エラー": "なし"} */
std::vector<std::size_t> best_indices(const DecisionTrace& trace) {
    std::vector<std::size_t> indices;
    int best = 0;
    bool any = false;
    for (std::size_t i = 0; i < trace.candidates.size(); ++i) {
        if (!trace.complete[i])
            continue;
        if (!any || trace.scores[i] > best)
            best = trace.scores[i];
        any = true;
    }
    for (std::size_t i = 0; i < trace.candidates.size(); ++i)
        if (trace.complete[i] && trace.scores[i] == best)
            indices.push_back(i);
    return indices;
}

/* {"責務": "test_uniform_and_reproducibility: 一様分布と同じ条件での完全再現を検証する", "処理": ["1: 初期局面で Uniform を選ぶ", "2: 確率が全て 1/n であり、選んだ手が合法手であることを確かめる", "3: 同じ設定・局面・手数で同じ記録になることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_uniform_and_reproducibility() {
    const Position position = Position::from_sfen(kStartSfen);
    const RandomFamilySelector selector(base_config(Family::Uniform));
    const SelectionResult first = selector.select(position, 5);
    const DecisionTrace& trace = first.trace;
    require(first.move.has_value(), "uniform must select a move");
    require(trace.candidates.size() == 30, "start position must have 30 legal moves");
    for (const double p : trace.probabilities)
        require(near(p, 1.0 / 30.0), "uniform probability must be 1/n");
    check_distribution(trace);
    require(trace.source_family == "random_exploration", "source_family tag is required");
    require(trace.family_name == "pure_uniform_random_v1", "machine name must be pure_uniform_random_v1");

    const SelectionResult again = selector.select(position, 5);
    require(kadoka::random_family::trace_to_json(again.trace) == kadoka::random_family::trace_to_json(trace),
            "same seed and input must reproduce the same record");
    require(first.move && again.move &&
                kadoka::shogi::move_to_usi(*again.move) == kadoka::shogi::move_to_usi(*first.move),
            "same seed and input must select the same move");
}

/* {"責務": "test_seed_derivation: seedが参加者・対局・手数・構成要素の組で変わることを検証する", "処理": ["1: 同じ入力で同じ値になることを確かめる", "2: 参加者と対局を入れ替えた組が別の値になることを確かめる", "3: 構成要素だけが違う組が別の値になることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_seed_derivation() {
    using kadoka::random_family::derive_seed;
    require(derive_seed(1, 2, 3, 4, 5) == derive_seed(1, 2, 3, 4, 5), "same input must give the same seed");
    require(derive_seed(1, 2, 3, 4, 5) != derive_seed(1, 3, 2, 4, 5), "swapped participant and game must differ");
    require(derive_seed(1, 2, 3, 4, 5) != derive_seed(1, 2, 3, 4, 6), "component id must change the seed");
    require(derive_seed(1, 2, 3, 4, 5) != derive_seed(1, 2, 3, 5, 5), "ply must change the seed");
}

/* {"責務": "test_softmax_and_topk_distributions: Softmax・Top-K の確率が定義どおりかを検証する", "処理": ["1: softmax の確率が exp((s-max)/T) の正規化と一致することを確かめる", "2: T=0 は最善（同点は均等）になることを確かめる", "3: Top-K は同点を添字順で優先し、K手に均等に割ることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_softmax_and_topk_distributions() {
    using namespace kadoka::random_family;
    const std::vector<int> scores = {100, 0, -100};
    const std::vector<double> soft = softmax_distribution(scores, 100.0);
    const double e1 = std::exp(-1.0);
    const double e2 = std::exp(-2.0);
    const double total = 1.0 + e1 + e2;
    require(near(soft[0], 1.0 / total) && near(soft[1], e1 / total) && near(soft[2], e2 / total),
            "softmax must follow exp((s-max)/T)");

    const std::vector<double> greedy = softmax_distribution(std::vector<int>{5, 9, 9, 1}, 0.0);
    require(near(greedy[1], 0.5) && near(greedy[2], 0.5) && near(greedy[0], 0.0) && near(greedy[3], 0.0),
            "temperature 0 must choose the best moves uniformly");

    const std::vector<double> top2 = top_k_distribution(std::vector<int>{5, 9, 9, 1}, 2);
    require(near(top2[1], 0.5) && near(top2[2], 0.5) && near(top2[0], 0.0), "top-k must take the best k");
    const std::vector<double> top3 = top_k_distribution(std::vector<int>{5, 9, 9, 1}, 3);
    require(near(top3[0], 1.0 / 3.0) && near(top3[1], 1.0 / 3.0) && near(top3[2], 1.0 / 3.0) && near(top3[3], 0.0),
            "top-k must divide the probability over k moves");
}

/* {"責務": "test_rank_distribution: Rank Random が順位に exp(-lambda*r) を割り当てることを検証する", "処理": ["1: 評価 {3,1,2} の順位を求める", "2: 順位0・1・2 の確率比が exp(0)・exp(-1)・exp(-2) になることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_rank_distribution() {
    using namespace kadoka::random_family;
    const std::vector<double> p = rank_distribution(std::vector<int>{3, 1, 2}, 1.0);
    const double total = 1.0 + std::exp(-1.0) + std::exp(-2.0);
    require(near(p[0], 1.0 / total) && near(p[2], std::exp(-1.0) / total) && near(p[1], std::exp(-2.0) / total),
            "rank probabilities must follow exp(-lambda*r)");
}

/* {"責務": "test_epsilon_and_avoid: Epsilon-Greedy の混合と RandomAvoid の除外を実際の局面で検証する", "処理": ["1: epsilon=0.2 で全候補の確率が epsilon/n 以上であることを確かめる", "2: epsilon=0 では最善だけに確率が乗ることを確かめる", "3: RandomAvoid(strict) で基準より悪い候補の確率が0になることを確かめる", "4: 悪手回避の基準が loose > standard > strict の順であることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_epsilon_and_avoid() {
    const Position position = Position::from_sfen(kStartSfen);
    RandomFamilyConfig epsilon = base_config(Family::EpsilonGreedy);
    epsilon.epsilon = 0.2;
    const SelectionResult mixed = RandomFamilySelector(epsilon).select(position, 3);
    check_distribution(mixed.trace);
    for (const double p : mixed.trace.probabilities)
        require(p >= 0.2 / 30.0 - 1e-12, "epsilon mixing must give every move at least epsilon/n");

    epsilon.epsilon = 0.0;
    const SelectionResult greedy = RandomFamilySelector(epsilon).select(position, 3);
    for (const std::size_t i : best_indices(greedy.trace))
        require(greedy.trace.probabilities[i] > 0.0, "epsilon 0 must keep the best moves");
    for (std::size_t i = 0; i < greedy.trace.candidates.size(); ++i) {
        if (!greedy.trace.complete[i])
            continue;
        if (greedy.trace.scores[i] < greedy.trace.best_score.value_or(0))
            require(near(greedy.trace.probabilities[i], 0.0), "epsilon 0 must give 0 to moves below the best");
    }

    RandomFamilyConfig avoid = base_config(Family::RandomAvoid);
    avoid.avoid_preset = AvoidPreset::Strict;
    const SelectionResult strict = RandomFamilySelector(avoid).select(position, 3);
    check_distribution(strict.trace);
    const int threshold = kadoka::random_family::blunder_threshold(AvoidPreset::Strict);
    for (std::size_t i = 0; i < strict.trace.candidates.size(); ++i)
        if (strict.trace.complete[i] && strict.trace.scores[i] < -threshold)
            require(near(strict.trace.probabilities[i], 0.0), "blunders below the strict threshold must be excluded");
    require(kadoka::random_family::blunder_threshold(AvoidPreset::Loose) >
                    kadoka::random_family::blunder_threshold(AvoidPreset::Standard) &&
                kadoka::random_family::blunder_threshold(AvoidPreset::Standard) >
                    kadoka::random_family::blunder_threshold(AvoidPreset::Strict),
            "avoid presets must order loose > standard > strict");
}

/* {"責務": "test_phase_and_budget: 段階の境界・Phase Random の epsilon・Search-Budget の深さの記録を検証する", "処理": ["1: 手数0・130 の段階が序盤・終盤になることを確かめる", "2: 終盤の epsilon を0にすると最善以外に確率が乗らないことを確かめる", "3: Search-Budget の深さが設定の範囲に入ることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_phase_and_budget() {
    const Position position = Position::from_sfen(kStartSfen);
    RandomFamilyConfig phase = base_config(Family::PhaseRandom);
    phase.phase_epsilon = {0.3, 0.1, 0.0};
    const RandomFamilySelector phase_selector(phase);
    require(phase_selector.select(position, 0).trace.phase == GamePhase::Opening, "ply 0 must be opening");
    const SelectionResult endgame = phase_selector.select(position, 130);
    require(endgame.trace.phase == GamePhase::Endgame, "ply 130 must be endgame");
    for (std::size_t i = 0; i < endgame.trace.candidates.size(); ++i)
        if (endgame.trace.complete[i] && endgame.trace.scores[i] < endgame.trace.best_score.value_or(0))
            require(near(endgame.trace.probabilities[i], 0.0), "endgame epsilon 0 must not give mass below the best");

    RandomFamilyConfig budget = base_config(Family::SearchBudgetRandom);
    budget.budget_min_depth = 1;
    budget.budget_max_depth = 1;
    const SelectionResult searched = RandomFamilySelector(budget).select(position, 4);
    check_distribution(searched.trace);
    bool depth_found = false;
    for (const auto& [name, value] : searched.trace.sampled_values)
        if (name == "depth") {
            depth_found = true;
            require(near(value, 1.0), "search budget depth must stay within the configured range");
        }
    require(depth_found, "search budget must record the sampled depth");
}

/* {"責務": "test_evaluator_mix_persona_opening_branch: 重み・人格・序盤・分岐の記録と分布を検証する", "処理": ["1: Evaluator Mix の重みが6項目で和1になることを確かめる", "2: Persona の人格番号が範囲内で、同じ対局では同じ番号になることを確かめる", "3: Opening の手数 N が範囲内で、N未満は一様になることを確かめる", "4: Branch は指定の手数だけ上位K手に均等な確率を割り当てることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_evaluator_mix_persona_opening_branch() {
    const Position position = Position::from_sfen(kStartSfen);
    const RandomFamilySelector mix(base_config(Family::EvaluatorMix));
    const SelectionResult mixed = mix.select(position, 2);
    check_distribution(mixed.trace);
    double weight_sum = 0.0;
    std::size_t weights = 0;
    for (const auto& [name, value] : mixed.trace.sampled_values)
        if (name.rfind("weight_", 0) == 0) {
            weight_sum += value;
            ++weights;
        }
    require(weights == 6 && near(weight_sum, 1.0, 1e-9), "evaluator mix must sample six weights summing to 1");

    const RandomFamilySelector persona(base_config(Family::Persona));
    const auto persona_index = [](const SelectionResult& result) {
        for (const auto& [name, value] : result.trace.sampled_values)
            if (name == "persona_index")
                return static_cast<std::size_t>(value);
        return std::size_t{9999};
    };
    const std::size_t index_a = persona_index(persona.select(position, 0));
    require(index_a < 9, "persona index must be within the pool");
    require(index_a == persona_index(persona.select(position, 17)), "persona must stay fixed within one game");

    RandomFamilyConfig opening = base_config(Family::OpeningRandom);
    opening.opening_min_plies = 4;
    opening.opening_max_plies = 4;
    const RandomFamilySelector opener(opening);
    const SelectionResult early = opener.select(position, 1);
    for (const double p : early.trace.probabilities)
        require(near(p, 1.0 / 30.0), "ply below N must be uniform");
    const SelectionResult late = opener.select(position, 10);
    require(late.trace.probabilities.size() == 30, "ply after N must keep the legal move list");
    for (const std::size_t i : best_indices(late.trace))
        require(late.trace.probabilities[i] > 0.0, "ply after N must give mass to the best moves");

    RandomFamilyConfig branch = base_config(Family::BranchRandom);
    branch.branch_plies = {6};
    branch.top_k = 2;
    const RandomFamilySelector brancher(branch);
    const SelectionResult on_branch = brancher.select(position, 6);
    std::size_t positive = 0;
    for (const double p : on_branch.trace.probabilities)
        positive += p > 0.0 ? 1 : 0;
    require(positive == 2 && near(on_branch.trace.probabilities[on_branch.trace.selected_index.value()], 0.5),
            "branch point must give the top 2 moves equal probability");
}

/* {"責務": "test_records_and_budget: provenance の JSON・RandomnessBudget・DatasetValue・family cap を検証する", "処理": ["1: 記録の JSON に source_family と seed と rng 版が入ることを確かめる", "2: 一様の決定を集計し、確率が正の決定数とエントロピーの合計を確かめる", "3: DatasetValue の式と family cap の値を確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_records_and_budget() {
    using namespace kadoka::random_family;
    const Position position = Position::from_sfen(kStartSfen);
    const RandomFamilySelector selector(base_config(Family::Uniform));
    const SelectionResult result = selector.select(position, 0);
    const std::string json = trace_to_json(result.trace);
    require(json.find("\"source_family\":\"random_exploration\"") != std::string::npos,
            "json must carry source_family");
    require(json.find("\"rng_version\":\"splitmix64-seed+mt19937_64/v1\"") != std::string::npos,
            "json must carry the rng version");
    require(json.find("\"candidates\":[") != std::string::npos, "json must keep the candidate set");

    RandomnessBudget budget;
    for (int ply = 0; ply < 3; ++ply)
        accumulate_budget(budget, selector.select(position, ply).trace);
    require(budget.decisions == 3 && budget.stochastic_decisions == 3, "three uniform decisions must be stochastic");
    require(near(budget.entropy_sum, 3.0 * std::log(30.0), 1e-9), "uniform entropy must be log(n) per decision");

    require(near(dataset_value({1.0, 2.0, 3.0, 4.0, 5.0}), 5.0), "dataset value must be the defined sum");
    require(capped_sample_count(100, 30) == 30 && capped_sample_count(10, 30) == 10,
            "family cap must limit the effective count");
}

/* {"責務": "test_pareto_and_benchmark: Pareto 前線の判定と、局面列への集計を検証する", "処理": ["1: 支配される行が前線から外れることを確かめる", "2: 2方式・3局面の集計で件数と前線の印が付くことを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_pareto_and_benchmark() {
    using namespace kadoka::random_family;
    std::vector<FamilyBenchmarkRow> rows(3);
    rows[0].name = "a";
    rows[0].mean_regret = 1.0;
    rows[0].move_entropy = 1.0;
    rows[1].name = "b";
    rows[1].mean_regret = 2.0;
    rows[1].move_entropy = 0.5;
    rows[2].name = "c";
    rows[2].mean_regret = 0.5;
    rows[2].move_entropy = 0.2;
    mark_pareto_frontier(rows);
    require(rows[0].pareto_optimal && !rows[1].pareto_optimal && rows[2].pareto_optimal,
            "dominated row must leave the frontier");

    const std::vector<Position> positions = {Position::from_sfen(kStartSfen), Position::from_sfen(kKingsSfen),
                                             Position::from_sfen(kStartSfen)};
    const std::vector<RandomFamilyConfig> configs = {base_config(Family::Uniform), base_config(Family::TopK)};
    const std::vector<FamilyBenchmarkRow> measured = benchmark_families(configs, positions);
    require(measured.size() == 2 && measured[0].decisions == 3, "benchmark must summarize every position");
    require(measured[0].name == "pure_uniform_random_v1" && measured[1].name == "pure_topk_random_v1",
            "benchmark rows must keep the configured order");
}

/* {"責務": "test_dataset_coverage: 学習データの一意な局面数・辺数と新規辺数を検証する（#352 DatasetValue の部品）", "処理": ["1: 同じ局面と手の組が重複しても1つと数えることを確かめる", "2: 基準に含まれる辺を新規から外すことを確かめる", "3: 基準が空なら全辺が新規になることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_dataset_coverage() {
    using namespace kadoka::random_family;
    const std::vector<DatasetCoverageRecord> records = {{1, 10}, {1, 10}, {1, 11}, {2, 10}};
    const std::vector<DatasetCoverageRecord> reference = {{1, 10}};
    const DatasetCoverage measured = measure_dataset_coverage(records, reference);
    require(measured.unique_positions == 2, "unique positions must ignore duplicates");
    require(measured.unique_edges == 3, "unique edges must count (position, move) pairs once");
    require(measured.new_edges == 2, "edges in the reference must not be new");
    const DatasetCoverage alone = measure_dataset_coverage(records, {});
    require(alone.new_edges == alone.unique_edges, "an empty reference must make every edge new");
}

/* {"責務": "test_dataset_value_parts: DatasetValue の各項目の正規化・重み付き和と、R6 の disagreement・R10 の希少度の純粋関数を検証する（#352。定義は仮）", "処理": ["1: 各正規化が割合になり、全体が0なら0になることを確かめる", "2: 部分が全体を超えると invalid_argument になることを確かめる", "3: 既定の重み（1.0）で従来の dataset_value と一致することを確かめる", "4: disagreement が多数派以外の割合になり、全員一致と単独は0になることを確かめる", "5: 希少度が出現数の少ない手ほど大きく、総数0なら全て0になることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_dataset_value_parts() {
    using namespace kadoka::random_family;
    require(coverage_gain_score(1, 4) == 0.25, "coverage gain must be the new edges per unique edge");
    require(novelty_score(0, 0) == 0.0, "an empty set must give zero novelty");
    require(relabel_utility_score(3, 3) == 1.0, "all changed best moves must give relabel utility one");
    require(diversity_score(2, 8) == 0.25, "diversity must be distinct moves per total moves");
    require(corruption_cost_score(0, 5) == 0.0, "no corrupted records must give zero corruption cost");
    bool rejected = false;
    try {
        (void)novelty_score(2, 1);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "a part larger than the whole must be rejected");

    const DatasetValueInputs inputs{0.5, 0.25, 0.75, 0.5, 0.125};
    const DatasetValueWeights defaults{};
    require(defaults.coverage_gain == 1.0 && defaults.corruption_cost == 1.0, "default weights must be 1.0 (#352)");
    require(weighted_dataset_value(inputs, defaults) == dataset_value(inputs),
            "default weights must reproduce the unweighted DatasetValue");
    const DatasetValueWeights doubled{2.0, 2.0, 2.0, 2.0, 2.0};
    require(weighted_dataset_value(inputs, doubled) == 2.0 * dataset_value(inputs),
            "doubling every weight must double the DatasetValue");

    const std::vector<std::uint64_t> majority = {7, 7, 9};
    require(disagreement_score(majority) == 1.0 / 3.0, "one dissenting move of three must give 1/3");
    const std::vector<std::uint64_t> all_differ = {1, 2, 3};
    require(disagreement_score(all_differ) == 2.0 / 3.0, "three different moves must give 2/3");
    const std::vector<std::uint64_t> agree = {5, 5, 5};
    require(disagreement_score(agree) == 0.0, "unanimous evaluators must give zero disagreement");
    const std::vector<std::uint64_t> single = {5};
    require(disagreement_score(single) == 0.0, "a single evaluator must give zero disagreement");

    const std::vector<std::size_t> counts = {1, 9};
    const std::vector<double> rarity = move_rarity_scores(counts);
    require(rarity.size() == 2 && rarity[0] > rarity[1], "a rarer move must have the larger rarity");
    require(std::fabs(rarity[0] - 0.9) < 1e-12 && std::fabs(rarity[1] - 0.1) < 1e-12,
            "rarity must be one minus the share of occurrences");
    const std::vector<std::size_t> none = {0, 0};
    const std::vector<double> zero_total = move_rarity_scores(none);
    require(zero_total[0] == 0.0 && zero_total[1] == 0.0, "no occurrences must give zero rarity");
}

/* {"責務": "test_branch_plies_detection: 定跡から分岐点（定跡手が2つ以上の手数）を求める部品を検証する（#352 の定跡からの分岐点検出の純粋部分）","処理": ["1: 定跡手が2以上の手数だけを昇順に返すことを確かめる", "2: 空の列と分岐の無い列が空になることを確かめる", "3: 負の定跡手数が invalid_argument になることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "不一致なら runtime_error"} */
void test_branch_plies_detection() {
    using namespace kadoka::random_family;
    const std::vector<int> counts = {1, 2, 1, 3, 0, 2};
    const std::vector<int> plies = detect_branch_plies(counts);
    require((plies == std::vector<int>{1, 3, 5}), "branch plies must be the plies with two or more book moves");
    require(detect_branch_plies(std::vector<int>{}).empty(), "an empty book must have no branch plies");
    require(detect_branch_plies(std::vector<int>{1, 1, 1}).empty(), "a line without choices must have no branch plies");
    bool threw = false;
    try {
        const std::vector<int> bad = {1, -1};
        (void)detect_branch_plies(bad);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    require(threw, "a negative book move count must be rejected");
}

/* {"責務": "test_invalid_inputs: 不正な設定と手数が invalid_argument になることを検証する", "処理": ["1: 深さ0・epsilon超過・探索量の逆転・負の手数を投げるか確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "投げられなければ runtime_error"} */
void test_invalid_inputs() {
    const auto throws = [](const RandomFamilyConfig& config, int ply) {
        try {
            const Position position = Position::from_sfen(kStartSfen);
            const SelectionResult ignored = RandomFamilySelector(config).select(position, ply);
            (void)ignored;
        } catch (const std::invalid_argument&) {
            return true;
        }
        return false;
    };
    RandomFamilyConfig bad_depth = base_config(Family::Uniform);
    bad_depth.child_depth = 0;
    require(throws(bad_depth, 0), "child_depth 0 must be rejected");
    RandomFamilyConfig bad_epsilon = base_config(Family::EpsilonGreedy);
    bad_epsilon.epsilon = 1.5;
    require(throws(bad_epsilon, 0), "epsilon above 1 must be rejected");
    RandomFamilyConfig bad_budget = base_config(Family::SearchBudgetRandom);
    bad_budget.budget_min_depth = 3;
    bad_budget.budget_max_depth = 2;
    require(throws(bad_budget, 0), "budget min above max must be rejected");
    require(throws(base_config(Family::Uniform), -1), "negative ply must be rejected");
}

/* {"責務": "test_terminal_position: 合法手が無い局面（詰み）では、主要な方式が手を選ばず空の記録を返すことを検証する（#352 の終局の試験）", "処理": ["1: 手番側に合法手が無いことを確かめる", "2: 代表的な方式で選択し、手・候補・確率分布・選択の添字が空であることを確かめる"], "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "期待と異なれば runtime_error"} */
void test_terminal_position() {
    const Position mated = Position::from_sfen("4k4/4G4/4P4/9/9/9/9/9/4K4 w - 1");
    require(kadoka::shogi::generate_legal_moves(mated).empty(), "fixture position must have no legal moves");
    for (const Family family : {Family::Uniform, Family::RandomAvoid, Family::Softmax, Family::EpsilonGreedy,
                                Family::RankRandom, Family::BranchRandom}) {
        const SelectionResult result = RandomFamilySelector(base_config(family)).select(mated, 1);
        require(!result.move.has_value(), "a terminal position must give no move");
        require(result.trace.candidates.empty(), "a terminal position must record no candidates");
        require(result.trace.probabilities.empty(), "a terminal position must record no distribution");
        require(!result.trace.selected_index.has_value(), "a terminal position must record no selected index");
    }
}

/* {"責務": "sampled: 記録から名前のサンプル値を取り出す（無ければ -1）", "引数": {"trace": "記録", "name": "名前"}, "戻り値": {"value": "値"}, "副作用": "なし", "エラー": "なし"} */
double sampled(const DecisionTrace& trace, const std::string& name) {
    for (const auto& [key, value] : trace.sampled_values)
        if (key == name)
            return value;
    return -1.0;
}

/* {"責務": "test_stop_reason_and_cancel: 取消と正常終了の停止理由を検証する", "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "失敗は例外"} */
void test_stop_reason_and_cancel() {
    using namespace kadoka::random_family;
    const Position position = Position::from_sfen(kStartSfen);
    const RandomFamilySelector selector(base_config(Family::Softmax));
    require(selector.select(position, 0).trace.stop_reason == StopReason::Completed, "normal end must be completed");
    for (const int limit : {0, 5}) {
        int calls = 0;
        SelectionControl control;
        control.should_stop = [&calls, limit] { return calls++ >= limit; };
        const SelectionResult stopped = selector.select(position, 0, control);
        require(!stopped.move && stopped.trace.probabilities.empty() &&
                    stopped.trace.stop_reason == StopReason::Cancelled,
                "cancel must return no move");
        require(trace_to_json(stopped.trace).find("\"stop_reason\":\"cancelled\"") != std::string::npos,
                "json must keep the stop reason");
    }
}

/* {"責務": "test_color_mirror: 先後を反転した局面で、候補の評価と確率の集合が一致することを検証する", "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "失敗は例外"} */
void test_color_mirror() {
    const RandomFamilySelector selector(base_config(Family::Softmax));
    const SelectionResult first = selector.select(Position::from_sfen("4k4/9/9/9/4r4/9/2P6/9/4K4 b G 1"), 0);
    const SelectionResult second = selector.select(Position::from_sfen("4k4/9/6p2/9/4R4/9/9/9/4K4 w g 1"), 0);
    const auto sorted = [](auto values) {
        std::sort(values.begin(), values.end());
        return values;
    };
    require(sorted(first.trace.scores) == sorted(second.trace.scores), "mirrored position must have mirrored scores");
    const auto p = sorted(first.trace.probabilities);
    const auto q = sorted(second.trace.probabilities);
    require(p.size() == q.size(), "mirrored position must have the same number of moves");
    for (std::size_t i = 0; i < p.size(); ++i)
        require(near(p[i], q[i]), "mirrored position must have the same distribution");
}

/* {"責務": "test_schedule_and_options: 減衰・段階 preset・不一致・対局ごとの重み・希少手・重み付き序盤を検証する", "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "失敗は例外"} */
void test_schedule_and_options() {
    using namespace kadoka::random_family;
    const Position position = Position::from_sfen(kStartSfen);
    RandomFamilyConfig decay = base_config(Family::EpsilonGreedy);
    decay.schedule = ScheduleKind::Decay;
    decay.epsilon = 0.4;
    decay.decay_half_games = 100.0;
    decay.completed_games = 100;
    require(near(sampled(RandomFamilySelector(decay).select(position, 0).trace, "epsilon"), 0.2),
            "decay must halve epsilon");
    decay.schedule = ScheduleKind::Phase;
    decay.phase_epsilon = phase_epsilon_preset(PhasePreset::ExploreEndgame);
    require(near(sampled(RandomFamilySelector(decay).select(position, 200).trace, "epsilon"), 0.3),
            "phase schedule must use the phase epsilon");
    decay.schedule = ScheduleKind::Confidence;
    require(sampled(RandomFamilySelector(decay).select(position, 0).trace, "epsilon") > 0.0,
            "confidence schedule must give epsilon");

    RandomFamilyConfig doubt = base_config(Family::ConfidenceRandom);
    doubt.confidence_disagreement_specs = {"material=1", "material=1,mobility=5", "material=1,king_safety=5"};
    const SelectionResult unsure = RandomFamilySelector(doubt).select(position, 0);
    check_distribution(unsure.trace);
    require(sampled(unsure.trace, "disagreement") >= 0.0, "disagreement must be recorded");

    RandomFamilyConfig mix = base_config(Family::EvaluatorMix);
    mix.evaluator_sample_per_game = true;
    const RandomFamilySelector mixer(mix);
    require(near(sampled(mixer.select(position, 0).trace, "weight_material"),
                 sampled(mixer.select(position, 9).trace, "weight_material")),
            "per game weights must stay fixed");

    RandomFamilyConfig persona = base_config(Family::Persona);
    for (persona.game_id = 0; persona.game_id < 200; ++persona.game_id)
        if (sampled(RandomFamilySelector(persona).select(position, 0).trace, "persona_index") == 8.0)
            break;
    require(persona.game_id < 200, "rare move persona must be reachable");
    persona.rare_move_bonus = 100000;
    SelectionControl counts;
    counts.move_count = [](const kadoka::shogi::Move& move) {
        return kadoka::shogi::move_to_usi(move) == "1g1f" ? std::size_t{0} : std::size_t{50};
    };
    const SelectionResult rare = RandomFamilySelector(persona).select(position, 0, counts);
    require(rare.move && kadoka::shogi::move_to_usi(*rare.move) == "1g1f",
            "rare move persona must prefer the never played move");

    RandomFamilyConfig opening = base_config(Family::OpeningRandom);
    opening.opening_temperature = 50.0;
    const SelectionResult weighted = RandomFamilySelector(opening).select(position, 0);
    check_distribution(weighted.trace);
    require(near(sampled(weighted.trace, "temperature"), 50.0), "weighted opening must use softmax");
}

/* {"責務": "test_config_map: 設定の往復と、不正な部品の指定の拒否を検証する", "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "失敗は例外"} */
void test_config_map() {
    using namespace kadoka::random_family;
    RandomFamilyConfig config = base_config(Family::EpsilonGreedy);
    config.schedule = ScheduleKind::Decay;
    config.branch_plies = {3, 5};
    config.confidence_disagreement_specs = {"material=1", "material=1,mobility=2"};
    config.opening_temperature = 12.5;
    const auto map = config_to_map(config);
    require(config_to_map(config_from_map(map)) == map, "config map must round trip");
    const std::vector<std::map<std::string, std::string>> invalid = {
        {{"unknown", "1"}}, {{"epsilon", "x"}}, {{"epsilon", "2"}}, {{"family", "none"}}};
    for (const auto& bad : invalid) {
        bool rejected = false;
        try {
            (void)config_from_map(bad);
        } catch (const std::invalid_argument&) {
            rejected = true;
        }
        require(rejected, "invalid config map must be rejected");
    }
}

/* {"責務": "test_analysis: 学習記録・被覆比較・画面向け JSON・CoverageGain を検証する", "引数": {}, "戻り値": {}, "副作用": "なし", "エラー": "失敗は例外"} */
void test_analysis() {
    using namespace kadoka::random_family;
    const Position position = Position::from_sfen(kStartSfen);
    const SelectionResult result = RandomFamilySelector(base_config(Family::Uniform)).select(position, 0);
    TrajectoryRecord record;
    record.trace = result.trace;
    require(trajectory_to_json(record).find("\"reanalysis\":null,\"result\":null") != std::string::npos,
            "unlabeled record must keep null labels");
    record.reanalysis = Reanalysis{"strong\"eval", result.trace.candidates[0], 10};
    record.result = "black_win";
    require(trajectory_to_json(record).find("strong\\\"eval") != std::string::npos, "strings must be escaped");
    const RelabelCounts relabel = count_relabel_changes(std::vector<TrajectoryRecord>{record});
    require(relabel.relabeled == 1 && relabel.changed == (result.trace.selected_index.value() == 0 ? 0U : 1U),
            "relabel changes must be counted");

    const std::vector<ExplorationRun> runs = {{"random", {{{1, 1}, {1, 2}}, {{1, 1}, {2, 1}}}, 1000000},
                                              {"minor", {}, 0}};
    const std::vector<DatasetCoverageRecord> reference = {{1, 1}};
    const std::vector<DatasetCoverageRecord> useful = {{1, 2}, {1, 1}};
    const std::vector<DatasetCoverageRecord> golden = {{2, 1}};
    const auto rows = compare_exploration(runs, reference, useful, golden);
    require(near(rows[0].new_edges_per_1k_games, 1000.0) && rows[0].useful_rare_edges == 1 &&
                rows[0].golden_discoveries == 1 && near(rows[0].duplicate_ratio, 0.25) &&
                near(rows[0].new_edges_per_million_nodes.value(), 2.0),
            "exploration metrics must match the definition");
    require(!rows[1].new_edges_per_million_nodes, "no nodes must give no efficiency");

    const std::vector<Position> positions = {position};
    const std::vector<RandomFamilyConfig> configs = {base_config(Family::Uniform)};
    const auto fresh = benchmark_families(configs, positions);
    require(near(fresh[0].coverage_gain, 1.0), "all edges must be new without reference");
    const std::vector<DatasetCoverageRecord> seen = {edge_record(position, result.move.value())};
    require(near(benchmark_families(configs, positions, seen)[0].coverage_gain, 0.0), "known edge must not count");

    const std::string json = dashboard_json(fresh[0], std::vector<DecisionTrace>{result.trace}, {});
    require(json.find("\"rating\":null") != std::string::npos && json.find("\"selected_rank\":") != std::string::npos,
            "dashboard json must carry rating and rank");
    require(component_catalog_json().find("\"RandomSchedule\"") != std::string::npos, "catalog must list components");
}

} /* namespace */

/* {"責務": "main: Random Family の全検証を実行し、失敗があれば終了コードを1にする", "処理": ["1: 各検証を順に実行する", "2: 失敗を標準エラーに出す"], "引数": {}, "戻り値": {"exit_code": "0なら全て通過"}, "副作用": "標準出力・標準エラーへ結果を書く", "エラー": "検証が失敗すると1"} */
int main() {
    try {
        test_uniform_and_reproducibility();
        test_seed_derivation();
        test_softmax_and_topk_distributions();
        test_rank_distribution();
        test_epsilon_and_avoid();
        test_phase_and_budget();
        test_evaluator_mix_persona_opening_branch();
        test_records_and_budget();
        test_pareto_and_benchmark();
        test_dataset_coverage();
        test_dataset_value_parts();
        test_branch_plies_detection();
        test_invalid_inputs();
        test_stop_reason_and_cancel();
        test_color_mirror();
        test_schedule_and_options();
        test_config_map();
        test_analysis();
        test_terminal_position();
    } catch (const std::exception& error) {
        std::cerr << "random_family_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "random_family_test passed\n";
    return 0;
}
