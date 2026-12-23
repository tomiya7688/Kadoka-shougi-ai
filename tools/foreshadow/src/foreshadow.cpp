#include "kadoka/foreshadow/foreshadow.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kadoka::foreshadow {

namespace {

/*
{
  "責務": { "require_finite": "値が有限であることを確認し、違えば例外にする" },
  "引数": { "value": "確認する値", "name": "エラー文に出す名前" },
  "エラー": "値が非有限なら std::invalid_argument"
}
*/
void require_finite(const double value, const char* name) {
    if (!std::isfinite(value)) {
        throw std::invalid_argument(std::string(name) + " must be finite");
    }
}

/*
{
  "責務": { "require_unit_interval": "重要度など、0以上1以下の有限値であることを確認する" },
  "引数": { "value": "確認する値", "name": "エラー文に出す名前" },
  "エラー": "範囲外または非有限なら std::invalid_argument"
}
*/
void require_unit_interval(const double value, const char* name) {
    require_finite(value, name);
    if (value < 0.0 || value > 1.0) {
        throw std::invalid_argument(std::string(name) + " must be in [0, 1]");
    }
}

/*
{
  "責務": { "validate_config": "伏線評価の設定の値域を検査する" },
  "処理": [
    "1: 遅延の下限は1以上、上限は下限以上にする",
    "2: 重み・幅は有限で0以上にする",
    "3: 標本数の下限は1以上にする"
  ],
  "引数": { "config": "検査する設定" },
  "戻り値": { "ok": "検査を通れば何も返さない" },
  "エラー": "値域外なら std::invalid_argument"
}
*/
void validate_config(const ForeshadowConfig& config) {
    if (config.min_delay < 1 || config.max_delay < config.min_delay) {
        throw std::invalid_argument("delay window must satisfy 1 <= min_delay <= max_delay");
    }
    require_finite(config.immediate_lambda, "immediate_lambda");
    require_finite(config.unsoundness_weight, "unsoundness_weight");
    require_finite(config.sound_epsilon, "sound_epsilon");
    require_finite(config.near_equal_epsilon, "near_equal_epsilon");
    if (config.immediate_lambda < 0.0 || config.unsoundness_weight < 0.0 || config.sound_epsilon < 0.0 ||
        config.near_equal_epsilon < 0.0) {
        throw std::invalid_argument("weights and epsilons must be >= 0");
    }
    if (config.min_samples < 1) {
        throw std::invalid_argument("min_samples must be >= 1");
    }
}

/*
{
  "責務": { "validate_trace": "着手の記録の値域と、事象が着手より後であることを検査する" },
  "処理": [
    "1: 着手識別子が空でないことを確認する",
    "2: 即効果が有限であることを確認する",
    "3: 各比較について事象の手数が着手より後で、重要度と価値が値域内かを確認する"
  ],
  "引数": { "trace": "検査する着手の記録" },
  "戻り値": { "ok": "検査を通れば何も返さない" },
  "エラー": "値域外なら std::invalid_argument"
}
*/
void validate_trace(const MoveCreditTrace& trace) {
    if (trace.move_id.empty()) {
        throw std::invalid_argument("move_id must not be empty");
    }
    require_finite(trace.immediate_effect, "immediate_effect");
    for (const CounterfactualObservation& observation : trace.observations) {
        if (observation.event.ply <= trace.ply) {
            throw std::invalid_argument("future event must come after the move");
        }
        require_unit_interval(observation.event.importance, "importance");
        require_finite(observation.actual_value, "actual_value");
        require_finite(observation.counterfactual_value, "counterfactual_value");
    }
}

} // namespace

// 遅延の係数は区間の内側で遅いほど大きくなる。上限を超えた遅延は価値を0にする。
double delay_preference(const std::size_t delay, const ForeshadowConfig& config) {
    validate_config(config);
    if (delay == 0) {
        throw std::invalid_argument("delay must be >= 1");
    }
    if (delay < config.min_delay || delay > config.max_delay) {
        return 0.0;
    }
    const double numerator = static_cast<double>(delay - config.min_delay + 1);
    const double denominator = static_cast<double>(config.max_delay - config.min_delay + 1);
    return numerator / denominator;
}

