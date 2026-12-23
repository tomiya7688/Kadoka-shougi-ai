#include "kadoka/uncertainty_escalation/escalation_policy.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace kadoka::escalation {
namespace {

// {
//   責務: [require_unit: 値が有限かつ [0, 1] の範囲にあることを確かめる],
//   処理: [1: NaN と無限大を拒否する] [2: 範囲外を拒否する],
//   引数: [value: 検査する値] [label: エラーメッセージに入れる項目名],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [値が非有限または範囲外なら std::invalid_argument]
// }
void require_unit(const double value, const std::string& label) {
    // NaN と無限大は比較が成り立たないため、先に有限性を確かめる。
    if (!std::isfinite(value) || value < 0.0 || value > 1.0)
        throw std::invalid_argument(label + " は有限かつ [0, 1] の値である必要があります");
}

// {
//   責務: [require_positive: 換算値が 1 以上であることを確かめる],
//   処理: [1: 0 を拒否する],
//   引数: [value: 検査する値] [label: エラーメッセージに入れる項目名],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [0 なら std::invalid_argument]
// }
void require_positive(const std::uint64_t value, const std::string& label) {
    if (value == 0)
        throw std::invalid_argument(label + " は 1 以上である必要があります");
}

// {
//   責務: [saturating_add: 上限を超えない足し算を行う],
//   処理: [1: 結果が uint64 の最大を超えるなら最大値を返す],
//   引数: [lhs: 左辺] [rhs: 右辺],
//   戻り値: [sum: 飽和した和],
//   副作用: [なし],
//   エラー: [なし]
// }
std::uint64_t saturating_add(const std::uint64_t lhs, const std::uint64_t rhs) noexcept {
    if (lhs > std::numeric_limits<std::uint64_t>::max() - rhs)
        return std::numeric_limits<std::uint64_t>::max();
    return lhs + rhs;
}

// {
//   責務: [index_of_min_badness: badness が最小の候補の位置を返す（同点は入力順で先）],
//   処理: [1: 先頭から比べ、厳密に小さい時だけ更新する],
//   引数: [evaluation: 空でない悪手評価の列],
//   戻り値: [index: 最小 badness の位置],
//   副作用: [なし],
//   エラー: [なし]
// }
std::size_t index_of_min_badness(const BadMoveEvaluation& evaluation) noexcept {
    std::size_t best = 0;
    for (std::size_t i = 1; i < evaluation.moves.size(); ++i) {
        if (evaluation.moves[i].badness < evaluation.moves[best].badness)
            best = i;
    }
    return best;
}

// {
//   責務: [badness_of: 指定の手の badness を評価の列から求める],
//   処理: [1: 同じ着手の評価を先頭から探す],
//   引数: [evaluation: 悪手評価の列] [move: 探す手],
//   戻り値: [badness: 見つかった手の badness。無ければ 1.0（危険扱い）],
//   副作用: [なし],
//   エラー: [なし]
// }
double badness_of(const BadMoveEvaluation& evaluation, const Move& move) noexcept {
    for (const auto& score : evaluation.moves) {
        if (bad_move::same_move(score.move, move))
            return score.badness;
    }
    return 1.0;
}

} // namespace

// {
//   責務: [level_name: 追加探索レベルの表示名を返す（ログ用）],
//   処理: [1: L0 から L3 の名前を返す],
//   引数: [level: 表示するレベル],
//   戻り値: [name: 表示名],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string_view level_name(const EscalationLevel level) noexcept {
    switch (level) {
    case EscalationLevel::L0:
        return "L0_evaluator_only";
    case EscalationLevel::L1:
        return "L1_shallow_reply_search";
    case EscalationLevel::L2:
        return "L2_worst_case_cvar_search";
    case EscalationLevel::L3:
        return "L3_multi_evaluator";
    }
    return "unknown";
}

// {
//   責務: [reason_name: 理由の表示名を返す（ログ用）],
//   処理: [1: 各理由の名前を返す],
//   引数: [reason: 表示する理由],
//   戻り値: [name: 表示名],
//   副作用: [なし],
//   エラー: [なし]
// }
std::string_view reason_name(const EscalationReason reason) noexcept {
    switch (reason) {
    case EscalationReason::LowConfidence:
        return "low_confidence";
    case EscalationReason::NearThreshold:
        return "near_threshold";
    case EscalationReason::CloseTop:
        return "close_top";
    case EscalationReason::EvaluatorDisagreement:
        return "evaluator_disagreement";
    case EscalationReason::HeadConflict:
        return "head_conflict";
    case EscalationReason::AllUnsafe:
        return "all_unsafe";
    case EscalationReason::CriticalState:
        return "critical_state";
    }
    return "unknown";
}

