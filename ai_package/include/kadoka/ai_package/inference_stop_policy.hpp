#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <string_view>

namespace kadoka::shogi::ai_package {

// 停止方針のシリアライズ形式を識別する文字列。
inline constexpr std::string_view kInferenceStopPolicySchema = "kadoka.inference_stop_policy";
// 現在サポートしている版数。これ以外は読み込みを拒否する。
inline constexpr int kInferenceStopPolicyVersion = 1;

/*
{
  "責務": {
    "StopKind": "停止理由の種別（停止しない・時間・推論回数・確信度・取消・収束hook）を表す"
  },
  "補足": [
    "to_stringの文字列は安定させる",
    "Noneは続行を表す",
    "Cancelledは外部の取消要求による停止で、他の全種別より優先する",
    "コードの追加は末尾に限る"
  ]
}
*/
enum class StopKind : std::uint8_t {
    None,
    Time,
    InferenceCount,
    Confidence,
    Cancelled,
    Convergence,
};

/*
{
  "責務": {
    "InferenceStopPolicyErrorCode": "停止方針の入力検査と解析で起きる失敗の種別を表す"
  },
  "補足": [
    "to_stringの文字列は安定させる",
    "コードの追加は末尾に限る"
  ]
}
*/
enum class InferenceStopPolicyErrorCode : std::uint8_t {
    NegativeBudget,
    NegativeMargin,
    MarginExceedsBudget,
    BudgetAndDeadlineConflict,
    MissingTimeLimit,
    ZeroInferenceLimit,
    NaNConfidence,
    ConfidenceOutOfRange,
    InvalidThreshold,
    ZeroConsecutiveChecks,
    NoStopKindEnabled,
    NullClock,
    MalformedJson,
    SchemaMismatch,
    UnsupportedVersion,
    UnknownField,
    InvalidField,
    InputTooLarge,
};

/*
{
  "責務": {
    "InferenceStopPolicyError": "失敗コードと項目名つきの構造化された例外を伝える"
  },
  "フィールド": {
    "code": "失敗の種別",
    "field": "原因の項目名（特定できなければ空）"
  },
  "補足": [
    "std::invalid_argumentを継承する"
  ]
}
*/
class InferenceStopPolicyError : public std::invalid_argument {
  public:
    /* {"責務": {"InferenceStopPolicyError": "失敗の種別・項目名・説明文から構造化された例外を作る"}, "引数": {"code":
     "失敗の種別", "field": "項目名", "message": "説明文"}} */
    InferenceStopPolicyError(InferenceStopPolicyErrorCode code, std::string field, const std::string& message);

    /*
    {
      "責務": "例外の失敗種別を返す",
      "処理": "保持している種別をそのまま返す",
      "戻り値": "失敗の種別",
      "副作用": "なし"
    }
    */
    [[nodiscard]] InferenceStopPolicyErrorCode code() const noexcept {
        return code_;
    }

    /*
    {
      "責務": "例外の原因となった項目名を返す",
      "処理": "保持している項目名への参照を返す",
      "戻り値": "項目名（無い場合は空）",
      "副作用": "なし"
    }
    */
    [[nodiscard]] const std::string& field() const noexcept {
        return field_;
    }

  private:
    InferenceStopPolicyErrorCode code_;
    std::string field_;
};

/*
{
  "責務": {
    "to_string": "停止種別を安定した英字の文字列へ変換する"
  },
  "引数": {
    "kind": "変換する種別"
  },
  "戻り値": {
    "text": "英字の名前（未知の値はunknown）"
  }
}
*/
[[nodiscard]] std::string_view to_string(StopKind kind) noexcept;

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
[[nodiscard]] std::string_view to_string(InferenceStopPolicyErrorCode code) noexcept;

/*
{
  "責務": {
    "StopDecision": "1回の判定結果として、続行か停止か、停止なら種別と理由を表す"
  },
  "フィールド": {
    "stop": "停止するならtrue",
    "kind": "停止理由の種別（続行はNone）",
    "reason": "人が読める理由（続行は空）"
  }
}
*/
struct StopDecision {
    bool stop{false};
    StopKind kind{StopKind::None};
    std::string reason{};

