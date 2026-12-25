#include "kadoka/runtime/headless_match.hpp"

#include "kadoka/impasse.hpp"
#include "kadoka/runtime/impasse_outcome.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/terminal.hpp"

#include <cstddef>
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

/*
{
  "責務": { "apply_terminal_position_if_ready": "局面の詰みと合法手なしを Core の裁定で判定し、終局が確定した時だけ結果を書き込む" },
  "処理": [
    "adjudicate_terminal_position で手番側の局面を判定する",
    "詰みなら手番側の負けとして Checkmate を書き込む",
    "合法手なしで詰みでなければ NoLegalMoves を未解決として書き込み、停止側に手番側を入れる"
  ],
  "引数": {
    "position": "終局を判定する正準の局面",
    "result": "終局時に outcome と stopped_side を書き込む先"
  },
  "戻り値": { "bool": "終局を確定した場合 true、継続する場合 false" },
  "副作用": { "result": "終局が確定した時だけ outcome と stopped_side を変更する" },
  "補足": [
    "初期局面と、受理された各手の直後の局面の両方で呼ぶ",
    "最終許容手数で詰ませた場合も、ply 上限より先に Checkmate として裁定する"
  ]
}
*/
bool apply_terminal_position_if_ready(const Position& position, MatchResult& result) {
    // 詰みや合法手なしは、手数や試行回数より先に局面の事実として裁定する
    const TerminalPositionResult terminal = adjudicate_terminal_position(position);
    if (terminal.status == TerminalPositionStatus::Checkmate) {
        result.outcome = make_win_outcome(*terminal.winner, GameEndReason::Checkmate);
        result.stopped_side.reset();
        return true;
    }
    if (terminal.status == TerminalPositionStatus::NoLegalMoves) {
        result.outcome = make_unresolved_outcome(GameEndReason::NoLegalMoves);
        result.stopped_side = position.side_to_move();
        return true;
    }
    return false;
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

/*
{
  "責務": { "run_headless_match": "2つの Engine を正準の局面履歴の上で対局させ、終局結果を MatchResult に集約する" },
  "処理": [
    "初期局面の詰みと合法手なしを裁定する",
    "初期局面の500手規則を裁定する",
    "max_plies 未満の間、手番ごとに Engine の決定を検証して指し手を受理する",
    "受理した手の直後に詰みと合法手なしを裁定する",
    "千日手、連続王手の千日手、500手規則の順に裁定する",
    "終局が確定しなければ max_plies で PlyLimit として止める"
  ],
  "引数": {
    "black_engine": "先手の Engine",
    "white_engine": "後手の Engine",
    "initial_position": "対局開始局面",
    "limits": "試行回数、手数上限、時計、規則の設定"
  },
  "戻り値": { "result": "終局結果、最終局面、受理手、不正出力の回数、時計の状態を含む MatchResult" },
  "補足": [
    "裁定の優先順は 詰み、千日手、連続王手の千日手、500手規則、PlyLimit の順",
    "PlyLimit は未決着の時だけ使い、最終手で確定した終局は PlyLimit にしない",
    "max_plies=0 や max_engine_attempts_per_turn=0 でも、初期局面の終局は先に裁定する"
  ]
}
*/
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
    history.reserve(static_cast<std::size_t>(limits.max_plies) + 1);
    history.push_back(initial_position);

    // 初期局面の終局は、手数上限や試行回数より先に裁定する
    if (apply_terminal_position_if_ready(initial_position, result)) {
        return result;
    }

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

        // 受理手の直後の詰みを、千日手や手数上限より先に裁定する（最終許容手の詰みを含む）
        if (apply_terminal_position_if_ready(result.final_position, result)) {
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
