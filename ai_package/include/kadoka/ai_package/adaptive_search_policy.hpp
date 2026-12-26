#pragma once

#include "kadoka/ai_package/inference_stop_policy.hpp"
#include "kadoka/engine.hpp"

#include <chrono>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace kadoka::shogi::ai_package {

/*
{
  "責務": {
    "SearchStopMode": "探索の停止モードを表す（time・con・infの3種類）"
  },
  "補足": [
    "to_stringの文字列は安定させる",
    "既定はFull（inf）",
    "Fullは収束や時間による停止を行わない"
  ]
}
*/
enum class SearchStopMode : std::uint8_t {
    Time,
    Convergence,
    Full,
};

/*
{
  "責務": {
    "AdaptiveStopReason": "探索を止めた理由を表す。続行はNone"
  },
  "補足": [
    "to_stringの文字列は安定させる",
    "Convergedは時間モードでは早期終了、収束モードでは通常の停止を指す"
  ]
}
*/
enum class AdaptiveStopReason : std::uint8_t {
    None,
    TimeLimit,
    Converged,
};

/*
{
  "責務": {
    "AdaptiveSearchPolicyErrorCode": "適応探索の方針の検査で起きる失敗の種別を表す"
  },
  "補足": [
    "to_stringの文字列は安定させる",
    "コードの追加は末尾に限る"
  ]
}
*/
enum class AdaptiveSearchPolicyErrorCode : std::uint8_t {
    MissingTimeLimit,
    NonPositiveTimeLimit,
    TimeLimitNotAllowed,
    NodeOrDepthLimitInFull,
    InvalidMinConfidence,
    NegativeScoreDelta,
    ZeroStableIterations,
    InvalidConfidence,
    NullClock,
};

/*
{
  "責務": {
    "AdaptiveSearchPolicyError": "失敗コードと項目名つきの構造化された例外を伝える"
  },
  "フィールド": {
    "code": "失敗の種別",
    "field": "原因の項目名"
  },
  "補足": [
    "std::invalid_argumentを継承する"
  ]
}
*/
class AdaptiveSearchPolicyError : public std::invalid_argument {
  public:
    /* {"責務": {"AdaptiveSearchPolicyError()": "失敗の種別・項目名・説明文から構造化された例外を作る"}, "引数": {"code":
     "失敗の種別", "field": "項目名", "message": "説明文"}} */
    AdaptiveSearchPolicyError(AdaptiveSearchPolicyErrorCode code, std::string field, const std::string& message);

    /*
    {
      "責務": "例外の失敗種別を返す",
      "処理": "保持している種別をそのまま返す",
      "戻り値": "失敗の種別",
      "副作用": "なし"
    }
    */
    [[nodiscard]] AdaptiveSearchPolicyErrorCode code() const noexcept {
        return code_;
    }

    /*
    {
      "責務": "例外の原因となった項目名を返す",
      "処理": "保持している項目名への参照を返す",
      "戻り値": "項目名",
      "副作用": "なし"
    }
    */
    [[nodiscard]] const std::string& field() const noexcept {
        return field_;
    }

  private:
    AdaptiveSearchPolicyErrorCode code_;
    std::string field_;
};

/*
{
  "責務": {
    "to_string": "停止モードを、探索の設定で使う英字の名前へ変換する"
  },
  "引数": {
    "mode": "変換する停止モード"
  },
  "戻り値": {
    "text": "time・con・infのいずれか（未知の値はunknown）"
  }
}
*/
[[nodiscard]] std::string_view to_string(SearchStopMode mode) noexcept;

/*
{
  "責務": {
    "to_string": "停止理由を安定した英字の文字列へ変換する"
  },
  "引数": {
    "reason": "変換する停止理由"
  },
  "戻り値": {
    "text": "英字の名前（未知の値はunknown）"
  }
}
*/
[[nodiscard]] std::string_view to_string(AdaptiveStopReason reason) noexcept;

