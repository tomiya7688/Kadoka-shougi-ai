#include "kadoka/runtime/turn_runner.hpp"

#include "kadoka/movegen.hpp"

#include <algorithm>
#include <chrono>
#include <utility>

namespace kadoka::shogi::runtime {
namespace {

bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from && lhs.to == rhs.to && lhs.drop_piece == rhs.drop_piece && lhs.promote == rhs.promote;
}

TurnResult validate_and_apply(const Position& position, const std::vector<Move>& legal_moves,
                              SearchResult search_result, std::chrono::nanoseconds decision_time) {
    const bool legal = std::any_of(legal_moves.begin(), legal_moves.end(), [&](const Move& legal_move) {
        return same_move(legal_move, search_result.best_move);
    });

    if (!legal) {
        return TurnResult{
            TurnStatus::IllegalMove,
            std::move(search_result),
            std::nullopt,
            decision_time,
        };
    }

    const Position next = position.after_move(search_result.best_move);
    return TurnResult{
        TurnStatus::MoveApplied,
        std::move(search_result),
        next,
        decision_time,
    };
}

/*
{
  "責務": { "resolve_decision": "応答済みの決定を1手の結果へ変換する" },
  "処理": ["投了・入玉宣言・合意申し出は局面を進めず返し、指し手は合法性を検証する"],
  "引数": { "position": "局面", "legal_moves": "合法手", "decision": "決定", "decision_time": "計測時間" },
  "戻り値": { "result": "1手の結果" }
}
*/
TurnResult resolve_decision(const Position& position, const std::vector<Move>& legal_moves, SearchResult decision,
                            std::chrono::nanoseconds decision_time) {
    if (decision.action == EngineAction::Resign) {
        return TurnResult{
            TurnStatus::Resigned,
            std::move(decision),
            std::nullopt,
            decision_time,
        };
    }
    if (decision.action == EngineAction::DeclareEnteringKing) {
        return TurnResult{
            TurnStatus::EnteringKingDeclaration,
            std::move(decision),
            std::nullopt,
            decision_time,
        };
    }
    if (decision.action == EngineAction::OfferMutualImpasse) {
        return TurnResult{
            TurnStatus::MutualImpasseOffered,
            std::move(decision),
            std::nullopt,
            decision_time,
        };
    }

    return validate_and_apply(position, legal_moves, std::move(decision), decision_time);
}

} // namespace

/*
{ "責務": { "run_ai_turn": "期限指定なしで1手を実行する" }, "引数": { "backend": "相手", "position": "局面", "limits": "制限" }, "戻り値": { "result": "1手の結果" } }
*/
TurnResult run_ai_turn(AIBackend& backend, const Position& position, const SearchLimits& limits) {
    const auto legal_moves = generate_legal_moves(position);
    if (legal_moves.empty()) {
        return TurnResult{TurnStatus::NoLegalMoves, std::nullopt, std::nullopt};
    }

    const auto decision_started = std::chrono::steady_clock::now();
    SearchResult decision = backend.decide(position, limits);
    const auto decision_time =
        std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - decision_started);

    return resolve_decision(position, legal_moves, std::move(decision), decision_time);
}

/*
{
  "責務": { "run_ai_turn_bounded": "期限・中断・例外隔離つきで1手を実行する" },
  "処理": [
    "合法手が無ければ相手を呼ばず NoLegalMoves を返す",
    "予算があれば time_limit を予算以下にする",
    "decide_within を共通契約で呼び、Completed の応答だけを合法性検証する"
  ],
  "引数": { "backend": "相手", "position": "局面", "limits": "探索の制限", "options": "予算と中断要求" },
  "戻り値": { "result": "停止理由と1手の結果" }
}
*/
BoundedTurnResult run_ai_turn_bounded(AIBackend& backend, const Position& position, const SearchLimits& limits,
                                      const InteractionOptions& options) {
    BoundedTurnResult result;
    const auto legal_moves = generate_legal_moves(position);
    if (legal_moves.empty()) {
        result.turn = TurnResult{TurnStatus::NoLegalMoves, std::nullopt, std::nullopt};
        return result;
    }

    SearchLimits bounded = limits;
    if (options.budget.has_value()) {
        const auto budget = std::chrono::ceil<std::chrono::milliseconds>(*options.budget);
        if (!bounded.time_limit.has_value() || budget < *bounded.time_limit) {
            bounded.time_limit = budget;
        }
    }

    auto outcome = run_interaction(InteractionKind::Decision, options, [&](const InteractionContext& context) {
        return backend.decide_within(position, bounded, context);
    });
    result.stop = outcome.stop;
    result.elapsed = outcome.elapsed;
    result.error = std::move(outcome.error);
    result.exception = outcome.exception;
    if (outcome.value.has_value()) {
        result.turn = resolve_decision(position, legal_moves, std::move(*outcome.value), outcome.elapsed);
    }
    return result;
}

TurnResult run_engine_turn(Engine& engine, const Position& position, const SearchLimits& limits) {
    NativeEngineBackend backend{engine};
    return run_ai_turn(backend, position, limits);
}

} // namespace kadoka::shogi::runtime
