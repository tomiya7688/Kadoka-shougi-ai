#include "kadoka/runtime/headless_match.hpp"

#include "kadoka/impasse.hpp"
#include "kadoka/repetition.hpp"
#include "kadoka/runtime/impasse_outcome.hpp"
#include "kadoka/terminal.hpp"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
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

/* {
  "責務": {"attempt_allowed": "1手番の Engine::search 呼び出し回数が上限内かを判定する"},
  "処理": ["1: 上限が無制限（std::nullopt）なら常に許可する", "2: 有限なら attempt が上限未満か比べる"],
  "引数": {"attempt": "これまでの呼び出し回数（0始まり）", "limits": "対局の上限"},
  "戻り値": {"allowed": "次の呼び出しを許可するなら true"},
  "副作用": [],
  "エラー": {},
  "補足": ["attempt は 64bit で数え、無制限の再試行でも桁あふれしない"]
} */
bool attempt_allowed(std::uint64_t attempt, const MatchLimits& limits) {
    if (!limits.max_engine_attempts_per_turn.has_value()) {
        return true;
    }
    return attempt < static_cast<std::uint64_t>(*limits.max_engine_attempts_per_turn);
}

/* {
  "責務": {"ply_limit_reached": "確定した手数が管理上の手数上限に達したかを判定する"},
  "処理": ["1: 手数上限が無制限なら false を返す", "2: 有限なら確定手数が上限以上かを比べる"],
  "引数": {"accepted_plies": "確定した手数", "limits": "対局の上限"},
  "戻り値": {"reached": "上限に達していれば true"},
  "副作用": [],
  "エラー": {},
  "補足": ["無制限は 0 手と同じ意味にしない。500手規則の判定は別に行う"]
} */
bool ply_limit_reached(std::size_t accepted_plies, const MatchLimits& limits) {
    if (!limits.max_plies.has_value()) {
        return false;
    }
    return accepted_plies >= static_cast<std::size_t>(*limits.max_plies);
}

/* {
  "責務": {"admin_time_limit_expired": "管理上の実行時間（壁時計）が上限に達したかを判定する（#548）"},
  "処理": [
    "1: admin_time_limit が空なら期限なしとして false を返す",
    "2: 開始からの経過時間が上限以上なら true を返す"
  ],
  "引数": {
    "limits": "対局の上限（admin_time_limit を含む）",
    "started": "対局開始時刻（steady_clock）"
  },
  "戻り値": {"expired": "上限に達していれば true"},
  "副作用": [],
  "エラー": {},
  "補足": ["0 は開始直後に期限切れになる。cancel_requested は呼ばない", "公式時計とは独立"]
} */
bool admin_time_limit_expired(const MatchLimits& limits, std::chrono::steady_clock::time_point started) {
    if (!limits.admin_time_limit.has_value()) {
        return false;
    }
    const auto elapsed = std::chrono::steady_clock::now() - started;
    return elapsed >= *limits.admin_time_limit;
}

/* {
  "責務": {"cancellation_requested": "管理上の停止要求（停止関数または実行時間の超過）が出ているかを問い合わせる"},
  "処理": [
    "1: 停止要求関数があれば呼び出し、true なら停止とする",
    "2: 管理上の実行時間が設定されていて、開始からの経過がそれ以上なら停止とする（#548）",
    "3: どちらでもなければ要求なしとする"
  ],
  "引数": {
    "limits": "対局の上限（cancel_requested と admin_time_limit を含む）",
    "started": "対局開始時刻（steady_clock）"
  },
  "戻り値": {"requested": "停止要求があれば true"},
  "副作用": ["cancel_requested を1回呼び出す（設定がある時）"],
  "エラー": {},
  "補足": ["公式の終局を判定した後に呼ぶ。正式終局はキャンセルより優先する", "実行時間は壁時計で、公式時計とは独立"]
} */
bool cancellation_requested(const MatchLimits& limits, std::chrono::steady_clock::time_point started) {
    if (limits.cancel_requested && limits.cancel_requested()) {
        return true;
    }
    return admin_time_limit_expired(limits, started);
}

/* {
  "責務": {"increment_saturating": "不正着手数を上限で飽和させて増やす"},
  "処理": ["1: 最大値未満なら1増やす", "2: 最大値なら据え置く"],
  "引数": {"counter": "増やす対象のカウンタ"},
  "戻り値": [],
  "副作用": {"counter": "最大値未満の時だけ1増える"},
  "エラー": {},
  "補足": ["無制限の再試行で uint32 が桁あふれしないようにする"]
} */
void increment_saturating(std::uint32_t& counter) {
    if (counter < std::numeric_limits<std::uint32_t>::max()) {
        ++counter;
    }
}