/*
{
  "責務": {
    "to_string": "失敗コードを安定した英字の文字列へ変換する"
  },
  "引数": {
    "code": "変換する失敗コード"
  },
  "戻り値": {
    "text": "英字の名前（未知の値はunknown）"
  }
}
*/
[[nodiscard]] std::string_view to_string(AdaptiveSearchPolicyErrorCode code) noexcept;

/*
{
  "責務": {
    "ConvergenceConfig": "収束と判定する条件（最小確信度・最大スコア変動・連続安定回数）を保持する"
  },
  "フィールド": {
    "min_confidence": "確信度の下限（0以上1以下、NaN不可）",
    "max_score_delta_cp": "直前との評価値の差の上限（センチポーン、0以上）",
    "stable_iterations": "条件を満たす必要がある連続回数（1以上）"
  },
  "補足": [
    "値は呼び出し側が与える。AIの本体には既定値を埋め込まない",
    "値を省略して作った設定は、検査で拒否される（stable_iterationsが0のため）"
  ]
}
*/
struct ConvergenceConfig {
    double min_confidence{};
    std::int32_t max_score_delta_cp{};
    std::uint32_t stable_iterations{};
};

/*
{
  "責務": {
    "AdaptiveSearchPolicy": "停止モードと、そのモードで使う時間上限・探索上限・収束条件を保持する"
  },
  "フィールド": {
    "mode": "停止モード（既定はFull）",
    "time_limit": "時間上限（Timeでは必須、他では不可）",
    "node_limit": "ノード数の上限（Timeと収束では任意、Fullでは不可）",
    "depth_limit": "深さの上限（Timeと収束では任意、Fullでは不可）",
    "convergence": "収束の条件（Timeの早期終了と収束で使う）"
  },
  "補足": [
    "停止モードを明示し、探索上限が無いことを停止と解釈しない"
  ]
}
*/
struct AdaptiveSearchPolicy {
    SearchStopMode mode{SearchStopMode::Full};
    std::optional<std::chrono::milliseconds> time_limit{};
    std::optional<std::uint64_t> node_limit{};
    std::optional<unsigned> depth_limit{};
    ConvergenceConfig convergence{};
};

/*
{
  "責務": {
    "ConvergenceObservation": "反復1回ごとに探索から得た最善手・評価値・確信度を表す"
  },
  "フィールド": {
    "best_move": "最善手の表現（同一性の比較にだけ使う）",
    "score_cp": "評価値（センチポーン、手番視点）",
    "confidence": "確信度（得られなければnullopt）"
  }
}
*/
struct ConvergenceObservation {
    std::string best_move{};
    std::int32_t score_cp{0};
    std::optional<double> confidence{};
};

/*
{
  "責務": {
    "validate_adaptive_search_policy": "停止モードと、その組み合わせが仕様に合うかを検査し、不正なら構造化された例外を投げる"
  },
  "処理": [
    "1: Timeは正の時間上限と収束条件を求める",
    "2: Convergenceは時間上限を拒否し、収束条件を求める",
    "3: Fullは時間上限・ノード上限・深さ上限をすべて拒否する"
  ],
  "引数": {
    "policy": "検査する方針"
  },
  "副作用": {
    "なし": "方針は変更しない"
  },
  "エラー": {
    "MissingTimeLimit": "Timeで時間上限が無い",
    "NonPositiveTimeLimit": "Timeで時間上限が0以下",
    "TimeLimitNotAllowed": "Convergenceまたは Fullで時間上限を指定",
    "NodeOrDepthLimitInFull": "Fullでノード上限または深さ上限を指定",
    "InvalidMinConfidence": "確信度の下限がNaNまたは0から1の範囲外",
    "NegativeScoreDelta": "評価値の変動の上限が負",
    "ZeroStableIterations": "連続回数が0"
  }
}
*/
void validate_adaptive_search_policy(const AdaptiveSearchPolicy& policy);

