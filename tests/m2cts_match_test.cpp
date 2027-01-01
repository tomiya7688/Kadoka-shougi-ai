#undef NDEBUG
#include "kadoka/m2cts/m2cts.hpp"
#include "kadoka/m2cts/m2cts_participant.hpp"
#include "kadoka/runtime/headless_match.hpp"

#include <cassert>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::shogi;
using namespace kadoka::shogi::m2cts;

namespace {

// {
//   責務: [expect_throws: 関数が例外を投げることを確かめる],
//   引数: [action: 試す処理]
// }
template <typename Action> void expect_throws(Action&& action) {
    bool rejected = false;
    try {
        action();
    } catch (const std::exception&) {
        rejected = true;
    }
    assert(rejected);
}

// {
//   責務: [short_limits: 同じ総予算の短い対局上限を作る],
//   引数: [playouts: 両者の評価回数],
//   戻り値: [両者同じnode上限・最大16手の上限]
// }
runtime::MatchLimits short_limits(std::uint64_t playouts) {
    runtime::MatchLimits limits;
    limits.black_search.node_limit = playouts;
    limits.white_search.node_limit = playouts;
    limits.max_plies = 16;
    return limits;
}

// {
//   責務: [make_engine: 指定のRouterと選択方式で探索するEngineを作る],
//   引数: [router: Router] [mode: 専門家の選択方式] [seed: 同点選択のseed],
//   戻り値: [Engine]
// }
std::unique_ptr<M2ctsEngine> make_engine(std::shared_ptr<const Router> router, SelectionMode mode, std::uint64_t seed) {
    M2ctsConfig config;
    config.mode = mode;
    config.seed = seed;
    return std::make_unique<M2ctsEngine>(config, std::make_shared<const ExpertBundle>(make_default_bundle("bundle-v1")),
                                         std::move(router));
}

// {
//   責務: [test_registry_registration: Registryへの登録・ID安定・設定変更でID変化・重複拒否を確かめる],
//   処理: [1: 登録と検索 2: 同じ設定は同じID 3: bundle版・Router版・選択方式で変化 4: 再登録を拒否]
// }
void test_registry_registration() {
    kadoka::best::ParticipantRegistry registry;
    const M2ctsConfig config;
    const kadoka::best::Participant registered =
        register_m2cts_participant(registry, config, "bundle-v1", "fixed-phase-v1");
    assert(registered.family == "ryumon_m2cts" && registered.id.value.rfind("sha256:", 0) == 0);
    assert(registry.find(registered.id) != nullptr);
    assert(kadoka::best::validate_participant(registered).empty());
    assert(make_m2cts_participant(config, "bundle-v1", "fixed-phase-v1").id == registered.id);
    assert(!(make_m2cts_participant(config, "bundle-v2", "fixed-phase-v1").id == registered.id));
    assert(!(make_m2cts_participant(config, "bundle-v1", "uniform-v1").id == registered.id));
    M2ctsConfig other = config;
    other.mode = SelectionMode::AdaptiveTopK;
    assert(!(make_m2cts_participant(other, "bundle-v1", "fixed-phase-v1").id == registered.id));
    expect_throws([&] { (void)register_m2cts_participant(registry, config, "bundle-v1", "fixed-phase-v1"); });
}

// {
//   責務: [test_color_swapped_games: 先後を入れ替えた固定条件の対局で、不正手が0で、結果が既知で、再現することを確かめる],
//   処理: [1: 固定位相とTop1単一専門家を先後交換で対局 2: 不正手0・手数>0 3: 同じ条件で結果が一致 4: 三者平均との対局も合法]
// }
void test_color_swapped_games() {
    const std::shared_ptr<const Router> phase = std::make_shared<const FixedPhaseRouter>("bundle-v1");
    const std::shared_ptr<const Router> eldest =
        std::make_shared<const SingleExpertRouter>(ExpertId::Eldest, "bundle-v1");
    const std::shared_ptr<const Router> uniform = std::make_shared<const UniformRouter>("bundle-v1");
    const runtime::MatchLimits limits = short_limits(12);
    for (int round = 0; round < 2; ++round) {
        for (int swap = 0; swap < 2; ++swap) {
            auto first = make_engine(phase, SelectionMode::Top1, 1);
            auto second = make_engine(round == 0 ? eldest : uniform,
                                      round == 0 ? SelectionMode::Top1 : SelectionMode::AllExperts, 2);
            M2ctsEngine& black = swap == 0 ? *first : *second;
            M2ctsEngine& white = swap == 0 ? *second : *first;
            const runtime::MatchResult played = runtime::run_headless_match(black, white, Position::startpos(), limits);
            assert(played.black_illegal_outputs == 0 && played.white_illegal_outputs == 0);
            assert(!played.accepted_moves.empty());
            // 同じ条件で再実行すると、同じ手順になる
            auto first_again = make_engine(phase, SelectionMode::Top1, 1);
            auto second_again = make_engine(round == 0 ? eldest : uniform,
                                            round == 0 ? SelectionMode::Top1 : SelectionMode::AllExperts, 2);
            M2ctsEngine& black_again = swap == 0 ? *first_again : *second_again;
            M2ctsEngine& white_again = swap == 0 ? *second_again : *first_again;
            const runtime::MatchResult replay =
                runtime::run_headless_match(black_again, white_again, Position::startpos(), limits);
            assert(replay.accepted_moves.size() == played.accepted_moves.size());
            assert(replay.outcome.result == played.outcome.result);
        }
    }
}

// {
//   責務: [test_equal_budget_ablation_axes: 同じ評価回数で固定位相・単一専門家・三者平均・適応top-kが同じ契約で探索でき、利用分布と費用が記録されることを確かめる],
//   処理: [1: 4種類のRouterと選択方式で探索 2: 評価回数が同じ 3: 利用集計・実時間・メモリが記録される]
// }
void test_equal_budget_ablation_axes() {
    const Position start = Position::startpos();
    const Position history[1] = {start};
    const ExpertBundle bundle = make_default_bundle("bundle-v1");
    SearchLimits limits;
    limits.node_limit = 40;
    const std::atomic<bool> cancel{false};
    const FixedPhaseRouter phase("bundle-v1");
    const SingleExpertRouter third(ExpertId::Third, "bundle-v1");
    const UniformRouter uniform("bundle-v1");
    struct Arm {
        const Router* router;
        SelectionMode mode;
    };
    const std::vector<Arm> arms{{&phase, SelectionMode::Top1},
                                {&third, SelectionMode::Top1},
                                {&uniform, SelectionMode::AllExperts},
                                {&uniform, SelectionMode::AdaptiveTopK}};
    for (const Arm& arm : arms) {
        M2ctsConfig config;
        config.mode = arm.mode;
        config.extra_cost_weight = 0.01;
        const M2ctsOutcome outcome =
            run_m2cts(start, std::span<const Position>(history, 1), limits, config, bundle, *arm.router, cancel);
        assert(outcome.result.nodes == 40 && outcome.stop == "node_limit");
        assert(outcome.usage.evaluated_nodes > 0 && outcome.elapsed_ms >= 0 && outcome.approx_memory_bytes > 0);
        double cost = 0.0;
        for (double value : outcome.usage.cost) {
            cost += value;
        }
        assert(cost > 0.0);
    }
}

} // namespace

int main() {
    test_registry_registration();
    test_color_swapped_games();
    test_equal_budget_ablation_axes();
    return 0;
}
