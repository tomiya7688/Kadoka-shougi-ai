#undef NDEBUG
#include "kadoka/m2cts/m2cts_runner.hpp"
#include "kadoka/movegen.hpp"

#include <cassert>
#include <chrono>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::m2cts;

namespace {

// {
//   責務: [expect_invalid: invalid_argument が投げられることを確かめる],
//   引数: [action: 試す処理]
// }
template <typename Action> void expect_invalid(Action&& action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
}

// {
//   責務: [make_positions: 初手からの手順で、局面ごとに別グループの学習局面を作る],
//   引数: [count: 局面数],
//   戻り値: [履歴つきの局面]
// }
std::vector<RouterLearningPosition> make_positions(std::uint64_t count) {
    std::vector<RouterLearningPosition> positions;
    std::vector<Position> history{Position::startpos()};
    for (std::uint64_t id = 0; id < count; ++id) {
        positions.push_back(RouterLearningPosition{id, id, history});
        const std::vector<Move> moves = generate_legal_moves(history.back());
        history.push_back(history.back().after_move(moves.at(id % moves.size())));
    }
    return positions;
}

// {
//   責務: [test_router_learning: 学習 runner の分割・再現・採否の規則・不正入力を確かめる]
// }
void test_router_learning() {
    const ExpertBundle bundle = make_default_bundle("bundle-v1");
    const std::vector<RouterLearningPosition> positions = make_positions(10);
    RouterLearningOptions options;
    options.counterfactual.budget_playouts = 8;
    options.counterfactual.reference_multiplier = 2;
    const RouterLearningReport report = run_router_learning(positions, bundle, options);
    assert(report.split.train.size() + report.split.select.size() + report.split.holdout.size() == 10);
    assert(!report.split.select.empty() && !report.split.holdout.empty());
    assert(report.adopted == (report.select_regret < report.select_baseline_regret));
    assert(report.select_regret >= 0.0 && report.holdout_regret >= 0.0);
    const RouterLearningReport again = run_router_learning(positions, bundle, options);
    assert(again.table.weights == report.table.weights && again.split.train == report.split.train);
    std::vector<RouterLearningPosition> broken = positions;
    broken[0].history.clear();
    expect_invalid([&] { (void)run_router_learning(broken, bundle, options); });
    expect_invalid([&] { (void)run_router_learning({}, bundle, options); });
}

// {
//   責務: [test_ablation: 固定ノード数と固定実時間の先後交換対局の集計と、不正入力を確かめる]
// }
void test_ablation() {
    const auto bundle = std::make_shared<const ExpertBundle>(make_default_bundle("bundle-v1"));
    AblationArm candidate{"phase", {}, bundle, std::make_shared<const FixedPhaseRouter>("bundle-v1")};
    AblationArm average{"uniform", {}, bundle, std::make_shared<const UniformRouter>("bundle-v1")};
    average.config.mode = SelectionMode::AllExperts;
    const std::vector<AblationArm> opponents{
        average, {"eldest", {}, bundle, std::make_shared<const SingleExpertRouter>(ExpertId::Eldest, "bundle-v1")}};
    const std::vector<AblationOpening> openings{{Position::startpos(), PhaseDomain::Opening}};

    AblationOptions options;
    options.limits.node_limit = 8;
    options.max_plies = 6;
    const std::vector<AblationResult> results = run_ablation(candidate, opponents, openings, options);
    assert(results.size() == 2 && results[0].label == "uniform" && results[1].label == "eldest");
    for (const AblationResult& result : results) {
        assert(result.tally.wins + result.tally.draws + result.tally.losses + result.unfinished == 2);
        assert(result.illegal_outputs == 0 && result.searches == 6 && result.nodes == 48);
        assert(result.usage.evaluated_nodes > 0 && result.max_memory_bytes > 0);
    }

    AblationOptions timed;
    timed.limits.time_limit = std::chrono::milliseconds(5);
    timed.max_plies = 2;
    assert(run_ablation(candidate, opponents, openings, timed)[0].searches == 2);

    expect_invalid([&] { (void)run_ablation(candidate, opponents, openings, AblationOptions{}); });
    expect_invalid([&] { (void)run_ablation(candidate, {}, openings, options); });
    AblationArm empty{"empty", {}, nullptr, nullptr};
    expect_invalid([&] { (void)run_ablation(empty, opponents, openings, options); });
}

} // namespace

int main() {
    test_router_learning();
    test_ablation();
    return 0;
}
