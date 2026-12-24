#pragma once

#include "kadoka/position.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::shogi::runtime {

inline constexpr std::uint32_t kPlayerApiSchemaVersion = 1;

struct PlayerClockSide {
    std::optional<std::int64_t> main_ms{};
    std::optional<std::int64_t> byoyomi_ms{};
    std::optional<std::int64_t> increment_ms{};
};

struct PlayerClock {
    PlayerClockSide black{};
    PlayerClockSide white{};
    std::optional<std::int64_t> per_move_limit_ms{};
};

struct PlayerObservation {
    std::string sfen{};
    Color side_to_move{Color::Black};
    PlayerClock clock{};
};

enum class PlayerActionType : std::uint8_t {
    Move,
    Resign,
};

struct PlayerAction {
    PlayerActionType type{PlayerActionType::Move};
    std::optional<Move> move{};

    [[nodiscard]] static PlayerAction move_action(Move value);
    [[nodiscard]] static PlayerAction resign_action();
};

enum class ActionResultStatus : std::uint8_t {
    Accepted,
    Illegal,
};

struct ActionResult {
    ActionResultStatus status{ActionResultStatus::Accepted};
    std::optional<std::string> reason{};
};

struct NativeActionApplication {
    ActionResult result{};
    std::optional<Position> next_position{};
    bool resigned{false};
};

[[nodiscard]] PlayerObservation make_player_observation(const Position& position, PlayerClock clock = {});

[[nodiscard]] NativeActionApplication apply_player_action(const Position& position, const PlayerAction& action);

[[nodiscard]] std::string move_to_usi(const Move& move);
[[nodiscard]] Move move_from_usi(std::string_view usi);

[[nodiscard]] std::string serialize_player_observation(const PlayerObservation& observation);
[[nodiscard]] PlayerObservation deserialize_player_observation(std::string_view json);

[[nodiscard]] std::string serialize_player_action(const PlayerAction& action);
[[nodiscard]] PlayerAction deserialize_player_action(std::string_view json);

[[nodiscard]] std::string serialize_action_result(const ActionResult& result);
[[nodiscard]] ActionResult deserialize_action_result(std::string_view json);

/*
{
  "責務": "Player API の JSON に、プレイヤーに見えない内部情報のフィールドが含まれていないか検査する",
  "引数": {
    "json": "検査する UTF-8 の JSON 文字列。オブジェクトと配列を再帰的にたどる"
  },
  "戻り値": {
    "fields": "見つかった禁止フィールドの場所の一覧。場所は '$.clock.black.legal_moves' の形式で、同じ場所は一度だけ現れる。見つからなければ空"
  },
  "エラー": {
    "std::invalid_argument": "JSON の構文が不正な場合"
  },
  "補足": "禁止フィールドは、合法手一覧、王手フラグ、繰り返し履歴、候補手、評価特徴量、探索の制限、対局 ID など、doc/specifications/PLAYER_JSON_AND_GAME_HISTORY.md の『渡さない情報』に対応する。未知のフィールドを無視する通常の読み取りとは別に、送信側の出力を検査するために使う"
}
*/
[[nodiscard]] std::vector<std::string> find_forbidden_player_api_fields(std::string_view json);

} // namespace kadoka::shogi::runtime
