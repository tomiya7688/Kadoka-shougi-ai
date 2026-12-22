#include "kadoka/trap_mouse/trap_mouse.hpp"

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace kadoka::trap_mouse {
namespace {

// 応手の予測確率の合計が1からずれてよい誤差。
constexpr double kProbabilityTolerance = 1e-6;

// {
//   責務: [require_finite: 値が有限であることを確かめる],
//   処理: [1: 有限性を判定する],
//   引数: [value: 検査する値] [message: 失敗時の理由],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [非有限ならinvalid_argument]
// }
void require_finite(const double value, const char* message) {
    if (!std::isfinite(value))
        throw std::invalid_argument(message);
}

// {
//   責務: [validate_candidate: 1候補の評価・応手分布が計算に使える値か検証する],
//   処理: [1: 基礎評価の有限性を検証する] [2: 応手ごとの評価と確率を検証する] [3: 応手があれば確率の合計が1かを検証する],
//   引数: [candidate: 検証する候補],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [非有限の評価、範囲外の確率、合計が1でない応手分布はinvalid_argument]
// }
void validate_candidate(const TrapCandidateInput& candidate) {
    require_finite(candidate.robust_value, "robust value must be finite");
    double probability_sum = 0.0;
    for (const ReplyEvaluation& reply : candidate.replies) {
        require_finite(reply.value, "reply value must be finite");
        require_finite(reply.probability, "reply probability must be finite");
        if (reply.probability < 0.0 || reply.probability > 1.0)
            throw std::invalid_argument("reply probability must be within [0, 1]");
        probability_sum += reply.probability;
    }
    // 応手が無い（終局など）候補は確率の合計を要求しない。
    if (!candidate.replies.empty() && std::abs(probability_sum - 1.0) > kProbabilityTolerance)
        throw std::invalid_argument("reply probabilities must sum to 1");
}

// {
//   責務: [validate_candidates: 候補の全件を検証する],
//   処理: [1: 候補ごとに validate_candidate を呼ぶ],
//   引数: [candidates: 検証する候補の列],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不正な候補があればinvalid_argument]
// }
void validate_candidates(std::span<const TrapCandidateInput> candidates) {
    for (const TrapCandidateInput& candidate : candidates)
        validate_candidate(candidate);
}

// {
//   責務: [validate_weights: 罠の重みと閾値が意味を持つ範囲か検証する],
//   処理: [1: 数値の有限性を検証する] [2: 重みと許容低下が負でないことを検証する] [3: 信頼度の閾値が 0 以上 1 以下で低いほうから並ぶことを検証する],
//   引数: [weights: 検証する重み],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不正な重みはinvalid_argument]
// }
void validate_weights(const TrapWeights& weights) {
    require_finite(weights.exploit_weight, "exploit weight must be finite");
    require_finite(weights.downside_weight, "downside weight must be finite");
    require_finite(weights.max_robust_drop, "max robust drop must be finite");
    require_finite(weights.confidence_low, "confidence low must be finite");
    require_finite(weights.confidence_high, "confidence high must be finite");
    if (weights.exploit_weight < 0.0 || weights.downside_weight < 0.0 || weights.max_robust_drop < 0.0)
        throw std::invalid_argument("weights and drop limit must not be negative");
    if (weights.confidence_low < 0.0 || weights.confidence_high > 1.0 ||
        weights.confidence_low > weights.confidence_high)
        throw std::invalid_argument("confidence thresholds must satisfy 0 <= low <= high <= 1");
}

// {
//   責務: [confidence_gate: 相手予測の信頼度から罠の重み（0以上1以下）を求める],
//   処理: [1: 信頼度が低い閾値未満なら0（取消）とする] [2: 高い閾値以上なら1とする] [3: 間は線形に補間する],
//   引数: [model_confidence: 相手予測の信頼度] [weights: 閾値を含む重み],
//   戻り値: [gate: 0以上1以下の重み],
//   副作用: [なし],
//   エラー: [なし]
// }
double confidence_gate(const double model_confidence, const TrapWeights& weights) {
    // 低い閾値未満では罠を取り消し、baselineへ戻す。
    if (model_confidence < weights.confidence_low)
        return 0.0;
    // 閾値が同じ時は段階的な切り替えになる。
    if (weights.confidence_high <= weights.confidence_low)
        return 1.0;
    if (model_confidence >= weights.confidence_high)
        return 1.0;
    return (model_confidence - weights.confidence_low) / (weights.confidence_high - weights.confidence_low);
}

// {
//   責務: [score_candidate: 1候補の利得・最悪評価・悪化幅を求める],
//   処理: [1: 応手が無ければ利得0・最悪評価は基礎評価とする] [2: 期待値と基礎評価の差を利得とする] [3: 最悪評価と悪化幅を求める],
//   引数: [candidate: 検証済みの候補],
//   戻り値: [score: 利得・最悪評価・悪化幅を入れた内訳（効用とallowedは未設定）],
//   副作用: [なし],
//   エラー: [なし]
// }
TrapCandidateScore score_candidate(const TrapCandidateInput& candidate) {
    TrapCandidateScore score;
    score.move_id = candidate.move_id;
    score.robust_value = candidate.robust_value;
    // 応手が無い（終局など）候補は罠ではないので、利得と悪化を0とする。
    if (candidate.replies.empty()) {
        score.worst_value = candidate.robust_value;
        return score;
    }
    double expected = 0.0;
    double worst = candidate.replies.front().value;
    for (const ReplyEvaluation& reply : candidate.replies) {
        expected += reply.probability * reply.value;
        worst = std::min(worst, reply.value);
    }
    score.exploit_gain = expected - candidate.robust_value;
    score.worst_value = worst;
    score.failure_downside = std::max(0.0, candidate.robust_value - worst);
    return score;
}

// {
//   責務: [is_eligible: 詰み誘発・深い探索で否定された候補を選択の対象外とする],
//   処理: [1: 詰み誘発の印を見る] [2: 深い探索の否定の印を見る],
//   引数: [candidate: 判定する候補],
//   戻り値: [eligible: 対象ならtrue],
//   副作用: [なし],
//   エラー: [なし]
// }
bool is_eligible(const TrapCandidateInput& candidate) {
    return !candidate.induces_forced_loss && !candidate.refuted_by_deep_search;
}

// {
//   責務: [clamp_value: 値を範囲内に収める],
//   処理: [1: 下限未満を下限へ寄せる] [2: 上限超過を上限へ寄せる],
//   引数: [value: 対象の値] [lower: 下限] [upper: 上限],
//   戻り値: [clamped: 範囲内の値],
//   副作用: [なし],
//   エラー: [なし]
// }
double clamp_value(const double value, const double lower, const double upper) {
    return std::min(std::max(value, lower), upper);
}

} // namespace

// {
//   責務: [generate_trap_candidates: 基礎評価の最も高い候補から窓内の候補を残し、罠の候補集合を作る],
//   処理: [1: 入力と設定を検証する] [2: 詰み誘発・否定済みを除く] [3: 基礎評価の高い順に並べる（同点は元の順）] [4: 最良からの窓内かつ上限件数まで残す],
//   引数: [candidates: 強い手の候補] [config: 候補を絞る条件],
//   戻り値: [candidates: 残した候補（基礎評価の高い順）],
//   副作用: [なし],
//   エラー: [基礎評価・応手評価・確率・窓が不正ならinvalid_argument]
// }
std::vector<TrapCandidateInput> generate_trap_candidates(std::span<const TrapCandidateInput> candidates,
                                                         const TrapGenerationConfig& config) {
    validate_candidates(candidates);
    require_finite(config.robust_window, "robust window must be finite");
    if (config.robust_window < 0.0)
        throw std::invalid_argument("robust window must not be negative");
    if (config.max_candidates == 0)
        throw std::invalid_argument("max candidates must be at least 1");

    // 対象外の候補は窓の基準にも残す候補にも入れない。
    std::vector<std::size_t> order;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        if (is_eligible(candidates[i]))
            order.push_back(i);
    }
    // stable_sort で同点の候補は入力の順を保つ。
    std::stable_sort(order.begin(), order.end(), [&candidates](const std::size_t lhs, const std::size_t rhs) {
        return candidates[lhs].robust_value > candidates[rhs].robust_value;
    });

    std::vector<TrapCandidateInput> generated;
    if (order.empty())
        return generated;
    const double best = candidates[order.front()].robust_value;
    for (const std::size_t index : order) {
        // 窓の外、または上限件数に達したら残りは捨てる。
        if (candidates[index].robust_value < best - config.robust_window)
            break;
        if (generated.size() >= config.max_candidates)
            break;
        generated.push_back(candidates[index]);
    }
    return generated;
}