// {
//   責務: [validate_config: 閾値と換算値が有限かつ範囲内か検査する],
//   処理: [1: 確率系の閾値を [0, 1] で検査する] [2: 換算値と候補あたりの単位を 1 以上で検査する]
//         [3: コストが l1 <= l2 <= l3 の順か確かめる],
//   引数: [config: 検査する設定],
//   戻り値: [],
//   副作用: [なし],
//   エラー: [不正な値なら std::invalid_argument]
// }
void validate_config(const EscalationConfig& config) {
    require_unit(config.safety.unsafe_threshold, "unsafe_threshold");
    require_unit(config.safety.min_confidence, "safety.min_confidence");
    require_unit(config.confidence_threshold, "confidence_threshold");
    require_unit(config.near_margin, "near_margin");
    require_unit(config.close_gap, "close_gap");
    require_unit(config.disagreement_threshold, "disagreement_threshold");
    require_positive(config.ms_per_unit, "ms_per_unit");
    require_positive(config.max_units, "max_units");
    require_positive(config.units_per_candidate, "units_per_candidate");
    require_positive(config.l1_cost, "l1_cost");
    if (config.l1_cost > config.l2_cost || config.l2_cost > config.l3_cost)
        throw std::invalid_argument("レベルのコストは l1_cost <= l2_cost <= l3_cost の順である必要があります");
}

// {
//   責務: [make_signal: 合法手ごとの悪手評価と追加の値から不確実性の入力を作る],
//   処理: [1: 設定と評価の値域を検査する] [2: badness の最小と上位2候補の差を求める] [3: 全候補が安全閾値以上かを求める]
//         [4: 追加の値を写す],
//   引数: [evaluation: 悪手評価の列] [config: 閾値の設定] [extras: 追加の不確実性],
//   戻り値: [signal: 不確実性の入力。候補が空なら candidate_count のみ 0 の既定値],
//   副作用: [なし],
//   エラー: [設定・追加の値が不正なら std::invalid_argument]
// }
UncertaintySignal make_signal(const BadMoveEvaluation& evaluation, const EscalationConfig& config,
                              const UncertaintyExtras& extras) {
    validate_config(config);
    require_unit(extras.evaluator_disagreement, "evaluator_disagreement");

    UncertaintySignal signal{};
    signal.candidate_count = evaluation.moves.size();
    signal.evaluator_disagreement = extras.evaluator_disagreement;
    signal.head_conflict = extras.head_conflict;
    signal.critical_state = extras.critical_state;
    if (evaluation.moves.empty())
        return signal;

    for (const auto& score : evaluation.moves) {
        require_unit(score.badness, "badness");
        require_unit(score.confidence, "confidence");
    }

    const std::size_t best = index_of_min_badness(evaluation);
    signal.best_badness = evaluation.moves[best].badness;
    signal.best_confidence = evaluation.moves[best].confidence;
    signal.threshold_margin = std::abs(signal.best_badness - config.safety.unsafe_threshold);

    // 上位2候補の差は badness の小さい順に並べた先頭2件で求める。
    std::vector<double> sorted;
    sorted.reserve(evaluation.moves.size());
    for (const auto& score : evaluation.moves)
        sorted.push_back(score.badness);
    std::sort(sorted.begin(), sorted.end());
    if (sorted.size() >= 2)
        signal.top_gap = sorted[1] - sorted[0];

    // 全候補が安全閾値以上なら、安全な手は無い。
    signal.all_unsafe = std::all_of(evaluation.moves.begin(), evaluation.moves.end(),
                                    [&](const auto& score) { return score.badness >= config.safety.unsafe_threshold; });
    return signal;
}

// {
//   責務: [detect_reasons: 不確実性の入力から、追加探索へ回す理由を列挙する],
//   処理: [1: 候補が無ければ空] [2: 信頼度が閾値未満なら LowConfidence] [3: 閾値近傍なら NearThreshold]
//         [4: 上位差が小さければ CloseTop] [5: 評価器の不一致が閾値以上なら EvaluatorDisagreement]
//         [6: 矛盾なら HeadConflict] [7: 全危険なら AllUnsafe] [8: critical_state なら CriticalState],
//   引数: [signal: 不確実性の入力] [config: 閾値の設定],
//   戻り値: [reasons: 立った理由の列],
//   副作用: [なし],
//   エラー: [なし]
// }
std::vector<EscalationReason> detect_reasons(const UncertaintySignal& signal, const EscalationConfig& config) {
    std::vector<EscalationReason> reasons;
    if (signal.candidate_count == 0)
        return reasons;
    if (signal.best_confidence < config.confidence_threshold)
        reasons.push_back(EscalationReason::LowConfidence);
    if (signal.threshold_margin < config.near_margin)
        reasons.push_back(EscalationReason::NearThreshold);
    if (signal.top_gap.has_value() && *signal.top_gap < config.close_gap)
        reasons.push_back(EscalationReason::CloseTop);
    if (signal.evaluator_disagreement >= config.disagreement_threshold)
        reasons.push_back(EscalationReason::EvaluatorDisagreement);
    if (signal.head_conflict)
        reasons.push_back(EscalationReason::HeadConflict);
    if (signal.all_unsafe)
        reasons.push_back(EscalationReason::AllUnsafe);
    if (signal.critical_state)
        reasons.push_back(EscalationReason::CriticalState);
    return reasons;
}

