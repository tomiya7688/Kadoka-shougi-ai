#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/runtime/ai_backend.hpp"

#include <chrono>
#include <cstdint>
#include <optional>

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
[[nodiscard]] TurnResult run_ai_turn(
    AIBackend& backend,
    const Position& position,
    const SearchLimits& limits = {}
);

// Backwards-compatible native Engine entry point. It is normalized through the
// same AIBackend/TurnRunner path so legality rules do not fork by backend type.
[[nodiscard]] TurnResult run_engine_turn(
    Engine& engine,
    const Position& position,
    const SearchLimits& limits = {}
);

/*
{
  "責務": { "run_ai_turn": "履歴つきの探索要求で AI から指し手を得て、Runtime が検査して適用する" },
  "処理": ["backend.decide(request) の提案を合法手と照合し、状態遷移は Runtime が行う"],
  "引数": {
    "backend": "指し手を提案する AI",
    "request": "探索対象の局面、制限、Runtime の履歴（読み取り専用）"
  },
  "戻り値": { "turn": "手番の結果" },
  "補足": ["履歴は Runtime が保持する canonical history を渡す（#217）"]
}
*/
[[nodiscard]] TurnResult run_ai_turn(
    AIBackend& backend,
    const SearchRequest& request
);

/*
{
  "責務": { "run_engine_turn": "履歴つきの探索要求で既存の Engine から指し手を得る" },
  "処理": ["NativeEngineBackend で包み、履歴つきの run_ai_turn を呼ぶ"],
  "引数": {
    "engine": "探索する Engine",
    "request": "探索対象の局面、制限、Runtime の履歴（読み取り専用）"
  },
  "戻り値": { "turn": "手番の結果" }
}
*/
[[nodiscard]] TurnResult run_engine_turn(
    Engine& engine,
    const SearchRequest& request
);

} // namespace kadoka::shogi::runtime