// {
//   責務: [orient_candidates: 保存時の視点の値を手番側から見た値へ揃える（先後反転）],
//   処理: [1: 入力を検証する] [2: 手番が後手なら基礎評価と応手評価の符号を反転する] [3: 確率と印は変えずに返す],
//   引数: [candidates: 保存時の視点の候補] [mover_is_black: 手番が先手ならtrue],
//   戻り値: [oriented: 手番側から見た候補],
//   副作用: [なし],
//   エラー: [評価が非有限ならinvalid_argument]
// }
std::vector<TrapCandidateInput> orient_candidates(std::span<const TrapCandidateInput> candidates,
                                                  const bool mover_is_black) {
    validate_candidates(candidates);
    std::vector<TrapCandidateInput> oriented(candidates.begin(), candidates.end());
    // 先手の視点で保存された値は、後手番では符号を反転して手番側の視点にする。
    if (!mover_is_black) {
        for (TrapCandidateInput& candidate : oriented) {
            candidate.robust_value = -candidate.robust_value;
            for (ReplyEvaluation& reply : candidate.replies)
                reply.value = -reply.value;
        }
    }
    return oriented;
}

// {
//   責務: [select_trap_move: 安全フィルタを通した候補の中から、信頼度で重み付けした効用が最大の手を選ぶ。条件を満たさなければbaselineへ戻す],
//   処理: [1: 入力と信頼度と重みを検証する] [2: 詰み誘発・深い探索で否定された候補を除外する] [3: 基礎評価最大の候補をbaselineとする] [4: 最悪評価の低下が上限を超える候補を除外する（baselineは除く）] [5: 信頼度の重みが0ならbaselineを選ぶ] [6: 残りの候補で効用を求め最大を選ぶ（同点は先に出た候補）],
//   引数: [candidates: 手番側から見た候補] [model_confidence: 相手予測の信頼度（0以上1以下）] [weights: 罠の重み],
//   戻り値: [decision: 選んだ手と内訳。候補が無い、または全て除外された時は index が無し],
//   副作用: [なし],
//   エラー: [入力の値が不正・重みが不正ならinvalid_argument]
// }
TrapDecision select_trap_move(std::span<const TrapCandidateInput> candidates, const double model_confidence,
                              const TrapWeights& weights) {
    validate_candidates(candidates);
    validate_weights(weights);
    require_finite(model_confidence, "model confidence must be finite");
    if (model_confidence < 0.0 || model_confidence > 1.0)
        throw std::invalid_argument("model confidence must be within [0, 1]");

    TrapDecision decision;
    decision.scores.reserve(candidates.size());
    for (const TrapCandidateInput& candidate : candidates)
        decision.scores.push_back(score_candidate(candidate));

    // 候補が無い時と全て除外された時は、選ぶ手が無い。
    std::optional<std::size_t> baseline;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        if (!is_eligible(candidates[i]))
            continue;
        // 同点は先に出た候補をbaselineとする（strictな比較）。
        if (!baseline || candidates[i].robust_value > candidates[*baseline].robust_value)
            baseline = i;
    }
    if (!baseline) {
        decision.reason = "詰み誘発または深い探索で否定された候補しか無いため、選べる手が無い";
        return decision;
    }

    // baseline（基礎評価最大の手）は必ず安全フィルタを通す。
    const double best_robust = candidates[*baseline].robust_value;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        if (!is_eligible(candidates[i]))
            continue;
        const double drop = best_robust - decision.scores[i].worst_value;
        decision.scores[i].allowed = (i == *baseline) || drop <= weights.max_robust_drop;
    }

    // 信頼度が低い時は罠を取り消し、baselineを選ぶ。
    const double gate = confidence_gate(model_confidence, weights);
    if (gate <= 0.0) {
        decision.index = baseline;
        decision.is_trap = false;
        decision.scores[*baseline].allowed = true;
        decision.reason = "信頼度が低いため罠を取り消し、baselineを選んだ";
        return decision;
    }

    // 効用は 基礎評価 + 信頼度つき利得 - 悪化の罰則 で求める。
    std::optional<std::size_t> chosen;
    double chosen_utility = 0.0;
    for (std::size_t i = 0; i < candidates.size(); ++i) {
        TrapCandidateScore& score = decision.scores[i];
        if (!score.allowed)
            continue;
        score.utility = score.robust_value + gate * weights.exploit_weight * score.exploit_gain -
                        weights.downside_weight * score.failure_downside;
        // 同点は入力の順で先に出た候補を残す（strictな比較）。
        if (!chosen || score.utility > chosen_utility) {
            chosen = i;
            chosen_utility = score.utility;
        }
    }

    decision.index = chosen;
    decision.is_trap = chosen && *chosen != *baseline;
    decision.reason = decision.is_trap ? "罠を採用した（信頼度つき利得が悪化の罰則を上回った）" : "baselineを採用した";
    return decision;
}