    /* {"責務": {"continue_decision": "停止しない判定を作る"}, "戻り値": {"decision":
     "停止フラグが偽で種別なし・理由なしの判定"}} */
    [[nodiscard]] static StopDecision continue_decision() noexcept;

    /* {"責務": {"stop_decision": "種別と理由を持つ停止の判定を作る"}, "引数": {"kind": "停止理由の種別", "reason":
     "人が読める理由"}, "戻り値": {"decision": "停止の判定"}} */
    [[nodiscard]] static StopDecision stop_decision(StopKind kind, std::string reason);
};

/*
{
  "責務": {
    "TimeStopConfig": "時間停止の予算または絶対期限と、安全余裕を保持する"
  },
  "フィールド": {
    "budget": "開始からの予算（ms、0以上）。deadlineと同時指定不可",
    "deadline": "時計基準の絶対期限（ms）。budgetと同時指定不可",
    "margin": "早めに止めるための余裕（ms、0以上）"
  },
  "補足": [
    "予算指定ではelapsed + margin >= budgetで停止する",
    "期限指定ではnow + margin >= deadlineで停止する"
  ]
}
*/
struct TimeStopConfig {
    std::optional<std::chrono::milliseconds> budget{};
    std::optional<std::chrono::milliseconds> deadline{};
    std::chrono::milliseconds margin{0};
};

/*
{
  "責務": {
    "InferenceCountStopConfig": "推論回数の上限を保持する"
  },
  "フィールド": {
    "max_inferences": "この回数に達したら停止する（1以上）"
  }
}
*/
struct InferenceCountStopConfig {
    std::uint64_t max_inferences{1}; // 仮の値。呼び出し側が必ず指定する #56
};

/*
{
  "責務": {
    "ConfidenceStopConfig": "確信度の閾値と必要な連続回数を保持する"
  },
  "フィールド": {
    "threshold": "閾値（0以上1以下、NaN不可）",
    "consecutive_checks": "閾値以上が連続する必要回数（1以上）"
  },
  "補足": [
    "確信度が渡されない判定は連続を途切れさせる",
    "既定値の1.0と1は仮の値で、閾値の実測（学習と対局評価）後に定義する。#56"
  ]
}
*/
struct ConfidenceStopConfig {
    double threshold{1.0};               // 仮の値。閾値の実測後に定義する #56
    std::uint32_t consecutive_checks{1}; // 仮の値。閾値の実測後に定義する #56
};

/*
{
  "責務": {
    "StopPolicyConfig": "3種類の停止条件を独立に有効・無効化して保持する設定"
  },
  "フィールド": {
    "time": "時間停止（無効はnullopt）",
    "inference": "推論回数停止（無効はnullopt）",
    "confidence": "確信度停止（無効はnullopt）"
  },
  "補足": [
    "少なくとも1種類が有効でなければ拒否する"
  ]
}
*/
struct StopPolicyConfig {
    std::optional<TimeStopConfig> time{};
    std::optional<InferenceCountStopConfig> inference{};
    std::optional<ConfidenceStopConfig> confidence{};
};

/*
{
  "責務": {
    "StopObservation": "1回の判定に渡す推論回数と、任意の確信度を表す"
  },
  "フィールド": {
    "inference_count": "これまでの推論回数",
    "confidence": "今回の確信度（得られなければnullopt）",
    "cancelled": "外部から取消要求が立っているか（trueなら他の条件より優先して停止する）"
  }
}
*/
struct StopObservation {
    std::uint64_t inference_count{0};
    std::optional<double> confidence{};
    bool cancelled{false};
};

/*
{
  "責務": {
    "CancellationFlag": "別スレッドから立てられる取消要求の旗を表す"
  },
  "フィールド": {
    "requested_": "取消要求が立っているか（初期値は偽）"
  },
  "補足": [
    "旗は一度立つと戻らない。取消後に新しい探索を始めるには新しい旗を作る"
  ]
}
*/
class CancellationFlag {
  public:
    /*
    {
      "責務": "取消要求を立てる",
      "処理": "旗を真にする",
      "副作用": "requested_ が true になる"
    }
    */
    void request() noexcept {
        requested_.store(true, std::memory_order_relaxed);
    }

