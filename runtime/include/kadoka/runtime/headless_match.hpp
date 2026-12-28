#pragma once

#include "kadoka/impasse.hpp"
#include "kadoka/runtime/game_outcome.hpp"
#include "kadoka/runtime/match_clock.hpp"
#include "kadoka/runtime/turn_runner.hpp"

#include <chrono>
#include <cstdint>
#include <optional>
#include <stop_token>
#include <vector>

namespace kadoka::shogi::runtime {

enum class AutomaticImpasseRule : std::uint8_t {
    Disabled,
    Jsa500Moves,
};

/*
{ "責務": { "MatchLimits": "対局の制限（時計、再試行、手数、応答期限、中断要求）を指定する" } }
*/
struct MatchLimits {
    SearchLimits black_search{};
    SearchLimits white_search{};
    // Empty means no official match clock for that side. SearchLimits may
    // still contain an advisory per-search time budget independently.
    std::optional<PlayerTimeControl> black_time_control{};
    std::optional<PlayerTimeControl> white_time_control{};
    // Total Engine::search calls allowed for one side on one ply. A value of 1
    // means an illegal output is not retried. A value of 0 stops immediately.
    std::uint32_t max_engine_attempts_per_turn{3};
    // Safety guard for malformed engines/games that do not reach another
    // adjudicated result. Repetition is checked before this guard is hit.
    std::uint32_t max_plies{512};
    // Default project rules follow current JSA official rules. Tournament or
    // engine-specific environments may disable this and apply their own
    // maximum-move / impasse policy above the runtime.
    AutomaticImpasseRule automatic_impasse_rule{AutomaticImpasseRule::Jsa500Moves};
    // Used only after an explicit offer is accepted by the opponent.
    MutualImpassePolicy mutual_impasse_policy{MutualImpassePolicy::Jsa24Point};
    // 着手1回の応答上限。空なら対局時計だけが期限になる。超過しても時計が無ければ勝敗は付けない。
    std::optional<std::chrono::milliseconds> move_response_timeout{};
    // 合意持将棋の応答上限。超過は拒否扱い。既定値は TIME_CONTROL_V1 の1手10秒。
    std::optional<std::chrono::milliseconds> agreement_response_timeout{std::chrono::seconds{10}};
    // 対局全体の中断要求。
    std::stop_token cancel{};
};

/*
{ "責務": { "MatchResult": "対局の結果と診断（中断した対話の記録を含む）を保持する" } }
*/
struct MatchResult {
    GameOutcome outcome{};
    Position final_position{};
    std::vector<Move> accepted_moves{};
    std::uint32_t black_illegal_outputs{0};
    std::uint32_t white_illegal_outputs{0};
    MatchClockSnapshot clock{};
    // Runtime diagnostic only. Set when execution stops because the side to
    // move could not continue, without implying an official game loss.
    std::optional<Color> stopped_side{};
    // 完了しなかった対話の診断記録（発生順）。
    std::vector<InteractionReport> interruptions{};
};

// Runs a GUI-free match using the same validated runtime path for both engines.
// Only accepted legal moves enter accepted_moves and advance final_position.
[[nodiscard]] MatchResult run_headless_match(Engine& black_engine, Engine& white_engine,
                                             const Position& initial_position, const MatchLimits& limits = {});

/*
{
  "責務": { "run_headless_match": "人・native・外部プロセスの AIBackend を共通の期限・中断契約で対局させる" },
  "処理": [
    "着手は対局時計の残りと move_response_timeout の小さい方を予算にする",
    "合意持将棋の応答は agreement_response_timeout を予算にし、どちらの時計にも加算しない",
    "例外と無応答は対局の中に隔離し、勝敗を付けずに終了する（合意応答は拒否扱い）"
  ],
  "引数": { "black": "先手", "white": "後手", "initial_position": "開始局面", "limits": "対局の制限" },
  "戻り値": { "result": "対局結果と診断" },
  "補足": ["Engine 版は互換のため例外を呼び出し側へ再送出する"]
}
*/
[[nodiscard]] MatchResult run_headless_match(AIBackend& black, AIBackend& white, const Position& initial_position,
                                             const MatchLimits& limits = {});

} // namespace kadoka::shogi::runtime
