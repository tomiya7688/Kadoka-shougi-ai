#include "kadoka/attack_route/match.hpp"

#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <vector>

namespace kadoka::attack_route {

MoveChooser seeded_random_chooser(const std::uint64_t seed) {
    return [seed](const shogi::Position& position) -> std::optional<shogi::Move> {
        const auto moves = shogi::generate_legal_moves(position);
        if (moves.empty())
            return std::nullopt;
        // 局面の手数と種を混ぜる固定の整数ハッシュ（実行環境で変わらない）。
        std::uint64_t x = seed + 0x9E3779B97F4A7C15ULL * position.ply();
        x = (x ^ (x >> 30U)) * 0xBF58476D1CE4E5B9ULL;
        x ^= x >> 31U;
        return moves[static_cast<std::size_t>(x % moves.size())];
    };
}

BenchmarkGame play_benchmark_game(const shogi::Position& start, const MatchConfig& config,
                                  const MoveChooser& opponent) {
    if (!opponent)
        throw std::invalid_argument("opponent must be set");
    SelectorConfig selector = config.selector;
    if (!config.route_enabled)
        selector.lambda = 0.0;
    AttackRoutePlanner planner(selector);
    BloodTaxRecorder recorder(config.attacker, selector.options.move_cost);

    BenchmarkGame game;
    game.route_enabled = config.route_enabled;
    game.score = 0.5;
    std::vector<shogi::Position> history{start};
    // 直前の攻撃側の手番の記録（次の手番で実現・除去・回復を数える）。
    std::optional<double> cost_before;
    double predicted = 0.0;
    double cost_after_own_move = 0.0;
    std::optional<NodeId> bottleneck_obstacle;
    for (std::size_t ply = 1; ply <= config.max_plies; ++ply) {
        const shogi::Position position = history.back();
        const bool own_turn = position.side_to_move() == config.attacker;
        std::optional<shogi::Move> move;
        if (own_turn) {
            const Decision decision = planner.decide(position);
            const DecisionTrace& trace = decision.trace;
            move = decision.move;
            if (cost_before) {
                const double realized = *cost_before - trace.route_cost_before;
                ++game.gain_samples;
                game.predicted_gain += predicted;
                game.realized_gain += realized;
                game.gain_abs_error += std::abs(predicted - realized);
                if (trace.route_cost_before > cost_after_own_move) {
                    ++game.blocked;
                    if (trace.switched || trace.route_cost_before <= *cost_before)
                        ++game.recovered;
                }
            }
            if (bottleneck_obstacle) {
                ++game.bottleneck_attempts;
                const shogi::Piece& piece = position.at(square_of_node(*bottleneck_obstacle));
                if (piece.empty() || piece.color == config.attacker)
                    ++game.bottleneck_removed;
            }
            if (trace.switched)
                ++game.route_switches;
            cost_before.reset();
            bottleneck_obstacle.reset();
            if (!trace.routes.empty()) {
                const RouteDetail& detail = trace.routes.front();
                if (game.attacker_moves == 0) {
                    recorder.plan(detail.route.route.total_cost);
                }
                if (detail.bottleneck) {
                    const NodeId to = detail.route.route.nodes[detail.bottleneck->position + 1];
                    const auto& o = detail.obstacles;
                    if (std::any_of(o.begin(), o.end(), [to](const Obstacle& x) { return x.node == to; }))
                        bottleneck_obstacle = to;
                }
            }
            if (move && trace.chosen) {
                const CandidateTrace& chosen = trace.candidates[*trace.chosen];
                ++game.attacker_moves;
                if (chosen.breakthrough > 0.0)
                    ++game.breakthroughs;
                if (chosen.tactical_guard < 0.0) {
                    ++game.sacrifices;
                    if (chosen.route_gain <= 0.0 && chosen.breakthrough == 0.0)
                        ++game.unnecessary_sacrifices;
                }
                const NodeId to = node_of_square(move->to);
                if (std::any_of(trace.goals.begin(), trace.goals.end(), [to](const GoalTarget& g) {
                        return g.node == to && (g.kind == GoalKind::King || g.kind == GoalKind::EscapeControl);
                    }))
                    game.king_zone_reached = true;
                if (decision.stop != StopReason::ImmediateMate) {
                    cost_before = trace.route_cost_before;
                    predicted = chosen.route_gain;
                    cost_after_own_move = chosen.route_cost_after;
                }
            }
        } else {
            move = opponent(position);
        }
        // 合法手でない手を返した側は負け。
        if (!move || !shogi::move_from_usi(position, shogi::move_to_usi(*move))) {
            game.score = own_turn ? 0.0 : 1.0;
            break;
        }
        recorder.on_ply(position, *move);
        history.push_back(position.after_move(*move));
        const auto terminal = shogi::adjudicate_terminal_position(history.back());
        if (terminal.winner) {
            game.score = *terminal.winner == config.attacker ? 1.0 : 0.0;
            if (game.score == 1.0)
                game.completion_ply = ply;
            break;
        }
        const auto repetition = shogi::adjudicate_repetition(history);
        if (repetition.status != shogi::RepetitionStatus::None) {
            if (repetition.status != shogi::RepetitionStatus::Draw) {
                const bool black_loses = repetition.status == shogi::RepetitionStatus::BlackLosesPerpetualCheck;
                game.score = black_loses == (config.attacker == shogi::Color::Black) ? 0.0 : 1.0;
            }
            break;
        }
    }
    game.planned_cost = recorder.ledger().planned_total();
    game.paid_cost = recorder.ledger().paid_total();
    return game;
}

} // namespace kadoka::attack_route