    /*
    {
      "責務": "取消要求が立っているかを返す",
      "処理": "旗の現在値を読む",
      "戻り値": "取消要求が立っていればtrue",
      "副作用": "なし"
    }
    */
    [[nodiscard]] bool requested() const noexcept {
        return requested_.load(std::memory_order_relaxed);
    }

  private:
    std::atomic<bool> requested_{false};
};

/*
{
  "責務": {
    "StopPolicy": "推論や探索ループの停止判定の共通インターフェース"
  },
  "処理": [
    "1: 観測値を受け取る",
    "2: 停止するかどうかの判定を返す"
  ],
  "補足": [
    "実装は判定のたびに内部状態を更新してよい"
  ]
}
*/
class StopPolicy {
  public:
    StopPolicy() = default;
    StopPolicy(const StopPolicy&) = default;
    StopPolicy& operator=(const StopPolicy&) = default;
    StopPolicy(StopPolicy&&) = default;
    StopPolicy& operator=(StopPolicy&&) = default;
    virtual ~StopPolicy() = default;

    /*
    {
      "責務": "観測値から停止の判定を行う",
      "引数": {
        "observation": "推論回数・確信度・取消要求"
      },
      "戻り値": {
        "decision": "停止するか否かの判定"
      },
      "副作用": "実装ごとの内部状態を更新する"
    }
    */
    [[nodiscard]] virtual StopDecision evaluate(const StopObservation& observation) = 0;
};

// 単調増加するミリ秒の時計。テストでは決定的な関数に差し替える。
using MillisecondClock = std::function<std::chrono::milliseconds()>;

/*
{
  "責務": {
    "steady_millisecond_clock": "steady_clockを基にした本番用のミリ秒時計を作る"
  },
  "戻り値": {
    "clock": "呼ぶたびに現在のミリ秒を返す時計"
  },
  "副作用": {
    "なし": "時計の状態は持たない"
  }
}
*/
[[nodiscard]] MillisecondClock steady_millisecond_clock();

/*
{
  "責務": {
    "validate_stop_policy_config": "停止方針の設定が仕様に合うかを検査し、不正なら構造化された例外を投げる"
  },
  "処理": [
    "1: 有効な停止条件が1つ以上あるかを確かめる",
    "2: 時間停止の予算・期限・余裕を検査する",
    "3: 推論回数の上限を検査する",
    "4: 確信度の閾値と連続回数を検査する"
  ],
  "引数": {
    "config": "検査する設定"
  },
  "副作用": {
    "なし": "設定は変更しない"
  },
  "エラー": {
    "NoStopKindEnabled": "3種類すべて無効",
    "NegativeBudget": "予算が負",
    "NegativeMargin": "余裕が負",
    "MarginExceedsBudget": "余裕が予算超過",
    "BudgetAndDeadlineConflict": "予算と期限の同時指定",
    "MissingTimeLimit": "予算も期限も無い",
    "ZeroInferenceLimit": "上限が0",
    "InvalidThreshold": "閾値がNaNまたは範囲外",
    "ZeroConsecutiveChecks": "連続回数が0"
  }
}
*/
void validate_stop_policy_config(const StopPolicyConfig& config);

/*
{
  "責務": {
    "kImplementationInferenceLimit": "inf モードで使う実装上の推論回数の上限（利用者は指定しない）"
  },
  "補足": [
    "JSON の読取が int64 までのため、その最大値を使う。実際の探索で到達しない値である #56",
    "時間と収束を使わない inf モードは、この上限か取消でだけ止まる #56"
  ]
}
*/
inline constexpr std::uint64_t kImplementationInferenceLimit =
    static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()); // 実装上の上限。JSONのint64読取に合わせる #56

/*
{
  "責務": {
    "make_inf_mode_config": "inf モードの設定を作る。時間と確信度は無効のまま、推論回数の上限を実装上の上限にする"
  },
  "処理": [
    "1: 推論回数の上限をkImplementationInferenceLimitにする",
    "2: 時間と確信度は無効にする（収束では止めない）"
  ],
  "戻り値": {
    "config": "inf モードの設定"
  },
  "補足": [
    "他の条件を後から足した場合は、モードを混在させたことになる。その判断は呼び出し側が行う #56"
  ]
}
*/
[[nodiscard]] StopPolicyConfig make_inf_mode_config();

