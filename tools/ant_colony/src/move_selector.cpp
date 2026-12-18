#include "kadoka/ant_colony/move_selector.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <chrono>
#include <stdexcept>

namespace kadoka::ant_colony {

namespace {

// 同点解消の乱数を、アリの乱数と分けるための定数。 (#324)
constexpr std::uint64_t kTieBreakSalt = 0x5eedc0de5eedc0deULL;

// 責務: 遺伝子の decision_threshold から収束の占有率の閾値を求める
// 引数: genome は巣の遺伝子
// 戻り値: 0.5 以上 1.0 以下の閾値
double convergence_threshold(const Genome& genome) {
    return 0.5 + 0.5 * genome.values[gene::kDecisionThreshold];
}

// 責務: 合法手が1つだけのときの結果を作る
// 引数: entry は唯一の餌
// 戻り値: 物理を動かさずに選んだ結果
SelectionResult single_move_result(const FoodEntry& entry) {
    SelectionResult result;
    result.move = entry.move;
    result.move_usi = entry.move_usi;
    result.food_id = entry.food_id;
    result.food_counts = {0.0};
    result.leader_share = 0.0;
    result.ticks_used = 0;
    result.stop_reason = StopReason::SingleLegalMove;
    result.tie_resolved = false;
    result.unassigned_ants = 0;
    return result;
}

// 責務: 世界を固定 tick・収束・壁時計・取消の順に進め、窓の平均で着手を選ぶ
// 引数: world は進める世界, mapping は餌と合法手の対応, genome は巣の遺伝子, budget は予算
// 戻り値: 選ばれた手と trace
// 副作用: world の tick と窓の記録を進める
SelectionResult run_world(AntWorld& world, const FoodMapping& mapping, const Genome& genome,
                          const SelectionBudget& budget) {
    const std::size_t start = world.tick();
    const double threshold = convergence_threshold(genome);
    // 収束は窓が埋まってから確かめる。
    const std::size_t earliest_stop = std::max(budget.min_ticks, world.window());
    const auto started = std::chrono::steady_clock::now();

    StopReason reason = StopReason::FixedTicks;
    for (;;) {
        const std::size_t used = world.tick() - start;
        if (budget.cancelled && budget.cancelled()) {
            reason = StopReason::Cancelled;
            break;
        }
        if (budget.max_wall_ms > 0.0) {
            const std::chrono::duration<double, std::milli> elapsed = std::chrono::steady_clock::now() - started;
            if (elapsed.count() >= budget.max_wall_ms) {
                reason = StopReason::Deadline;
                break;
            }
        }
        if (used >= budget.max_ticks) {
            reason = StopReason::FixedTicks;
            break;
        }
        if (budget.allow_early_stop && used > 0 && used >= earliest_stop && used % budget.check_interval == 0) {
            const double share = world.leader_share();
            if (share > 0.0 && share >= threshold) {
                reason = StopReason::Converged;
                break;
            }
        }
        world.step();
    }

    const std::vector<double> counts = world.window_mean_counts();
    bool resolved = false;
    const std::size_t food_id = choose_food(counts, budget.tie_break, budget.seed, resolved);

    std::size_t assigned = 0;
    for (const std::size_t value : world.instantaneous_counts()) {
        assigned += value;
    }

    const FoodEntry& entry = mapping.entries[food_id];
    SelectionResult result;
    result.move = entry.move;
    result.move_usi = entry.move_usi;
    result.food_id = food_id;
    result.food_counts = counts;
    result.leader_share = world.leader_share();
    result.ticks_used = world.tick() - start;
    result.stop_reason = reason;
    result.tie_resolved = resolved;
    result.unassigned_ants = world.ants().size() - assigned;
    return result;
}

} // namespace

std::string_view to_string(StopReason reason) noexcept {
    switch (reason) {
    case StopReason::FixedTicks:
        return "FIXED_TICKS";
    case StopReason::Converged:
        return "CONVERGED";
    case StopReason::Deadline:
        return "DEADLINE";
    case StopReason::Cancelled:
        return "CANCELLED";
    case StopReason::SingleLegalMove:
        return "SINGLE_LEGAL_MOVE";
    case StopReason::ControlRandom:
        return "CONTROL_RANDOM";
    }
    return "UNKNOWN";
}

std::size_t choose_food(const std::vector<double>& counts, TieBreak tie, std::uint64_t seed, bool& tie_resolved) {
    if (counts.empty()) {
        throw std::invalid_argument("餌が1つもありません");
    }
    // 最大値に等しい餌をすべて集める。浮動小数の同点は厳密な一致で判定する。
    const double best = *std::max_element(counts.begin(), counts.end());
    std::vector<std::size_t> ties;
    for (std::size_t i = 0; i < counts.size(); ++i) {
        if (counts[i] == best) {
            ties.push_back(i);
        }
    }
    tie_resolved = ties.size() > 1;
    if (tie == TieBreak::LowestFoodId) {
        return ties.front();
    }
    DeterministicRng rng(seed ^ kTieBreakSalt);
    return ties[static_cast<std::size_t>(rng.next_u64() % ties.size())];
}

SelectionResult select_move(const kadoka::shogi::Position& position, const Genome& genome,
                            const SelectionBudget& budget, std::uint64_t layout_seed) {
    if (budget.check_interval == 0) {
        throw std::invalid_argument("check_interval は1以上が必要です");
    }
    validate_genome(genome);
    const FoodMapping mapping = build_food_mapping(position, layout_seed, budget.spec);
    if (!mapping.is_bijection()) {
        throw std::runtime_error("FOOD_MAPPING_ERROR: 餌と合法手が1対1ではありません");
    }
    if (mapping.entries.size() == 1) {
        return single_move_result(mapping.entries.front());
    }
    AntWorld world(budget.spec, mapping.sites(), {}, to_behavior(genome), budget.seed, budget.count_window);
    return run_world(world, mapping, genome, budget);
}

SelectionResult select_move_persistent(const kadoka::shogi::Position& position, const Genome& genome,
                                       const SelectionBudget& budget, WorldCarry& carry, std::uint64_t layout_seed) {
    if (budget.check_interval == 0) {
        throw std::invalid_argument("check_interval は1以上が必要です");
    }
    validate_genome(genome);
    const FoodMapping mapping = build_food_mapping(position, layout_seed, budget.spec);
    if (!mapping.is_bijection()) {
        throw std::runtime_error("FOOD_MAPPING_ERROR: 餌と合法手が1対1ではありません");
    }
    if (mapping.entries.size() == 1) {
        return single_move_result(mapping.entries.front());
    }

    // 署名は餌の対応と遺伝子の両方から作る。どちらかが変われば世界を作り直す。
    const std::uint64_t genome_part = std::hash<std::string>{}(genome_hash(genome));
    const std::uint64_t signature = mapping.signature() ^ (genome_part * 0x100000001b3ULL);
    if (!carry.world.has_value() || carry.food_signature != signature) {
        carry.remapped = carry.world.has_value();
        carry.world.emplace(budget.spec, mapping.sites(), std::vector<Obstacle>{}, to_behavior(genome), budget.seed,
                            budget.count_window);
        carry.food_signature = signature;
    } else {
        carry.remapped = false;
    }
    return run_world(*carry.world, mapping, genome, budget);
}

SelectionBudget pure_baseline_budget(std::uint64_t seed) {
    SelectionBudget budget;
    budget.allow_early_stop = false;
    budget.count_window = 1;
    budget.tie_break = TieBreak::LowestFoodId;
    budget.seed = seed;
    return budget;
}

SelectionResult select_uniform_control(const kadoka::shogi::Position& position, std::uint64_t seed) {
    const FoodMapping mapping = build_food_mapping(position, 0);
    DeterministicRng rng(seed);
    const auto index = static_cast<std::size_t>(rng.next_u64() % mapping.entries.size());
    const FoodEntry& entry = mapping.entries[index];
    SelectionResult result;
    result.move = entry.move;
    result.move_usi = entry.move_usi;
    result.food_id = entry.food_id;
    result.stop_reason = StopReason::ControlRandom;
    return result;
}

} // namespace kadoka::ant_colony
