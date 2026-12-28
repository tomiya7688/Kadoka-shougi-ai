#include "kadoka/tsumeru/tsumeru_engine.hpp"

#include "kadoka/attack.hpp"
#include "kadoka/movegen.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/usi.hpp"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <sstream>
#include <stdexcept>

namespace kadoka::tsumeru {
namespace {

using shogi::Color;
using shogi::Move;
using shogi::PieceType;
using shogi::Position;
using shogi::Square;

// {
//   "責務": "same_move: 2つの指し手が同じかを判定する",
//   "引数": {"a": "指し手", "b": "指し手"},
//   "戻り値": {"same": "全要素が一致すれば true"}
// }
bool same_move(const Move& a, const Move& b) {
    return a.from == b.from && a.to == b.to && a.drop_piece == b.drop_piece && a.promote == b.promote;
}

// {
//   "責務": "loses_by_perpetual_check: この手で連続王手の千日手負けになるかを判定する",
//   "引数": {"history": "現在局面で終わる履歴", "after": "指した後の局面", "attacker": "指した側"},
//   "戻り値": {"loses": "指した側の反則負けなら true"}
// }
bool loses_by_perpetual_check(std::span<const Position> history, const Position& after, Color attacker) {
    std::vector<Position> extended(history.begin(), history.end());
    extended.push_back(after);
    const auto status = shogi::adjudicate_repetition(extended).status;
    return status == (attacker == Color::Black ? shogi::RepetitionStatus::BlackLosesPerpetualCheck
                                               : shogi::RepetitionStatus::WhiteLosesPerpetualCheck);
}

} // namespace

AttackEstimate BaselineAttackEstimator::estimate(const Position& after, Color attacker) const {
    const Color defender = shogi::opposite(attacker);
    std::optional<Square> king;
    for (std::uint8_t file = 1; file <= 9 && !king; ++file) {
        for (std::uint8_t rank = 1; rank <= 9; ++rank) {
            const auto& piece = after.at({file, rank});
            if (piece.type == PieceType::King && piece.color == defender) {
                king = Square{file, rank};
                break;
            }
        }
    }
    AttackEstimate result;
    if (!king) {
        return result;
    }

    int escapes = 0;
    int near = 0;
    for (int file = king->file - 2; file <= king->file + 2; ++file) {
        for (int rank = king->rank - 2; rank <= king->rank + 2; ++rank) {
            if (file < 1 || file > 9 || rank < 1 || rank > 9) {
                continue;
            }
            const Square square{static_cast<std::uint8_t>(file), static_cast<std::uint8_t>(rank)};
            const auto& piece = after.at(square);
            if (!piece.empty() && piece.color == attacker && piece.type != PieceType::King) {
                ++near;
            }
            const bool adjacent = std::max(std::abs(file - king->file), std::abs(rank - king->rank)) == 1;
            if (adjacent && (piece.empty() || piece.color == attacker) &&
                !shogi::is_square_attacked(after, square, attacker)) {
                ++escapes;
            }
        }
    }

    // 持ち駒の点。順は歩・香・桂・銀・金・角・飛（暫定値 #193）
    constexpr int kHandPoints[] = {1, 3, 4, 5, 6, 8, 10};
    const auto& hand = attacker == Color::Black ? after.hands().black : after.hands().white;
    int points = 0;
    for (std::size_t i = 0; i < hand.size(); ++i) {
        points += kHandPoints[i] * hand[i];
    }

    result.king_escape = 1.0 - escapes / 8.0;
    result.attackers_near = std::min(near, 4) / 4.0; // 暫定値 #193
    result.hand_power = std::min(points, 20) / 20.0; // 暫定値 #193
    result.value = (result.king_escape + result.attackers_near + result.hand_power) / 3.0;
    return result;
}

TsumeruEngine::TsumeruEngine(TsumeruOptions options, TsumeruPorts ports) : options_(std::move(options)), ports_(ports) {
    if (options_.node_limit == 0 || options_.time_limit.count() <= 0) {
        throw std::invalid_argument("tsumeru budget must be positive");
    }
}

std::string TsumeruEngine::name() const {
    return kTsumeruYatsuId;
}

bool TsumeruEngine::history_aware() const {
    return true;
}

shogi::SearchResult TsumeruEngine::search(const Position& position, const shogi::SearchLimits& limits) {
    return choose(position, limits, {});
}

shogi::SearchResult TsumeruEngine::search(const shogi::SearchRequest& request) {
    const auto history = request.history.positions;
    if (history.empty() || !shogi::detail::same_position(history.back(), request.position)) {
        throw std::invalid_argument("search request history must end at the searched position");
    }
    return choose(request.position, request.limits, history);
}

shogi::SearchResult TsumeruEngine::choose(const Position& position, const shogi::SearchLimits& limits,
                                          std::span<const Position> history) {
    shogi::SearchResult result;
    const auto all_legal = shogi::generate_legal_moves(position);
    if (all_legal.empty()) {
        result.action = shogi::EngineAction::Resign;
        result.info = "stop=no_moves";
        return result;
    }

    const Color attacker = position.side_to_move();
    std::vector<Move> legal;
    for (const Move& move : all_legal) {
        if (history.empty() || !loses_by_perpetual_check(history, position.after_move(move), attacker)) {
            legal.push_back(move);
        }
    }
    if (legal.empty()) {
        legal = all_legal;
    }

    const std::uint64_t node_limit = limits.node_limit.value_or(options_.node_limit);
    const auto deadline = std::chrono::steady_clock::now() + limits.time_limit.value_or(options_.time_limit);
    std::uint64_t nodes = 0;
    std::string stop;

    // 打ち切りの要否を調べ、理由を stop に残す
    const auto exhausted = [&]() {
        if (stop.empty()) {
            if (options_.cancelled && options_.cancelled()) {
                stop = "cancelled";
            } else if (nodes >= node_limit) {
                stop = "budget_exhausted";
            } else if (std::chrono::steady_clock::now() >= deadline) {
                stop = "time_limit";
            }
        }
        return !stop.empty();
    };
    // 結果を組み立てる
    const auto finish = [&](const Move& move, std::int32_t score, const std::string& source, const char* proof,
                            const AttackEstimate* estimate) {
        result.best_move = move;
        result.score_cp = score;
        result.nodes = nodes;
        result.depth = 1;
        std::ostringstream info;
        info << "stop=" << (stop.empty() ? "completed" : stop) << " source=" << source << " proof=" << proof
             << " seed=" << options_.seed << " version=" << kTsumeruYatsuVersion;
        if (estimate != nullptr) {
            info << " estimate=" << estimate->value << " escape=" << estimate->king_escape
                 << " attackers=" << estimate->attackers_near << " hand=" << estimate->hand_power;
        }
        result.info = info.str();
        return result;
    };

    for (const Move& move : legal) {
        if (exhausted()) {
            break;
        }
        const Position after = position.after_move(move);
        ++nodes;
        if (shogi::is_in_check(after, shogi::opposite(attacker)) && shogi::generate_legal_moves(after).empty()) {
            return finish(move, kProvenWinScore, "immediate_mate", "proven", nullptr);
        }
    }

    // 接続口が返した手は、合法手（反則負けを除いた集合）にある時だけ使う
    const auto is_candidate = [&](const Move& move) {
        return std::any_of(legal.begin(), legal.end(), [&](const Move& other) { return same_move(move, other); });
    };

    const char* proof = "unknown";
    if (ports_.prover != nullptr && !exhausted()) {
        const auto proved = ports_.prover->prove(position, history, {node_limit - nodes, deadline});
        nodes += proved.nodes;
        if (proved.status == ProofStatus::proven && proved.move && is_candidate(*proved.move)) {
            return finish(*proved.move, kProvenWinScore, "mate_proof", "proven", nullptr);
        }
        proof = proved.status == ProofStatus::unproven ? "unproven" : "unknown";
    }

    std::vector<Move> candidates;
    std::string source = "attack_estimate";
    if (ports_.threats != nullptr && !exhausted()) {
        const auto threats = ports_.threats->detect(position, history, {node_limit - nodes, deadline});
        nodes += threats.nodes;
        for (const Move& move : threats.moves) {
            if (is_candidate(move)) {
                candidates.push_back(move);
            }
        }
    }
    if (candidates.empty()) {
        candidates = legal;
    } else {
        source = "threat";
    }

    const AttackEstimator& estimator = ports_.estimator != nullptr ? *ports_.estimator : baseline_;
    Move best = candidates.front();
    std::optional<AttackEstimate> best_estimate;
    for (const Move& move : candidates) {
        if (exhausted()) {
            break;
        }
        const auto estimate = estimator.estimate(position.after_move(move), attacker);
        ++nodes;
        // 同点は先に生成された手を残す
        if (!best_estimate || estimate.value > best_estimate->value) {
            best = move;
            best_estimate = estimate;
        }
    }
    if (!best_estimate) {
        return finish(best, 0, "fallback", proof, nullptr);
    }
    const auto score = static_cast<std::int32_t>(std::lround(std::clamp(best_estimate->value, 0.0, 1.0) * 1000.0));
    return finish(best, score, source, proof, &*best_estimate);
}

kadoka::best::Participant make_tsumeru_participant() {
    const TsumeruOptions defaults;
    kadoka::best::Participant participant;
    participant.kind = kadoka::best::ParticipantKind::classical;
    participant.family = kTsumeruYatsuId;
    participant.layer = kadoka::best::LayerType::raw;
    participant.model_id = kTsumeruYatsuId;
    participant.model_version = kTsumeruYatsuVersion;
    participant.search_config_hash = kadoka::best::compute_config_hash({
        {"seed", std::to_string(defaults.seed)},
        {"node_limit", std::to_string(defaults.node_limit)},
        {"time_limit_ms", std::to_string(defaults.time_limit.count())},
    });
    participant.orchestrator_config_hash = kadoka::best::compute_config_hash({{"mode", "none"}});
    participant.time_control_config_hash = kadoka::best::compute_config_hash({{"limit", "node_and_time"}});
    participant.id = kadoka::best::participant_id(participant);
    return participant;
}

} // namespace kadoka::tsumeru