/*
{
  "責務": {
    "TimeStopEvaluator": "時間停止を判定し、生成時の時計の値を開始時刻として記録する"
  },
  "フィールド": {
    "config": "時間停止の設定",
    "clock": "注入された時計",
    "start": "生成時の時計の値"
  },
  "処理": [
    "1: 生成時に時計を1回読み、開始時刻にする",
    "2: 判定時に現在時刻を読み、期限または経過時間で停止を判断する"
  ],
  "エラー": {
    "NullClock": "時計が空"
  },
  "補足": [
    "時計が開始より戻った場合、経過は0とみなす"
  ]
}
*/
class TimeStopEvaluator {
  public:
    /* {"責務": {"TimeStopEvaluator()": "設定と時計を受け取り、時計を1回読んで開始時刻を記録する"}, "引数": {"config":
     "時間停止の設定", "clock": "注入された時計"}, "副作用": {"clock": "生成時に1回呼ぶ"}, "エラー": {"NullClock":
     "時計が空"}} */
    TimeStopEvaluator(TimeStopConfig config, MillisecondClock clock);

    /*
        {
          "責務": {
            "evaluate": "現在時刻で時間停止が成立するかを判定する"
          },
          "処理": [
            "1: 時計を1回読む",
            "2: 期限指定なら絶対時刻と余裕の和で判定する",
            "3: 予算指定なら経過と余裕の和で判定する"
          ],
          "戻り値": {
            "decision": "時間停止の判定"
          },
          "副作用": {
            "clock": "1回呼ぶ"
          }
        }
    */
    [[nodiscard]] StopDecision evaluate();

  private:
    TimeStopConfig config_;
    MillisecondClock clock_;
    std::chrono::milliseconds start_{0};
};

/*
{
  "責務": {
    "InferenceCountStopEvaluator": "推論回数が上限に達したかを判定する"
  },
  "フィールド": {
    "config": "推論回数停止の設定"
  }
}
*/
class InferenceCountStopEvaluator {
  public:
    /* {"責務": {"InferenceCountStopEvaluator()": "推論回数停止の設定を受け取る"}, "引数": {"config":
     "推論回数停止の設定"}} */
    explicit InferenceCountStopEvaluator(InferenceCountStopConfig config);

    /* {"責務": {"evaluate": "観測された推論回数が上限以上かを判定する"}, "処理": ["1: 回数が上限以上なら停止を返す",
     "2: それ以外は続行を返す"], "引数": {"inference_count": "これまでの推論回数"}, "戻り値": {"decision":
     "推論回数停止の判定"}} */
    [[nodiscard]] StopDecision evaluate(std::uint64_t inference_count) const;

  private:
    InferenceCountStopConfig config_;
};

/*
{
  "責務": {
    "ConfidenceStopEvaluator": "確信度が閾値以上の状態が必要回数だけ連続したかを判定し、連続回数を保持する"
  },
  "フィールド": {
    "config": "確信度停止の設定",
    "streak": "現在の閾値以上の連続回数"
  },
  "処理": [
    "1: 確信度が無ければ連続を0にして続行を返す",
    "2: NaNと範囲外は例外にし、状態を変えない",
    "3: 閾値以上なら連続を増やし、必要回数に達したら停止を返す",
    "4: 閾値未満なら連続を0にする"
  ],
  "副作用": {
    "streak": "判定のたびに更新する"
  },
  "エラー": {
    "NaNConfidence": "NaN",
    "ConfidenceOutOfRange": "0から1の範囲外"
  }
}
*/
class ConfidenceStopEvaluator {
  public:
    /* {"責務": {"ConfidenceStopEvaluator()": "確信度停止の設定を受け取り、連続回数を0で始める"}, "引数": {"config":
     "確信度停止の設定"}} */
    explicit ConfidenceStopEvaluator(ConfidenceStopConfig config);

