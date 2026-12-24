#include "kadoka/sennichite_objective.hpp"

#include "kadoka/repetition.hpp"

#include <cmath>
#include <stdexcept>
#include <string>

namespace kadoka::shogi {
namespace {

// 確率の合計が 1 からずれてよい許容差（丸め誤差の吸収）。
constexpr double kProbabilitySumTolerance = 1e-6;
// 連続王手の反則サイクルに与える罰則。#356 の未確定値で、スコアの桁に合わせた。
constexpr double kPerpetualCheckPenalty = 1.0;
// Stable と判定するスコアの下限。#356 の未確定値で、既存の確率判定の桁（0.5）に合わせた。
constexpr double kStableScoreThreshold = 0.5;
// 後手の勝ちの重み。#356 の未確定値で、STRICT の条件 w_draw > w_win を満たす桁（1 と 0.5）に合わせた。
constexpr double kGoteWinWeight = 0.5;

// 値が [0, 1] の有限な確率であることを検査する。
/*
{
  "責務": { "require_probability": "値が [0, 1] の有限な確率であることを検査する" },
  "引数": { "value": "検査する値", "name": "エラー文に出す名前" },
  "エラー": { "std::invalid_argument": "範囲の外、または非有限のとき" }
}
*/
void require_probability(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0 || value > 1.0) {
        throw std::invalid_argument(std::string(name) + " must be a finite probability in [0, 1]");
    }
}

// 値が 0 以上の有限な数であることを検査する。
/*
{
  "責務": { "require_non_negative": "値が 0 以上の有限な数であることを検査する" },
  "引数": { "value": "検査する値", "name": "エラー文に出す名前" },
  "エラー": { "std::invalid_argument": "負、または非有限のとき" }
}
*/
void require_non_negative(double value, const char* name) {
    if (!std::isfinite(value) || value < 0.0) {
        throw std::invalid_argument(std::string(name) + " must be finite and non-negative");
    }
}

// 3 つの確率が有効で、合計が 1 に近いことを検査する。
/*
{
  "責務": { "require_outcome": "結果の確率が有効で合計 1 であることを検査する" },
  "引数": { "outcome": "検査する確率" },
  "エラー": { "std::invalid_argument": "個々の確率が範囲外、または合計が 1 から許容差を超えて外れるとき" }
}
*/
void require_outcome(const OutcomeProbabilities& outcome) {
    require_probability(outcome.win, "win");
    require_probability(outcome.draw, "draw");
    require_probability(outcome.loss, "loss");
    if (std::fabs(outcome.win + outcome.draw + outcome.loss - 1.0) > kProbabilitySumTolerance) {
        throw std::invalid_argument("win + draw + loss must equal 1");
    }
}

// サイクルの確率を検査する。
/*
{
  "責務": { "require_cycle_metrics": "サイクルの入力の確率を検査する" },
  "引数": { "metrics": "検査する入力" },
  "エラー": { "std::invalid_argument": "確率が [0, 1] の外、または非有限のとき" }
}
*/
void require_cycle_metrics(const CycleMetrics& metrics) {
    require_probability(metrics.p_draw, "p_draw");
    require_probability(metrics.p_loss_after_escape, "p_loss_after_escape");
}

} // namespace

ObjectiveProfile select_objective(Color side, GoteSennichitePolicy policy) {
    ObjectiveProfile profile;
    if (side == Color::Black) {
        // 先手は勝ちを最大化し、負けを最小化する。千日手の評価は使わない。
        profile.w_win = 1.0;
        profile.w_draw = 0.0;
        profile.w_loss = 1.0;
        profile.repetition_preference = false;
        profile.keep_forced_win = false;
        return profile;
    }

    // 後手は千日手を最大化し、負けを最小化する。勝ちは最後の優先順位とし、w_draw > w_win を保つ。
    profile.w_win = kGoteWinWeight;
    profile.w_draw = 1.0;
    profile.w_loss = 1.0;
    profile.repetition_preference = true;
    profile.keep_forced_win = policy == GoteSennichitePolicy::Strict;
    return profile;
}

double objective_utility(const ObjectiveProfile& profile, const OutcomeProbabilities& outcome,
                         const DrawBonuses& bonuses) {
    require_outcome(outcome);
    require_non_negative(bonuses.funnel_bonus, "funnel_bonus");
    require_non_negative(bonuses.cycle_stability, "cycle_stability");
    require_non_negative(bonuses.escape_risk, "escape_risk");
    require_non_negative(bonuses.perpetual_check_risk, "perpetual_check_risk");

    double utility = profile.w_win * outcome.win - profile.w_loss * outcome.loss;
    if (!profile.repetition_preference) {
        // 先手では千日手の確率も補正項も効用に入れない。
        return utility;
    }

    utility += profile.w_draw * outcome.draw;
    utility += bonuses.funnel_bonus + bonuses.cycle_stability;
    utility -= bonuses.escape_risk + bonuses.perpetual_check_risk;
    return utility;
}

double cycle_quality_score(const CycleMetrics& metrics) {
    require_cycle_metrics(metrics);
    double score = metrics.p_draw - metrics.p_loss_after_escape;
    if (metrics.perpetual_check_violation) {
        score -= kPerpetualCheckPenalty;
    }
    return score;
}

CycleQuality classify_cycle(const CycleMetrics& metrics) {
    require_cycle_metrics(metrics);
    // 反則は、脱出の可否やスコアより先に判定する。
    if (metrics.perpetual_check_violation) {
        return CycleQuality::IllegalPerpetualCheck;
    }
    if (!metrics.opponent_can_escape) {
        return CycleQuality::Forced;
    }

    const double score = cycle_quality_score(metrics);
    if (score >= kStableScoreThreshold) {
        return CycleQuality::Stable;
    }
    if (score >= 0.0) {
        return CycleQuality::Fragile;
    }
    return CycleQuality::LosingCycle;
}

double draw_funnel_value(const DrawFunnelInputs& inputs) {
    require_probability(inputs.repetition_reachability, "repetition_reachability");
    require_probability(inputs.cycle_stability, "cycle_stability");
    require_probability(inputs.opponent_return_pressure, "opponent_return_pressure");
    require_probability(inputs.escape_quality, "escape_quality");
    require_probability(inputs.tactical_risk, "tactical_risk");

    return inputs.repetition_reachability + inputs.cycle_stability + inputs.opponent_return_pressure -
           inputs.escape_quality - inputs.tactical_risk;
}

RepetitionState build_repetition_state(std::span<const Position> history) {
    RepetitionState state;
    if (history.empty()) {
        return state;
    }

    const std::size_t latest_index = history.size() - 1;
    const Position& latest = history[latest_index];
    state.side_to_move = latest.side_to_move();
    state.perpetual_check_status = adjudicate_repetition(history).status;

    // 直前の同一局面（最新より前で最も近いもの）を探し、出現回数を数える。
    std::size_t occurrences = 1;
    bool has_previous = false;
    std::size_t previous_index = 0;
    for (std::size_t index = 0; index < latest_index; ++index) {
        if (same_repetition_identity(history[index], latest)) {
            ++occurrences;
            has_previous = true;
            previous_index = index;
        }
    }

    state.occurrence_count = occurrences;
    state.cycle_length = has_previous ? latest_index - previous_index : 0;
    return state;
}

} // namespace kadoka::shogi
