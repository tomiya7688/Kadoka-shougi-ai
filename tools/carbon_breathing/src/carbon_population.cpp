#include "kadoka/carbon/carbon_population.hpp"

#include "kadoka/alpha_beta/alpha_beta_search.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <cstdlib>

namespace kadoka::carbon {

namespace {

// {
//   責務: [king_of: 指定側の玉の升を返す（無ければ空）]
// }
std::optional<shogi::Square> king_of(const shogi::Position& position, shogi::Color side) {
    const BondGraph graph = build_bond_graph(position, side);
    if (!graph.king_present) {
        return std::nullopt;
    }
    return graph.nodes.front().square;
}

// {
//   責務: [same_move: 2つの手が一致するかを返す]
// }
bool same_move(const shogi::Move& a, const shogi::Move& b) {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

// {
//   責務: [mates: 手を指すと相手が詰むかを返す]
// }
bool mates(const shogi::Position& position, const shogi::Move& move) {
    const shogi::Position child = position.after_move(move);
    return shogi::is_in_check(child, child.side_to_move()) && shogi::generate_legal_moves(child).empty();
}

// {
//   責務: [pick: 詰みを優先し、点が最大の合法手を返す。同点は seed を足した順の先頭],
//   引数: [position: 局面] [limits: 制限] [seed: 同点の開始位置] [score: 手の点] [name: 個体名]
// }
shogi::SearchResult pick(const shogi::Position& position, const shogi::SearchLimits& limits, std::uint64_t seed,
                         const std::function<int(const shogi::Move&)>& score, const std::string& name) {
    shogi::SearchResult out;
    const auto moves = shogi::generate_legal_moves(position);
    if (moves.empty()) {
        out.action = shogi::EngineAction::Resign;
        out.info = name + " no_legal_moves";
        return out;
    }
    const std::size_t offset = static_cast<std::size_t>(seed % moves.size());
    out.best_move = moves[offset];
    bool have = false;
    for (std::size_t i = 0; i < moves.size(); ++i) {
        if (limits.node_limit && out.nodes >= *limits.node_limit) {
            break;
        }
        const auto& move = moves[(offset + i) % moves.size()];
        ++out.nodes;
        if (mates(position, move)) {
            out.best_move = move;
            out.score_cp = alpha_beta::kMateScore;
            break;
        }
        const int value = score(move);
        if (!have || value > out.score_cp) {
            have = true;
            out.best_move = move;
            out.score_cp = value;
        }
    }
    out.depth = 1;
    out.info = name + " one_ply";
    return out;
}

// {
//   責務: [safe_value: 着手後の局面の手番側でない視点の基本評価に、取られる駒の損を加える]
// }
int safe_value(const shogi::Position& child, const shogi::Move& move) {
    const alpha_beta::KingSafetyEvaluator evaluator;
    int value = -evaluator.evaluate(child);
    if (shogi::is_square_attacked(child, move.to, child.side_to_move())) {
        value -= 200; // 初期値 #339
    }
    return value;
}

} // namespace

std::string exploiter_name(ExploiterKind kind) {
    static constexpr std::array<const char*, 9> kNames{"fast_attack",   "edge_attack",       "front_attack",
                                                       "opposite_side", "defender_overload", "sacrifice_bond_cut",
                                                       "fake_attack",   "long_squeeze",      "forced_simplification"};
    return std::string("anti_diamond_") + kNames[static_cast<std::size_t>(kind)];
}

std::string reference_name(ReferenceKind kind) {
    static constexpr std::array<const char*, 4> kNames{"pure_diamond_mino_book_v1", "pure_defense_bond_graph_v1",
                                                       "pure_diamond_mino_territory_v1",
                                                       "pure_defensive_resource_allocation_v1"};
    return kNames[static_cast<std::size_t>(kind)];
}

shogi::SearchResult ExploiterEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    const shogi::Color me = position.side_to_move();
    const shogi::Color foe = shogi::opposite(me);
    const auto foe_king = king_of(position, foe);
    const BondGraph before = build_bond_graph(position, foe);
    const auto score = [&](const shogi::Move& move) {
        const shogi::Position child = position.after_move(move);
        const BondGraph after = build_bond_graph(child, foe);
        const bool capture = !position.at(move.to).empty();
        const int near =
            foe_king ? 8 - std::max(std::abs(move.to.file - foe_king->file), std::abs(move.to.rank - foe_king->rank))
                     : 0;
        const int cut = before.edge_count - after.edge_count;
        const bool edge = move.to.file <= 2 || move.to.file >= 8;
        const bool front = foe_king && move.to.file == foe_king->file;
        const int side_gap = foe_king ? std::abs(move.to.file - foe_king->file) : 0;
        int feature = 0;
        // 重みはすべて初期値 #339
        switch (kind_) {
        case ExploiterKind::FastAttack:
            feature = near * 40;
            break;
        case ExploiterKind::EdgeAttack:
            feature = (edge ? 150 : 0) + near * 15;
            break;
        case ExploiterKind::FrontAttack:
            feature = (front ? 150 : 0) + near * 15;
            break;
        case ExploiterKind::OppositeSide:
            feature = side_gap * 30 + (move.promote ? 200 : 0);
            break;
        case ExploiterKind::DefenderOverload:
            feature = after.attacked_defenders * 120 + after.local_overload * 80;
            break;
        case ExploiterKind::SacrificeBondCut:
            return -alpha_beta::KingSafetyEvaluator{}.evaluate(child) / 2 + cut * 300;
        case ExploiterKind::FakeAttack:
            // 先に片側で守備駒を狙い、玉から離れた地点へ切り替える
            feature = after.attacked_defenders * 60 + side_gap * 20 + (position.ply() % 4 < 2 ? near * 20 : 0);
            break;
        case ExploiterKind::LongSqueeze:
            feature = -static_cast<int>(shogi::generate_legal_moves(child).size()) * 10;
            break;
        case ExploiterKind::ForcedSimplification:
            feature = capture ? 250 : 0;
            break;
        }
        return safe_value(child, move) + feature;
    };
    return pick(position, limits, seed_, score, name());
}

shogi::SearchResult ReferenceEngine::search(const shogi::Position& position, const shogi::SearchLimits& limits) {
    const shogi::Color me = position.side_to_move();
    const DiamondTerritory before = compute_diamond_territory(position, me);
    const auto score = [&](const shogi::Move& move) {
        const shogi::Position child = position.after_move(move);
        const DiamondTerritory after = compute_diamond_territory(child, me);
        switch (kind_) {
        case ReferenceKind::Book:
            return after.matched;
        case ReferenceKind::BondGraphOnly: {
            const BondGraph graph = build_bond_graph(child, me);
            return graph.edge_count * 10 + graph.min_cut * 20 - static_cast<int>(graph.fracture_risk * 100);
        }
        case ReferenceKind::Territory: {
            const int distance = territory_templates(child, me).front().distance;
            return after.matched * 100 - (distance < 0 ? 100 : distance);
        }
        case ReferenceKind::Allocation: {
            const BondGraph graph = build_bond_graph(child, me);
            const AllocationTerms terms = estimate_allocation_terms(before, after, graph, before.matched);
            const double value = allocation_value(terms);
            if (after.matched > before.matched && !should_allocate_bond(value, attack_resources(child, me))) {
                return -1000;
            }
            return static_cast<int>(value);
        }
        }
        return 0;
    };
    return pick(position, limits, 0, score, name());
}

kadoka::best::Participant make_reference_participant(ReferenceKind kind) {
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::classical;
    participant.family = reference_name(kind);
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = participant.family;
    participant.model_version = "v1";
    participant.search_config_hash = kadoka::best::compute_config_hash({{"depth", "1"}});
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"limit", "node_limit_only"}});
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

