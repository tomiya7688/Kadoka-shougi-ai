#include "kadoka/ant_colony/evaluation.hpp"

#include "kadoka/ant_colony/food_encoding.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <cmath>
#include <map>
#include <stdexcept>
#include <unordered_set>

namespace kadoka::ant_colony {

namespace {

// 偏りの判定に使う倍率。一様な割合の何倍を超えたら偏りとみなすか。仮の値 (#324)
constexpr double kBiasFactor = 2.0;
// 一致率がこれ未満なら、符号化または seed への過剰適合とみなす。仮の値 (#324)
constexpr double kAgreementFloor = 0.6;
// 固定 tick の占有率がこれ未満なら収束していないとみなす。仮の値 (#324)
constexpr double kConvergenceFloor = 0.5;

// 責務: 勝者から対局の結果を返す
// 引数: winner は勝者（無ければ引き分け）
// 戻り値: 対局の結果
GameResult result_of(const std::optional<kadoka::shogi::Color>& winner) {
    if (!winner.has_value()) {
        return GameResult::Draw;
    }
    return *winner == kadoka::shogi::Color::Black ? GameResult::BlackWin : GameResult::WhiteWin;
}

} // namespace

GameOutcome play_game(const Genome& black, const Genome& white, const kadoka::shogi::Position& start,
                      const SelectionBudget& budget, std::size_t max_plies) {
    validate_genome(black);
    validate_genome(white);
    GameOutcome outcome;
    kadoka::shogi::Position position = start;
    for (std::size_t ply = 0; ply < max_plies; ++ply) {
        // 終局は局面だけで判定する。千日手は v1 では扱わない。
        const kadoka::shogi::TerminalPositionResult terminal = kadoka::shogi::adjudicate_terminal_position(position);
        if (terminal.status != kadoka::shogi::TerminalPositionStatus::Ongoing) {
            outcome.result = result_of(terminal.winner);
            outcome.plies = ply;
            outcome.end_reason =
                terminal.status == kadoka::shogi::TerminalPositionStatus::Checkmate ? "CHECKMATE" : "NO_LEGAL_MOVES";
            return outcome;
        }
        const Genome& genome = position.side_to_move() == kadoka::shogi::Color::Black ? black : white;
        // 手数ごとに seed を変え、同じ局面の繰り返しで同じ乱数列にならないようにする。
        SelectionBudget per_move = budget;
        per_move.seed = budget.seed * 1000003ULL + static_cast<std::uint64_t>(ply);
        const SelectionResult selected = select_move(position, genome, per_move, 0);
        outcome.total_ticks += selected.ticks_used;
        position = position.after_move(selected.move);
    }
    outcome.result = GameResult::Draw;
    outcome.plies = max_plies;
    outcome.end_reason = "MAX_PLIES";
    return outcome;
}

SeedRobustness measure_seed_robustness(const kadoka::shogi::Position& position, const Genome& genome,
                                       const SelectionBudget& budget, const std::vector<std::uint64_t>& seeds) {
    if (seeds.empty()) {
        throw std::invalid_argument("seed が1つもありません");
    }
    // 手の出現数を USI 順に数える。同数のときは USI 順で小さい方を最多とする。
    std::map<std::string, std::size_t> move_counts;
    std::vector<double> food_counts;
    food_counts.reserve(seeds.size());
    for (const std::uint64_t seed : seeds) {
        SelectionBudget per_seed = budget;
        per_seed.seed = seed;
        const SelectionResult result = select_move(position, genome, per_seed, 0);
        ++move_counts[result.move_usi];
        const double count = result.food_id < result.food_counts.size() ? result.food_counts[result.food_id] : 0.0;
        food_counts.push_back(count);
    }
    SeedRobustness robustness;
    std::size_t best = 0;
    for (const auto& [usi, count] : move_counts) {
        if (count > best) {
            best = count;
            robustness.mode_move = usi;
        }
    }
    robustness.agreement_rate = static_cast<double>(best) / static_cast<double>(seeds.size());
    robustness.count_variance = population_variance(food_counts);
    robustness.seeds = seeds.size();
    return robustness;
}

PermutationAudit audit_encoding_permutation(const kadoka::shogi::Position& position, const Genome& genome,
                                            const SelectionBudget& budget,
                                            const std::vector<std::uint64_t>& layout_seeds) {
    if (layout_seeds.empty()) {
        throw std::invalid_argument("配置の seed が1つもありません");
    }
    for (const std::uint64_t seed : layout_seeds) {
        if (seed == 0) {
            throw std::invalid_argument("配置の seed に 0（恒等配置）は使えません");
        }
    }

    // 基準は恒等配置（layout_seed = 0）の手とする。
    const SelectionResult baseline = select_move(position, genome, budget, 0);
    const std::size_t foods = build_food_mapping(position, 0, budget.spec).entries.size();

    PermutationAudit audit;
    audit.baseline_move = baseline.move_usi;
    audit.layouts = layout_seeds.size();
    audit.slot_counts.assign(foods, 0);
    std::size_t agree = 0;
    for (const std::uint64_t layout_seed : layout_seeds) {
        const SelectionResult result = select_move(position, genome, budget, layout_seed);
        if (result.move_usi == baseline.move_usi) {
            ++agree;
        }
        // 選ばれた手が、この配置で置かれていた格子位置を数える。
        const FoodMapping mapping = build_food_mapping(position, layout_seed, budget.spec);
        ++audit.slot_counts[mapping.entries[result.food_id].slot];
    }
    audit.agreement_rate = static_cast<double>(agree) / static_cast<double>(layout_seeds.size());
    const std::size_t top = *std::max_element(audit.slot_counts.begin(), audit.slot_counts.end());
    audit.max_slot_share = static_cast<double>(top) / static_cast<double>(layout_seeds.size());
    audit.uniform_share = 1.0 / static_cast<double>(foods);
    audit.bias_flagged = audit.max_slot_share > kBiasFactor * audit.uniform_share;
    return audit;
}

std::string_view to_string(FailureKind kind) noexcept {
    switch (kind) {
    case FailureKind::EncodingBias:
        return "ENCODING_BIAS";
    case FailureKind::WorldPositionOverfit:
        return "WORLD_POSITION_OVERFIT";
    case FailureKind::NoConvergence:
        return "NO_CONVERGENCE";
    case FailureKind::RandomSwarmCollapse:
        return "RANDOM_SWARM_COLLAPSE";
    case FailureKind::PrematureConvergence:
        return "PREMATURE_CONVERGENCE";
    case FailureKind::PheromoneLockIn:
        return "PHEROMONE_LOCK_IN";
    case FailureKind::GeneticCollapse:
        return "GENETIC_COLLAPSE";
    case FailureKind::LineageOverfit:
        return "LINEAGE_OVERFIT";
    case FailureKind::SeedOverfit:
        return "SEED_OVERFIT";
    case FailureKind::PhysicsInstability:
        return "PHYSICS_INSTABILITY";
    case FailureKind::ComputeTimeout:
        return "COMPUTE_TIMEOUT";
    case FailureKind::FoodMappingError:
        return "FOOD_MAPPING_ERROR";
    }
    return "UNKNOWN";
}

std::vector<FailureKind> classify_selection_failures(const SelectionResult& result, const SelectionBudget& budget,
                                                     const SeedRobustness* robustness, const PermutationAudit* audit,
                                                     bool physics_finite) {
    std::vector<FailureKind> kinds;
    const auto add = [&kinds](FailureKind kind) {
        if (std::find(kinds.begin(), kinds.end(), kind) == kinds.end()) {
            kinds.push_back(kind);
        }
    };
    if (!physics_finite) {
        add(FailureKind::PhysicsInstability);
    }
    if (result.stop_reason == StopReason::Deadline) {
        add(FailureKind::ComputeTimeout);
    }
    const bool physical =
        result.stop_reason != StopReason::SingleLegalMove && result.stop_reason != StopReason::ControlRandom;
    if (physical) {
        const bool any_food =
            std::any_of(result.food_counts.begin(), result.food_counts.end(), [](double value) { return value > 0.0; });
        if (!any_food) {
            add(FailureKind::RandomSwarmCollapse);
        }
        if (result.stop_reason == StopReason::FixedTicks && result.leader_share < kConvergenceFloor) {
            add(FailureKind::NoConvergence);
        }
        if (result.stop_reason == StopReason::Converged && result.ticks_used < budget.min_ticks) {
            add(FailureKind::PrematureConvergence);
        }
    }
    if (robustness != nullptr && robustness->agreement_rate < kAgreementFloor) {
        add(FailureKind::SeedOverfit);
    }
    if (audit != nullptr) {
        if (audit->agreement_rate < kAgreementFloor) {
            add(FailureKind::EncodingBias);
        }
        if (audit->bias_flagged) {
            add(FailureKind::WorldPositionOverfit);
        }
    }
    return kinds;
}

std::vector<FailureKind> classify_population_failures(const std::vector<Colony>& colonies) {
    std::vector<FailureKind> kinds;
    if (colonies.size() < 2) {
        return kinds;
    }
    std::unordered_set<std::string> hashes;
    for (const Colony& colony : colonies) {
        hashes.insert(genome_hash(colony.genome));
    }
    if (hashes.size() <= 1) {
        kinds.push_back(FailureKind::GeneticCollapse);
    }
    return kinds;
}

double population_variance(const std::vector<double>& values) {
    if (values.empty()) {
        return 0.0;
    }
    double mean = 0.0;
    for (const double value : values) {
        mean += value;
    }
    mean /= static_cast<double>(values.size());
    double variance = 0.0;
    for (const double value : values) {
        variance += (value - mean) * (value - mean);
    }
    return variance / static_cast<double>(values.size());
}

} // namespace kadoka::ant_colony
