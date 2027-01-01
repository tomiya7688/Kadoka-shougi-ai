#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/types.hpp"

#include <chrono>
#include <optional>

namespace kadoka::shogi::runtime {

struct PlayerTimeControl {
    std::chrono::milliseconds main_time{0};
    std::chrono::milliseconds byoyomi{0};
};

struct MatchClockSnapshot {
    std::optional<std::chrono::milliseconds> black_main_remaining{};
    std::optional<std::chrono::milliseconds> white_main_remaining{};
    std::chrono::nanoseconds black_elapsed{0};
    std::chrono::nanoseconds white_elapsed{0};
};

struct ClockChargeResult {
    bool time_forfeit{false};
    std::chrono::nanoseconds elapsed_this_turn{0};
};

// 持ち時間・秒読みの上限。ナノ秒へ変換しても int64 を超えない最大のミリ秒（#545）。
// 値は floor(INT64_MAX ns / 1e6) = 9223372036854 ms で、約292年に相当する。
inline constexpr std::chrono::milliseconds kMaxMatchClockDuration{9223372036854LL};

class MatchClock {
  public:
    /*
    {
      "責務": { "MatchClock": "先手と後手の対局時計を初期化する" },
      "処理": [
        "各側の時間制御を検証し、持ち時間をナノ秒へ変換する",
        "時計がない側は時間制御なしとして保持する"
      ],
      "引数": {
        "black": "先手の時間制御。空なら先手に公式の時計はない",
        "white": "後手の時間制御。空なら後手に公式の時計はない"
      },
      "戻り値": [],
      "エラー": {
        "std::invalid_argument": "持ち時間または秒読みが負、または kMaxMatchClockDuration を超える"
      },
      "補足": [
        "上限はナノ秒の int64 で表せる範囲に合わせる（#545）",
        "構築後の加算は飽和させ、オーバーフローしない"
      ]
    }
    */
    MatchClock(std::optional<PlayerTimeControl> black, std::optional<PlayerTimeControl> white);

    void begin_turn(Color side) noexcept;

    /*
    {
      "責務": { "effective_search_limits": "残りの公式時間から、この手番の探索の time_limit を求める" },
      "処理": [
        "残り持ち時間と残り秒読みを飽和加算する",
        "切り上げてミリ秒にし、kMaxMatchClockDuration で上限を掛ける",
        "configured.time_limit があれば、より小さい方を採用する"
      ],
      "引数": {
        "side": "探索を行う側",
        "configured": "呼び出し側が設定した探索の上限"
      },
      "戻り値": { "effective": "時計の残りで制限された探索の上限" },
      "補足": [
        "時計がない側は configured をそのまま返す",
        "切り上げは残り時間を超える向きに働くため、最終的な裁定は charge の結果で行う",
        "例外を投げず noexcept である（#545）"
      ]
    }
    */
    [[nodiscard]] SearchLimits effective_search_limits(Color side, const SearchLimits& configured) const noexcept;

    /*
    {
      "責務": { "charge": "指定側の消費時間を計上し、時間切れかどうかを判定する" },
      "処理": [
        "負の消費時間は 0 として扱う",
        "累積の消費時間を飽和加算する",
        "持ち時間を先に消費し、超えた分を秒読みへ回す",
        "秒読みの消費が手番の秒読みを超えたら時間切れとする"
      ],
      "引数": {
        "side": "消費した側",
        "elapsed": "今回の消費時間（ナノ秒）"
      },
      "戻り値": {
        "time_forfeit": "秒読みの消費が上限を超えたかどうか",
        "elapsed_this_turn": "この手番の累積消費時間（飽和後）"
      },
      "副作用": {
        "対局時計の状態": "持ち時間、秒読みの消費、累積の消費時間を更新する"
      },
      "補足": [
        "累積値は std::chrono::nanoseconds::max() で止まり、オーバーフローしない（#545）",
        "再試行の間も計上は引き継がれ、begin_turn でのみ秒読みがリセットされる"
      ]
    }
    */
    [[nodiscard]] ClockChargeResult charge(Color side, std::chrono::nanoseconds elapsed) noexcept;

    [[nodiscard]] MatchClockSnapshot snapshot() const noexcept;

  private:
    struct SideState {
        std::optional<PlayerTimeControl> control{};
        std::chrono::nanoseconds main_remaining{0};
        std::chrono::nanoseconds byoyomi_used_this_turn{0};
        std::chrono::nanoseconds elapsed_this_turn{0};
        std::chrono::nanoseconds total_elapsed{0};
    };

    [[nodiscard]] SideState& side(Color color) noexcept;
    [[nodiscard]] const SideState& side(Color color) const noexcept;
    /*
    {
      "責務": { "make_side": "時間制御から、対局時計の1側の初期状態を作る" },
      "処理": [
        "時間制御がなければ時計なしの状態を返す",
        "持ち時間と秒読みが負、または kMaxMatchClockDuration を超えていないか検証する",
        "持ち時間をナノ秒へ変換する"
      ],
      "引数": { "control": "1側の時間制御。空なら時計なし" },
      "戻り値": { "state": "初期化された1側の状態" },
      "エラー": {
        "std::invalid_argument": "負の値、または kMaxMatchClockDuration を超える値を検出した"
      },
      "補足": [
        "変換前に検証することで、ミリ秒からナノ秒への乗算のオーバーフローを防ぐ（#545）"
      ]
    }
    */
    [[nodiscard]] static SideState make_side(std::optional<PlayerTimeControl> control);

    SideState black_{};
    SideState white_{};
};

} // namespace kadoka::shogi::runtime
