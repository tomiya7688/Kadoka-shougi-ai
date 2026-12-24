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

/*
{
  "責務": { "apply_terminal_position_if_decided": "局面の手番側が詰まされているか、合法手がないかを単一局面から裁定する" },
  "処理": [
    "adjudicate_terminal_position で単一局面の終局事実を得る",
    "Checkmate なら相手の勝ちとして結果を設定する",
    "NoLegalMoves なら未解決の合法手なしとして結果と停止側（手番側）を設定する",
    "Ongoing なら結果を変更せず false を返す"
  ],
  "引数": {
    "position": "裁定する局面（着手直後の局面または初期局面）",
    "result": "終局と判定した場合に書き込む対局結果"
  },
  "戻り値": { "bool": "終局を設定した場合 true、継続する場合 false" },
  "補足": [
    "engine は呼び出さない",
    "時計は消費しない",
    "合法手がない非詰みは勝敗に変換しない"
  ]
}
*/
bool apply_terminal_position_if_decided(const Position& position, MatchResult& result) {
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

/*
{
  "責務": { "apply_repetition_if_decided": "受理済みの局面履歴の末尾を千日手として裁定する" },
  "処理": [
    "adjudicate_repetition で履歴に依存する千日手の事実を得る",
    "通常の千日手なら ReplayRequired の Repetition を設定する",
    "連続王手の千日手なら王手をかけた側の敗北として PerpetualCheckViolation を設定する",
    "それ以外なら結果を変更せず false を返す"
  ],
  "引数": {
    "history": "初期局面と受理済みの局面の履歴。末尾を裁定する",
    "result": "終局と判定した場合に書き込む対局結果"
  },
  "戻り値": { "bool": "終局を設定した場合 true、継続する場合 false" },
  "補足": ["詰みの裁定の後に呼ぶ", "自動持将棋より前に判定する"]
}
*/
bool apply_repetition_if_decided(const std::vector<Position>& history, MatchResult& result) {
    const RepetitionResult repetition = adjudicate_repetition(history);
    if (repetition.status == RepetitionStatus::Draw) {
        result.outcome = make_replay_outcome(GameEndReason::Repetition);
        result.stopped_side.reset();
        return true;
    }

    if (const std::optional<Color> loser = repetition_loser(repetition.status); loser.has_value()) {
        result.outcome = make_win_outcome(opposite(*loser), GameEndReason::PerpetualCheckViolation);
        result.stopped_side.reset();
        return true;
    }

    return false;
}

/*
{
  "責務": { "adjudicate_settled_state": "初期局面および着手直後の局面に対し、共通の終局裁定を優先順に適用する" },
  "処理": [
    "末尾局面の詰み・合法手なしを裁定する",
    "千日手（通常・連続王手）を裁定する",
    "JSA の 500手規則を裁定する",
    "いずれも該当しなければ対局を継続する"
  ],
  "引数": {
    "history": "初期局面と受理済みの局面の履歴。末尾が現在の局面",
    "limits": "自動持将棋規則などの裁定設定",
    "result": "終局と判定した場合に書き込む対局結果"
  },
  "戻り値": { "bool": "終局を設定した場合 true、継続する場合 false" },
  "補足": [
    "優先順は 詰み・合法手なし → 千日手 → 500手規則 である",
    "管理上限（max_plies）は、この裁定で決着しなかった場合にだけ適用される"
  ]
}
*/
bool adjudicate_settled_state(
    const std::vector<Position>& history,
    const MatchLimits& limits,
    MatchResult& result) {
    if (apply_terminal_position_if_decided(history.back(), result)) {
        return true;
    }

    if (apply_repetition_if_decided(history, result)) {
        return true;
    }

    return apply_automatic_impasse_if_ready(history, limits, result);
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
    history.reserve(static_cast<std::size_t>(limits.max_plies) + 1);
    history.push_back(initial_position);

    if (adjudicate_settled_state(history, limits, result)) {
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

        if (adjudicate_settled_state(history, limits, result)) {
            return result;
        }
    }

    result.outcome = make_unresolved_outcome(GameEndReason::PlyLimit);
    result.stopped_side.reset();
    return result;
}

} // namespace kadoka::shogi::runtime