// {
//   責務: [required_level: 理由から要求される追加探索レベルを決める],
//   処理: [1: 理由が無ければ L0] [2: AllUnsafe か HeadConflict か理由が2つ以上なら L2] [3: それ以外は L1]
//         [4: EvaluatorDisagreement かつ allow_l3 なら L3。allow_l3 が偽なら L2 までに抑える],
//   引数: [reasons: 立った理由] [config: 設定],
//   戻り値: [level: 要求されるレベル],
//   副作用: [なし],
//   エラー: [なし]
// }
EscalationLevel required_level(const std::vector<EscalationReason>& reasons, const EscalationConfig& config) noexcept {
    if (reasons.empty())
        return EscalationLevel::L0;

    const bool strong = std::any_of(reasons.begin(), reasons.end(), [](const EscalationReason reason) {
        return reason == EscalationReason::AllUnsafe || reason == EscalationReason::HeadConflict;
    });
    const bool disagreement =
        std::find(reasons.begin(), reasons.end(), EscalationReason::EvaluatorDisagreement) != reasons.end();
    if (disagreement && config.allow_l3)
        return EscalationLevel::L3;
    if (strong || reasons.size() >= 2)
        return EscalationLevel::L2;
    return EscalationLevel::L1;
}

// {
//   責務: [unit_cost: レベルの単位コストを返す],
//   処理: [1: L1・L2・L3 の設定コストを返す] [2: L0 は 0],
//   引数: [level: レベル] [config: 設定],
//   戻り値: [cost: 単位数],
//   副作用: [なし],
//   エラー: [なし]
// }
std::uint64_t unit_cost(const EscalationLevel level, const EscalationConfig& config) noexcept {
    switch (level) {
    case EscalationLevel::L0:
        return 0;
    case EscalationLevel::L1:
        return config.l1_cost;
    case EscalationLevel::L2:
        return config.l2_cost;
    case EscalationLevel::L3:
        return config.l3_cost;
    }
    return 0;
}

// {
//   責務: [make_budget: 対局時計・候補数・critical から1手の追加 budget を決める（決定的。時計を読まない）],
//   処理: [1: 残り時間と秒読みの合計が min_time_ms 未満なら 0] [2: 合計を ms_per_unit で単位に換算する]
//         [3: critical なら critical_bonus_units を加える] [4: 候補1件あたりの上限と max_units で頭打ちにする]
//         [5: 単位数で到達できる最も重いレベルを決める（allow_l3 が偽なら L3 は使わない）],
//   引数: [time: 対局時計の入力] [extras: critical を使う] [config: 設定],
//   戻り値: [budget: 単位数と最大レベル],
//   副作用: [なし],
//   エラー: [なし]
// }
EscalationBudget make_budget(const TimeContext& time, const UncertaintyExtras& extras,
                             const EscalationConfig& config) noexcept {
    EscalationBudget budget{};
    const std::uint64_t total_ms = saturating_add(time.remaining_ms, time.byoyomi_ms);
    if (total_ms < config.min_time_ms || time.candidate_count == 0)
        return budget;

    std::uint64_t units = total_ms / config.ms_per_unit;
    if (extras.critical_state)
        units = saturating_add(units, config.critical_bonus_units);

    // 候補1件あたりの上限。掛け算の溢れは最大値に飽和させる。
    const auto count = static_cast<std::uint64_t>(time.candidate_count);
    const std::uint64_t per_candidate_cap =
        config.units_per_candidate > std::numeric_limits<std::uint64_t>::max() / count
            ? std::numeric_limits<std::uint64_t>::max()
            : config.units_per_candidate * count;
    units = std::min({units, config.max_units, per_candidate_cap});
    budget.units = units;

    if (config.allow_l3 && units >= config.l3_cost)
        budget.max_level = EscalationLevel::L3;
    else if (units >= config.l2_cost)
        budget.max_level = EscalationLevel::L2;
    else if (units >= config.l1_cost)
        budget.max_level = EscalationLevel::L1;
    return budget;
}

