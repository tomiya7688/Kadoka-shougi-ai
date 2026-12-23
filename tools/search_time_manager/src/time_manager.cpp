#include "kadoka/search_time/time_manager.hpp"

#include <cmath>
#include <stdexcept>

namespace kadoka::search_time {

namespace {

/* {
  "責務": {"require_unit_interval": "値が有限で0以上1以下であることを検証する"},
  "処理": ["有限性と範囲を確認する"],
  "引数": {"value": "検証する値", "name": "エラー文に出す引数名"},
  "戻り値": [],
  "エラー": {"std::invalid_argument": "非有限値、または0未満か1を超える場合"}
} */
void require_unit_interval(const double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(name);
}

/* {
  "責務": {"require_valid_config": "時間管理の設定が有効な範囲にあることを検証する"},
  "処理": [
    "安全余裕が0以上であることを確認する",
    "比率が0より大きく1以下で、min_soft_ratioがmax_soft_ratio以下であることを確認する",
    "confidence閾値が0以上1以下であることを確認する"
  ],
  "引数": {"config": "検証する設定"},
  "戻り値": [],
  "エラー": {"std::invalid_argument": "いずれかの値が範囲外の場合"}
} */
void require_valid_config(const TimeManagerConfig& config) {
    if (config.safety_margin_ms < 0)
        throw std::invalid_argument("safety_margin_ms");
    if (!std::isfinite(config.min_soft_ratio) || config.min_soft_ratio <= 0.0 || config.min_soft_ratio > 1.0)
        throw std::invalid_argument("min_soft_ratio");
    if (!std::isfinite(config.max_soft_ratio) || config.max_soft_ratio < config.min_soft_ratio ||
        config.max_soft_ratio > 1.0)
        throw std::invalid_argument("max_soft_ratio");
    require_unit_interval(config.confidence_threshold, "confidence_threshold");
}

} /* namespace */

/* {
  "責務": {"begin_time_budget": "残り時間と局面の複雑度から、1手のsoft deadlineとhard deadlineを決定する"},
  "処理": [
    "引数と設定の範囲を検証する",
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
TimeBudget begin_time_budget(const std::int64_t remaining_ms, const double complexity,
                             const std::optional<std::int64_t> search_limit_ms, const TimeManagerConfig& config) {
    if (remaining_ms < 0)
        throw std::invalid_argument("remaining_ms");
    require_unit_interval(complexity, "complexity");
    require_valid_config(config);
    if (search_limit_ms.has_value() && *search_limit_ms <= 0)
        throw std::invalid_argument("search_limit_ms");

    /* 残り時間から安全余裕を引く。残りが余裕以下なら利用可能時間は0 */
    std::int64_t available = remaining_ms - config.safety_margin_ms;
    if (available < 0)
        available = 0;
    /* 探索ごとの上限があれば、それより長くは使わない */
    if (search_limit_ms.has_value() && *search_limit_ms < available)
        available = *search_limit_ms;

    /* 複雑度0で最小比率、複雑度1で最大比率になるよう線形に写す */
    const double ratio = config.min_soft_ratio + (config.max_soft_ratio - config.min_soft_ratio) * complexity;

    TimeBudget budget;
    budget.hard_ms = available;
    /* 小数以下は切り捨て、soft deadlineがhard deadlineを超えないようにする */
    budget.soft_ms = static_cast<std::int64_t>(std::floor(static_cast<double>(available) * ratio));
    return budget;
}

/* {
  "責務": {"decide_iteration_stop": "iteration完了ごとに、続行か停止かとその理由を決定する"},
  "処理": [
    "経過時間と観測値、予算の範囲を検証する",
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
StopDecision decide_iteration_stop(const TimeBudget& budget, const std::int64_t elapsed_ms,
                                   const SearchObservation& observation, const TimeManagerConfig& config) {
    if (budget.soft_ms < 0 || budget.hard_ms < budget.soft_ms)
        throw std::invalid_argument("budget");
    if (elapsed_ms < 0)
        throw std::invalid_argument("elapsed_ms");
    require_unit_interval(observation.confidence, "confidence");
    require_unit_interval(observation.complexity, "complexity");
    require_valid_config(config);

    /* hard deadlineは他の条件より優先して止める */
    if (elapsed_ms >= budget.hard_ms)
        return StopDecision::kHardDeadline;
    /* soft deadline後は、confidenceが十分な時だけ止める */
    if (elapsed_ms >= budget.soft_ms && observation.confidence >= config.confidence_threshold)
        return StopDecision::kSoftConfident;
    return StopDecision::kContinue;
}

} /* namespace kadoka::search_time */
