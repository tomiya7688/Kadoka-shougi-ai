#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/merry_slime/merry_slime_engine.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

using kadoka::alpha_beta::MaterialEvaluator;
using kadoka::merry_slime::ComponentScore;
using kadoka::merry_slime::DeterminismMode;
using kadoka::merry_slime::EvaluatorComponent;
using kadoka::merry_slime::MerrySlimeConfig;
using kadoka::merry_slime::MerrySlimeEngine;
using kadoka::merry_slime::MerrySlimeEvaluator;
using kadoka::merry_slime::RandomizerConfig;
using kadoka::merry_slime::RootCandidate;
using kadoka::merry_slime::ScoreComponent;
using kadoka::shogi::Position;
using kadoka::shogi::SearchLimits;

void expect(bool condition, const std::string& message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

// 固定の評価値を返すテスト用の評価成分（差し替えの検証に使う）
class FixedComponent final : public ScoreComponent {
  public:
    FixedComponent(std::optional<double> value, double scale_cp, double weight)
        : value_(value), scale_cp_(scale_cp), weight_(weight) {}

    [[nodiscard]] std::string name() const override {
        return "fixed";
    }

    [[nodiscard]] ComponentScore score(const Position&) const override {
        ComponentScore result;
        result.value_cp = value_;
        result.scale_cp = scale_cp_;
        result.weight = weight_;
        result.confidence = 1.0;
        return result;
    }

  private:
    std::optional<double> value_;
    double scale_cp_;
    double weight_;
};

std::vector<std::shared_ptr<const ScoreComponent>> material_only() {
    auto evaluator = std::make_shared<const MaterialEvaluator>();
    return {std::make_shared<EvaluatorComponent>("material", evaluator, 1000.0, 1.0, 1.0)};
}

// 成分の統合: 欠損は外し、全欠損は中立の 0 になる
void test_fusion_aggregates_components() {
    const Position start = Position::startpos();

    MerrySlimeEvaluator two(
        {std::make_shared<FixedComponent>(300.0, 1000.0, 1.0), std::make_shared<FixedComponent>(0.0, 1000.0, 1.0)},
        1000.0);
    expect(two.evaluate(start) == 150, "two equal-weight components should average to 150");

    MerrySlimeEvaluator with_missing({std::make_shared<FixedComponent>(300.0, 1000.0, 1.0),
                                      std::make_shared<FixedComponent>(std::nullopt, 1000.0, 1.0)},
                                     1000.0);
    expect(with_missing.evaluate(start) == 300, "missing component should be excluded from fusion");

    MerrySlimeEvaluator all_missing({std::make_shared<FixedComponent>(std::nullopt, 1000.0, 1.0)}, 1000.0);
    expect(all_missing.evaluate(start) == 0, "all-missing components should give neutral 0");

    MerrySlimeEvaluator zero_weight(
        {std::make_shared<FixedComponent>(300.0, 1000.0, 0.0), std::make_shared<FixedComponent>(-100.0, 1000.0, 1.0)},
        1000.0);
    expect(zero_weight.evaluate(start) == -100, "zero-weight component should not affect the result");
}

// 尺度の正規化と cp への換算
void test_scale_normalization() {
    const Position start = Position::startpos();
    MerrySlimeEvaluator scaled({std::make_shared<FixedComponent>(300.0, 600.0, 1.0)}, 1000.0);
    expect(scaled.evaluate(start) == 500, "value 300 with scale 600 should normalize to 0.5 then 500 cp");

    MerrySlimeEvaluator wide({std::make_shared<FixedComponent>(300.0, 1000.0, 1.0)}, 2000.0);
    expect(wide.evaluate(start) == 600, "output_scale_cp should convert the normalized value back to cp");
}

// 評価関数を包んだ成分は、その評価関数の値を返す
void test_evaluator_component_wraps_evaluator() {
    const Position start = Position::startpos();
    EvaluatorComponent component("material", std::make_shared<const MaterialEvaluator>(), 1000.0, 1.0, 1.0);
    const ComponentScore score = component.score(start);
    expect(score.value_cp.has_value(), "wrapped evaluator should give a value");
    expect(*score.value_cp == static_cast<double>(MaterialEvaluator{}.evaluate(start)),
           "wrapped evaluator should return the evaluator value");
    expect(component.name() == "material", "component name should be kept");
}

// 同等候補の選択: randomizer=0 は先頭の最善、明確な差では乱数が働かない、同じ種は同じ結果
void test_select_root_candidate() {
    const std::vector<RootCandidate> ties = {
        RootCandidate{kadoka::shogi::Move{}, 10},
        RootCandidate{kadoka::shogi::Move{}, 30},
        RootCandidate{kadoka::shogi::Move{}, 30},
    };
    expect(kadoka::merry_slime::select_root_candidate(ties, RandomizerConfig{}) == 1,
           "margin 0 should pick the first best candidate");

    const std::vector<RootCandidate> clear = {
        RootCandidate{kadoka::shogi::Move{}, 0},
        RootCandidate{kadoka::shogi::Move{}, 500},
        RootCandidate{kadoka::shogi::Move{}, 100},
    };
    for (std::uint64_t seed = 1; seed <= 32; ++seed) {
        expect(kadoka::merry_slime::select_root_candidate(clear, RandomizerConfig{50, seed}) == 1,
               "a clear score gap should leave randomizer inactive");
    }

    std::set<std::size_t> picked;
    for (std::uint64_t seed = 1; seed <= 64; ++seed) {
        const std::size_t first = kadoka::merry_slime::select_root_candidate(ties, RandomizerConfig{5, seed});
        const std::size_t again = kadoka::merry_slime::select_root_candidate(ties, RandomizerConfig{5, seed});
        expect(first == again, "same seed should give the same candidate");
        picked.insert(first);
    }
    expect(picked.size() >= 2, "different seeds should reach different equal candidates");

    bool threw = false;
    try {
        (void)kadoka::merry_slime::select_root_candidate({}, RandomizerConfig{});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "empty candidates should throw invalid_argument");
}

// 決定論: randomizer=0 の先頭の合法手と、同じ入力での再現性
void test_deterministic_mode_repeats() {
    const Position start = Position::startpos();
    MerrySlimeEngine engine(material_only(), MerrySlimeConfig{});
    const auto first = engine.search(start, SearchLimits{});
    const auto second = engine.search(start, SearchLimits{});
    expect(kadoka::shogi::move_to_usi(first.best_move) == kadoka::shogi::move_to_usi(second.best_move),
           "same input should give the same move");
    expect(first.score_cp == second.score_cp && first.nodes == second.nodes,
           "same input should give the same score and node count");
}

// 深さ1の startpos は全手が同点なので、randomizer=0 は合法手の先頭を返す
void test_zero_randomizer_picks_first_legal_on_tie() {
    const Position start = Position::startpos();
    MerrySlimeConfig config;
    config.default_depth = 1;
    MerrySlimeEngine engine(material_only(), config);
    const auto result = engine.search(start, SearchLimits{});
    const auto legal = kadoka::shogi::generate_legal_moves(start);
    expect(kadoka::shogi::move_to_usi(result.best_move) == kadoka::shogi::move_to_usi(legal.front()),
           "randomizer=0 should pick the first legal move on a tie");
}

// 固定seedの randomizer は同じ手を返し、種を変えると同点の手が変わる
void test_fixed_seed_randomizer() {
    const Position start = Position::startpos();
    std::set<std::string> moves;
    for (std::uint64_t seed = 1; seed <= 16; ++seed) {
        MerrySlimeConfig config;
        config.default_depth = 1;
        config.randomizer = RandomizerConfig{1, seed};
        MerrySlimeEngine engine(material_only(), config);
        const auto first = engine.search(start, SearchLimits{});
        const auto again = engine.search(start, SearchLimits{});
        expect(kadoka::shogi::move_to_usi(first.best_move) == kadoka::shogi::move_to_usi(again.best_move),
               "same seed should give the same move");
        moves.insert(kadoka::shogi::move_to_usi(first.best_move));
    }
    expect(moves.size() >= 2, "different seeds should give different moves among equal candidates");
}

// 探索の採点は既存の alpha_beta と同じ評価値になる（同じ評価関数・同じ深さ）
void test_matches_alpha_beta_score() {
    const Position start = Position::startpos();
    for (unsigned depth = 1; depth <= 2; ++depth) {
        MerrySlimeConfig config;
        config.default_depth = depth;
        MerrySlimeEngine engine(material_only(), config);
        const auto result = engine.search(start, SearchLimits{});

        const MaterialEvaluator material;
        kadoka::alpha_beta::AlphaBetaSearch search(material);
        kadoka::alpha_beta::SearchOptions options;
        options.max_depth = static_cast<int>(depth);
        const auto reference = search.search(start, options);
        expect(result.score_cp == reference.score, "merry_slime score should match alpha_beta at the same depth");
    }
}

// Strict は時間制限を拒否し、Logical は許す。Strict の randomizer は構築時に拒否する
void test_determinism_modes() {
    const Position start = Position::startpos();
    MerrySlimeConfig strict;
    strict.determinism = DeterminismMode::Strict;
    strict.default_depth = 1;
    MerrySlimeEngine engine(material_only(), strict);

    SearchLimits timed;
    timed.time_limit = std::chrono::milliseconds(1000);
    bool threw = false;
    try {
        (void)engine.search(start, timed);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "strict mode should reject time_limit");

    const auto result = engine.search(start, SearchLimits{});
    const auto legal = kadoka::shogi::generate_legal_moves(start);
    expect(!legal.empty() && !kadoka::shogi::move_to_usi(result.best_move).empty(),
           "strict mode should search without time_limit and return a move");

    MerrySlimeConfig strict_random = strict;
    strict_random.randomizer = RandomizerConfig{10, 1};
    threw = false;
    try {
        MerrySlimeEngine invalid(material_only(), strict_random);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    expect(threw, "strict mode should reject a non-zero randomizer margin");
}

// 不正な設定と不正な制限は invalid_argument
void test_invalid_inputs_throw() {
    const auto expect_throw = [](auto&& action, const std::string& message) {
        bool threw = false;
        try {
            action();
        } catch (const std::invalid_argument&) {
            threw = true;
        }
        expect(threw, message);
    };

    expect_throw([] { MerrySlimeEngine engine({}, MerrySlimeConfig{}); }, "empty components should throw");
    expect_throw([] { MerrySlimeEngine engine({nullptr}, MerrySlimeConfig{}); }, "null component should throw");
    expect_throw(
        [] {
            MerrySlimeConfig config;
            config.default_depth = 0;
            MerrySlimeEngine engine(material_only(), config);
        },
        "default_depth 0 should throw");
    expect_throw(
        [] {
            MerrySlimeConfig config;
            config.output_scale_cp = 0.0;
            MerrySlimeEngine engine(material_only(), config);
        },
        "output_scale_cp 0 should throw");
    expect_throw(
        [] {
            MerrySlimeConfig config;
            config.randomizer.margin_cp = -1;
            MerrySlimeEngine engine(material_only(), config);
        },
        "negative randomizer margin should throw");
    expect_throw(
        [] { EvaluatorComponent component("bad", std::make_shared<const MaterialEvaluator>(), 0.0, 1.0, 1.0); },
        "scale 0 should throw");
    expect_throw(
        [] { EvaluatorComponent component("bad", std::make_shared<const MaterialEvaluator>(), 1000.0, 1.0, 1.5); },
        "confidence above 1 should throw");

    MerrySlimeEngine engine(material_only(), MerrySlimeConfig{});
    SearchLimits zero_depth;
    zero_depth.depth_limit = 0;
    expect_throw([&] { (void)engine.search(Position::startpos(), zero_depth); }, "depth_limit 0 should throw");
    SearchLimits zero_nodes;
    zero_nodes.node_limit = 0;
    expect_throw([&] { (void)engine.search(Position::startpos(), zero_nodes); }, "node_limit 0 should throw");
}

// 時間上限に達しても、結果は合法手のどれかになる
void test_time_limit_returns_legal_move() {
    const Position start = Position::startpos();
    MerrySlimeConfig config;
    config.default_depth = 3;
    MerrySlimeEngine engine(material_only(), config);
    SearchLimits limits;
    limits.time_limit = std::chrono::milliseconds(1);
    const auto result = engine.search(start, limits);
    const auto legal = kadoka::shogi::generate_legal_moves(start);
    bool is_legal = false;
    for (const auto& move : legal) {
        if (kadoka::shogi::move_to_usi(move) == kadoka::shogi::move_to_usi(result.best_move)) {
            is_legal = true;
        }
    }
    expect(is_legal, "time-limited search should return a legal move");
    expect(engine.name() == "merry_slime", "engine name should be merry_slime");
}

} // namespace

int main() {
    try {
        test_fusion_aggregates_components();
        test_scale_normalization();
        test_evaluator_component_wraps_evaluator();
        test_select_root_candidate();
        test_deterministic_mode_repeats();
        test_zero_randomizer_picks_first_legal_on_tie();
        test_fixed_seed_randomizer();
        test_matches_alpha_beta_score();
        test_determinism_modes();
        test_invalid_inputs_throw();
        test_time_limit_returns_legal_move();
    } catch (const std::exception& error) {
        std::cerr << "merry_slime_engine_test failed: " << error.what() << '\n';
        return 1;
    }
    std::cout << "merry_slime_engine_test passed\n";
    return 0;
}