/*
{
  "責務": {
    "to_engine_search_limits": "停止モードの方針を、Engine::search が受け取る既存の SearchLimits へ落とす。停止モードを明示したまま既存の制限型へ橋渡しする"
  },
  "処理": [
    "1: validate_adaptive_search_policy で方針を検査する",
    "2: Time は方針の時間上限と対局時計の残り時間のうち短い方を時間上限にする",
    "3: Convergence と Full は時間上限を入れない（対局時計の時間切れ裁定は runtime の責務のまま）",
    "4: Time と Convergence はノード上限と深さ上限を方針の値のまま写す。Full は両方とも空にする"
  ],
  "引数": {
    "policy": "停止モードを含む探索方針",
    "clock_limits": "MatchClock::effective_search_limits(色, SearchLimits{}) が返した対局時計由来の制限。時間上限だけを使う"
  },
  "戻り値": {
    "limits": "Engine::search へ渡す制限。空の項目は制限なしを表す"
  },
  "副作用": {
    "なし": "方針と対局時計由来の制限は変更しない"
  },
  "エラー": {
    "上記の失敗コード": "policy が不正な場合は validate_adaptive_search_policy と同じ AdaptiveSearchPolicyError を投げる"
  },
  "補足": [
    "空の制限は Full では停止条件にならず、探索範囲の読み切りに任せることを表す",
    "対局時計の時間切れは runtime が裁定するため、Full と Convergence の探索へは時間上限として渡さない（仮の値は使わない。#204）"
  ]
}
*/
[[nodiscard]] SearchLimits to_engine_search_limits(const AdaptiveSearchPolicy& policy,
                                                   const SearchLimits& clock_limits);

/*
{
  "責務": {
    "ConvergenceDetector": "最善手の不変・評価値の安定・確信度の下限が連続して満たされた回数を数え、収束を判定する"
  },
  "フィールド": {
    "config": "収束の条件",
    "previous_move": "直前の反復の最善手（無ければnullopt）",
    "previous_score": "直前の反復の評価値（無ければnullopt）",
    "stable": "条件を連続して満たした回数"
  },
  "処理": [
    "1: 確信度が不正（NaNや範囲外）なら例外にし、状態を変えない",
    "2: 初回は比較対象が無いので、安定回数を0にして直前値を記録する",
    "3: 最善手が同じ、評価値の差が上限以下、確信度が下限以上の3条件をすべて満たせば安定回数を増やす",
    "4: 1つでも満たさなければ安定回数を0にする",
    "5: 安定回数が必要回数以上なら収束とする"
  ],
  "副作用": {
    "状態": "観測のたびに直前値と安定回数を更新する"
  },
  "補足": [
    "確信度が無い観測は安定とみなさない",
    "収束は信頼度（confidence）と同義ではない。反復探索が安定して終えられるかを表す"
  ]
}
*/
class ConvergenceDetector {
  public:
    /* {"責務": {"ConvergenceDetector()": "収束の条件を検査して受け取り、状態を空で始める"}, "引数": {"config":
     "収束の条件"}, "エラー": {"（検査と同じ）": "収束の条件が不正"}} */
    explicit ConvergenceDetector(ConvergenceConfig config);

    /*
    {
      "責務": {
        "observe": "1回の反復の観測を取り込み、収束したかを返す"
      },
      "処理": [
        "1: 確信度を検査する",
        "2: 直前の反復と比べて3条件を判定し、安定回数を更新する",
        "3: 安定回数が必要回数以上かを返す"
      ],
      "引数": {
        "observation": "今回の反復の観測"
      },
      "戻り値": {
        "converged": "安定回数が必要回数以上ならtrue"
      },
      "副作用": {
        "状態": "直前値と安定回数を更新する"
      },
      "エラー": {
        "InvalidConfidence": "確信度がNaNまたは0から1の範囲外（状態は変えない）"
      }
    }
    */
    [[nodiscard]] bool observe(const ConvergenceObservation& observation);

