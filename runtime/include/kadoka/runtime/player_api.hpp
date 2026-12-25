#pragma once

#include "kadoka/position.hpp"
#include "kadoka/runtime/match_clock.hpp"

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

/*
{
  "責務": "正規の盤面と、プレイヤーに見える持ち時間から、公開用の PlayerObservation を作る",
  "引数": {
    "position": "観測の元になる正規の局面。変更しない",
    "clock": "プレイヤーに見える持ち時間。既定値は全フィールドが null（未設定）の状態"
  },
  "戻り値": {
    "observation": "局面の SFEN、手番、持ち時間を持つ observation"
  },
  "補足": "observation の side_to_move は局面の手番から取る。合法手一覧や王手フラグなどの内部情報は含めない（Issue #84）"
}
*/
[[nodiscard]] PlayerObservation make_player_observation(const Position& position, PlayerClock clock = {});

/*
{
  "責務": "対局時計の残り時間と持ち時間設定から、プレイヤーに見える PlayerClock を作る（対局ループとの接続の口）",
  "引数": {
    "snapshot": "対局時計の残り時間。main の残りが無い側は null として扱う",
    "time_control": "持ち時間と秒読みの設定"
  },
  "戻り値": {
    "clock": "main_ms に残り時間、byoyomi_ms に秒読み設定を入れた PlayerClock。increment_ms と per_move_limit_ms は null"
  },
  "エラー": "残り時間が負の場合は std::invalid_argument を投げる。時間切れは呼び出し側が判定してから渡す",
  "補足": "increment_ms と per_move_limit_ms は時間制御に対応する設定が無いため null とする（仮の値（#84））。秒読みは残りではなく設定値を渡す（仮の値（#84））"
}
*/
[[nodiscard]] PlayerClock make_player_clock(const MatchClockSnapshot& snapshot, const PlayerTimeControl& time_control);

/*
{
  "責務": "プレイヤーの行動を正規の局面へ適用し、受理・拒否の結果を返す",
  "引数": {
    "position": "適用する正規の局面。変更しない",
    "action": "move または resign の行動"
  },
  "戻り値": {
    "application": "結果 ActionResult、受理された手の後の局面（不正な手と投了では空）、投了したかどうか"
  },
  "エラー": {
    "std::invalid_argument": "move 行動に move が無い場合"
  },
  "補足": "合法手生成の結果と一致しない手は illegal / illegal_move とし、局面と手番は変えない。投了は accepted とし、局面は作らない（Issue #84）"
}
*/
[[nodiscard]] NativeActionApplication apply_player_action(const Position& position, const PlayerAction& action);

/*
{
  "責務": "Move を USI の指し手表記（例: 7g7f, P*5e, 2b3c+）へ変換する",
  "引数": {
    "move": "変換する指し手。移動元が無い場合は駒打ちとして扱う"
  },
  "戻り値": {
    "usi": "USI の指し手表記の文字列"
  },
  "エラー": {
    "std::invalid_argument": "移動先や移動元が盤外の場合、打てない駒の場合、打ちで成りを指定した場合"
  },
  "補足": "move_from_usi と往復で一致する（Issue #84）"
}
*/
[[nodiscard]] std::string move_to_usi(const Move& move);

/*
{
  "責務": "USI の指し手表記（例: 7g7f, P*5e, 2b3c+）を Move へ変換する",
  "引数": {
    "usi": "USI の指し手表記。4 文字または 5 文字（末尾 + で成り）、または駒打ち（X*ab の 4 文字）"
  },
  "戻り値": {
    "move": "変換された指し手"
  },
  "エラー": {
    "std::invalid_argument": "文字数、筋・段、駒種、成りの接尾辞が不正な場合"
  },
  "補足": "合法性は判定しない。合法性は apply_player_action が判定する（Issue #84）"
}
*/
[[nodiscard]] Move move_from_usi(std::string_view usi);

/*
{
  "責務": "PlayerObservation を schema v1 の JSON 文字列へ直列化する",
  "引数": {
    "observation": "直列化する observation。sfen と side_to_move が一致している必要がある"
  },
  "戻り値": {
    "json": "schema kadoka.player_observation、version 1 の JSON 文字列"
  },
  "エラー": {
    "std::invalid_argument": "SFEN が不正な場合、side_to_move が SFEN と一致しない場合、持ち時間が負の場合"
  },
  "補足": "時間は整数のミリ秒、欠損は null で表す（Issue #84）"
}
*/
[[nodiscard]] std::string serialize_player_observation(const PlayerObservation& observation);

/*
{
  "責務": "schema v1 の JSON 文字列を PlayerObservation へ逆直列化する",
  "引数": {
    "json": "kadoka.player_observation の JSON 文字列。未知のフィールドは無視する"
  },
  "戻り値": {
    "observation": "復号された observation"
  },
  "エラー": {
    "std::invalid_argument": "JSON 構文、schema、version、必須フィールドの型、SFEN、手番の不一致、持ち時間が不正な場合。重複キーも拒否する"
  },
  "補足": "side_to_move が SFEN の手番と一致しない入力は拒否する（Issue #84）"
}
*/
[[nodiscard]] PlayerObservation deserialize_player_observation(std::string_view json);

/*
{
  "責務": "PlayerAction を schema v1 の JSON 文字列へ直列化する",
  "引数": {
    "action": "直列化する行動。move の場合は move が必要"
  },
  "戻り値": {
    "json": "schema kadoka.player_action、version 1 の JSON 文字列"
  },
  "エラー": {
    "std::invalid_argument": "move 行動に move が無い場合、移動が USI にできない場合"
  },
  "補足": "投了は type が resign の JSON になる（Issue #84）"
}
*/
[[nodiscard]] std::string serialize_player_action(const PlayerAction& action);

/*
{
  "責務": "schema v1 の JSON 文字列を PlayerAction へ逆直列化する",
  "引数": {
    "json": "kadoka.player_action の JSON 文字列。未知のフィールドは無視する"
  },
  "戻り値": {
    "action": "復号された行動"
  },
  "エラー": {
    "std::invalid_argument": "JSON 構文、schema、version、type、move の形式が不正な場合。重複キーも拒否する"
  },
  "補足": "合法性は判定しない（Issue #84）"
}
*/
[[nodiscard]] PlayerAction deserialize_player_action(std::string_view json);

/*
{
  "責務": "ActionResult を schema v1 の JSON 文字列へ直列化する",
  "引数": {
    "result": "直列化する結果。illegal の場合は reason が空でないこと"
  },
  "戻り値": {
    "json": "schema kadoka.action_result、version 1 の JSON 文字列"
  },
  "エラー": {
    "std::invalid_argument": "illegal で reason が無いか空の場合"
  },
  "補足": "accepted は reason を省略できる（Issue #84）"
}
*/
[[nodiscard]] std::string serialize_action_result(const ActionResult& result);

/*
{
  "責務": "schema v1 の JSON 文字列を ActionResult へ逆直列化する",
  "引数": {
    "json": "kadoka.action_result の JSON 文字列。未知のフィールドは無視する"
  },
  "戻り値": {
    "result": "復号された結果"
  },
  "エラー": {
    "std::invalid_argument": "JSON 構文、schema、version、status の値が不正な場合、illegal で reason が無いか空の場合。重複キーも拒否する"
  },
  "補足": "status は accepted または illegal のみ（Issue #84）"
}
*/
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
