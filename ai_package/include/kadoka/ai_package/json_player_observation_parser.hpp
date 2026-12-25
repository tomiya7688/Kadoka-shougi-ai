#pragma once

#include "kadoka/ai_package/observation.hpp"

#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>

namespace kadoka::shogi::ai_package {

/*
{
  "責務": { "PlayerObservationParseError": "PlayerObservation の JSON・version・値の不備を AI Package 内で統一した例外として表す" },
  "補足": ["JSON 構文エラー、schema / version の不一致、必須項目の欠損、不正な SFEN や時間値は、すべてこの型で報告する (#88)"]
}
*/
class PlayerObservationParseError : public std::runtime_error {
  public:
    explicit PlayerObservationParseError(std::string message) : std::runtime_error(std::move(message)) {}
};

/*
{
  "責務": { "JsonPlayerObservationParser": "Kadoka PlayerObservation JSON を検証し、AI Package の内部盤面へ変換する reference 経路を提供する" },
  "処理": ["runtime の deserialize_player_observation で schema・version・必須項目・SFEN・時間値を検証する", "ObservedGameState に正規化する", "InternalBoardConverter へ渡す"],
  "補足": ["JSON は観測入力の1形式であり、探索内部の盤面表現を強制しない (#88)", "画面認識入力も同じ ObservedGameState を作れば InternalBoardConverter 以降を再利用できる (#88)"]
}
*/
class JsonPlayerObservationParser {
  public:
    /*
    {
      "責務": { "parse": "JSON を検証し、ObservedGameState に正規化する" },
      "処理": ["PlayerObservation として検証する", "ObservedGameState へ変換する"],
      "引数": { "json": "PlayerObservation の JSON 文字列" },
      "戻り値": { "state": "正規化済みの観測状態" },
      "エラー": { "PlayerObservationParseError": "構文・schema・version・必須項目・値の不備" }
    }
    */
    [[nodiscard]] ObservedGameState parse(std::string_view json) const;

    /*
    {
      "責務": { "parse_into": "JSON を検証し、呼び出し側の InternalBoardConverter へ正規化済みの状態を渡す" },
      "処理": ["parse で検証と正規化を行う", "converter.assign_observed_state を呼ぶ", "変換失敗を PlayerObservationParseError にする"],
      "引数": { "json": "PlayerObservation の JSON 文字列", "converter": "変換先の内部盤面" },
      "副作用": { "converter": "検証に成功した場合のみ内部盤面を更新する" },
      "エラー": { "PlayerObservationParseError": "JSON の不備、または内部変換の失敗" },
      "補足": ["JSON はこの経路の外へ残らない。保持したい場合は具象 converter が選ぶ"]
    }
    */
    void parse_into(std::string_view json, InternalBoardConverter& converter) const;

    /*
    {
      "責務": { "parse_reference": "JSON を検証し、プロジェクトの Position を使う reference 内部盤面を返す" },
      "処理": ["parse_into を ReferenceInternalBoard に対して行う", "初期化済みの盤面を返す"],
      "引数": { "json": "PlayerObservation の JSON 文字列" },
      "戻り値": { "board": "盤面・持ち駒・手番・時間を復元した reference 内部盤面" },
      "エラー": { "PlayerObservationParseError": "JSON の不備、または内部変換の失敗" }
    }
    */
    [[nodiscard]] ReferenceInternalBoard parse_reference(std::string_view json) const;
};

} // namespace kadoka::shogi::ai_package