BenchmarkMetrics run_benchmark_game(shogi::Engine& subject, shogi::Engine& opponent, shogi::Color subject_side,
                                    const BenchmarkConfig& config) {
    BenchmarkMetrics metrics;
    std::vector<shogi::Position> history{config.start_sfen.empty() ? shogi::Position::startpos()
                                                                   : shogi::Position::from_sfen(config.start_sfen)};
    CarbonTracker tracker(subject_side);
    tracker.observe(history.back());
    std::optional<shogi::Square> predicted{};
    while (true) {
        const shogi::Position position = history.back();
        const shogi::Color mover = position.side_to_move();
        const auto terminal = shogi::adjudicate_terminal_position(position);
        if (terminal.status != shogi::TerminalPositionStatus::Ongoing) {
            metrics.outcome = !terminal.winner                   ? GameOutcome::Draw
                              : *terminal.winner == subject_side ? GameOutcome::Win
                                                                 : GameOutcome::Loss;
            break;
        }
        const auto repetition = shogi::adjudicate_repetition(history);
        if (repetition.status != shogi::RepetitionStatus::None) {
            if (repetition.status == shogi::RepetitionStatus::Draw) {
                metrics.outcome = GameOutcome::Draw;
            } else {
                const shogi::Color loser = repetition.status == shogi::RepetitionStatus::BlackLosesPerpetualCheck
                                               ? shogi::Color::Black
                                               : shogi::Color::White;
                metrics.outcome = loser == subject_side ? GameOutcome::Loss : GameOutcome::Win;
            }
            break;
        }
        if (metrics.plies >= config.max_plies || (config.cancelled && config.cancelled())) {
            break;
        }
        shogi::Engine& engine = mover == subject_side ? subject : opponent;
        const shogi::SearchResult result = engine.search(shogi::SearchRequest{position, config.limits, {history}});
        const auto legal = shogi::generate_legal_moves(position);
        const bool valid = result.action == shogi::EngineAction::Move &&
                           std::any_of(legal.begin(), legal.end(), [&result](const shogi::Move& move) {
                               return same_move(move, result.best_move);
                           });
        if (!valid) {
            metrics.outcome = mover == subject_side ? GameOutcome::Loss : GameOutcome::Win;
            break;
        }
        if (mover == subject_side) {
            const bool could_mate =
                std::any_of(legal.begin(), legal.end(), [&](const shogi::Move& move) { return mates(position, move); });
            metrics.missed_mates += could_mate && !mates(position, result.best_move) ? 1 : 0;
            metrics.sublimation_count += is_sublimation_move(position, result.best_move) ? 1 : 0;
            const BondGraph graph = build_bond_graph(position, subject_side);
            const bool quiet_complete = compute_diamond_territory(position, subject_side).complete &&
                                        !graph.king_attacked && graph.attacked_defenders == 0;
            const BondGraph next = build_bond_graph(position.after_move(result.best_move), subject_side);
            metrics.unnecessary_fortifications += quiet_complete && next.nodes.size() > graph.nodes.size() ? 1 : 0;
            const FracturePrediction prediction = predict_fracture(position, subject_side, graph);
            predicted.reset();
            if (prediction.moves_to_fracture >= 0 && prediction.next_break_node) {
                predicted = graph.nodes[*prediction.next_break_node].square;
                ++metrics.defect_predictions;
            }
        } else if (predicted && result.best_move.to == *predicted) {
            ++metrics.defect_hits;
            predicted.reset();
        }
        history.push_back(position.after_move(result.best_move));
        ++metrics.plies;
        const CarbonState state = tracker.observe(history.back());
        const DiamondTerritory territory = compute_diamond_territory(history.back(), subject_side);
        metrics.adopted = metrics.adopted || territory.matched >= 3;
        if (territory.complete && metrics.completion_ply == 0) {
            metrics.completion_ply = metrics.plies;
        }
        if (state == CarbonState::Fracture) {
            ++metrics.fracture_count;
            if (metrics.first_fracture_ply == 0) {
                metrics.first_fracture_ply = metrics.plies;
            }
            metrics.hard_positions.push_back(history.back().to_sfen());
        }
        metrics.rebuild_count += state == CarbonState::Recrystallizing ? 1 : 0;
    }
    metrics.min_cut_at_end = build_bond_graph(history.back(), subject_side).min_cut;
    metrics.attack_resources_at_end = attack_resources(history.back(), subject_side);
    return metrics;
}

std::vector<BenchmarkMetrics> run_anti_diamond_population(shogi::Engine& subject, const BenchmarkConfig& config,
                                                          std::uint64_t seed) {
    std::vector<BenchmarkMetrics> results;
    for (const ExploiterKind kind : kExploiterKinds) {
        ExploiterEngine exploiter(kind, seed);
        for (const shogi::Color side : {shogi::Color::Black, shogi::Color::White}) {
            results.push_back(run_benchmark_game(subject, exploiter, side, config));
        }
    }
    return results;
}

} // namespace kadoka::carbon
