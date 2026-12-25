#include "kadoka/runtime/turn_runner.hpp"

#include "kadoka/movegen.hpp"

#include <algorithm>
#include <chrono>
#include <utility>

namespace kadoka::shogi::runtime {
namespace {

bool same_move(const Move& lhs, const Move& rhs) {
    return lhs.from == rhs.from
        && lhs.to == rhs.to
        && lhs.drop_piece == rhs.drop_piece
        && lhs.promote == rhs.promote;
}

TurnResult validate_and_apply(
    const Position& position,
    const std::vector<Move>& legal_moves,
    SearchResult search_result,
    std::chrono::nanoseconds decision_time) {
    const bool legal = std::any_of(
        legal_moves.begin(),
        legal_moves.end(),
        [&](const Move& legal_move) {
            return same_move(legal_move, search_result.best_move);
        }
    );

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
  "責務": { "run_turn_with_decision": "指し手の提案を取得し、合法性の検査と状態遷移を Runtime が行う共通の経路" },
  "処理": [
    "合法手が無ければ NoLegalMoves を返す",
    "decide を呼び、その所要時間を計測する（手番の時計に含める）",
    "投了・入玉宣言・持将棋の提案は、そのまま対応する状態を返す",
    "通常の指し手は合法手と照合して適用する"
  ],
  "引数": {
    "position": "手番の局面（変更しない）",
    "decide": "指し手の提案を返す呼び出し可能な値"
  },
  "戻り値": { "turn": "手番の結果" },
  "補足": ["局面の正本は Runtime が持ち、提案側は局面を変更できない"]
}
*/
template <class Decide>
TurnResult run_turn_with_decision(const Position& position, Decide&& decide) {
    const auto legal_moves = generate_legal_moves(position);
    if (legal_moves.empty()) {
        return TurnResult{TurnStatus::NoLegalMoves, std::nullopt, std::nullopt};
    }

    const auto decision_started = std::chrono::steady_clock::now();
    SearchResult decision = decide();
    const auto decision_time = std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now() - decision_started
    );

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

    return validate_and_apply(
        position,
        legal_moves,
        std::move(decision),
        decision_time
    );
}

} // namespace

/*
{
  "責務": { "run_ai_turn": "局面と制限から指し手の提案を得て、Runtime が検査して適用する（履歴なし）" },
  "処理": ["backend.decide(position, limits) を呼び、共通の経路 run_turn_with_decision で検査する"],
  "引数": {
    "backend": "指し手を提案する AI",
    "position": "手番の局面（変更しない）",
    "limits": "探索の制限"
  },
  "戻り値": { "turn": "手番の結果" }
}
*/
TurnResult run_ai_turn(
    AIBackend& backend,
    const Position& position,
    const SearchLimits& limits) {
    return run_turn_with_decision(position, [&]() { return backend.decide(position, limits); });
}

/*
{
  "責務": { "run_ai_turn": "履歴つきの探索要求から指し手の提案を得て、Runtime が検査して適用する" },
  "処理": ["backend.decide(request) を呼び、共通の経路 run_turn_with_decision で検査する"],
  "引数": {
    "backend": "指し手を提案する AI",
    "request": "探索対象の局面、制限、Runtime の履歴（読み取り専用。寿命は呼び出し側が保証する）"
  },
  "戻り値": { "turn": "手番の結果" },
  "補足": ["request.position は履歴の末尾と一致している必要がある（不一致は backend 側で std::invalid_argument）"]
}
*/
TurnResult run_ai_turn(
    AIBackend& backend,
    const SearchRequest& request) {
    return run_turn_with_decision(request.position, [&]() { return backend.decide(request); });
}

/*
{
  "責務": { "run_engine_turn": "既存の Engine から指し手を得て、履歴なしで Runtime の経路に通す" },
  "処理": ["NativeEngineBackend で包み、run_ai_turn(backend, position, limits) を呼ぶ"],
  "引数": {
    "engine": "探索する Engine",
    "position": "手番の局面",
    "limits": "探索の制限"
  },
  "戻り値": { "turn": "手番の結果" }
}
*/
TurnResult run_engine_turn(
    Engine& engine,
    const Position& position,
    const SearchLimits& limits) {
    NativeEngineBackend backend{engine};
    return run_ai_turn(backend, position, limits);
}

/*
{
  "責務": { "run_engine_turn": "履歴つきの探索要求で Engine から指し手を得て、Runtime の経路に通す" },
  "処理": ["NativeEngineBackend で包み、run_ai_turn(backend, request) を呼ぶ"],
  "引数": {
    "engine": "探索する Engine",
    "request": "探索対象の局面、制限、Runtime の履歴"
  },
  "戻り値": { "turn": "手番の結果" }
}
*/
TurnResult run_engine_turn(
    Engine& engine,
    const SearchRequest& request) {
    NativeEngineBackend backend{engine};
    return run_ai_turn(backend, request);
}

} // namespace kadoka::shogi::runtime
