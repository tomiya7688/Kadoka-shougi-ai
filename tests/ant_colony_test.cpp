#undef NDEBUG
#include "kadoka/ant_colony/ant_world.hpp"
#include "kadoka/ant_colony/colony.hpp"
#include "kadoka/ant_colony/evaluation.hpp"
#include "kadoka/ant_colony/food_encoding.hpp"
#include "kadoka/ant_colony/genome.hpp"
#include "kadoka/ant_colony/move_selector.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

using namespace kadoka::ant_colony;
namespace shogi = kadoka::shogi;

namespace {

// 責務: 小さい予算の既定値を作る（テストを速く保つため）
SelectionBudget small_budget(std::uint64_t seed) {
    SelectionBudget budget;
    budget.max_ticks = 40;
    budget.min_ticks = 10;
    budget.check_interval = 5;
    budget.count_window = 5;
    budget.seed = seed;
    return budget;
}

// 責務: アリ16匹の遺伝子を作る
Genome small_genome() {
    Genome genome = default_genome();
    genome.values[gene::kAntCount] = 16.0;
    return genome;
}

// 責務: 合法手の USI 文字列の集合を返す
std::set<std::string> legal_usis(const shogi::Position& position) {
    std::set<std::string> usis;
    for (const shogi::Move& move : shogi::generate_legal_moves(position)) {
        usis.insert(shogi::move_to_usi(move));
    }
    return usis;
}

// 責務: 合計が一致するかを確かめる用の、テスト用の FoodSite 列を作る
std::vector<FoodSite> line_of_foods(std::size_t count) {
    std::vector<FoodSite> foods;
    for (std::size_t i = 0; i < count; ++i) {
        FoodSite food;
        food.food_id = i;
        food.position = Vec2{0.1 + 0.8 * static_cast<double>(i) / static_cast<double>(count), 0.5};
        food.radius = 0.05;
        foods.push_back(food);
    }
    return foods;
}

void test_rng_is_deterministic() {
    DeterministicRng a(42);
    DeterministicRng b(42);
    DeterministicRng c(43);
    bool differs = false;
    for (int i = 0; i < 100; ++i) {
        const double x = a.next_unit();
        assert(x == b.next_unit());
        assert(x >= 0.0 && x < 1.0);
        if (x != c.next_unit()) {
            differs = true;
        }
    }
    assert(differs);
}

void test_genome_schema_and_hash() {
    const Genome genome = default_genome();
    validate_genome(genome);
    const std::string hash = genome_hash(genome);
    assert(hash.size() == 16);
    assert(hash == genome_hash(genome));
    Genome changed = genome;
    changed.values[gene::kSpeed] += 0.001;
    assert(hash != genome_hash(changed));

    Genome bad = genome;
    bad.values[gene::kInertia] = 1.0; // 範囲は 0.99 まで
    bool rejected = false;
    try {
        validate_genome(bad);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);

    DeterministicRng rng(7);
    for (int i = 0; i < 50; ++i) {
        const Genome mutated = mutate_genome(genome, rng, 1.0, 0.5);
        validate_genome(mutated);
        assert(mutated.values[gene::kAntCount] == std::floor(mutated.values[gene::kAntCount]));
        const Genome child = crossover_genomes(genome, mutated, rng);
        validate_genome(child);
    }
    // 突然変異の確率 0 は遺伝子を変えない。
    DeterministicRng none(9);
    assert(genome_hash(mutate_genome(genome, none, 0.0, 0.5)) == hash);
}

void test_food_mapping_is_bijection() {
    const shogi::Position start = shogi::Position::startpos();
    const FoodMapping mapping = build_food_mapping(start, 0);
    assert(mapping.entries.size() == shogi::generate_legal_moves(start).size());
    assert(mapping.is_bijection());
    const std::set<std::string> usis = legal_usis(start);
    std::set<std::string> mapped;
    for (const FoodEntry& entry : mapping.entries) {
        mapped.insert(entry.move_usi);
    }
    assert(mapped == usis);

    // 順列の seed を変えても、餌と手の対応は保たれる。配置（slot）だけが変わる。
    const FoodMapping shuffled = build_food_mapping(start, 12345);
    assert(shuffled.is_bijection());
    bool slot_changed = false;
    for (std::size_t i = 0; i < mapping.entries.size(); ++i) {
        assert(mapping.entries[i].move_usi == shuffled.entries[i].move_usi);
        if (mapping.entries[i].slot != shuffled.entries[i].slot) {
            slot_changed = true;
        }
    }
    assert(slot_changed);
    assert(shuffled.signature() != mapping.signature());
    assert(mapping.move_of(0).to.valid());
    bool out_of_range = false;
    try {
        (void)mapping.move_of(mapping.entries.size());
    } catch (const std::out_of_range&) {
        out_of_range = true;
    }
    assert(out_of_range);
}

void test_move_features_follow_side_to_move() {
    const shogi::Position start = shogi::Position::startpos();
    const shogi::Move push{shogi::Square{7, 7}, shogi::Square{7, 6}, shogi::PieceType::None, false};
    const auto features = encode_move_features(start, push);
    assert(features[0] == 0.0);                         // 捕獲なし
    assert(features[1] == 0.0);                         // 成りなし
    assert(features[2] == 0.0);                         // 駒打ちなし
    assert(std::abs(features[3] - 1.0 / 14.0) < 1e-12); // 歩

    // 駒打ちの特徴は駒打ちのフラグを立てる。
    const shogi::Move drop{std::nullopt, shogi::Square{5, 5}, shogi::PieceType::Pawn, false};
    assert(encode_move_features(start, drop)[2] == 1.0);
}

void test_world_is_deterministic_and_stays_in_arena() {
    const auto foods = line_of_foods(9);
    const std::vector<Obstacle> obstacles{Obstacle{Vec2{0.5, 0.2}, 0.1}};
    AntBehavior behavior = to_behavior(small_genome());
    AntWorld a(WorldSpec{}, foods, obstacles, behavior, 77, 4);
    AntWorld b(WorldSpec{}, foods, obstacles, behavior, 77, 4);
    a.run(60);
    b.run(60);
    assert(a.all_finite());
    assert(a.tick() == 60);
    assert(a.instantaneous_counts() == b.instantaneous_counts());
    std::size_t counted = 0;
    for (const std::size_t value : a.instantaneous_counts()) {
        counted += value;
    }
    // 各アリは最大1つの餌に数えるので、合計はアリ数を超えない。
    assert(counted <= a.ants().size());
    for (std::size_t i = 0; i < a.ants().size(); ++i) {
        const AntState& ant = a.ants()[i];
        assert(ant.position.x >= 0.0 && ant.position.x <= 1.0);
        assert(ant.position.y >= 0.0 && ant.position.y <= 1.0);
        assert(ant.position.x == b.ants()[i].position.x);
        assert(ant.position.y == b.ants()[i].position.y);
        // 障害物の内側へ入らない。
        const double dist = std::hypot(ant.position.x - 0.5, ant.position.y - 0.2);
        assert(dist >= 0.1 - 1e-9);
    }
    assert(a.leader_share() >= 0.0 && a.leader_share() <= 1.0);
}

void test_select_move_is_legal_and_deterministic() {
    const shogi::Position start = shogi::Position::startpos();
    const Genome genome = small_genome();
    const SelectionResult first = select_move(start, genome, small_budget(5));
    const SelectionResult second = select_move(start, genome, small_budget(5));
    assert(first.move_usi == second.move_usi);
    assert(first.food_counts == second.food_counts);
    assert(first.ticks_used == second.ticks_used);
    assert(legal_usis(start).count(first.move_usi) == 1);
    assert(first.food_counts.size() == shogi::generate_legal_moves(start).size());
    assert(first.stop_reason == StopReason::FixedTicks || first.stop_reason == StopReason::Converged);
    assert(first.ticks_used <= 40);
}

void test_fixed_ticks_and_cancel() {
    const shogi::Position start = shogi::Position::startpos();
    SelectionBudget budget = small_budget(3);
    budget.allow_early_stop = false;
    const SelectionResult fixed = select_move(start, small_genome(), budget);
    assert(fixed.stop_reason == StopReason::FixedTicks);
    assert(fixed.ticks_used == 40);

    SelectionBudget cancelled = small_budget(3);
    cancelled.cancelled = [] { return true; };
    const SelectionResult result = select_move(start, small_genome(), cancelled);
    assert(result.stop_reason == StopReason::Cancelled);
    assert(result.ticks_used == 0);
    assert(to_string(result.stop_reason) == "CANCELLED");
}

void test_tie_break_rules() {
    bool tied = false;
    assert(choose_food({1.0, 3.0, 3.0, 0.0}, TieBreak::LowestFoodId, 1, tied) == 1);
    assert(tied);
    // 同点の seed 乱数は、同点の集合の中から選ぶ。
    const std::vector<double> counts{2.0, 2.0, 2.0};
    const std::size_t seeded = choose_food(counts, TieBreak::Seeded, 99, tied);
    assert(seeded < 3);
    assert(choose_food(counts, TieBreak::Seeded, 99, tied) == seeded);
    // 反転した fixture では、唯一の最大値の位置も反転する。
    bool unique = true;
    assert(choose_food({0.0, 5.0, 1.0}, TieBreak::LowestFoodId, 0, unique) == 1);
    assert(!unique);
    assert(choose_food({1.0, 5.0, 0.0}, TieBreak::LowestFoodId, 0, unique) == 1);
    assert(choose_food({1.0, 0.0, 5.0}, TieBreak::LowestFoodId, 0, unique) == 2);
}

void test_fitness_is_order_invariant() {
    FitnessConfig config;
    const double a = colony_fitness({1.0, 0.0, 0.5}, {0.2, 0.4, 0.6}, config);
    const double b = colony_fitness({0.5, 0.0, 1.0}, {0.6, 0.4, 0.2}, config);
    assert(std::abs(a - b) < 1e-12);
    bool rejected = false;
    try {
        (void)colony_fitness({1.5}, {0.1}, config);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
}

void test_evolution_and_lineage() {
    EvolutionConfig config;
    config.population = 6;
    config.elites = 2;
    std::vector<Colony> gen0 = initial_population(config, 11);
    assert(gen0.size() == 6);
    for (std::size_t i = 0; i < gen0.size(); ++i) {
        gen0[i].fitness = static_cast<double>(i); // 後の巣ほど強い
    }
    const std::vector<Colony> gen1 = next_generation(gen0, config, 22);
    assert(gen1.size() == 6);
    for (const Colony& child : gen1) {
        assert(child.generation == 1);
        assert(!child.parent_ids.empty());
    }
    // エリートは上位2つの遺伝子を写す。
    assert(genome_hash(gen1[0].genome) == genome_hash(gen0[5].genome));
    assert(genome_hash(gen1[1].genome) == genome_hash(gen0[4].genome));
    std::vector<Colony> all = gen0;
    all.insert(all.end(), gen1.begin(), gen1.end());
    validate_lineage(all);

    // 同じ seed なら同じ次世代になる。
    const std::vector<Colony> again = next_generation(gen0, config, 22);
    for (std::size_t i = 0; i < gen1.size(); ++i) {
        assert(genome_hash(gen1[i].genome) == genome_hash(again[i].genome));
    }

    // 親が存在しない、または世代が逆転した系統は拒否する。
    std::vector<Colony> broken = gen1;
    broken[0].parent_ids = {"missing"};
    bool rejected = false;
    try {
        validate_lineage(broken);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
}

void test_next_generation_rejects_too_many_elites() {
    EvolutionConfig config;
    config.population = 4;
    config.elites = 3;
    std::vector<Colony> one = initial_population(config, 1);
    one.resize(1);
    bool rejected = false;
    try {
        (void)next_generation(one, config, 2);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
}

void test_hall_of_fame() {
    HallOfFame hall(2);
    for (int i = 0; i < 4; ++i) {
        Colony colony;
        colony.colony_id = "c" + std::to_string(i);
        colony.fitness = static_cast<double>(i);
        colony.genome = default_genome();
        hall.offer(colony);
        hall.offer(colony); // 同じ巣は二重に入らない
    }
    assert(hall.entries().size() == 2);
    assert(hall.entries()[0].colony_id == "c3");
    assert(hall.entries()[1].colony_id == "c2");
    assert(hall.challenge(default_genome(), [](const Genome&, const Genome&) { return 0.7; }));
    assert(!hall.challenge(default_genome(), [](const Genome&, const Genome&) { return 0.2; }));
}

void test_snapshot_round_trip_and_tamper_detection() {
    Colony colony;
    colony.colony_id = "g0001-0002";
    colony.generation = 1;
    colony.parent_ids = {"g0000-0000", "g0000-0001"};
    colony.lineage_id = "lineage-g0000-0000";
    colony.genome = small_genome();
    colony.fitness = 0.125;
    const GenerationSnapshot snapshot = make_snapshot(colony, 6, {"opponent-a"}, {1, 2, 3});
    const std::string text = serialize_snapshot(snapshot);
    const GenerationSnapshot loaded = parse_snapshot(text);
    assert(loaded.colony_id == colony.colony_id);
    assert(loaded.parent_ids == colony.parent_ids);
    assert(loaded.ant_count == 16);
    assert(loaded.seed_set == (std::vector<std::uint64_t>{1, 2, 3}));
    assert(loaded.fitness == 0.125);
    assert(genome_hash(loaded.genome) == genome_hash(colony.genome));

    // 遺伝子を書き換えると、ハッシュの照合で拒否する。
    std::string tampered = text;
    const std::size_t genome_line = tampered.rfind("genome\t");
    tampered.replace(genome_line + 7, 1, "9");
    bool rejected = false;
    try {
        (void)parse_snapshot(tampered);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);

    // 未対応の版は拒否する。
    std::string wrong_version = text;
    wrong_version.replace(wrong_version.find("\t1\n"), 3, "\t2\n");
    rejected = false;
    try {
        (void)parse_snapshot(wrong_version);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
}

void test_play_game_stops_at_ply_limit() {
    const Genome genome = small_genome();
    const GameOutcome outcome = play_game(genome, genome, shogi::Position::startpos(), small_budget(8), 4);
    assert(outcome.plies == 4);
    assert(outcome.result == GameResult::Draw);
    assert(outcome.end_reason == "MAX_PLIES");
    assert(outcome.total_ticks > 0);
}

void test_seed_robustness_and_permutation_audit() {
    const shogi::Position start = shogi::Position::startpos();
    const Genome genome = small_genome();
    const SeedRobustness robustness = measure_seed_robustness(start, genome, small_budget(0), {1, 2, 3});
    assert(robustness.seeds == 3);
    assert(robustness.agreement_rate > 0.0 && robustness.agreement_rate <= 1.0);
    assert(robustness.count_variance >= 0.0);

    const PermutationAudit audit = audit_encoding_permutation(start, genome, small_budget(0), {11, 12, 13});
    assert(audit.layouts == 3);
    std::size_t total = 0;
    for (const std::size_t count : audit.slot_counts) {
        total += count;
    }
    assert(total == 3);
    assert(audit.slot_counts.size() == shogi::generate_legal_moves(start).size());
    assert(audit.agreement_rate >= 0.0 && audit.agreement_rate <= 1.0);

    bool rejected = false;
    try {
        (void)audit_encoding_permutation(start, genome, small_budget(0), {0});
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    assert(rejected);
}

void test_failure_classification() {
    SelectionResult result;
    result.stop_reason = StopReason::Deadline;
    result.food_counts = {0.0, 0.0};
    SelectionBudget budget = small_budget(1);
    const auto kinds = classify_selection_failures(result, budget, nullptr, nullptr, false);
    assert(std::find(kinds.begin(), kinds.end(), FailureKind::ComputeTimeout) != kinds.end());
    assert(std::find(kinds.begin(), kinds.end(), FailureKind::PhysicsInstability) != kinds.end());
    assert(std::find(kinds.begin(), kinds.end(), FailureKind::RandomSwarmCollapse) != kinds.end());

    SelectionResult fixed;
    fixed.stop_reason = StopReason::FixedTicks;
    fixed.food_counts = {3.0, 1.0};
    fixed.leader_share = 0.3;
    const auto none = classify_selection_failures(fixed, budget, nullptr, nullptr, true);
    assert(std::find(none.begin(), none.end(), FailureKind::NoConvergence) != none.end());
    assert(std::find(none.begin(), none.end(), FailureKind::PhysicsInstability) == none.end());

    std::vector<Colony> same(3);
    for (Colony& colony : same) {
        colony.genome = default_genome();
    }
    const auto collapse = classify_population_failures(same);
    assert(collapse.size() == 1 && collapse[0] == FailureKind::GeneticCollapse);
    assert(to_string(FailureKind::WorldPositionOverfit) == "WORLD_POSITION_OVERFIT");
}

void test_pure_baseline_budget() {
    const SelectionBudget budget = pure_baseline_budget(21);
    assert(!budget.allow_early_stop);
    assert(budget.count_window == 1);
    assert(budget.tie_break == TieBreak::LowestFoodId);
    assert(budget.seed == 21);
    assert(kPureMoveSelectionVariant == "pure_ant_colony_move_selection_v1");
    assert(kPureEvolutionaryVariant == "pure_evolutionary_swarm_game_ai_v1");
}

void test_uniform_control_and_persistent_carry() {
    const shogi::Position start = shogi::Position::startpos();
    const SelectionResult control = select_uniform_control(start, 4);
    assert(control.stop_reason == StopReason::ControlRandom);
    assert(legal_usis(start).count(control.move_usi) == 1);

    const Genome genome = small_genome();
    WorldCarry carry;
    const SelectionResult first = select_move_persistent(start, genome, small_budget(2), carry);
    assert(!carry.remapped);
    const std::size_t tick_after_first = carry.world->tick();
    assert(tick_after_first == first.ticks_used);

    // 同じ餌の対応なら世界を引き継ぐ。tick は続きから進む。
    const SelectionResult second = select_move_persistent(start, genome, small_budget(2), carry);
    assert(!carry.remapped);
    assert(carry.world->tick() == tick_after_first + second.ticks_used);

    // 遺伝子が変わると署名が変わり、世界を作り直す。
    Genome other = genome;
    other.values[gene::kSpeed] = 0.02;
    (void)select_move_persistent(start, other, small_budget(2), carry);
    assert(carry.remapped);
}

} // namespace

int main() {
    test_rng_is_deterministic();
    test_genome_schema_and_hash();
    test_food_mapping_is_bijection();
    test_move_features_follow_side_to_move();
    test_world_is_deterministic_and_stays_in_arena();
    test_select_move_is_legal_and_deterministic();
    test_fixed_ticks_and_cancel();
    test_tie_break_rules();
    test_fitness_is_order_invariant();
    test_evolution_and_lineage();
    test_hall_of_fame();
    test_next_generation_rejects_too_many_elites();
    test_snapshot_round_trip_and_tamper_detection();
    test_play_game_stops_at_ply_limit();
    test_seed_robustness_and_permutation_audit();
    test_failure_classification();
    test_uniform_control_and_persistent_carry();
    test_pure_baseline_budget();
    return 0;
}
