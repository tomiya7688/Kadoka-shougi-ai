#include "kadoka/movegen.hpp"
#include "kadoka/random_avoid/benchmark.hpp"

#include <cmath>
#include <iostream>
#include <numeric>
#include <stdexcept>
#include <string>

namespace {

using namespace kadoka::random_avoid;
using kadoka::shogi::Position;

/*
{
  "責務": "require: 条件が偽なら失敗にする",
  "引数": { "condition": "期待条件", "message": "失敗理由" },
  "エラー": { "std::runtime_error": "条件が偽" }
}
*/
void require(const bool condition, const std::string& message) {
    if (!condition)
        throw std::runtime_error(message);
}

/*
{
  "責務": "make_candidates: 評価値を指定した平手の合法手4件を作る",
  "戻り値": { "candidates": "評価値 0.0・-0.1・-0.5・-0.9 の候補" }
}
*/
std::vector<Candidate> make_candidates() {
    const auto legal = kadoka::shogi::generate_legal_moves(Position::startpos());
    return {{legal.at(0), 0.0}, {legal.at(1), -0.1}, {legal.at(2), -0.5}, {legal.at(3), -0.9}};
}

/*
{
  "責務": "run: 指定の設定と手数で抽選する",
  "引数": { "config": "設定", "ply": "手数" },
  "戻り値": { "decision": "抽選結果" }
}
*/
FamilyDecision run(const RandomFamilyConfig& config, const std::uint64_t ply = 0) {
    return sample_family(config, {5, 1, 0}, 3, ply, Position::startpos(), make_candidates());
}

/*
{
  "責務": "test_modes: 全方式の分布・付随値・seed再現性を確かめる"
}
*/
void test_modes() {
    for (int i = 0; i <= static_cast<int>(RandomMode::branch); ++i) {
        RandomFamilyConfig config;
        config.mode = static_cast<RandomMode>(i);
        const FamilyDecision a = run(config);
        const FamilyDecision b = run(config);
        const std::string name(mode_name(config.mode));
        require(a.selected.has_value() && a.selected_index == b.selected_index && a.sampled == b.sampled,
                name + " reproducible");
        const double total = std::accumulate(a.probabilities.begin(), a.probabilities.end(), 0.0);
        require(std::abs(total - 1.0) < 1e-9, name + " sums to 1");
        require(a.probabilities.at(a.selected_index) > 0.0, name + " selected has probability");
        require(config_from_map(config_to_map(config)).mode == config.mode, name + " schema round trip");
    }
    RandomFamilyConfig config;
    config.mode = RandomMode::softmax;
    config.temperature = 0.0;
    require(run(config).probabilities[0] == 1.0, "T=0 is greedy");
    config.mode = RandomMode::top_k;
    config.top_k = 2;
    require(run(config).probabilities == std::vector<double>({0.5, 0.5, 0.0, 0.0}), "top-k");
    config.mode = RandomMode::filtered_uniform;
    require(run(config).probabilities == std::vector<double>({0.5, 0.5, 0.0, 0.0}), "filtered");
    config.threshold = 0.0;
    require(run(config).probabilities[0] == 1.0, "least-bad fallback");
    config.mode = RandomMode::epsilon_greedy;
    config.epsilon = 0.4;
    require(std::abs(run(config).probabilities[0] - 0.7) < 1e-9, "epsilon");
    config.mode = RandomMode::rank;
    const auto rank = run(config).probabilities;
    require(rank[0] > rank[1] && rank[1] > rank[2] && rank[2] > rank[3], "rank order");
    config.mode = RandomMode::confidence;
    require(std::abs(run(config).probabilities[0] - 0.625) < 1e-9, "close gap raises randomness");
    config.mode = RandomMode::phase;
    require(run(config, 200).probabilities[0] == 1.0 && run(config, 0).probabilities[0] < 1.0, "phase");
    config.mode = RandomMode::search_budget;
    const auto budget = std::stoull(run(config).sampled.at("budget"));
    require(budget >= config.budget_min && budget <= config.budget_max, "budget range");
    config.mode = RandomMode::opening;
    config.temperature = 0.1;
    require(run(config, 100).probabilities[0] == 1.0 && run(config, 0).probabilities[1] > 0.0, "opening");
    config.mode = RandomMode::branch;
    const auto branch_ply = std::stoull(run(config).sampled.at("branch_ply"));
    require(run(config, branch_ply).probabilities[1] > 0.0 && run(config, branch_ply + 1).probabilities[0] == 1.0,
            "branch");
}

/*
{
  "責務": "test_config_rejects: 不正な設定の拒否を確かめる"
}
*/
void test_config_rejects() {
    auto map = config_to_map({});
    map["unknown"] = "1";
    bool rejected = false;
    try {
        (void)config_from_map(map);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "unknown key rejected");
}

/*
{
  "責務": "test_variants: 評価軸の違いと詰みの扱い、任意重みの拒否を確かめる"
}
*/
void test_variants() {
    /* 後手は金打ちの1手詰めを持つ。玉を逃げない手は king が1になる。 */
    const Position position = Position::from_sfen("4k4/9/9/9/9/9/4p4/9/4K3P b g 1");
    bool found_mate = false;
    for (const auto& move : kadoka::shogi::generate_legal_moves(position)) {
        const MoveFeatures features = compute_features(position, move);
        if (features.king >= 1.0) {
            found_mate = true;
            require(combined_badness(features, variant_weights(EvaluatorVariant::balanced)) == 1.0, "mate floor");
            require(combined_badness(features, variant_weights(EvaluatorVariant::material)) < 1.0,
                    "material ignores mate");
        }
    }
    require(found_mate, "mate-in-one must be detected");
    bool rejected = false;
    try {
        WeightedVariantEvaluator("bad", VariantWeights{});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    require(rejected, "zero weights rejected");
}

/*
{
  "責務": "test_population_and_comparison: 12個体の登録、比較、provenance、ablation を確かめる"
}
*/
void test_population_and_comparison() {
    kadoka::best::ParticipantRegistry registry;
    const auto configs = register_variant_population(registry, kadoka::best::compute_config_hash({{"m", "t"}}));
    require(configs.size() == 12 && registry.participants().size() == 12, "12 distinct participants");
    ComparisonOptions options;
    options.max_plies = 6;
    const std::vector<RandomFamilyConfig> pair = {configs[0], configs[5]};
    const auto first = run_comparison(pair, uniform_policy(), options);
    const auto second = run_comparison(pair, uniform_policy(), options);
    require(first.size() == 2 && first[0].games == 2 && first[0].positions == 12, "both sides played");
    require(first[0].records == second[0].records, "same seed group reproduces records");
    require(first[0].records.at(0).find("\"weight_vector\":\"1,0,0,0\"") != std::string::npos, "weight vector saved");
    require(first[0].records.at(0).find("\"teacher_label\":null") != std::string::npos, "label separated");
    require(!pareto_front(first).empty(), "pareto front");
    require(reports_json(first).find("\"unique_positions\"") != std::string::npos, "report json");
    const auto contributions =
        run_ablation(first, [](std::span<const std::string> records) { return static_cast<double>(records.size()); });
    require(contributions.size() == 2 && contributions[0].second == 6.0, "ablation leave-one-out");
}

} /* namespace */

/*
{
  "責務": "main: 全試験を実行する",
  "戻り値": { "code": "成功0、失敗1" }
}
*/
int main() {
    try {
        test_modes();
        test_config_rejects();
        test_variants();
        test_population_and_comparison();
    } catch (const std::exception& error) {
        std::cerr << "random_family_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "random_family_test passed\n";
    return 0;
}