// 反事実の比較ごとに因果と遅延の係数を掛け、即効性の罰則と安全性の罰則を引く。
ForeshadowBreakdown score_move(const MoveCreditTrace& trace, const double strength_gap, const ForeshadowConfig& config,
                               const double unsoundness_weight) {
    validate_config(config);
    validate_trace(trace);
    require_finite(strength_gap, "strength_gap");
    require_finite(unsoundness_weight, "unsoundness_weight");
    if (strength_gap < 0.0 || unsoundness_weight < 0.0) {
        throw std::invalid_argument("strength_gap and unsoundness_weight must be >= 0");
    }

    ForeshadowBreakdown breakdown;
    breakdown.move_id = trace.move_id;

    // 正の寄与の中で最も早い手数と、寄与が最大の手数を記録する。
    double best_contribution = 0.0;
    for (const CounterfactualObservation& observation : trace.observations) {
        if (observation.samples < config.min_samples) {
            ++breakdown.rejected_observations;
            continue;
        }
        const double credit = observation.actual_value - observation.counterfactual_value;
        breakdown.counterfactual_gap = std::max(breakdown.counterfactual_gap, credit);
        const std::size_t delay = observation.event.ply - trace.ply;
        const double contribution = observation.event.importance * credit * delay_preference(delay, config);
        breakdown.delayed_contribution += contribution;
        if (contribution > 0.0) {
            if (!breakdown.first_effective_ply.has_value() || observation.event.ply < *breakdown.first_effective_ply) {
                breakdown.first_effective_ply = observation.event.ply;
            }
            if (contribution > best_contribution) {
                best_contribution = contribution;
                breakdown.peak_effective_ply = observation.event.ply;
            }
        }
    }

    // 即効性は正の即効果だけに罰則を掛け、遅延寄与とは別の値として残す。
    breakdown.immediate_penalty = config.immediate_lambda * std::max(0.0, trace.immediate_effect);
    breakdown.foreshadowness = breakdown.delayed_contribution - breakdown.immediate_penalty;
    breakdown.unsoundness_penalty = unsoundness_weight * strength_gap;
    breakdown.foreshadow_score = breakdown.foreshadowness - breakdown.unsoundness_penalty;
    return breakdown;
}

// 安全下限の内側の候補だけを対象に、伏線スコアが最大の手を選ぶ。同点は先の候補を選ぶ。
ForeshadowSelection select_foreshadow_move(std::span<const CandidateEvaluation> candidates,
                                           const ForeshadowPreset preset, const ForeshadowConfig& config) {
    validate_config(config);
    if (candidates.empty()) {
        throw std::invalid_argument("candidates must not be empty");
    }
    double best_eval = candidates.front().strong_eval;
    for (const CandidateEvaluation& candidate : candidates) {
        require_finite(candidate.strong_eval, "strong_eval");
        validate_trace(candidate.trace);
        best_eval = std::max(best_eval, candidate.strong_eval);
    }

    // pure は安全下限を持たず、罰則の重みも 0 にする。sound と near_equal は下限の幅で候補を絞る。
    const bool has_floor = preset != ForeshadowPreset::pure;
    const double epsilon = preset == ForeshadowPreset::near_equal ? config.near_equal_epsilon : config.sound_epsilon;
    const double weight = has_floor ? config.unsoundness_weight : 0.0;
    const double threshold = best_eval - epsilon;

    ForeshadowSelection selection;
    bool has_chosen = false;
    for (const CandidateEvaluation& candidate : candidates) {
        if (has_floor && candidate.strong_eval < threshold) {
            ++selection.excluded_by_floor;
            continue;
        }
        ForeshadowBreakdown breakdown = score_move(candidate.trace, best_eval - candidate.strong_eval, config, weight);
        if (!has_chosen || breakdown.foreshadow_score > selection.chosen.foreshadow_score) {
            selection.chosen = std::move(breakdown);
            has_chosen = true;
        }
    }
    selection.found = has_chosen;
    return selection;
}

} // namespace kadoka::foreshadow