    /*
        {
          "責務": {
            "evaluate": "今回の確信度で停止が成立するかを判定し、連続回数を更新する"
          },
          "処理": [
            "1: 確信度が無ければ連続を0にする",
            "2: NaNと範囲外は例外にし、状態を変えない",
            "3: 閾値以上なら連続を増やし、必要回数で停止する",
            "4: 閾値未満なら連続を0にする"
          ],
          "引数": {
            "confidence": "今回の確信度（無ければnullopt）"
          },
          "戻り値": {
            "decision": "確信度停止の判定"
          },
          "副作用": {
            "streak": "連続回数を更新する"
          },
          "エラー": {
            "NaNConfidence": "NaN",
            "ConfidenceOutOfRange": "0から1の範囲外"
          }
        }
    */
    [[nodiscard]] StopDecision evaluate(const std::optional<double>& confidence);

    /*
    {
      "責務": {
        "streak": "現在の閾値以上の連続回数を返す"
      },
      "戻り値": {
        "streak": "連続回数"
      }
    }
    */
    [[nodiscard]] std::uint32_t streak() const noexcept {
        return streak_;
    }

  private:
    ConfidenceStopConfig config_;
    std::uint32_t streak_{0};
};

/*
{
  "責務": {
    "combine_stop_decisions": "3種類の判定から、固定の優先順位で最初に停止する判定を選ぶ"
  },
  "処理": [
    "1: 時間が停止ならそれを返す",
    "2: 推論回数が停止ならそれを返す",
    "3: 確信度が停止ならそれを返す",
    "4: いずれも停止しなければ続行を返す"
  ],
  "引数": {
    "time": "時間停止の判定",
    "inference": "推論回数停止の判定",
    "confidence": "確信度停止の判定"
  },
  "戻り値": {
    "decision": "選ばれた判定"
  },
  "補足": [
    "優先順位は時間、推論回数、確信度の順に固定する"
  ]
}
*/
[[nodiscard]] StopDecision combine_stop_decisions(const StopDecision& time, const StopDecision& inference,
                                                  const StopDecision& confidence) noexcept;

/*
{
  "責務": {
    "ConvergenceHook": "確信度の閾値以外の収束基準を呼び出し側が差し込む口"
  },
  "引数": {
    "observation": "今回の観測値"
  },
  "戻り値": {
    "converged": "収束したとみなすならtrue"
  },
  "補足": [
    "判定のたびに1回呼ぶため、内部状態を持ってよい",
    "例外はそのままevaluateの呼び出し側へ伝わる"
  ]
}
*/
using ConvergenceHook = std::function<bool(const StopObservation&)>;

/*
{
  "責務": {
    "make_time_mode_config": "time モード（時間だけで止める）の設定を作る"
  },
  "処理": [
    "1: 時間停止だけを有効にする",
    "2: 設定を検査する"
  ],
  "引数": {
    "time": "時間停止の予算または期限と余裕"
  },
  "戻り値": {
    "config": "time モードの設定"
  },
  "エラー": {
    "（検査と同じ）": "時間の設定が不正"
  }
}
*/
[[nodiscard]] StopPolicyConfig make_time_mode_config(TimeStopConfig time);

/*
{
  "責務": {
    "make_con_mode_config": "con モード（収束で止める）の設定を作る"
  },
  "処理": [
    "1: 確信度停止を有効にする",
    "2: 収束しない場合に備え、推論回数の上限を実装上の上限にする",
    "3: 設定を検査する"
  ],
  "引数": {
    "confidence": "閾値と連続回数"
  },
  "戻り値": {
    "config": "con モードの設定"
  },
  "エラー": {
    "（検査と同じ）": "確信度の設定が不正"
  }
}
*/
[[nodiscard]] StopPolicyConfig make_con_mode_config(ConfidenceStopConfig confidence);

