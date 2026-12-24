#pragma once

#include "kadoka/runtime/match_clock.hpp"

#include <chrono>
#include <cstdint>
#include <optional>
#include <string_view>

namespace kadoka::shogi::runtime {

/*
{
  "責務": "対局時計の種類（持ち手制と一手時間制）を表す",
  "フィールド": {
    "MainTimeOnly": "持ち手制。全体の持ち時間だけを決める。秒読みは 0",
    "PerMove": "一手時間制。一手ごとの時間だけを決める。持ち時間は 0、秒読みに一手の時間を入れる"
  }
}
*/
enum class TimeControlMode : std::uint8_t {
    MainTimeOnly,
    PerMove,
};

/*
{
  "責務": "時計の種類と時間から PlayerTimeControl を作る",
  "処理": "MainTimeOnly は {main_time=duration, byoyomi=0}、PerMove は {main_time=0, byoyomi=duration} を返す",
  "引数": {
    "mode": "時計の種類",
    "duration": "全体の持ち時間、または一手の時間。0 より大きいこと"
  },
  "戻り値": "対応する PlayerTimeControl",
  "エラー": "duration が 0 以下、または mode が不明の場合は std::invalid_argument"
}
*/
[[nodiscard]] PlayerTimeControl make_time_control(TimeControlMode mode, std::chrono::milliseconds duration);

/*
{
  "責務": "時計の種類を設定用の文字列に変換する",
  "処理": "MainTimeOnly は main_time_only、PerMove は per_move を返す",
  "引数": {"mode": "時計の種類"},
  "戻り値": "静的な文字列。不明な値の場合は空文字列"
}
*/
[[nodiscard]] std::string_view to_string(TimeControlMode mode) noexcept;

/*
{
  "責務": "設定用の文字列から時計の種類を読み取る",
  "処理": "main_time_only と per_move だけを受け付ける",
  "引数": {"text": "設定用の文字列"},
  "戻り値": "対応する種類。不明な文字列の場合は std::nullopt"
}
*/
[[nodiscard]] std::optional<TimeControlMode> parse_time_control_mode(std::string_view text) noexcept;

} // namespace kadoka::shogi::runtime