/* {
  "責務": {"mark_cancelled": "管理上の停止要求で対局を Unresolved として確定する"},
  "処理": ["1: 結果を Unresolved（Cancelled）にする", "2: 停止した手番を記録する"],
  "引数": {"side": "停止時に手番だった側", "result": "確定させる対局結果"},
  "戻り値": [],
  "副作用": {"result": "outcome と stopped_side を書き換える"},
  "エラー": {},
  "補足": ["真の引分・敗北ではない。勝敗の集計では Unresolved として扱う"]
} */
void mark_cancelled(Color side, MatchResult& result) {
    result.outcome = make_unresolved_outcome(GameEndReason::Cancelled);
    result.stopped_side = side;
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
    // 管理上の実行時間の起点（#548）。公式時計とは別に壁時計で数える。
    const auto started = std::chrono::steady_clock::now();

    MatchClock clock{limits.black_time_control, limits.white_time_control};
    result.clock = clock.snapshot();

    std::vector<Position> history;
    history.push_back(initial_position);

    if (apply_automatic_impasse_if_ready(history, limits, result)) {
        return result;
    }

    while (!ply_limit_reached(result.accepted_moves.size(), limits)) {
        const Color side = result.final_position.side_to_move();
        // 実行時間の超過は、この手番の探索を始める前に確かめる（#548）。
        if (admin_time_limit_expired(limits, started)) {
            mark_cancelled(side, result);
            return result;
        }
        Engine& engine = engine_for(side, black_engine, white_engine);
        const SearchLimits& configured_search_limits = search_limits_for(side, limits);
        clock.begin_turn(side);

        bool move_applied = false;
        for (std::uint64_t attempt = 0; attempt_allowed(attempt, limits); ++attempt) {
            const SearchLimits search_limits = clock.effective_search_limits(side, configured_search_limits);
            const TurnResult turn = run_engine_turn(engine, result.final_position, search_limits);

            const ClockChargeResult clock_charge = clock.charge(side, turn.decision_time);
            result.clock = clock.snapshot();
            if (clock_charge.time_forfeit) {
                result.outcome = make_win_outcome(opposite(side), GameEndReason::TimeForfeit);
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
                // 合意持将棋の申し出は、局面が合意の条件を満たす時だけ相手に確かめる。
                if (limits.mutual_impasse_enabled && is_mutual_impasse_agreement_position(result.final_position)) {
                    Engine& opponent = engine_for(opposite(side), black_engine, white_engine);
                    const MutualImpasseResponse response =
                        opponent.respond_to_mutual_impasse_offer(result.final_position);
                    if (response == MutualImpasseResponse::Accept) {
                        const MutualImpasseResult impasse =
                            adjudicate_mutual_impasse_points(result.final_position, limits.mutual_impasse_policy);
                        result.outcome = mutual_impasse_outcome(impasse);
                        result.stopped_side.reset();
                        return result;
                    }
                }

                // 受理されなかった申し出は、再試行の前に停止要求を確かめる。
                if (cancellation_requested(limits, started)) {
                    mark_cancelled(side, result);
                    return result;
                }
                continue;
            }

            if (turn.status == TurnStatus::IllegalMove) {
                // 不正着手は履歴に入れず、時計だけ消費した上で再試行する。
                increment_saturating(illegal_counter_for(side, result));
                if (cancellation_requested(limits, started)) {
                    mark_cancelled(side, result);
                    return result;
                }
                continue;
            }

            // 着手を確定する前に、その着手で起きる正式終局を仮の履歴で判定する（#543）。
            // 正式終局があれば停止要求より優先し、無ければ停止要求で合法手を破棄する。
            // 履歴への追加は一時的に行い、停止する時だけ取り除く（履歴の複製をしない）。
            history.push_back(*turn.next_position);
            const RepetitionResult next_repetition = adjudicate_repetition(history);
            const bool repetition_ended = next_repetition.status == RepetitionStatus::Draw ||
                                          repetition_loser(next_repetition.status).has_value();
            const bool impasse_ended = limits.automatic_impasse_rule != AutomaticImpasseRule::Disabled &&
                                       adjudicate_500_move_impasse(history) == Move500ImpasseStatus::Replay;
            if (!repetition_ended && !impasse_ended && cancellation_requested(limits, started)) {
                history.pop_back();
                mark_cancelled(side, result);
                return result;
            }

            result.accepted_moves.push_back(turn.search_result->best_move);
            result.final_position = *turn.next_position;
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

namespace {

/* {
  "責務": {"limit_text": "任意の上限を、無制限は unlimited、有限は十進数の文字列にする"},
  "処理": ["1: 値が無ければ unlimited を返す", "2: 値があれば十進数で書く"],
  "引数": {"value": "記録する上限（std::nullopt は無制限）"},
  "戻り値": {"text": "JSON 風の値として使う文字列（引用符なし）"},
  "副作用": [],
  "エラー": {},
  "補足": ["0 は無制限ではなく 0 と書く"]
} */
std::string limit_text(const std::optional<std::uint32_t>& value) {
    if (!value.has_value()) {
        return "\"unlimited\"";
    }
    return std::to_string(*value);
}

/* {
  "責務": {"admin_time_limit_text": "管理上の実行時間を、無制限は unlimited、有限はミリ秒の十進数にする（#548）"},
  "処理": ["1: 値が無ければ \"unlimited\" を返す", "2: 値があればミリ秒の十進数を返す"],
  "引数": {"value": "記録する実行時間（std::nullopt は無制限）"},
  "戻り値": {"text": "JSON 風の値として使う文字列（引用符を含む）"},
  "副作用": [],
  "エラー": {},
  "補足": ["0 は無制限ではなく 0 と書く"]
} */
std::string admin_time_limit_text(const std::optional<std::chrono::milliseconds>& value) {
    if (!value.has_value()) {
        return "\"unlimited\"";
    }
    return std::to_string(value->count());
}

/* {
  "責務": {"rule_name": "500手規則の種類を固定の英字名にする"},
  "処理": ["1: 無効なら disabled を返す", "2: JSA 500手規則なら jsa_500_moves を返す"],
  "引数": {"rule": "500手規則の種類"},
  "戻り値": {"name": "記録用の英字名"},
  "副作用": [],
  "エラー": {"std::invalid_argument": "未知の列挙値の時"},
  "補足": ["列挙値の追加時は記録名も追加し、既存の名前は変えない"]
} */
std::string rule_name(AutomaticImpasseRule rule) {
    switch (rule) {
    case AutomaticImpasseRule::Disabled:
        return "disabled";
    case AutomaticImpasseRule::Jsa500Moves:
        return "jsa_500_moves";
    }
    throw std::invalid_argument("unknown AutomaticImpasseRule");
}

/* {
  "責務": {"policy_name": "合意持将棋の点数方針を固定の英字名にする"},
  "処理": ["1: 方針ごとに固定の英字名を返す"],
  "引数": {"policy": "合意持将棋の点数方針"},
  "戻り値": {"name": "記録用の英字名"},
  "副作用": [],
  "エラー": {"std::invalid_argument": "未知の列挙値の時"},
  "補足": ["列挙値の追加時は記録名も追加し、既存の名前は変えない"]
} */
std::string policy_name(MutualImpassePolicy policy) {
    switch (policy) {
    case MutualImpassePolicy::Jsa24Point:
        return "jsa_24_point";
    case MutualImpassePolicy::Tournament27PointReplayTie:
        return "tournament_27_point_replay_tie";
    case MutualImpassePolicy::Tournament27PointWhiteWinsTie:
        return "tournament_27_point_white_wins_tie";
    }
    throw std::invalid_argument("unknown MutualImpassePolicy");
}

} // namespace

std::string describe_match_limits(const MatchLimits& limits) {
    std::string text = "{\"schema\":\"match_limits.v1\"";
    text += ",\"max_engine_attempts_per_turn\":" + limit_text(limits.max_engine_attempts_per_turn);
    text += ",\"max_plies\":" + limit_text(limits.max_plies);
    text += ",\"admin_time_limit_ms\":" + admin_time_limit_text(limits.admin_time_limit);
    text += ",\"automatic_impasse_rule\":\"" + rule_name(limits.automatic_impasse_rule) + "\"";
    text += ",\"mutual_impasse_enabled\":";
    text += limits.mutual_impasse_enabled ? "true" : "false";
    text += ",\"mutual_impasse_policy\":\"" + policy_name(limits.mutual_impasse_policy) + "\"}";
    return text;
}

std::string match_limits_hash(const MatchLimits& limits) {
    // FNV-1a 64bit。設定の識別に使い、改ざん検出には使わない。
    constexpr std::uint64_t kOffsetBasis = 14695981039346656037ULL;
    constexpr std::uint64_t kPrime = 1099511628211ULL;
    std::uint64_t hash = kOffsetBasis;
    for (const char byte : describe_match_limits(limits)) {
        hash ^= static_cast<std::uint8_t>(byte);
        hash *= kPrime;
    }

    static constexpr char kDigits[] = "0123456789abcdef";
    std::string hex(16, '0');
    for (std::size_t i = 0; i < 16; ++i) {
        hex[15 - i] = kDigits[(hash >> (4 * i)) & 0xFU];
    }
    return "fnv1a64:" + hex;
}

} // namespace kadoka::shogi::runtime