// {
//   責務: [update_trap_weights: リーグ対局の成績から罠の重みと閾値を1回分だけ更新する。対局数が不足なら変えない],
//   処理: [1: 入力を検証する] [2: 対局数が最小値未満なら現在の重みを返す] [3: 利得の不足と失敗率の超過から相手利用と罰則を刻み幅だけ動かす] [4: 失敗率から最悪評価の低下の許容上限と信頼度の閾値を刻み幅だけ動かす] [5: 範囲内に収める],
//   引数: [current: 現在の重み] [stats: リーグ対局の成績] [config: 更新の刻み幅と目標],
//   戻り値: [updated: 更新後の重み],
//   副作用: [なし（新しい値を返す。保存は呼び出し側の責務）],
//   エラー: [非有限の値・範囲外の下限上限・負の刻み幅ならinvalid_argument]
// }
TrapWeights update_trap_weights(const TrapWeights& current, const TrapLeagueStats& stats,
                                const TrapTuningConfig& config) {
    validate_weights(current);
    require_finite(stats.mean_exploit_gain, "mean exploit gain must be finite");
    require_finite(config.learning_rate, "learning rate must be finite");
    require_finite(config.target_exploit_gain, "target exploit gain must be finite");
    require_finite(config.target_failure_rate, "target failure rate must be finite");
    if (stats.trap_failure_rate < 0.0 || stats.trap_failure_rate > 1.0)
        throw std::invalid_argument("trap failure rate must be within [0, 1]");
    if (config.target_failure_rate < 0.0 || config.target_failure_rate > 1.0)
        throw std::invalid_argument("target failure rate must be within [0, 1]");
    if (config.learning_rate < 0.0)
        throw std::invalid_argument("learning rate must not be negative");
    if (config.exploit_weight_min > config.exploit_weight_max ||
        config.downside_weight_min > config.downside_weight_max)
        throw std::invalid_argument("weight lower bound must not exceed upper bound");
    require_finite(config.max_robust_drop_min, "max robust drop minimum must be finite");
    require_finite(config.max_robust_drop_max, "max robust drop maximum must be finite");
    require_finite(config.confidence_min, "confidence minimum must be finite");
    require_finite(config.confidence_max, "confidence maximum must be finite");
    if (config.max_robust_drop_min < 0.0 || config.max_robust_drop_min > config.max_robust_drop_max)
        throw std::invalid_argument("max robust drop bounds must satisfy 0 <= min <= max");
    if (config.confidence_min < 0.0 || config.confidence_max > 1.0 || config.confidence_min > config.confidence_max)
        throw std::invalid_argument("confidence bounds must satisfy 0 <= min <= max <= 1");

    // 対局数が足りない時は、ばらつきで値を動かさない。
    if (stats.sample_count < config.min_samples)
        return current;

    // 利得が目標に届かないと相手利用を強め、失敗率が超えると相手利用を弱める。
    const double gain_error = stats.mean_exploit_gain - config.target_exploit_gain;
    const double failure_error = stats.trap_failure_rate - config.target_failure_rate;

    TrapWeights updated = current;
    updated.exploit_weight = clamp_value(current.exploit_weight + config.learning_rate * (gain_error - failure_error),
                                         config.exploit_weight_min, config.exploit_weight_max);
    updated.downside_weight = clamp_value(current.downside_weight + config.learning_rate * failure_error,
                                          config.downside_weight_min, config.downside_weight_max);
    // 失敗率が目標より低ければ許容上限を広げ、高ければ狭める。
    updated.max_robust_drop = clamp_value(current.max_robust_drop - config.learning_rate * failure_error,
                                          config.max_robust_drop_min, config.max_robust_drop_max);
    // 失敗率が目標を超えると信頼度の閾値を上げ、罠を取り消しやすくする。
    // 両閾値を同じ量だけ動かし、同じ範囲へ収めるので low <= high は保たれる。
    updated.confidence_low = clamp_value(current.confidence_low + config.learning_rate * failure_error,
                                         config.confidence_min, config.confidence_max);
    updated.confidence_high = clamp_value(current.confidence_high + config.learning_rate * failure_error,
                                          config.confidence_min, config.confidence_max);
    return updated;
}

} // namespace kadoka::trap_mouse
