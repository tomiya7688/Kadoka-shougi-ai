#include "kadoka/runtime/headless_match.hpp"

#include "kadoka/impasse.hpp"
#include "kadoka/runtime/impasse_outcome.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <cstddef>
#include <cstdint>
#include <limits>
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

/*
{
  "責務": { "ply_budget_remains": "管理上の手数上限にまだ余裕があるかを返す" },
  "処理": ["上限が無い（nullopt）なら常に余裕ありとする", "上限があれば確定済みの合法手数と比べる"],
  "引数": {
    "limits": "対局の上限設定",
    "accepted_plies": "これまでに受理された合法手の数"
  },
  "戻り値": { "remains": "次の手を受理してよいなら true" },
  "補足": ["nullopt は無制限を明示する。0 は既存どおり即座に false になる", "500手規則の判定とは独立"]
}
*/
bool ply_budget_remains(const MatchLimits& limits, std::size_t accepted_plies) {
    // 無制限なら上限チェックを行わない
    if (!limits.max_plies.has_value()) {
        return true;
    }
    return static_cast<std::uint64_t>(accepted_plies) < static_cast<std::uint64_t>(*limits.max_plies);
}

/*
{
  "責務": { "attempt_budget_remains": "1手番内の Engine::search 回数にまだ余裕があるかを返す" },
  "処理": ["上限が無い（nullopt）なら常に余裕ありとする", "上限があれば現在の試行番号と比べる"],
  "引数": {
    "limits": "対局の上限設定",
    "attempt": "これから行う試行の番号（0始まり、64bit で数える）"
  },
  "戻り値": { "remains": "この試行を行ってよいなら true" },
  "補足": ["試行番号は64bitなので無制限でも溢れない", "無限再試行の監視・キャンセルは未実装（依存: #544）"]
}
*/
bool attempt_budget_remains(const MatchLimits& limits, std::uint64_t attempt) {
    // 無制限なら試行回数の上限を見ない
    if (!limits.max_engine_attempts_per_turn.has_value()) {
        return true;
    }
    return attempt < static_cast<std::uint64_t>(*limits.max_engine_attempts_per_turn);
}

/*
{
  "責務": { "increment_saturating": "不正手の計数を上限値で止めて溢れを防ぐ" },
  "処理": ["最大値に達していなければ1増やす", "最大値なら何もしない"],
  "引数": { "counter": "増やす計数（参照）" },
  "副作用": { "counter": "最大値未満の場合だけ1増える" },
  "補足": ["無制限の再試行でも計数が折り返さないようにする"]
}
*/
void increment_saturating(std::uint32_t& counter) {
    // 上限に達した計数は増やさない
    if (counter < std::numeric_limits<std::uint32_t>::max()) {
        ++counter;
    }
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

bool apply_automatic_impasse_if_ready(
    const std::vector<Position>& history,
    const MatchLimits& limits,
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

MatchResult run_headless_match(
    Engine& black_engine,
    Engine& white_engine,
    const Position& initial_position,
    const MatchLimits& limits) {
    MatchResult result;
    result.final_position = initial_position;

    MatchClock clock{limits.black_time_control, limits.white_time_control};
    result.clock = clock.snapshot();

    std::vector<Position> history;
    // 上限が明示されている時だけ事前に確保する（無制限では確保量を決めない）
    if (limits.max_plies.has_value()) {
        history.reserve(static_cast<std::size_t>(*limits.max_plies) + 1);
    }
    history.push_back(initial_position);

    if (apply_automatic_impasse_if_ready(history, limits, result)) {
        return result;
    }

    while (ply_budget_remains(limits, result.accepted_moves.size())) {
        const Color side = result.final_position.side_to_move();
        Engine& engine = engine_for(side, black_engine, white_engine);
        const SearchLimits& configured_search_limits = search_limits_for(side, limits);
        clock.begin_turn(side);

        bool move_applied = false;
        for (std::uint64_t attempt = 0; attempt_budget_remains(limits, attempt); ++attempt) {
            const SearchLimits search_limits =
                clock.effective_search_limits(side, configured_search_limits);
            const TurnResult turn = run_engine_turn(
                engine,
                result.final_position,
                search_limits
            );

            const ClockChargeResult clock_charge =
                clock.charge(side, turn.decision_time);
            result.clock = clock.snapshot();
            if (clock_charge.time_forfeit) {
                result.outcome = make_win_outcome(
                    opposite(side),
                    GameEndReason::TimeForfeit
                );
                result.stopped_side.reset();
                return result;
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

                Engine& opponent = engine_for(
                    opposite(side),
                    black_engine,
                    white_engine
                );
                const MutualImpasseResponse response =
                    opponent.respond_to_mutual_impasse_offer(result.final_position);
                if (response == MutualImpasseResponse::Accept) {
                    const MutualImpasseResult impasse =
                        adjudicate_mutual_impasse_points(
                            result.final_position,
                            limits.mutual_impasse_policy
                        );
                    result.outcome = mutual_impasse_outcome(impasse);
                    result.stopped_side.reset();
                    return result;
                }
                continue;
            }

            if (turn.status == TurnStatus::IllegalMove) {
                increment_saturating(illegal_counter_for(side, result));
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

    // 管理上の手数上限は未決着（Unresolved）として真の引分・敗北と区別する
    result.outcome = make_unresolved_outcome(GameEndReason::PlyLimit);
    result.stopped_side.reset();
    return result;
}

} // namespace kadoka::shogi::runtime
