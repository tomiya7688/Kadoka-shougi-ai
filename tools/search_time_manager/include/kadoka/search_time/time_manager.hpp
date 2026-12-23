#pragma once

#include <cstdint>
#include <optional>

namespace kadoka::search_time {

/* {
  "責務": {"TimeManagerConfig": "予算配分と打ち切り判断に使う安全余裕・比率・閾値を保持する"},
  "フィールド": {
    "safety_margin_ms": "hard deadlineから差し引く安全余裕（ミリ秒、0以上）。既定値50msは実測前の目安（#206）",
    "min_soft_ratio": "複雑度0の時のsoft deadlineの比率（0より大きく1以下）。既定値0.2は仕様未確定のため、実測後に調整する（#206）",
    "max_soft_ratio": "複雑度1の時のsoft deadlineの比率（min_soft_ratio以上1以下）。既定値0.6も同じく仕様未確定の目安で、実測後に調整する（#206）",
    "confidence_threshold": "soft deadline到達後に打ち切るために必要なconfidence（0以上1以下）。既定値0.7は仕様未確定の目安で、実測後に調整する（#206）"
  },
  "補足": ["時計は持たず、残り時間と経過時間は呼び出し側（Runtime / MatchClock）から受け取る"]
} */
struct TimeManagerConfig {
    std::int64_t safety_margin_ms = 50; /* 既定値50ms（#206） */
    double min_soft_ratio = 0.2;        /* 既定値0.2（#206） */
    double max_soft_ratio = 0.6;        /* 既定値0.6（#206） */
    double confidence_threshold = 0.7;  /* 既定値0.7（#206） */
};

/* {
  "責務": {"TimeBudget": "1手の探索に割り当てた soft deadline と hard deadline を保持する"},
  "フィールド": {
    "soft_ms": "十分考えたと判断して、confidenceが高ければ終了してよい時刻（経過ミリ秒、0以上）",
    "hard_ms": "絶対に超えてはいけない停止境界（経過ミリ秒、soft_ms以上）"
  }
} */
struct TimeBudget {
    std::int64_t soft_ms = 0;
    std::int64_t hard_ms = 0;
};

/* {
  "責務": {"SearchObservation": "1 iteration完了時点の探索状態を、打ち切り判断と記録のために保持する"},
  "フィールド": {
    "completed_depth": "完了したiterationの深さ（ply）",
    "best_score": "最善手の評価値（centipawn）",
    "second_score": "次点手の評価値（centipawn）",
    "best_move": "最善手を表す呼び出し側の識別子（記録用）",
    "confidence": "探索安定性から得たconfidence（0以上1以下）",
    "complexity": "局面の複雑度（0以上1以下）"
  },
  "補足": ["打ち切りの判定に使うのはconfidenceだけで、他の項目は記録とtelemetry用"]
} */
struct SearchObservation {
    std::uint32_t completed_depth = 0;
    std::int64_t best_score = 0;
    std::int64_t second_score = 0;
    std::uint32_t best_move = 0;
    double confidence = 0.0;
    double complexity = 0.0;
};

/* {
  "責務": {"StopDecision": "iteration完了後に探索を続けるか、どの理由で止めるかを表す"},
  "処理": [],
  "補足": [
    "kContinue: 続ける",
    "kSoftConfident: soft deadline到達後で、confidenceが閾値以上のため終了する",
    "kHardDeadline: hard deadlineに到達したため終了する。探索中のiterationは呼び出し側が破棄する"
  ]
} */
enum class StopDecision {
    kContinue,
    kSoftConfident,
    kHardDeadline,
};

/* {
  "責務": {"begin_time_budget": "残り時間と局面の複雑度から、1手のsoft deadlineとhard deadlineを決定する"},
  "処理": [
    "残り時間から安全余裕を差し引き、指定があれば探索ごとの上限と比べて利用可能時間を決める",
    "複雑度を比率の範囲へ線形に写し、soft deadlineを利用可能時間に掛けて求める",
    "hard deadlineに利用可能時間を入れて返す"
  ],
  "引数": {
    "remaining_ms": "Runtimeが管理する残り時間（ミリ秒、0以上）",
    "complexity": "局面の複雑度（0以上1以下）",
    "search_limit_ms": "探索ごとの時間上限（ミリ秒、正）。無い場合は残り時間だけで決める",
    "config": "安全余裕と比率。省略時は既定値"
  },
  "戻り値": {"budget": "soft_msとhard_ms（0以上、soft_ms <= hard_ms）"},
  "エラー": {"std::invalid_argument": "残り時間が負、複雑度が範囲外、探索上限が0以下、設定が範囲外の場合"},
  "補足": ["残り時間が安全余裕以下なら、利用可能時間は0になる"]
} */
TimeBudget begin_time_budget(std::int64_t remaining_ms, double complexity,
                             std::optional<std::int64_t> search_limit_ms = std::nullopt,
                             const TimeManagerConfig& config = {});

/* {
  "責務": {"decide_iteration_stop": "iteration完了ごとに、続行か停止かとその理由を決定する"},
  "処理": [
    "経過時間と観測値の範囲を検証する",
    "経過時間がhard deadline以上なら kHardDeadline を返す",
    "経過時間がsoft deadline以上かつconfidenceが閾値以上なら kSoftConfident を返す",
    "それ以外は kContinue を返す"
  ],
  "引数": {
    "budget": "begin_time_budgetで得た予算",
    "elapsed_ms": "探索開始からの経過時間（ミリ秒、0以上）",
    "observation": "直後に完了したiterationの観測値",
    "config": "confidenceの閾値。省略時は既定値"
  },
  "戻り値": {"decision": "続行または停止の理由"},
  "エラー": {"std::invalid_argument": "経過時間が負、confidenceや複雑度が範囲外、予算が不正な場合"},
  "補足": ["hard deadlineは判定より優先する。時計の取得頻度と安全余裕は呼び出し側の責務"]
} */
StopDecision decide_iteration_stop(const TimeBudget& budget, std::int64_t elapsed_ms,
                                   const SearchObservation& observation, const TimeManagerConfig& config = {});

} /* namespace kadoka::search_time */
