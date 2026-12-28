#include "kadoka/memo/memo_robust.hpp"

#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace kadoka::memo {

namespace {

using kadoka::shogi::Position;

/* {"責務": "wilson: 二項割合の Wilson 95% 信頼区間を統計へ書く。試行 0 は [0,1]", "引数": {"stats": "計測"}, "戻り値": "なし", "副作用": "lower と upper を書く"} */
void wilson(ReachStats& stats) {
    if (stats.trials == 0) {
        return;
    }
    const double z = 1.96;
    const double n = stats.trials;
    const double p = stats.reached / n;
    const double center = p + z * z / (2 * n);
    const double spread = z * std::sqrt(p * (1 - p) / n + z * z / (4 * n * n));
    stats.lower = std::max(0.0, (center - spread) / (1 + z * z / n));
    stats.upper = std::min(1.0, (center + spread) / (1 + z * z / n));
}

} // namespace

std::string positionKeyOf(const Position& position) {
    const std::string sfen = position.to_sfen();
    return sfen.substr(0, sfen.find_last_of(' '));
}

PathRobustness measureRobustness(const std::string& initial_sfen, const std::vector<std::string>& trajectory,
                                 const std::vector<NamedPolicy>& opponents, std::uint32_t trials, std::uint64_t seed) {
    const ReplayedState path = replayTrajectory(initial_sfen, trajectory);
    const auto agent = path.history.front().side_to_move();
    const std::string target = positionKeyOf(path.history.back());
    std::map<std::string, std::string> on_path;
    for (std::size_t i = 0; i < trajectory.size(); ++i) {
        on_path.emplace(positionKeyOf(path.history[i]), trajectory[i]);
    }
    PathRobustness result{trajectory, {}};
    Rng rng{seed};
    for (const NamedPolicy& opponent : opponents) {
        ReachStats stats;
        stats.opponent = opponent.name;
        for (std::uint32_t trial = 0; trial < trials; ++trial) {
            Position position = path.history.front();
            bool deviated = false;
            bool reached = positionKeyOf(position) == target;
            for (std::size_t ply = 0; !reached && ply < trajectory.size() * 2; ++ply) {
                const std::vector<std::string> moves = legalUsiMoves(position);
                if (moves.empty()) {
                    break;
                }
                const auto planned = on_path.find(positionKeyOf(position));
                std::size_t index = 0;
                if (position.side_to_move() != agent) {
                    index = opponent.policy(position, moves, rng);
                    if (index >= moves.size()) {
                        throw std::invalid_argument("方策の添字が範囲外です");
                    }
                    deviated = deviated || (planned != on_path.end() && moves[index] != planned->second);
                } else if (planned != on_path.end()) {
                    index = static_cast<std::size_t>(std::find(moves.begin(), moves.end(), planned->second) -
                                                     moves.begin());
                } else {
                    index = rng.below(moves.size());
                }
                position = position.after_move(*kadoka::shogi::move_from_usi(position, moves.at(index)));
                reached = positionKeyOf(position) == target;
            }
            ++stats.trials;
            stats.reached += reached ? 1 : 0;
            stats.deviated += deviated ? 1 : 0;
            stats.recovered += deviated && reached ? 1 : 0;
        }
        wilson(stats);
        result.stats.push_back(std::move(stats));
    }
    return result;
}

PathClass classifyPath(const PathRobustness& measured, double threshold) {
    std::size_t tested = 0;
    std::size_t passed = 0;
    for (const ReachStats& stats : measured.stats) {
        tested += stats.trials > 0 ? 1 : 0;
        passed += stats.trials > 0 && stats.lower >= threshold ? 1 : 0;
    }
    if (tested == 0) {
        return PathClass::Cooperative;
    }
    if (passed == 0) {
        return PathClass::Unreached;
    }
    return passed == tested ? PathClass::Robust : PathClass::SpecificOpponent;
}

TablePolicy distillPaths(const std::string& initial_sfen, const std::vector<PathRobustness>& paths,
                         std::uint32_t version, bool weight_by_robustness) {
    TablePolicy policy;
    policy.version = version;
    for (const PathRobustness& path : paths) {
        const ReplayedState state = replayTrajectory(initial_sfen, path.trajectory);
        double weight = 1.0;
        if (weight_by_robustness) {
            weight = path.stats.empty() ? 0.0 : 1.0;
            for (const ReachStats& stats : path.stats) {
                const double rate = stats.trials == 0 ? 0.0 : static_cast<double>(stats.reached) / stats.trials;
                weight = std::min(weight, rate);
            }
        }
        if (weight <= 0.0) {
            continue;
        }
        const auto agent = state.history.front().side_to_move();
        for (std::size_t i = 0; i < path.trajectory.size(); ++i) {
            if (state.history[i].side_to_move() == agent) {
                policy.table[positionKeyOf(state.history[i])][path.trajectory[i]] += weight;
            }
        }
    }
    return policy;
}

MoveDecision decideMove(const TablePolicy& policy, const Position& position, std::uint64_t seed) {
    const std::vector<std::string> moves = legalUsiMoves(position);
    const std::string version = "policy=" + std::to_string(policy.version);
    if (moves.empty()) {
        return {"", "no_legal_moves", version};
    }
    const auto entry = policy.table.find(positionKeyOf(position));
    if (entry != policy.table.end()) {
        std::string best;
        double best_weight = 0.0;
        for (const std::string& move : moves) {
            const auto it = entry->second.find(move);
            if (it != entry->second.end() && it->second > best_weight) {
                best = move;
                best_weight = it->second;
            }
        }
        if (!best.empty()) {
            return {best, "table", version};
        }
    }
    Rng rng{seed};
    return {moves[rng.below(moves.size())], "fallback", version};
}

MemoEngine::MemoEngine(TablePolicy policy, std::uint64_t seed) : policy_(std::move(policy)), seed_(seed) {}

std::string MemoEngine::name() const {
    return "誰かのメモ帳";
}

kadoka::shogi::SearchResult MemoEngine::search(const Position& position, const kadoka::shogi::SearchLimits&) {
    const MoveDecision decision = decideMove(policy_, position, seed_);
    kadoka::shogi::SearchResult result;
    result.info = decision.stop_reason + " " + decision.trace;
    if (decision.move.empty()) {
        result.action = kadoka::shogi::EngineAction::Resign;
        return result;
    }
    result.best_move = *kadoka::shogi::move_from_usi(position, decision.move);
    return result;
}

} // namespace kadoka::memo
