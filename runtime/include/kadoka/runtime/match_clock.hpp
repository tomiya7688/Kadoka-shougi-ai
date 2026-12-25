#pragma once

#include "kadoka/engine.hpp"
#include "kadoka/types.hpp"

#include <chrono>
#include <optional>

namespace kadoka::shogi::runtime {

/*
{
  "責務": { "kMaxClockInput": "持ち時間と秒読みとして受け付ける 1 つあたりの上限を表す" },
  "処理": [
    "上限を ns に換算しても、持ち時間と秒読みの和が int64 の範囲内に収まる値にする",
    "上限は仮の値（#545）で、確定には測定と仕様判断が必要"
  ],
  "補足": [
    "値は INT64_MAX ns の 1/4 を ms に切り捨てた値（仮の値（#545））",
    "MatchClock の構築時に、この値を超える main_time または byoyomi は std::invalid_argument になる"
  ]
}
*/
inline constexpr std::chrono::milliseconds kMaxClockInput{2305843009213LL}; // 仮の値（#545）

/*
{
  "責務": { "PlayerTimeControl": "1 側の公式の持ち時間と秒読みを表す" },
  "フィールド": {
    "main_time": "対局全体の持ち時間（0 以上、kMaxClockInput 以下）",
    "byoyomi": "手番ごとの秒読み（0 以上、kMaxClockInput 以下）"
  }
}
*/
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

/*
{
  "責務": { "MatchClock": "両側の公式の対局時計を管理し、時間切れ負けを判定する" },
  "フィールド": {
    "black_": "先手の時計の状態（持ち時間、今の手番の秒読み使用量、累積時間）",
    "white_": "後手の時計の状態（持ち時間、今の手番の秒読み使用量、累積時間）"
  },
  "処理": [
    "コンストラクタで両側の入力を検査し、持ち時間を ns に換算する",
    "begin_turn で手番の開始時に今の手番の計上をリセットする",
    "charge で経過時間を持ち時間から先に消費し、超えた分を秒読みに計上する",
    "累積値は飽和加算で、オーバーフローさせずに上限で止める"
  ],
  "補足": [
    "不正・拒否された試行の間は begin_turn を呼ばないため、同じ手番の計上が続く",
    "時間切れ判定は charge の戻り値で返す"
  ]
}
*/
class MatchClock {
  public:
    /*
    {
      "責務": { "MatchClock": "先手と後手の時計の初期状態を作る" },
      "処理": [
        "各側の PlayerTimeControl を make_side で検査し、状態を作る",
        "空の optional の側は公式の時計を持たない状態にする"
      ],
      "引数": {
        "black": "先手の持ち時間と秒読み、空なら時計なし",
        "white": "後手の持ち時間と秒読み、空なら時計なし"
      },
      "戻り値": [],
      "エラー": {
        "std::invalid_argument": "持ち時間または秒読みが負、または kMaxClockInput を超える"
      }
    }
    */
    MatchClock(std::optional<PlayerTimeControl> black, std::optional<PlayerTimeControl> white);

    /*
    {
      "責務": { "begin_turn": "指定側の新しい手番の計上をリセットする" },
      "処理": [
        "今の手番の秒読み使用量を 0 にする",
        "今の手番の経過時間を 0 にする"
      ],
      "引数": { "side": "手番を始める側" },
      "戻り値": [],
      "副作用": { "指定側の計上": "今の手番の値だけを 0 にする。持ち時間と累積時間は変えない" },
      "補足": [
        "例外を投げない",
        "不正な試行の再試行では呼ばない（同じ手番の時計が続く）"
      ]
    }
    */
    void begin_turn(Color side) noexcept;

    /*
    {
      "責務": { "effective_search_limits": "残りの公式の時間から、探索の実効的な time_limit を求める" },
      "処理": [
        "時計のない側は configured をそのまま返す",
        "残りの持ち時間と残りの秒読みを加算し、ms に切り上げる",
        "configured.time_limit と比べて小さい方を実効値にする"
      ],
      "引数": {
        "side": "探索する側",
        "configured": "設定された探索上限"
      },
      "戻り値": { "effective": "実効的な探索上限。time_limit は残り時間の切り上げ値以下" },
      "補足": [
        "const で、時計の状態を変えない",
        "残りの持ち時間と秒読みは kMaxClockInput の 2 倍以下のため、加算はオーバーフローしない"
      ]
    }
    */
    [[nodiscard]] SearchLimits effective_search_limits(Color side, const SearchLimits& configured) const;

    /*
    {
      "責務": { "charge": "指定側に経過時間を計上し、時間切れかどうかを返す" },
      "処理": [
        "負の経過時間は 0 として扱う",
        "累積時間と今の手番の経過時間を飽和加算する",
        "時計がない側は時間切れにならない",
        "持ち時間を先に消費し、残りを今の手番の秒読み使用量へ飽和加算する",
        "今の手番の秒読み使用量が秒読みを超えたら時間切れにする"
      ],
      "引数": {
        "side": "計上する側",
        "elapsed": "今回計上する経過時間。負なら 0 として扱う"
      },
      "戻り値": {
        "time_forfeit": "今の手番の秒読み使用量が秒読みを超えたら true",
        "elapsed_this_turn": "今の手番の経過時間（飽和加算後）"
      },
      "副作用": { "指定側の時計": "持ち時間、今の手番の秒読み使用量、経過時間を更新する" },
      "補足": [
        "例外を投げない（noexcept）",
        "飽和加算の上限は std::chrono::nanoseconds::max() で、それ以上は積み上がらない",
        "上限に達した後の計上は、時間切れの判定を変えない（上限のまま超過を検出する）"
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
    [[nodiscard]] static SideState make_side(std::optional<PlayerTimeControl> control);

    SideState black_{};
    SideState white_{};
};

} // namespace kadoka::shogi::runtime