// {
//   責務: [decide_with_escalation: 評価器で評価し、不確実なら budget 内で追加探索し、最終の手を決める],
//   処理: [1: 合法手が無ければ NoLegalMove] [2: L0 の評価と不確実性を求める] [3: 要求レベルと budget の小さい方まで順に深める]
//         [4: 深めた後は信頼度が閾値以上の候補だけで安全手を選ぶ] [5: 安全手が無ければ信頼度を問わず最小 badness の手を返す（安全扱いしない）]
//         [6: 全候補が危険なら least-bad を返す] [7: 時計・乱数を使わず、同じ入力と seed なら同じ結果],
//   引数: [position: 局面（変更しない）] [legal_moves: 合法手] [evaluator: L0 の評価器] [executor: 深い評価器（nullptr なら深めない）]
//         [config: 設定] [time: 対局時計の入力] [extras: 追加の不確実性] [seed: 決定的な乱数の種],
//   戻り値: [decision: 選んだ手と記録],
//   副作用: [なし],
//   エラー: [設定・評価が契約違反なら std::invalid_argument。executor の例外はそのまま送出する]
// }
EscalationDecision decide_with_escalation(const Position& position, std::span<const Move> legal_moves,
                                          const BadMoveEvaluator& evaluator, const EscalationExecutor* executor,
                                          const EscalationConfig& config, const TimeContext& time,
                                          const UncertaintyExtras& extras, const std::uint64_t seed) {
    validate_config(config);

    EscalationDecision decision{};
    decision.telemetry.seed = seed;
    if (legal_moves.empty()) {
        decision.telemetry.kind = DecisionKind::NoLegalMove;
        return decision;
    }

    // L0 は評価器だけで求める。
    BadMoveEvaluation evaluation = evaluator.evaluate(position, legal_moves);
    bad_move::validate_evaluation(legal_moves, evaluation);
    UncertaintySignal signal = make_signal(evaluation, config, extras);
    std::vector<EscalationReason> reasons = detect_reasons(signal, config);

    const EscalationLevel required = required_level(reasons, config);
    const EscalationBudget budget = make_budget(time, extras, config);
    decision.telemetry.required_level = required;
    decision.telemetry.budget_units = budget.units;
    decision.telemetry.reasons = reasons;
    decision.telemetry.signal = signal;

    // 要求レベルと budget の小さい方まで、コストを払える範囲で順に深める。
    const auto target = static_cast<std::uint8_t>(std::min(required, budget.max_level));
    std::uint64_t remaining = budget.units;
    EscalationLevel reached = EscalationLevel::L0;
    for (std::uint8_t raw = 1; raw <= target && !reasons.empty() && executor != nullptr; ++raw) {
        const auto level = static_cast<EscalationLevel>(raw);
        const std::uint64_t cost = unit_cost(level, config);
        if (cost > remaining)
            break;

        // レベルごとに seed をずらし、同じ入力・同じ seed なら同じ結果になるようにする。
        BadMoveEvaluation deeper = executor->deepen(level, position, legal_moves, seed + raw);
        bad_move::validate_evaluation(legal_moves, deeper);
        evaluation = std::move(deeper);
        remaining -= cost;
        decision.telemetry.spent_units += cost;
        reached = level;
        signal = make_signal(evaluation, config, extras);
        reasons = detect_reasons(signal, config);
    }
    decision.telemetry.reached_level = reached;

    // 信頼度が閾値未満の候補は安全と認めない（unknown を safe 扱いしない）。
    bad_move::SafetySelectionConfig safety = config.safety;
    safety.min_confidence = config.confidence_threshold;
    const std::optional<Move> chosen = bad_move::select_safe_move(evaluation, safety);
    if (!chosen.has_value()) {
        // 信頼できる候補が無い: 信頼度を問わず最小 badness の手を返すが、安全とは記録しない。
        const std::size_t best = index_of_min_badness(evaluation);
        decision.move = evaluation.moves[best].move;
        decision.telemetry.kind = DecisionKind::MinRiskUnknown;
    } else {
        decision.move = chosen;
        if (badness_of(evaluation, *chosen) >= config.safety.unsafe_threshold) {
            decision.telemetry.kind = DecisionKind::LeastBadAllUnsafe;
        } else {
            decision.telemetry.kind =
                reached == EscalationLevel::L0 ? DecisionKind::SafeConfident : DecisionKind::SafeAfterEscalation;
        }
    }
    return decision;
}

} // namespace kadoka::escalation