/*
{
  "責務": {
    "InferenceStopPolicy": "3種類の停止条件を束ね、判定のたびに全条件を更新して優先順位で結論を出す本体"
  },
  "フィールド": {
    "time": "有効な時間判定器",
    "inference": "有効な推論回数判定器",
    "confidence": "有効な確信度判定器",
    "convergence": "差し込まれた収束hook（無ければ空）"
  },
  "処理": [
    "1: 設定を検査してから有効な判定器だけ作る",
    "2: 判定のたびに有効な3種類すべてを評価する",
    "3: 優先順位で結論を返す"
  ],
  "補足": [
    "早期returnをしないのは、確信度の連続回数を正しく更新するためである"
  ]
}
*/
class InferenceStopPolicy final : public StopPolicy {
  public:
    /* {"責務": {"InferenceStopPolicy()": "設定を検査し、有効な停止条件の判定器を作る"}, "引数": {"config":
     "停止方針の設定", "clock": "時計（時間停止が有効なとき必要）", "convergence":
     "追加の収束hook（省略可。hookだけの設定は拒否する）"}, "エラー": {"（検査と同じ）":
     "設定が不正、または時計が無い"}} */
    InferenceStopPolicy(StopPolicyConfig config, MillisecondClock clock, ConvergenceHook convergence = {});

    /*
        {
          "責務": {
            "evaluate": "観測値で3種類を評価し、優先順位に従って結論を返す"
          },
          "処理": [
            "1: 時間・推論回数・確信度の判定器と収束hookをそれぞれ評価する",
            "2: 取消要求があれば最優先で停止する",
            "3: combine_stop_decisionsで結合し、続行ならhookの結果を反映する"
          ],
          "引数": {
            "observation": "推論回数と確信度"
          },
          "戻り値": {
            "decision": "最終的な判定"
          },
          "副作用": {
            "判定器": "連続回数などの状態を更新する"
          }
        }
    */
    [[nodiscard]] StopDecision evaluate(const StopObservation& observation) override;

    /* {"責務": {"confidence_streak": "確信度の連続回数を返す"}, "戻り値": {"streak":
     "連続回数（確信度停止が無効なら0）"}} */
    [[nodiscard]] std::uint32_t confidence_streak() const noexcept;

  private:
    std::optional<TimeStopEvaluator> time_{};
    std::optional<InferenceCountStopEvaluator> inference_{};
    std::optional<ConfidenceStopEvaluator> confidence_{};
    ConvergenceHook convergence_{};
};

/*
{
  "責務": {
    "serialize_inference_stop_policy": "設定をschemaとversionつきの1行のJSON文字列へ変換する"
  },
  "処理": [
    "1: 設定を検査する",
    "2: schemaとversionを書く",
    "3: 有効な条件をtime, inference, confidenceの順に書く",
    "4: 閾値は往復で同じ値になる最短表記にする"
  ],
  "引数": {
    "config": "直列化する設定"
  },
  "戻り値": {
    "json": "JSON文字列"
  },
  "エラー": {
    "（検査と同じ）": "設定が不正なら同じ例外"
  }
}
*/
[[nodiscard]] std::string serialize_inference_stop_policy(const StopPolicyConfig& config);

/*
{
  "責務": {
    "parse_inference_stop_policy": "schemaとversionを検査しながら、JSON文字列から設定を読み取る"
  },
  "処理": [
    "0: 入力サイズが1MiB以下かを確かめる（超えれば読まずに拒否する）",
    "1: JSONの構文を解析する",
    "2: schemaが一致するかを確かめる",
    "3: versionが1かを確かめる（中身より先に行う）",
    "4: 既知の項目だけを型つきで読む",
    "5: 設定を検証して返す"
  ],
  "引数": {
    "json": "解析するJSON文字列"
  },
  "戻り値": {
    "config": "読み取った設定"
  },
  "エラー": {
    "InputTooLarge": "入力のJSONが1MiBの上限を超える（構文を読む前に拒否する）",
    "MalformedJson": "構文が不正（キーの重複を含む）",
    "SchemaMismatch": "schemaが違う",
    "UnsupportedVersion": "versionが1以外",
    "UnknownField": "未知の項目",
    "InvalidField": "型が合わない",
    "（検査と同じ）": "値が不正"
  },
  "補足": [
    "未知の項目を拒否するのは、誤設定を黙って無視しないためである"
  ]
}
*/
[[nodiscard]] StopPolicyConfig parse_inference_stop_policy(std::string_view json);

} // namespace kadoka::shogi::ai_package