    /*
    {
      "責務": {
        "stable_count": "条件を連続して満たした回数を返す"
      },
      "戻り値": {
        "count": "安定回数"
      }
    }
    */
    [[nodiscard]] std::uint32_t stable_count() const noexcept {
        return stable_;
    }

  private:
    ConvergenceConfig config_;
    std::optional<std::string> previous_move_{};
    std::optional<std::int32_t> previous_score_{};
    std::uint32_t stable_{0};
};

/*
{
  "責務": {
    "AdaptiveStopController": "停止モードに従い、時間上限と収束の判定を束ねて停止理由を返す"
  },
  "フィールド": {
    "policy": "検査済みの停止方針",
    "time": "Timeモードの時間判定器（他のモードでは空）",
    "convergence": "Timeと収束モードの収束判定器（Fullでは空）",
    "reason": "停止した理由（続行中はNone）"
  },
  "処理": [
    "1: 生成時に方針を検査し、Timeは時計を必要とする",
    "2: Fullは観測を読まず、常に続行を返す",
    "3: Time・収束は、時間上限と収束を両方評価して結論を出す。両方成立ならTimeLimitを優先する",
    "4: 一度停止したら、以後は同じ理由を返し状態を更新しない"
  ],
  "補足": [
    "Fullは収束・確信度・時間では止まらない。終了は探索の範囲を読み切ったことによる",
    "Timeの早期終了は収束条件の成立で行う"
  ]
}
*/
class AdaptiveStopController {
  public:
    /* {"責務": {"AdaptiveStopController()": "方針を検査し、必要な判定器を作る"}, "引数": {"policy": "停止方針",
     "clock": "時計（Timeモードでは必須、他では使わない）"}, "エラー": {"（検査と同じ）": "方針が不正",
     "NullClock": "Timeモードで時計が空"}, "副作用": {"clock": "Timeモードでは生成時に1回読む"}} */
    AdaptiveStopController(AdaptiveSearchPolicy policy, MillisecondClock clock);

    /*
    {
      "責務": {
        "observe": "1回の反復の観測で停止するかを判定する"
      },
      "処理": [
        "1: 停止済みなら保存した理由を返す",
        "2: Fullなら何もせずNoneを返す",
        "3: Timeは時計を読んで時間上限を判定する",
        "4: Time・収束は収束判定器へ観測を渡す",
        "5: 時間上限が成立していればTimeLimit、収束ならConvergedを返す"
      ],
      "引数": {
        "observation": "今回の反復の観測（Fullでは使わない）"
      },
      "戻り値": {
        "reason": "停止理由（続行はNone）"
      },
      "副作用": {
        "状態": "判定器を更新し、停止したら理由を保存する"
      }
    }
    */
    [[nodiscard]] AdaptiveStopReason observe(const ConvergenceObservation& observation);

    /*
    {
      "責務": {
        "mode": "この方針の停止モードを返す"
      },
      "戻り値": {
        "mode": "停止モード"
      }
    }
    */
    [[nodiscard]] SearchStopMode mode() const noexcept {
        return policy_.mode;
    }

    /*
    {
      "責務": {
        "reason": "これまでに決まった停止理由を返す"
      },
      "戻り値": {
        "reason": "停止理由（続行中はNone）"
      }
    }
    */
    [[nodiscard]] AdaptiveStopReason reason() const noexcept {
        return reason_;
    }

    /*
    {
      "責務": {
        "stable_count": "収束判定の連続安定回数を返す"
      },
      "戻り値": {
        "count": "安定回数（Fullでは0）"
      }
    }
    */
    [[nodiscard]] std::uint32_t stable_count() const noexcept;

  private:
    AdaptiveSearchPolicy policy_;
    std::optional<TimeStopEvaluator> time_{};
    std::optional<ConvergenceDetector> convergence_{};
    AdaptiveStopReason reason_{AdaptiveStopReason::None};
};

/* clang-format off */
}
/* clang-format on */
