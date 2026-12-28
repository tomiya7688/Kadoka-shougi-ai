#include "kadoka/runtime/headless_match.hpp"

#include "kadoka/impasse.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/runtime/impasse_outcome.hpp"
#include "kadoka/terminal.hpp"

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace kadoka::shogi::runtime {
namespace {

/*
{
  "責務": { "backend_for": "手番の AIBackend を選ぶ" },
  "引数": { "side": "手番", "black": "先手", "white": "後手" },
  "戻り値": { "backend": "手番の相手" }
}
*/
AIBackend& backend_for(Color side, AIBackend& black, AIBackend& white) {
    return side == Color::Black ? black : white;
}

/*
{
  "責務": { "interrupt_match": "勝敗を付けずに対局を中断の結果にする" },
  "引数": { "side": "止まった側", "kind": "対話の種類", "stop": "停止理由", "message": "説明", "result": "対局結果" },
  "戻り値": {},
  "副作用": { "result": "outcome、stopped_side、interruptions を更新する" }
}
*/
void interrupt_match(Color side, InteractionKind kind, InteractionStop stop, std::string message, MatchResult& result) {
    result.interruptions.push_back({side, kind, stop, std::move(message)});
    result.outcome = make_unresolved_outcome(GameEndReason::InteractionInterrupted);
    result.stopped_side = side;
}

/*
{
  "責務": { "move_budget": "着手の予算を対局時計の残りと応答上限から決める" },
  "引数": { "allowance": "時計の残り", "timeout": "応答上限" },
  "戻り値": { "budget": "小さい方。両方空なら空" }
}
*/
std::optional<std::chrono::nanoseconds> move_budget(std::optional<std::chrono::nanoseconds> allowance,
                                                    std::optional<std::chrono::milliseconds> timeout) {
    if (!timeout.has_value()) {
        return allowance;
    }
    const std::chrono::nanoseconds limit{*timeout};
    return allowance.has_value() ? std::min(*allowance, limit) : limit;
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

/*
{
  "責務": { "run_match": "AIBackend 同士の対局を共通の期限・中断契約で進める" },
  "引数": {
    "black": "先手",
    "white": "後手",
    "initial_position": "開始局面",
    "limits": "対局の制限",
    "rethrow": "true なら相手の例外を呼び出し側へ再送出する"
  },
  "戻り値": { "result": "対局結果" },
  "エラー": { "相手の例外": "rethrow が true の場合だけ送出する" }
}
*/
MatchResult run_match(AIBackend& black, AIBackend& white, const Position& initial_position, const MatchLimits& limits,
                      bool rethrow) {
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
        AIBackend& backend = backend_for(side, black, white);
        const SearchLimits& configured_search_limits = search_limits_for(side, limits);
        clock.begin_turn(side);

        bool move_applied = false;
        for (std::uint32_t attempt = 0; attempt < limits.max_engine_attempts_per_turn; ++attempt) {
            if (limits.cancel.stop_requested()) {
                interrupt_match(side, InteractionKind::Decision, InteractionStop::Cancelled, {}, result);
                return result;
            }
            const SearchLimits search_limits = clock.effective_search_limits(side, configured_search_limits);
            const BoundedTurnResult bounded = run_ai_turn_bounded(
                backend, result.final_position, search_limits,
                InteractionOptions{move_budget(clock.remaining_allowance(side), limits.move_response_timeout),
                                   limits.cancel});
            if (rethrow && bounded.exception) {
                std::rethrow_exception(bounded.exception);
            }

            const ClockChargeResult clock_charge = clock.charge(side, bounded.elapsed);
            result.clock = clock.snapshot();
            if (clock_charge.time_forfeit) {
                if (bounded.stop != InteractionStop::Completed) {
                    result.interruptions.push_back({side, InteractionKind::Decision, bounded.stop, bounded.error});
                }
                result.outcome = make_win_outcome(opposite(side), GameEndReason::TimeForfeit);
                result.stopped_side.reset();
                return result;
            }
            if (bounded.stop != InteractionStop::Completed) {
                interrupt_match(side, InteractionKind::Decision, bounded.stop, bounded.error, result);
                return result;
            }
            const TurnResult& turn = *bounded.turn;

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

                AIBackend& opponent = backend_for(opposite(side), black, white);
                std::optional<std::chrono::nanoseconds> agreement_budget;
                if (limits.agreement_response_timeout.has_value()) {
                    agreement_budget = *limits.agreement_response_timeout;
                }
                const auto answer = run_interaction(InteractionKind::MutualImpasseResponse,
                                                    InteractionOptions{agreement_budget, limits.cancel},
                                                    [&](const InteractionContext& context) {
                                                        return opponent.respond_within(result.final_position, context);
                                                    });
                if (rethrow && answer.exception) {
                    std::rethrow_exception(answer.exception);
                }
                if (answer.stop == InteractionStop::Cancelled) {
                    interrupt_match(opposite(side), InteractionKind::MutualImpasseResponse, answer.stop, answer.error,
                                    result);
                    return result;
                }
                if (answer.stop != InteractionStop::Completed) {
                    result.interruptions.push_back(
                        {opposite(side), InteractionKind::MutualImpasseResponse, answer.stop, answer.error});
                }
                // 応答が無い、遅い、失敗した場合は拒否として扱い、結果を押し付けない
                const MutualImpasseResponse response = answer.value.value_or(MutualImpasseResponse::Decline);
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

} // namespace

/*
{ "責務": { "run_headless_match": "Engine 同士を対局させる。相手の例外は再送出する" }, "引数": { "black_engine": "先手", "white_engine": "後手", "initial_position": "開始局面", "limits": "対局の制限" }, "戻り値": { "result": "対局結果" } }
*/
MatchResult run_headless_match(Engine& black_engine, Engine& white_engine, const Position& initial_position,
                               const MatchLimits& limits) {
    NativeEngineBackend black{black_engine};
    NativeEngineBackend white{white_engine};
    return run_match(black, white, initial_position, limits, true);
}

/*
{
  "責務": { "run_headless_match": "AIBackend 同士を例外隔離つきで対局させる" },
  "引数": { "black": "先手", "white": "後手", "initial_position": "開始局面", "limits": "対局の制限" },
  "戻り値": { "result": "対局結果" }
}
*/
MatchResult run_headless_match(AIBackend& black, AIBackend& white, const Position& initial_position,
                               const MatchLimits& limits) {
    return run_match(black, white, initial_position, limits, false);
}

} // namespace kadoka::shogi::runtime
