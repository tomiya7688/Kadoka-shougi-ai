#include "kadoka/runtime/headless_match.hpp"

#include "kadoka/impasse.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/runtime/impasse_outcome.hpp"
#include "kadoka/terminal.hpp"

#include <chrono>
#include <cstddef>
#include <exception>
#include <optional>
#include <vector>

namespace kadoka::shogi::runtime {
namespace {

Engine& engine_for(Color side, Engine& black_engine, Engine& white_engine) {
    return side == Color::Black ? black_engine : white_engine;
}

const SearchLimits& search_limits_for(Color side, const MatchLimits& limits) {
    return side == Color::Black ? limits.black_search : limits.white_search;
}

std::uint32_t& illegal_counter_for(Color side, MatchResult& result) {
    return side == Color::Black ? result.black_illegal_outputs : result.white_illegal_outputs;
}

std::optional<Color> repetition_loser(RepetitionStatus status) {
    if (status == RepetitionStatus::BlackLosesPerpetualCheck) {
        return Color::Black;
    }
    if (status == RepetitionStatus::WhiteLosesPerpetualCheck) {
        return Color::White;
    }
    return std::nullopt;
}

bool apply_automatic_impasse_if_ready(const std::vector<Position>& history, const MatchLimits& limits,
                                      MatchResult& result) {
    if (limits.automatic_impasse_rule == AutomaticImpasseRule::Disabled) {
        return false;
    }

    if (adjudicate_500_move_impasse(history) != Move500ImpasseStatus::Replay) {
        return false;
    }

    result.outcome = make_replay_outcome(GameEndReason::Impasse);
    result.stopped_side.reset();
    return true;
}

} // namespace

MatchResult run_headless_match(Engine& black_engine, Engine& white_engine, const Position& initial_position,
                               const MatchLimits& limits) {
    MatchResult result;
    result.final_position = initial_position;

    MatchClock clock{limits.black_time_control, limits.white_time_control};
    result.clock = clock.snapshot();

    std::vector<Position> history;
    history.reserve(static_cast<std::size_t>(limits.max_plies) + 1);
    history.push_back(initial_position);

    if (apply_automatic_impasse_if_ready(history, limits, result)) {
        return result;
    }

    while (result.accepted_moves.size() < static_cast<std::size_t>(limits.max_plies)) {
        const Color side = result.final_position.side_to_move();
        Engine& engine = engine_for(side, black_engine, white_engine);
        const SearchLimits& configured_search_limits = search_limits_for(side, limits);
        clock.begin_turn(side);

        bool move_applied = false;
        for (std::uint32_t attempt = 0; attempt < limits.max_engine_attempts_per_turn; ++attempt) {
            const SearchLimits search_limits = clock.effective_search_limits(side, configured_search_limits);
            // 着手の決定を例外と期限で隔離する。例外は対局の外へ出さず、試行として数える
            TurnResult turn;
            std::chrono::nanoseconds decision_charge{0};
            std::optional<InteractionStopReason> stop;
            const auto decision_started = std::chrono::steady_clock::now();
            try {
                turn = run_engine_turn(engine, result.final_position, search_limits);
                decision_charge = turn.decision_time;
            } catch (const InteractionDeadlineError&) {
                stop = InteractionStopReason::DeadlineExceeded;
                decision_charge = std::chrono::steady_clock::now() - decision_started;
            } catch (const std::exception&) {
                stop = InteractionStopReason::BackendFailed;
                decision_charge = std::chrono::steady_clock::now() - decision_started;
            } catch (...) {
                // std::exception を継承しない例外も対局の外へ出さず、BackendFailed の試行として数える
                stop = InteractionStopReason::BackendFailed;
                decision_charge = std::chrono::steady_clock::now() - decision_started;
            }

            // 失敗した試行も、同じ手番の時計を消費する
            const ClockChargeResult clock_charge = clock.charge(side, decision_charge);
            result.clock = clock.snapshot();
            if (clock_charge.time_forfeit) {
                result.outcome = make_win_outcome(opposite(side), GameEndReason::TimeForfeit);
                result.stopped_side.reset();
                return result;
            }
            result.last_interaction_stop = stop.value_or(InteractionStopReason::Responded);
            if (stop.has_value()) {
                continue;
            }

            if (turn.status == TurnStatus::NoLegalMoves) {
                const TerminalPositionResult terminal = adjudicate_terminal_position(result.final_position);
                if (terminal.status == TerminalPositionStatus::Checkmate) {
                    result.outcome = make_win_outcome(*terminal.winner, GameEndReason::Checkmate);
                    result.stopped_side.reset();
                } else {
                    result.outcome = make_unresolved_outcome(GameEndReason::NoLegalMoves);
                    result.stopped_side = side;
                }
                return result;
            }

            if (turn.status == TurnStatus::Resigned) {
                result.outcome = make_win_outcome(opposite(side), GameEndReason::Resignation);
                result.stopped_side.reset();
                return result;
            }

            if (turn.status == TurnStatus::EnteringKingDeclaration) {
                const EnteringKingDeclarationResult declaration =
                    adjudicate_entering_king_declaration(result.final_position, side);
                result.outcome = entering_king_declaration_outcome(declaration, side);
                result.stopped_side.reset();
                return result;
            }

            if (turn.status == TurnStatus::MutualImpasseOffered) {
                if (!is_mutual_impasse_agreement_position(result.final_position)) {
                    continue;
                }

                // 合意応答は相手の手番として計測し、相手の時計に課金する。
                // 例外・期限超過・遅延応答は Decline 扱いで、対局を止めない
                const Color responder = opposite(side);
                Engine& opponent = engine_for(responder, black_engine, white_engine);
                clock.begin_turn(responder);
                MutualImpasseResponse raw_response = MutualImpasseResponse::Decline;
                InteractionStopReason agreement_stop = InteractionStopReason::Responded;
                const auto response_started = std::chrono::steady_clock::now();
                try {
                    raw_response = opponent.respond_to_mutual_impasse_offer(result.final_position);
                } catch (const InteractionDeadlineError&) {
                    agreement_stop = InteractionStopReason::DeadlineExceeded;
                } catch (const std::exception&) {
                    agreement_stop = InteractionStopReason::BackendFailed;
                } catch (...) {
                    // std::exception を継承しない例外も対局の外へ出さず、Decline 扱いの BackendFailed とする
                    agreement_stop = InteractionStopReason::BackendFailed;
                }
                const auto response_elapsed = std::chrono::steady_clock::now() - response_started;
                if (agreement_stop == InteractionStopReason::Responded &&
                    deadline_reached(response_elapsed, limits.mutual_impasse_response_limit)) {
                    agreement_stop = InteractionStopReason::DeadlineExceeded;
                }

                // 遅延応答の時間も相手の時計に課金する。時間切れなら申し出た側の勝ち
                const ClockChargeResult response_charge = clock.charge(responder, response_elapsed);
                result.clock = clock.snapshot();
                if (response_charge.time_forfeit) {
                    result.outcome = make_win_outcome(side, GameEndReason::TimeForfeit);
                    result.stopped_side.reset();
                    return result;
                }

                result.last_interaction_stop = agreement_stop;
                const MutualImpasseResponse response = effective_agreement_response(agreement_stop, raw_response);
                if (response == MutualImpasseResponse::Accept) {
                    const MutualImpasseResult impasse =
                        adjudicate_mutual_impasse_points(result.final_position, limits.mutual_impasse_policy);
                    result.outcome = mutual_impasse_outcome(impasse);
                    result.stopped_side.reset();
                    return result;
                }
                continue;
            }

            if (turn.status == TurnStatus::IllegalMove) {
                ++illegal_counter_for(side, result);
                continue;
            }

            result.accepted_moves.push_back(turn.search_result->best_move);
            result.final_position = *turn.next_position;
            history.push_back(result.final_position);
            move_applied = true;
            break;
        }

        if (!move_applied) {
            result.outcome = make_unresolved_outcome(GameEndReason::EngineAttemptLimit);
            result.stopped_side = side;
            return result;
        }

        const RepetitionResult repetition = adjudicate_repetition(history);
        if (repetition.status == RepetitionStatus::Draw) {
            result.outcome = make_replay_outcome(GameEndReason::Repetition);
            result.stopped_side.reset();
            return result;
        }

        if (const std::optional<Color> loser = repetition_loser(repetition.status); loser.has_value()) {
            result.outcome = make_win_outcome(opposite(*loser), GameEndReason::PerpetualCheckViolation);
            result.stopped_side.reset();
            return result;
        }

        if (apply_automatic_impasse_if_ready(history, limits, result)) {
            return result;
        }
    }

    result.outcome = make_unresolved_outcome(GameEndReason::PlyLimit);
    result.stopped_side.reset();
    return result;
}

} // namespace kadoka::shogi::runtime
