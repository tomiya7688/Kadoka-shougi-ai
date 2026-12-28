#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/runtime/ai_backend.hpp"

#include <chrono>
#include <cstdint>
#include <exception>
#include <optional>
#include <string>

namespace kadoka::shogi::runtime {

enum class TurnStatus : std::uint8_t {
    MoveApplied,
    IllegalMove,
    Resigned,
    EnteringKingDeclaration,
    MutualImpasseOffered,
    NoLegalMoves,
};

struct TurnResult {
    TurnStatus status{TurnStatus::NoLegalMoves};
    std::optional<SearchResult> search_result{};
    std::optional<Position> next_position{};
    // Wall-clock time spent inside AIBackend::decide(). Core move generation
    // and validation are intentionally excluded from the player's clock.
    std::chrono::nanoseconds decision_time{0};
};

// Generic Runtime path for native, process, script, dynamic-library or network
// adapters. The backend only proposes a result; this function owns legal-move
// validation and authoritative state transition.
[[nodiscard]] TurnResult run_ai_turn(AIBackend& backend, const Position& position, const SearchLimits& limits = {});

/*
{
  "責務": { "BoundedTurnResult": "期限つき1手の結果" },
  "フィールド": {
    "stop": "停止理由",
    "turn": "Completed の場合だけ持つ1手の結果",
    "elapsed": "decide_within の実測時間",
    "error": "例外の説明",
    "exception": "送出された例外"
  }
}
*/
struct BoundedTurnResult {
    InteractionStop stop{InteractionStop::Completed};
    std::optional<TurnResult> turn{};
    std::chrono::nanoseconds elapsed{0};
    std::string error{};
    std::exception_ptr exception{};
};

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
[[nodiscard]] BoundedTurnResult run_ai_turn_bounded(AIBackend& backend, const Position& position,
                                                    const SearchLimits& limits, const InteractionOptions& options);

// Backwards-compatible native Engine entry point. It is normalized through the
// same AIBackend/TurnRunner path so legality rules do not fork by backend type.
[[nodiscard]] TurnResult run_engine_turn(Engine& engine, const Position& position, const SearchLimits& limits = {});

} // namespace kadoka::shogi::runtime
